#include "anofox_text_embed.hpp"
#include "anofox_function_alias.hpp"
#include "duckdb.hpp"
#include "duckdb/execution/expression_executor.hpp"
#include "duckdb/planner/expression/bound_function_expression.hpp"
#include <mutex>

namespace duckdb {
namespace anofox {
namespace text_embed {
namespace {
template <class EXPR>
auto Data(EXPR &expr, int) -> decltype(expr.BindInfo().get()) {
	return expr.BindInfo().get();
}
template <class EXPR>
auto Data(EXPR &expr, long) -> decltype(expr.bind_info.get()) {
	return expr.bind_info.get();
}
template <class FN>
auto ReturnType(FN &fn, const LogicalType &type, int) -> decltype(fn.SetReturnType(type), void()) {
	fn.SetReturnType(type);
}
template <class FN>
auto ReturnType(FN &fn, const LogicalType &type, long) -> decltype(fn.return_type = type, void()) {
	fn.return_type = type;
}
template <class FN>
auto Defaults(FN &fn, int) -> decltype(fn.GetSignature().GetParameter(1).SetDefaultValue(Value("passage")), void()) {
	fn.GetSignature().GetParameter(1).SetDefaultValue(Value("passage"));
	fn.GetSignature().GetParameter(2).SetDefaultValue(Value(LogicalTypeId::VARCHAR));
}
template <class FN>
void Defaults(FN &, long) {
}
template <class FN>
auto HasDefaults(FN &fn, int) -> decltype(fn.GetSignature(), bool()) {
	return true;
}
template <class FN>
bool HasDefaults(FN &, long) {
	return false;
}
struct Loaded {
	std::mutex mutex;
	std::shared_ptr<Embedder> model;
};
struct EmbedBind : FunctionData {
	std::string model;
	Kind kind = Kind::Passage;
	std::shared_ptr<Loaded> loaded = std::make_shared<Loaded>();
	unique_ptr<FunctionData> Copy() const override {
		auto copy = make_uniq<EmbedBind>();
		copy->model = model;
		copy->kind = kind;
		copy->loaded = loaded;
		return std::move(copy);
	}
	bool Equals(const FunctionData &other) const override {
		auto &o = other.Cast<EmbedBind>();
		return model == o.model && kind == o.kind;
	}
};
void SetEmbedModel(ClientContext &, SetScope, Value &value) {
	if (value.IsNull())
		throw InvalidInputException("text_embed: model cannot be NULL");
	try {
		GetModelSpec(StringValue::Get(value));
	} catch (const std::exception &e) {
		throw InvalidInputException(e.what());
	}
}
std::string Constant(ClientContext &context, Expression &expression) {
	if (!expression.IsFoldable())
		throw BinderException("text_embed: kind and model must be constant");
	auto value = ExpressionExecutor::EvaluateScalar(context, expression);
	if (value.IsNull())
		throw BinderException("text_embed: kind and model cannot be NULL");
	return StringValue::Get(value);
}
template <class FUNCTION>
unique_ptr<FunctionData> BindImpl(ClientContext &context, FUNCTION &function, vector<unique_ptr<Expression>> &args) {
	auto data = make_uniq<EmbedBind>();
	Value setting;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_embed_model", setting);
	data->model = StringValue::Get(setting);
	if (args.size() > 2) {
		if (!args[2]->IsFoldable())
			throw BinderException("text_embed: model must be constant");
		if (!ExpressionExecutor::EvaluateScalar(context, *args[2]).IsNull())
			data->model = Constant(context, *args[2]);
	}
	try {
		const auto &spec = GetModelSpec(data->model);
		if (args.size() > 1)
			data->kind = ParseKind(Constant(context, *args[1]));
		ReturnType(function, LogicalType::ARRAY(LogicalTypeId::FLOAT, spec.dimension), 0);
	} catch (const std::invalid_argument &e) {
		throw BinderException(e.what());
	}
	return std::move(data);
}
struct Bind {
	static unique_ptr<FunctionData> Call(ClientContext &context, ScalarFunction &fn,
	                                     vector<unique_ptr<Expression>> &args) {
		return BindImpl(context, fn, args);
	}
	template <class INPUT>
	static unique_ptr<FunctionData> Call(INPUT &input) {
		return BindImpl(input.GetClientContext(), input.GetBoundFunction(), input.GetArguments());
	}
};
std::shared_ptr<Embedder> Load(ClientContext &context, const EmbedBind &data) {
	std::lock_guard<std::mutex> lock(data.loaded->mutex);
	if (data.loaded->model)
		return data.loaded->model;
	const auto *meta = FindTextModel(data.model);
	if (!meta || meta->task != "embed")
		throw InvalidInputException("text_embed: model is not registered");
	const auto unavailable = TextRuntimeUnavailableReason();
	if (!unavailable.empty())
		throw InvalidInputException("text_embed: " + unavailable);
	auto directory = TextModelDir(*meta);
	bool verified = !directory.empty();
	for (const auto &file : meta->files) {
		if (!verified || !VerifyArtifact((directory / file.name).string(), file).empty()) {
			verified = false;
			break;
		}
	}
	if (!verified) {
		Value automatic, base;
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_auto_download", automatic);
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_model_base_url", base);
		if (!BooleanValue::Get(automatic))
			throw InvalidInputException("text_embed: missing or corrupt model; call text_download_model('" +
			                            data.model + "')");
		RequireTextExternalAccess(context, "text_embed model provisioning");
		auto error = DownloadTextModel(*meta, directory, StringValue::Get(base));
		if (!error.empty())
			throw InvalidInputException("text_embed: " + error);
	}
	try {
		data.loaded->model = std::make_shared<Embedder>(directory.string(), data.model);
	} catch (const std::exception &e) {
		throw InvalidInputException("text_embed: " + std::string(e.what()));
	}
	return data.loaded->model;
}
void Execute(DataChunk &args, ExpressionState &state, duckdb::Vector &result) {
	auto &data = Data(state.expr.Cast<BoundFunctionExpression>(), 0)->Cast<EmbedBind>();
	auto &context = state.GetContext();
	TextInterruptScope scope(&context);
	std::vector<std::optional<std::string>> texts;
	bool any = false;
	for (idx_t i = 0; i < args.size(); ++i) {
		auto value = args.data[0].GetValue(i);
		if (value.IsNull())
			texts.emplace_back(std::nullopt);
		else {
			texts.emplace_back(StringValue::Get(value));
			any = true;
		}
	}
	std::vector<std::optional<Vector>> embeddings(texts.size());
	if (any)
		embeddings = Load(context, data)->Embed(texts, data.kind);
	for (idx_t i = 0; i < args.size(); ++i) {
		if (!embeddings[i]) {
			result.SetValue(i, Value(result.GetType()));
			continue;
		}
		vector<Value> values;
		for (auto v : *embeddings[i])
			values.push_back(Value::FLOAT(v));
		result.SetValue(i, Value::ARRAY(LogicalTypeId::FLOAT, std::move(values)));
	}
}
} // namespace
void RegisterEmbedOptions(ExtensionLoader &loader) {
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
	config.AddExtensionOption("anofox_tab_text_embed_model",
	                          "Embedding model: multilingual-e5-small (384), multilingual-e5-base (768)",
	                          LogicalTypeId::VARCHAR, Value("multilingual-e5-small"), SetEmbedModel);
}
void RegisterEmbedFunctions(ExtensionLoader &loader) {
	ScalarFunctionSet functions("anofox_tab_text_embed");
	for (size_t arity = 1; arity <= 3; ++arity) {
		ScalarFunction fn("anofox_tab_text_embed", vector<LogicalType>(arity, LogicalTypeId::VARCHAR),
		                  LogicalType::ARRAY(LogicalTypeId::FLOAT, 384), Execute);
		if (arity < 3 && HasDefaults(fn, 0))
			continue;
		fn.SetBindCallback(&Bind::Call);
		fn.SetNullHandling(FunctionNullHandling::SPECIAL_HANDLING);
		duckdb_compat::NameArguments(fn, {"text", "kind", "model"});
		if (arity == 3)
			Defaults(fn, 0);
		functions.AddFunction(fn);
	}
	FunctionDescription desc;
	desc.parameter_names = {"text", "kind", "model"};
	desc.description = "L2-normalized local E5 embedding; query/passage prefix, mask mean, 512-token truncation. NULL "
	                   "propagates; empty text is embedded.";
	RegisterScalarFunctionSetWithAlias(loader, functions, "text_embed", {std::move(desc)});
}
} // namespace text_embed
} // namespace anofox
} // namespace duckdb
