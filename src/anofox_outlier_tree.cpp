#include "include/anofox_outlier_tree.hpp"
#include "include/anofox_function_alias.hpp"
#include "include/anofox_id_column.hpp"
#include "include/anofox_metric.hpp"
#include "anofox_sql_utils.hpp"
#include "telemetry.hpp"
#include "anofox_trace.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/execution/execution_context.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb_compat.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <limits>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include "anofox_tabular_banner.hpp"

namespace duckdb {
namespace anofox {

//===--------------------------------------------------------------------===//
// OutlierTree Implementation
//===--------------------------------------------------------------------===//

// Rows processed between two interrupt checks within one cluster
static constexpr size_t INTERRUPT_CHECK_ROWS = 65536;
// Smallest input whose target columns are processed on several threads
static constexpr size_t MIN_PARALLEL_ROWS = 256;

OutlierTree::OutlierTree(const OutlierTreeParams& params) : params_(params) {}

size_t OutlierTree::MaxOutliers(size_t n_samples) const {
    // The conversion of a NaN or infinite product to size_t is undefined
    if (!std::isfinite(params_.max_perc_outliers) || params_.max_perc_outliers <= 0.0) {
        return 1;
    }
    const double fraction = std::min(params_.max_perc_outliers, 1.0);
    return std::max<size_t>(1, static_cast<size_t>(std::ceil(static_cast<double>(n_samples) * fraction)));
}

std::vector<OutlierExplanation> OutlierTree::FitPredict(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info
) {
    std::vector<OutlierExplanation> outliers;
    clusters_evaluated_ = 0;
    max_depth_reached_ = 0;

    if (data.empty() || column_info.empty()) {
        return outliers;
    }

    size_t n_rows = data[0].size();
    if (n_rows < 2) {
        return outliers;  // Need at least 2 rows for outlier detection
    }

    // Create initial row indices (all rows)
    std::vector<size_t> all_indices(n_rows);
    std::iota(all_indices.begin(), all_indices.end(), 0);

    // The root node of every target column searches the same splits over all rows. The search
    // skips columns with fewer rows than two minimum clusters, and a single column has no
    // predictors.
    RootSplitCache root_splits(data.size());
    if (data.size() >= 2 && params_.max_depth > 0 && n_rows >= 2 * params_.min_size_numeric) {
        for (size_t col = 0; col < data.size(); ++col) {
            if (interrupt_check_) {
                interrupt_check_();
            }
            if (column_info[col].type == FeatureType::NUMERIC) {
                root_splits[col] = ComputeSplitInput(data[col], all_indices);
            }
        }
    }

    // For each column as target, build a tree and find outliers. The trees are independent:
    // each one writes to its own context only.
    std::vector<TargetContext> contexts(data.size());
    const auto process_target = [&](size_t target_col, const std::function<void()>& interrupt_check) {
        AnofoxTraceLazy(AnofoxLogLevel::Debug, [&]() {
            return "OutlierTree: Processing target column: " + column_info[target_col].name +
                   " (" + (column_info[target_col].type == FeatureType::NUMERIC ? "numeric" : "categorical") + ")";
        });

        auto& ctx = contexts[target_col];
        ctx.interrupt_check = interrupt_check;
        BuildTreeForColumn(data, column_info, target_col, all_indices, {}, 0, &root_splits, ctx);
    };

    const size_t n_threads =
        n_rows >= MIN_PARALLEL_ROWS ? std::min(ResolveThreadCount(max_threads_), data.size()) : 1;
    if (n_threads > 1) {
        std::atomic<size_t> next_target{0};
        RunWorkers(n_threads, interrupt_check_, [&](size_t, const std::function<void()>& check) {
            for (size_t target_col = next_target++; target_col < data.size(); target_col = next_target++) {
                process_target(target_col, check);
            }
        });
    } else {
        for (size_t target_col = 0; target_col < data.size(); ++target_col) {
            process_target(target_col, interrupt_check_);
        }
    }

    // Merge in column order, whatever order the threads finished in
    for (auto& ctx : contexts) {
        clusters_evaluated_ += ctx.clusters_evaluated;
        max_depth_reached_ = std::max(max_depth_reached_, ctx.max_depth_reached);
        std::move(ctx.outliers.begin(), ctx.outliers.end(), std::back_inserter(outliers));
    }

    AnofoxTrace(AnofoxLogLevel::Info,
               "OutlierTree: Found " + std::to_string(outliers.size()) + " outliers, evaluated " +
               std::to_string(clusters_evaluated_) + " clusters, max depth " +
               std::to_string(max_depth_reached_));

    return outliers;
}

void OutlierTree::BuildTreeForColumn(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    size_t target_col,
    const std::vector<size_t>& row_indices,
    const std::vector<SplitCondition>& current_conditions,
    size_t current_depth,
    const RootSplitCache* root_splits,
    TargetContext& ctx
) const {
    ctx.CheckInterrupt();

    // Update max depth reached
    if (current_depth > ctx.max_depth_reached) {
        ctx.max_depth_reached = current_depth;
    }

    // Check minimum size requirements
    size_t min_size = column_info[target_col].type == FeatureType::NUMERIC
        ? params_.min_size_numeric
        : params_.min_size_categ;

    if (row_indices.size() < min_size) {
        return;
    }

    // Check for outliers in current cluster
    ctx.clusters_evaluated++;
    if (column_info[target_col].type == FeatureType::NUMERIC) {
        FindOutliersInNumericCluster(data, column_info, target_col,
                                     row_indices, current_conditions, ctx);
    } else {
        FindOutliersInCategoricalCluster(data, column_info, target_col,
                                         row_indices, current_conditions, ctx);
    }

    // Check depth limit
    if (current_depth >= params_.max_depth) {
        return;
    }

    // Cache the parent-cluster statistic once: it depends only on the target
    // column and the current row subset, so it is identical for every
    // candidate split evaluated below (issue #60).
    const bool numeric_target = column_info[target_col].type == FeatureType::NUMERIC;
    double current_target_metric;
    if (numeric_target) {
        current_target_metric = ComputeVariance(data[target_col], row_indices);
    } else {
        auto stats = ComputeCategoricalStats(data[target_col], column_info[target_col], row_indices);
        current_target_metric = ComputeEntropy(stats.category_counts, stats.n_samples);
    }

    // Find best split among all predictor columns. The partitions of the best
    // split are kept so the winning split is not partitioned a second time.
    std::optional<SplitCondition> best_split;
    double best_gain = 0.0;
    std::vector<size_t> left_indices, right_indices;            // per-candidate scratch
    std::vector<size_t> best_left_indices, best_right_indices;  // partitions of best_split

    for (size_t pred_col = 0; pred_col < data.size(); ++pred_col) {
        if (pred_col == target_col) continue;  // Skip target column

        std::optional<SplitCondition> split;
        if (column_info[pred_col].type == FeatureType::NUMERIC) {
            split = FindBestNumericSplit(data, column_info, pred_col, target_col, row_indices,
                                         current_target_metric, root_splits, ctx);
        } else {
            split = FindBestCategoricalSplit(data, column_info, pred_col, target_col, row_indices,
                                             current_target_metric, ctx);
        }

        if (split) {
            // Compute gain for this split
            PartitionRows(data, *split, row_indices, left_indices, right_indices);

            double gain = 0.0;
            if (numeric_target) {
                gain = ComputeVarianceGain(left_indices, right_indices, data[target_col], current_target_metric);
            } else {
                gain = ComputeInfoGain(left_indices, right_indices, data[target_col],
                                       column_info[target_col], current_target_metric);
            }

            if (gain > best_gain) {
                best_gain = gain;
                best_split = split;
                best_left_indices.swap(left_indices);
                best_right_indices.swap(right_indices);
            }
        }
    }

    // If no good split found, stop
    if (!best_split) {
        return;
    }

    // Create conditions for left and right branches
    std::vector<SplitCondition> left_conditions = current_conditions;
    left_conditions.push_back(*best_split);

    SplitCondition right_condition = *best_split;
    if (right_condition.column_type == FeatureType::NUMERIC) {
        right_condition.is_less_than = false;  // Invert for right branch
    } else {
        // For categorical, the right branch is the complement of the left
        // categories — mark the condition as negated (NOT IN left_categories)
        right_condition.is_negated = true;
    }
    std::vector<SplitCondition> right_conditions = current_conditions;
    right_conditions.push_back(right_condition);

    // Recurse on both branches
    if (best_left_indices.size() >= min_size) {
        BuildTreeForColumn(data, column_info, target_col, best_left_indices,
                          left_conditions, current_depth + 1, nullptr, ctx);
    }
    if (best_right_indices.size() >= min_size) {
        BuildTreeForColumn(data, column_info, target_col, best_right_indices,
                          right_conditions, current_depth + 1, nullptr, ctx);
    }
}

void OutlierTree::FindOutliersInNumericCluster(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    size_t target_col,
    const std::vector<size_t>& row_indices,
    const std::vector<SplitCondition>& conditions,
    TargetContext& ctx
) const {
    if (row_indices.size() < params_.min_size_numeric) {
        return;
    }

    // Compute cluster statistics
    NumericClusterStats stats = ComputeNumericStats(data[target_col], row_indices);

    AnofoxTraceLazy(AnofoxLogLevel::Debug, [&]() {
        return "OutlierTree: Evaluating cluster for " + column_info[target_col].name +
               ", n=" + std::to_string(stats.n_samples) +
               ", median=" + std::to_string(stats.median) +
               ", mad_scaled=" + std::to_string(stats.mad_scaled) +
               ", spread=" + std::to_string(stats.spread) +
               ", z_outlier=" + std::to_string(params_.z_outlier);
    });

    if (stats.n_samples < 3) {
        AnofoxTraceLazy(AnofoxLogLevel::Debug, [&]() {
            return "OutlierTree: Skipping cluster for " + column_info[target_col].name + ": only " +
                   std::to_string(stats.n_samples) + " finite value(s)";
        });
        return;
    }
    if (stats.mad_scaled < 1e-10) {
        // More than half of the values share one value: the MAD cannot scale the z-score
        AnofoxTraceLazy(AnofoxLogLevel::Debug, [&]() {
            return "OutlierTree: MAD is 0 for " + column_info[target_col].name + " (n=" +
                   std::to_string(stats.n_samples) + "), " +
                   (stats.spread < 1e-10
                        ? std::string("every finite value equals the median ") + std::to_string(stats.median) +
                              ": only values off the median can be outliers"
                        : "using the scaled mean absolute deviation " + std::to_string(stats.spread));
        });
    }

    // Maximum number of outliers allowed in this cluster
    const size_t max_outliers = MaxOutliers(stats.n_samples);

    // Calculate confidence bounds
    double lower_bound = stats.GetLowerBound(params_.z_norm);
    double upper_bound = stats.GetUpperBound(params_.z_norm);

    // Collect potential outliers
    std::vector<std::pair<size_t, double>> potential_outliers;  // (row_idx, z_score)

    size_t rows_seen = 0;
    for (size_t idx : row_indices) {
        if (++rows_seen % INTERRUPT_CHECK_ROWS == 0) {
            ctx.CheckInterrupt();
        }
        double value = data[target_col].numeric_values[idx];
        if (std::isnan(value)) {
            continue;  // NaN is neither high nor low
        }
        // Use robust z-score (based on median/MAD) for outlier detection
        double z = stats.GetRobustZScore(value);

        AnofoxTraceLazy(AnofoxLogLevel::Debug, [&]() {
            return "OutlierTree: Row " + std::to_string(idx) +
                   " value=" + std::to_string(value) +
                   " robust_z=" + std::to_string(z);
        });

        if (std::abs(z) >= params_.z_outlier) {
            potential_outliers.push_back({idx, z});
        }
    }

    // A value repeated more often than the group may have outliers is a regular value of the
    // group, not an outlier (a 5 % discount on 6 % of the invoices, when most carry none);
    // flagging only max_outliers of its identical rows would also be arbitrary.
    {
        std::map<double, size_t> value_counts;
        for (const auto& candidate : potential_outliers) {
            value_counts[data[target_col].numeric_values[candidate.first]]++;
        }
        auto repeated = [&](const std::pair<size_t, double>& candidate) {
            double value = data[target_col].numeric_values[candidate.first];
            return value_counts[value] > max_outliers;
        };
        // No structured binding: a lambda cannot capture one in C++17
        for (const auto& entry : value_counts) {
            if (entry.second > max_outliers) {
                AnofoxTraceLazy(AnofoxLogLevel::Debug, [&]() {
                    return "OutlierTree: Not flagging " + std::to_string(entry.first) + " in " +
                           column_info[target_col].name + ": it occurs " + std::to_string(entry.second) +
                           " times, more than the " + std::to_string(max_outliers) + " outlier(s) allowed";
                });
            }
        }
        potential_outliers.erase(std::remove_if(potential_outliers.begin(), potential_outliers.end(), repeated),
                                 potential_outliers.end());
    }

    // Sort by absolute z-score (most extreme first), ties by row: which of several equally
    // extreme rows fall under max_outliers must not depend on the sort implementation
    std::sort(potential_outliers.begin(), potential_outliers.end(), [](const auto& a, const auto& b) {
        const double abs_a = std::abs(a.second);
        const double abs_b = std::abs(b.second);
        return abs_a != abs_b ? abs_a > abs_b : a.first < b.first;
    });

    // Flag outliers up to max_outliers limit
    size_t outlier_count = 0;
    for (const auto& [row_idx, z_score] : potential_outliers) {
        if (outlier_count >= max_outliers) break;

        double score = NumericClusterStats::ChebyshevBound(z_score);

        OutlierExplanation outlier;
        outlier.row_idx = row_idx;
        outlier.target_column_idx = target_col;
        outlier.target_column_name = column_info[target_col].name;
        outlier.outlier_value = data[target_col].numeric_values[row_idx];
        outlier.cluster_mean = stats.mean;
        outlier.cluster_sd = stats.sd;
        outlier.cluster_median = stats.median;
        outlier.cluster_mad = stats.spread;
        outlier.cluster_size = stats.n_samples;
        // An infinite value (or one so far out that the robust z overflows) is an outlier
        // without a meaningful z-score: reported as NULL, not inf
        outlier.z_score = std::isfinite(z_score) ? z_score : std::numeric_limits<double>::quiet_NaN();
        outlier.lower_bound = lower_bound;
        outlier.upper_bound = upper_bound;
        outlier.conditions = conditions;
        outlier.outlier_score = score;

        GenerateExplanation(outlier, column_info);
        if (AddOrReplaceOutlier(ctx, std::move(outlier))) {
            outlier_count++;
        }
    }
}

void OutlierTree::FindOutliersInCategoricalCluster(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    size_t target_col,
    const std::vector<size_t>& row_indices,
    const std::vector<SplitCondition>& conditions,
    TargetContext& ctx
) const {
    if (row_indices.size() < params_.min_size_categ) {
        return;
    }

    // Compute category statistics
    CategoricalClusterStats stats = ComputeCategoricalStats(
        data[target_col], column_info[target_col], row_indices);

    if (stats.n_samples < 3 || stats.n_categories < 2) {
        return;
    }

    // Maximum number of outliers allowed
    const size_t max_outliers = MaxOutliers(stats.n_samples);

    // Find categories that are rare enough to be outliers
    // Using a simple threshold: proportion < (1 / z_outlier^2)
    double threshold = 1.0 / (params_.z_outlier * params_.z_outlier);

    std::vector<std::pair<int, double>> rare_categories;  // (category_idx, proportion)

    for (size_t cat = 0; cat < stats.category_counts.size(); ++cat) {
        double prop = stats.GetProportion(static_cast<int>(cat));
        if (prop > 0 && prop < threshold) {
            rare_categories.push_back({static_cast<int>(cat), prop});
        }
    }

    if (rare_categories.empty()) {
        return;
    }

    // Sort by proportion (rarest first), ties by category index (order of first appearance)
    std::sort(rare_categories.begin(), rare_categories.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second < b.second : a.first < b.first;
    });

