#include "anofox_isolation_forest.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>

namespace duckdb {
namespace anofox {

/**
 * Reusable scratch buffers for one mixed-type tree build (issue #60).
 * The feature partition is computed once per tree; the value/projection
 * buffers are reused across every split candidate of every node so candidate
 * generation does not reallocate per candidate.
 */
struct TreeBuildScratch {
    // Per-tree constants
    std::vector<size_t> numeric_features;

    // Numeric axis-aligned candidate buffers
    std::vector<double> left_values;
    std::vector<double> right_values;
    std::vector<double> all_values;

    // Hyperplane candidate buffers
    std::vector<size_t> shuffled_numeric;
    std::vector<double> min_vals;
    std::vector<double> max_vals;
    std::vector<double> coefficients;
    std::vector<double> projections;
    std::vector<double> left_projs;
    std::vector<double> right_projs;
    std::vector<double> all_projs;
};

// ============================================================================
// Shared Helper Functions
// ============================================================================

/**
 * Path length of a point that ends in a leaf: its depth plus the expected additional path
 * length of a leaf with several samples
 */
static double LeafPathLength(size_t depth, size_t leaf_size) {
    return static_cast<double>(depth) + IsolationForest::AveragePathLength(leaf_size);
}

/**
 * Maximum tree depth for a sample: ceil(log2(sample_size)) + 1
 */
static size_t MaxTreeDepth(size_t sample_size) {
    if (sample_size <= 1) {
        return 1;
    }
    return static_cast<size_t>(std::ceil(std::log2(sample_size))) + 1;
}

/**
 * Uniform sample of sample_size of the indices 0 .. n - 1 without replacement, in ascending
 * order. Floyd's algorithm: O(sample_size) memory and draws, whatever the size of n.
 */
static std::vector<size_t> UniformSample(size_t n, size_t sample_size, std::mt19937& rng) {
    std::vector<size_t> result;
    if (sample_size >= n) {
        result.resize(n);
        std::iota(result.begin(), result.end(), 0);
        return result;
    }
    result.reserve(sample_size);
    std::unordered_set<size_t> selected;
    selected.reserve(sample_size * 2);
    for (size_t j = n - sample_size; j < n; j++) {
        const size_t candidate = std::uniform_int_distribution<size_t>(0, j)(rng);
        if (selected.insert(candidate).second) {
            result.push_back(candidate);
        } else {
            // Drawn before: take j instead, which no earlier step could draw
            selected.insert(j);
            result.push_back(j);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

/**
 * Random value between min_val and max_val. uniform_real_distribution is undefined when
 * max_val - min_val overflows (-1e308 to 1e308), so such a range is interpolated instead.
 */
static double SampleBetween(double min_val, double max_val, std::mt19937& rng) {
    if (std::isfinite(max_val - min_val)) {
        std::uniform_real_distribution<double> dist(min_val, max_val);
        return dist(rng);
    }
    std::uniform_real_distribution<double> unit_dist(0.0, 1.0);
    const double u = unit_dist(rng);
    return min_val * (1.0 - u) + max_val * u;
}

/**
 * Reject a sampling weight that is negative or not finite
 */
static void ValidateSampleWeight(double weight) {
    if (weight < 0.0) {
        throw std::invalid_argument("sample_weights cannot contain negative values");
    }
    if (!std::isfinite(weight)) {
        throw std::invalid_argument("sample_weights must contain finite non-negative values");
    }
}

namespace {

/**
 * Weighted sampling without replacement. A Fenwick tree (binary indexed tree) over the
 * positive weights is built once in O(N); a draw of S samples takes O(S log N) and restores
 * the tree afterwards, so one sampler serves all trees of a forest.
 */
class WeightedSampler {
public:
    explicit WeightedSampler(const std::vector<double>& weights) {
        double max_weight = 0.0;
        for (size_t i = 0; i < weights.size(); i++) {
            ValidateSampleWeight(weights[i]);
            if (weights[i] > 0.0) {
                pos_indices_.push_back(i);
                pos_weights_.push_back(weights[i]);
                total_weight_ += weights[i];
                max_weight = std::max(max_weight, weights[i]);
            }
        }
        if (!std::isfinite(total_weight_)) {
            // The sum of huge weights overflows: only their ratios matter
            total_weight_ = 0.0;
            for (double& weight : pos_weights_) {
                weight /= max_weight;
                total_weight_ += weight;
            }
        }

        const size_t m = pos_indices_.size();
        base_bit_.assign(m + 1, 0.0);
        for (size_t node = 1; node <= m; node++) {
            base_bit_[node] += pos_weights_[node - 1];
            const size_t parent = node + LowestBit(node);
            if (parent <= m) {
                base_bit_[parent] += base_bit_[node];
            }
        }
        working_bit_ = base_bit_;
        used_.assign(m, 0);
        while (top_step_ * 2 <= m) {
            top_step_ *= 2;
        }
    }

    /**
     * Draw up to sample_size indices with a positive weight, each at most once
     */
    std::vector<size_t> Draw(size_t sample_size, std::mt19937& rng, const std::function<void()>& interrupt_check) {
        const size_t m = pos_indices_.size();
        std::vector<size_t> selected;
        if (m == 0 || sample_size == 0 || !std::isfinite(total_weight_) || total_weight_ <= 0.0) {
            return selected;
        }
        const size_t n_draws = std::min(sample_size, m);
        selected.reserve(n_draws);
        drawn_.clear();

        double remaining_weight = total_weight_;
        std::uniform_real_distribution<double> dist(0.0, 1.0);
        while (drawn_.size() < n_draws) {
            if (interrupt_check) {
                interrupt_check();
            }
            size_t pos = FindPosition(dist(rng) * remaining_weight);
            // Rounding residue of removed weights can lead to an entry that is already drawn
            if (used_[pos] && !FindNearestUnused(pos)) {
                break;
            }
            used_[pos] = 1;
            drawn_.push_back(pos);
            selected.push_back(pos_indices_[pos]);

            // Remove the weight of this entry
            for (size_t node = pos + 1; node <= m; node += LowestBit(node)) {
                working_bit_[node] -= pos_weights_[pos];
            }
            remaining_weight -= pos_weights_[pos];
            if (remaining_weight <= 0.0) {
                break;  // No more weight to sample from
            }
        }

        // Copy the changed nodes back (adding the weights again would accumulate rounding errors)
        for (size_t pos : drawn_) {
            used_[pos] = 0;
            for (size_t node = pos + 1; node <= m; node += LowestBit(node)) {
                working_bit_[node] = base_bit_[node];
            }
        }
        return selected;
    }

private:
    static size_t LowestBit(size_t node) {
        return node & (~node + 1);
    }

    /**
     * Smallest position whose cumulative weight (including its own) is >= target
     */
    size_t FindPosition(double target) const {
        const size_t m = pos_indices_.size();
        size_t pos = 0;
        for (size_t step = top_step_; step > 0; step /= 2) {
            const size_t next = pos + step;
            if (next <= m && working_bit_[next] < target) {
                pos = next;
                target -= working_bit_[next];
            }
        }
        return std::min(pos, m - 1);
    }

    /**
     * Move pos to the nearest entry that is not drawn yet; false when every entry is drawn
     */
    bool FindNearestUnused(size_t& pos) const {
        const size_t m = used_.size();
        for (size_t offset = 1; offset < m; offset++) {
            if (pos >= offset && !used_[pos - offset]) {
                pos -= offset;
                return true;
            }
            if (pos + offset < m && !used_[pos + offset]) {
                pos += offset;
                return true;
            }
        }
        return false;
    }

    std::vector<size_t> pos_indices_;   // Rows with a positive weight
    std::vector<double> pos_weights_;   // Their weights
    double total_weight_ = 0.0;
    std::vector<double> base_bit_;      // Fenwick tree (1-indexed) over pos_weights_
    std::vector<double> working_bit_;   // base_bit_ without the entries drawn so far
    std::vector<uint8_t> used_;         // Entries drawn so far
    std::vector<size_t> drawn_;         // The same entries as positions, for the rollback
    size_t top_step_ = 1;               // Largest power of two <= number of entries
};

} // namespace

// ============================================================================
// SCiForest Helper Functions
// ============================================================================

/**
 * Compute variance of a vector of values
 */
static double ComputeVariance(const std::vector<double>& values) {
    if (values.size() <= 1) {
        return 0.0;
    }

    double sum = 0.0;
    size_t count = 0;
    for (double v : values) {
        if (!std::isnan(v)) {
            sum += v;
            count++;
        }
    }

    if (count <= 1) {
        return 0.0;
    }

    double mean = sum / static_cast<double>(count);
    double sq_sum = 0.0;
    for (double v : values) {
        if (!std::isnan(v)) {
            sq_sum += (v - mean) * (v - mean);
        }
    }

    return sq_sum / static_cast<double>(count);
}

/**
 * Compute split gain using variance reduction
 * @param parent_values: Values before split
 * @param left_count: Number of samples going left
 * @param right_count: Number of samples going right
 * @param left_variance: Variance of left partition
 * @param right_variance: Variance of right partition
 * @return Gain score (higher = better split)
 */
static double ComputeSplitGain(
    double parent_variance,
    size_t left_count,
    size_t right_count,
    double left_variance,
    double right_variance
) {
    size_t total = left_count + right_count;
    if (total == 0 || parent_variance <= 0.0) {
        return 0.0;
    }

    // Weighted average of child variances
    double weighted_child_var =
        (static_cast<double>(left_count) * left_variance +
         static_cast<double>(right_count) * right_variance) /
        static_cast<double>(total);

    // Gain = reduction in variance (always non-negative)
    return std::max(0.0, parent_variance - weighted_child_var);
}

/**
 * Generate a single axis-aligned numeric split candidate
 */
static bool GenerateNumericSplitCandidate(
    const std::vector<ColumnData>& data,
    const std::vector<size_t>& sample_indices,
    size_t feature_idx,
    std::mt19937& rng,
    SplitCandidate& candidate,
    TreeBuildScratch& scratch
) {
    const ColumnData& col = data[feature_idx];

    double min_val = std::numeric_limits<double>::max();
    double max_val = std::numeric_limits<double>::lowest();

    for (size_t idx : sample_indices) {
        double val = col.numeric_values[idx];
        if (!std::isnan(val)) {
            min_val = std::min(min_val, val);
            max_val = std::max(max_val, val);
        }
    }

    // If all values identical, can't split
    if (min_val >= max_val) {
        return false;
    }

    // Random split value
    double split_value = SampleBetween(min_val, max_val, rng);

    // Partition samples (value buffers reused across candidates, issue #60)
    candidate.left_indices.clear();
    candidate.right_indices.clear();

    auto& left_values = scratch.left_values;
    auto& right_values = scratch.right_values;
    left_values.clear();
    right_values.clear();

    for (size_t idx : sample_indices) {
        double val = col.numeric_values[idx];
        if (std::isnan(val) || val < split_value) {
            candidate.left_indices.push_back(idx);
            if (!std::isnan(val)) {
                left_values.push_back(val);
            }
        } else {
            candidate.right_indices.push_back(idx);
            right_values.push_back(val);
        }
    }

    // Need both sides non-empty for a valid split
    if (candidate.left_indices.empty() || candidate.right_indices.empty()) {
        return false;
    }

    // Set candidate fields
    candidate.type = FeatureType::NUMERIC;
    candidate.ndim = 1;
    candidate.feature_idx = feature_idx;
    candidate.split_value = split_value;

    // Compute gain
    auto& all_values = scratch.all_values;
    all_values.clear();
    for (size_t idx : sample_indices) {
        double val = col.numeric_values[idx];
        if (!std::isnan(val)) {
            all_values.push_back(val);
        }
    }

    double parent_var = ComputeVariance(all_values);
    double left_var = ComputeVariance(left_values);
    double right_var = ComputeVariance(right_values);

    candidate.gain_score = ComputeSplitGain(
        parent_var, left_values.size(), right_values.size(), left_var, right_var);

    return true;
}

/**
 * Generate a single categorical split candidate
 */
static bool GenerateCategoricalSplitCandidate(
    const std::vector<ColumnData>& data,
    const std::vector<size_t>& sample_indices,
    size_t feature_idx,
    std::mt19937& rng,
    SplitCandidate& candidate
) {
    const ColumnData& col = data[feature_idx];

    // Collect present categories
    std::unordered_set<int> present_categories;
    for (size_t idx : sample_indices) {
        int cat_idx = col.category_indices[idx];
        if (cat_idx >= 0) {
            present_categories.insert(cat_idx);
        }
    }

    // Need at least 2 categories to split
    if (present_categories.size() <= 1) {
        return false;
    }

    // Randomly partition categories. The iteration order of an unordered_set differs between
    // standard libraries, so the categories are sorted before the shuffle.
    std::vector<int> category_list(present_categories.begin(), present_categories.end());
    std::sort(category_list.begin(), category_list.end());
    std::shuffle(category_list.begin(), category_list.end(), rng);

    std::uniform_int_distribution<size_t> k_dist(1, category_list.size() - 1);
    size_t k = k_dist(rng);

    candidate.left_categories.clear();
    for (size_t i = 0; i < k; i++) {
        candidate.left_categories.insert(category_list[i]);
    }

    // Partition samples
    candidate.left_indices.clear();
    candidate.right_indices.clear();

    for (size_t idx : sample_indices) {
        int cat_idx = col.category_indices[idx];
        if (cat_idx < 0 || candidate.left_categories.count(cat_idx)) {
            candidate.left_indices.push_back(idx);
        } else {
            candidate.right_indices.push_back(idx);
        }
    }

    // Need both sides non-empty
    if (candidate.left_indices.empty() || candidate.right_indices.empty()) {
        return false;
    }

    // Set candidate fields
    candidate.type = FeatureType::CATEGORICAL;
    candidate.ndim = 1;
    candidate.feature_idx = feature_idx;

    // For categorical, use a simple gain heuristic based on split balance
    // More balanced splits get lower gain (we want to isolate rare categories)
    double left_frac = static_cast<double>(candidate.left_indices.size()) /
                       static_cast<double>(sample_indices.size());
    double balance = std::min(left_frac, 1.0 - left_frac);

    // Gain: prefer imbalanced splits (isolate minorities faster)
    candidate.gain_score = 1.0 - 2.0 * balance;

    return true;
}

/**
 * Generate a hyperplane split candidate (Extended IF)
 */
static bool GenerateHyperplaneSplitCandidate(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    const std::vector<size_t>& sample_indices,
    size_t effective_ndim,
    CoefType coef_type,
    std::mt19937& rng,
    SplitCandidate& candidate,
    TreeBuildScratch& scratch
) {
    // Select ndim features for the hyperplane (buffer reused, issue #60)
    auto& shuffled_numeric = scratch.shuffled_numeric;
    shuffled_numeric.assign(scratch.numeric_features.begin(), scratch.numeric_features.end());
    std::shuffle(shuffled_numeric.begin(), shuffled_numeric.end(), rng);
    shuffled_numeric.resize(effective_ndim);

    // Compute min/max for each selected feature
    auto& min_vals = scratch.min_vals;
    auto& max_vals = scratch.max_vals;
    min_vals.assign(effective_ndim, 0.0);
    max_vals.assign(effective_ndim, 0.0);
    bool all_constant = true;

    for (size_t i = 0; i < effective_ndim; i++) {
        size_t feat_idx = shuffled_numeric[i];
        const ColumnData& col = data[feat_idx];
        min_vals[i] = std::numeric_limits<double>::max();
        max_vals[i] = std::numeric_limits<double>::lowest();

        for (size_t idx : sample_indices) {
            double val = col.numeric_values[idx];
            if (!std::isnan(val)) {
                min_vals[i] = std::min(min_vals[i], val);
                max_vals[i] = std::max(max_vals[i], val);
            }
        }

        if (max_vals[i] > min_vals[i]) {
            all_constant = false;
        }
    }

    if (all_constant) {
        return false;
    }

    // Generate coefficients
    auto& coefficients = scratch.coefficients;
    coefficients.assign(effective_ndim, 0.0);
    std::normal_distribution<double> normal_dist(0.0, 1.0);

    for (size_t i = 0; i < effective_ndim; i++) {
        if (coef_type == CoefType::Normal) {
            coefficients[i] = normal_dist(rng);
        } else {
            double range = max_vals[i] - min_vals[i];
            if (range > 0) {
                std::uniform_real_distribution<double> coef_dist(-1.0, 1.0);
                coefficients[i] = coef_dist(rng);
            } else {
                coefficients[i] = 1.0;
            }
        }
    }

    // Compute projections
    double min_proj = std::numeric_limits<double>::max();
    double max_proj = std::numeric_limits<double>::lowest();
    auto& projections = scratch.projections;
    projections.resize(sample_indices.size());

    for (size_t s = 0; s < sample_indices.size(); s++) {
        size_t idx = sample_indices[s];
        double proj = 0.0;
        bool has_nan = false;

        for (size_t i = 0; i < effective_ndim; i++) {
            size_t feat_idx = shuffled_numeric[i];
            double val = data[feat_idx].numeric_values[idx];
            if (std::isnan(val)) {
                has_nan = true;
                break;
            }
            proj += coefficients[i] * val;
        }

        if (has_nan) {
            projections[s] = std::numeric_limits<double>::quiet_NaN();
        } else {
            projections[s] = proj;
            min_proj = std::min(min_proj, proj);
            max_proj = std::max(max_proj, proj);
        }
    }

    if (min_proj >= max_proj) {
        return false;
    }

    // Random intercept
    double intercept = SampleBetween(min_proj, max_proj, rng);

    // Partition samples (projection buffers reused, issue #60)
    candidate.left_indices.clear();
    candidate.right_indices.clear();
    auto& left_projs = scratch.left_projs;
    auto& right_projs = scratch.right_projs;
    left_projs.clear();
    right_projs.clear();

    for (size_t s = 0; s < sample_indices.size(); s++) {
        if (std::isnan(projections[s]) || projections[s] < intercept) {
            candidate.left_indices.push_back(sample_indices[s]);
            if (!std::isnan(projections[s])) {
                left_projs.push_back(projections[s]);
            }
        } else {
            candidate.right_indices.push_back(sample_indices[s]);
            right_projs.push_back(projections[s]);
        }
    }

    if (candidate.left_indices.empty() || candidate.right_indices.empty()) {
        return false;
    }

    // Set candidate fields
    candidate.type = FeatureType::NUMERIC;
    candidate.ndim = static_cast<uint8_t>(effective_ndim);

    candidate.hyperplane_features.resize(effective_ndim);
    for (size_t i = 0; i < effective_ndim; i++) {
        candidate.hyperplane_features[i] = static_cast<uint16_t>(shuffled_numeric[i]);
    }
    candidate.hyperplane_coefficients = coefficients;
    candidate.hyperplane_intercept = intercept;

    // Compute gain based on projection variance reduction
    auto& all_projs = scratch.all_projs;
    all_projs.clear();
    for (size_t s = 0; s < projections.size(); s++) {
        if (!std::isnan(projections[s])) {
            all_projs.push_back(projections[s]);
        }
    }

    double parent_var = ComputeVariance(all_projs);
    double left_var = ComputeVariance(left_projs);
    double right_var = ComputeVariance(right_projs);

    candidate.gain_score = ComputeSplitGain(
        parent_var, left_projs.size(), right_projs.size(), left_var, right_var);

    return true;
}

// ============================================================================
// IsolationTree Implementation
// ============================================================================

void IsolationTree::BuildTree(
    const std::vector<std::vector<double>>& data,
    const std::vector<size_t>& sample_indices,
    size_t current_depth,
    size_t max_depth,
    std::mt19937& rng
) {
    BuildNumericNode([&data](size_t row, size_t feature) { return data[row][feature]; }, data[0].size(),
                     sample_indices, current_depth, max_depth, rng);
}

void IsolationTree::BuildTreeFlat(
    const std::vector<double>& flat_data,
    size_t n_features,
    const std::vector<size_t>& sample_indices,
    size_t current_depth,
    size_t max_depth,
    std::mt19937& rng
) {
    BuildNumericNode(
        [&flat_data, n_features](size_t row, size_t feature) { return flat_data[row * n_features + feature]; },
        n_features, sample_indices, current_depth, max_depth, rng);
}

template <class VALUE_AT>
void IsolationTree::BuildNumericNode(
    const VALUE_AT& value_at,
    size_t n_features,
    const std::vector<size_t>& sample_indices,
    size_t current_depth,
    size_t max_depth,
    std::mt19937& rng
) {
    // Root call of a (re)build: drop any state from a previous build
    if (current_depth == 0) {
        nodes_.clear();
        root_idx_ = 0;
    }

    size_t n_samples = sample_indices.size();

    // Terminal conditions: leaf node
    if (n_samples <= 1 || current_depth >= max_depth) {
        IsoNode leaf;
        leaf.is_leaf = true;
        leaf.feature_type = FeatureType::NUMERIC;
        leaf.depth = static_cast<uint16_t>(current_depth);
        leaf.leaf_size = n_samples;  // Store for path length adjustment
        nodes_.push_back(std::move(leaf));
        return;
    }

    // Randomly select feature to split on
    std::uniform_int_distribution<size_t> feat_dist(0, n_features - 1);
    size_t split_feature = feat_dist(rng);

    // Find min/max values of selected feature in sample
    double min_val = std::numeric_limits<double>::max();
    double max_val = std::numeric_limits<double>::lowest();

    for (size_t idx : sample_indices) {
        double val = value_at(idx, split_feature);
        if (!std::isnan(val)) {
            min_val = std::min(min_val, val);
            max_val = std::max(max_val, val);
        }
    }

    // If all values identical (or all NaN), create leaf
    if (min_val >= max_val) {
        IsoNode leaf;
        leaf.is_leaf = true;
        leaf.feature_type = FeatureType::NUMERIC;
        leaf.depth = static_cast<uint16_t>(current_depth);
        leaf.leaf_size = n_samples;  // Store for path length adjustment
        nodes_.push_back(std::move(leaf));
        return;
    }

    // Random split value between min and max
    double split_value = SampleBetween(min_val, max_val, rng);

    // Partition samples into left and right
    std::vector<size_t> left_indices, right_indices;
    for (size_t idx : sample_indices) {
        double val = value_at(idx, split_feature);
        if (std::isnan(val)) {
            // Treat NaN as going left (arbitrary choice)
            left_indices.push_back(idx);
        } else if (val < split_value) {
            left_indices.push_back(idx);
        } else {
            right_indices.push_back(idx);
        }
    }

    // Create internal node
    size_t node_idx = nodes_.size();
    IsoNode node;
    node.is_leaf = false;
    node.feature_type = FeatureType::NUMERIC;
    node.feature_idx = static_cast<uint16_t>(split_feature);
    node.split_value = split_value;
    node.depth = static_cast<uint16_t>(current_depth);
    nodes_.push_back(std::move(node));

    // Recursively build left subtree
    nodes_[node_idx].left_child = static_cast<int32_t>(nodes_.size());
    BuildNumericNode(value_at, n_features, left_indices, current_depth + 1, max_depth, rng);

    // Recursively build right subtree
    nodes_[node_idx].right_child = static_cast<int32_t>(nodes_.size());
    BuildNumericNode(value_at, n_features, right_indices, current_depth + 1, max_depth, rng);
}

double IsolationTree::ComputePathLength(const std::vector<double>& point) const {
    if (nodes_.empty()) {
        return 0.0;
    }
    return ComputePathLengthRecursive(0, point, 0);
}

double IsolationTree::ComputePathLengthRecursive(
    size_t node_idx,
    const std::vector<double>& point,
    size_t current_depth
) const {
    const IsoNode& node = nodes_[node_idx];

    // Terminal node: return current depth + adjustment for leaf size
    if (node.is_leaf) {
        return LeafPathLength(current_depth, node.leaf_size);
    }

    // Internal node: traverse based on feature value
    double val = point[node.feature_idx];

    // Treat NaN as going left (arbitrary but consistent)
    if (std::isnan(val)) {
        return ComputePathLengthRecursive(node.left_child, point, current_depth + 1);
    }

    if (val < node.split_value) {
        return ComputePathLengthRecursive(node.left_child, point, current_depth + 1);
    } else {
        return ComputePathLengthRecursive(node.right_child, point, current_depth + 1);
    }
}

// ============================================================================
// IsolationTree Mixed-Type Implementation
// ============================================================================

void IsolationTree::BuildTreeMixed(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    const std::vector<size_t>& sample_indices,
    size_t current_depth,
    size_t max_depth,
    std::mt19937& rng,
    size_t ndim,
    CoefType coef_type,
    size_t ntry,
    double prob_pick_avg_gain
) {
    // Root call of a (re)build: drop any state from a previous build
    if (current_depth == 0) {
        nodes_.clear();
        root_idx_ = 0;
    }

    // The numeric-feature partition depends only on column_info, so it is
    // computed once per tree; the scratch value buffers are reused across all
    // split candidates of all nodes (issue #60).
    TreeBuildScratch scratch;
    for (size_t i = 0; i < data.size(); i++) {
        if (column_info[i].type == FeatureType::NUMERIC) {
            scratch.numeric_features.push_back(i);
        }
    }

    BuildTreeMixedNode(data, column_info, sample_indices, current_depth, max_depth, rng,
                       ndim, coef_type, ntry, prob_pick_avg_gain, scratch);
}

void IsolationTree::BuildTreeMixedNode(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    const std::vector<size_t>& sample_indices,
    size_t current_depth,
    size_t max_depth,
    std::mt19937& rng,
    size_t ndim,
    CoefType coef_type,
    size_t ntry,
    double prob_pick_avg_gain,
    TreeBuildScratch& scratch
) {
    size_t n_samples = sample_indices.size();
    size_t n_features = data.size();

    // Terminal conditions: leaf node
    if (n_samples <= 1 || current_depth >= max_depth) {
        IsoNode leaf;
        leaf.is_leaf = true;
        leaf.depth = static_cast<uint16_t>(current_depth);
        leaf.leaf_size = n_samples;
        nodes_.push_back(std::move(leaf));
        return;
    }

    // Extended IF (ndim > 1): use hyperplane splits for numeric features only
    size_t effective_ndim = std::min(ndim, scratch.numeric_features.size());
    bool use_hyperplane = (effective_ndim > 1 && scratch.numeric_features.size() >= 2);

    // Generate ntry split candidates
    std::vector<SplitCandidate> candidates;
    candidates.reserve(ntry);

    for (size_t t = 0; t < ntry; t++) {
        SplitCandidate candidate;
        bool success = false;

        if (use_hyperplane) {
            // Extended IF: hyperplane split
            success = GenerateHyperplaneSplitCandidate(
                data, column_info, sample_indices,
                effective_ndim, coef_type, rng, candidate, scratch);
        } else {
            // Standard axis-aligned split: randomly select feature
            std::uniform_int_distribution<size_t> feat_dist(0, n_features - 1);
            size_t split_feature = feat_dist(rng);

            if (column_info[split_feature].type == FeatureType::NUMERIC) {
                success = GenerateNumericSplitCandidate(
                    data, sample_indices, split_feature, rng, candidate, scratch);
            } else {
                success = GenerateCategoricalSplitCandidate(
                    data, sample_indices, split_feature, rng, candidate);
            }
        }

        if (success) {
            candidates.push_back(std::move(candidate));
        }
    }

    // If no valid candidates, create leaf
    if (candidates.empty()) {
        IsoNode leaf;
        leaf.is_leaf = true;
        leaf.depth = static_cast<uint16_t>(current_depth);
        leaf.leaf_size = n_samples;
        nodes_.push_back(std::move(leaf));
        return;
    }

    // Select candidate: either best gain or random
    size_t selected_idx = 0;

    if (candidates.size() > 1 && prob_pick_avg_gain > 0.0) {
        std::uniform_real_distribution<double> prob_dist(0.0, 1.0);
        if (prob_dist(rng) < prob_pick_avg_gain) {
            // Select candidate with highest gain
            double best_gain = candidates[0].gain_score;
            for (size_t i = 1; i < candidates.size(); i++) {
                if (candidates[i].gain_score > best_gain) {
                    best_gain = candidates[i].gain_score;
                    selected_idx = i;
                }
            }
        } else {
            // Random selection
            std::uniform_int_distribution<size_t> idx_dist(0, candidates.size() - 1);
            selected_idx = idx_dist(rng);
        }
    } else if (candidates.size() > 1) {
        // Random selection when prob_pick_avg_gain == 0
        std::uniform_int_distribution<size_t> idx_dist(0, candidates.size() - 1);
        selected_idx = idx_dist(rng);
    }

    const SplitCandidate& selected = candidates[selected_idx];

    // Create internal node based on selected candidate
    size_t node_idx = nodes_.size();
    IsoNode node;
    node.is_leaf = false;
    node.depth = static_cast<uint16_t>(current_depth);

    if (selected.ndim > 1) {
        // Hyperplane split
        node.split_ndim = selected.ndim;
        node.split_feature_indices = selected.hyperplane_features;
        node.split_coefficients = selected.hyperplane_coefficients;
        node.split_intercept = selected.hyperplane_intercept;
    } else if (selected.type == FeatureType::NUMERIC) {
        // Numeric axis-aligned split
        node.feature_type = FeatureType::NUMERIC;
        node.feature_idx = static_cast<uint16_t>(selected.feature_idx);
        node.split_value = selected.split_value;
        node.split_ndim = 1;
    } else {
        // Categorical split
        node.feature_type = FeatureType::CATEGORICAL;
        node.feature_idx = static_cast<uint16_t>(selected.feature_idx);
        node.left_categories = selected.left_categories;
        node.split_ndim = 1;
    }

    nodes_.push_back(std::move(node));

    // Recursively build subtrees
    nodes_[node_idx].left_child = static_cast<int32_t>(nodes_.size());
    BuildTreeMixedNode(data, column_info, selected.left_indices, current_depth + 1,
                       max_depth, rng, ndim, coef_type, ntry, prob_pick_avg_gain, scratch);

    nodes_[node_idx].right_child = static_cast<int32_t>(nodes_.size());
    BuildTreeMixedNode(data, column_info, selected.right_indices, current_depth + 1,
                       max_depth, rng, ndim, coef_type, ntry, prob_pick_avg_gain, scratch);
}

double IsolationTree::ComputePathLengthMixed(
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices,
    const std::vector<ColumnInfo>& column_info
) const {
    if (nodes_.empty()) {
        return 0.0;
    }
    return ComputePathLengthMixedRecursive(0, numeric_values, category_indices, column_info, 0);
}

double IsolationTree::ComputePathLengthMixedRecursive(
    size_t node_idx,
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices,
    const std::vector<ColumnInfo>& column_info,
    size_t current_depth
) const {
    const IsoNode& node = nodes_[node_idx];

    // Terminal node: return current depth + adjustment for leaf size
    if (node.is_leaf) {
        return LeafPathLength(current_depth, node.leaf_size);
    }

    // Check if this is a hyperplane split (ndim > 1)
    if (node.split_ndim > 1 && !node.split_coefficients.empty()) {
        // Hyperplane split: compute dot product and compare to intercept
        double projection = 0.0;
        bool has_nan = false;

        for (size_t i = 0; i < node.split_coefficients.size(); i++) {
            size_t feat_idx = node.split_feature_indices[i];
            double val = numeric_values[feat_idx];
            if (std::isnan(val)) {
                has_nan = true;
                break;
            }
            projection += node.split_coefficients[i] * val;
        }

        // NaN or projection < intercept -> go left
        if (has_nan || projection < node.split_intercept) {
            return ComputePathLengthMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info, current_depth + 1);
        } else {
            return ComputePathLengthMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info, current_depth + 1);
        }
    }

    // Axis-aligned split (ndim == 1)
    size_t feat_idx = node.feature_idx;

    if (node.feature_type == FeatureType::NUMERIC) {
        // Numeric split: compare value to threshold
        double val = numeric_values[feat_idx];

        if (std::isnan(val) || val < node.split_value) {
            return ComputePathLengthMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info, current_depth + 1);
        } else {
            return ComputePathLengthMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info, current_depth + 1);
        }
    } else {
        // Categorical split: check category membership
        int cat_idx = category_indices[feat_idx];

        // Unknown/NULL or in left subset -> go left
        if (cat_idx < 0 || node.left_categories.count(cat_idx)) {
            return ComputePathLengthMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info, current_depth + 1);
        } else {
            return ComputePathLengthMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info, current_depth + 1);
        }
    }
}

