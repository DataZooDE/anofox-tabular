#pragma once
// Test-only adapter harness. Runtime/registry ownership remains in Lane R.
#include "anofox_text_extract.hpp"
#include "anofox_ggml_adapter/ggml_engine.hpp"
#include "anofox_ggml_adapter/ggml_lower.hpp"
#include <iostream>
#include "yyjson.hpp"
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#ifndef _WIN32
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
namespace extract_test {
using namespace duckdb_yyjson;
using namespace duckdb::anofox::text_extract;
namespace adapter = ::anofox::ggml_adapter;
inline void Need(bool condition, const std::string &message) {
	if (!condition)
		throw std::runtime_error("GLiNER2 fixture: " + message);
}
struct Json {
	yyjson_val *v;
	Json operator[](const char *name) const {
		auto x = yyjson_obj_get(v, name);
		Need(x != nullptr, std::string("missing ") + name);
		return {x};
	}
	Json operator[](size_t i) const {
		auto x = yyjson_arr_get(v, i);
		Need(x != nullptr, "missing array item");
		return {x};
	}
	size_t size() const {
		Need(yyjson_is_arr(v), "expected array");
		return yyjson_arr_size(v);
	}
	std::string str() const {
		Need(yyjson_is_str(v), "expected string");
		return {yyjson_get_str(v), yyjson_get_len(v)};
	}
	int64_t integer() const {
		Need(yyjson_is_int(v), "expected integer");
		return yyjson_get_sint(v);
	}
	double number() const {
		Need(yyjson_is_num(v), "expected number");
		return yyjson_get_num(v);
	}
	bool flag() const {
		Need(yyjson_is_bool(v), "expected bool");
		return yyjson_get_bool(v);
	}
	std::vector<int64_t> ints() const {
		std::vector<int64_t> out;
		for (size_t i = 0; i < size(); ++i)
			out.push_back((*this)[i].integer());
		return out;
	}
	std::vector<float> floats() const {
		std::vector<float> out;
		for (size_t i = 0; i < size(); ++i)
			out.push_back(float((*this)[i].number()));
		return out;
	}
	std::vector<std::string> strings() const {
		std::vector<std::string> out;
		for (size_t i = 0; i < size(); ++i)
			out.push_back((*this)[i].str());
		return out;
	}
	std::string dump() const {
		size_t n;
		char *s = yyjson_val_write(v, 0, &n);
		Need(s != nullptr, "JSON write");
		std::string out(s, n);
		free(s);
		return out;
	}
};
struct Document {
	std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc {nullptr, yyjson_doc_free};
	explicit Document(const std::string &path) {
		std::ifstream in(path);
		Need(in.good(), "cannot read " + path);
		std::string data((std::istreambuf_iterator<char>(in)), {});
		doc.reset(yyjson_read(data.data(), data.size(), 0));
		Need(bool(doc), "invalid JSON " + path);
	}
	Json root() const {
		return {yyjson_doc_get_root(doc.get())};
	}
};
inline std::string Quote(const std::string &s) {
	auto d = yyjson_mut_doc_new(nullptr);
	auto v = yyjson_mut_strncpy(d, s.data(), s.size());
	yyjson_mut_doc_set_root(d, v);
	size_t n;
	char *data = yyjson_mut_write(d, 0, &n);
	std::string out(data, n);
	free(data);
	yyjson_mut_doc_free(d);
	return out;
}
struct Weights {
	const uint8_t *data = nullptr;
	size_t size = 0, base = 0;
	std::vector<uint8_t> fallback;
	std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> header {nullptr, yyjson_doc_free};
	explicit Weights(const std::string &path) {
#ifndef _WIN32
		int fd = open(path.c_str(), O_RDONLY);
		Need(fd >= 0, "cannot open weights");
		struct stat st {};
		if (fstat(fd, &st) || st.st_size < 8) {
			close(fd);
			throw std::runtime_error("invalid weight length");
		}
		size = size_t(st.st_size);
		auto p = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
		close(fd);
		Need(p != MAP_FAILED, "cannot mmap weights");
		data = static_cast<uint8_t *>(p);
#else
		std::ifstream f(path, std::ios::binary);
		Need(f.good(), "cannot open weights");
		fallback.assign(std::istreambuf_iterator<char>(f), {});
		data = fallback.data();
		size = fallback.size();
#endif
		try {
			Need(size >= 8, "invalid safetensors");
			uint64_t n = 0;
			for (int i = 0; i < 8; ++i)
				n |= uint64_t(data[i]) << (8 * i);
			Need(n <= size - 8 && n < 100 * 1024 * 1024, "invalid safetensors header");
			base = 8 + size_t(n);
			header.reset(yyjson_read(reinterpret_cast<const char *>(data + 8), n, 0));
			Need(bool(header), "invalid safetensors JSON");
		} catch (...) {
			Unmap();
			throw;
		}
	}
	void Unmap() {
#ifndef _WIN32
		if (data)
			munmap(const_cast<uint8_t *>(data), size);
#endif
		data = nullptr;
	}
	~Weights() {
		Unmap();
	}
	Weights(const Weights &) = delete;
	Weights &operator=(const Weights &) = delete;
	adapter::ExternalWeight Get(const std::string &name, const std::vector<int64_t> &dims, Json mapping) const {
		Json h {yyjson_doc_get_root(header.get())};
		auto entry = mapping["initializers"][name.c_str()];
		auto tensor = h[entry["key"].str().c_str()];
		Need(entry["logical_shape"].ints() == dims, "weight shape mismatch");
		size_t count = 1;
		for (auto d : dims) {
			Need(d > 0 && count <= SIZE_MAX / size_t(d), "invalid shape");
			count *= size_t(d);
		}
		auto offsets = tensor["data_offsets"].ints();
		Need(offsets.size() == 2 && offsets[0] >= 0 && offsets[1] >= offsets[0] && size_t(offsets[1]) <= size - base,
		     "invalid weight bounds");
		auto bytes = data + base + size_t(offsets[0]);
		auto length = size_t(offsets[1] - offsets[0]);
		adapter::ExternalWeight w;
		w.count = count;
		if (entry["ggml_type"].str() == "q8_0") {
			bool transpose = entry["transposed"].flag();
			Need(dims.size() == 2 && dims[transpose ? 0 : 1] % 32 == 0 && tensor["dtype"].str() == "U8" &&
			         length == count / 32 * 34,
			     "invalid q8 weight");
			w.weight_type = adapter::WeightType::Q8_0;
			w.bytes = bytes;
			w.byte_size = length;
			w.transposed = transpose;
		} else {
			Need(entry["ggml_type"].str() == "f32" && !entry["transposed"].flag() && tensor["dtype"].str() == "F32" &&
			         length == count * 4,
			     "invalid fp32 weight");
			Need(reinterpret_cast<uintptr_t>(bytes) % alignof(float) == 0, "unaligned weight");
			w.data = reinterpret_cast<const float *>(bytes);
		}
		return w;
	}
};
inline adapter::GgmlRunOptions Inputs(const Window &w) {
	adapter::GgmlRunOptions o;
	auto set = [&](const char *n, const std::vector<int64_t> &data, std::vector<int64_t> shape) {
		o.int_inputs[n] = {std::move(shape), data};
	};
	set("input_ids", w.input_ids, {1, int64_t(w.input_ids.size())});
	set("attention_mask", w.attention_mask, {1, int64_t(w.input_ids.size())});
	set("word_indices", w.word_indices, {1, int64_t(w.words.size())});
	set("schema_indices", w.schema_indices, {1, int64_t(w.schema_indices.size())});
	set("span_indices", w.span_indices, {1, int64_t(w.words.size() * MAX_WIDTH), 2});
	return o;
}
struct Result {
	size_t notes = 0, windows = 0, identical = 0;
	double probability_error = 0, count_probability_error = 0, seconds = 0;
};
inline Result Run(const std::string &directory, const std::string &goldens, const std::string &mode,
                  const std::string &output, bool strict, bool extend_unit_periods = false) {
	Need(mode == "f32" || mode == "q8", "unknown weight mode");
	Document mapping(directory + "/" + mode + ".map.json");
	Weights weights(directory + "/" + mode + ".safetensors");
	auto graph = ::anofox::onnxread::ParseModelFile(directory + "/graph.onnx");
	adapter::GgmlExecutorConfig config;
	config.threads = 4;
	config.weight_type = mode == "q8" ? adapter::WeightType::Q8_0 : adapter::WeightType::F32;
	config.gather_weight_type = config.weight_type;
	config.weights = [&](const std::string &n, const std::vector<int64_t> &d) {
		return weights.Get(n, d, mapping.root());
	};
	adapter::GgmlExecutor executor(graph, config);
	executor.PreloadWeights();
	duckdb::anofox::UnigramTokenizer tokenizer;
	Need(tokenizer.Load(directory + "/tokenizer.json"), "tokenizer load");
	// Warm up outside the timed interval.
	auto warm = Prepare(tokenizer, "Send 3 bolts.", {"product"});
	executor.Run({}, Inputs(warm));
	Document fixtures(goldens);
	auto records = fixtures.root()["records"];
	std::ofstream out;
	std::ofstream oracle_out;
	std::ofstream raw_out;
	if (!output.empty()) {
		out.open(output);
		Need(out.good(), "cannot write predictions");
		out << "[";
		raw_out.open(output + ".raw.json");
		Need(raw_out.good(), "cannot write raw predictions");
		raw_out << "[";
		if (strict && extend_unit_periods) {
			oracle_out.open(output + ".oracle.json");
			Need(oracle_out.good(), "cannot write postprocessed oracle");
			oracle_out << "[";
		}
	}
	Result result;
	for (size_t r = 0; r < records.size(); ++r) {
		auto rec = records[r];
		auto expected = rec["windows"];
		auto start = std::chrono::steady_clock::now();
		auto windows = Windows(tokenizer, rec["text"].str(), rec["labels"].strings());
		result.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		Need(windows.size() == expected.size(), "window count mismatch");
		std::vector<Span> all;
		std::vector<Span> oracle_all;
		for (size_t i = 0; i < windows.size(); ++i) {
			const auto &w = windows[i];
			auto e = expected[i];
			auto inputs = Inputs(w);
			Need(w.byte_offset == size_t(e["byte_offset"].integer()), "window byte offset");
			Need(w.text == e["text"].str(), "window text differs");
			Need(w.words.size() == e["words"].size(), "word count differs");
			for (size_t j = 0; j < w.words.size(); ++j) {
				Need(w.words[j].text == e["words"][j].str(), "word text differs");
				Need(e["word_offsets"][j].ints() ==
				         std::vector<int64_t> {int64_t(w.words[j].start), int64_t(w.words[j].end)},
				     "word byte offsets differ");
			}
			for (const auto &kv : inputs.int_inputs) {
				Need(kv.second.shape == e["inputs"][kv.first.c_str()]["shape"].ints(),
				     "C++ input shape differs: " + kv.first);
				Need(kv.second.values == e["inputs"][kv.first.c_str()]["data"].ints(),
				     "C++ input differs: " + kv.first);
			}
			start = std::chrono::steady_clock::now();
			auto values = executor.Run({}, inputs);
			const auto &logits = values.at("logits").data;
			const auto &counts = values.at("counts").data;
			auto decoded = Decode(w, logits, counts);
			result.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			auto reference = e["logits"].floats();
			Need(reference.size() == logits.size(), "logit size mismatch");
			for (size_t j = 0; j < logits.size(); ++j) {
				double error =
				    std::abs(1. / (1. + std::exp(-double(logits[j]))) - 1. / (1. + std::exp(-double(reference[j]))));
				Need(std::isfinite(error), "nonfinite probability");
				result.probability_error = std::max(result.probability_error, error);
			}
			auto reference_counts = e["counts"].floats();
			Need(reference_counts.size() == counts.size(), "count logit size mismatch");
			for (size_t j = 0; j < counts.size(); ++j) {
				double error = std::abs(1. / (1. + std::exp(-double(counts[j]))) -
				                        1. / (1. + std::exp(-double(reference_counts[j]))));
				Need(std::isfinite(error), "nonfinite count probability");
				result.count_probability_error = std::max(result.count_probability_error, error);
			}
			if (strict)
				Need(std::max_element(counts.begin(), counts.end()) - counts.begin() ==
				         std::max_element(reference_counts.begin(), reference_counts.end()) - reference_counts.begin(),
				     "count argmax differs");
			auto gold = e["decoded"];
			if (strict && extend_unit_periods)
				for (size_t j = 0; j < gold.size(); ++j)
					oracle_all.push_back({gold[j]["label"].str(), size_t(gold[j]["start"].integer()) + w.byte_offset,
					                      size_t(gold[j]["end"].integer()) + w.byte_offset,
					                      float(gold[j]["score"].number())});
			bool identical = gold.size() == decoded.size();
			for (size_t j = 0; identical && j < decoded.size(); ++j)
				identical = decoded[j].label == gold[j]["label"].str() &&
				            decoded[j].start == size_t(gold[j]["start"].integer()) + w.byte_offset &&
				            decoded[j].end == size_t(gold[j]["end"].integer()) + w.byte_offset;
			result.identical += identical;
			result.windows++;
			if (strict)
				Need(identical, "decoded spans differ for " + rec["record_id"].str());
			all.insert(all.end(), decoded.begin(), decoded.end());
		}
		auto merged = Merge(std::move(all));
		const auto raw_merged = merged; // Observation only: same inference, before the optional rule.
		if (extend_unit_periods)
			merged = Postprocess(rec["text"].str(), std::move(merged), true);
		auto write_row = [&](std::ostream &stream, const std::vector<Span> &spans) {
			if (r)
				stream << ",";
			stream << "{\"record_id\":" << Quote(rec["record_id"].str()) << ",\"spans\":[";
			for (size_t i = 0; i < spans.size(); ++i) {
				const auto &s = spans[i];
				if (i)
					stream << ",";
				stream << "{\"label\":" << Quote(s.label) << ",\"start\":" << s.start << ",\"end\":" << s.end
				    << ",\"score\":" << s.score << "}";
			}
			stream << "]}";
		};
		if (out)
			write_row(out, merged);
		if (raw_out)
			write_row(raw_out, raw_merged);
		if (strict && extend_unit_periods) {
			auto oracle = Postprocess(rec["text"].str(), Merge(std::move(oracle_all)), true);
			Need(oracle.size() == merged.size(), "postprocessed oracle span count differs");
			for (size_t j = 0; j < merged.size(); ++j)
				Need(oracle[j].label == merged[j].label && oracle[j].start == merged[j].start &&
				         oracle[j].end == merged[j].end, "postprocessed oracle bounds differ");
			if (oracle_out)
				write_row(oracle_out, oracle);
		}
		++result.notes;
		if (result.notes % 10 == 0)
			std::cerr << "GLiNER2 " << mode << " " << result.notes << "/" << records.size() << std::endl;
	}
	if (out)
		out << "]\n";
	if (oracle_out)
		oracle_out << "]\n";
	if (raw_out)
		raw_out << "]\n";
	if (strict)
		Need(result.probability_error <= 1e-4 && result.count_probability_error <= 1e-4,
		     "max sigmoid probability error exceeds 1e-4: " + std::to_string(result.probability_error));
	std::cout << "GLiNER2 " << mode << " notes=" << result.notes << " windows=" << result.windows
	          << " identical=" << result.identical << " max_probability_error=" << result.probability_error
	          << " max_count_probability_error=" << result.count_probability_error << " seconds=" << result.seconds
	          << " notes/s=" << result.notes / result.seconds << std::endl;
	return result;
}
} // namespace extract_test
