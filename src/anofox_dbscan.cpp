#include "anofox_dbscan.hpp"

#include <array>
#include <stdexcept>
#include <unordered_map>

namespace duckdb {
namespace anofox {

namespace {

// The epsilon-grid covers 2 to MAX_GRID_FEATURES features: a region query looks at 3^D cells
constexpr size_t MAX_GRID_FEATURES = 4;
// Below this size a scan over all points is as fast as building the grid
constexpr size_t MIN_GRID_POINTS = 64;
// Largest number of cells per dimension the grid is used for (exact in int64_t and double)
constexpr double MAX_GRID_CELLS = 1e12;
// The squared Euclidean distance neither overflows nor underflows around eps * eps in this range
constexpr double MIN_SQUARED_EPS = 1e-150;
constexpr double MAX_SQUARED_EPS = 1e150;
// Number of points between two interrupt checks inside a scan and the 1-D sweep
constexpr size_t SCAN_BLOCK_POINTS = 65536;
constexpr size_t SWEEP_BLOCK_POINTS = 4096;

using CellKey = std::array<int64_t, MAX_GRID_FEATURES>;

struct CellKeyHash {
	size_t operator()(const CellKey &key) const {
		uint64_t hash = 0;
		for (int64_t coordinate : key) {
			// splitmix64 finalizer over the running hash and the next coordinate
			hash += static_cast<uint64_t>(coordinate) + 0x9E3779B97F4A7C15ULL;
			hash = (hash ^ (hash >> 30)) * 0xBF58476D1CE4E5B9ULL;
			hash = (hash ^ (hash >> 27)) * 0x94D049BB133111EBULL;
			hash ^= hash >> 31;
		}
		return static_cast<size_t>(hash);
	}
};

// Distance predicates "distance(a, b) <= eps". Each one stops as soon as the partial distance
// exceeds eps, and none accepts a NaN difference.

// Euclidean distance compared as squares. Within a few ulp of eps * eps the square root decides,
// so the result is the same as for sqrt(sum_sq) <= eps.
struct WithinSquaredEuclidean {
	double eps;
	double accept_sq;
	double reject_sq;

	explicit WithinSquaredEuclidean(double eps_p)
	    : eps(eps_p), accept_sq(eps_p * eps_p * (1.0 - 1e-15)), reject_sq(eps_p * eps_p * (1.0 + 1e-15)) {}

	bool operator()(const double *a, const double *b, size_t n_features) const {
		double sum_sq = 0.0;
		for (size_t i = 0; i < n_features; ++i) {
			const double diff = a[i] - b[i];
			sum_sq += diff * diff;
			if (sum_sq > reject_sq) {
				return false;
			}
		}
		return sum_sq <= accept_sq || std::sqrt(sum_sq) <= eps;
	}
};

// Euclidean distance in units of eps, for an eps whose square over- or underflows
struct WithinScaledEuclidean {
	double eps;

	bool operator()(const double *a, const double *b, size_t n_features) const {
		double sum_sq = 0.0;
		for (size_t i = 0; i < n_features; ++i) {
			const double diff = a[i] - b[i];
			const double scaled = diff == 0.0 ? 0.0 : diff / eps;
			sum_sq += scaled * scaled;
			if (sum_sq > 1.0) {
				return false;
			}
		}
		return sum_sq <= 1.0;
	}
};

struct WithinManhattan {
	double eps;

	bool operator()(const double *a, const double *b, size_t n_features) const {
		double sum = 0.0;
		for (size_t i = 0; i < n_features; ++i) {
			sum += std::abs(a[i] - b[i]);
			if (sum > eps) {
				return false;
			}
		}
		return sum <= eps;
	}
};

struct WithinChebyshev {
	double eps;