// ============================================================================
// IsolationTree Density Scoring Implementation
// ============================================================================

double IsolationTree::ComputeDensityScoreMixed(
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices,
    const std::vector<ColumnInfo>& column_info,
    size_t total_samples,
    double total_volume
) const {
    if (nodes_.empty() || total_samples == 0 || total_volume <= 0.0) {
        return 0.0;
    }
    return ComputeDensityScoreMixedRecursive(0, numeric_values, category_indices, column_info);
}

double IsolationTree::ComputeDensityScoreMixedRecursive(
    size_t node_idx,
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices,
    const std::vector<ColumnInfo>& column_info
) const {
    const IsoNode& node = nodes_[node_idx];

    // Terminal node: return log density based on node's sample fraction and volume fraction
    if (node.is_leaf) {
        // For density scoring, we use the leaf_size as an indicator
        // Higher leaf_size at same depth = higher density = more normal
        // The score represents relative density (log scale)
        // Note: Actual volume bounds would be tracked in nodes for precise calculation
        // This simplified version uses leaf_size as proxy
        if (node.leaf_size <= 1) {
            return 0.0;  // Isolated point - neutral density
        }
        // Higher leaf_size means denser region = lower anomaly
        return std::log(static_cast<double>(node.leaf_size));
    }

    // Traverse to appropriate child based on split type
    if (node.split_ndim > 1 && !node.split_coefficients.empty()) {
        // Hyperplane split
        double projection = 0.0;
        bool has_nan = false;

        for (size_t i = 0; i < node.split_coefficients.size(); i++) {
            size_t feat_idx = node.split_feature_indices[i];
            double val = numeric_values[feat_idx];
            if (std::isnan(val)) {
                has_nan = true;
                break;
            }
            projection += node.split_coefficients[i] * val;
        }

        if (has_nan || projection < node.split_intercept) {
            return ComputeDensityScoreMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info);
        } else {
            return ComputeDensityScoreMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info);
        }
    }

    // Axis-aligned split
    size_t feat_idx = node.feature_idx;

    if (node.feature_type == FeatureType::NUMERIC) {
        double val = numeric_values[feat_idx];
        if (std::isnan(val) || val < node.split_value) {
            return ComputeDensityScoreMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info);
        } else {
            return ComputeDensityScoreMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info);
        }
    } else {
        int cat_idx = category_indices[feat_idx];
        if (cat_idx < 0 || node.left_categories.count(cat_idx)) {
            return ComputeDensityScoreMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info);
        } else {
            return ComputeDensityScoreMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info);
        }
    }
}

