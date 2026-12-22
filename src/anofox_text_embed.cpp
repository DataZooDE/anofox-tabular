#include "anofox_text_embed.hpp"
#include "anofox_trace.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <stdexcept>
#include <fstream>
#include <map>
#include <mutex>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include "duckdb.hpp"
#include "duckdb_compat.hpp"
#include "duckdb/common/string_util.hpp"

namespace duckdb {
namespace anofox {
namespace text_embed {
namespace {
void Need(bool ok, const char *message) {
	if (!ok)
		throw std::invalid_argument(std::string("text_embed: ") + message);
}
void Check(const Batch &b) {
	Need(b.rows <= std::numeric_limits<size_t>::max() / MAX_TOKENS, "batch too large");
	Need(b.columns <= MAX_TOKENS && (b.rows == 0 ? b.columns == 0 : b.columns > 0), "invalid batch shape");
	const auto n = b.rows * b.columns;
	Need(b.source_rows.size() == b.rows && b.input_ids.size() == n && b.attention_mask.size() == n &&
	         b.token_type_ids.size() == n,
	     "invalid batch buffers");
	for (size_t r = 0; r < b.rows; ++r) {
		bool padded = false;
		size_t active = 0;
		for (size_t t = 0; t < b.columns; ++t) {
			auto i = r * b.columns + t;
			Need(b.input_ids[i] >= 0 && b.input_ids[i] < 250048, "token outside model vocabulary");
			Need(b.token_type_ids[i] == 0, "embedding models require zero token type IDs");
			Need(b.attention_mask[i] == 0 || b.attention_mask[i] == 1, "mask must be binary");
			if (!b.attention_mask[i])
				padded = true;
			else {
				Need(!padded, "mask must use right padding");
				++active;
			}
		}
		Need(active > 0, "all-masked row");
	}
}
} // namespace
Kind ParseKind(const std::string &kind) {
	if (StringUtil::Lower(kind) == "query")
		return Kind::Query;
	if (StringUtil::Lower(kind) == "passage")
		return Kind::Passage;
	throw std::invalid_argument("text_embed: kind must be 'query' or 'passage'");
}
std::string Prefix(const std::string &text, Kind kind) {
	Need(kind == Kind::Passage || kind == Kind::Query, "invalid kind");
	return (kind == Kind::Query ? "query: " : "passage: ") + text;
}
std::string BoundedPrefix(const std::string &text, Kind kind, bool truncate, bool &truncated, bool uses_prefix) {
	Need(kind == Kind::Passage || kind == Kind::Query, "invalid kind");
	const auto prefix = uses_prefix ? Prefix("", kind) : std::string();
	size_t bytes = std::min(text.size(), MAX_INPUT_BYTES - prefix.size());
	truncated = bytes < text.size();
	Need(truncate || !truncated, "input exceeds byte limit with truncate=false");
	// Move back from a continuation byte so the retained prefix ends before its code point.
	if (truncated)
		while (bytes && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80)
			--bytes;
	return prefix + text.substr(0, bytes);
}
std::optional<std::vector<int64_t>> Tokenize(const UnigramTokenizer &tokenizer, const std::optional<std::string> &text,
                                             Kind kind, bool truncate, int64_t vocabulary_rows, bool *truncated,
                                             bool uses_prefix) {
	Need(kind == Kind::Passage || kind == Kind::Query, "invalid kind");
	if (!text)
		return std::nullopt;
	Need(tokenizer.IsLoaded(), "tokenizer is not loaded");
	Need(tokenizer.MaxTokenId() < vocabulary_rows, "tokenizer exceeds embedding vocabulary");
	// One sentinel token beyond the budget detects truncation without retaining an unbounded token list.
	bool was_truncated = false;
	auto bounded = BoundedPrefix(*text, kind, truncate, was_truncated, uses_prefix);
	auto tokens = tokenizer.Encode(bounded, MAX_TOKENS + 1);
	if (tokens.ids.size() > MAX_TOKENS) {
		Need(truncate, "input exceeds 512 tokens with truncate=false");
		was_truncated = true;
		tokens.ids.resize(MAX_TOKENS);
		tokens.ids.back() = tokenizer.SequenceEndTokenId();
	}
	if (truncated)
		*truncated = was_truncated;
	return tokens.ids;
}
Batch Layout(const std::vector<std::optional<std::vector<int64_t>>> &rows, int64_t pad_id) {
	Need(pad_id >= 0 && pad_id < VOCABULARY_ROWS, "invalid padding ID");
	Batch b;
	for (size_t r = 0; r < rows.size(); ++r)
		if (rows[r]) {
			Need(!rows[r]->empty() && rows[r]->size() <= MAX_TOKENS, "invalid token count");
			b.source_rows.push_back(r);
			b.columns = std::max(b.columns, rows[r]->size());
		}
	b.rows = b.source_rows.size();
	Need(b.rows <= std::numeric_limits<size_t>::max() / MAX_TOKENS, "batch too large");
	b.input_ids.assign(b.rows * b.columns, pad_id);
	b.attention_mask.assign(b.input_ids.size(), 0);
	b.token_type_ids.assign(b.input_ids.size(), 0);
	for (size_t r = 0; r < b.rows; ++r) {
		const auto &ids = *rows[b.source_rows[r]];
		std::copy(ids.begin(), ids.end(), b.input_ids.begin() + r * b.columns);
		std::fill_n(b.attention_mask.begin() + r * b.columns, ids.size(), 1);
	}
	Check(b);
	return b;
}
Batch Row(const Batch &batch, size_t row) {
	Check(batch);
	Need(row < batch.rows, "row outside batch");
	size_t n = 0;
	for (size_t t = 0; t < batch.columns; ++t)
		n += batch.attention_mask[row * batch.columns + t];
	std::vector<int64_t> ids(batch.input_ids.begin() + row * batch.columns,
	                         batch.input_ids.begin() + row * batch.columns + n);
	auto b = Layout({std::move(ids)}, 1);
	b.source_rows[0] = batch.source_rows[row];
	return b;
}
std::vector<Vector> MeanPool(const std::vector<float> &hidden, const Batch &batch, size_t dimension) {
	Check(batch);
	Need(dimension == 384 || dimension == 768, "unsupported embedding dimension");
	Need(batch.input_ids.size() <= std::numeric_limits<size_t>::max() / dimension, "hidden shape overflow");
	Need(hidden.size() == batch.input_ids.size() * dimension, "hidden tensor must match [B,T,model_dimension]");
	std::vector<Vector> out(batch.rows, Vector(dimension));
	for (size_t r = 0; r < batch.rows; ++r) {
		std::vector<double> sums(dimension, 0);
		size_t count = 0;
		for (size_t t = 0; t < batch.columns; ++t) {
			const auto i = r * batch.columns + t;
			if (!batch.attention_mask[i])
				continue;
			++count;
			for (size_t d = 0; d < dimension; ++d) {
				Need(std::isfinite(hidden[i * dimension + d]), "nonfinite hidden value");
				sums[d] += hidden[i * dimension + d];
			}
		}
		for (size_t d = 0; d < dimension; ++d)
			out[r][d] = float(sums[d] / count);
	}
	return out;
}
std::vector<Vector> ClsPool(const std::vector<float> &hidden, const Batch &batch, size_t dimension) {
	Check(batch);
	Need(dimension == 768, "unsupported CLS embedding dimension");
	Need(batch.input_ids.size() <= std::numeric_limits<size_t>::max() / dimension, "hidden shape overflow");
	Need(hidden.size() == batch.input_ids.size() * dimension, "hidden tensor must match [B,T,model_dimension]");
	std::vector<Vector> out(batch.rows, Vector(dimension));
	for (size_t r = 0; r < batch.rows; ++r) {
		const auto begin = hidden.begin() + r * batch.columns * dimension;
		std::copy_n(begin, dimension, out[r].begin());
		for (auto value : out[r])
			Need(std::isfinite(value), "nonfinite CLS value");
	}
	return out;
}
Vector Normalize(const Vector &pooled) {
	double squares = 0;
	for (auto v : pooled) {
		Need(std::isfinite(v), "nonfinite pooled value");
		squares += double(v) * v;
	}
	Need(squares > 0, "cannot normalize a zero vector");
	Vector out(pooled.size());
	const auto norm = std::sqrt(squares);
	for (size_t i = 0; i < pooled.size(); ++i)
		out[i] = float(pooled[i] / norm);
	return out;
}
std::vector<std::optional<Vector>> Restore(const Batch &batch, const std::vector<Vector> &vectors, size_t input_rows) {
	Check(batch);
	Need(vectors.size() == batch.rows, "output row count mismatch");
	std::vector<std::optional<Vector>> out(input_rows);
	for (size_t r = 0; r < batch.rows; ++r) {
		auto i = batch.source_rows[r];
		Need(i < input_rows && !out[i], "invalid source row mapping");
		out[i] = vectors[r];
	}
	return out;
}
const ModelSpec &GetModelSpec(const std::string &name) {
	static const ModelSpec small {"multilingual-e5-small", 384, 250037, "614241f622f53c4eeff9890bdc4f31cfecc418b3"};
	static const ModelSpec granite {"granite-embedding-278m-multilingual", 768, 250002, "a9cb5338491faf32b73dd17b714a31821c021bbf", false, true};
	if (name == granite.name)
		return granite;
	if (name == small.name)
		return small;
	throw std::invalid_argument("text_embed: unknown model '" + name +
	                            "'. Available models: granite-embedding-278m-multilingual, multilingual-e5-small");
}
size_t BucketLength(size_t length) {
	Need(length > 0 && length <= MAX_TOKENS, "invalid token count");
	for (size_t width : {16, 32, 64, 128, 256, 512})
		if (length <= width)
			return width;
	throw std::invalid_argument("text_embed: invalid token count");
}
std::vector<Batch> Buckets(const std::vector<std::optional<std::vector<int64_t>>> &rows, int64_t pad_id) {
	std::map<size_t, std::vector<size_t>> groups;
	for (size_t i = 0; i < rows.size(); ++i)
		if (rows[i])
			groups[BucketLength(rows[i]->size())].push_back(i);
	std::vector<Batch> result;
	for (const auto &group : groups) {
		const auto width = group.first, limit = std::min(size_t(32), size_t(1024) / width);
		for (size_t begin = 0; begin < group.second.size(); begin += limit) {
			Batch b;
			b.rows = std::min(limit, group.second.size() - begin);
			b.columns = width;
			b.input_ids.assign(b.rows * width, pad_id);
			b.attention_mask.assign(b.rows * width, 0);
			b.token_type_ids.assign(b.rows * width, 0);
			for (size_t r = 0; r < b.rows; ++r) {
				auto source = group.second[begin + r];
				b.source_rows.push_back(source);
				const auto &ids = *rows[source];
				std::copy(ids.begin(), ids.end(), b.input_ids.begin() + r * width);
				std::fill_n(b.attention_mask.begin() + r * width, ids.size(), 1);
			}
			Check(b);
			result.push_back(std::move(b));
		}
	}
	return result;
}
namespace {
std::string ReadResource(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		throw std::invalid_argument("text_embed: cannot read " + path);
	return std::string(std::istreambuf_iterator<char>(in), {});
}
} // namespace
std::shared_ptr<Embedder> AcquireEmbedder(const TextModelMetadata &metadata,
                                          const std::function<std::shared_ptr<Embedder>()> &loader) {
	struct Entry {
		InterruptibleMutex mutex;
		std::shared_ptr<Embedder> model;
	};
	static InterruptibleMutex mutex;
	static std::map<std::tuple<std::string, std::string, std::string>, std::shared_ptr<Entry>> entries;
	std::shared_ptr<Entry> entry;
	{
		auto guard = LockInterruptibly(mutex);
		auto &slot = entries[{metadata.name, metadata.revision, metadata.format}];
		if (!slot)
			slot = std::make_shared<Entry>();
		entry = slot;
	}
	auto guard = LockInterruptibly(entry->mutex);
	if (!entry->model)
		entry->model = loader();
	return entry->model;
}
std::optional<CachedEmbedding> EmbeddingLRUCache::Get(const CacheKey &key) {
	std::lock_guard<std::mutex> guard(mutex_);
	const auto it = entries_.find(key);
	if (it == entries_.end())
		return std::nullopt;
	recency_.splice(recency_.begin(), recency_, it->second.position);
	return it->second.value;
}
void EmbeddingLRUCache::Put(CacheKey key, CachedEmbedding value) {
	std::lock_guard<std::mutex> guard(mutex_);
	if (!capacity_)
		return;
	const auto it = entries_.find(key);
	if (it != entries_.end()) {
		it->second.value = std::move(value);
		recency_.splice(recency_.begin(), recency_, it->second.position);
		return;
	}
	Evict(capacity_ - 1);
	recency_.push_front(nullptr);
	try {
		const auto entry = entries_.emplace(std::move(key), Entry {std::move(value), recency_.begin()}).first;
		recency_.front() = &entry->first;
	} catch (...) {
		recency_.pop_front();
		throw;
	}
}
void EmbeddingLRUCache::SetCapacity(size_t capacity) {
	std::lock_guard<std::mutex> guard(mutex_);
	capacity_ = capacity;
	Evict(capacity_);
}
size_t EmbeddingLRUCache::Capacity() const {
	std::lock_guard<std::mutex> guard(mutex_);
	return capacity_;
}
size_t EmbeddingLRUCache::Size() const {
	std::lock_guard<std::mutex> guard(mutex_);
	return entries_.size();
}
void EmbeddingLRUCache::Clear() {
	std::lock_guard<std::mutex> guard(mutex_);
	Evict(0);
}
//! Requires mutex_. Drops the least recently used entries beyond the limit.
void EmbeddingLRUCache::Evict(size_t limit) {
	while (entries_.size() > limit) {
		entries_.erase(entries_.find(*recency_.back()));
		recency_.pop_back();
	}
}
Embedder::Embedder(const std::string &directory, const std::string &model, const std::string &format,
                   const TextArtifact *expected_weights)
    : spec_(GetModelSpec(model)) {
	Need(format == "f32" || format == "q8", "unknown weight format");
	Need(tokenizer_.Load(directory + "/tokenizer.json"), "tokenizer load failed");
	Need(tokenizer_.MaxTokenId() < spec_.vocabulary_rows, "tokenizer exceeds model vocabulary");
	auto graph = ReadResource(directory + "/graph.onnx"),
	     mapping = ReadResource(directory + "/" + format + ".map.json");
	TextModelResources resources {
	    graph.data(), graph.size(), mapping.data(), mapping.size(), "anofox-ner-weights-v2", 512, false, true};
	runtime_ = std::make_unique<TextGgmlModel>(model, directory + "/" + format + ".safetensors", resources,
	                                           std::function<void(size_t)>(), expected_weights);
}
size_t Embedder::SyncCacheCapacity() {
	auto *context = TextInterruptScope::Context();
	Value setting;
	if (context && duckdb_compat::TryGetContextSetting(*context, "anofox_tab_text_cache_size", setting) &&
	    !setting.IsNull())
		cache_.SetCapacity(static_cast<size_t>(std::max<int64_t>(0, setting.GetValue<int64_t>())));
	return cache_.Capacity();
}
void Embedder::Remember(const std::string &text, Kind kind, bool truncate, const Vector &vector, bool truncated) {
	// The cache is bounded by entries, so an entry must not hold an unbounded text.
	if (text.size() <= MAX_INPUT_BYTES)
		cache_.Put({kind, truncate, text}, {vector, truncated});
}
std::optional<CachedEmbedding> Embedder::LookupCached(const std::string &text, Kind kind, bool truncate) {
	if (!SyncCacheCapacity())
		return std::nullopt;
	return cache_.Get({kind, truncate, text});
}
std::vector<Batch> Embedder::MakeBatches(const std::vector<std::optional<std::vector<int64_t>>> &tokens,
                                         bool bucketed) const {
	if (bucketed)
		return Buckets(tokens, tokenizer_.PaddingTokenId());
	std::vector<Batch> batches;
	for (size_t i = 0; i < tokens.size(); ++i)
		if (tokens[i]) {
			auto b = Layout({tokens[i]}, tokenizer_.PaddingTokenId());
			b.source_rows[0] = i;
			batches.push_back(std::move(b));
		}
	return batches;
}
void Embedder::RunBatchesPipelined(const std::vector<Batch> &batches, bool coalesce,
                                   std::vector<std::optional<Vector>> &vectors) {
	const TextOutputSpec output {"hidden", {-1, -2, int64_t(spec_.dimension)}};
	// Two batches per executor: one running, one queued. This also bounds the hidden states kept alive.
	const auto max_in_flight = (std::max)(size_t(1), static_cast<size_t>(runtime_->PoolSlotCount()) * 2);
	std::deque<TextGgmlModel::PendingBatch> in_flight; // destroying it cancels what has not started
	size_t submitted = 0;
	const auto refill = [&] {
		for (; submitted < batches.size() && in_flight.size() < max_in_flight; ++submitted) {
			TextInterruptScope::Check();
			const auto &b = batches[submitted];
			std::vector<size_t> lengths(b.rows, 0);
			for (size_t r = 0; r < b.rows; ++r)
				for (size_t t = 0; t < b.columns; ++t)
					lengths[r] += b.attention_mask[r * b.columns + t];
			in_flight.push_back(runtime_->SubmitBatch(b.input_ids, lengths, b.columns, true, output, nullptr, coalesce));
		}
	};
	refill();
	for (const auto &b : batches) {
		TextInterruptScope::Check();
		const auto hidden = in_flight.front().Get();
		in_flight.pop_front();
		refill(); // before pooling, so that no executor waits for this thread
		const auto pooled = spec_.cls_pooling ? ClsPool(hidden, b, spec_.dimension) : MeanPool(hidden, b, spec_.dimension);
		for (size_t r = 0; r < b.rows; ++r)
			vectors[b.source_rows[r]] = Normalize(pooled[r]);
	}
}
std::vector<std::optional<Vector>>
Embedder::EmbedTokens(const std::vector<std::optional<std::vector<int64_t>>> &tokenized,
                      const std::vector<std::optional<std::string>> &keys, const std::vector<bool> &truncated_flags,
                      Kind kind, bool bucketed, bool truncate, bool coalesce) {
	Need(truncated_flags.empty() || truncated_flags.size() == tokenized.size(), "truncation flag count mismatch");
	const auto truncated_texts = std::count(truncated_flags.begin(), truncated_flags.end(), true);
	if (truncated_texts)
		AnofoxTrace(AnofoxLogLevel::Info, "text_embed: truncated " + std::to_string(truncated_texts) +
		                                      " distinct text(s) in chunk to byte/token limits");
	std::vector<std::optional<Vector>> vectors(tokenized.size());
	RunBatchesPipelined(MakeBatches(tokenized, bucketed), coalesce, vectors);
	if (bucketed && coalesce && keys.size() == tokenized.size() && SyncCacheCapacity() > 0) {
		for (size_t i = 0; i < vectors.size(); ++i) {
			const bool truncated = !truncated_flags.empty() && truncated_flags[i];
			// truncate=false never yields a vector for a truncated text, so it must not find one.
			if (vectors[i] && keys[i] && (truncate || !truncated))
				Remember(*keys[i], kind, truncate, *vectors[i], truncated);
		}
	}
	return vectors;
}
std::vector<std::optional<Vector>> Embedder::Embed(const std::vector<std::optional<std::string>> &texts, Kind kind,
                                                   bool bucketed, bool truncate, bool coalesce, std::vector<bool> *truncation) {
	// Equal texts share one tokenization and one forward pass. `tokens`, `first_rows`
	// and `vectors` are per distinct text; the views point into the caller's `texts`.
	constexpr auto NO_TEXT = std::numeric_limits<size_t>::max();
	std::unordered_map<std::string_view, size_t> distinct;
	std::vector<size_t> distinct_ids(texts.size(), NO_TEXT), first_rows;
	std::vector<bool> distinct_truncated, cached;
	std::vector<std::optional<std::vector<int64_t>>> tokens;
	std::vector<std::optional<Vector>> vectors;
	const bool use_cache = bucketed && coalesce && SyncCacheCapacity() > 0;
	size_t truncated_rows = 0;
	if (truncation) truncation->assign(texts.size(), false);
	for (size_t i = 0; i < texts.size(); ++i) {
		TextInterruptScope::Check();
		if (!texts[i])
			continue;
		const auto entry = distinct.emplace(std::string_view(*texts[i]), tokens.size());
		const auto id = entry.first->second;
		if (entry.second) {
			bool truncated = false;
			std::optional<CachedEmbedding> hit;
			if (use_cache)
				hit = cache_.Get({kind, truncate, *texts[i]});
			cached.push_back(hit.has_value());
			if (hit) {
				// Cached texts keep a null token row, which no batch includes.
				truncated = hit->truncated;
				tokens.emplace_back();
				vectors.emplace_back(std::move(hit->vector));
			} else {
				tokens.push_back(Tokenize(tokenizer_, texts[i], kind, truncation ? true : truncate, spec_.vocabulary_rows, &truncated, spec_.uses_prefix));
				if (truncation && truncated && !truncate) tokens.back().reset();
				vectors.emplace_back();
			}
			distinct_truncated.push_back(truncated);
			first_rows.push_back(i);
		}
		distinct_ids[i] = id;
		if (truncation) (*truncation)[i] = distinct_truncated[id];
		truncated_rows += distinct_truncated[id];
	}
	if (truncated_rows)
		AnofoxTrace(AnofoxLogLevel::Info, "text_embed: truncated " + std::to_string(truncated_rows) +
		                                      " row(s) in chunk to byte/token limits");
	RunBatchesPipelined(MakeBatches(tokens, bucketed), coalesce, vectors);
	if (use_cache)
		for (size_t id = 0; id < vectors.size(); ++id)
			if (!cached[id] && vectors[id])
				Remember(*texts[first_rows[id]], kind, truncate, *vectors[id], distinct_truncated[id]);
	std::vector<std::optional<Vector>> out(texts.size());
	// Backwards, a text's first row comes last: every earlier use has been copied by
	// then, so the vector itself can be moved.
	for (size_t i = texts.size(); i-- > 0;) {
		const auto id = distinct_ids[i];
		if (id == NO_TEXT)
			continue;
		if (first_rows[id] == i)
			out[i] = std::move(vectors[id]);
		else
			out[i] = vectors[id];
	}
	return out;
}

} // namespace text_embed
} // namespace anofox
} // namespace duckdb