    // Group the rows of the rare categories in one pass, in row_indices order: the rows of
    // rare_categories[r] are rare_rows[bucket_begin[r]] .. rare_rows[bucket_begin[r + 1] - 1]
    static constexpr size_t NOT_RARE = std::numeric_limits<size_t>::max();
    std::vector<size_t> bucket_of_category(stats.category_counts.size(), NOT_RARE);
    std::vector<size_t> bucket_begin(rare_categories.size() + 1, 0);
    for (size_t r = 0; r < rare_categories.size(); ++r) {
        const auto cat = static_cast<size_t>(rare_categories[r].first);
        bucket_of_category[cat] = r;
        bucket_begin[r + 1] = bucket_begin[r] + stats.category_counts[cat];
    }
    std::vector<size_t> rare_rows(bucket_begin.back());
    std::vector<size_t> next_slot(bucket_begin.begin(), bucket_begin.end() - 1);
    size_t rows_seen = 0;
    for (size_t idx : row_indices) {
        if (++rows_seen % INTERRUPT_CHECK_ROWS == 0) {
            ctx.CheckInterrupt();
        }
        const int cat = data[target_col].category_indices[idx];
        if (cat < 0 || static_cast<size_t>(cat) >= bucket_of_category.size()) {
            continue;
        }
        const size_t bucket = bucket_of_category[static_cast<size_t>(cat)];
        if (bucket != NOT_RARE) {
            rare_rows[next_slot[bucket]++] = idx;
        }
    }