double IsolationTree::ComputeAdjDepthMixed(
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices,
    const std::vector<ColumnInfo>& column_info
) const {
    if (nodes_.empty()) {
        return 0.0;
    }
    return ComputeAdjDepthMixedRecursive(0, numeric_values, category_indices, column_info, 0.0);
}

double IsolationTree::ComputeAdjDepthMixedRecursive(
    size_t node_idx,
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices,
    const std::vector<ColumnInfo>& column_info,
    double accumulated_depth
) const {
    const IsoNode& node = nodes_[node_idx];

    // Terminal node
    if (node.is_leaf) {
        // Adjustment for leaves with multiple samples
        return accumulated_depth + IsolationForest::AveragePathLength(node.leaf_size);
    }

    // For adjusted depth, each split contributes between 0 and 2 based on density
    // Formula: d = 2 / (1 + 1/(2p)) where p = (n_s/n_t) / (r_s/r_t)
    // Simplified: use 1.0 as base contribution (same as standard depth)
    // This is a simplified implementation; full version would track volume changes
    double depth_contribution = 1.0;

    // Traverse to appropriate child
    if (node.split_ndim > 1 && !node.split_coefficients.empty()) {
        double projection = 0.0;
        bool has_nan = false;

        for (size_t i = 0; i < node.split_coefficients.size(); i++) {
            size_t feat_idx = node.split_feature_indices[i];
            double val = numeric_values[feat_idx];
            if (std::isnan(val)) {
                has_nan = true;
                break;
            }
            projection += node.split_coefficients[i] * val;
        }

        if (has_nan || projection < node.split_intercept) {
            return ComputeAdjDepthMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info, accumulated_depth + depth_contribution);
        } else {
            return ComputeAdjDepthMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info, accumulated_depth + depth_contribution);
        }
    }

    size_t feat_idx = node.feature_idx;

    if (node.feature_type == FeatureType::NUMERIC) {
        double val = numeric_values[feat_idx];
        if (std::isnan(val) || val < node.split_value) {
            return ComputeAdjDepthMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info, accumulated_depth + depth_contribution);
        } else {
            return ComputeAdjDepthMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info, accumulated_depth + depth_contribution);
        }
    } else {
        int cat_idx = category_indices[feat_idx];
        if (cat_idx < 0 || node.left_categories.count(cat_idx)) {
            return ComputeAdjDepthMixedRecursive(node.left_child, numeric_values,
                category_indices, column_info, accumulated_depth + depth_contribution);
        } else {
            return ComputeAdjDepthMixedRecursive(node.right_child, numeric_values,
                category_indices, column_info, accumulated_depth + depth_contribution);
        }
    }
}

