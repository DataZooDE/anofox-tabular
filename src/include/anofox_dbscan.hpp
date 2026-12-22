#pragma once

#include <vector>
#include <cmath>
#include <algorithm>
#include <limits>
#include <cstdint>
#include <unordered_set>
#include <queue>
#include <functional>
#include <utility>

namespace duckdb {
namespace anofox {

/**
 * Point status in DBSCAN clustering
 */
enum class PointType : uint8_t {
	UNVISITED = 0,
	NOISE = 1,
	BORDER = 2,
	CORE = 3
};

/**
 * Result for a single point in DBSCAN clustering
 */
struct DBSCANPoint {
	size_t point_idx;           // Original row index
	int32_t cluster_id;         // Cluster ID (-1 for noise/outliers)
	PointType point_type;       // CORE, BORDER, or NOISE
	size_t neighbor_count;      // Number of neighbors within epsilon
	double density_score;       // Local density measure (0.0-1.0)
};

/**
 * Distance metric enumeration
 */
enum class DistanceMetric : uint8_t {
	EUCLIDEAN = 0,
	MANHATTAN = 1,
	CHEBYSHEV = 2
};

/**
 * DBSCAN clustering algorithm
 * Groups points by density connectivity
 */
class DBSCAN {
private:
	double eps_;                              // Epsilon: neighborhood radius
	size_t min_pts_;                          // Minimum points to form dense region
	size_t n_features_;                       // Number of dimensions
	std::vector<DBSCANPoint> results_;        // Clustering results
	DistanceMetric metric_;                   // Distance metric to use
	std::function<void()> interrupt_check_;   // Called throughout the search; may throw

	// Univariate fast path (FitSorted1D): with one feature the finite values are sorted once and
	// the clusters are read off the sorted order. NaN and +-Inf values are not sorted and have
	// no neighbours, as in the all-pairs search (their distance to every point is Inf or NaN).
	static constexpr size_t NOT_SORTED = std::numeric_limits<size_t>::max();
	bool use_sorted_1d_ = false;
	bool use_kd_tree_ = false;                // Whether the last fit searched a KD-tree
	size_t max_threads_ = 0;                  // Threads of the neighbour search (0 = hardware threads)

	/**
	 * Input matrix and neighbour index of one multivariate fit: a uniform epsilon-grid for
	 * low-dimensional data, a KD-tree when the grid does not apply, and a scan over the
	 * row-major matrix for small or ragged input. Defined in the implementation file.
	 */
	struct NeighborIndex;

	/** Prepare one result per point (unvisited, no cluster) */
	void ResetResults(size_t n_points);

	/**
	 * Cluster one feature in O(N log N): a two-pointer sweep over the sorted values finds the
	 * neighbour counts and core points, runs of core points at most eps apart are the
	 * clusters. The result is identical to the general algorithm, including the cluster ids.
	 * @param values: One value per point
	 */
	void FitSorted1D(const std::vector<double>& values);

	/** Cluster the points of `index` with the general (region query) algorithm */
	void FitGeneral(const NeighborIndex& index);

	/**
	 * FitGeneral on several threads: the neighbour counts and core points of all points are found
	 * in parallel, then the clusters are expanded sequentially in input order. The result is
	 * identical to the sequential algorithm. Memory stays O(N): only core points with few
	 * neighbours keep their neighbour list, the others are searched again when expanded.
	 */
	void FitGeneralParallel(const NeighborIndex& index, size_t n_threads);

	/**
	 * Find all neighbors within epsilon radius
	 * @param index: Input matrix and neighbour index
	 * @param point_idx: Index of query point
	 * @param interrupt_check: Called before and regularly during the search (may be empty)
	 * @param neighbors: Output - indices of neighbor points; cleared first.
	 *        Passed in so callers can reuse one scratch buffer across the
	 *        many region queries of a fit (issue #60).
	 */
	void RegionQuery(
		const NeighborIndex& index,
		size_t point_idx,
		const std::function<void()>& interrupt_check,
		std::vector<size_t>& neighbors
	) const;

