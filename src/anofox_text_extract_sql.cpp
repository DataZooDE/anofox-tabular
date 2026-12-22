#include "anofox_text_extract.hpp"
#include "anofox_duckdb_vectors.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_ner.hpp"
#include "anofox_trace.hpp"
#include "duckdb.hpp"
#include "duckdb/execution/expression_executor.hpp"
#include "duckdb/main/client_context_state.hpp"
#include "duckdb/planner/expression/bound_function_expression.hpp"
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb {
namespace anofox {
namespace text_extract {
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
auto Defaults(FN &fn, int) -> decltype(fn.GetSignature().GetParameter(2).SetDefaultValue(Value::DOUBLE(0.5)), void()) {
	fn.GetSignature().GetParameter(2).SetDefaultValue(Value::DOUBLE(0.5));
	fn.GetSignature().GetParameter(3).SetDefaultValue(Value(LogicalTypeId::VARCHAR));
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

LogicalType ExtractSpanStructType() {
	child_list_t<LogicalType> fields;
	fields.emplace_back("type", LogicalType(LogicalTypeId::VARCHAR));
	fields.emplace_back("text", LogicalType(LogicalTypeId::VARCHAR));
	fields.emplace_back("start_pos", LogicalType(LogicalTypeId::BIGINT));
	fields.emplace_back("end_pos", LogicalType(LogicalTypeId::BIGINT));
	fields.emplace_back("confidence", LogicalType(LogicalTypeId::DOUBLE));
	return LogicalType::STRUCT(std::move(fields));
}

LogicalType ExtractSpanListType() {
	return LogicalType::LIST(ExtractSpanStructType());
}

struct ExtractBind : FunctionData {
	std::string model;
	double threshold = 0.5;
	unique_ptr<FunctionData> Copy() const override {
		auto copy = make_uniq<ExtractBind>();
		copy->model = model;
		copy->threshold = threshold;
		return std::move(copy);
	}
	bool Equals(const FunctionData &other) const override {
		auto &o = other.Cast<ExtractBind>();
		return model == o.model && threshold == o.threshold;
	}
};

struct ExtractCallerCache : ClientContextState {
	LRUCache<std::string, std::vector<Span>> cache {NERModelManager::DEFAULT_CACHE_SIZE};
};

std::string MakeCacheKey(const TextModelMetadata &meta, const std::string &text,
                         const std::vector<std::string> &labels) {
	auto append = [](std::string &out, const std::string &part) {
		out += std::to_string(part.size());
		out.push_back(':');
		out += part;
		out.push_back('\n');
	};
	std::string key;
	append(key, meta.name);
	append(key, meta.revision);
	append(key, meta.format);
	append(key, text);
	key += std::to_string(labels.size());
	key.push_back('\n');
	for (const auto &label : labels) {
		append(key, label);
	}
	return key;
}

void SetExtractModel(ClientContext &, SetScope, Value &value) {
	if (value.IsNull()) {
		throw InvalidInputException("text_extract: model cannot be NULL");
	}
	try {
		GetExtractModelSpec(StringValue::Get(value));
	} catch (const std::exception &e) {
		throw InvalidInputException(e.what());
	}
}

void CheckThresholdType(const Expression &expression) {
	const auto &type = duckdb_compat::ReturnType(expression);
	if (!type.IsNumeric() && type.id() != LogicalTypeId::SQLNULL) {
		throw BinderException("text_extract: threshold must have type DOUBLE");
	}
}

void CheckModelType(const Expression &expression) {
	const auto id = duckdb_compat::ReturnType(expression).id();
	if (id != LogicalTypeId::VARCHAR && id != LogicalTypeId::SQLNULL) {
		throw BinderException("text_extract: model must have type VARCHAR");
	}
}

struct ResolveTypes {
	template <class INPUT>
	static void Call(INPUT &input) {
		const auto &args = input.GetArguments();
		CheckThresholdType(*args[2]);
		CheckModelType(*args[3]);
	}
};

template <class FN>
auto SetResolveTypes(FN &fn, int) -> decltype(fn.GetSignature(), void()) {
	fn.SetResolveTypesCallback(&ResolveTypes::Call);
}
template <class FN>
void SetResolveTypes(FN &, long) {
}

Value Constant(ClientContext &context, Expression &expression, const std::string &name, LogicalTypeId type,
               bool nullable = false, bool allow_numeric = false) {
	if (!expression.IsFoldable()) {
		throw BinderException("text_extract: " + name + " must be constant");
	}
	if (allow_numeric) {
		CheckThresholdType(expression);
	} else {
		CheckModelType(expression);
	}
	auto value = ExpressionExecutor::EvaluateScalar(context, expression);
	if (!nullable && value.IsNull()) {
		throw BinderException("text_extract: " + name + " cannot be NULL");
	}
	if (allow_numeric && !value.IsNull()) {
		value = value.DefaultCastAs(LogicalType(type));
	}
	return value;
}

template <class FUNCTION>
unique_ptr<FunctionData> BindImpl(ClientContext &context, FUNCTION &, vector<unique_ptr<Expression>> &args,
                                  bool native_named_args) {
	auto data = make_uniq<ExtractBind>();
	Value setting;
	if (duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_extract_model", setting) && !setting.IsNull()) {
		data->model = StringValue::Get(setting);
	} else {
		data->model = DEFAULT_MODEL;
	}
	std::array<int, 4> slots {{0, 1, -1, -1}};
	for (size_t i = 2; i < args.size(); ++i) {
		size_t slot = i;
		// DuckDB 1.5 binds scalar named arguments by position. Recover their parsed aliases.
		if (!native_named_args && !args[i]->GetAlias().empty()) {
			const auto alias = StringUtil::Lower(static_cast<const std::string &>(args[i]->GetAlias()));
			if (alias == "threshold") {
				slot = 2;
			} else if (alias == "model") {
				slot = 3;
			} else if (!args[i]->IsFoldable()) {
				throw BinderException("text_extract: optional arguments must be constant (unknown name or column '" +
				                      alias + "')");
			} else {
				throw BinderException("text_extract: unknown named argument '" + alias + "'");
			}
		}
		if (slot >= slots.size() || slots[slot] >= 0) {
			throw BinderException("text_extract: duplicate or misplaced named argument: " + args[i]->GetAlias());
		}
		slots[slot] = static_cast<int>(i);
	}
	if (slots[2] >= 0) {
		auto value = Constant(context, *args[slots[2]], "threshold", LogicalTypeId::DOUBLE, false, true);
		data->threshold = DoubleValue::Get(value);
		if (!std::isfinite(data->threshold) || data->threshold < 0.0 || data->threshold > 1.0) {
			throw BinderException("text_extract: threshold must be in [0,1]");
		}
	}
	if (slots[3] >= 0) {
		auto value = Constant(context, *args[slots[3]], "model", LogicalTypeId::VARCHAR, true);
		if (!value.IsNull()) {
			data->model = StringValue::Get(value);
		}
	}
	try {
		GetExtractModelSpec(data->model);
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

const TextModelMetadata &RequireMeta(const std::string &model) {
	const auto *meta = FindTextModel(model);
	if (!meta || meta->task != "extract") {
		throw InvalidInputException("text_extract: unknown model '" + model +
		                            "'. Available models: " + std::string(DEFAULT_MODEL));
	}
	return *meta;
}

std::shared_ptr<Extractor> Load(ClientContext &context, const TextModelMetadata &meta) {
	return AcquireExtractor(meta, [&]() {
		const auto unavailable = TextRuntimeUnavailableReason();
		if (!unavailable.empty()) {
			throw InvalidInputException("text_extract: " + unavailable);
		}
		auto directory = TextModelDir(meta);
		Value automatic, base;
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_auto_download", automatic);
		duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_model_base_url", base);
		const bool auto_download = BooleanValue::Get(automatic);
		const auto *weights = FindTextWeightsArtifact(meta);
		const auto not_provisioned = [&]() {
			return InvalidInputException("text_extract: " + TextModelProvisioningHint(meta, false, StringValue::Get(base)));
		};
		if (auto_download) {
			// Verify existing artifacts and check mirror availability before requiring external access.
			auto error = DownloadTextModel(&context, meta, directory, StringValue::Get(base));
			if (!error.empty()) {
				throw InvalidInputException("text_extract: " + error);
			}
		} else {
			if (!TextModelAssetsOnDisk(meta, directory)) {
				throw not_provisioned();
			}
			for (const auto &file : meta.files) {
				TextInterruptScope::Check();
				// The extractor verifies the weights in the mapping it reads them from.
				if (&file != weights && !VerifyArtifact((directory / file.name).string(), file).empty()) {
					throw not_provisioned();
				}
			}
		}
		auto format = FormatFromRegistryTag(meta.format);
		std::shared_ptr<Extractor> extractor;
		try {
			TextExpectedWeightsScope expected(weights);
			extractor = std::make_shared<Extractor>(directory.string(), meta.name, format);
		} catch (const TextArtifactError &error) {
			AnofoxTrace(AnofoxLogLevel::Warn, std::string("text_extract: ") + error.what());
			if (auto_download) {
				throw;
			}
			throw not_provisioned();
		}
		AnofoxTrace(AnofoxLogLevel::Info,
		            "text_extract: process cache loaded " + meta.name + "@" + meta.revision + "/" + meta.format);
		return extractor;
	});
}

void Execute(DataChunk &args, ExpressionState &state, duckdb::Vector &result) {
	auto &data = Data(state.expr.Cast<BoundFunctionExpression>(), 0)->Cast<ExtractBind>();
	auto &context = state.GetContext();
	TextInterruptScope scope(&context);
	try {
		const auto &meta = RequireMeta(data.model);
		auto caller_cache = context.registered_state->GetOrCreate<ExtractCallerCache>("anofox.text.extract.cache");
		Value cache_setting;
		size_t cache_capacity = NERModelManager::DEFAULT_CACHE_SIZE;
		if (duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_cache_size", cache_setting) &&
		    !cache_setting.IsNull()) {
			cache_capacity = static_cast<size_t>(BigIntValue::Get(cache_setting));
		}
		caller_cache->cache.SetCapacity(cache_capacity);

		UnifiedVectorFormat text_fmt, labels_fmt, elem_fmt;
		args.data[0].ToUnifiedFormat(args.size(), text_fmt);
		args.data[1].ToUnifiedFormat(args.size(), labels_fmt);
		const auto texts = UnifiedVectorFormat::GetData<string_t>(text_fmt);
		const auto lists = UnifiedVectorFormat::GetData<list_entry_t>(labels_fmt);
		auto &elem_vec = ListVector::GetEntry(args.data[1]);
		elem_vec.ToUnifiedFormat(ListVector::GetListSize(args.data[1]), elem_fmt);
		const auto elems = UnifiedVectorFormat::GetData<string_t>(elem_fmt);

		// Rows with the same text and labels share one item, so each is inferred once per
		// chunk even when the caller cache is off or bypassed. Keys live in the map, whose
		// nodes are stable.
		struct Item {
			const std::string *key;
			std::string text;
			std::vector<std::string> labels;
			std::vector<Span> spans;
		};
		constexpr auto NULL_ROW = std::numeric_limits<size_t>::max();
		std::vector<Item> unique_items;
		std::unordered_map<std::string, size_t> item_index;
		std::vector<size_t> row_items(args.size(), NULL_ROW);

		// Validate all labels before acquiring the model so bad label inputs fail without downloading/loading.
		for (idx_t row = 0; row < args.size(); ++row) {
			TextInterruptScope::Check();
			const auto t_idx = text_fmt.sel->get_index(row);
			const auto l_idx = labels_fmt.sel->get_index(row);
			if (!text_fmt.validity.RowIsValid(t_idx) || !labels_fmt.validity.RowIsValid(l_idx)) {
				continue;
			}
			const auto &entry = lists[l_idx];
			std::vector<std::string> raw_labels;
			raw_labels.reserve(entry.length);
			for (idx_t k = 0; k < entry.length; ++k) {
				const auto e_idx = elem_fmt.sel->get_index(entry.offset + k);
				if (!elem_fmt.validity.RowIsValid(e_idx)) {
					throw InvalidInputException("text_extract: label must not be NULL");
				}
				raw_labels.emplace_back(elems[e_idx].GetString());
			}
			auto unique_labels = Labels(raw_labels);
			auto text = texts[t_idx].GetString();
			const auto entry_item = item_index.emplace(MakeCacheKey(meta, text, unique_labels), unique_items.size());
			row_items[row] = entry_item.first->second;
			if (entry_item.second) {
				unique_items.push_back({&entry_item.first->first, std::move(text), std::move(unique_labels), {}});
			}
		}

		const bool use_cache = cache_capacity > 0 && data.threshold >= static_cast<double>(CACHE_MIN_THRESHOLD);
		for (auto &item : unique_items) {
			TextInterruptScope::Check();
			std::vector<Span> pre_threshold;
			if (use_cache) {
				if (auto cached = caller_cache->cache.Get(*item.key)) {
					pre_threshold = std::move(*cached);
				} else {
					pre_threshold = Load(context, meta)->ExtractAll(item.text, item.labels, CACHE_MIN_THRESHOLD);
					caller_cache->cache.Put(*item.key, pre_threshold);
				}
			} else {
				const float decode_floor = data.threshold == 0.0
				                               ? 0.0f
				                               : std::nextafter(static_cast<float>(data.threshold), 0.0f);
				pre_threshold = Load(context, meta)->Extract(item.text, item.labels, decode_floor);
			}
			for (const auto &s : pre_threshold) {
				if (static_cast<double>(s.score) >= data.threshold) {
					item.spans.push_back(s);
				}
			}
		}
		size_t total_spans = 0;
		for (const auto id : row_items) {
			total_spans += id == NULL_ROW ? 0 : unique_items[id].spans.size();
		}

		result.SetVectorType(VectorType::FLAT_VECTOR);
		ListVector::SetListSize(result, 0);
		ListVector::Reserve(result, total_spans);
		auto result_entries = duckdb_compat::FlatData<list_entry_t>(result);
		auto &child_struct = ListVector::GetEntry(result);
		child_struct.SetVectorType(VectorType::FLAT_VECTOR);
		auto &struct_entries = StructVector::GetEntries(child_struct);
		auto &type_vec = anofox::VectorRef(struct_entries[0]);
		auto &text_vec = anofox::VectorRef(struct_entries[1]);
		auto &start_vec = anofox::VectorRef(struct_entries[2]);
		auto &end_vec = anofox::VectorRef(struct_entries[3]);
		auto &conf_vec = anofox::VectorRef(struct_entries[4]);
		type_vec.SetVectorType(VectorType::FLAT_VECTOR);
		text_vec.SetVectorType(VectorType::FLAT_VECTOR);
		start_vec.SetVectorType(VectorType::FLAT_VECTOR);
		end_vec.SetVectorType(VectorType::FLAT_VECTOR);
		conf_vec.SetVectorType(VectorType::FLAT_VECTOR);
		auto type_data = duckdb_compat::FlatData<string_t>(type_vec);
		auto text_data = duckdb_compat::FlatData<string_t>(text_vec);
		auto start_data = duckdb_compat::FlatData<int64_t>(start_vec);
		auto end_data = duckdb_compat::FlatData<int64_t>(end_vec);
		auto conf_data = duckdb_compat::FlatData<double>(conf_vec);

		idx_t offset = 0;
		for (idx_t row = 0; row < args.size(); ++row) {
			if (row_items[row] == NULL_ROW) {
				FlatVector::SetNull(result, row, true);
				result_entries[row] = list_entry_t {offset, 0};
				continue;
			}
			FlatVector::SetNull(result, row, false);
			const auto &item = unique_items[row_items[row]];
			const auto count = item.spans.size();
			result_entries[row] = list_entry_t {offset, count};
			for (const auto &s : item.spans) {
				type_data[offset] = StringVector::AddString(type_vec, s.label);
				text_data[offset] = StringVector::AddString(text_vec, item.text.substr(s.start, s.end - s.start));
				start_data[offset] = static_cast<int64_t>(s.start);
				end_data[offset] = static_cast<int64_t>(s.end);
				conf_data[offset] = static_cast<double>(s.score);
				++offset;
			}
		}
		ListVector::SetListSize(result, offset);
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &e) {
		std::string message = e.what();
		for (const std::string prefix : {"text_extract: ", "unigram_tokenizer: ", "text: "}) {
			if (message.rfind(prefix, 0) == 0) {
				message.erase(0, prefix.size());
			}
		}
		throw InvalidInputException("text_extract: " + message);
	}
}

} // namespace

void RegisterExtractOptions(ExtensionLoader &loader) {
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
	config.AddExtensionOption("anofox_tab_text_extract_model",
	                          "Extraction model: gliner2-multi-v1 (EN/DE zero-shot span extraction, q8_0 default)",
	                          LogicalTypeId::VARCHAR, Value(DEFAULT_MODEL), SetExtractModel);
}

void RegisterExtractFunctions(ExtensionLoader &loader) {
	ScalarFunctionSet functions("anofox_tab_text_extract");
	ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
	const bool has_defaults = HasDefaults(probe, 0);
	for (size_t arity = 2; arity <= 4; ++arity) {
		vector<LogicalType> types = {LogicalTypeId::VARCHAR, LogicalType::LIST(LogicalTypeId::VARCHAR)};
		if (arity >= 3) {
			types.push_back(has_defaults ? LogicalTypeId::DOUBLE : LogicalTypeId::ANY);
		}
		if (arity >= 4) {
			types.push_back(has_defaults ? LogicalTypeId::VARCHAR : LogicalTypeId::ANY);
		}
		ScalarFunction fn("anofox_tab_text_extract", types, ExtractSpanListType(), Execute);
		if (arity < 4 && has_defaults) {
			continue;
		}
		SetBind(fn, 0);
		SetResolveTypes(fn, 0);
		SetNulls(fn, 0);
		duckdb_compat::NameArguments(fn, {"text", "labels", "threshold", "model"});
		if (arity == 4) {
			Defaults(fn, 0);
		}
		functions.AddFunction(fn);
	}
	FunctionDescription desc;
	desc.parameter_names = {"text", "labels", "threshold", "model"};
	desc.description =
	    "Zero-shot EN/DE entity span extraction via local GLiNER2 (512-token overlapping windows, Duden D2 "
	    "unit-period attachment). Returns LIST(STRUCT(type, text, start_pos, end_pos, confidence)) with UTF-8 byte "
	    "offsets. NULL text or labels propagate; empty labels, NULL/empty elements or >32 unique labels error.";
	RegisterScalarFunctionSetWithAlias(loader, functions, "text_extract", {std::move(desc)});
}

} // namespace text_extract
} // namespace anofox
} // namespace duckdb