// ============================================================================
// IsolationForest Implementation
// ============================================================================

double IsolationForest::AveragePathLength(size_t n) {
    if (n <= 1) return 0.0;
    if (n == 2) return 1.0;

    // Formula: 2 * H(n-1) - (2 * (n-1) / n) with the harmonic number H(k) = 1 + 1/2 + ... + 1/k.
    // The approximation H(k) = ln(k) + gamma is too small by about 1/(2k). That matters for the
    // small leaves most points end in (0.15 instead of c(2) = 1), so those take H from a table.
    static constexpr size_t MAX_EXACT_SIZE = 64;
    static const std::array<double, MAX_EXACT_SIZE> HARMONIC = []() {
        std::array<double, MAX_EXACT_SIZE> table {};
        for (size_t k = 1; k < MAX_EXACT_SIZE; k++) {
            table[k] = table[k - 1] + 1.0 / static_cast<double>(k);
        }
        return table;
    }();
    const double harmonic = n <= MAX_EXACT_SIZE
        ? HARMONIC[n - 1]
        : std::log(static_cast<double>(n - 1)) + 0.5772156649015328606;
    return 2.0 * harmonic - (2.0 * static_cast<double>(n - 1) / static_cast<double>(n));
}

void IsolationForest::ClearCompactTrees() {
    compact_nodes_.clear();
    compact_tree_roots_.clear();
    has_compact_trees_ = false;
}

