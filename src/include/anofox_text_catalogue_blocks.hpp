#pragma once
#include "anofox_text_catalogue_partition.hpp"
#include "anofox_text_runtime.hpp"
#include "anofox_text_numbers.hpp"
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace duckdb {
namespace anofox {
namespace catalogue {
struct AlignedDelete {
	void operator()(float *p) const {
		::operator delete[](p, std::align_val_t(64));
	}
};
// Immutable after publication. Text strings are numeric vocabulary entries only.
struct Block {
	size_t dimension, capacity, count = 0;
	std::unique_ptr<float[], AlignedDelete> vectors;
	std::vector<int32_t> keys;
	std::vector<uint64_t> rows, orders;
	std::vector<uint32_t> offsets, tokens, inverted_offsets, inverted_rows;
	std::vector<std::string> vocabulary;
	Block(size_t dimension, size_t capacity)
	    : dimension(dimension), capacity(capacity),
	      vectors(static_cast<float *>(::operator new[](dimension * capacity * sizeof(float), std::align_val_t(64)))) {
		keys.reserve(capacity);
		rows.reserve(capacity);
		orders.reserve(capacity);
	}
	void Finish(const std::vector<text_numbers::TokenSet> &sets) {
		text_numbers::TokenSet all;
		for (auto &set : sets)
			all.insert(set.begin(), set.end());
		vocabulary.assign(all.begin(), all.end());
		offsets.push_back(0);
		std::vector<std::vector<uint32_t>> inverted(vocabulary.size());
		for (size_t r = 0; r < sets.size(); ++r) {
			for (auto &token : sets[r]) {
				auto id = uint32_t(std::lower_bound(vocabulary.begin(), vocabulary.end(), token) - vocabulary.begin());
				tokens.push_back(id);
				inverted[id].push_back(uint32_t(r));
			}
			offsets.push_back(uint32_t(tokens.size()));
		}
		inverted_offsets.push_back(0);
		for (auto &list : inverted) {
			inverted_rows.insert(inverted_rows.end(), list.begin(), list.end());
			inverted_offsets.push_back(uint32_t(inverted_rows.size()));
		}
	}
	size_t Bytes() const {
		size_t bytes =
		    sizeof(*this) + dimension * capacity * sizeof(float) + keys.capacity() * sizeof(int32_t) +
		    (rows.capacity() + orders.capacity()) * sizeof(uint64_t) +
		    (offsets.capacity() + tokens.capacity() + inverted_offsets.capacity() + inverted_rows.capacity()) *
		        sizeof(uint32_t) +
		    vocabulary.capacity() * sizeof(std::string);
		for (auto &word : vocabulary)
			bytes += word.capacity() + 1;
		return bytes;
	}
	static constexpr size_t QUERY_TILE_ROWS = 16;
	// Keep candidate floats in L1 while a small group of queries reuses them.
	size_t ScoringRows() const {
		return std::max(size_t(1), (24 * 1024) / (dimension * sizeof(float)));
	}
	void PrepareOverlap(const text_numbers::TokenSet &query_tokens, std::vector<uint32_t> &overlap) const {
		if (query_tokens.empty()) {
			overlap.clear();
			return;
		}
		overlap.assign(count, 0);
		for (auto &token : query_tokens) {
			auto it = std::lower_bound(vocabulary.begin(), vocabulary.end(), token);
			if (it == vocabulary.end() || *it != token)
				continue;
			const auto t = size_t(it - vocabulary.begin());
			for (size_t i = inverted_offsets[t]; i < inverted_offsets[t + 1]; ++i)
				++overlap[inverted_rows[i]];
		}
	}
	// The caller checks cancellation between cache tiles. Prepared overlaps use
	// block row indexes and are built once per query/block, not per cache tile.
	void ScorePreparedRange(const float *query, size_t query_token_count, const std::vector<uint32_t> &overlap,
	                        TopTwo &top, size_t begin, size_t end) const {
		auto add = [&](size_t r, double score) {
			if (!overlap.empty() && overlap[r])
				score +=
				    .75 * (double(overlap[r]) / (query_token_count + .25 * (offsets[r + 1] - offsets[r] - overlap[r])));
			top.Add({score, keys[r], rows[r], orders[r]});
		};
		for (size_t r = begin; r < end; ++r)
			add(r, CatalogueDotScore(query, vectors.get() + r * dimension, dimension));
	}
	void ScoreRange(const float *query, const text_numbers::TokenSet &tokens, TopTwo &top,
	                std::vector<uint32_t> &scratch, size_t begin, size_t end) const {
		PrepareOverlap(tokens, scratch);
		for (size_t row = begin; row < end; row += 256) {
			TextInterruptScope::Check();
			ScorePreparedRange(query, tokens.size(), scratch, top, row, std::min(end, row + 256));
		}
	}
	void Score(const float *query, const text_numbers::TokenSet &tokens, TopTwo &top,
	           std::vector<uint32_t> &scratch) const {
		ScoreRange(query, tokens, top, scratch, 0, count);
	}

	void Score(const float *query, const text_numbers::TokenSet &tokens, TopTwo &top) const {
		std::vector<uint32_t> scratch;
		Score(query, tokens, top, scratch);
	}
};
} // namespace catalogue
} // namespace anofox
} // namespace duckdb