    // Flag rows with rare categories as outliers
    size_t outlier_count = 0;
    for (size_t r = 0; r < rare_categories.size(); ++r) {
        if (outlier_count >= max_outliers) break;
        const int cat_idx = rare_categories[r].first;
        const double prop = rare_categories[r].second;

        for (size_t slot = bucket_begin[r]; slot < bucket_begin[r + 1]; ++slot) {
            if (outlier_count >= max_outliers) break;

            double score = prop;  // Lower proportion = rarer = lower score

            OutlierExplanation outlier;
            outlier.row_idx = rare_rows[slot];
            outlier.target_column_idx = target_col;
            outlier.target_column_name = column_info[target_col].name;
            outlier.outlier_value = column_info[target_col].index_to_category[cat_idx];
            outlier.cluster_size = stats.n_samples;
            outlier.outlier_score = score;
            outlier.conditions = conditions;

            // For categorical, use proportion-based "z-score" analog
            outlier.z_score = 1.0 / std::sqrt(prop);

            GenerateExplanation(outlier, column_info);
            if (AddOrReplaceOutlier(ctx, std::move(outlier))) {
                outlier_count++;
            }
        }
    }
}

// The midpoints between the values at positions floor(q * n) - 1 and floor(q * n) of the sorted
// values, for q = 0.25, 0.5 and 0.75 (positions 0 are left out). The same numbers as after a full
// sort, by selection in O(n).
static std::vector<double> QuartileMidpoints(std::vector<double> values) {
    std::vector<double> midpoints;
    const size_t n = values.size();
    if (n < 2) {
        return midpoints;
    }
    const auto begin = values.begin();
    const auto at = [&](size_t position) { return begin + static_cast<std::ptrdiff_t>(position); };
    // Needs value `idx` in its sorted position and every smaller position from `from` on in front of it
    const auto midpoint_below = [&](size_t from, size_t idx) {
        return (*std::max_element(at(from), at(idx)) + values[idx]) / 2.0;
    };

    const size_t idx1 = static_cast<size_t>(0.25 * n);
    const size_t idx2 = static_cast<size_t>(0.5 * n);
    const size_t idx3 = static_cast<size_t>(0.75 * n);

    // n >= 2: idx1 < idx2 <= idx3 < n and idx2 > 0
    std::nth_element(begin, at(idx2), values.end());
    const double middle = midpoint_below(0, idx2);
    if (idx1 > 0) {
        std::nth_element(begin, at(idx1), at(idx2));
        midpoints.push_back(midpoint_below(0, idx1));
    }
    midpoints.push_back(middle);
    if (idx3 > idx2) {
        std::nth_element(at(idx2 + 1), at(idx3), values.end());
        midpoints.push_back(midpoint_below(idx2, idx3));
    } else {
        midpoints.push_back(middle);
    }
    return midpoints;
}

OutlierTree::NumericSplitInput OutlierTree::ComputeSplitInput(
    const ColumnData& data,
    const std::vector<size_t>& row_indices
) const {
    NumericSplitInput input;
    input.values.reserve(row_indices.size());
    input.valid_rows.reserve(row_indices.size());

    for (size_t idx : row_indices) {
        double val = data.numeric_values[idx];
        if (!std::isnan(val) && !std::isinf(val)) {
            input.values.push_back(val);
            input.valid_rows.push_back(idx);
        }
    }

    // Several candidate split points: the midpoints below the quartile positions of the
    // sorted values
    if (input.values.size() >= 2 * params_.min_size_numeric) {
        input.candidates = QuartileMidpoints(input.values);
    }
    return input;
}

std::optional<SplitCondition> OutlierTree::FindBestNumericSplit(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    size_t predictor_col,
    size_t target_col,
    const std::vector<size_t>& row_indices,
    double current_target_metric,
    const RootSplitCache* root_splits,
    TargetContext& ctx
) const {
    ctx.CheckInterrupt();
    if (row_indices.size() < 2 * params_.min_size_numeric) {
        return std::nullopt;
    }

    NumericSplitInput node_input;
    if (!root_splits) {
        node_input = ComputeSplitInput(data[predictor_col], row_indices);
    }
    const NumericSplitInput& input = root_splits ? (*root_splits)[predictor_col] : node_input;
    const std::vector<double>& values = input.values;
    const std::vector<size_t>& valid_rows = input.valid_rows;

    if (values.size() < 2 * params_.min_size_numeric) {
        return std::nullopt;
    }

    // Find best split point (try quantiles)
    double best_gain = 0.0;
    double best_split_value = 0.0;

    size_t min_left = params_.min_size_numeric;
    size_t min_right = params_.min_size_numeric;

    // Scratch buffers reused across candidate split points (issue #60)
    std::vector<size_t> left_idx, right_idx;
    left_idx.reserve(values.size());
    right_idx.reserve(values.size());

    for (double split_val : input.candidates) {
        left_idx.clear();
        right_idx.clear();
        for (size_t i = 0; i < values.size(); ++i) {
            if (values[i] <= split_val) {
                left_idx.push_back(valid_rows[i]);
            } else {
                right_idx.push_back(valid_rows[i]);
            }
        }

        if (left_idx.size() < min_left || right_idx.size() < min_right) {
            continue;
        }

        // The parent statistic is supplied by the caller; it is constant for
        // all candidates of this (target, row subset) pair.
        double gain = 0.0;
        if (column_info[target_col].type == FeatureType::NUMERIC) {
            gain = ComputeVarianceGain(left_idx, right_idx, data[target_col], current_target_metric);
        } else {
            gain = ComputeInfoGain(left_idx, right_idx, data[target_col],
                                   column_info[target_col], current_target_metric);
        }

        if (gain > best_gain) {
            best_gain = gain;
            best_split_value = split_val;
        }
    }

    if (best_gain <= 0) {
        return std::nullopt;
    }

    SplitCondition split;
    split.column_idx = predictor_col;
    split.column_type = FeatureType::NUMERIC;
    split.column_name = column_info[predictor_col].name;
    split.split_value = best_split_value;
    split.is_less_than = true;

    return split;
}

std::optional<SplitCondition> OutlierTree::FindBestCategoricalSplit(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    size_t predictor_col,
    size_t target_col,
    const std::vector<size_t>& row_indices,
    double current_target_metric,
    TargetContext& ctx
) const {
    ctx.CheckInterrupt();
    if (row_indices.size() < 2 * params_.min_size_categ) {
        return std::nullopt;
    }

    // Count occurrences of each category
    std::unordered_map<int, std::vector<size_t>> category_rows;
    for (size_t idx : row_indices) {
        int cat = data[predictor_col].category_indices[idx];
        if (cat >= 0) {  // Valid category
            category_rows[cat].push_back(idx);
        }
    }

    if (category_rows.size() < 2) {
        return std::nullopt;  // Need at least 2 categories to split
    }

    // Simple binary split: put most common category on one side.
    // Iterate categories in ascending index order rather than over the
    // unordered_map directly: its iteration order is implementation-defined and
    // differs across STL implementations (libstdc++/libc++/MSVC), which would
    // otherwise break ties for "most common" differently per platform and emit
    // a logically-equivalent but textually-different split (e.g. IN ["A"] vs
    // NOT IN ["B"]). Sorting makes the chosen category — and the emitted
    // explanation — deterministic everywhere; ties resolve to the lowest index.
    std::vector<int> sorted_cats;
    sorted_cats.reserve(category_rows.size());
    for (const auto& [cat, rows] : category_rows) {
        sorted_cats.push_back(cat);
    }
    std::sort(sorted_cats.begin(), sorted_cats.end());

    int most_common_cat = -1;
    size_t max_count = 0;
    for (int cat : sorted_cats) {
        if (category_rows[cat].size() > max_count) {
            max_count = category_rows[cat].size();
            most_common_cat = cat;
        }
    }

    // Left branch: most common category
    // Right branch: all others
    std::vector<size_t> left_idx, right_idx;
    for (size_t idx : row_indices) {
        int cat = data[predictor_col].category_indices[idx];
        if (cat == most_common_cat) {
            left_idx.push_back(idx);
        } else if (cat >= 0) {
            right_idx.push_back(idx);
        }
    }

    if (left_idx.size() < params_.min_size_categ ||
        right_idx.size() < params_.min_size_categ) {
        return std::nullopt;
    }

    // Compute gain against the caller-supplied parent statistic (issue #60)
    double gain = 0.0;
    if (column_info[target_col].type == FeatureType::NUMERIC) {
        gain = ComputeVarianceGain(left_idx, right_idx, data[target_col], current_target_metric);
    } else {
        gain = ComputeInfoGain(left_idx, right_idx, data[target_col],
                               column_info[target_col], current_target_metric);
    }

    if (gain <= 0) {
        return std::nullopt;
    }

    SplitCondition split;
    split.column_idx = predictor_col;
    split.column_type = FeatureType::CATEGORICAL;
    split.column_name = column_info[predictor_col].name;
    split.left_categories.insert(most_common_cat);
    if (most_common_cat >= 0 &&
        most_common_cat < static_cast<int>(column_info[predictor_col].index_to_category.size())) {
        split.left_category_names.push_back(
            column_info[predictor_col].index_to_category[most_common_cat]);
    }

    return split;
}

NumericClusterStats OutlierTree::ComputeNumericStats(
    const ColumnData& data,
    const std::vector<size_t>& row_indices
) const {
    NumericClusterStats stats;

    std::vector<double> values;
    values.reserve(row_indices.size());

    for (size_t idx : row_indices) {
        double val = data.numeric_values[idx];
        if (!std::isnan(val) && !std::isinf(val)) {
            values.push_back(val);
        }
    }

    if (values.empty()) {
        return stats;
    }

    stats.n_samples = values.size();

    // Mean and standard deviation over the values scaled by their largest magnitude, so values
    // near the DOUBLE range (1e308) do not overflow the sums. A result that is itself out of
    // range stays inf and is reported as NULL.
    double scale = 0.0;
    stats.min_val = values[0];
    stats.max_val = values[0];
    for (double v : values) {
        scale = std::max(scale, std::abs(v));
        stats.min_val = std::min(stats.min_val, v);
        stats.max_val = std::max(stats.max_val, v);
    }
    if (scale == 0.0) {
        scale = 1.0;
    }
    double scaled_sum = 0.0;
    for (double v : values) {
        scaled_sum += v / scale;
    }
    double scaled_mean = scaled_sum / stats.n_samples;
    stats.mean = scaled_mean * scale;

    double scaled_sq_sum = 0.0;
    for (double v : values) {
        double diff = v / scale - scaled_mean;
        scaled_sq_sum += diff * diff;
    }
    stats.sd = stats.n_samples > 1 ? std::sqrt(scaled_sq_sum / (stats.n_samples - 1)) * scale : 0.0;

    // Quantiles: the values at positions n/4, n/2 and 3n/4 of the sorted order, by selection.
    // `values` keeps the row order: the sums below must not depend on how nth_element permutes
    // its input, which differs between standard libraries.
    const size_t n = values.size();
    const size_t q1_pos = n / 4;
    const size_t median_pos = n / 2;
    const size_t q3_pos = 3 * n / 4;
    std::vector<double> scratch = values;
    const auto at = [&scratch](size_t position) {
        return scratch.begin() + static_cast<std::ptrdiff_t>(position);
    };
    std::nth_element(scratch.begin(), at(median_pos), scratch.end());
    if (q1_pos < median_pos) {
        std::nth_element(scratch.begin(), at(q1_pos), at(median_pos));
    }
    if (q3_pos > median_pos) {
        std::nth_element(at(median_pos + 1), at(q3_pos), scratch.end());
    }
    stats.median = scratch[median_pos];
    stats.q1 = scratch[q1_pos];
    stats.q3 = scratch[q3_pos];

    // Compute MAD (Median Absolute Deviation) - robust measure of spread
    // MAD = median(|x_i - median|)
    double abs_dev_sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double deviation = std::abs(values[i] - stats.median);
        abs_dev_sum += deviation / scale;
        scratch[i] = deviation;
    }
    std::nth_element(scratch.begin(), at(median_pos), scratch.end());
    stats.mad = scratch[median_pos];
    // Scale factor 1.4826 makes MAD consistent with SD for normal distributions
    stats.mad_scaled = stats.mad * 1.4826;