void IsolationForest::CompileCompactTrees() {
    static_assert(sizeof(CompactIsoNode) == 24, "CompactIsoNode must stay compact");
    ClearCompactTrees();

    size_t total_nodes = 0;
    for (const auto& tree : trees_) {
        if (tree.GetNodeCount() == 0) {
            return;
        }
        total_nodes += tree.GetNodeCount();
    }
    if (total_nodes > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
        return;  // Not addressable with 32-bit children: score through the IsoNode trees
    }

    compact_nodes_.reserve(total_nodes);
    compact_tree_roots_.reserve(trees_.size());
    for (const auto& tree : trees_) {
        const int32_t root = static_cast<int32_t>(compact_nodes_.size());
        compact_tree_roots_.push_back(root);
        for (const IsoNode& node : tree.GetNodes()) {
            CompactIsoNode compact {};
            compact.is_leaf = node.is_leaf ? 1 : 0;
            if (node.is_leaf) {
                compact.split_or_path = LeafPathLength(node.depth, node.leaf_size);
                compact.left_child = -1;
                compact.right_child = -1;
            } else {
                compact.split_or_path = node.split_value;
                compact.left_child = root + node.left_child;
                compact.right_child = root + node.right_child;
                compact.feature_idx = node.feature_idx;
            }
            compact_nodes_.push_back(compact);
        }
    }
    has_compact_trees_ = true;
}

