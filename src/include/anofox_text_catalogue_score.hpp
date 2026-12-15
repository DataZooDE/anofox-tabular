#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace duckdb {
namespace anofox {
// Scoring helper for the normalized embedding vectors supplied by Embedder.
inline double CatalogueDotScore(const std::vector<float> &a, const std::vector<float> &b) {
	double dot = 0, aa = 0, bb = 0;
	for (size_t i = 0; i < a.size(); ++i) {
		dot += double(a[i]) * b[i];
		aa += double(a[i]) * a[i];
		bb += double(b[i]) * b[i];
	}
	return std::max(-1.0, std::min(1.0, dot / std::sqrt(aa * bb)));
}
} // namespace anofox
} // namespace duckdb
