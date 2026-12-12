#include "anofox_text_match_sql.hpp"
#include "anofox_text_match.hpp"
#include "anofox_text_runtime.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_trace.hpp"
#include "duckdb.hpp"
#include "duckdb/execution/expression_executor.hpp"
#include "duckdb/planner/expression/bound_function_expression.hpp"
#include <fstream>
#include <mutex>

namespace duckdb {
namespace anofox {
namespace {
constexpr const char *DEFAULT_MODEL = "bge-reranker-large";
const TextModelMetadata &MatchModel(const Value &value) {
	if (value.IsNull())
		throw BinderException("text_match_score: model cannot be NULL");
	const auto name = StringValue::Get(value);
	const auto *model = FindTextModel(name);
	if (!model || model->task != "match")
		throw BinderException("text_match_score: unknown match model '" + name + "'. Available: " + DEFAULT_MODEL);
	return *model;
}
void SetMatchModel(ClientContext &, SetScope, Value &value) {
	MatchModel(value);
}
std::string ReadAsset(const std::filesystem::path &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		throw InvalidInputException("text_match_score: cannot read " + path.filename().string());
	return std::string(std::istreambuf_iterator<char>(in), {});
}
struct LoadedMatch {
	UnigramTokenizer tokenizer;
	std::unique_ptr<TextGgmlModel> executor;
	LoadedMatch(const TextModelMetadata &model, const std::filesystem::path &dir) {
		if (!tokenizer.Load((dir / "tokenizer.json").string()))
			throw InvalidInputException("text_match_score: invalid tokenizer");
		if (tokenizer.MaxTokenId() >= int64_t(text_match::EMBEDDING_ROWS))
			throw InvalidInputException("text_match_score: tokenizer exceeds embedding rows");
		const auto graph = ReadAsset(dir / "graph.onnx"), map = ReadAsset(dir / "f32.map.json");
		TextModelResources resources {graph.data(), graph.size(), map.data(), map.size(), "anofox-ner-weights-v2",
		                              512,          true};
		executor = std::make_unique<TextGgmlModel>(model.name, (dir / "f32.safetensors").string(), resources);
	}
};
struct MatchState {
	std::mutex mutex;
	std::shared_ptr<LoadedMatch> loaded;
};
struct MatchBindData : FunctionData {
	const TextModelMetadata *model;
	std::shared_ptr<MatchState> state = std::make_shared<MatchState>();
	explicit MatchBindData(const TextModelMetadata &m) : model(&m) {
	}
	unique_ptr<FunctionData> Copy() const override {
		auto out = make_uniq<MatchBindData>(*model);
		out->state = state;
		return std::move(out);
	}
	bool Equals(const FunctionData &other) const override {
		return model == other.Cast<MatchBindData>().model;
	}
};
unique_ptr<FunctionData> BindMatch(ClientContext &context, vector<unique_ptr<Expression>> &args) {
	Value model;
	if (args.size() == 3) {
		if (!args[2]->IsFoldable())
			throw BinderException("text_match_score: model must be constant");
		model = ExpressionExecutor::EvaluateScalar(context, *args[2]);
	} else
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_match_model", model);
	return make_uniq<MatchBindData>(MatchModel(model));
}
struct MatchBinder {
	static unique_ptr<FunctionData> Bind(ClientContext &c, ScalarFunction &, vector<unique_ptr<Expression>> &a) {
		return BindMatch(c, a);
	}
	template <class INPUT>
	static unique_ptr<FunctionData> Bind(INPUT &input) {
		return BindMatch(input.GetClientContext(), input.GetArguments());
	}
};
std::shared_ptr<LoadedMatch> LoadMatch(ClientContext &context, const MatchBindData &bind) {
	std::lock_guard<std::mutex> lock(bind.state->mutex);
	if (bind.state->loaded)
		return bind.state->loaded;
	const auto unavailable = TextRuntimeUnavailableReason();
	if (!unavailable.empty())
		throw InvalidInputException("text_match_score: " + unavailable);
	const auto &model = *bind.model;
	const auto dir = TextModelDir(model);
	bool missing = false;
	for (const auto &file : model.files) {
		if (!std::filesystem::exists(dir / file.name)) {
			missing = true;
			continue;
		}
		const auto error = VerifyArtifact((dir / file.name).string(), file);
		if (!error.empty())
			throw InvalidInputException("text_match_score: " + error + "; use text_download_model('" + model.name +
			                            "') to repair");
	}
	if (missing) {
		Value automatic, base;
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_auto_download", automatic);
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_model_base_url", base);
		if (!BooleanValue::Get(automatic))
			throw InvalidInputException("text_match_score: model is not downloaded; use text_download_model('" +
			                            model.name + "')");
		if ((base.IsNull() || StringValue::Get(base).empty() || StringValue::Get(base) == NER_MODEL_FAMILY_BASE_URL) &&
		    model.base_url.empty())
			throw InvalidInputException(
			    "text_match_score: model mirror is not published; set anofox_tab_text_model_base_url to a verified "
				"local staging base and use text_download_model('" +
			    model.name + "')");
		auto error = DownloadTextModel(model, dir, StringValue::Get(base));
		if (!error.empty())
			throw InvalidInputException("text_match_score: " + error);
	}
	AnofoxTrace(AnofoxLogLevel::Info, "text_match_score: loading pinned fp32 BGE-large");
	bind.state->loaded = std::make_shared<LoadedMatch>(model, dir);
	return bind.state->loaded;
}
template <class EXPR>
auto MatchBindInfo(const EXPR &expr, int) -> decltype(expr.BindInfo().get()) {
	return expr.BindInfo().get();
}
template <class EXPR>
auto MatchBindInfo(const EXPR &expr, long) -> decltype(expr.bind_info.get()) {
	return expr.bind_info.get();
}
void MatchFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	auto &context = state.GetContext();
	TextInterruptScope interrupts(&context);
	const auto &bind = MatchBindInfo(state.expr.Cast<BoundFunctionExpression>(), 0)->Cast<MatchBindData>();
	result.SetVectorType(VectorType::FLAT_VECTOR);
	for (idx_t start = 0; start < args.size(); start += 8) {
		TextInterruptScope::Check();
		std::vector<text_match::Pair> pairs;
		bool any = false;
		for (idx_t i = start; i < std::min<idx_t>(args.size(), start + 8); ++i) {
			auto a = args.data[0].GetValue(i), b = args.data[1].GetValue(i);
			if (a.IsNull() || b.IsNull()) {
				pairs.push_back({std::nullopt, std::nullopt});
				continue;
			}
			pairs.push_back({StringValue::Get(a), StringValue::Get(b)});
			any = true;
		}
		if (!any) {
			for (idx_t i = 0; i < pairs.size(); ++i)
				result.SetValue(start + i, Value(LogicalTypeId::DOUBLE));
			continue;
		}
		try {
			auto model = LoadMatch(context, bind);
			auto batch = text_match::Prepare(model->tokenizer, pairs);
			std::vector<size_t> lengths;
			for (size_t row = 0; row < batch.row_indices.size(); ++row) {
				size_t len = 0;
				for (size_t j = 0; j < batch.sequence_length; ++j)
					len += batch.attention_mask[row * batch.sequence_length + j];
				lengths.push_back(len);
			}
			auto logits = model->executor->RunBatch(batch.input_ids, lengths, batch.sequence_length, true,
			                                        {"logits", {-1, 1}}, &batch.segment_ids);
			auto scores = text_match::Scores(batch, logits, {int64_t(lengths.size()), 1});
			for (idx_t i = 0; i < scores.size(); ++i)
				result.SetValue(start + i, scores[i] ? Value::DOUBLE(*scores[i]) : Value(LogicalTypeId::DOUBLE));
		} catch (const InterruptException &) {
			throw;
		} catch (const PermissionException &) {
			throw;
		} catch (const std::exception &e) {
			throw InvalidInputException("text_match_score: " + std::string(e.what()));
		}
	}
}
} // namespace
void RegisterTextMatchOptions(ExtensionLoader &loader) {
	DBConfig::GetConfig(loader.GetDatabaseInstance())
	    .AddExtensionOption("anofox_tab_text_match_model", "Default ordered-pair relevance model",
		                    LogicalTypeId::VARCHAR, Value(DEFAULT_MODEL), SetMatchModel);
}
void RegisterTextMatchFunctions(ExtensionLoader &loader) {
	ScalarFunctionSet functions("anofox_tab_text_match_score");
	for (size_t n : {size_t(2), size_t(3)}) {
		ScalarFunction fn("anofox_tab_text_match_score", vector<LogicalType>(n, LogicalTypeId::VARCHAR),
		                  LogicalTypeId::DOUBLE, MatchFunction);
		fn.SetBindCallback(&MatchBinder::Bind);
		fn.SetNullHandling(FunctionNullHandling::SPECIAL_HANDLING);
		// Loading/provisioning belongs to execution, never constant folding or EXPLAIN.
		duckdb_compat::SetStability(fn, FunctionStability::VOLATILE);
		functions.AddFunction(fn);
	}
	FunctionDescription description;
	description.description =
	    "Ordered BGE-large sigmoid relevance score; not an identity probability. NULL propagates.";
	description.parameter_names = {"a", "b", "model"};
	description.examples = {"SELECT text_match_score(NULL, 'candidate');"};
	RegisterScalarFunctionSetWithAlias(loader, functions, "text_match_score", {std::move(description)});
}
} // namespace anofox
} // namespace duckdb