    // Fallback spread for groups where more than half of the values are equal (MAD = 0, e.g.
    // order quantities that are mostly 1): the mean absolute deviation from the median, scaled
    // by sqrt(pi/2) to be consistent with the SD for normal distributions. It is 0 only when
    // every value equals the median; the SD is the last resort.
    stats.mean_abs_dev_scaled = abs_dev_sum / stats.n_samples * scale * 1.2533141373155003;  // sqrt(pi / 2)
    if (stats.mad_scaled >= 1e-10) {
        stats.spread = stats.mad_scaled;
    } else if (stats.mean_abs_dev_scaled >= 1e-10) {
        stats.spread = stats.mean_abs_dev_scaled;
    } else if (stats.sd >= 1e-10) {
        stats.spread = stats.sd;
    }

    return stats;
}

CategoricalClusterStats OutlierTree::ComputeCategoricalStats(
    const ColumnData& data,
    const ColumnInfo& column_info,
    const std::vector<size_t>& row_indices
) const {
    CategoricalClusterStats stats;
    stats.n_categories = column_info.GetCategoryCount();
    stats.category_counts.resize(stats.n_categories, 0);

    for (size_t idx : row_indices) {
        int cat = data.category_indices[idx];
        if (cat >= 0 && cat < static_cast<int>(stats.n_categories)) {
            stats.category_counts[cat]++;
            stats.n_samples++;
        }
    }

    return stats;
}

