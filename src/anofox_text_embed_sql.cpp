#include "anofox_text_embed.hpp"
#include "anofox_text_embed_load.hpp"
#include "anofox_function_alias.hpp"
#include "duckdb.hpp"
#include "duckdb/execution/expression_executor.hpp"
#include "duckdb/planner/expression/bound_function_expression.hpp"
#include <mutex>
// This shared header imports ArrayVector on both supported DuckDB lines. Avoid
// __has_include picking up an unrelated system DuckDB header on 1.5.6.
#include "duckdb/function/cast/variant/array_to_variant.hpp"
#include <map>
#include <tuple>
#include <array>
#include <algorithm>
#include <limits>
#include <string_view>
#include <unordered_map>
#include "anofox_trace.hpp"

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
	fn.GetSignature().GetParameter(3).SetDefaultValue(Value::BOOLEAN(true));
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
struct EmbedBind : FunctionData {
	std::string model;
	Kind kind = Kind::Passage;
	bool truncate = true;
	unique_ptr<FunctionData> Copy() const override {
		auto copy = make_uniq<EmbedBind>();
		copy->model = model;
		copy->kind = kind;
		copy->truncate = truncate;
		return std::move(copy);
	}
	bool Equals(const FunctionData &other) const override {
		auto &o = other.Cast<EmbedBind>();
		return model == o.model && kind == o.kind && truncate == o.truncate;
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
void CheckOptionType(const Expression &expression, const std::string &name, LogicalTypeId type) {
	if (duckdb_compat::ReturnType(expression).id() != type && duckdb_compat::ReturnType(expression).id() != LogicalTypeId::SQLNULL)
		throw BinderException("text_embed: " + name + " must have type " + LogicalType(type).ToString());
}
// DuckDB 2.0 casts before binding: validate at type resolution to preserve the
// declared SQL signature without accepting implicit option coercions.
struct ResolveTypes {
	template <class INPUT>
	static void Call(INPUT &input) {
		const auto &args = input.GetArguments();
		CheckOptionType(*args[1], "kind", LogicalTypeId::VARCHAR);
		CheckOptionType(*args[2], "model", LogicalTypeId::VARCHAR);
		CheckOptionType(*args[3], "truncate", LogicalTypeId::BOOLEAN);
	}
};
template <class FN>
auto SetResolveTypes(FN &fn, int) -> decltype(fn.GetSignature(), void()) {
	fn.SetResolveTypesCallback(&ResolveTypes::Call);
}
template <class FN>
void SetResolveTypes(FN &, long) {
}
Value Constant(ClientContext &context, Expression &expression, const std::string &name,
               LogicalTypeId type, bool nullable = false) {
	if (!expression.IsFoldable())
		throw BinderException("text_embed: " + name + " must be constant");
	CheckOptionType(expression, name, type);
	auto value = ExpressionExecutor::EvaluateScalar(context, expression);
	if (!nullable && value.IsNull())
		throw BinderException("text_embed: " + name + " cannot be NULL");
	return value;
}
template <class FUNCTION>
unique_ptr<FunctionData> BindImpl(ClientContext &context, FUNCTION &function, vector<unique_ptr<Expression>> &args,
                                  bool native_named_args) {
	auto data = make_uniq<EmbedBind>();
	Value setting;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_embed_model", setting);
	data->model = StringValue::Get(setting);
	std::array<int, 4> slots {{0, -1, -1, -1}};
	for (size_t i = 1; i < args.size(); ++i) {
		size_t slot = i;
		// DuckDB 1.5 binds scalar named arguments by position. Recover their parsed aliases.
		if (!native_named_args && !args[i]->GetAlias().empty()) {
			const auto alias = StringUtil::Lower(static_cast<const std::string &>(args[i]->GetAlias()));
			if (alias == "kind")
				slot = 1;
			else if (alias == "model")
				slot = 2;
			else if (alias == "truncate")
				slot = 3;
			else if (!args[i]->IsFoldable())
				// 1.5 also puts positional column names in the alias field.
				throw BinderException("text_embed: optional arguments must be constant (unknown name or column '" +
				                      alias + "')");
			else
				throw BinderException("text_embed: unknown named argument '" + alias + "'");
		}
		if (slot >= slots.size() || slots[slot] >= 0)
			throw BinderException("text_embed: duplicate or misplaced named argument: " + args[i]->GetAlias());
		slots[slot] = static_cast<int>(i);
	}
	if (slots[2] >= 0) {
		auto value = Constant(context, *args[slots[2]], "model", LogicalTypeId::VARCHAR, true);
		if (!value.IsNull())
			data->model = StringValue::Get(value);
	}
	try {
		const auto &spec = GetModelSpec(data->model);
		if (slots[1] >= 0)
			data->kind = ParseKind(StringValue::Get(Constant(context, *args[slots[1]], "kind", LogicalTypeId::VARCHAR)));
		if (slots[3] >= 0)
			data->truncate =
			    BooleanValue::Get(Constant(context, *args[slots[3]], "truncate", LogicalTypeId::BOOLEAN));
		ReturnType(function, LogicalType::ARRAY(LogicalTypeId::FLOAT, spec.dimension), 0);
	} catch (const std::invalid_argument &e) {
		throw BinderException(e.what());
	}
	return std::move(data);
}
struct Bind {
	static unique_ptr<FunctionData> Call(ClientContext &context, ScalarFunction &fn,
	                                     vector<unique_ptr<Expression>> &args) {
		return BindImpl(context, fn, args, false);
	}
	template <class INPUT>
	static unique_ptr<FunctionData> Call(INPUT &input) {
		return BindImpl(input.GetClientContext(), input.GetBoundFunction(), input.GetArguments(), true);
	}
};
template <class FN>
auto SetBind(FN &fn, int) -> decltype(fn.GetSignature(), void()) {
	fn.SetBindCallback(&Bind::Call);
}
template <class FN>
auto SetBind(FN &fn, long) -> decltype((void)fn.bind) {
	fn.bind = &Bind::Call;
}
template <class FN>
auto SetNulls(FN &fn, int) -> decltype(fn.SetNullHandling(FunctionNullHandling::SPECIAL_HANDLING), void()) {
	fn.SetNullHandling(FunctionNullHandling::SPECIAL_HANDLING);
}
template <class FN>
auto SetNulls(FN &fn, long) -> decltype(fn.null_handling = FunctionNullHandling::SPECIAL_HANDLING, void()) {
	fn.null_handling = FunctionNullHandling::SPECIAL_HANDLING;
}
std::shared_ptr<Embedder> Load(ClientContext &context, const EmbedBind &data) {
	const auto *meta = FindTextModel(data.model);
	if (!meta || meta->task != "embed")
		throw InvalidInputException("text_embed: unknown model '" + data.model +
		                            "'. Available models: granite-embedding-278m-multilingual, multilingual-e5-small");
	return AcquireEmbedder(*meta, [&]() {
		const auto unavailable = TextRuntimeUnavailableReason();
		if (!unavailable.empty())
			throw InvalidInputException("text_embed: " + unavailable);
		auto directory = TextModelDir(*meta);
		Value automatic, base;
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_auto_download", automatic);
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_model_base_url", base);
		const bool auto_download = BooleanValue::Get(automatic);
		const auto *weights = FindTextWeightsArtifact(*meta);
		const auto not_provisioned = [&]() {
			return InvalidInputException("text_embed: " + TextModelProvisioningHint(*meta, false, StringValue::Get(base)));
		};
		if (auto_download) {
			// DownloadTextModel verifies each existing artifact and checks mirror availability
			// before requiring external access for any missing/corrupt artifact.
			auto error = DownloadTextModel(&context, *meta, directory, StringValue::Get(base));
			if (!error.empty())
				throw InvalidInputException("text_embed: " + error);
		} else {
			if (!TextModelAssetsOnDisk(*meta, directory))
				throw not_provisioned();
			for (const auto &file : meta->files) {
				TextInterruptScope::Check();
				// The embedder verifies the weights in the mapping it reads them from.
				if (&file != weights && !VerifyArtifact((directory / file.name).string(), file).empty())
					throw not_provisioned();
			}
		}
		std::shared_ptr<Embedder> model;
		try {
			model = std::make_shared<Embedder>(directory.string(), data.model, "f32", weights);
		} catch (const TextArtifactError &error) {
			AnofoxTrace(AnofoxLogLevel::Warn, std::string("text_embed: ") + error.what());
			if (auto_download)
				throw;
			throw not_provisioned();
		}
		AnofoxTrace(AnofoxLogLevel::Info,
		            "text_embed: process cache loaded " + meta->name + "@" + meta->revision + "/" + meta->format);
		return model;
	});
}
void Execute(DataChunk &args, ExpressionState &state, duckdb::Vector &result) {
	auto &data = Data(state.expr.Cast<BoundFunctionExpression>(), 0)->Cast<EmbedBind>();
	auto &context = state.GetContext();
	TextInterruptScope scope(&context);
	try {
		UnifiedVectorFormat input;
		args.data[0].ToUnifiedFormat(args.size(), input);
		const auto strings = UnifiedVectorFormat::GetData<string_t>(input);
		// Only distinct texts of the chunk are copied and embedded. The views point into
		// the input vector, whose string_t entries also hold the inlined strings.
		constexpr auto NO_TEXT = std::numeric_limits<size_t>::max();
		std::unordered_map<std::string_view, size_t> distinct;
		std::vector<size_t> distinct_ids(args.size(), NO_TEXT);
		std::vector<std::optional<std::string>> texts;
		for (idx_t row = 0; row < args.size(); ++row) {
			const auto index = input.sel->get_index(row);
			if (!input.validity.RowIsValid(index))
				continue;
			const auto &string = strings[index];
			const auto entry = distinct.emplace(std::string_view(string.GetData(), string.GetSize()), texts.size());
			if (entry.second)
				texts.emplace_back(string.GetString());
			distinct_ids[row] = entry.first->second;
		}
		std::vector<std::optional<Vector>> embeddings;
		if (!texts.empty()) {
			// Truncation flags change the outcome of truncate=false, so ask for them only here.
			std::vector<bool> truncated;
			embeddings = Load(context, data)->Embed(texts, data.kind, true, data.truncate, true,
			                                        data.truncate ? &truncated : nullptr);
			size_t truncated_texts = 0, truncated_rows = 0;
			for (const bool flag : truncated)
				truncated_texts += flag;
			if (truncated_texts)
				for (const auto id : distinct_ids)
					truncated_rows += id != NO_TEXT && truncated[id];
			// The embedder counts distinct texts only; report the affected rows as well.
			if (truncated_rows != truncated_texts)
				AnofoxTrace(AnofoxLogLevel::Info, "text_embed: with duplicate texts, truncation affects " +
				                                      std::to_string(truncated_rows) + " row(s) in chunk");
		}
		result.SetVectorType(VectorType::FLAT_VECTOR);
		auto &child = ArrayVector::GetEntry(result);
		child.SetVectorType(VectorType::FLAT_VECTOR);
		auto output = duckdb_compat::FlatData<float>(child);
		const auto dimension = GetModelSpec(data.model).dimension;
		for (idx_t row = 0; row < args.size(); ++row) {
			const auto id = distinct_ids[row];
			const auto *embedding = id == NO_TEXT || !embeddings[id] ? nullptr : &*embeddings[id];
			FlatVector::SetNull(result, row, !embedding);
			if (embedding)
				std::copy(embedding->begin(), embedding->end(), output + row * dimension);
		}
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &e) {
		std::string message = e.what();
		for (const std::string prefix : {"text_embed: ", "unigram_tokenizer: ", "text: "}) {
			if (message.rfind(prefix, 0) == 0)
				message.erase(0, prefix.size());
		}
		throw InvalidInputException("text_embed: " + message);
	}
}
} // namespace
std::shared_ptr<Embedder> LoadEmbedder(ClientContext &context, const std::string &model) {
	EmbedBind data;
	data.model = model;
	return Load(context, data);
}
void RegisterEmbedOptions(ExtensionLoader &loader) {
	RegisterTextRuntimeOptions(loader);
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
	config.AddExtensionOption("anofox_tab_text_embed_model", "Embedding model: granite-embedding-278m-multilingual (768), multilingual-e5-small (384)",
	                          LogicalTypeId::VARCHAR, Value("granite-embedding-278m-multilingual"), SetEmbedModel);
}
void RegisterEmbedFunctions(ExtensionLoader &loader) {
	ScalarFunctionSet functions("anofox_tab_text_embed");
	for (size_t arity = 1; arity <= 4; ++arity) {
		vector<LogicalType> types(arity, LogicalTypeId::VARCHAR);
		ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
		// 1.5 resolves overloads positionally before BindImpl recovers names.
		// ANY preserves the supplied type until the named slot is validated.
		if (!HasDefaults(probe, 0)) {
			for (size_t i = 1; i < arity; ++i)
				types[i] = LogicalTypeId::ANY;
		}
		if (arity == 4 && HasDefaults(probe, 0))
			types[3] = LogicalTypeId::BOOLEAN;
		ScalarFunction fn("anofox_tab_text_embed", types, LogicalType::ARRAY(LogicalTypeId::FLOAT, 768), Execute);
		if (arity < 4 && HasDefaults(fn, 0))
			continue;
		SetBind(fn, 0);
		SetResolveTypes(fn, 0);
		SetNulls(fn, 0);
		duckdb_compat::NameArguments(fn, {"text", "kind", "model", "truncate"});
		if (arity == 4)
			Defaults(fn, 0);
		functions.AddFunction(fn);
	}
	FunctionDescription desc;
	desc.parameter_names = {"text", "kind", "model", "truncate"};
	desc.description = "L2-normalized local embedding; Granite CLS without prefixes, E5 mask mean with prefixes; 512-token truncation. "
	                   "Returns FLOAT[768] for Granite or FLOAT[384] for multilingual-e5-small (catalog lists FLOAT[768]). "
	                   "NULL propagates; empty text is embedded.";
	RegisterScalarFunctionSetWithAlias(loader, functions, "text_embed", {std::move(desc)});
}
} // namespace text_embed
} // namespace anofox
} // namespace duckdb
