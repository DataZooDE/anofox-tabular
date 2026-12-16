#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#if defined(__AVX__)
#include <immintrin.h>
#endif

namespace duckdb {
namespace anofox {
// Scoring helper for the normalized embedding vectors supplied by Embedder.
inline double CatalogueDotScore(const float *a, const float *b, size_t count) {
	// Fixed lanes preserve evaluation order independently of tiles and workers.
	// Compile with contraction disabled: round each float product before widening.
	double lanes[8] = {};
	size_t i = 0;
#if defined(__AVX__)
	// Two 128-bit float products avoid a cross-lane extract before widening.
	// These are the same eight IEEE additions, in the same order as the fallback.
	auto low = _mm256_setzero_pd(), high = _mm256_setzero_pd();
	for (; i + 8 <= count; i += 8) {
		low = _mm256_add_pd(low, _mm256_cvtps_pd(_mm_mul_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i))));
		high = _mm256_add_pd(high, _mm256_cvtps_pd(_mm_mul_ps(_mm_loadu_ps(a + i + 4), _mm_loadu_ps(b + i + 4))));
	}
	_mm256_storeu_pd(lanes, low);
	_mm256_storeu_pd(lanes + 4, high);
#else
	for (; i + 8 <= count; i += 8)
		for (size_t lane = 0; lane < 8; ++lane)
			lanes[lane] += double(a[i + lane] * b[i + lane]);
#endif
	for (; i < count; ++i)
		lanes[i % 8] += double(a[i] * b[i]);
	double dot = 0;
	for (auto value : lanes)
		dot += value;
	// Test finiteness before clamping: std::min(1.0, NaN) returns 1.0.
	return std::isfinite(dot) ? std::max(-1.0, std::min(1.0, dot)) : 0.0;
}
inline double CatalogueDotScore(const std::vector<float> &a, const std::vector<float> &b) {
	return CatalogueDotScore(a.data(), b.data(), a.size());
}
} // namespace anofox
} // namespace duckdb
