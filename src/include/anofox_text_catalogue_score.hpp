#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace duckdb {
namespace anofox {
// Scoring helper for the normalized embedding vectors supplied by Embedder.
inline double CatalogueDotScore(const std::vector<float> &a, const std::vector<float> &b) {
	double dot = 0;
	for (size_t i = 0; i < a.size(); ++i) {
		dot += double(a[i]) * b[i];
	}
	// Test finiteness before clamping: std::min(1.0, NaN) returns 1.0.
	return std::isfinite(dot) ? std::max(-1.0, std::min(1.0, dot)) : 0.0;
}
} // namespace anofox
} // namespace duckdb