void OutlierTree::GenerateExplanation(
    OutlierExplanation& outlier,
    const std::vector<ColumnInfo>& column_info
) const {
    std::ostringstream oss;

    // Start with the outlier value
    oss << "Value " << outlier.GetOutlierValueString()
        << " for column '" << outlier.target_column_name << "'";

    // Describe the outlier
    if (column_info[outlier.target_column_idx].type == FeatureType::NUMERIC) {
        // The direction from the value itself: the z-score is NaN for an infinite value
        bool is_high = std::holds_alternative<double>(outlier.outlier_value) &&
                       std::get<double>(outlier.outlier_value) > outlier.cluster_median;
        // A statistic out of the DOUBLE range is NULL in the result and "n/a" here
        auto format_stat = [](double stat) {
            std::ostringstream stat_text;
            if (std::isfinite(stat)) {
                stat_text << std::fixed << std::setprecision(2) << stat;
            } else {
                stat_text << "n/a";
            }
            return stat_text.str();
        };
        oss << " is unusually " << (is_high ? "high" : "low")
            << " (median: " << format_stat(outlier.cluster_median)
            << ", MAD: " << format_stat(outlier.cluster_mad)
            << ", z-score: " << format_stat(outlier.z_score) << ")";
    } else {
        oss << " is unusually rare (cluster size: " << outlier.cluster_size << ")";
    }

    // Add conditions
    if (!outlier.conditions.empty()) {
        oss << " when ";
        for (size_t i = 0; i < outlier.conditions.size(); ++i) {
            if (i > 0) oss << " AND ";
            oss << outlier.conditions[i].ToString();
        }
    }

    outlier.explanation = oss.str();
}

double OutlierTree::ComputeVarianceGain(
    const std::vector<size_t>& left_indices,
    const std::vector<size_t>& right_indices,
    const ColumnData& data,
    double current_variance
) const {
    if (left_indices.empty() || right_indices.empty()) {
        return 0.0;
    }

    double left_var = ComputeVariance(data, left_indices);
    double right_var = ComputeVariance(data, right_indices);

    size_t total = left_indices.size() + right_indices.size();
    double weighted_var = (left_indices.size() * left_var + right_indices.size() * right_var) / total;

    return current_variance - weighted_var;
}

double OutlierTree::ComputeInfoGain(
    const std::vector<size_t>& left_indices,
    const std::vector<size_t>& right_indices,
    const ColumnData& data,
    const ColumnInfo& column_info,
    double current_entropy
) const {
    if (left_indices.empty() || right_indices.empty()) {
        return 0.0;
    }

    auto left_stats = ComputeCategoricalStats(data, column_info, left_indices);
    auto right_stats = ComputeCategoricalStats(data, column_info, right_indices);

    double left_entropy = ComputeEntropy(left_stats.category_counts, left_stats.n_samples);
    double right_entropy = ComputeEntropy(right_stats.category_counts, right_stats.n_samples);

    size_t total = left_stats.n_samples + right_stats.n_samples;
    double weighted_entropy = (left_stats.n_samples * left_entropy +
                               right_stats.n_samples * right_entropy) / total;

    return current_entropy - weighted_entropy;
}

double OutlierTree::ComputeEntropy(const std::vector<size_t>& category_counts, size_t total) {
    if (total == 0) return 0.0;

    double entropy = 0.0;
    for (size_t count : category_counts) {
        if (count > 0) {
            double p = static_cast<double>(count) / total;
            entropy -= p * std::log2(p);
        }
    }
    return entropy;
}

double OutlierTree::ComputeVariance(const ColumnData& data, const std::vector<size_t>& row_indices) {
    if (row_indices.size() < 2) return 0.0;

    double sum = 0.0;
    size_t count = 0;
    for (size_t idx : row_indices) {
        double val = data.numeric_values[idx];
        if (!std::isnan(val) && !std::isinf(val)) {
            sum += val;
            count++;
        }
    }

    if (count < 2) return 0.0;

    double mean = sum / count;
    double sq_sum = 0.0;
    for (size_t idx : row_indices) {
        double val = data.numeric_values[idx];
        if (!std::isnan(val) && !std::isinf(val)) {
            sq_sum += (val - mean) * (val - mean);
        }
    }

    return sq_sum / (count - 1);
}

void OutlierTree::PartitionRows(
    const std::vector<ColumnData>& data,
    const SplitCondition& split,
    const std::vector<size_t>& row_indices,
    std::vector<size_t>& left_indices,
    std::vector<size_t>& right_indices
) const {
    left_indices.clear();
    right_indices.clear();
    left_indices.reserve(row_indices.size());
    right_indices.reserve(row_indices.size());

    for (size_t idx : row_indices) {
        bool goes_left = false;

        if (split.column_type == FeatureType::NUMERIC) {
            double val = data[split.column_idx].numeric_values[idx];
            if (std::isnan(val) || std::isinf(val)) {
                continue;  // Skip invalid values
            }
            goes_left = split.is_less_than ? (val <= split.split_value) : (val > split.split_value);
        } else {
            int cat = data[split.column_idx].category_indices[idx];
            if (cat < 0) {
                continue;  // Skip invalid categories
            }
            goes_left = split.left_categories.count(cat) > 0;
            if (split.is_negated) {
                goes_left = !goes_left;
            }
        }

        if (goes_left) {
            left_indices.push_back(idx);
        } else {
            right_indices.push_back(idx);
        }
    }
}

bool OutlierTree::AddOrReplaceOutlier(TargetContext& ctx, OutlierExplanation&& outlier) const {
    auto& outliers = ctx.outliers;
    auto it = ctx.outlier_slots.find(outlier.row_idx);
    if (it == ctx.outlier_slots.end()) {
        ctx.outlier_slots.emplace(outlier.row_idx, outliers.size());
        outliers.push_back(std::move(outlier));
        return true;
    }
    // Keep the finding with the lower (more extreme) score
    if (outliers[it->second].outlier_score <= outlier.outlier_score) {
        return false;
    }
    outliers[it->second] = std::move(outlier);
    return true;
}

//===--------------------------------------------------------------------===//
// DuckDB Table Function Implementation
//===--------------------------------------------------------------------===//

using anomaly::OptionOr;

