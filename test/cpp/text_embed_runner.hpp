#pragma once
// Test-only adapter harness. Runtime/registry ownership remains in Lane R.
#include "anofox_text_embed.hpp"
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
namespace embed_test {
using namespace duckdb_yyjson;
using namespace duckdb::anofox::text_embed;
namespace adapter = ::anofox::ggml_adapter;
inline void Need(bool condition, const std::string &message) {
	if (!condition)
		throw std::runtime_error("E5 fixture: " + message);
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
inline adapter::GgmlRunOptions Inputs(const Batch &b) {
	adapter::GgmlRunOptions o;
	for (const auto &kv : std::map<std::string, const std::vector<int64_t> *> {
	         {"input_ids", &b.input_ids}, {"attention_mask", &b.attention_mask}, {"token_type_ids", &b.token_type_ids}})
		o.int_inputs[kv.first] = {{int64_t(b.rows), int64_t(b.columns)}, *kv.second};
	return o;
}
struct Runner {
	Document mapping;
	Weights weights;
	duckdb::anofox::UnigramTokenizer tokenizer;
	::anofox::onnxread::Graph graph;
	std::unique_ptr<adapter::GgmlExecutor> executor;
	Runner(const std::string &directory, const std::string &mode, int threads = 4)
	    : mapping(directory + "/" + mode + ".map.json"), weights(directory + "/" + mode + ".safetensors") {
		Need(mode == "f32" || mode == "q8", "unknown mode");
		Need(tokenizer.Load(directory + "/tokenizer.json"), "tokenizer load failed");
		graph = ::anofox::onnxread::ParseModelFile(directory + "/graph.onnx");
		adapter::GgmlExecutorConfig config;
		config.threads = threads;
		config.weight_type = adapter::WeightType::F32;
		config.gather_weight_type = adapter::WeightType::F32; // Explicit packed table overrides this.
		config.weights = [&](const std::string &n, const std::vector<int64_t> &d) {
			return weights.Get(n, d, mapping.root());
		};
		executor = std::make_unique<adapter::GgmlExecutor>(graph, config);
		executor->PreloadWeights();
	}
	Batch Prepare(const std::vector<std::optional<std::string>> &texts, Kind kind) {
		std::vector<std::optional<std::vector<int64_t>>> tokens;
		for (const auto &text : texts)
			tokens.push_back(Tokenize(tokenizer, text, kind));
		return Layout(tokens, tokenizer.PaddingTokenId());
	}
	std::vector<Vector> Pool(const Batch &b) {
		std::vector<Vector> out;
		for (size_t r = 0; r < b.rows; ++r) {
			auto single = Row(b, r);
			auto result = executor->Run({}, Inputs(single));
			const auto &h = result.at("hidden");
			Need(h.shape == std::vector<int64_t> {1, int64_t(single.columns), 384}, "hidden shape mismatch");
			out.push_back(MeanPool(h.data, single)[0]);
		}
		return out;
	}
	std::vector<std::optional<Vector>> Embed(const std::vector<std::optional<std::string>> &texts, Kind kind) {
		auto b = Prepare(texts, kind);
		auto vectors = Pool(b);
		for (auto &v : vectors)
			v = Normalize(v);
		return Restore(b, vectors, texts.size());
	}
};
inline double Cosine(const Vector &a, const std::vector<float> &b) {
	Need(b.size() == a.size(), "reference dimension");
	double dot = 0, aa = 0, bb = 0;
	for (size_t i = 0; i < a.size(); ++i) {
		dot += double(a[i]) * b[i];
		aa += double(a[i]) * a[i];
		bb += double(b[i]) * b[i];
	}
	Need(aa > 0 && bb > 0, "zero vector");
	auto cosine = dot / std::sqrt(aa * bb);
	Need(std::isfinite(cosine), "nonfinite cosine");
	return cosine;
}
inline void WriteVector(std::ostream &out, const Vector &v) {
	out << "[";
	for (size_t i = 0; i < v.size(); ++i) {
		if (i)
			out << ",";
		out << v[i];
	}
	out << "]";
}
inline double Run(const std::string &directory, const std::string &goldens, const std::string &mode,
                  const std::string &output) {
	Runner runner(directory, mode);
	Document data(goldens);
	auto records = data.root()["records"];
	std::ofstream out;
	if (!output.empty()) {
		out.open(output);
		Need(out.good(), "cannot write results");
		out.precision(9);
		out << "{\"records\":[";
	}
	double minimum = 1;
	for (size_t r = 0; r < records.size(); ++r) {
		auto rec = records[r];
		auto batch = runner.Prepare({rec["text"].str()}, ParseKind(rec["kind"].str()));
		Need(batch.input_ids == rec["ids"].ints(), "token IDs differ: " + rec["record_id"].str());
		auto pooled = runner.Pool(batch)[0];
		auto normalized = Normalize(pooled);
		auto cosine = Cosine(normalized, rec["normalized"].floats());
		minimum = std::min(minimum, cosine);
		Need(cosine >= (mode == "f32" ? .999 : .995), "cosine gate failed: " + rec["record_id"].str());
		Need(Cosine(pooled, rec["pooled"].floats()) >= (mode == "f32" ? .999 : .995), "pooled cosine gate failed");
		if (out) {
			if (r)
				out << ",";
			out << "{\"record_id\":" << Quote(rec["record_id"].str()) << ",\"normalized\":";
			WriteVector(out, normalized);
			out << ",\"cosine\":" << cosine << "}";
		}
		if ((r + 1) % 100 == 0)
			std::cerr << "E5 " << mode << " " << r + 1 << "/" << records.size() << std::endl;
	}
	if (out)
		out << "],\"minimum_cosine\":" << minimum << "}\n";
	std::cout.precision(12);
	std::cout << "E5 " << mode << " records=" << records.size() << " min_cosine=" << minimum << std::endl;
	return minimum;
}
} // namespace embed_test