	/**
	 * Expand cluster from a core point
	 * @param index: Input matrix and neighbour index
	 * @param point_idx: Index of core point
	 * @param neighbors: Initial neighbors
	 * @param cluster_id: ID to assign to cluster
	 * @param visited: Tracking visited points
	 * @param in_queue: Points queued by any expansion of this fit; a point is queued at most
	 *        once, which bounds the queue by the number of points
	 * @param point_types: Tracking point types
	 */
	void ExpandCluster(
		const NeighborIndex& index,
		size_t point_idx,
		const std::vector<size_t>& neighbors,
		int32_t cluster_id,
		std::vector<bool>& visited,
		std::vector<uint8_t>& in_queue,
		std::vector<PointType>& point_types
	);

	/** Set the density score of every point from its neighbour count */
	void AssignDensityScores();

	/**
	 * Compute local density score for a point
	 * @param neighbor_count: Number of neighbors within eps
	 * @param max_neighbors: Maximum possible neighbors
	 * @return Density score [0.0, 1.0]
	 */
	double ComputeDensityScore(size_t neighbor_count, size_t max_neighbors) const;

public:
	/**
	 * Constructor
	 * @param eps: Maximum distance for neighborhood (default 0.5)
	 * @param min_pts: Minimum points to form cluster (default 5)
	 * @param metric: Distance metric (default Euclidean)
	 */
	DBSCAN(
		double eps = 0.5,
		size_t min_pts = 5,
		DistanceMetric metric = DistanceMetric::EUCLIDEAN
	)
		: eps_(eps),
		  min_pts_(min_pts),
		  n_features_(0),
		  metric_(metric) {}

	/**
	 * Install a callback that Fit calls before each region query and regularly during
	 * long scans; it stops the clustering by throwing (the SQL functions throw
	 * InterruptException when the query is interrupted).
	 */
	void SetInterruptCheck(std::function<void()> interrupt_check) { interrupt_check_ = std::move(interrupt_check); }

	/**
	 * Limit the threads of the multivariate neighbour search. The result does not depend on it.
	 * @param max_threads: 0 (default) for the number of hardware threads; at most 16 are used
	 */
	void SetMaxThreads(size_t max_threads) { max_threads_ = max_threads; }

	/**
	 * Fit DBSCAN to data
	 * Performs clustering on all points
	 * @param data: Data where data[row][col]
	 */
	void Fit(const std::vector<std::vector<double>>& data);

	/**
	 * Fit DBSCAN to a contiguous row-major matrix (one allocation instead of one per point)
	 * @param flat_data: Values, the feature `col` of point `row` at [row * n_features + col]
	 * @param n_points: Number of points
	 * @param n_features: Number of features per point
	 * @throws std::invalid_argument when flat_data does not hold n_points * n_features values
	 */
	void FitFlat(const std::vector<double>& flat_data, size_t n_points, size_t n_features);

	/**
	 * Get clustering results
	 * @return Vector of DBSCANPoint structures
	 */
	const std::vector<DBSCANPoint>& GetResults() const { return results_; }

	/**
	 * Get number of clusters found (excluding noise)
	 * @return Cluster count
	 */
	size_t GetClusterCount() const;

	/**
	 * Get noise/outlier count
	 * @return Number of noise points
	 */
	size_t GetNoiseCount() const;

	/**
	 * Compute anomaly score for each point
	 * Noise points get score 1.0, others based on cluster size/density
	 * @return Vector of anomaly scores [0.0, 1.0]
	 */
	std::vector<double> ComputeAnomalyScores() const;

	/**
	 * Get largest cluster size
	 * @return Size of largest cluster
	 */
	size_t GetLargestClusterSize() const;

	/**
	 * Get epsilon parameter
	 */
	double GetEps() const { return eps_; }

	/**
	 * Get min_pts parameter
	 */
	size_t GetMinPts() const { return min_pts_; }

	/**
	 * True when the last Fit used the univariate sorted neighbour search instead of
	 * comparing every pair of points
	 */
	bool UsesSortedSearch() const { return use_sorted_1d_; }

	/**
	 * True when the last Fit searched the neighbours in a KD-tree (multivariate data the
	 * epsilon-grid does not cover)
	 */
	bool UsesKDTree() const { return use_kd_tree_; }
};

} // namespace anofox
} // namespace duckdb