template <class VALUE_OF>
double IsolationForest::CompactPathLengthSum(const VALUE_OF& value_of) const {
    double sum_path_length = 0.0;
    for (int32_t root : compact_tree_roots_) {
        const CompactIsoNode* node = &compact_nodes_[root];
        while (!node->is_leaf) {
            const double val = value_of(node->feature_idx);
            // NaN goes left, as in IsolationTree::ComputePathLength
            const bool goes_left = std::isnan(val) || val < node->split_or_path;
            node = &compact_nodes_[goes_left ? node->left_child : node->right_child];
        }
        sum_path_length += node->split_or_path;
    }
    return sum_path_length;
}

double IsolationForest::DepthScore(double sum_path_length) const {
    double avg_path_length = sum_path_length / static_cast<double>(trees_.size());

    // Normalize by average path length for random BST
    // Use actual_sample_size_ (the size actually used during training)
    double c = AveragePathLength(actual_sample_size_);
    if (c == 0.0) {
        return 0.0;
    }

    // Anomaly score: 2^(-avg_path_length / c)
    // Range: [0, 1], where 1 = anomaly, 0 = inlier
    return std::pow(2.0, -avg_path_length / c);
}

/**
 * Validate the feature count of numeric data
 */
static void ValidateFeatureCount(size_t n_features, const std::string& function_name) {
    if (n_features == 0) {
        throw std::invalid_argument(function_name + ": rows must contain at least one feature");
    }
    if (n_features > std::numeric_limits<uint16_t>::max()) {
        throw std::invalid_argument(function_name + ": too many features (maximum 65535)");
    }
}

/**
 * Validate that a row-major matrix holds n_points rows of n_features (>= 1) values
 */
static void ValidateFlatShape(size_t n_values, size_t n_points, size_t n_features, const std::string& function_name) {
    // Not n_points * n_features, which could wrap around
    if (n_values % n_features != 0 || n_values / n_features != n_points) {
        throw std::invalid_argument(function_name + ": flat_data must hold n_points * n_features values");
    }
}

template <class BUILD_TREE>
void IsolationForest::FitNumeric(size_t n_rows, size_t n_features, const BUILD_TREE& build_tree) {
    // Reset all model state so a refit behaves exactly like a freshly
    // constructed forest with the same parameters.
    rng_.seed(static_cast<std::mt19937::result_type>(seed_));
    trees_.assign(n_trees_, IsolationTree());
    ClearCompactTrees();
    is_mixed_type_ = false;
    column_info_.clear();
    sample_weights_.clear();
    total_volume_ = 0.0;

    n_features_ = n_features;

    // Ensure sample_size doesn't exceed data size
    actual_sample_size_ = std::min(sample_size_, n_rows);
    const size_t max_depth = MaxTreeDepth(actual_sample_size_);

    for (auto& tree : trees_) {
        if (interrupt_check_) {
            interrupt_check_();
        }
        build_tree(tree, UniformSample(n_rows, actual_sample_size_, rng_), max_depth);
    }
    CompileCompactTrees();
}

void IsolationForest::Fit(const std::vector<std::vector<double>>& data) {
    if (data.empty()) {
        return;
    }

    // Validate input shape at the public API boundary
    const size_t n_features = data[0].size();
    ValidateFeatureCount(n_features, "IsolationForest::Fit");
    for (const auto& row : data) {
        if (row.size() != n_features) {
            throw std::invalid_argument(
                "IsolationForest::Fit: all rows must have the same number of features");
        }
    }

    FitNumeric(data.size(), n_features,
               [&](IsolationTree& tree, const std::vector<size_t>& sample_indices, size_t max_depth) {
                   tree.BuildTree(data, sample_indices, 0, max_depth, rng_);
               });
}

void IsolationForest::FitFlat(const std::vector<double>& flat_data, size_t n_points, size_t n_features) {
    ValidateFeatureCount(n_features, "IsolationForest::FitFlat");
    ValidateFlatShape(flat_data.size(), n_points, n_features, "IsolationForest::FitFlat");
    if (n_points == 0) {
        return;
    }

    FitNumeric(n_points, n_features,
               [&](IsolationTree& tree, const std::vector<size_t>& sample_indices, size_t max_depth) {
                   tree.BuildTreeFlat(flat_data, n_features, sample_indices, 0, max_depth, rng_);
               });
}