// The options of an outlier_tree call, validated
struct OutlierTreeOptions {
    std::string output_mode;  // "summary" or "outliers"
    OutlierTreeParams params;
};

// Bind data for outlier_tree_query (immutable after bind)
struct OutlierTreeBindData : public TableFunctionData {
    vector<idx_t> feature_columns;     // Input columns to analyze
    std::vector<std::string> column_names;
    std::vector<bool> is_categorical;  // VARCHAR/ENUM categorical, else numeric
    OutlierTreeOptions options;
    IdColumn id_column;                // optional pass-through identifier ('outliers' mode)
    idx_t id_col_idx = DConstants::INVALID_INDEX;
};

// Global state for outlier_tree execution: the collected input, then the findings
struct OutlierTreeGlobalState : public GlobalTableFunctionState {
    std::mutex lock;  // Pipelines of one input (UNION ALL) can overlap
    bool computed = false;
    idx_t current_row = 0;

    // Collected input
    unique_ptr<anomaly::FeatureReader> reader;
    SelectionVector kept_rows;
    int64_t source_row = 0;
    std::vector<ColumnInfo> column_info;
    std::vector<ColumnData> data;
    // Maps a compacted (NULL-filtered) row index back to its 1-based
    // position in the source table, so reported row ids match the source.
    std::vector<int64_t> source_row_ids;
    // id_column values, indexed like source_row_ids (nullptr without id_column)
    unique_ptr<IdColumnBuffer> ids;

    // Results
    std::vector<OutlierExplanation> outliers;
    std::vector<Value> outlier_ids;  // id_column value per outlier (empty without id_column)
    int64_t total_rows = 0;
    int64_t clusters_evaluated = 0;
    int64_t max_depth_reached = 0;
};

// Initialize global state
static unique_ptr<GlobalTableFunctionState> OutlierTreeInit(ClientContext &context, TableFunctionInitInput &input) {
    auto &bind_data = input.bind_data->Cast<OutlierTreeBindData>();
    auto state = make_uniq<OutlierTreeGlobalState>();
    state->reader = make_uniq<anomaly::FeatureReader>(context, bind_data.feature_columns, bind_data.is_categorical);
    state->kept_rows.Initialize(STANDARD_VECTOR_SIZE);
    const size_t n_cols = bind_data.column_names.size();
    state->column_info.resize(n_cols);
    state->data.resize(n_cols);
    for (size_t i = 0; i < n_cols; ++i) {
        const auto type = bind_data.is_categorical[i] ? FeatureType::CATEGORICAL : FeatureType::NUMERIC;
        state->column_info[i].type = type;
        state->column_info[i].name = bind_data.column_names[i];
        state->data[i].type = type;
    }
    if (bind_data.id_column.Enabled()) {
        state->ids = make_uniq<IdColumnBuffer>(context, bind_data.id_column.type);
    }
    return state;
}

// Options of outlier_tree and outlier_tree_query, positional (from index 2 on) or named, with
// their defaults for an absent or NULL value. Integral values are read as signed so that
// negative inputs can be rejected before any cast to size_t.
static OutlierTreeOptions ParseOutlierTreeOptions(const TableFunctionBindInput &input,
                                                  const std::string &function_name) {
    const auto output_mode = OptionOr<string>(input, 2, "output_mode", "summary");
    const auto max_depth = OptionOr<int64_t>(input, 3, "max_depth", 4);
    const auto max_perc_outliers = OptionOr<double>(input, 4, "max_perc_outliers", 0.01);
    const auto min_size_numeric = OptionOr<int64_t>(input, 5, "min_size_numeric", 25);
    const auto min_size_categ = OptionOr<int64_t>(input, 6, "min_size_categ", 75);
    const auto z_norm = OptionOr<double>(input, 7, "z_norm", 2.67);
    const auto z_outlier = OptionOr<double>(input, 8, "z_outlier", 8.0);

    OutlierTreeOptions options;
    options.output_mode = NormalizeAnomalyOutputMode(output_mode, "outliers", function_name);

    static constexpr int64_t MAX_TREE_DEPTH = 1024;
    if (max_depth < 1 || max_depth > MAX_TREE_DEPTH) {
        throw BinderException("%s: max_depth must be >= 1 and <= %s", function_name, std::to_string(MAX_TREE_DEPTH));
    }
    if (min_size_numeric < 1) {
        throw BinderException("%s: min_size_numeric must be >= 1", function_name);
    }
    if (min_size_categ < 1) {
        throw BinderException("%s: min_size_categ must be >= 1", function_name);
    }
    // NaN passes every range comparison, so the doubles must be finite explicitly
    if (!std::isfinite(max_perc_outliers) || max_perc_outliers <= 0 || max_perc_outliers > 1) {
        throw BinderException("%s: max_perc_outliers must be between 0 and 1", function_name);
    }
    if (!std::isfinite(z_outlier) || z_outlier <= 0) {
        throw BinderException("%s: z_outlier must be positive", function_name);
    }
    if (!std::isfinite(z_norm) || z_norm <= 0) {
        throw BinderException("%s: z_norm must be positive", function_name);
    }

    options.params = OutlierTreeParams(static_cast<size_t>(max_depth), max_perc_outliers,
                                       static_cast<size_t>(min_size_numeric),
                                       static_cast<size_t>(min_size_categ), z_norm, z_outlier);
    return options;
}

// Output schema, without the id column
static void DefineOutlierTreeSchema(const std::string &output_mode, vector<LogicalType> &return_types,
                                    duckdb_compat::BindNames &names) {
    if (output_mode == "outliers") {
        names.emplace_back("row_id");
        return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
        names.emplace_back("column_name");
        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
        names.emplace_back("outlier_value");
        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
        // The value as a number for numeric columns (NULL for categorical
        // ones), without the precision loss of the VARCHAR rendering (#111)
        names.emplace_back("outlier_value_num");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("cluster_mean");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("cluster_sd");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        // The statistics the z-score and the bounds are computed from (NULL for
        // categorical columns); cluster_mean / cluster_sd are descriptive only
        names.emplace_back("cluster_median");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("cluster_mad");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("cluster_size");
        return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
        names.emplace_back("z_score");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("lower_bound");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("upper_bound");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
        names.emplace_back("conditions");
        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
        names.emplace_back("explanation");
        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
        names.emplace_back("outlier_score");
        return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
    } else {
        // Summary mode
        names.emplace_back("status");
        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
        names.emplace_back("total_rows");
        return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
        names.emplace_back("outlier_count");
        return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
        names.emplace_back("columns_analyzed");
        return_types.emplace_back(LogicalType(LogicalTypeId::INTEGER));
        names.emplace_back("clusters_evaluated");
        return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
        names.emplace_back("max_depth_reached");
        return_types.emplace_back(LogicalType(LogicalTypeId::INTEGER));
        names.emplace_back("message");
        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
    }
}

