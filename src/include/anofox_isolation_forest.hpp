#pragma once

#include <vector>
#include <cmath>
#include <random>
#include <algorithm>
#include <atomic>
#include <exception>
#include <limits>
#include <mutex>
#include <cstddef>
#include <cstdint>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <unordered_map>
#include <string>
#include <variant>
#include <functional>

namespace duckdb {
namespace anofox {

/**
 * Number of worker threads for a parallel phase of the anomaly detection algorithms
 * @param max_threads: Upper bound, or 0 for the number of hardware threads
 * @return Thread count in [1, 16]
 */
inline size_t ResolveThreadCount(size_t max_threads) {
    static constexpr size_t MAX_WORKER_THREADS = 16;
    const size_t requested = max_threads > 0 ? max_threads : std::thread::hardware_concurrency();
    return std::min(std::max<size_t>(requested, 1), MAX_WORKER_THREADS);
}

/**
 * Run work(worker, check) for each worker in [0, n_workers), worker 0 on the calling thread.
 *
 * `check` is the interrupt check the workers call regularly: it runs `interrupt_check` (never on
 * two threads at once) and throws in every worker as soon as one of them has failed. All threads
 * are joined before the first exception is rethrown.
 */
template <class WORK>
void RunWorkers(size_t n_workers, const std::function<void()>& interrupt_check, const WORK& work) {
    struct WorkerStopped {};
    std::atomic<bool> stop{false};
    std::mutex interrupt_mutex;
    std::mutex error_mutex;
    std::exception_ptr first_error;

    const std::function<void()> check = [&]() {
        if (stop.load(std::memory_order_relaxed)) {
            throw WorkerStopped();
        }
        if (interrupt_check) {
            // Another worker inside the callback is checking already
            std::unique_lock<std::mutex> lock(interrupt_mutex, std::try_to_lock);
            if (lock.owns_lock()) {
                interrupt_check();
            }
        }
    };
    const auto run = [&](size_t worker) {
        try {
            work(worker, check);
        } catch (const WorkerStopped&) {
            // Another worker already recorded the error and signaled stop
        } catch (...) {
            std::lock_guard<std::mutex> lock(error_mutex);
            if (!first_error) {
                first_error = std::current_exception();
            }
            stop.store(true, std::memory_order_relaxed);
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(n_workers);
    size_t n_started = 1;
    try {
        for (; n_started < n_workers; n_started++) {
            threads.emplace_back(run, n_started);
        }
    } catch (const std::system_error&) {
        // No more threads available: the calling thread takes over the remaining workers
    }
    run(0);
    for (size_t worker = n_started; worker < n_workers; worker++) {
        run(worker);
    }
    for (auto& thread : threads) {
        thread.join();
    }
    if (first_error) {
        std::rethrow_exception(first_error);
    }
}

/**
 * Feature type for mixed numeric/categorical data
 */
enum class FeatureType {
    NUMERIC,
    CATEGORICAL
};

/**
 * Coefficient type for Extended Isolation Forest hyperplane splits
 */
enum class CoefType {
    Uniform,  // Sample coefficients uniformly from feature value ranges
    Normal    // Sample coefficients from standard normal distribution N(0,1)
};

/**
 * Scoring metric for anomaly detection
 */
enum class ScoringMetric {
    Depth,      // Standard isolation depth (default)
    Density,    // Points-to-volume ratio (geometric mean)
    AdjDepth    // Adjusted depth (0-2 per split based on density)
};

/**
 * Column metadata for mixed-type data
 */
struct ColumnInfo {
    FeatureType type;
    std::string name;
    // For categorical columns: mapping between string values and integer indices
    std::unordered_map<std::string, int> category_to_index;
    std::vector<std::string> index_to_category;

    ColumnInfo() : type(FeatureType::NUMERIC) {}
    ColumnInfo(FeatureType t, const std::string& n) : type(t), name(n) {}

    // Add a category and return its index
    int AddCategory(const std::string& category) {
        auto it = category_to_index.find(category);
        if (it != category_to_index.end()) {
            return it->second;
        }
        int idx = static_cast<int>(index_to_category.size());
        category_to_index[category] = idx;
        index_to_category.push_back(category);
        return idx;
    }

    // Get category index, returns -1 if not found
    int GetCategoryIndex(const std::string& category) const {
        auto it = category_to_index.find(category);
        return (it != category_to_index.end()) ? it->second : -1;
    }

    size_t GetCategoryCount() const { return index_to_category.size(); }
};

/**
 * Column data for mixed-type datasets
 * Stores either numeric values or category indices
 */
struct ColumnData {
    FeatureType type;
    std::vector<double> numeric_values;    // For numeric columns
    std::vector<int> category_indices;     // For categorical columns (-1 for NULL/unknown)

    ColumnData() : type(FeatureType::NUMERIC) {}
    explicit ColumnData(FeatureType t) : type(t) {}

    size_t size() const {
        return type == FeatureType::NUMERIC ? numeric_values.size() : category_indices.size();
    }

    void reserve(size_t n) {
        if (type == FeatureType::NUMERIC) {
            numeric_values.reserve(n);
        } else {
            category_indices.reserve(n);
        }
    }
};

/**
 * Node in an isolation tree
 * Extended to support both numeric and categorical splits, and hyperplane splits (Extended IF)
 */
struct IsoNode {
    bool is_leaf;              // Whether this is a terminal node
    FeatureType feature_type;  // Type of the split feature (for axis-aligned splits)
    uint16_t feature_idx;      // Which feature (column) to split on (for axis-aligned splits)
    double split_value;        // Threshold value for numeric splits (axis-aligned)
    std::unordered_set<int> left_categories;  // Category indices for left branch (categorical splits)
    int32_t left_child;        // Index to left child (-1 if leaf)
    int32_t right_child;       // Index to right child (-1 if leaf)
    uint16_t depth;            // Depth of this node in the tree
    size_t leaf_size;          // Number of samples at this leaf (for path length adjustment)

    // Extended IF (hyperplane splits, ndim > 1)
    uint8_t split_ndim;                           // 1=axis-aligned, >1=hyperplane
    std::vector<uint16_t> split_feature_indices;  // Selected feature indices for hyperplane
    std::vector<double> split_coefficients;       // Coefficients for hyperplane equation
    double split_intercept;                       // Hyperplane intercept value

    // Density scoring: volume bounds per feature at this node
    std::vector<double> node_min_bounds;  // Min bounds per numeric feature
    std::vector<double> node_max_bounds;  // Max bounds per numeric feature
    size_t node_sample_count;             // Number of samples reaching this node

    IsoNode() : is_leaf(true), feature_type(FeatureType::NUMERIC), feature_idx(0),
                split_value(0.0), left_child(-1), right_child(-1), depth(0), leaf_size(1),
                split_ndim(1), split_intercept(0.0), node_sample_count(0) {}
};

/**
 * Node of the compiled scoring representation (IsolationForest::CompileCompactTrees):
 * the few fields an axis-aligned numeric split needs, 24 bytes instead of a full IsoNode,
 * all trees of the forest in one array.
 */
struct CompactIsoNode {
    double split_or_path;   // Internal node: split threshold; leaf: path length
    int32_t left_child;     // Index into the forest's node array (-1 if leaf)
    int32_t right_child;    // Index into the forest's node array (-1 if leaf)
    uint16_t feature_idx;   // Feature to split on
    uint8_t is_leaf;
    uint8_t pad_;
};

/**
 * Split candidate for SCiForest (information-gain guided splitting)
 * Holds a candidate split configuration and its computed gain score
 */
struct SplitCandidate {
    // Split type
    FeatureType type;
    uint8_t ndim;  // 1=axis-aligned, >1=hyperplane

    // For numeric axis-aligned splits (ndim=1, type=NUMERIC)
    size_t feature_idx;
    double split_value;

    // For categorical splits (ndim=1, type=CATEGORICAL)
    std::unordered_set<int> left_categories;

    // For hyperplane splits (ndim>1)
    std::vector<uint16_t> hyperplane_features;
    std::vector<double> hyperplane_coefficients;
    double hyperplane_intercept;

    // Partition result
    std::vector<size_t> left_indices;
    std::vector<size_t> right_indices;

    // Information gain score (variance reduction)
    double gain_score;

    SplitCandidate()
        : type(FeatureType::NUMERIC), ndim(1), feature_idx(0),
          split_value(0.0), hyperplane_intercept(0.0), gain_score(0.0) {}
};

/**
 * Reusable scratch buffers for one mixed-type tree build (issue #60).
 * Holds the per-tree feature partition and the per-candidate value/projection
 * buffers so split-candidate generation does not reallocate per candidate.
 * Defined in the implementation file.
 */
struct TreeBuildScratch;

/**
 * Single isolation tree
 * Builds recursively with random splits to isolate anomalies
 */
class IsolationTree {
private:
    std::vector<IsoNode> nodes_;
    size_t root_idx_;
    std::vector<ColumnInfo> column_info_;  // Column metadata for mixed-type support

public:
    IsolationTree() : root_idx_(0) {}

    /**
     * Build tree recursively from data samples (numeric only - legacy)
     * @param data: Column-major data: data[row][col]
     * @param sample_indices: Indices of rows to use for this tree
     * @param current_depth: Current recursion depth
     * @param max_depth: Maximum depth allowed
     * @param rng: Random number generator for reproducibility
     */
    void BuildTree(
        const std::vector<std::vector<double>>& data,
        const std::vector<size_t>& sample_indices,
        size_t current_depth,
        size_t max_depth,
        std::mt19937& rng
    );

    /**
     * Build tree from a contiguous row-major matrix; the same tree as BuildTree builds from the
     * same values, sample and generator state
     * @param flat_data: Values, the feature `col` of row `row` at [row * n_features + col]
     * @param n_features: Number of features per row
     * @param sample_indices: Indices of rows to use for this tree
     * @param current_depth: Current recursion depth
     * @param max_depth: Maximum depth allowed
     * @param rng: Random number generator for reproducibility
     */
    void BuildTreeFlat(
        const std::vector<double>& flat_data,
        size_t n_features,
        const std::vector<size_t>& sample_indices,
        size_t current_depth,
        size_t max_depth,
        std::mt19937& rng
    );

    /**
     * Build tree from mixed-type data
     * @param data: Column data (mixed numeric/categorical)
     * @param column_info: Column metadata
     * @param sample_indices: Indices of rows to use
     * @param current_depth: Current recursion depth
     * @param max_depth: Maximum depth allowed
     * @param rng: Random number generator
     * @param ndim: Number of dimensions for hyperplane splits (1=axis-aligned)
     * @param coef_type: Coefficient distribution type
     * @param ntry: Number of split candidates to evaluate (1=random, >1=SCiForest)
     * @param prob_pick_avg_gain: Probability of selecting best-gain split vs random
     */
    void BuildTreeMixed(
        const std::vector<ColumnData>& data,
        const std::vector<ColumnInfo>& column_info,
        const std::vector<size_t>& sample_indices,
        size_t current_depth,
        size_t max_depth,
        std::mt19937& rng,
        size_t ndim = 1,
        CoefType coef_type = CoefType::Uniform,
        size_t ntry = 1,
        double prob_pick_avg_gain = 0.0
    );

    /**
     * Compute path length for a single point (numeric only - legacy)
     * @param point: Data point to score
     * @return Path length
     */
    double ComputePathLength(const std::vector<double>& point) const;

    /**
     * Compute path length for a mixed-type point
     * @param numeric_values: Numeric feature values (NaN for categorical columns)
     * @param category_indices: Category indices (-1 for numeric columns)
     * @param column_info: Column metadata
     * @return Path length
     */
    double ComputePathLengthMixed(
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices,
        const std::vector<ColumnInfo>& column_info
    ) const;

    /**
     * Get number of nodes in this tree
     */
    size_t GetNodeCount() const { return nodes_.size(); }

    /**
     * Compute density score for a mixed-type point
     * Returns log of (points_fraction / volume_fraction) at terminal node
     * @param numeric_values: Numeric values (NaN for categorical columns)
     * @param category_indices: Category indices (-1 for numeric columns)
     * @param column_info: Column metadata
     * @param total_samples: Total samples used to build the tree
     * @param total_volume: Total volume of the feature space
     * @return Log density score
     */
    double ComputeDensityScoreMixed(
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices,
        const std::vector<ColumnInfo>& column_info,
        size_t total_samples,
        double total_volume
    ) const;

    /**
     * Compute adjusted depth score for a mixed-type point
     * Uses density-adjusted depth (0-2 per split)
     * @param numeric_values: Numeric values (NaN for categorical columns)
     * @param category_indices: Category indices (-1 for numeric columns)
     * @param column_info: Column metadata
     * @return Adjusted depth score
     */
    double ComputeAdjDepthMixed(
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices,
        const std::vector<ColumnInfo>& column_info
    ) const;

    /**
     * Get the nodes of this tree (children are indices into this vector, the root is first)
     */
    const std::vector<IsoNode>& GetNodes() const { return nodes_; }

    /**
     * Get root node (for volume calculation)
     */
    const IsoNode& GetRootNode() const { return nodes_[root_idx_]; }

private:
    /**
     * Recursive node builder behind BuildTree and BuildTreeFlat
     * @param value_at: Returns the value of (row, feature)
     */
    template <class VALUE_AT>
    void BuildNumericNode(
        const VALUE_AT& value_at,
        size_t n_features,
        const std::vector<size_t>& sample_indices,
        size_t current_depth,
        size_t max_depth,
        std::mt19937& rng
    );

    /**
     * Recursive node builder behind BuildTreeMixed; threads the per-tree
     * scratch buffers through the recursion (issue #60).
     */
    void BuildTreeMixedNode(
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
    );

    /**
     * Recursive path traversal helper (numeric only)
     */
    double ComputePathLengthRecursive(
        size_t node_idx,
        const std::vector<double>& point,
        size_t current_depth
    ) const;

    /**
     * Recursive path traversal helper (mixed type)
     */
    double ComputePathLengthMixedRecursive(
        size_t node_idx,
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices,
        const std::vector<ColumnInfo>& column_info,
        size_t current_depth
    ) const;

    /**
     * Recursive density score computation (mixed type)
     */
    double ComputeDensityScoreMixedRecursive(
        size_t node_idx,
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices,
        const std::vector<ColumnInfo>& column_info
    ) const;

    /**
     * Recursive adjusted depth computation (mixed type)
     */
    double ComputeAdjDepthMixedRecursive(
        size_t node_idx,
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices,
        const std::vector<ColumnInfo>& column_info,
        double accumulated_depth
    ) const;
};

/**
 * Isolation Forest ensemble
 * Collection of isolation trees for anomaly detection
 */
class IsolationForest {
private:
    std::vector<IsolationTree> trees_;
    size_t n_trees_;
    size_t sample_size_;
    size_t actual_sample_size_;  // Actual sample size used (min of sample_size_ and data size)
    size_t n_features_;
    double contamination_;
    uint64_t seed_;       // Stored so refits reproduce a freshly constructed forest
    std::mt19937 rng_;
    std::vector<ColumnInfo> column_info_;  // Column metadata for mixed-type support
    bool is_mixed_type_;  // Whether the forest was trained with mixed-type data
    size_t ndim_;         // Extended IF: number of dimensions for hyperplane splits (1=axis-aligned)
    CoefType coef_type_;  // Extended IF: coefficient distribution type
    ScoringMetric scoring_metric_;  // Scoring method: depth, density, or adj_depth
    std::vector<double> sample_weights_;  // Sample weights for weighted sampling (empty = uniform)
    double total_volume_;  // Total feature space volume (for density scoring)
    size_t ntry_;          // SCiForest: number of split candidates to evaluate (1=random IF)
    std::function<void()> interrupt_check_;  // Called per tree and per scored block; may throw
    double prob_pick_avg_gain_;  // SCiForest: probability of selecting best-gain split
    std::vector<CompactIsoNode> compact_nodes_;  // All trees, compiled for depth scoring
    std::vector<int32_t> compact_tree_roots_;    // Index of each tree's root in compact_nodes_
    bool has_compact_trees_ = false;             // Whether the compiled trees match trees_
    size_t max_threads_ = 0;                     // Scoring threads (0 = hardware threads)

    /**
     * Reset the model state and fit all trees on numeric data of a validated shape
     * @param build_tree: Builds one tree: build_tree(tree, sample_indices, max_depth)
     */
    template <class BUILD_TREE>
    void FitNumeric(size_t n_rows, size_t n_features, const BUILD_TREE& build_tree);

    /**
     * Score n_rows rows, on several threads for large inputs. Every score is computed on its
     * own, so the result does not depend on the number of threads.
     * @param make_scorer: Returns a callable (row -> score); called once per thread, so a
     *        scorer may own scratch buffers
     */
    template <class MAKE_SCORER>
    std::vector<double> ScoreRows(size_t n_rows, const MAKE_SCORER& make_scorer) const;

    /** Throw unless a point of n_values numeric values can be scored by this forest */
    void ValidateNumericPoint(size_t n_values) const;

    /**
     * Compile the fitted trees into compact_nodes_ for iterative depth scoring. Only valid
     * for trees with axis-aligned numeric splits; scores are bit-identical to the IsoNode
     * traversal.
     */
    void CompileCompactTrees();

    /** Drop the compiled trees (start of a refit) */
    void ClearCompactTrees();

    /**
     * Sum of the path lengths of one point over all compiled trees
     * @param value_of: Returns the value of a feature index for the point
     */
    template <class VALUE_OF>
    double CompactPathLengthSum(const VALUE_OF& value_of) const;

    /**
     * Depth score 2^(-avg_path_length / c) from the summed path lengths of all trees
     */
    double DepthScore(double sum_path_length) const;

    /**
     * Perform weighted random sampling without replacement
     * @param weights: Sampling weights (higher = more likely to be selected); negative or
     *        non-finite weights throw std::invalid_argument
     * @param sample_size: Number of samples to select
     * @param rng: Random number generator
     * @return Vector of selected indices
     */
    static std::vector<size_t> WeightedSample(
        const std::vector<double>& weights,
        size_t sample_size,
        std::mt19937& rng
    );

public:
    /**
     * Constructor
     * @param n_trees: Number of trees in ensemble (default 100)
     * @param sample_size: Subsample size for each tree (default 256)
     * @param contamination: Expected fraction of outliers (default 0.1)
     * @param seed: Random seed for reproducibility
     * @param ndim: Number of dimensions for hyperplane splits (1=axis-aligned, default 1)
     * @param coef_type: Coefficient distribution type (default Uniform)
     * @param scoring_metric: Scoring method (default Depth)
     * @param ntry: Number of split candidates to evaluate (1=random, >1=SCiForest)
     * @param prob_pick_avg_gain: Probability of selecting best-gain split (0.0=always random)
     */
    IsolationForest(
        size_t n_trees,
        size_t sample_size,
        double contamination,
        uint64_t seed,
        size_t ndim = 1,
        CoefType coef_type = CoefType::Uniform,
        ScoringMetric scoring_metric = ScoringMetric::Depth,
        size_t ntry = 1,
        double prob_pick_avg_gain = 0.0
    )
        : n_trees_(n_trees),
          sample_size_(sample_size),
          actual_sample_size_(sample_size),
          n_features_(0),
          contamination_(contamination),
          seed_(seed),
          rng_(seed),
          is_mixed_type_(false),
          ndim_(ndim > 0 ? ndim : 1),
          coef_type_(coef_type),
          scoring_metric_(scoring_metric),
          total_volume_(0.0),
          ntry_(ntry > 0 ? ntry : 1),
          prob_pick_avg_gain_(prob_pick_avg_gain) {}

    /**
     * Install a callback that fitting calls before each tree and scoring every
     * INTERRUPT_CHECK_ROWS rows; it stops the computation by throwing (the SQL
     * functions throw InterruptException when the query is interrupted).
     */
    void SetInterruptCheck(std::function<void()> interrupt_check) { interrupt_check_ = std::move(interrupt_check); }
    static constexpr size_t INTERRUPT_CHECK_ROWS = 1024;

    /**
     * Limit the threads batch scoring uses. The scores do not depend on it.
     * @param max_threads: 0 (default) for the number of hardware threads; at most 16 are used
     */
    void SetMaxThreads(size_t max_threads) { max_threads_ = max_threads; }

    /**
     * Compute average path length for unsuccessful search in BST:
     * c(n) = 2 * H(n - 1) - 2 * (n - 1) / n, with the exact harmonic number H up to n = 64 and
     * ln(n - 1) + gamma above. Used for normalizing anomaly scores and for leaves with several
     * samples.
     * @param n: Sample size
     * @return Average path length
     */
    static double AveragePathLength(size_t n);

    /**
     * Fit forest to numeric-only data (legacy)
     * Resets all model state, so refitting behaves exactly like fitting a
     * freshly constructed forest with the same parameters.
     * @param data: Data where data[row][col] is column-major format
     * @throws std::invalid_argument on ragged rows or rows without features
     */
    void Fit(const std::vector<std::vector<double>>& data);

    /**
     * Fit forest to a contiguous row-major matrix (one allocation instead of one per row);
     * the same forest as Fit builds from the same values
     * @param flat_data: Values, the feature `col` of row `row` at [row * n_features + col]
     * @param n_points: Number of rows
     * @param n_features: Number of features per row (1 to 65535)
     * @throws std::invalid_argument when n_features is out of range or flat_data does not hold
     *         n_points * n_features values
     */
    void FitFlat(const std::vector<double>& flat_data, size_t n_points, size_t n_features);

    /**
     * Fit forest to mixed-type data
     * Resets all model state, so refitting behaves exactly like fitting a
     * freshly constructed forest with the same parameters.
     * @param data: Column data (mixed numeric/categorical)
     * @param column_info: Column metadata
     * @param sample_weights: Optional sample weights (empty = uniform sampling)
     * @throws std::invalid_argument on column count/type/length mismatches and on
     *         negative or non-finite sample weights
     */
    void FitMixed(
        const std::vector<ColumnData>& data,
        const std::vector<ColumnInfo>& column_info,
        const std::vector<double>& sample_weights = {}
    );

    /**
     * Compute anomaly score for single point (numeric only - legacy)
     * @param point: Data point to score
     * @return Anomaly score
     */
    double Score(const std::vector<double>& point) const;

    /**
     * Compute anomaly score for mixed-type point
     * @param numeric_values: Numeric values (NaN for categorical columns)
     * @param category_indices: Category indices (-1 for numeric columns)
     * @return Anomaly score
     */
    double ScoreMixed(
        const std::vector<double>& numeric_values,
        const std::vector<int>& category_indices
    ) const;

    /**
     * Compute anomaly scores for batch of points (numeric only - legacy)
     * @param data: Data in column-major format
     * @return Vector of anomaly scores
     */
    std::vector<double> ScoreBatch(const std::vector<std::vector<double>>& data) const;

    /**
     * Compute anomaly scores for the rows of a contiguous row-major matrix (see FitFlat)
     * @return Vector of anomaly scores, the same as ScoreBatch returns
     */
    std::vector<double> ScoreBatchFlat(const std::vector<double>& flat_data, size_t n_points,
                                       size_t n_features) const;

    /**
     * Compute anomaly scores for batch of mixed-type points
     * @param data: Column data (mixed numeric/categorical)
     * @return Vector of anomaly scores
     */
    std::vector<double> ScoreBatchMixed(const std::vector<ColumnData>& data) const;

    /**
     * Compute the anomaly threshold for the contamination parameter.
     *
     * The cut is the score at the (1 - contamination) quantile, sorted[floor((1 - c) * (n - 1))];
     * normally the rows scoring above it (k = (n - 1) - floor(...) rows) are anomalies, and a
     * tie with the cut score is not flagged. Exception: when the cut score ties with the
     * highest score (identical outliers fill the top), the whole tied top group is flagged,
     * even when that exceeds contamination * n. When k == 0 or all scores are equal (constant
     * data) the threshold is +infinity and nothing is flagged. Ties use a relative tolerance
     * of 1e-9. Use IsAnomaly(score, threshold) to apply the returned threshold.
     *
     * @param scores: Vector of anomaly scores
     * @return Threshold value (see IsAnomaly)
     */
    double ComputeThreshold(const std::vector<double>& scores) const;

    /**
     * Whether a score is an anomaly for a threshold from ComputeThreshold.
     * Scores within a relative tolerance of 1e-9 below the threshold count as ties.
     */
    static bool IsAnomaly(double score, double threshold);

    /**
     * Get number of trees in forest
     */
    size_t GetTreeCount() const { return trees_.size(); }

    /**
     * Get sample size used for each tree
     */
    size_t GetSampleSize() const { return sample_size_; }

    /**
     * Get contamination parameter
     */
    double GetContamination() const { return contamination_; }

    /**
     * Get column info (for mixed-type forests)
     */
    const std::vector<ColumnInfo>& GetColumnInfo() const { return column_info_; }

    /**
     * Check if forest was trained with mixed-type data
     */
    bool IsMixedType() const { return is_mixed_type_; }

    /**
     * Get ndim parameter (number of dimensions for hyperplane splits)
     */
    size_t GetNdim() const { return ndim_; }

    /**
     * Get coefficient type for hyperplane splits
     */
    CoefType GetCoefType() const { return coef_type_; }

    /**
     * Get scoring metric
     */
    ScoringMetric GetScoringMetric() const { return scoring_metric_; }

    /**
     * Get total volume of feature space (for density scoring)
     */
    double GetTotalVolume() const { return total_volume_; }

    /**
     * Get sample weights (empty if uniform sampling)
     */
    const std::vector<double>& GetSampleWeights() const { return sample_weights_; }

    /**
     * Get ntry parameter (number of split candidates, 1=random IF)
     */
    size_t GetNtry() const { return ntry_; }

    /**
     * Get prob_pick_avg_gain parameter (probability of selecting best-gain split)
     */
    double GetProbPickAvgGain() const { return prob_pick_avg_gain_; }
};

} // namespace anofox
} // namespace duckdb