void IsolationForest::ValidateNumericPoint(size_t n_values) const {
    if (is_mixed_type_) {
        throw std::invalid_argument(
            "IsolationForest::Score: forest was fitted on mixed-type data; use ScoreMixed");
    }
    if (n_values != n_features_) {
        throw std::invalid_argument(
            "IsolationForest::Score: point width does not match the fitted feature count");
    }
}

template <class MAKE_SCORER>
std::vector<double> IsolationForest::ScoreRows(size_t n_rows, const MAKE_SCORER& make_scorer) const {
    // Below this size starting threads costs more than it saves
    static constexpr size_t MIN_PARALLEL_ROWS = 8192;
    static constexpr size_t CHUNK_ROWS = 4096;

    std::vector<double> scores(n_rows);
    const auto score_range = [&](const auto& scorer, size_t begin, size_t end, const std::function<void()>& check) {
        for (size_t row = begin; row < end; row++) {
            if (check && row % INTERRUPT_CHECK_ROWS == 0) {
                check();
            }
            scores[row] = scorer(row);
        }
    };

    size_t n_threads = 1;
    if (n_rows >= MIN_PARALLEL_ROWS) {
        n_threads = std::min(ResolveThreadCount(max_threads_), (n_rows + CHUNK_ROWS - 1) / CHUNK_ROWS);
    }
    if (n_threads <= 1) {
        score_range(make_scorer(), 0, n_rows, interrupt_check_);
        return scores;
    }

    std::atomic<size_t> next_row{0};
    RunWorkers(n_threads, interrupt_check_, [&](size_t, const std::function<void()>& check) {
        const auto scorer = make_scorer();
        for (size_t begin = next_row.fetch_add(CHUNK_ROWS); begin < n_rows; begin = next_row.fetch_add(CHUNK_ROWS)) {
            score_range(scorer, begin, std::min(n_rows, begin + CHUNK_ROWS), check);
        }
    });
    return scores;
}

double IsolationForest::Score(const std::vector<double>& point) const {
    if (trees_.empty()) {
        return 0.0;
    }

    ValidateNumericPoint(point.size());

    if (has_compact_trees_) {
        return DepthScore(CompactPathLengthSum([&point](size_t feature) { return point[feature]; }));
    }
    double sum_path_length = 0.0;
    for (const auto& tree : trees_) {
        sum_path_length += tree.ComputePathLength(point);
    }
    return DepthScore(sum_path_length);
}

std::vector<double> IsolationForest::ScoreBatch(
    const std::vector<std::vector<double>>& data
) const {
    return ScoreRows(data.size(), [&]() { return [&](size_t row) { return Score(data[row]); }; });
}

std::vector<double> IsolationForest::ScoreBatchFlat(
    const std::vector<double>& flat_data,
    size_t n_points,
    size_t n_features
) const {
    ValidateFeatureCount(n_features, "IsolationForest::ScoreBatchFlat");
    ValidateFlatShape(flat_data.size(), n_points, n_features, "IsolationForest::ScoreBatchFlat");
    if (n_points == 0 || trees_.empty()) {
        return std::vector<double>(n_points, 0.0);
    }
    ValidateNumericPoint(n_features);

    if (has_compact_trees_) {
        return ScoreRows(n_points, [&]() {
            return [&](size_t row) {
                const double* point = flat_data.data() + row * n_features;
                return DepthScore(CompactPathLengthSum([point](size_t feature) { return point[feature]; }));
            };
        });
    }
    // Forest too large for the compact trees: traverse the trees with one point buffer per thread
    return ScoreRows(n_points, [&]() {
        auto point = std::make_shared<std::vector<double>>(n_features);
        return [&, point](size_t row) {
            const auto begin = flat_data.begin() + static_cast<std::ptrdiff_t>(row * n_features);
            point->assign(begin, begin + static_cast<std::ptrdiff_t>(n_features));
            return Score(*point);
        };
    });
}

// Relative tolerance under which two anomaly scores count as tied. Identical
// points get bit-identical scores; the tolerance only absorbs rounding noise.
static constexpr double SCORE_TIE_TOLERANCE = 1e-9;

static bool ScoresTie(double a, double b) {
    return std::fabs(a - b) <= SCORE_TIE_TOLERANCE * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
}

bool IsolationForest::IsAnomaly(double score, double threshold) {
    if (std::isinf(threshold)) {
        return false;
    }
    return score >= threshold || ScoresTie(score, threshold);
}

double IsolationForest::ComputeThreshold(const std::vector<double>& scores) const {
    const double no_anomalies = std::numeric_limits<double>::infinity();
    if (scores.empty()) {
        return no_anomalies;
    }

    auto sorted_scores = scores;
    std::sort(sorted_scores.begin(), sorted_scores.end());
    const size_t n = sorted_scores.size();

    // Constant / uniform data: every score is equal, there is nothing to single out
    if (ScoresTie(sorted_scores.front(), sorted_scores.back())) {
        return no_anomalies;
    }

    // The (1 - contamination) quantile sits at position p * (n - 1); the k rows
    // above it are the ones the contamination selects.
    double position = (1.0 - contamination_) * static_cast<double>(n - 1);
    size_t idx = std::min(static_cast<size_t>(std::floor(position)), n - 1);
    size_t k = (n - 1) - idx;
    if (k == 0) {
        return no_anomalies;
    }

    const double cut_score = sorted_scores[idx];
    const double top_score = sorted_scores[n - 1];
    if (ScoresTie(cut_score, top_score)) {
        // The cut lies inside the tied group holding the highest score
        // (identical outliers at the top): flag that whole group, even beyond
        // contamination * n.
        return top_score;
    }
    // Otherwise the strict rule: only scores above the cut score (and not tied
    // with it) are anomalies, so a tie among ordinary values at the cut is not
    // flagged. The threshold is the lowest such score.
    for (size_t j = idx + 1; j < n; ++j) {
        if (!ScoresTie(sorted_scores[j], cut_score)) {
            return sorted_scores[j];
        }
    }
    return no_anomalies;  // unreachable: the top score does not tie with the cut
}

// ============================================================================
// IsolationForest Mixed-Type Implementation
// ============================================================================

std::vector<size_t> IsolationForest::WeightedSample(
    const std::vector<double>& weights,
    size_t sample_size,
    std::mt19937& rng
) {
    return WeightedSampler(weights).Draw(sample_size, rng, nullptr);
}