// outlier_tree: validate the call against the table, then run outlier_tree_query on it
static unique_ptr<TableRef> OutlierTreeBindReplace(ClientContext &context, TableFunctionBindInput &input) {
    MarkStatementAlwaysRebind(input);
    const string function_name = "outlier_tree";
    const string table_name = RequireNonNullArgument(input, 0, function_name, "table_name");
    const auto requested = anomaly::ParseColumnNamesArgument(input, 1, function_name, "columns");
    const auto options = ParseOutlierTreeOptions(input, function_name);

    const auto schema = anomaly::InputSchema::FromTable(context, function_name, table_name);
    vector<string> features;
    for (auto column : anomaly::ResolveFeatureColumns(function_name, table_name, schema, requested, true)) {
        features.push_back(schema.names[column]);
    }
    vector<string> input_columns = features;
    auto &params = options.params;
    vector<std::pair<string, string>> sql_options = {
        {"output_mode", anomaly::VarcharSQL(options.output_mode)},
        {"max_depth", anomaly::BigintSQL(static_cast<int64_t>(params.max_depth))},
        {"max_perc_outliers", anomaly::DoubleSQL(params.max_perc_outliers)},
        {"min_size_numeric", anomaly::BigintSQL(static_cast<int64_t>(params.min_size_numeric))},
        {"min_size_categ", anomaly::BigintSQL(static_cast<int64_t>(params.min_size_categ))},
        {"z_norm", anomaly::DoubleSQL(params.z_norm)},
        {"z_outlier", anomaly::DoubleSQL(params.z_outlier)}};

    const auto id_column =
        BindIdColumn(context, input, function_name, table_name, options.output_mode == "outliers", "outliers");
    if (id_column.Enabled()) {
        // Reports a name that collides with an output column under this function's name
        vector<LogicalType> return_types;
        duckdb_compat::BindNames names;
        DefineOutlierTreeSchema(options.output_mode, return_types, names);
        InsertIdColumn(id_column, function_name, return_types, names);
        input_columns.push_back(id_column.name);
        sql_options.emplace_back("id_column", anomaly::VarcharSQL(id_column.name));
    }
    return anomaly::CallQueryFunction(context, function_name, table_name, input_columns,
                                      anomaly::VarcharListSQL(features), sql_options);
}

// Bind function of outlier_tree_query. outlier_tree calls it too, so each call is recorded once.
static unique_ptr<FunctionData> OutlierTreeQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                     vector<LogicalType> &return_types,
                                                     duckdb_compat::BindNames &names) {
    PostHogTelemetry::Instance().RecordFunctionCall("outlier_tree");
    const string function_name = "outlier_tree_query";
    const auto requested = anomaly::ParseColumnNamesArgument(input, 1, function_name, "column_names");
    auto bind_data = make_uniq<OutlierTreeBindData>();
    bind_data->options = ParseOutlierTreeOptions(input, function_name);

    // Numeric columns (BOOLEAN as 0/1) are read as DOUBLE, VARCHAR and ENUM as categories
    const auto schema = anomaly::InputSchema::FromQuery(input);
    bind_data->feature_columns =
        anomaly::ResolveFeatureColumns(function_name, "input_table", schema, requested, true);
    for (auto column : bind_data->feature_columns) {
        bind_data->column_names.push_back(schema.names[column]);
        bind_data->is_categorical.push_back(anomaly::IsCategoricalType(schema.types[column]));
    }

    const auto &output_mode = bind_data->options.output_mode;
    DefineOutlierTreeSchema(output_mode, return_types, names);
    bind_data->id_column = BindIdColumnFromSchema(input, function_name, schema.names, schema.types,
                                                  output_mode == "outliers", "outliers", bind_data->id_col_idx);
    InsertIdColumn(bind_data->id_column, function_name, return_types, names);
    return bind_data;
}

// Collect one input chunk. Rows containing NULL in any selected column are skipped, but their
// source positions are preserved for row id reporting.
static OperatorResultType OutlierTreeCollect(ExecutionContext &exec, TableFunctionInput &data_p, DataChunk &input,
                                             DataChunk &output) {
    auto &bind_data = data_p.bind_data->Cast<OutlierTreeBindData>();
    auto &state = data_p.global_state->Cast<OutlierTreeGlobalState>();
    ThrowIfInterrupted(exec.client);
    std::lock_guard<std::mutex> guard(state.lock);
    anomaly::RejectRowsAfterFit("outlier_tree_query", state.computed, input);

    const idx_t n_cols = bind_data.feature_columns.size();
    const bool keep_rows = bind_data.options.output_mode == "outliers";
    auto &reader = *state.reader;
    reader.Load(input);
    idx_t n_kept = 0;
    for (idx_t row = 0; row < input.size(); ++row) {
        state.source_row++;
        if (reader.HasNull(row)) {
            continue;
        }
        state.kept_rows.set_index(n_kept++, row);
        if (keep_rows) {
            state.source_row_ids.push_back(state.source_row);
        }
        for (idx_t col = 0; col < n_cols; ++col) {
            if (bind_data.is_categorical[col]) {
                state.data[col].category_indices.push_back(state.column_info[col].AddCategory(reader.Text(col, row)));
            } else {
                state.data[col].numeric_values.push_back(reader.Number(col, row));
            }
        }
    }
    // total_rows counts the analyzed rows, i.e. rows that are non-NULL in every selected column
    state.total_rows += static_cast<int64_t>(n_kept);
    if (state.ids) {
        // The id is never a filter: NULL ids are passed through
        state.ids->Append(input.data[bind_data.id_col_idx], state.kept_rows, n_kept);
    }

    duckdb_compat::SetChildCardinality(output, 0);
    return OperatorResultType::NEED_MORE_INPUT;
}

// Run the OutlierTree algorithm on the collected rows
static void ComputeOutlierTree(ClientContext &context, const OutlierTreeBindData &bind_data,
                               OutlierTreeGlobalState &state) {
    if (state.total_rows > 0) {
        OutlierTree tree(bind_data.options.params);
        tree.SetInterruptCheck([&context]() { ThrowIfInterrupted(context); });
        tree.SetMaxThreads(anomaly::ModelThreads(context));
        state.outliers = tree.FitPredict(state.data, state.column_info);
        state.clusters_evaluated = static_cast<int64_t>(tree.GetClustersEvaluated());
        state.max_depth_reached = static_cast<int64_t>(tree.GetMaxDepthReached());
    }
    if (state.ids) {
        // Outliers are sparse: keep their ids only
        std::vector<size_t> rows;
        rows.reserve(state.outliers.size());
        for (auto &outlier : state.outliers) {
            rows.push_back(outlier.row_idx);
        }
        state.outlier_ids = state.ids->Fetch(rows);
        state.ids.reset();
    }
    // The input is not needed to emit the result
    std::vector<ColumnData>().swap(state.data);

    AnofoxTrace(AnofoxLogLevel::Debug, "outlier_tree: rows=" + std::to_string(state.total_rows) +
                                           " clusters=" + std::to_string(state.clusters_evaluated) +
                                           " outliers=" + std::to_string(state.outliers.size()));
}

