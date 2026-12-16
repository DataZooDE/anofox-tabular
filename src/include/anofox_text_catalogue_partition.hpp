#pragma once
#include "anofox_text_catalogue_score.hpp"
#include <array>
#include <cstdint>
#include <limits>

namespace duckdb {
namespace anofox {
namespace catalogue {
struct Hit {
	double score = -std::numeric_limits<double>::infinity();
	int32_t key = -1;
	uint64_t row = 0;
	uint64_t order = 0;
};
inline bool Better(const Hit &a, const Hit &b) {
	return a.key >= 0 && (b.key < 0 || a.score > b.score ||
	                      (a.score == b.score && (a.key < b.key || (a.key == b.key && a.order < b.order))));
}
struct TopTwo {
	std::array<Hit, 2> hits;
	void Add(Hit hit) {
		if (hit.key < 0)
			return;
		for (auto &existing : hits) {
			if (existing.key == hit.key) {
				if (Better(hit, existing))
					existing = hit;
				if (Better(hits[1], hits[0]))
					std::swap(hits[0], hits[1]);
				return;
			}
		}
		if (Better(hit, hits[0])) {
			hits[1] = hits[0];
			hits[0] = hit;
		} else if (Better(hit, hits[1]))
			hits[1] = hit;
	}
	void Merge(const TopTwo &other) {
		for (auto hit : other.hits)
			if (hit.key >= 0)
				Add(hit);
	}
};
} // namespace catalogue
} // namespace anofox
} // namespace duckdb