void IsolationForest::FitMixed(
    const std::vector<ColumnData>& data,
    const std::vector<ColumnInfo>& column_info,
    const std::vector<double>& sample_weights
) {
    // Validate input shape at the public API boundary
    if (data.size() != column_info.size()) {
        throw std::invalid_argument(
            "IsolationForest::FitMixed: data and column_info must have the same number of columns");
    }
    if (data.empty() || data[0].size() == 0) {
        return;
    }
    if (data.size() > std::numeric_limits<uint16_t>::max()) {
        throw std::invalid_argument(
            "IsolationForest::FitMixed: too many columns (maximum 65535)");
    }
    if (ndim_ > std::numeric_limits<uint8_t>::max()) {
        throw std::invalid_argument(
            "IsolationForest::FitMixed: ndim exceeds the supported maximum (255)");
    }

    size_t n_rows = data[0].size();
    for (size_t col = 0; col < data.size(); col++) {
        if (data[col].type != column_info[col].type) {
            throw std::invalid_argument(
                "IsolationForest::FitMixed: column type mismatch between data and column_info");
        }
        if (data[col].size() != n_rows) {
            throw std::invalid_argument(
                "IsolationForest::FitMixed: all columns must have the same number of rows");
        }
    }

    // Reset all model state so a refit behaves exactly like a freshly
    // constructed forest with the same parameters.
    rng_.seed(static_cast<std::mt19937::result_type>(seed_));
    trees_.assign(n_trees_, IsolationTree());
    ClearCompactTrees();
    total_volume_ = 0.0;

    n_features_ = data.size();
    column_info_ = column_info;
    is_mixed_type_ = true;
    sample_weights_ = sample_weights;

    // Validate sample weights if provided
    if (!sample_weights_.empty()) {
        if (sample_weights_.size() != n_rows) {
            throw std::invalid_argument("sample_weights size must match data size");
        }
        for (double weight : sample_weights_) {
            ValidateSampleWeight(weight);
        }
    }

    // Compute total volume for density scoring (product of numeric ranges)
    total_volume_ = 1.0;
    for (size_t col = 0; col < n_features_; col++) {
        if (column_info[col].type == FeatureType::NUMERIC) {
            double min_val = std::numeric_limits<double>::max();
            double max_val = std::numeric_limits<double>::lowest();
            for (size_t row = 0; row < n_rows; row++) {
                double val = data[col].numeric_values[row];
                if (!std::isnan(val)) {
                    min_val = std::min(min_val, val);
                    max_val = std::max(max_val, val);
                }
            }
            double range = max_val - min_val;
            if (range > 0) {
                total_volume_ *= range;
            }
        }
        // Note: Categorical columns don't contribute to volume in the standard density formula
        // They are handled via category probability adjustments if needed
    }

    // Ensure sample_size doesn't exceed data size
    actual_sample_size_ = std::min(sample_size_, n_rows);

    const size_t max_depth = MaxTreeDepth(actual_sample_size_);

    // The weighted sampler is built once and shared by all trees
    WeightedSampler weighted_sampler(sample_weights_);

    // Build all trees
    for (size_t t = 0; t < n_trees_; t++) {
        if (interrupt_check_) {
            interrupt_check_();
        }
        std::vector<size_t> sample_indices;

        if (sample_weights_.empty()) {
            // Uniform sampling
            sample_indices = UniformSample(n_rows, actual_sample_size_, rng_);
        } else {
            // Weighted sampling
            sample_indices = weighted_sampler.Draw(actual_sample_size_, rng_, interrupt_check_);
        }

        // Build tree with mixed-type support (pass ndim, coef_type, ntry, prob_pick_avg_gain)
        trees_[t].BuildTreeMixed(data, column_info, sample_indices, 0, max_depth, rng_,
                                 ndim_, coef_type_, ntry_, prob_pick_avg_gain_);
    }

    // Depth scoring over axis-aligned numeric splits has a compact representation
    const bool all_numeric = std::all_of(column_info_.begin(), column_info_.end(), [](const ColumnInfo& column) {
        return column.type == FeatureType::NUMERIC;
    });
    if (scoring_metric_ == ScoringMetric::Depth && ndim_ == 1 && all_numeric) {
        CompileCompactTrees();
    }
}

double IsolationForest::ScoreMixed(
    const std::vector<double>& numeric_values,
    const std::vector<int>& category_indices
) const {
    if (trees_.empty()) {
        return 0.0;
    }

    if (!is_mixed_type_) {
        throw std::invalid_argument(
            "IsolationForest::ScoreMixed: forest was fitted on numeric-only data; use Score");
    }
    if (numeric_values.size() != n_features_ || category_indices.size() != n_features_) {
        throw std::invalid_argument(
            "IsolationForest::ScoreMixed: point width does not match the fitted column count");
    }

    if (scoring_metric_ == ScoringMetric::Density) {
        // Density scoring: use geometric mean of density scores
        double sum_log_density = 0.0;
        for (const auto& tree : trees_) {
            double log_density = tree.ComputeDensityScoreMixed(
                numeric_values, category_indices, column_info_,
                actual_sample_size_, total_volume_);
            sum_log_density += log_density;
        }
        // Geometric mean via log: exp(mean(log(x)))
        double avg_log_density = sum_log_density / static_cast<double>(trees_.size());
        // Negate so that lower density = higher score (anomaly)
        // The score is unbounded, can be negative or positive
        return -avg_log_density;
    } else if (scoring_metric_ == ScoringMetric::AdjDepth) {
        // Adjusted depth scoring
        double sum_adj_depth = 0.0;
        for (const auto& tree : trees_) {
            sum_adj_depth += tree.ComputeAdjDepthMixed(
                numeric_values, category_indices, column_info_);
        }
        double avg_adj_depth = sum_adj_depth / static_cast<double>(trees_.size());

        // Normalize by average path length for random BST
        double c = AveragePathLength(actual_sample_size_);
        if (c == 0.0) {
            return 0.0;
        }

        // Same formula as depth scoring but with adjusted depth values
        return std::pow(2.0, -avg_adj_depth / c);
    } else {
        // Standard depth scoring (default)
        if (has_compact_trees_) {
            return DepthScore(
                CompactPathLengthSum([&numeric_values](size_t feature) { return numeric_values[feature]; }));
        }
        double sum_path_length = 0.0;
        for (const auto& tree : trees_) {
            sum_path_length += tree.ComputePathLengthMixed(numeric_values, category_indices, column_info_);
        }
        return DepthScore(sum_path_length);
    }
}

std::vector<double> IsolationForest::ScoreBatchMixed(
    const std::vector<ColumnData>& data
) const {
    if (data.empty() || data[0].size() == 0) {
        return {};
    }

    size_t n_rows = data[0].size();
    size_t n_features = data.size();

    for (size_t col = 0; col < n_features; col++) {
        if (data[col].size() != n_rows) {
            throw std::invalid_argument(
                "IsolationForest::ScoreBatchMixed: all columns must have the same number of rows");
        }
    }

    // Compiled trees read the columns directly, without assembling the row first
    const bool columns_match = is_mixed_type_ && n_features == n_features_ &&
                               std::all_of(data.begin(), data.end(), [](const ColumnData& column) {
                                   return column.type == FeatureType::NUMERIC;
                               });
    if (has_compact_trees_ && columns_match) {
        return ScoreRows(n_rows, [&]() {
            return [&](size_t row) {
                return DepthScore(
                    CompactPathLengthSum([&data, row](size_t feature) { return data[feature].numeric_values[row]; }));
            };
        });
    }

    // The buffers one thread assembles its rows in
    struct RowBuffers {
        std::vector<double> numeric_values;
        std::vector<int> category_indices;
    };
    return ScoreRows(n_rows, [&]() {
        auto buffers = std::make_shared<RowBuffers>();
        buffers->numeric_values.resize(n_features);
        buffers->category_indices.resize(n_features);
        return [&, buffers](size_t row) {
            for (size_t col = 0; col < n_features; col++) {
                if (data[col].type == FeatureType::NUMERIC) {
                    buffers->numeric_values[col] = data[col].numeric_values[row];
                    buffers->category_indices[col] = -1;  // Not used for numeric
                } else {
                    buffers->numeric_values[col] = std::numeric_limits<double>::quiet_NaN();  // Not used for categorical
                    buffers->category_indices[col] = data[col].category_indices[row];
                }
            }
            return ScoreMixed(buffers->numeric_values, buffers->category_indices);
        };
    });
}

} // namespace anofox
} // namespace duckdb
