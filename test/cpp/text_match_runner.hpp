#pragma once
// Test-only adapter harness. Runtime/registry ownership remains in Lane R.
#include "anofox_text_match.hpp"
#include "anofox_ggml_adapter/ggml_engine.hpp"
#include "anofox_ggml_adapter/ggml_lower.hpp"
#include <iostream>
#include "yyjson.hpp"
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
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
namespace match_test {
using namespace duckdb_yyjson;
using namespace duckdb::anofox::text_match;
namespace adapter = ::anofox::ggml_adapter;
inline void Need(bool condition, const std::string &message) {
	if (!condition)
		throw std::runtime_error("BGE-large fixture: " + message);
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
inline void SyncCheckpoint(const std::filesystem::path &path, bool directory = false) {
#ifndef _WIN32
	int fd = open(path.string().c_str(), O_RDONLY | (directory ? O_DIRECTORY : 0));
	Need(fd >= 0, "checkpoint sync open");
	const int status = fsync(fd);
	close(fd);
	Need(status == 0, "checkpoint sync");
#endif
}
inline void SaveCheckpoint(const std::filesystem::path &path, const std::vector<std::string> &ids,
                           const std::vector<double> &scores, const std::vector<double> &logits) {
	Need(!std::filesystem::exists(path), "refusing to overwrite completed checkpoint");
	Need(ids.size() == scores.size() && ids.size() == logits.size(), "checkpoint shape");
	auto temporary = path.string() + ".tmp";
	{
		std::ofstream out(temporary);
		Need(out.good(), "checkpoint write");
		out.precision(17);
		out << "{\"records\":[";
		for (size_t i = 0; i < ids.size(); ++i) {
			if (i)
				out << ',';
			out << "{\"id\":" << Quote(ids[i]) << ",\"score\":" << scores[i] << ",\"logit\":" << logits[i] << '}';
		}
		out << "]}\n";
		out.flush();
		Need(out.good(), "checkpoint flush");
	}
	SyncCheckpoint(temporary);
	std::filesystem::rename(temporary, path);
	SyncCheckpoint(path.parent_path(), true);
}
inline std::vector<std::pair<double, double>> ReadCheckpoint(const std::filesystem::path &path,
                                                             const std::vector<std::string> &ids) {
	Document saved(path.string());
	auto records = saved.root()["records"];
	Need(records.size() == ids.size(), "checkpoint count mismatch");
	std::vector<std::pair<double, double>> values;
	for (size_t i = 0; i < ids.size(); ++i) {
		Need(records[i]["id"].str() == ids[i], "checkpoint ID mismatch");
		auto score = records[i]["score"].number(), logit = records[i]["logit"].number();
		Need(std::isfinite(score) && std::isfinite(logit) && std::abs(score - Score(float(logit))) < 1e-12,
		     "invalid saved score");
		values.emplace_back(score, logit);
	}
	return values;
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
			         tensor["shape"].ints() == dims && length == count * 4,
			     "invalid fp32 weight");
			Need(reinterpret_cast<uintptr_t>(bytes) % alignof(float) == 0, "unaligned weight");
			w.data = reinterpret_cast<const float *>(bytes);
		}
		return w;
	}
};
inline adapter::GgmlRunOptions Inputs(const Batch &b) {
	adapter::GgmlRunOptions o;
	std::vector<int64_t> shape {int64_t(b.row_indices.size()), int64_t(b.sequence_length)};
	o.int_inputs["input_ids"] = {shape, b.input_ids};
	o.int_inputs["attention_mask"] = {shape, b.attention_mask};
	o.int_inputs["token_type_ids"] = {shape, b.segment_ids};
	return o;
}
struct Result {
	size_t pairs = 0, rankings = 0, inferred_pairs = 0;
	double max_logit_error = 0, max_score_error = 0;
};
inline Result Run(const std::string &directory, const std::string &goldens, const std::string &output,
                  size_t batch_size = 8, const std::string &mode = "f32", int threads = 4,
                  const std::string &checkpoint_directory = "") {
	Need(batch_size > 0 && batch_size <= 64, "invalid batch size");
	Document mapping(directory + "/" + mode + ".map.json");
	Weights weights(directory + "/" + mode + ".safetensors");
	auto graph = ::anofox::onnxread::ParseModelFile(directory + "/graph.onnx");
	adapter::GgmlExecutorConfig config;
	config.threads = threads;
	config.weight_type = mode == "q8" ? adapter::WeightType::Q8_0 : adapter::WeightType::F32;
	config.gather_weight_type = adapter::WeightType::F32;
	config.weights = [&](const std::string &n, const std::vector<int64_t> &d) {
		return weights.Get(n, d, mapping.root());
	};
	adapter::GgmlExecutor executor(graph, config);
	executor.PreloadWeights();
	duckdb::anofox::UnigramTokenizer tokenizer;
	Need(tokenizer.Load(directory + "/tokenizer.json"), "tokenizer load");
	Document fixtures(goldens);
	auto records = fixtures.root()["records"];
	std::vector<double> scores(records.size()), logits(records.size());
	Result result;
	// Use real C++ encoding and batched inference, including padding and segment IDs.
	for (size_t start = 0; start < records.size();) {
		auto first = records[start];
		size_t stop = start + 1;
		while (stop < records.size() && stop - start < batch_size &&
		       records[stop]["limit"].integer() == first["limit"].integer() &&
		       records[stop]["policy"].str() == first["policy"].str())
			++stop;
		std::vector<std::string> ids;
		for (size_t i = start; i < stop; ++i)
			ids.push_back(records[i]["id"].str());
		auto checkpoint = std::filesystem::path(checkpoint_directory) / (std::to_string(start) + ".json");
		if (!checkpoint_directory.empty() && !std::filesystem::exists(checkpoint) &&
		    std::filesystem::exists(checkpoint.string() + ".tmp")) {
			ReadCheckpoint(checkpoint.string() + ".tmp", ids); // Partial/invalid batches stop recovery.
			SyncCheckpoint(checkpoint.string() + ".tmp");
			std::filesystem::rename(checkpoint.string() + ".tmp", checkpoint);
			SyncCheckpoint(checkpoint.parent_path(), true);
		}
		if (!checkpoint_directory.empty() && std::filesystem::exists(checkpoint)) {
			auto restored = ReadCheckpoint(checkpoint, ids);
			for (size_t i = start; i < stop; ++i) {
				scores[i] = restored[i - start].first;
				logits[i] = restored[i - start].second;
			}
		} else {
			std::vector<Pair> pairs;
			for (size_t i = start; i < stop; ++i)
				pairs.push_back({records[i]["a"].str(), records[i]["b"].str()});
			auto policy = first["policy"].str() == "half" ? Truncation::Half : Truncation::LongestFirst;
			Need(first["policy"].str() == "half" || first["policy"].str() == "longest_first", "unknown policy");
			auto b = Prepare(tokenizer, pairs, size_t(first["limit"].integer()), true, policy);
			for (size_t i = start; i < stop; ++i) {
				auto encoding = records[i]["encoding"];
				auto ids = encoding["input_ids"].ints();
				Need(ids.size() <= b.sequence_length, "reference longer than batch row");
				auto mask = encoding["attention_mask"].ints();
				auto types = encoding["token_type_ids"].ints();
				Need(ids.size() == mask.size() && ids.size() == types.size(), "reference encoding shape");
				size_t offset = (i - start) * b.sequence_length;
				for (size_t j = 0; j < b.sequence_length; ++j) {
					Need(b.input_ids[offset + j] == (j < ids.size() ? ids[j] : 1),
					     "token ID mismatch: " + records[i]["id"].str());
					Need(b.attention_mask[offset + j] == (j < mask.size() ? mask[j] : 0), "mask mismatch");
					Need(b.segment_ids[offset + j] == (j < types.size() ? types[j] : 0), "segment ID mismatch");
				}
			}
			auto values = executor.Run({}, Inputs(b));
			const auto &raw = values.at("logits");
			auto decoded = Scores(b, raw.data, raw.shape);
			for (size_t i = start; i < stop; ++i) {
				scores[i] = *decoded[i - start];
				logits[i] = raw.data[i - start];
			}
			result.inferred_pairs += stop - start;
			if (!checkpoint_directory.empty()) {
				std::filesystem::create_directories(checkpoint_directory);
				SaveCheckpoint(checkpoint, ids, std::vector<double>(scores.begin() + start, scores.begin() + stop),
				               std::vector<double>(logits.begin() + start, logits.begin() + stop));
			}
		}
		for (size_t i = start; i < stop; ++i) {
			result.max_logit_error =
			    std::max(result.max_logit_error, std::abs(logits[i] - records[i]["logit"].number()));
			result.max_score_error =
			    std::max(result.max_score_error, std::abs(scores[i] - records[i]["score"].number()));
		}
		start = stop;
		if (start % 128 < batch_size)
			std::cerr << "BGE-large pairs " << start << "/" << records.size() << std::endl;
	}
	std::map<std::string, std::vector<size_t>> groups;
	for (size_t i = 0; i < records.size(); ++i)
		if (records[i]["task"].str() == "materials")
			groups[records[i]["group"].str()].push_back(i);
	for (const auto &group : groups) {
		auto expected = group.second, actual = group.second;
		auto cmp = [&](size_t a, size_t b, bool reference) {
			double x = reference ? records[a]["score"].number() : scores[a];
			double y = reference ? records[b]["score"].number() : scores[b];
			return x == y ? records[a]["id"].str() < records[b]["id"].str() : x > y;
		};
		std::sort(expected.begin(), expected.end(), [&](size_t a, size_t b) { return cmp(a, b, true); });
		std::sort(actual.begin(), actual.end(), [&](size_t a, size_t b) { return cmp(a, b, false); });
		if (actual == expected)
			++result.rankings;
	}
	result.pairs = records.size();
	if (!output.empty()) {
		std::ofstream out(output);
		Need(out.good(), "cannot write predictions");
		out.precision(17);
		out << "{\"inferred_pairs\":" << result.inferred_pairs << ",\"max_score_error\":" << result.max_score_error
		    << ",\"max_logit_error\":" << result.max_logit_error << ",\"rankings\":" << result.rankings
		    << ",\"records\":[";
		for (size_t i = 0; i < records.size(); ++i) {
			if (i)
				out << ",";
			out << "{\"id\":" << Quote(records[i]["id"].str()) << ",\"score\":" << scores[i]
			    << ",\"logit\":" << logits[i] << "}";
		}
		out << "]}\n";
	}
	Need(result.rankings == groups.size(), "one or more rerankings differ");
	Need(result.max_score_error <= 1e-3, "score parity exceeds 1e-3");
	// Raw logits are retained as a stronger diagnostic, also gated at 1e-3.
	Need(result.max_logit_error <= 1e-3, "raw logit parity exceeds 1e-3");
	std::cout << "BGE-large pairs=" << result.pairs << " identical_rankings=" << result.rankings
	          << " max_score_error=" << result.max_score_error << " max_logit_error=" << result.max_logit_error
	          << std::endl;
	return result;
}
} // namespace match_test
#ifndef _WIN32
#include <sys/resource.h>
#endif
namespace match_test {
inline void Benchmark(const std::string &directory, const std::string &fixture, const std::string &output,
                      const std::string &mode, int threads) {
	Document mapping(directory + "/" + mode + ".map.json");
	Weights weights(directory + "/" + mode + ".safetensors");
	auto graph = ::anofox::onnxread::ParseModelFile(directory + "/graph.onnx");
	adapter::GgmlExecutorConfig config;
	config.threads = threads;
	config.weight_type = mode == "q8" ? adapter::WeightType::Q8_0 : adapter::WeightType::F32;
	config.gather_weight_type = adapter::WeightType::F32;
	config.weights = [&](const std::string &n, const std::vector<int64_t> &d) {
		return weights.Get(n, d, mapping.root());
	};
	adapter::GgmlExecutor executor(graph, config);
	executor.PreloadWeights();
	Document data(fixture);
	std::vector<adapter::GgmlRunOptions> batches;
	std::vector<std::vector<float>> expected;
	auto fixtures = data.root()["batches"];
	for (size_t i = 0; i < fixtures.size(); ++i) {
		adapter::GgmlRunOptions inputs;
		for (const char *name : {"input_ids", "attention_mask", "token_type_ids"}) {
			auto x = fixtures[i]["inputs"][name];
			auto shape = x["shape"].ints();
			Need(shape.size() == 2 && shape[0] > 0 && shape[1] > 0, "invalid benchmark batch");
			inputs.int_inputs[name] = {shape, x["data"].ints()};
		}
		batches.push_back(std::move(inputs));
		expected.push_back(fixtures[i]["logits"].floats());
	}
	Need(!batches.empty(), "empty benchmark");
	for (size_t i = 0; i < 2; ++i)
		for (const auto &inputs : batches)
			executor.Run({}, inputs);
	std::vector<double> seconds;
	double max_error = 0;
	for (size_t i = 0; i < 5; ++i) {
		auto start = std::chrono::steady_clock::now();
		for (size_t b = 0; b < batches.size(); ++b) {
			auto result = executor.Run({}, batches[b]);
			auto actual = result.at("logits").data;
			Need(actual.size() == expected[b].size(), "benchmark output size");
			for (size_t j = 0; j < actual.size(); ++j)
				max_error = std::max(max_error, std::abs(double(actual[j]) - expected[b][j]));
		}
		seconds.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
	}
	if (mode == "f32")
		Need(max_error <= 1e-3, "benchmark raw-logit parity");
	size_t rss = 0;
#ifndef _WIN32
	struct rusage usage {};
	Need(getrusage(RUSAGE_SELF, &usage) == 0, "cannot read peak RSS");
#ifdef __APPLE__
	rss = size_t(usage.ru_maxrss);
#elif defined(__linux__)
	// getrusage can retain the Python parent's pre-exec high-water mark. VmHWM
	// belongs to this executable's current address space and excludes that peak.
	std::ifstream status("/proc/self/status");
	Need(status.good(), "cannot read process memory high-water mark");
	std::string line;
	while (std::getline(status, line)) {
		if (line.rfind("VmHWM:", 0) == 0) {
			std::istringstream value(line.substr(6));
			size_t kib = 0;
			Need(bool(value >> kib) && kib > 0 && kib <= SIZE_MAX / 1024, "invalid VmHWM");
			rss = kib * 1024;
			break;
		}
	}
	Need(rss > 0, "missing VmHWM");
#else
	rss = size_t(usage.ru_maxrss) * 1024;
#endif
#endif
	std::ofstream out(output);
	Need(out.good(), "cannot write benchmark");
	out.precision(17);
	out << "{\"peak_rss_bytes\":" << rss << ",\"max_logit_error\":" << max_error << ",\"seconds\":[";
	for (size_t i = 0; i < seconds.size(); ++i) {
		if (i)
			out << ",";
		out << seconds[i];
	}
	out << "]}\n";
}
} // namespace match_test
