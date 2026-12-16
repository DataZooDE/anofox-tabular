#pragma once
#include "anofox_ggml_adapter/onnx_reader.hpp"
#include <functional>
#include <map>
#include <vector>
#include <set>
#include <algorithm>

namespace duckdb {
namespace anofox {
using TextWeightLayouts = std::map<std::string, std::vector<float>>;
// Prepare immutable fp32 MatMul execution layouts once, before executor forks.
struct KeepTextWeightPages {
	void operator()(const float *, size_t) const {
	}
};
template <class LOOKUP, class RELEASE = KeepTextWeightPages>
TextWeightLayouts PrepareTextWeightLayouts(::anofox::onnxread::Graph &graph, LOOKUP lookup, RELEASE release = {}) {
	TextWeightLayouts layouts;
	std::set<std::string> names(graph.inputs.begin(), graph.inputs.end());
	names.insert(graph.outputs.begin(), graph.outputs.end());
	const auto external = names;
	for (auto &t : graph.initializers)
		names.insert(t.name);
	for (auto &n : graph.nodes)
		for (auto &name : n.outputs)
			names.insert(name);
	std::vector<::anofox::onnxread::Node> prefix;
	for (auto &t : graph.initializers) {
		if (t.data_type != 1 || t.dims.size() != 2 || t.dims[0] <= 0 || t.dims[1] <= 0 || external.count(t.name))
			continue;
		bool seen = false, eligible = true;
		for (auto &n : graph.nodes)
			for (size_t i = 0; i < n.inputs.size(); ++i)
				if (n.inputs[i] == t.name) {
					seen = true;
					eligible = eligible && n.op_type == "MatMul" && i == 1;
				}
		if (!seen || !eligible)
			continue;
		std::string name = t.name + "__anofox_layout";
		while (names.count(name))
			name += '_';
		names.insert(name);
		const auto *data = lookup(t.name, t.dims);
		// A null pointer leaves quantized or unsupported storage unchanged.
		if (!data)
			continue;
		const size_t rows = t.dims[0], cols = t.dims[1];
		auto &copy = layouts[name];
		copy.resize(rows * cols);
		for (size_t r = 0; r < rows; ++r)
			for (size_t c = 0; c < cols; ++c)
				copy[c * rows + r] = data[r * cols + c];
		// The completed layout owns every value before mapped pages may be discarded.
		release(data, rows * cols * sizeof(float));
		::anofox::onnxread::Node transpose;
		transpose.op_type = "Transpose";
		transpose.name = name;
		transpose.inputs = {name};
		transpose.outputs = {t.name};
		::anofox::onnxread::Attribute perm;
		perm.name = "perm";
		perm.type = 7;
		perm.ints = {1, 0};
		transpose.attributes.push_back(perm);
		prefix.push_back(std::move(transpose));
		t.name = name;
		std::swap(t.dims[0], t.dims[1]);
		t.raw.clear();
		t.floats.clear();
	}
	graph.nodes.insert(graph.nodes.begin(), prefix.begin(), prefix.end());
	return layouts;
}
} // namespace anofox
} // namespace duckdb