	bool operator()(const double *a, const double *b, size_t n_features) const {
		for (size_t i = 0; i < n_features; ++i) {
			if (!(std::abs(a[i] - b[i]) <= eps)) {
				return false;
			}
		}
		return true;
	}
};

} // namespace

// ============================================================================
// Multivariate Neighbour Index
// ============================================================================

struct DBSCAN::NeighborIndex {
	const std::vector<double> &values; // row-major, n_points * n_features
	const size_t n_points;
	const size_t n_features;
	// Real width of each row when the input was ragged (short rows are padded), else empty.
	// Points of different width have no distance and are never neighbours.
	std::vector<size_t> row_widths;
	// 0 for a point with a NaN or +-Inf coordinate: it has no neighbours
	std::vector<uint8_t> point_finite;

	// Uniform grid with cells slightly wider than eps, so all neighbours of a point are in its
	// own cell or one of the adjacent ones. The points of a cell are the range [first, second)
	// of cell_points.
	bool use_grid = false;
	double cell_size = 0.0;
	std::array<double, MAX_GRID_FEATURES> min_values {};
	std::unordered_map<CellKey, std::pair<uint32_t, uint32_t>, CellKeyHash> cells;
	std::vector<size_t> cell_points;

	NeighborIndex(const std::vector<double> &values_p, size_t n_points_p, size_t n_features_p,
	              std::vector<size_t> row_widths_p, double eps)
	    : values(values_p), n_points(n_points_p), n_features(n_features_p), row_widths(std::move(row_widths_p)),
	      point_finite(n_points_p, 1) {
		for (size_t point = 0; point < n_points; ++point) {
			const double *row = Row(point);
			if (!std::all_of(row, row + n_features, [](double v) { return std::isfinite(v); })) {
				point_finite[point] = 0;
			}
		}
		BuildGrid(eps);
	}

	const double *Row(size_t point) const {
		return values.data() + point * n_features;
	}

	CellKey KeyOf(const double *row) const {
		CellKey key {};
		for (size_t col = 0; col < n_features; ++col) {
			key[col] = static_cast<int64_t>(std::floor((row[col] - min_values[col]) / cell_size));
		}
		return key;
	}

