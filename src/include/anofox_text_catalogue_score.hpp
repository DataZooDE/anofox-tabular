#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#if defined(__AVX__) || defined(__AVX2__)
#include <immintrin.h>
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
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
// Single-precision prefilter for vectors of at most unit length, as Embedder returns them.
// Rounding in any summation order of n products changes the result by at most about
// n * 2^-24 * sum(|a[i] * b[i]|), so by less than 6.2e-5 for n <= 1024. EPS covers that
// error plus the rounding of the exact score. The approximation depends on the
// instruction set: use it only to skip pairs, never as a score.
inline constexpr double CATALOGUE_DOT_PREFILTER_EPS = 1e-4;
inline constexpr size_t CATALOGUE_DOT_PREFILTER_MAX_DIM = 1024;
inline float CatalogueDotPrefilter(const float *a, const float *b, size_t count) {
	size_t i = 0;
	float lanes[8] = {};
#if defined(__AVX__) || defined(__AVX2__)
	auto low = _mm256_setzero_ps(), high = _mm256_setzero_ps();
	for (; i + 16 <= count; i += 16) {
#if defined(__AVX2__) && defined(__FMA__)
		low = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), low);
		high = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), high);
#else
		low = _mm256_add_ps(low, _mm256_mul_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i)));
		high = _mm256_add_ps(high, _mm256_mul_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8)));
#endif
	}
	_mm256_storeu_ps(lanes, _mm256_add_ps(low, high));
#elif defined(__aarch64__) || defined(_M_ARM64)
	auto low = vdupq_n_f32(0.0f), high = vdupq_n_f32(0.0f);
	for (; i + 8 <= count; i += 8) {
		low = vfmaq_f32(low, vld1q_f32(a + i), vld1q_f32(b + i));
		high = vfmaq_f32(high, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
	}
	vst1q_f32(lanes, low);
	vst1q_f32(lanes + 4, high);
#else
	for (; i + 4 <= count; i += 4)
		for (size_t lane = 0; lane < 4; ++lane)
			lanes[lane] += a[i + lane] * b[i + lane];
#endif
	float dot = 0;
	for (; i < count; ++i)
		dot += a[i] * b[i];
	for (const auto value : lanes)
		dot += value;
	return dot;
}
// True only if CatalogueDotScore(a, b, count) is certainly below the cutoff. Pairs that
// the error bound does not cover (more dimensions, nonfinite values, or cutoffs at/below
// the -1.0 clamp floor where a clamped value ties instead of losing) are never rejected.
inline bool CatalogueDotPrefilterRejects(const float *a, const float *b, size_t count, double cutoff,
                                         double eps = CATALOGUE_DOT_PREFILTER_EPS) {
	if (cutoff <= -1.0 || count > CATALOGUE_DOT_PREFILTER_MAX_DIM)
		return false;
	const auto approx = CatalogueDotPrefilter(a, b, count);
	return std::isfinite(approx) && static_cast<double>(approx) < cutoff - eps;
}
} // namespace anofox
} // namespace duckdb