static OperatorFinalizeResultType OutlierTreeFinalize(ExecutionContext &exec, TableFunctionInput &data_p,
                                                      DataChunk &output) {
    auto &bind_data = data_p.bind_data->Cast<OutlierTreeBindData>();
    auto &state = data_p.global_state->Cast<OutlierTreeGlobalState>();
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.computed) {
        state.computed = true;
        ComputeOutlierTree(exec.client, bind_data, state);
    }

    // Output results, streamed chunk-wise from the computed explanations
    if (bind_data.options.output_mode == "outliers") {
        const idx_t count = MinValue<idx_t>(state.outliers.size() - state.current_row, STANDARD_VECTOR_SIZE);
        duckdb_compat::SetChildCardinality(output, count);
        if (count == 0) {
            return OperatorFinalizeResultType::FINISHED;
        }

        // With id_column the id sits at index 1 and shifts the rest by one
        const idx_t id_col = bind_data.id_column.Enabled() ? 1 : 0;
        const idx_t base = 1 + id_col;
        auto row_ids = duckdb_compat::FlatData<int64_t>(output.data[0]);
        auto &column_name_vec = output.data[base];
        auto column_names = duckdb_compat::FlatData<string_t>(column_name_vec);
        auto &outlier_value_vec = output.data[base + 1];
        auto outlier_values = duckdb_compat::FlatData<string_t>(outlier_value_vec);
        auto &outlier_value_num_vec = output.data[base + 2];
        auto outlier_value_nums = duckdb_compat::FlatData<double>(outlier_value_num_vec);
        auto cluster_means = duckdb_compat::FlatData<double>(output.data[base + 3]);
        auto cluster_sds = duckdb_compat::FlatData<double>(output.data[base + 4]);
        auto cluster_medians = duckdb_compat::FlatData<double>(output.data[base + 5]);
        auto cluster_mads = duckdb_compat::FlatData<double>(output.data[base + 6]);
        auto cluster_sizes = duckdb_compat::FlatData<int64_t>(output.data[base + 7]);
        auto z_scores = duckdb_compat::FlatData<double>(output.data[base + 8]);
        auto lower_bounds = duckdb_compat::FlatData<double>(output.data[base + 9]);
        auto upper_bounds = duckdb_compat::FlatData<double>(output.data[base + 10]);
        auto &conditions_vec = output.data[base + 11];
        auto conditions = duckdb_compat::FlatData<string_t>(conditions_vec);
        auto &explanation_vec = output.data[base + 12];
        auto explanations = duckdb_compat::FlatData<string_t>(explanation_vec);
        auto outlier_scores = duckdb_compat::FlatData<double>(output.data[base + 13]);

        for (idx_t i = 0; i < count; ++i) {
            auto &outlier = state.outliers[state.current_row + i];

            // Report the 1-based source table position, not the index in the
            // NULL-compacted working dataset
            row_ids[i] = state.source_row_ids[outlier.row_idx];
            if (id_col) {
                output.data[id_col].SetValue(i, state.outlier_ids[state.current_row + i]);
            }
            column_names[i] = StringVector::AddString(column_name_vec, outlier.target_column_name);
            outlier_values[i] = StringVector::AddString(outlier_value_vec, outlier.GetOutlierValueString());
            if (std::holds_alternative<double>(outlier.outlier_value)) {
                outlier_value_nums[i] = std::get<double>(outlier.outlier_value);
            } else {
                FlatVector::SetNull(outlier_value_num_vec, i, true);
            }
            // NaN/inf statistics (an infinite outlier value, values near the DOUBLE range) are NULL
            auto set_finite_or_null = [&](idx_t column, auto target, double stat) {
                if (std::isfinite(stat)) {
                    target[i] = stat;
                } else {
                    FlatVector::SetNull(output.data[base + column], i, true);
                }
            };
            // A categorical outlier has no numeric group statistics: mean, sd,
            // median, mad and bounds are NULL; z_score keeps its rarity score
            if (std::holds_alternative<double>(outlier.outlier_value)) {
                set_finite_or_null(3, cluster_means, outlier.cluster_mean);
                set_finite_or_null(4, cluster_sds, outlier.cluster_sd);
                set_finite_or_null(5, cluster_medians, outlier.cluster_median);
                set_finite_or_null(6, cluster_mads, outlier.cluster_mad);
                set_finite_or_null(9, lower_bounds, outlier.lower_bound);
                set_finite_or_null(10, upper_bounds, outlier.upper_bound);
            } else {
                for (idx_t column : {3, 4, 5, 6, 9, 10}) {
                    FlatVector::SetNull(output.data[base + column], i, true);
                }
            }
            cluster_sizes[i] = static_cast<int64_t>(outlier.cluster_size);
            set_finite_or_null(8, z_scores, outlier.z_score);
            conditions[i] = StringVector::AddString(conditions_vec, outlier.GetConditionsJSON());
            explanations[i] = StringVector::AddString(explanation_vec, outlier.explanation);
            outlier_scores[i] = outlier.outlier_score;
        }
        state.current_row += count;
        return state.current_row < state.outliers.size() ? OperatorFinalizeResultType::HAVE_MORE_OUTPUT
                                                         : OperatorFinalizeResultType::FINISHED;
    }

    // Summary mode - single row, also for an empty input
    if (state.current_row > 0) {
        duckdb_compat::SetChildCardinality(output, 0);
        return OperatorFinalizeResultType::FINISHED;
    }
    state.current_row = 1;
    std::string status = state.outliers.empty() ? "pass" : "fail";
    std::string message = state.outliers.empty()
        ? "No outliers detected"
        : std::to_string(state.outliers.size()) + " outlier(s) detected";

    output.data[0].SetValue(0, Value(status));
    output.data[1].SetValue(0, Value::BIGINT(state.total_rows));
    output.data[2].SetValue(0, Value::BIGINT(static_cast<int64_t>(state.outliers.size())));
    output.data[3].SetValue(0, Value::INTEGER(static_cast<int32_t>(bind_data.column_names.size())));
    output.data[4].SetValue(0, Value::BIGINT(state.clusters_evaluated));
    output.data[5].SetValue(0, Value::INTEGER(static_cast<int32_t>(state.max_depth_reached)));
    output.data[6].SetValue(0, Value(message));
    duckdb_compat::SetChildCardinality(output, 1);
    return OperatorFinalizeResultType::FINISHED;
}

//===--------------------------------------------------------------------===//
// Registration
//===--------------------------------------------------------------------===//

void RegisterOutlierTreeFunctions(ExtensionLoader &loader) {
    using anomaly::Parameter;
    const LogicalType varchar(LogicalTypeId::VARCHAR);
    const LogicalType bigint(LogicalTypeId::BIGINT);
    const LogicalType dbl(LogicalTypeId::DOUBLE);
    // The columns are a comma-separated VARCHAR or a LIST(VARCHAR)
    const LogicalType any(LogicalTypeId::ANY);

    // Everything after the columns is optional; defaults are applied at bind time
    const vector<Parameter> options = {{"output_mode", varchar},       {"max_depth", bigint},
                                       {"max_perc_outliers", dbl},     {"min_size_numeric", bigint},
                                       {"min_size_categ", bigint},     {"z_norm", dbl},
                                       {"z_outlier", dbl}};
    vector<Parameter> parameters = {{"table_name", varchar}, {"columns", any}};
    parameters.insert(parameters.end(), options.begin(), options.end());

    FunctionDescription description;
    description.description = "Identifies statistical outliers in a table using the OutlierTree algorithm, returning an explanation of which conditions make each row an outlier.";
    description.examples = {"SELECT * FROM outlier_tree('transactions', 'amount,balance', 'summary');"};
    description.categories = {"metric", "anomaly-detection"};
    anomaly::RegisterTableNameFunction(loader, "outlier_tree", parameters, 2, {},
                                       DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, OutlierTreeBindReplace),
                                       std::move(description));

    FunctionDescription query_description;
    query_description.description = "Identifies statistical outliers in a query result using the OutlierTree algorithm, returning an explanation of which conditions make each row an outlier.";
    query_description.examples = {"SELECT * FROM outlier_tree_query((SELECT * FROM transactions), ['amount', 'balance'], output_mode := 'outliers');"};
    query_description.categories = {"metric", "anomaly-detection"};
    anomaly::RegisterQueryFunction(loader, "outlier_tree", {"column_names", any}, options,
                                   DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, OutlierTreeQueryBind),
                                   DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, OutlierTreeInit),
                                   DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, OutlierTreeCollect),
                                   DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, OutlierTreeFinalize),
                                   std::move(query_description));
}

} // namespace anofox
} // namespace duckdb