	// Append every point other than `point` that satisfies `within`
	template <class WITHIN>
	void Collect(size_t point, const WITHIN &within, const std::function<void()> &interrupt_check,
	             std::vector<size_t> &neighbors) const {
		const double *query = Row(point);
		if (use_grid) {
			const CellKey center = KeyOf(query);
			size_t n_adjacent = 1;
			for (size_t col = 0; col < n_features; ++col) {
				n_adjacent *= 3;
			}
			for (size_t adjacent = 0; adjacent < n_adjacent; ++adjacent) {
				// The base-3 digits of `adjacent` are the offsets (-1, 0, 1) per dimension
				CellKey key = center;
				size_t digits = adjacent;
				for (size_t col = 0; col < n_features; ++col) {
					key[col] += static_cast<int64_t>(digits % 3) - 1;
					digits /= 3;
				}
				const auto cell = cells.find(key);
				if (cell == cells.end()) {
					continue;
				}
				for (size_t p = cell->second.first; p < cell->second.second; ++p) {
					const size_t other = cell_points[p];
					if (other != point && within(query, Row(other), n_features)) {
						neighbors.push_back(other);
					}
				}
			}
			return;
		}
		for (size_t begin = 0; begin < n_points; begin += SCAN_BLOCK_POINTS) {
			if (begin > 0 && interrupt_check) {
				interrupt_check();
			}
			const size_t end = std::min(n_points, begin + SCAN_BLOCK_POINTS);
			for (size_t other = begin; other < end; ++other) {
				if (other == point || (!row_widths.empty() && row_widths[other] != row_widths[point])) {
					continue;
				}
				if (within(query, Row(other), n_features)) {
					neighbors.push_back(other);
				}
			}
		}
	}

private:
	void BuildGrid(double eps) {
		if (n_features < 2 || n_features > MAX_GRID_FEATURES || n_points < MIN_GRID_POINTS || !row_widths.empty() ||
		    n_points > std::numeric_limits<uint32_t>::max() || !(eps >= MIN_SQUARED_EPS && eps <= MAX_SQUARED_EPS)) {
			return;
		}
		// Extent of the finite points in units of eps
		double max_cells = 0.0;
		for (size_t col = 0; col < n_features; ++col) {
			double min_value = std::numeric_limits<double>::infinity();
			double max_value = -std::numeric_limits<double>::infinity();
			for (size_t point = 0; point < n_points; ++point) {
				if (point_finite[point]) {
					min_value = std::min(min_value, Row(point)[col]);
					max_value = std::max(max_value, Row(point)[col]);
				}
			}
			const double n_cells = (max_value - min_value) / eps;
			if (!(n_cells < MAX_GRID_CELLS)) {
				return; // extent too large, or out of the DOUBLE range
			}
			min_values[col] = min_value;
			max_cells = std::max(max_cells, n_cells);
		}
		// Wider than eps by more than the rounding error of the cell coordinates, which grows
		// with their magnitude (about 1e-16 * max_cells): two points at distance <= eps are
		// never more than one cell apart
		cell_size = eps * (1.0 + 1e-6 + 1e-15 * max_cells);

		for (size_t point = 0; point < n_points; ++point) {
			if (point_finite[point]) {
				++cells[KeyOf(Row(point))].second;
			}
		}
		uint32_t offset = 0;
		for (auto &cell : cells) {
			const uint32_t count = cell.second.second;
			cell.second = {offset, offset}; // `second` is the fill position in the pass below
			offset += count;
		}
		cell_points.resize(offset);
		for (size_t point = 0; point < n_points; ++point) {
			if (point_finite[point]) {
				cell_points[cells[KeyOf(Row(point))].second++] = point;
			}
		}
		use_grid = true;
	}
};

// ============================================================================
// Helper Functions
// ============================================================================

double DBSCAN::ComputeDensityScore(size_t neighbor_count, size_t max_neighbors) const {
	if (max_neighbors == 0) {
		return 0.0;
	}
	// Density score: normalized by max possible neighbors
	return std::min(1.0, static_cast<double>(neighbor_count) / static_cast<double>(max_neighbors));
}

void DBSCAN::AssignDensityScores() {
	size_t max_neighbors = 0;
	for (const auto& pt : results_) {
		max_neighbors = std::max(max_neighbors, pt.neighbor_count);
	}

	for (auto& pt : results_) {
		pt.density_score = ComputeDensityScore(pt.neighbor_count, max_neighbors > 0 ? max_neighbors : 1);
	}
}

void DBSCAN::ResetResults(size_t n_points) {
	results_.clear();
	results_.resize(n_points);
	for (size_t i = 0; i < n_points; ++i) {
		results_[i].point_idx = i;
		results_[i].cluster_id = -1;  // Initially unassigned
		results_[i].point_type = PointType::UNVISITED;
		results_[i].neighbor_count = 0;
		results_[i].density_score = 0.0;
	}
}

void DBSCAN::RegionQuery(
	const NeighborIndex& index,
	size_t point_idx,
	std::vector<size_t>& neighbors
) const {
	neighbors.clear();
	if (interrupt_check_) {
		interrupt_check_();
	}

	if (!index.point_finite[point_idx] || !(eps_ >= 0.0)) {
		// NaN or +-Inf coordinate: the distance to every point is Inf or NaN, never <= eps
		return;
	}

	switch (metric_) {
	case DistanceMetric::MANHATTAN:
		index.Collect(point_idx, WithinManhattan {eps_}, interrupt_check_, neighbors);
		break;
	case DistanceMetric::CHEBYSHEV:
		index.Collect(point_idx, WithinChebyshev {eps_}, interrupt_check_, neighbors);
		break;
	default:
		if (eps_ >= MIN_SQUARED_EPS && eps_ <= MAX_SQUARED_EPS) {
			index.Collect(point_idx, WithinSquaredEuclidean(eps_), interrupt_check_, neighbors);
		} else {
			index.Collect(point_idx, WithinScaledEuclidean {eps_}, interrupt_check_, neighbors);
		}
	}
}

void DBSCAN::ExpandCluster(
	const NeighborIndex& index,
	size_t point_idx,
	const std::vector<size_t>& neighbors,
	int32_t cluster_id,
	std::vector<bool>& visited,
	std::vector<uint8_t>& in_queue,
	std::vector<PointType>& point_types
) {
	// Mark current point as core
	in_queue[point_idx] = 1;
	point_types[point_idx] = PointType::CORE;
	results_[point_idx].cluster_id = cluster_id;
	results_[point_idx].point_type = PointType::CORE;

	// BFS-based cluster expansion
	std::queue<size_t> queue;
	auto reach = [&](const std::vector<size_t>& reached) {
		for (size_t idx : reached) {
			if (!visited[idx]) {
				if (!in_queue[idx]) {
					in_queue[idx] = 1;
					queue.push(idx);
				}
			} else if (point_types[idx] == PointType::NOISE) {
				// A point provisionally labelled noise that is density-reachable from a
				// core point becomes a border point of this cluster (standard DBSCAN).
				point_types[idx] = PointType::BORDER;
				results_[idx].point_type = PointType::BORDER;
				results_[idx].cluster_id = cluster_id;
			}
		}
	};
	reach(neighbors);

	// Scratch buffer reused across all region queries of this expansion (issue #60)
	std::vector<size_t> current_neighbors;

	while (!queue.empty()) {
		size_t current_idx = queue.front();
		queue.pop();

		visited[current_idx] = true;
		results_[current_idx].cluster_id = cluster_id;

		// Find neighbors of current point
		RegionQuery(index, current_idx, current_neighbors);
		results_[current_idx].neighbor_count = current_neighbors.size();

		// Standard minPts semantics: the eps-neighborhood includes the point itself
		if (current_neighbors.size() + 1 >= min_pts_) {
			// Current point is a core point: the cluster grows by its neighbors
			point_types[current_idx] = PointType::CORE;
			results_[current_idx].point_type = PointType::CORE;
			reach(current_neighbors);
		} else {
			// Current point is a border point
			point_types[current_idx] = PointType::BORDER;
			results_[current_idx].point_type = PointType::BORDER;
		}
	}
}

// ============================================================================
// Main Algorithm Implementation
// ============================================================================

void DBSCAN::Fit(const std::vector<std::vector<double>>& data) {
	if (data.empty()) {
		return;
	}

	const size_t n_points = data.size();
	const bool ragged = std::any_of(data.begin(), data.end(), [&data](const std::vector<double> &point) {
		return point.size() != data[0].size();
	});
	size_t width = data[0].size();
	std::vector<size_t> row_widths;
	if (ragged) {
		row_widths.reserve(n_points);
		for (const auto &point : data) {
			row_widths.push_back(point.size());
			width = std::max(width, point.size());
		}
	}

	std::vector<double> flat_data;
	flat_data.reserve(n_points * width);
	for (const auto &point : data) {
		flat_data.insert(flat_data.end(), point.begin(), point.end());
		flat_data.resize(flat_data.size() + (width - point.size()), 0.0);
	}

	if (!ragged) {
		FitFlat(flat_data, n_points, width);
		return;
	}
	n_features_ = data[0].size();
	use_sorted_1d_ = false;
	ResetResults(n_points);
	FitGeneral(NeighborIndex(flat_data, n_points, width, std::move(row_widths), eps_));
}

void DBSCAN::FitFlat(const std::vector<double>& flat_data, size_t n_points, size_t n_features) {
	if (flat_data.size() != n_points * n_features) {
		throw std::invalid_argument("DBSCAN::FitFlat: flat_data must hold n_points * n_features values");
	}
	if (n_points == 0) {
		return;
	}

	n_features_ = n_features;
	use_sorted_1d_ = n_features == 1;
	ResetResults(n_points);
	if (use_sorted_1d_) {
		FitSorted1D(flat_data);
	} else {
		FitGeneral(NeighborIndex(flat_data, n_points, n_features, {}, eps_));
	}
}

void DBSCAN::FitGeneral(const NeighborIndex& index) {
	const size_t n_points = index.n_points;
	std::vector<bool> visited(n_points, false);
	std::vector<uint8_t> in_queue(n_points, 0);
	std::vector<PointType> point_types(n_points, PointType::UNVISITED);
	int32_t cluster_id = 0;

	// Scratch buffer reused across all region queries of the fit (issue #60)
	std::vector<size_t> neighbors;

	// Main DBSCAN loop
	for (size_t i = 0; i < n_points; ++i) {
		if (!visited[i]) {
			visited[i] = true;

			// Find neighbors of point i
			RegionQuery(index, i, neighbors);
			results_[i].neighbor_count = neighbors.size();

			// Standard minPts semantics: the eps-neighborhood includes the point itself
			if (neighbors.size() + 1 < min_pts_) {
				// Mark as noise (for now; may become border point later)
				point_types[i] = PointType::NOISE;
				results_[i].cluster_id = -1;
				results_[i].point_type = PointType::NOISE;
			} else {
				// Start expanding cluster from this core point
				ExpandCluster(index, i, neighbors, cluster_id, visited, in_queue, point_types);
				cluster_id++;
			}
		}
	}

	AssignDensityScores();
}

void DBSCAN::FitSorted1D(const std::vector<double>& values) {
	auto check_interrupt = [this](size_t position) {
		if (interrupt_check_ && position % SWEEP_BLOCK_POINTS == 0) {
			interrupt_check_();
		}
	};
	const size_t n_points = values.size();
	check_interrupt(0);

	// The finite points by ascending value, and the position of each point in that order
	std::vector<size_t> sorted_order;
	sorted_order.reserve(n_points);
	for (size_t i = 0; i < n_points; ++i) {
		if (std::isfinite(values[i])) {
			sorted_order.push_back(i);
		}
	}
	std::stable_sort(sorted_order.begin(), sorted_order.end(),
	                 [&values](size_t a, size_t b) { return values[a] < values[b]; });
	const size_t m = sorted_order.size();
	std::vector<double> sorted_vals(m);
	std::vector<size_t> sorted_pos(n_points, NOT_SORTED);
	for (size_t p = 0; p < m; ++p) {
		sorted_vals[p] = values[sorted_order[p]];
		sorted_pos[sorted_order[p]] = p;
	}

	// The neighbours of sorted position p are the positions left..right around it; both bounds
	// only move forward. Core points at most eps from the previous core point share its
	// component, which becomes one cluster.
	std::vector<uint8_t> is_core(m, 0);
	std::vector<size_t> component(m, 0);              // of a core point
	std::vector<size_t> nearest_left_core(m, NOT_SORTED);
	std::vector<size_t> nearest_right_core(m, NOT_SORTED);
	size_t n_components = 0;
	size_t previous_core = NOT_SORTED;
	size_t left = 0;
	size_t right = 0;
	for (size_t p = 0; p < m; ++p) {
		check_interrupt(p);
		while (left < p && sorted_vals[p] - sorted_vals[left] > eps_) {
			++left;
		}
		right = std::max(right, p);
		while (right + 1 < m && sorted_vals[right + 1] - sorted_vals[p] <= eps_) {
			++right;
		}
		const size_t neighbor_count = right - left;
		results_[sorted_order[p]].neighbor_count = neighbor_count;
		nearest_left_core[p] = previous_core;
		// Standard minPts semantics: the eps-neighborhood includes the point itself
		if (neighbor_count + 1 >= min_pts_) {
			is_core[p] = 1;
			if (previous_core == NOT_SORTED || sorted_vals[p] - sorted_vals[previous_core] > eps_) {
				++n_components;
			}
			component[p] = n_components - 1;
			previous_core = p;
		}
	}
	size_t next_core = NOT_SORTED;
	for (size_t p = m; p-- > 0;) {
		nearest_right_core[p] = next_core;
		if (is_core[p]) {
			next_core = p;
		}
	}

	// Cluster ids are numbered by the first core point in input order, as the general
	// algorithm discovers them
	std::vector<int32_t> component_cluster(n_components, -1);
	int32_t next_cluster_id = 0;
	for (size_t i = 0; i < n_points; ++i) {
		check_interrupt(i);
		const size_t p = sorted_pos[i];
		if (p == NOT_SORTED) {
			// No neighbours: a cluster of its own for min_pts 1, else noise
			const bool core = 1 >= min_pts_;
			results_[i].point_type = core ? PointType::CORE : PointType::NOISE;
			results_[i].cluster_id = core ? next_cluster_id++ : -1;
		} else if (is_core[p]) {
			int32_t &cluster = component_cluster[component[p]];
			if (cluster == -1) {
				cluster = next_cluster_id++;
			}
			results_[i].point_type = PointType::CORE;
			results_[i].cluster_id = cluster;
		}
	}

	// A non-core point within eps of a core point is a border point. All core points within eps
	// on one side belong to one component, so the nearest one decides; between two clusters the
	// one expanded first (the lower id) claims the point.
	for (size_t p = 0; p < m; ++p) {
		check_interrupt(p);
		if (is_core[p]) {
			continue;
		}
		int32_t cluster = -1;
		const size_t left_core = nearest_left_core[p];
		if (left_core != NOT_SORTED && sorted_vals[p] - sorted_vals[left_core] <= eps_) {
			cluster = component_cluster[component[left_core]];
		}
		const size_t right_core = nearest_right_core[p];
		if (right_core != NOT_SORTED && sorted_vals[right_core] - sorted_vals[p] <= eps_) {
			const int32_t right_cluster = component_cluster[component[right_core]];
			cluster = cluster == -1 ? right_cluster : std::min(cluster, right_cluster);
		}
		auto &result = results_[sorted_order[p]];
		result.point_type = cluster == -1 ? PointType::NOISE : PointType::BORDER;
		result.cluster_id = cluster;
	}

	AssignDensityScores();
}

size_t DBSCAN::GetClusterCount() const {
	int32_t max_cluster = -1;
	for (const auto& pt : results_) {
		if (pt.cluster_id > max_cluster) {
			max_cluster = pt.cluster_id;
		}
	}
	return (max_cluster >= 0) ? (max_cluster + 1) : 0;
}

size_t DBSCAN::GetNoiseCount() const {
	size_t count = 0;
	for (const auto& pt : results_) {
		if (pt.cluster_id == -1) {
			count++;
		}
	}
	return count;
}

std::vector<double> DBSCAN::ComputeAnomalyScores() const {
	std::vector<double> scores;
	scores.reserve(results_.size());

	for (const auto& pt : results_) {
		if (pt.cluster_id == -1) {
			// Noise point: maximum anomaly score
			scores.push_back(1.0);
		} else {
			// Non-noise point: inverse of density score
			// Core points have higher scores (lower anomaly), border points lower scores (higher anomaly)
			if (pt.point_type == PointType::CORE) {
				// Core points are central to clusters: low anomaly
				scores.push_back(0.1 + (1.0 - pt.density_score) * 0.2);
			} else {
				// Border points are peripheral: moderate anomaly
				scores.push_back(0.3 + (1.0 - pt.density_score) * 0.3);
			}
		}
	}

	return scores;
}

size_t DBSCAN::GetLargestClusterSize() const {
	std::vector<size_t> cluster_sizes(GetClusterCount(), 0);
	for (const auto& pt : results_) {
		if (pt.cluster_id >= 0) {
			cluster_sizes[pt.cluster_id]++;
		}
	}

	size_t max_size = 0;
	for (size_t size : cluster_sizes) {
		max_size = std::max(max_size, size);
	}

	return max_size;
}

} // namespace anofox
} // namespace duckdb
