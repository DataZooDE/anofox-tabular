#include "duckdb/function/function_binder.hpp"
#include "duckdb/planner/expression/bound_reference_expression.hpp"
#include "anofox_text_match_headers.hpp"
#include "anofox_text_match_roles.hpp"
#include "anofox_text_match_address.hpp"
#include "anofox_postal.hpp"
#include "anofox_text_match_material.hpp"
#include "anofox_text_match_material_v3.hpp"
#include "anofox_text_match_legal.hpp"
#include "re2/re2.h"
#include "anofox_text_embed_load.hpp"
#include "anofox_text_match_rules.hpp"
#include <numeric>
#include <openssl/sha.h>
#include "anofox_text_fold.hpp"
#include "anofox_text_type_detection.hpp"
#include "duckdb/catalog/catalog.hpp"
#include "duckdb/catalog/catalog_entry/scalar_function_catalog_entry.hpp"
#include "utf8proc_wrapper.hpp"
#include "utf8proc.hpp"
#include "anofox_phonenumber_metadata.hpp"
#include <cstdlib>
#include "anofox_email.hpp"
#include "anofox_phonenumber.hpp"
#include "anofox_vat.hpp"
#include "anofox_pii.hpp"
#include "anofox_money_currency.hpp"
#include "duckdb/common/types/date.hpp"
#include <regex>
#include <set>
#include "anofox_text_match.hpp"
#include "anofox_text_record_formula.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include "duckdb/main/client_context_state.hpp"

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
#include "anofox_trace.hpp"

namespace duckdb {
namespace anofox {
namespace text_match {
namespace {
struct RecordProviders : ClientContextState {
    std::function<RecordEmbedding(const std::string &)> embedding;
    std::optional<bool> address_available;
};
constexpr const char *PROVIDERS_STATE="anofox.text_match.formula_providers";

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
auto Defaults(FN &fn, int) -> decltype(fn.GetSignature().GetParameter(2).SetDefaultValue(Value("auto")), void()) {
	fn.GetSignature().GetParameter(2).SetDefaultValue(Value("auto"));
	fn.GetSignature().GetParameter(3).SetDefaultValue(Value(LogicalTypeId::VARCHAR));
	fn.GetSignature().GetParameter(4).SetDefaultValue(Value::BOOLEAN(true));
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
struct MatchBind : FunctionData {
	std::string region;
	std::string kind = "auto";
	bool truncate = true;
	unique_ptr<FunctionData> Copy() const override {
		auto copy = make_uniq<MatchBind>();
		copy->region = region;
		copy->kind = kind;
		copy->truncate = truncate;
		return std::move(copy);
	}
	bool Equals(const FunctionData &other) const override {
		auto &o = other.Cast<MatchBind>();
		return region == o.region && kind == o.kind && truncate == o.truncate;
	}
};
void CheckOptionType(const Expression &expression, const std::string &name, LogicalTypeId type) {
	if (duckdb_compat::ReturnType(expression).id() != type &&
	    duckdb_compat::ReturnType(expression).id() != LogicalTypeId::SQLNULL)
		throw BinderException("text_match_score: " + name + " must have type " + LogicalType(type).ToString());
}
// DuckDB 2.0 casts before binding: validate at type resolution to preserve the
// declared SQL signature without accepting implicit option coercions.
struct ResolveTypes {
	template <class INPUT>
	static void Call(INPUT &input) {
		const auto &args = input.GetArguments();
		CheckOptionType(*args[0], "a", LogicalTypeId::VARCHAR);
		CheckOptionType(*args[1], "b", LogicalTypeId::VARCHAR);
		CheckOptionType(*args[2], "kind", LogicalTypeId::VARCHAR);
		CheckOptionType(*args[3], "region", LogicalTypeId::VARCHAR);
		CheckOptionType(*args[4], "truncate", LogicalTypeId::BOOLEAN);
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
               bool nullable = false) {
	if (!expression.IsFoldable())
		throw BinderException("text_match_score: " + name + " must be constant");
	CheckOptionType(expression, name, type);
	auto value = ExpressionExecutor::EvaluateScalar(context, expression);
	if (!nullable && value.IsNull())
		throw BinderException("text_match_score: " + name + " cannot be NULL");
	return value;
}
template <class FUNCTION>
unique_ptr<FunctionData> BindImpl(ClientContext &context, FUNCTION &function, vector<unique_ptr<Expression>> &args,
                                  bool native_named_args) {
	auto data = make_uniq<MatchBind>();
	CheckOptionType(*args[0], "a", LogicalTypeId::VARCHAR);
	CheckOptionType(*args[1], "b", LogicalTypeId::VARCHAR);
	Value setting;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_phonenumber_default_region", setting);
	data->region = StringValue::Get(setting);
	std::array<int, 5> slots {{0, 1, -1, -1, -1}};
	for (size_t i = 2; i < args.size(); ++i) {
		size_t slot = i;
		// DuckDB 1.5 binds scalar named arguments by position. Recover their parsed aliases.
		if (!native_named_args && !args[i]->GetAlias().empty()) {
			const auto alias = StringUtil::Lower(static_cast<const std::string &>(args[i]->GetAlias()));
			if (alias == "kind")
				slot = 2;
			else if (alias == "region")
				slot = 3;
			else if (alias == "truncate")
				slot = 4;
			else if (!args[i]->IsFoldable())
				// 1.5 also puts positional column names in the alias field.
				throw BinderException(
				    "text_match_score: optional arguments must be constant (unknown name or column '" + alias + "')");
			else
				throw BinderException("text_match_score: unknown named argument '" + alias + "'");
		}
		if (slot >= slots.size() || slots[slot] >= 0)
			throw BinderException("text_match_score: duplicate or misplaced named argument: " + args[i]->GetAlias());
		slots[slot] = static_cast<int>(i);
	}
	if (slots[3] >= 0) {
		auto value = Constant(context, *args[slots[3]], "region", LogicalTypeId::VARCHAR, true);
		if (!value.IsNull())
			data->region = StringValue::Get(value);
	}
	data->region = phonenumber::NormalizeRegionCode(data->region);
	if (!phonenumber::GetMetadataForRegion(data->region))
		throw BinderException("text_match_score: unknown region");
	try {
		if (slots[2] >= 0)
			data->kind = StringValue::Get(Constant(context, *args[slots[2]], "kind", LogicalTypeId::VARCHAR));
		if (slots[4] >= 0)
			data->truncate = BooleanValue::Get(Constant(context, *args[slots[4]], "truncate", LogicalTypeId::BOOLEAN));
		static const std::set<std::string> kinds = {
		    "auto",  "email",      "phone",       "vat",          "iban",    "number",        "date",
		    "money", "identifier", "person_name", "company_name", "address", "material_text", "free_text"};
		if (!kinds.count(data->kind))
			throw BinderException("text_match_score: unknown kind; accepted kinds: auto, email, phone, vat, iban, number, date, money, identifier, person_name, company_name, address, material_text, free_text");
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

LogicalType ResultType() {
	return LogicalType::STRUCT({{"score", LogicalTypeId::DOUBLE},
	                            {"kind", LogicalTypeId::VARCHAR},
	                            {"status", LogicalTypeId::VARCHAR},
	                            {"components", LogicalType::MAP(LogicalTypeId::VARCHAR, LogicalTypeId::DOUBLE)},
	                            {"evidence", LogicalType::LIST(LogicalTypeId::VARCHAR)},
	                            {"truncated_a", LogicalTypeId::BOOLEAN},
	                            {"truncated_b", LogicalTypeId::BOOLEAN}});
}

// Each resolved host expression owns its executor/state and reusable vectors.
struct HostCall {
    unique_ptr<Expression> expression;
    ExpressionExecutor executor;
    DataChunk input, output;
    HostCall(ClientContext &context, const std::string &name, idx_t arity, LogicalTypeId type)
        : executor(context) {
        vector<LogicalType> types(arity, LogicalTypeId::VARCHAR);
        vector<unique_ptr<Expression>> children;
        for (idx_t i = 0; i < arity; ++i)
            children.push_back(make_uniq<BoundReferenceExpression>(LogicalTypeId::VARCHAR, i));
        auto entry = Catalog::GetEntry<ScalarFunctionCatalogEntry>(context, QualifiedName::Parse(name),
                                                                  OnEntryNotFound::THROW_EXCEPTION);
        ErrorData error;
        expression = FunctionBinder(context).BindScalarFunction(*entry, std::move(children), error);
        if (!expression) error.Throw();
        executor.AddExpression(*expression);
        input.Initialize(Allocator::Get(context), types);
        output.Initialize(Allocator::Get(context), {LogicalType(type)});
    }
    Value Run(const vector<Value> &values) {
        input.Reset();
        output.Reset();
        duckdb_compat::SetChildCardinality(input, 1);
        for (idx_t i = 0; i < values.size(); ++i) input.data[i].SetValue(0, values[i]);
        executor.Execute(input, output);
        return output.data[0].GetValue(0);
    }
    // Evaluates a binary VARCHAR function returning DOUBLE over `count` operand
    // pairs, one vector at a time. pairAt(i) returns references to both operands.
    template <class PAIR_AT>
    std::vector<double> RunBatch(size_t count, PAIR_AT pairAt) {
        std::vector<double> result;
        result.reserve(count);
        for (size_t begin = 0; begin < count; begin += STANDARD_VECTOR_SIZE) {
            TextInterruptScope::Check();
            const auto rows = std::min<idx_t>(STANDARD_VECTOR_SIZE, count - begin);
            input.Reset();
            output.Reset();
            duckdb_compat::SetChildCardinality(input, rows);
            auto &left = input.data[0];
            auto &right = input.data[1];
            left.SetVectorType(VectorType::FLAT_VECTOR);
            right.SetVectorType(VectorType::FLAT_VECTOR);
            auto leftData = duckdb_compat::FlatData<string_t>(left);
            auto rightData = duckdb_compat::FlatData<string_t>(right);
            for (idx_t i = 0; i < rows; ++i) {
                const auto operands = pairAt(begin + i);
                leftData[i] = StringVector::AddString(left, operands.first);
                rightData[i] = StringVector::AddString(right, operands.second);
            }
            executor.Execute(input, output);
            UnifiedVectorFormat format;
            duckdb_compat::ToUnifiedFormat(output.data[0], rows, format);
            const auto values = UnifiedVectorFormat::GetData<double>(format);
            for (idx_t i = 0; i < rows; ++i) {
                const auto index = format.sel->get_index(i);
                if (!format.validity.RowIsValid(index))
                    throw InternalException("text_match_score: host similarity returned NULL");
                result.push_back(values[index]);
            }
        }
        return result;
    }
};
struct FormulaHost {
    ClientContext &context;
    std::map<std::string, unique_ptr<HostCall>> calls;
    explicit FormulaHost(ClientContext &context) : context(context) {}
    ClientContext &GetContext() { return context; }
};
struct MatchHostState : public FunctionLocalState {
    FormulaHost host;
    explicit MatchHostState(ClientContext &context) : host(context) {}
};
FormulaHost &Host(ExpressionState &state) {
    auto &local = state.Cast<ExecuteFunctionState>().local_state;
    if (!local) local = make_uniq<MatchHostState>(state.GetContext());
    return local->Cast<MatchHostState>().host;
}
std::mutex &HostBindMutex() {
    static std::mutex mutex;
    return mutex;
}
HostCall &EnsureHostCall(FormulaHost &state, const std::string &name, idx_t arity, LogicalTypeId type) {
    auto &calls = state.calls;
    const auto key = name + "/" + std::to_string(arity);
    auto found = calls.find(key);
    if (found == calls.end()) {
        std::lock_guard<std::mutex> guard(HostBindMutex());
        found = calls.emplace(key, make_uniq<HostCall>(state.GetContext(), name, arity, type)).first;
    }
    return *found->second;
}
Value HostValue(FormulaHost &state, const std::string &name, const vector<Value> &values, LogicalTypeId type) {
    return EnsureHostCall(state, name, values.size(), type).Run(values);
}
Value HostValue(ExpressionState &state, const std::string &name, const vector<Value> &values, LogicalTypeId type) {
    return HostValue(Host(state), name, values, type);
}
Value HostInteger(FormulaHost &state, const std::string &name, const vector<Value> &values) {
	return HostValue(state, name, values, LogicalTypeId::BIGINT);
}
// Status eligibility is Unicode-defined, independent of host metric units.
size_t CodePointCount(const std::string &text) {
    size_t count = 0, offset = 0;
    while (offset < text.size()) {
        utf8proc_int32_t point;
        const auto width = utf8proc_iterate(
            reinterpret_cast<const utf8proc_uint8_t *>(text.data() + offset),
            text.size() - offset, &point);
        if (width <= 0)
            throw InvalidInputException("text_match_score: invalid UTF-8");
        offset += static_cast<size_t>(width);
        ++count;
    }
    return count;
}
// Bound the truncated lexical window in Unicode code points, never bytes.
std::string ClassicWindow(const std::string &text) {
    size_t offset = 0;
    for (size_t count = 0; count < 512 && offset < text.size(); ++count) {
        utf8proc_int32_t point;
        auto width = utf8proc_iterate(
            reinterpret_cast<const utf8proc_uint8_t *>(text.data() + offset),
            text.size() - offset, &point);
        if (width <= 0)
            throw InvalidInputException("text_match_score: invalid UTF-8");
        offset += static_cast<size_t>(width);
    }
    return text.substr(0, offset);
}
int64_t HostUnits(FormulaHost &state, const std::string &text) {
	ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
	return HostInteger(state, HasDefaults(probe, 0) ? "length" : "strlen", {Value(text)}).GetValue<int64_t>();
}
Value Hamming(FormulaHost &state, const std::string &a, const std::string &b) {
	auto left = HostInteger(state, "length", {Value(a)}), right = HostInteger(state, "length", {Value(b)});
	// The older host's hamming uses bytes, even though length counts code points.
	ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
	bool eligible =
	    HasDefaults(probe, 0) ? left == right && left.GetValue<int64_t>() > 0 : a.size() == b.size() && !a.empty();
	if (!eligible)
		return Value(LogicalTypeId::DOUBLE);
	return Value::DOUBLE(HostInteger(state, "hamming", {Value(a), Value(b)}).GetValue<int64_t>());
}
bool Decimal(std::string &s) {
	if (!text_types::IsDecimalGrammar(s))
		return false;
	bool negative = s[0] == '-';
	if (s[0] == '-' || s[0] == '+')
		s.erase(0, 1);
	auto dot = s.find('.');
	auto whole = s.substr(0, dot), fraction = dot == std::string::npos ? std::string() : s.substr(dot + 1);
	auto first = whole.find_first_not_of('0');
	whole = first == std::string::npos ? "0" : whole.substr(first);
	while (!fraction.empty() && fraction.back() == '0')
		fraction.pop_back();
	s = (negative && (whole != "0" || !fraction.empty()) ? "-" : "") + whole + (fraction.empty() ? "" : "." + fraction);
	return true;
}
bool Normalize(std::string &s, const std::string &kind, const std::string &region) {
	if (kind == "identifier") {
		std::unique_ptr<char, decltype(&std::free)> normalized(Utf8Proc::Normalize(s.data(), s.size()), &std::free);
		if (!normalized)
			throw InvalidInputException("text_match_score: Unicode normalization failed");
		// Normalize embedded-NUL segments separately to retain exact string contents.
		if (s.find('\0') == std::string::npos)
			s = normalized.get();
		else {
			std::string composed;
			size_t begin = 0;
			while (begin < s.size()) {
				auto end = s.find('\0', begin);
				if (end == std::string::npos)
					end = s.size();
				std::unique_ptr<char, decltype(&std::free)> part(Utf8Proc::Normalize(s.data() + begin, end - begin),
				                                                 &std::free);
				if (!part)
					throw InvalidInputException("text_match_score: Unicode normalization failed");
				composed += part.get();
				if (end < s.size())
					composed.push_back('\0');
				begin = end + 1;
			}
			s = std::move(composed);
		}
		if (text_types::IsUuidShape(s))
			s = StringUtil::Lower(s);
		return true;
	}
	if (kind == "number")
		return Decimal(s);
	if (kind == "email") {
		if (!ValidateDefaultEmail(s))
			return false;
		auto at = s.find('@');
		s = s.substr(0, at + 1) + StringUtil::Lower(s.substr(at + 1));
		return true;
	}
	if (kind == "phone") {
		static const std::regex nonPhone(
		    R"(([0-9]{4,5}|[0-9]{4}-[0-9]{2}-[0-9]{2}|[0-9]{1,2}[./][0-9]{1,2}[./][0-9]{4}))");
		if (std::regex_match(s, nonPhone))
			return false;
		auto &manager = phonenumber::PhoneNumberManager::Instance();
		auto parts = manager.Parse(s, region, region);
		if (!parts.IsValidNumber())
			return false;
		s = manager.Format(s, region, phonenumber::PhoneNumberFormatOption::E164, region) + ";" + parts.extension;
		return true;
	}
	if (kind == "vat") {
		auto &registry = VATRegistry::Instance();
		s = registry.NormalizeVAT(s);
		auto parts = registry.SplitVAT(s);
		return parts && registry.IsValidSyntax(parts->first, parts->second) &&
		       registry.IsValidChecksum(parts->first, parts->second);
	}
	if (kind == "iban") {
		s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == ' '; }), s.end());
		s = StringUtil::Upper(s);
		static const IBANRecognizer validator;
		return validator.Validate(s);
	}
	if (kind == "date") {
		if (!text_types::IsIsoDateShape(s))
			return false;
		date_t date;
		idx_t pos = 0;
		bool special = false;
		return Date::TryConvertDate(s.c_str(), s.size(), pos, date, special, true) == DateCastResult::SUCCESS;
	}
	if (kind == "money") {
		auto space = s.find(' ');
		if (space == std::string::npos)
			return false;
		auto currency = StringUtil::Upper(s.substr(0, space)), amount = s.substr(space + 1);
		StringUtil::Trim(amount);
		if (!CurrencyRegistry::GetInstance().CurrencyExists(currency) || !Decimal(amount))
			return false;
		auto dot = amount.find('.');
		if (dot != std::string::npos && amount.size() - dot - 1 > 3)
			return false;
		auto integer = amount.substr(amount[0] == '-' ? 1 : 0,
		                             dot == std::string::npos ? std::string::npos : dot - (amount[0] == '-' ? 1 : 0));
		if (integer.size() > 15)
			return false;
		s = currency + " " + amount;
		return true;
	}
	throw NotImplementedException("text_match_score: fuzzy kinds are not implemented yet");
}
Value AddressUnavailable(bool rawEqual) {
	vector<Value> keys, values;
	for (auto key : {"raw_equal", "cosine", "address_parts", "address_part_coverage", "strict_conflict"}) {
		keys.emplace_back(key);
		values.emplace_back(LogicalTypeId::DOUBLE);
	}
	values[0] = Value::DOUBLE(rawEqual);
	return Value::STRUCT({{"score", Value(LogicalTypeId::DOUBLE)},
	                      {"kind", Value("address")},
	                      {"status", Value("unavailable")},
	                      {"components", Value::MAP(LogicalTypeId::VARCHAR, LogicalTypeId::DOUBLE, keys, values)},
	                      {"evidence", Value::LIST(LogicalTypeId::VARCHAR, {Value("postal_unavailable")})},
	                      {"truncated_a", Value::BOOLEAN(false)},
	                      {"truncated_b", Value::BOOLEAN(false)}});
}
bool AddressParts(ClientContext &context, const std::string &text,
                  std::map<std::string, std::vector<std::string>> &parts) {
    auto providers=context.registered_state->Get<RecordProviders>(PROVIDERS_STATE);
    if (providers && providers->address_available.has_value()) return *providers->address_available;
#if HAVE_LIBPOSTAL
	return postal::PostalManager::Instance().TryParseAvailable(context, text, parts);
#else
	return false;
#endif
}
// Frozen Python normalization: NFKC first, then Unicode casefold.
std::string ReferenceFold(const std::string &text) {
    auto transform = [](const std::string &input, utf8proc_option_t flags) {
        utf8proc_uint8_t *buffer = nullptr;
        auto length = utf8proc_map(reinterpret_cast<const utf8proc_uint8_t *>(input.data()),
                                  input.size(), &buffer, flags);
        if (length < 0) {
            free(buffer);
            throw InvalidInputException("text_match_score: Unicode normalization failed");
        }
        std::unique_ptr<utf8proc_uint8_t, decltype(&free)> owner(buffer, &free);
        return std::string(reinterpret_cast<const char *>(buffer), length);
    };
    return transform(transform(text, static_cast<utf8proc_option_t>(UTF8PROC_STABLE | UTF8PROC_COMPAT | UTF8PROC_COMPOSE)),
                     UTF8PROC_CASEFOLD);
}
// Case-folded text with every ASCII whitespace run collapsed to one space. The
// six characters are single bytes, so the scan never splits a UTF-8 sequence.
std::string Lexical(const std::string &text) {
    auto folded = ReferenceFold(text);
    size_t out = 0;
    bool space = false;
    for (const char c : folded) {
        const bool blank = c == ' ' || (c >= '\t' && c <= '\r');
        if (!blank) folded[out++] = c;
        else if (!space) folded[out++] = ' ';
        space = blank;
    }
    folded.resize(out);
    return folded;
}
bool IsNameKind(const std::string &kind) {
    return kind == "person_name" || kind == "company_name" || kind == "material_text";
}
// Punctuation-free name. Company names keep '&' as a token and get canonical legal forms.
std::string NameText(const std::string &text, const std::string &kind) {
    static const duckdb_re2::RE2 punctuation("[^\\p{L}\\p{N}_]+");
    static const duckdb_re2::RE2 companyPunctuation("[^\\p{L}\\p{N}_&]+");
    const bool company = kind == "company_name";
    std::string clean;
    if (company && text.find('&') != std::string::npos) {
        for (const char c : text) {
            if (c == '&') clean += " & ";
            else clean += c;
        }
    } else {
        clean = text;
    }
    duckdb_re2::RE2::GlobalReplace(&clean, company ? companyPunctuation : punctuation, " ");
    StringUtil::Trim(clean);
    if (!company) return clean;
    const auto split = StringUtil::Split(clean, ' ');
    const auto tokens = ExpandLegal(std::vector<std::string>(split.begin(), split.end()));
    std::string out;
    for (const auto &token : tokens) {
        if (!out.empty()) out += ' ';
        out += token;
    }
    return out;
}
// Moves legal-form tokens into `forms`, unless nothing distinctive would remain.
void ExtractLegalForms(vector<string> &tokens, std::set<std::string> &forms) {
    static const std::set<string> connective = {"und","mit","für","co","e","v","k","&"};
    vector<string> core;
    for (size_t i=0;i<tokens.size();++i) {
        const auto &t=tokens[i];
        bool phrase = ((t=="&" || t=="und") && i && LegalTokens().count(tokens[i-1]) && i+2<tokens.size() && tokens[i+1]=="co" && tokens[i+2]=="kg") || (t=="co" && i+1<tokens.size() && tokens[i+1]=="kg") ||
            (t=="e" && i+1<tokens.size() && (tokens[i+1]=="v" || tokens[i+1]=="k")) ||
            ((t=="v" || t=="k") && i && tokens[i-1]=="e") ||
            (t=="mit" && i && tokens[i-1]=="gesellschaft" && i+2<tokens.size() && tokens[i+1]=="beschränkter" && tokens[i+2]=="haftung");
        if ((LegalTokens().count(t) || t=="&") && (!connective.count(t) || phrase)) forms.insert(t);
        else core.push_back(t);
    }
    if (!core.empty()) tokens=std::move(core);
}
bool IsAcronymOf(const vector<string> &a, const vector<string> &b) {
    string allInitials;
    for (const auto &t : b) {
        utf8proc_int32_t point;
        auto width=utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(t.data()),t.size(),&point);
        if (width>0) allInitials+=t.substr(0,width);
    }
    if (a.size()==1 && b.size()>1 && a[0]==allInitials) return true;
    vector<string> x, y;
    for (auto &t : a) if (!CompanyGenericTokens().count(t)) x.push_back(t);
    for (auto &t : b) if (!CompanyGenericTokens().count(t)) y.push_back(t);
    if (x.size() != 1 || y.size() <= 1) return false;
    string initials;
    for (auto &t : y) {
        utf8proc_int32_t point;
        auto width = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(t.data()), t.size(), &point);
        if (width <= 0) return false;
        initials += t.substr(0, width);
    }
    return x[0] == initials;
}
// One operand of a fuzzy comparison. `text` is what whole-string metrics compare;
// tokens exist for name-like kinds only.
struct FuzzySide {
    std::string lexical, text;
    Attributes attributes;
    vector<string> tokens;
    std::set<std::string> legal;
    // Sorted distinct tokens, and the position of every token in that list.
    std::vector<std::string> distinct;
    std::vector<size_t> distinct_ids;

    void Tokenize(const std::string &kind, bool truncate) {
        text = NameText(text, kind);
        tokens = StringUtil::Split(truncate ? ClassicWindow(text) : text, ' ');
        if (kind == "company_name") ExtractLegalForms(tokens, legal);
        distinct.assign(tokens.begin(), tokens.end());
        std::sort(distinct.begin(), distinct.end());
        distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
        distinct_ids.reserve(tokens.size());
        for (const auto &token : tokens)
            distinct_ids.push_back(static_cast<size_t>(
                std::lower_bound(distinct.begin(), distinct.end(), token) - distinct.begin()));
    }
};
// Everything about a fuzzy comparison that does not depend on its direction.
struct FuzzyPair {
    FuzzySide left, right;
    double dot = 0;
    std::vector<std::string> conflicts; // strict evidence that forces the score to zero
    bool code_conflict = false;
    size_t address_total = 0, address_joint = 0, address_equal = 0;
};
// Without diagnostics, work that cannot change the score is skipped.
FuzzyPair PrepareFuzzyPair(const std::string &kind, const std::string &a, const std::string &b,
                           const std::string &measureA, const std::string &measureB, const Attributes &addressA,
                           const Attributes &addressB, bool truncate, double dot, bool diagnostics) {
    FuzzyPair pair;
    pair.dot = dot;
    if (kind == "free_text" && !diagnostics) return pair;
    auto &left = pair.left, &right = pair.right;
    left.lexical = Lexical(a);
    right.lexical = Lexical(b);
    if ((kind == "person_name" || kind == "address") && left.lexical == right.lexical) pair.dot = 1.0;
    const bool material = kind == "material_text";
    if (material) {
        left.attributes = MaterialAttributes(left.lexical);
        right.attributes = MaterialAttributes(right.lexical);
        pair.conflicts = MaterialConflicts(left.attributes, right.attributes);
    } else if (kind == "address") {
        std::set<std::string> attributes;
        for (auto &entry : addressA) attributes.insert(entry.first);
        for (auto &entry : addressB) attributes.insert(entry.first);
        for (auto &key : attributes) {
            if (key == "_street" || ((key == "unit" || key == "level") && !CorroboratedUnit(addressA, addressB)))
                continue;
            ++pair.address_total;
            auto x = addressA.find(key), y = addressB.find(key);
            if (x == addressA.end() || y == addressB.end() || x->second.size() != 1 || y->second.size() != 1)
                continue;
            ++pair.address_joint;
            if (x->second == y->second) ++pair.address_equal;
            else pair.conflicts.push_back("address_conflict:" + key);
        }
    }
    if (!diagnostics && !pair.conflicts.empty()) return pair;
    left.text = material ? measureA : left.lexical;
    right.text = material ? measureB : right.lexical;
    if (IsNameKind(kind)) {
        left.Tokenize(kind, truncate);
        right.Tokenize(kind, truncate);
    }
    if (material) pair.code_conflict = material_v3::CodeConflict(a, b);
    return pair;
}
// Host Jaro-Winkler values of the forward direction, followed by those of the
// reverse direction when `both`. A direction's block holds the whole strings when
// `whole`, then all distinct token pairs, row-major by its first operand. Operand
// order is passed through: only the host decides whether its metric is symmetric.
struct FuzzySimilarities {
    std::vector<double> values;
    size_t block = 0;
    bool whole = false;
};
FuzzySimilarities JaroWinkler(FormulaHost &state, const FuzzyPair &pair, bool whole, bool both) {
    using Operands = std::pair<const std::string &, const std::string &>;
    const size_t header = whole ? 1 : 0;
    const size_t block = header + pair.left.distinct.size() * pair.right.distinct.size();
    FuzzySimilarities result;
    result.whole = whole;
    result.block = block;
    if (!block) return result;
    auto &call = EnsureHostCall(state, "jaro_winkler_similarity", 2, LogicalTypeId::DOUBLE);
    result.values = call.RunBatch(block * (both ? 2 : 1), [&](size_t i) {
        const bool reverse = i >= block;
        const auto &x = reverse ? pair.right : pair.left, &y = reverse ? pair.left : pair.right;
        const size_t offset = reverse ? i - block : i;
        if (offset < header) return Operands(x.text, y.text);
        const size_t token = offset - header;
        return Operands(x.distinct[token / y.distinct.size()], y.distinct[token % y.distinct.size()]);
    });
    return result;
}
// Score of one direction with the components it was computed from.
struct FuzzyScores {
    double score = 0, token_score = 0;
    double core = 0, legal = 0, penalty = 0;
    size_t unmatched = 0;
    bool initialism = false;
};
FuzzyScores ScoreFuzzyDirection(const std::string &kind, const FuzzyPair &pair,
                                const FuzzySimilarities &similarities, bool reverse) {
    FuzzyScores result;
    const auto &left = reverse ? pair.right : pair.left, &right = reverse ? pair.left : pair.right;
    size_t next = reverse ? similarities.block : 0;
    const double jaroWinkler = similarities.whole ? similarities.values[next++] : 0;
    std::vector<double> leftBest(left.distinct.size(), 0), rightBest(right.distinct.size(), 0);
    if (IsNameKind(kind)) {
        // Each distinct token pair is resolved once; summation keeps the original
        // token order, so duplicates preserve the exact naive Monge-Elkan result.
        for (auto &leftValue : leftBest) {
            for (auto &rightValue : rightBest) {
                const auto similarity = similarities.values[next++];
                leftValue = std::max(leftValue, similarity);
                rightValue = std::max(rightValue, similarity);
            }
        }
        double leftSum = 0, rightSum = 0;
        for (const auto id : left.distinct_ids) leftSum += leftBest[id];
        for (const auto id : right.distinct_ids) rightSum += rightBest[id];
        result.token_score = left.tokens.empty() || right.tokens.empty()
            ? 0 : (leftSum / left.tokens.size() + rightSum / right.tokens.size()) / 2;
    }
    result.score = FuzzyScore(kind, pair.dot, jaroWinkler, result.token_score);
    if (kind == "company_name") {
        const auto unmatched = [](const FuzzySide &side, const std::vector<double> &best) {
            size_t count = 0;
            for (size_t i = 0; i < side.tokens.size(); ++i)
                count += !CompanyGenericTokens().count(side.tokens[i]) && best[side.distinct_ids[i]] < .9;
            return count;
        };
        result.initialism = IsAcronymOf(left.tokens, right.tokens) || IsAcronymOf(right.tokens, left.tokens);
        if (!result.initialism) result.unmatched = unmatched(left, leftBest) + unmatched(right, rightBest);
        size_t intersection = 0;
        for (auto &t : left.legal) intersection += right.legal.count(t);
        const double legal = left.legal.empty() || right.legal.empty() ? .5 : double(intersection) / (left.legal.size()+right.legal.size()-intersection);
        const double core = std::max(result.token_score, double(result.initialism));
        const double penalty = std::min(.6, .1 * result.unmatched);
        result.score = std::max(0., std::min(1., .10*std::max(0., std::min(1., pair.dot)) + .85*core + .05*legal - penalty));
        result.legal = legal;
        result.core = core;
        result.penalty = penalty;
    }
    if (!pair.conflicts.empty()) result.score = 0;
    if (kind == "material_text") result.score = std::max(0., result.score - (pair.code_conflict ? .1 : 0.));
    return result;
}
Value FuzzyText(FormulaHost &state, const std::string &a, const std::string &b, bool truncate, bool rawEqual,
                const std::string &kind, const Attributes &addressA, const Attributes &addressB,
                bool unresolved, bool ta, bool tb, bool eligible, double dot,
                const std::string &measureA, const std::string &measureB) {
    TextInterruptScope scope(&state.GetContext());
    const Value null(LogicalTypeId::DOUBLE);
	vector<Value> evidence;
	Value addressParts = null, addressCoverage = null;
	Value companyCore = null, companyLegal = null, companyInitialism = null, companyUnmatched = null, companyPenalty = null;
	Value codeConflict = null, codePenalty = null;
	Value numeric = null, present = null, conflict = null;
	Value me = null, jaro = null, lev = null, dam = null, ds = null;
	Value score = null, cosine = null, jw = null, jaccard = null;
	if (eligible) {
		const auto pair = PrepareFuzzyPair(kind, a, b, measureA, measureB, addressA, addressB, truncate, dot, true);
		const auto &x = pair.left.text, &y = pair.right.text;
		const bool whole = kind == "material_text" || (CodePointCount(x) <= 512 && CodePointCount(y) <= 512);
		const auto similarities = JaroWinkler(state, pair, whole, false);
		const auto scores = ScoreFuzzyDirection(kind, pair, similarities, false);
		score = Value::DOUBLE(scores.score);
		cosine = Value::DOUBLE(pair.dot);
		if (whole)
			jw = Value::DOUBLE(similarities.values[0]);
		for (auto &reason : pair.conflicts)
			evidence.emplace_back(reason);
		if (IsNameKind(kind))
			me = Value::DOUBLE(scores.token_score);
		if (kind == "company_name") {
			const auto &legalLeft = pair.left.legal, &legalRight = pair.right.legal;
			companyCore = Value::DOUBLE(scores.core);
			companyLegal = Value::DOUBLE(scores.legal);
			companyInitialism = Value::DOUBLE(scores.initialism);
			companyUnmatched = Value::DOUBLE(scores.unmatched);
			companyPenalty = Value::DOUBLE(scores.penalty);
			if (!legalLeft.empty() && !legalRight.empty() && legalLeft != legalRight)
				evidence.emplace_back("legal_conflict");
			if (scores.unmatched)
				evidence.emplace_back("unmatched_distinctive_token");
		}
		if (kind == "person_name" || kind == "company_name") {
			jaro = HostValue(state, "jaro_similarity", {Value(x), Value(y)}, LogicalTypeId::DOUBLE);
			lev = Value::DOUBLE(HostInteger(state, "levenshtein", {Value(x), Value(y)}).GetValue<int64_t>());
			dam = Value::DOUBLE(HostInteger(state, "damerau_levenshtein", {Value(x), Value(y)}).GetValue<int64_t>());
			auto length = std::max(HostUnits(state, x), HostUnits(state, y));
			ds = Value::DOUBLE(length ? 1 - dam.GetValue<double>() / length : 1);
		}
		if (kind == "address") {
			if (pair.address_joint)
				addressParts = Value::DOUBLE(double(pair.address_equal) / pair.address_joint);
			addressCoverage = Value::DOUBLE(pair.address_total ? double(pair.address_joint) / pair.address_total : 0);
			conflict = Value::DOUBLE(!pair.conflicts.empty());
		}
		if (kind == "material_text") {
			const auto numbers = [](const FuzzySide &side) {
				auto tokens = text_numbers::Tokens(side.lexical);
				for (auto &attribute : side.attributes)
					for (auto &v : attribute.second)
						tokens.insert(attribute.first + ":" + v);
				return tokens;
			};
			const auto na = numbers(pair.left), nb = numbers(pair.right);
			numeric = Value::DOUBLE(text_numbers::Jaccard(na, nb));
			present = Value::DOUBLE(!na.empty() || !nb.empty());
			conflict = Value::DOUBLE(!pair.conflicts.empty());
			codeConflict = Value::DOUBLE(pair.code_conflict);
			codePenalty = Value::DOUBLE(pair.code_conflict ? .1 : 0.);
			if (pair.code_conflict)
				evidence.emplace_back("material_code_conflict");
			auto lowerRole = [&](const std::string &token) {
				return HostValue(state, "lower", {Value(token)}, LogicalTypeId::VARCHAR).ToString();
			};
			for (auto &reason : RoleEvidence(a, b, lowerRole))
				evidence.emplace_back(reason);
		}
		auto chars = [](const std::string &text) {
			std::set<std::string> out;
			for (size_t i = 0; i < text.size();) {
				size_t end = i + 1;
				while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
					++end;
				out.insert(text.substr(i, end - i));
				i = end;
			}
			return out;
		};
		auto left = chars(x), right = chars(y);
		size_t intersection = 0;
		for (auto &c : left)
			intersection += right.count(c);
		auto total = left.size() + right.size() - intersection;
		jaccard = Value::DOUBLE(total ? double(intersection) / total : 0);
	}
	if (unresolved)
		evidence.emplace_back("unresolved_text");
	vector<Value> keys = {Value("raw_equal"), Value("cosine"), Value("jaro_winkler")},
	              values = {Value::DOUBLE(rawEqual), cosine, jw};
	if ((kind == "person_name" || kind == "company_name")) {
		for (auto key :
		     {"token_jaro_winkler", "jaro", "levenshtein_distance", "damerau_distance", "damerau_similarity"})
			keys.emplace_back(key);
		for (auto value : {me, jaro, lev, dam, ds})
			values.push_back(value);
        if (kind == "company_name") {
            for (auto key : {"core_monge_elkan","legal_jaccard","initialism","unmatched_distinctive","distinctive_penalty"}) keys.emplace_back(key);
            for (auto value : {companyCore,companyLegal,companyInitialism,companyUnmatched,companyPenalty}) values.push_back(value);
        }
	} else if (kind == "address") {
		keys = {Value("raw_equal"), Value("cosine"), Value("address_parts"), Value("address_part_coverage"),
		        Value("strict_conflict")};
		values = {Value::DOUBLE(rawEqual), cosine, addressParts, addressCoverage, conflict};
	} else if (kind == "material_text") {
		for (auto key : {"token_jaro_winkler", "numeric_jaccard", "numeric_present", "attribute_conflict", "code_conflict", "code_penalty"})
			keys.emplace_back(key);
		for (auto value : {me, numeric, present, conflict, codeConflict, codePenalty})
			values.push_back(value);
	} else {
		keys.emplace_back("character_jaccard");
		values.push_back(jaccard);
	}
	return Value::STRUCT({{"score", score},
	                      {"kind", kind == "auto" ? Value(LogicalTypeId::VARCHAR) : Value(kind)},
	                      {"status", Value(eligible ? "ok" : "too_long")},
	                      {"components", Value::MAP(LogicalTypeId::VARCHAR, LogicalTypeId::DOUBLE, keys, values)},
	                      {"evidence", Value::LIST(LogicalTypeId::VARCHAR, evidence)},
	                      {"truncated_a", Value::BOOLEAN(ta)},
	                      {"truncated_b", Value::BOOLEAN(tb)}});
}

text_types::ScalarEvidence DetectFuzzy(ExpressionState &state, const std::string &text) {
	auto nfc = HostValue(state, "nfc_normalize", {Value(text)}, LogicalTypeId::VARCHAR);
	auto lower = HostValue(state, "lower", {nfc}, LogicalTypeId::VARCHAR).ToString();
	return text_types::DetectFuzzy(text, lower);
}
vector<Value> ComponentKeys(const std::string &kind) {
	vector<Value> keys = {Value("raw_equal")};
	if (kind == "person_name" || kind == "company_name") {
		for (auto key : {"cosine", "jaro_winkler", "token_jaro_winkler", "jaro", "levenshtein_distance",
		                 "damerau_distance", "damerau_similarity"})
			keys.emplace_back(key);
        if (kind == "company_name") for (auto key : {"core_monge_elkan", "legal_jaccard", "initialism", "unmatched_distinctive", "distinctive_penalty"}) keys.emplace_back(key);
	} else if (kind == "address") {
		for (auto key : {"cosine", "address_parts", "address_part_coverage", "strict_conflict"})
			keys.emplace_back(key);
	} else if (kind == "material_text") {
		for (auto key : {"cosine", "jaro_winkler", "token_jaro_winkler", "numeric_jaccard", "numeric_present",
		                 "attribute_conflict", "code_conflict", "code_penalty"})
			keys.emplace_back(key);
	} else if (kind == "free_text") {
		for (auto key : {"cosine", "jaro_winkler", "character_jaccard"})
			keys.emplace_back(key);
	} else {
		keys.emplace_back("normalized_equal");
		if (kind == "identifier")
			keys.emplace_back("hamming");
	}
	return keys;
}
const char *InputStatus(std::string_view text) {
    if (text.size() > 65536) return "too_long";
    if (!Utf8Proc::IsValid(text.data(), text.size())) return "invalid";
    return "ok";
}
void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
	auto &data = Data(state.expr.Cast<BoundFunctionExpression>(), 0)->Cast<MatchBind>();
    struct Pending {
        idx_t row;
        std::string a, b, kind;
        bool equal, unresolved;
        Attributes left, right;
        std::string measureA, measureB;
    };
    std::vector<Pending> pending;

    UnifiedVectorFormat leftFormat, rightFormat;
    args.data[0].ToUnifiedFormat(args.size(), leftFormat);
    args.data[1].ToUnifiedFormat(args.size(), rightFormat);
    auto leftData = UnifiedVectorFormat::GetData<string_t>(leftFormat);
    auto rightData = UnifiedVectorFormat::GetData<string_t>(rightFormat);
	for (idx_t i = 0; i < args.size(); ++i) {
        auto li = leftFormat.sel->get_index(i), ri = rightFormat.sel->get_index(i);
        if (!leftFormat.validity.RowIsValid(li) || !rightFormat.validity.RowIsValid(ri)) {
			result.SetValue(i, Value(ResultType()));
			continue;
		}
        auto a = leftData[li].GetString(), b = rightData[ri].GetString();
        auto x = a, y = b;
        auto kind = data.kind;
        std::string status = InputStatus(x);
        if (status == "ok") status = InputStatus(y);
        if (status == "ok") {
            x = std::string(TrimUnicodeSpaces(x));
            y = std::string(TrimUnicodeSpaces(y));
            if (x.empty() || y.empty()) status = "missing";
        }
		if (status == "ok" && kind == "auto") {
			auto detect = [&](const std::string &text) {
				return text_types::DetectScalar(
				    text,
				    [&](const std::string &candidate) {
					    auto copy = text;
					    return Normalize(copy, candidate, data.region);
				    },
				    [](const std::string &country) {
					    return VATRegistry::Instance().IsValidCountry(StringUtil::Upper(country));
				    },
				    [](const std::string &currency) {
					    return CurrencyRegistry::GetInstance().CurrencyExists(currency);
				    });
			};
			auto left = detect(x), right = detect(y);
            if (left.kind == "phone" && left.valid && text_types::IsNationalPhoneShape(y))
                right = {"phone", Normalize(y, "phone", data.region), true};
            if (right.kind == "phone" && right.valid && text_types::IsNationalPhoneShape(x))
                left = {"phone", Normalize(x, "phone", data.region), true};

			if (left.kind.empty())
				left = DetectFuzzy(state, x);
			if (right.kind.empty())
				right = DetectFuzzy(state, y);
            auto isTextKind = [](const std::string &candidate) {
                return candidate == "person_name" || candidate == "company_name" ||
                       candidate == "material_text" || candidate == "free_text";
            };
			if (left.kind == right.kind && (!left.valid || !right.valid)) {
				status = "invalid";
				kind = left.kind;
            } else if (left.kind != right.kind && isTextKind(left.kind) && isTextKind(right.kind)) {
                if (left.kind == "free_text")
                    kind = right.kind;
                else if (right.kind == "free_text")
                    kind = left.kind;
                else
                    kind = "free_text";
            } else if (left.kind != right.kind) {
                status = "ambiguous";
                kind = "auto";
			} else
				kind = left.kind;
		}
		if (status == "ok" && kind == "address") {
			std::map<std::string, std::vector<std::string>> leftParts, rightParts;
			if (!AddressParts(state.GetContext(), x, leftParts) || !AddressParts(state.GetContext(), y, rightParts)) {
				result.SetValue(i, AddressUnavailable(a == b));
				continue;
			}
            // Parser availability remains required. Frozen strict evidence comes
            // from the original text, independently of parser label assignment.
            pending.push_back({i, x, y, kind, a == b, false,
                               ExplicitAddress(ReferenceFold(x)), ExplicitAddress(ReferenceFold(y))});
			continue;
		}
		if (status == "ok" &&
		    (kind == "free_text" || kind == "material_text" || (kind == "person_name" || kind == "company_name"))) {
            pending.push_back({i, x, y, kind, a == b,
                               data.kind == "auto" && kind == "free_text", {}, {}});
			continue;
		}
		if (status == "ok") {
			bool left = Normalize(x, kind, data.region), right = Normalize(y, kind, data.region);
			if (!left || !right)
				status = "invalid";
		}
		auto score = status != "ok" ? Value(LogicalTypeId::DOUBLE) : Value::DOUBLE(x == y);
		auto keys = ComponentKeys(kind);
		vector<Value> values(keys.size(), Value(LogicalTypeId::DOUBLE));
		values[0] = Value::DOUBLE(a == b);
		if (status == "ok") {
			values[1] = score;
			if (kind == "identifier")
				values[2] = Hamming(Host(state), x, y);
		}
		result.SetValue(
		    i, Value::STRUCT({{"score", score},
			                  {"kind", kind == "auto" ? Value(LogicalTypeId::VARCHAR) : Value(kind)},
			                  {"status", Value(status)},
			                  {"components", Value::MAP(LogicalTypeId::VARCHAR, LogicalTypeId::DOUBLE, keys, values)},
			                  {"evidence", Value::LIST(LogicalTypeId::VARCHAR,
			                                           status == "ambiguous"
		                                                   ? vector<Value> {Value("conflicting_structured_evidence")}
														   : vector<Value> {})},
			                  {"truncated_a", Value::BOOLEAN(false)},
			                  {"truncated_b", Value::BOOLEAN(false)}}));
	}
    if (!pending.empty()) {
        TextInterruptScope scope(&state.GetContext());
        auto providers=state.GetContext().registered_state->Get<RecordProviders>(PROVIDERS_STATE);
        const bool injected=providers && bool(providers->embedding);
        auto model = injected ? std::shared_ptr<text_embed::Embedder>() :
            text_embed::LoadEmbedder(state.GetContext(), "granite-embedding-278m-multilingual");
        // Every distinct text of the chunk is tokenized and embedded at most once. The keys
        // view the measures of `pending`, which no longer change once they are interned.
        struct EmbedText {
            std::string_view text;
            std::optional<std::vector<int64_t>> tokens;
            std::optional<std::vector<float>> vector;
            bool truncated = false, needed = false;
        };
        std::vector<EmbedText> texts;
        std::unordered_map<std::string_view, size_t> textIds;
        auto intern = [&](const std::string &text) {
            const auto entry = textIds.emplace(std::string_view(text), texts.size());
            if (!entry.second) return entry.first->second;
            EmbedText item;
            item.text = text;
            if (injected) {
                auto embedding = providers->embedding(text);
                item.vector = std::move(embedding.vector);
                item.truncated = embedding.truncated;
            } else if (auto cached = model->LookupCached(text, text_embed::Kind::Passage, data.truncate)) {
                item.vector = std::move(cached->vector);
                item.truncated = cached->truncated;
            } else {
                const auto &spec = model->Spec();
                item.tokens = text_embed::Tokenize(model->Tokenizer(), text, text_embed::Kind::Passage, true,
                                                   spec.vocabulary_rows, &item.truncated, spec.uses_prefix);
            }
            texts.push_back(std::move(item));
            return texts.size() - 1;
        };
        std::vector<bool> eligible, truncatedA, truncatedB;
        std::vector<std::pair<size_t, size_t>> rowTexts;
        for (auto &row : pending) {
            TextInterruptScope::Check();
            row.measureA = row.kind == "material_text" ? material_v3::Measures(ReferenceFold(row.a)) : row.a;
            row.measureB = row.kind == "material_text" ? material_v3::Measures(ReferenceFold(row.b)) : row.b;
            const auto idA = intern(row.measureA), idB = intern(row.measureB);
            rowTexts.emplace_back(idA, idB);
            const bool ta = texts[idA].truncated, tb = texts[idB].truncated;
            // Bound classic whole-string and token work independently of model truncation.
            constexpr size_t MAX_CLASSIC_WORK = 262144;
            auto unitsA = CodePointCount(row.a), unitsB = CodePointCount(row.b);
            bool withinBudget = !unitsB || unitsA <= MAX_CLASSIC_WORK / unitsB;
            bool ok = (data.truncate || withinBudget) && (data.truncate || (!ta && !tb)) &&
                ((row.kind != "person_name" && row.kind != "company_name" && row.kind != "address") ||
                 (CodePointCount(row.a) <= 512 && CodePointCount(row.b) <= 512));
            eligible.push_back(ok);
            truncatedA.push_back(ta); truncatedB.push_back(tb);
            if (ok) texts[idA].needed = texts[idB].needed = true;
        }
        // One chunk request lets the shared embedder schedule cache misses over
        // its worker pool, exactly as text_embed does.
        std::vector<size_t> misses;
        std::vector<std::optional<std::vector<int64_t>>> tokens;
        std::vector<std::optional<std::string>> keys;
        std::vector<bool> truncated;
        for (size_t id = 0; id < texts.size(); ++id) {
            auto &item = texts[id];
            if (!item.needed || item.vector) continue;
            misses.push_back(id);
            tokens.push_back(std::move(item.tokens));
            keys.emplace_back(std::string(item.text));
            truncated.push_back(item.truncated);
        }
        if (!misses.empty()) {
            auto vectors = model->EmbedTokens(tokens, keys, truncated, text_embed::Kind::Passage, true, data.truncate);
            for (size_t m = 0; m < misses.size(); ++m) texts[misses[m]].vector = std::move(vectors[m]);
        }
        for (size_t j = 0; j < pending.size(); ++j) {
            auto &row = pending[j];
            double dot = 0;
            if (eligible[j]) {
                const auto &left = *texts[rowTexts[j].first].vector, &right = *texts[rowTexts[j].second].vector;
                for (size_t k = 0; k < left.size(); ++k) dot += double(left[k]) * right[k];
                dot = std::max(-1.0, std::min(1.0, dot));
            }
            result.SetValue(row.row, FuzzyText(Host(state), row.a, row.b, data.truncate, row.equal,
                row.kind, row.left, row.right, row.unresolved, truncatedA[j], truncatedB[j], eligible[j], dot, row.measureA, row.measureB));
        }
    }

}

// Internal implementation primitive for materialized record detection plans.
// This executes validators only; it never loads embedding or postal assets.
void InputStatusFunction(DataChunk &args, ExpressionState &, Vector &result) {
    UnifiedVectorFormat format;
    args.data[0].ToUnifiedFormat(args.size(), format);
    auto values = UnifiedVectorFormat::GetData<string_t>(format);
    for (idx_t row = 0; row < args.size(); ++row) {
        auto index = format.sel->get_index(row);
        result.SetValue(row, format.validity.RowIsValid(index)
            ? Value(InputStatus(values[index].GetString())) : Value(LogicalTypeId::VARCHAR));
    }
}
void DetectForRecords(DataChunk &args,ExpressionState &state,Vector &result) {
 Value setting; duckdb_compat::TryGetContextSetting(state.GetContext(),"anofox_tab_phonenumber_default_region",setting);
 UnifiedVectorFormat format;
 args.data[0].ToUnifiedFormat(args.size(),format);
 auto values=UnifiedVectorFormat::GetData<string_t>(format);
 for(idx_t row=0;row<args.size();++row) {
  auto regionValue=args.data[1].GetValue(row);
  auto index=format.sel->get_index(row);
  if(!format.validity.RowIsValid(index)) { result.SetValue(row,Value(LogicalTypeId::VARCHAR)); continue; }
  auto text=values[index].GetString();
  auto inputStatus=InputStatus(text);
  auto header=args.data[2].GetValue(row).ToString();
  if(std::string(inputStatus)!="ok") { result.SetValue(row,Value("__ambiguous")); continue; }
  text=std::string(TrimUnicodeSpaces(text));
  if(text.empty()) { result.SetValue(row,Value(LogicalTypeId::VARCHAR)); continue; }
  auto region=phonenumber::NormalizeRegionCode(regionValue.IsNull()?setting.ToString():regionValue.ToString());
  if(!phonenumber::GetMetadataForRegion(region)) throw BinderException("text_match_records: unknown region");
  auto hint=text_types::HeaderHint(header);
  if(hint=="number" || hint=="identifier") {
   auto copy=text; result.SetValue(row,Value(Normalize(copy,hint,region)?hint:"__ambiguous")); continue;
  }
  auto detected=text_types::DetectScalar(text,[&](const std::string &kind) { auto copy=text; return Normalize(copy,kind,region); },
    [](const std::string &country){return VATRegistry::Instance().IsValidCountry(StringUtil::Upper(country));},
    [](const std::string &currency){return CurrencyRegistry::GetInstance().CurrencyExists(currency);});
  if(detected.kind.empty()) {
   detected=DetectFuzzy(state,text);
   if(!hint.empty() && !detected.structured) {
    if(hint=="person_name" || hint=="company_name") detected={hint,true,false};
    if(hint=="material_text") {
     static const duckdb_re2::RE2 word(R"(\p{L}+)"); duckdb_re2::StringPiece input(text); std::string capture;
     // Count alphabetic words rather than matching description substrings.
     static const duckdb_re2::RE2 captured(R"((\p{L}+))"); size_t words=0;
     while(duckdb_re2::RE2::FindAndConsume(&input,captured,&capture)) ++words;
     if(words>=2) detected={hint,true,false};
    }
   }
  }
  result.SetValue(row,Value(detected.valid?detected.kind:"__ambiguous"));
 }
}

void WarmUpHost(FormulaHost &host) {
    ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
    EnsureHostCall(host, "length", 1, LogicalTypeId::BIGINT);
    if (!HasDefaults(probe, 0)) EnsureHostCall(host, "strlen", 1, LogicalTypeId::BIGINT);
    EnsureHostCall(host, "hamming", 2, LogicalTypeId::BIGINT);
    EnsureHostCall(host, "jaro_winkler_similarity", 2, LogicalTypeId::DOUBLE);
    EnsureHostCall(host, "jaro_similarity", 2, LogicalTypeId::DOUBLE);
    EnsureHostCall(host, "levenshtein", 2, LogicalTypeId::BIGINT);
    EnsureHostCall(host, "damerau_levenshtein", 2, LogicalTypeId::BIGINT);
    EnsureHostCall(host, "lower", 1, LogicalTypeId::VARCHAR);
    EnsureHostCall(host, "nfc_normalize", 1, LogicalTypeId::VARCHAR);
}
bool IsBadInput(const PreparedRecordField &field) {
    return field.input_status == "invalid" || field.input_status == "too_long";
}
bool BothFilled(const PreparedRecordField &a, const PreparedRecordField &b) {
    return !a.is_null && !b.is_null && !a.text.empty() && !b.text.empty();
}
// Status of two non-NULL fields. Input guards precede empty/validator checks, with
// left-to-right precedence, so swapping the operands can change the result.
std::string PairStatus(const PreparedRecordField &a, const PreparedRecordField &b) {
    if (a.input_status != "ok") return a.input_status;
    if (b.input_status != "ok") return b.input_status;
    if (a.text.empty() || b.text.empty()) return "missing";
    return a.status != "ok" ? a.status : b.status;
}
bool IsFuzzyEligible(const PreparedRecordField &a, const PreparedRecordField &b, bool truncate,
                     const RecordEmbedding &left, const RecordEmbedding &right) {
    constexpr size_t MAX_CLASSIC_WORK = 262144;
    const auto &kind = a.kind;
    const auto na = CodePointCount(a.text), nb = CodePointCount(b.text);
    const bool budget = !nb || na <= MAX_CLASSIC_WORK / nb;
    return (truncate || budget) && (truncate || (!left.truncated && !right.truncated)) &&
        ((kind != "person_name" && kind != "company_name" && kind != "address") || (na <= 512 && nb <= 512));
}
double EmbeddingDot(const RecordEmbedding &left, const RecordEmbedding &right) {
    if (left.vector.size() != right.vector.size() || left.vector.empty())
        throw InternalException("text_dedupe_clusters: invalid embedding provider dimensions");
    double dot = 0;
    for (size_t i = 0; i < left.vector.size(); ++i) dot += double(left.vector[i]) * right.vector[i];
    return std::max(-1.,std::min(1.,dot));
}
// PROVIDER returns a RecordEmbedding by value or by const reference. Both bind to
// the references below, so a reference provider never copies a vector.
template <class PROVIDER>
Value ScoreField(FormulaHost &host, const PreparedRecordField &a, const PreparedRecordField &b, bool truncate,
                 const PROVIDER &provider) {
    const bool raw_equal = a.equality_digest.empty() && b.equality_digest.empty()
        ? a.original == b.original
        : !a.equality_digest.empty() && a.equality_digest == b.equality_digest;
    const bool bad_input = IsBadInput(a) || IsBadInput(b);
    if (a.kind.empty() && !bad_input) {
        return Value::STRUCT({{"score",Value(LogicalTypeId::DOUBLE)}, {"kind",Value(LogicalTypeId::VARCHAR)},
            {"status",Value(BothFilled(a,b) ? "ambiguous" : "missing")},
            {"components",Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,{}, {})},
            {"evidence",Value::LIST(LogicalTypeId::VARCHAR,{Value("unresolved_column_type")})},
            {"truncated_a",Value::BOOLEAN(false)}, {"truncated_b",Value::BOOLEAN(false)}});
    }
    if (a.is_null || b.is_null) return Value(ResultType());
    auto kind = a.kind;
    const auto status = PairStatus(a,b);
    if (status == "unavailable" && kind == "address") return AddressUnavailable(raw_equal);
    if (status == "ok" && a.fuzzy) {
        const RecordEmbedding &left = provider(a);
        const RecordEmbedding &right = provider(b);
        const bool eligible = IsFuzzyEligible(a,b,truncate,left,right);
        const double dot = eligible ? EmbeddingDot(left,right) : 0;
        return FuzzyText(host,a.text,b.text,truncate,raw_equal,kind,a.address,b.address,
                         false,left.truncated,right.truncated,eligible,dot,a.embedding_text,b.embedding_text);
    }
    // Malformed input has the records caller's identifier status-only schema.
    if (bad_input || kind == "kind") kind = "identifier";
    auto keys = ComponentKeys(kind);
    vector<Value> values(keys.size(),Value(LogicalTypeId::DOUBLE));
    values[0] = Value::DOUBLE(raw_equal);
    Value score(LogicalTypeId::DOUBLE);
    if (status == "ok") {
        score = Value::DOUBLE(a.normalized == b.normalized);
        values[1] = score;
        if (kind == "identifier") values[2] = Hamming(host,a.normalized,b.normalized);
    }
    return Value::STRUCT({{"score",score}, {"kind",Value(kind)},
        {"status",Value(status)}, {"components",Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,keys,values)},
        {"evidence",Value::LIST(LogicalTypeId::VARCHAR,vector<Value>{})},
        {"truncated_a",Value::BOOLEAN(false)}, {"truncated_b",Value::BOOLEAN(false)}});
}
// What the record aggregate needs from one compared field, free of DuckDB Values.
struct FieldOutcome {
    std::string status = "missing";
    std::optional<double> score;
    bool unresolved = false, soft_invalid = false, strict_conflict = false;
};
// Direction-independent facts about one compared field.
struct FieldPresence {
    bool present, kind_conflict;
    FieldPresence(const PreparedRecordField &a, const PreparedRecordField &b, bool categorical) {
        const bool bad = IsBadInput(a) || IsBadInput(b);
        present = !a.is_null && !b.is_null && (bad || (!a.text.empty() && !b.text.empty()));
        kind_conflict = categorical && present && !bad && a.categorical_value != b.categorical_value;
    }
};
// The one implementation of the record aggregate, fed serially in column ord order.
struct RecordTally {
    int64_t total = 0, filled = 0, usable = 0, invalid = 0, ambiguous = 0, unavailable = 0, too_long = 0;
    int64_t reported_invalid = 0, conflicts = 0;
    bool kind_invalid = false, kind_long = false, kind_conflict = false;
    double numerator = 0, denominator = 0;

    void Add(const FieldOutcome &field, const FieldPresence &presence, bool categorical, const std::string &kind) {
        if (categorical) {
            kind_invalid |= field.status == "invalid";
            kind_long |= field.status == "too_long";
            kind_conflict |= presence.kind_conflict;
            return;
        }
        ++total;
        const bool counts_filled = presence.present && !field.unresolved && !field.soft_invalid;
        filled += counts_filled;
        usable += field.status == "ok";
        invalid += counts_filled && field.status == "invalid";
        ambiguous += counts_filled && field.status == "ambiguous";
        unavailable += counts_filled && field.status == "unavailable";
        too_long += counts_filled && field.status == "too_long";
        reported_invalid += field.status == "invalid";
        const double weight = kind.empty() ? 0 : RecordWeight(kind);
        // Deliberately serial in column ord order, including each rounding.
        if (presence.present && field.score) numerator += *field.score * weight;
        if (presence.present && field.status == "ok") denominator += weight;
        conflicts += field.strict_conflict;
    }
    Orientation Finish() const {
        Orientation result;
        result.status = usable < 2 ? "insufficient" : kind_invalid ? "invalid" : kind_long ? "too_long" :
            kind_conflict ? "ok" : invalid ? "invalid" : ambiguous ? "ambiguous" : unavailable ? "unavailable" :
            too_long ? "too_long" : "ok";
        result.strict_conflicts = conflicts;
        result.kind_conflict = kind_conflict;
        if (result.status == "ok") result.score = kind_conflict ? 0 : numerator / denominator;
        return result;
    }
};
// The aggregate's view of a scored field STRUCT, whose children are `parts`.
FieldOutcome OutcomeOf(const vector<Value> &parts) {
    FieldOutcome field;
    if (!parts[0].IsNull()) field.score = parts[0].GetValue<double>();
    if (!parts[2].IsNull()) field.status = parts[2].GetValue<string>();
    if (!parts[1].IsNull() && field.status == "invalid") {
        const auto kind = parts[1].GetValue<string>();
        field.soft_invalid = kind == "phone" || kind == "vat";
    }
    if (!parts[4].IsNull())
        for (auto &value : ListValue::GetChildren(parts[4]))
            field.unresolved |= value == Value("unresolved_column_type");
    if (field.score && *field.score == 0 && !parts[3].IsNull()) {
        for (auto &entry : MapValue::GetChildren(parts[3])) {
            const auto &kv = StructValue::GetChildren(entry);
            const auto key = kv[0].GetValue<string>();
            field.strict_conflict |= key == "normalized_equal" ||
                ((key == "strict_conflict" || key == "attribute_conflict") && !kv[1].IsNull() && kv[1].GetValue<double>() == 1);
        }
    }
    return field;
}
void CheckRecordPlan(const vector<PreparedRecordField> &a, const vector<PreparedRecordField> &b,
                     const vector<RecordFieldPlan> &plan) {
    if (a.size() != b.size() || a.size() != plan.size())
        throw InternalException("text_dedupe_clusters: inconsistent record field plan");
}
template <class FIELD_SCORER>
PreparedRecordScore ScoreRecordWith(const vector<PreparedRecordField> &a, const vector<PreparedRecordField> &b,
                                    const vector<RecordFieldPlan> &plan, FIELD_SCORER score_field) {
    CheckRecordPlan(a,b,plan);
    RecordTally tally;
    vector<Value> diagnostics;
    for (idx_t i = 0; i < plan.size(); ++i) {
        const Value value = score_field(a[i],b[i]);
        vector<Value> parts;
        if (value.IsNull()) {
            const auto result_type = ResultType();
            for (const auto &child : StructType::GetChildTypes(result_type)) parts.emplace_back(child.second);
        } else parts = StructValue::GetChildren(value);
        const auto field = OutcomeOf(parts);
        const FieldPresence presence(a[i],b[i],plan[i].categorical);
        tally.Add(field,presence,plan[i].categorical,a[i].kind);
        vector<Value> evidence;
        if (presence.kind_conflict) evidence.emplace_back("kind_conflict");
        else {
            if (!parts[4].IsNull()) evidence = ListValue::GetChildren(parts[4]);
            if (plan[i].lost_zeros) evidence.emplace_back("numeric_storage_lost_leading_zeros");
        }
        diagnostics.push_back(Value::STRUCT({{"column_name",Value(plan[i].column)}, {"right_column",Value(plan[i].column)},
            {"score",plan[i].categorical ? Value(LogicalTypeId::DOUBLE) : parts[0]}, {"status",Value(field.status)},
            {"components",plan[i].categorical || parts[3].IsNull() ? Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,{}, {}) : parts[3]},
            {"evidence",Value::LIST(LogicalTypeId::VARCHAR,evidence)},
            {"truncated_a",parts[5].IsNull() ? Value::BOOLEAN(false) : parts[5]},
            {"truncated_b",parts[6].IsNull() ? Value::BOOLEAN(false) : parts[6]}}));
    }
    PreparedRecordScore result;
    result.orientation = tally.Finish();
    const auto &orientation = result.orientation;
    result.values = {orientation.score ? Value::DOUBLE(*orientation.score) : Value(LogicalTypeId::DOUBLE),
        Value(orientation.status),Value::DOUBLE(tally.total ? double(tally.usable) / tally.total : 0),
        Value::BIGINT(tally.usable),Value::BIGINT(tally.total),Value::BIGINT(tally.total-tally.filled),
        Value::BIGINT(tally.reported_invalid),Value::BIGINT(tally.ambiguous),Value::BIGINT(tally.unavailable),
        Value::BIGINT(tally.too_long),Value::BIGINT(tally.conflicts),Value::LIST(diagnostics)};
    return result;
}
// Outcome of a field that needs no score: the statuses ScoreField would report.
FieldOutcome StatusOutcome(const PreparedRecordField &a, const PreparedRecordField &b) {
    FieldOutcome field;
    const bool bad_input = IsBadInput(a) || IsBadInput(b);
    if (a.kind.empty() && !bad_input) {
        field.unresolved = true;
        if (BothFilled(a,b)) field.status = "ambiguous";
    } else if (!a.is_null && !b.is_null) {
        field.status = PairStatus(a,b);
        field.soft_invalid = !bad_input && field.status == "invalid" && (a.kind == "phone" || a.kind == "vat");
    }
    return field;
}
// Scores a field with status "ok" for a->b and b->a, sharing all symmetric work.
void ScoreBothDirections(FormulaHost &host, const PreparedRecordField &a, const PreparedRecordField &b, bool truncate,
                         const RecordEmbeddingRefProvider &provider, FieldOutcome &forward, FieldOutcome &reverse) {
    if (!a.fuzzy) {
        const bool equal = a.normalized == b.normalized;
        forward.score = reverse.score = equal ? 1. : 0.;
        forward.strict_conflict = reverse.strict_conflict = !equal;
        return;
    }
    const RecordEmbedding &left = provider(a);
    const RecordEmbedding &right = provider(b);
    if (!IsFuzzyEligible(a,b,truncate,left,right)) {
        forward.status = reverse.status = "too_long";
        return;
    }
    const auto pair = PrepareFuzzyPair(a.kind,a.text,b.text,a.embedding_text,b.embedding_text,a.address,b.address,
                                       truncate,EmbeddingDot(left,right),false);
    // Whole-string similarity enters the score of material text only; for the
    // other kinds it is a diagnostic.
    const bool whole = a.kind == "material_text" && pair.conflicts.empty();
    const auto similarities = JaroWinkler(host,pair,whole,true);
    forward.score = ScoreFuzzyDirection(a.kind,pair,similarities,false).score;
    reverse.score = ScoreFuzzyDirection(a.kind,pair,similarities,true).score;
    forward.strict_conflict = reverse.strict_conflict = !pair.conflicts.empty();
}

} // namespace
void SetRecordFormulaProviders(ClientContext &context,
        std::function<RecordEmbedding(const std::string &)> embedding,std::optional<bool> address_available) {
    auto state=context.registered_state->GetOrCreate<RecordProviders>(PROVIDERS_STATE);
    state->embedding=std::move(embedding); state->address_available=address_available;
}
RecordRetrievalInput PrepareRecordRetrieval(const vector<PreparedRecordField> &fields) {
    RecordRetrievalInput result;
    for (const auto &field : fields) {
        if (field.kind != "person_name" && field.kind != "company_name" && field.kind != "address" &&
            field.kind != "material_text" && field.kind != "free_text") continue;
        if (field.is_null) continue;
        if (field.input_status == "invalid") { ++result.invalid_parts; continue; }
        if (field.input_status == "too_long") { ++result.too_long_parts; continue; }
        if (field.text.empty()) continue;
        if (!result.text.empty()) result.text += " | ";
        result.text += field.original;
    }
    return result;
}
struct RecordFormulaEvaluator::Impl {
    FormulaHost host;
    explicit Impl(ClientContext &context) : host(context) {}
};
RecordFormulaEvaluator::RecordFormulaEvaluator(ClientContext &context) : impl(new Impl(context)) {}
RecordFormulaEvaluator::~RecordFormulaEvaluator() = default;
void RecordFormulaEvaluator::WarmUp() {
    WarmUpHost(impl->host);
}
PreparedRecordField RecordFormulaEvaluator::Prepare(const Value &value, const std::string &kind,
                                                    const std::string &region) {
    return PrepareText(value.IsNull() ? std::optional<std::string>() : value.GetValue<string>(),kind,region);
}
PreparedRecordField RecordFormulaEvaluator::PrepareText(const std::optional<std::string> &value,
                                                       const std::string &kind, const std::string &region) {
    return PrepareView(value ? std::optional<std::string_view>(*value) : std::nullopt,kind,region);
}
PreparedRecordField RecordFormulaEvaluator::PrepareView(const std::optional<std::string_view> &value,
                                                       const std::string &kind, const std::string &region) {
    PreparedRecordField field;
    field.kind = kind;
    field.is_null = !value.has_value();
    if (field.is_null) { field.input_status = field.status = "missing"; return field; }
    field.input_status = field.status = InputStatus(*value);
    if (field.status != "ok") {
        unsigned char digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char *>(value->data()),value->size(),digest);
        field.equality_digest=std::to_string(value->size())+":"+
            std::string(reinterpret_cast<const char *>(digest),SHA256_DIGEST_LENGTH);
        return field;
    }
    field.original = *value;
    field.text = std::string(TrimUnicodeSpaces(field.original));
    if (field.text.empty()) { field.status = "missing"; return field; }
    if (kind.empty()) { field.status = "ambiguous"; return field; }
    field.fuzzy = kind == "person_name" || kind == "company_name" || kind == "address" ||
                  kind == "material_text" || kind == "free_text";
    field.normalized = field.text;
    if (kind == "kind") field.categorical_value = HostValue(impl->host,"nfc_normalize",{Value(field.text)},LogicalTypeId::VARCHAR).GetValue<string>();
    if (!field.fuzzy) {
        if (!Normalize(field.normalized, kind == "kind" ? "identifier" : kind, region)) field.status = "invalid";
    } else {
        field.embedding_text = kind == "material_text" ? material_v3::Measures(ReferenceFold(field.text)) : field.text;
        if (kind == "address") {
            std::map<std::string,std::vector<std::string>> parts;
            if (!AddressParts(impl->host.context, field.text, parts)) field.status = "unavailable";
            else field.address = ExplicitAddress(ReferenceFold(field.text));
        }
    }
    return field;
}
Value RecordFormulaEvaluator::Score(const PreparedRecordField &a, const PreparedRecordField &b,
                                    bool truncate, const RecordEmbeddingProvider &provider) {
    return ScoreField(impl->host,a,b,truncate,provider);
}

PreparedRecordScore RecordFormulaEvaluator::ScoreRecord(const vector<PreparedRecordField> &a,
        const vector<PreparedRecordField> &b, const vector<RecordFieldPlan> &plan, bool truncate,
        const RecordEmbeddingProvider &provider,
        const std::function<Value(const PreparedRecordField &,const PreparedRecordField &)> &field_scorer) {
    return ScoreRecordWith(a,b,plan,[&](const PreparedRecordField &x,const PreparedRecordField &y) {
        return field_scorer ? field_scorer(x,y) : ScoreField(impl->host,x,y,truncate,provider);
    });
}

struct RecordPairEvaluator::Impl {
    FormulaHost host;
    explicit Impl(ClientContext &context) : host(context) {}
};
RecordPairEvaluator::RecordPairEvaluator(ClientContext &context) : impl(new Impl(context)) {}
RecordPairEvaluator::~RecordPairEvaluator() = default;
void RecordPairEvaluator::WarmUp() {
    WarmUpHost(impl->host);
}
RecordPairEvaluation RecordPairEvaluator::ScorePairRecords(const vector<PreparedRecordField> &a,
        const vector<PreparedRecordField> &b, const vector<RecordFieldPlan> &plan, bool truncate,
        const RecordEmbeddingRefProvider &provider, bool build_diagnostics) {
    CheckRecordPlan(a,b,plan);
    TextInterruptScope scope(&impl->host.GetContext());
    RecordTally forward, reverse;
    for (idx_t i = 0; i < plan.size(); ++i) {
        const auto &x = a[i], &y = b[i];
        if (x.kind != y.kind)
            throw InternalException("text_dedupe_clusters: compared fields have different kinds");
        const bool categorical = plan[i].categorical;
        const FieldPresence presence(x,y,categorical);
        auto forward_field = StatusOutcome(x,y), reverse_field = StatusOutcome(y,x);
        // "ok" needs both operands to be ok, so the directions always agree on it.
        if (!categorical && forward_field.status == "ok")
            ScoreBothDirections(impl->host,x,y,truncate,provider,forward_field,reverse_field);
        forward.Add(forward_field,presence,categorical,x.kind);
        reverse.Add(reverse_field,presence,categorical,x.kind);
    }
    RecordPairEvaluation result;
    result.forward = forward.Finish();
    result.reverse = reverse.Finish();
    if (build_diagnostics) {
        const bool swapped = dedupe::PrefersReverse(result.forward,result.reverse);
        result.chosen_values = ScoreRecordWith(swapped ? b : a,swapped ? a : b,plan,
            [&](const PreparedRecordField &x,const PreparedRecordField &y) {
                return ScoreField(impl->host,x,y,truncate,provider);
            }).values;
    }
    return result;
}

void RegisterMatchFunctions(ExtensionLoader &loader) {
 ScalarFunction inputStatus("__anofox_text_match_input_status", {LogicalTypeId::VARCHAR},
                            LogicalTypeId::VARCHAR, InputStatusFunction);
 duckdb_compat::SetFallible(inputStatus);
 duckdb_compat::NameArguments(inputStatus, {"value"});
 SetNulls(inputStatus, 0);
 FunctionDescription inputDescription;
 inputDescription.parameter_names = {"value"};
 CreateScalarFunctionInfo inputInfo(inputStatus);
 inputInfo.descriptions = {std::move(inputDescription)};
 loader.RegisterFunction(inputInfo);

 ScalarFunction detect("__anofox_text_match_detect",{LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR},LogicalTypeId::VARCHAR,DetectForRecords);
 duckdb_compat::SetFallible(detect);
 duckdb_compat::NameArguments(detect, {"value", "region", "header"});
 SetNulls(detect,0);
 FunctionDescription detectorDescription;
 detectorDescription.parameter_names = {"value", "region", "header"};
 CreateScalarFunctionInfo detectorInfo(detect);
 detectorInfo.descriptions = {std::move(detectorDescription)};
 loader.RegisterFunction(detectorInfo);
	ScalarFunctionSet functions("anofox_tab_text_match_score");
	for (size_t arity = 2; arity <= 5; ++arity) {
		ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
		bool native = HasDefaults(probe, 0);
		if (native && arity < 5)
			continue;
		vector<LogicalType> types(arity, LogicalTypeId::VARCHAR);
		if (!native)
			for (size_t i = 2; i < arity; ++i)
				types[i] = LogicalTypeId::ANY;
		if (native)
			types[4] = LogicalTypeId::BOOLEAN;
		ScalarFunction fn("anofox_tab_text_match_score", types, ResultType(), Execute);
		SetBind(fn, 0);
		SetResolveTypes(fn, 0);
		SetNulls(fn, 0);
		duckdb_compat::NameArguments(fn, {"a", "b", "kind", "region", "truncate"});
		if (arity == 5)
			Defaults(fn, 0);
		functions.AddFunction(fn);
	}
	FunctionDescription description;
    description.parameter_names = {"a", "b", "kind", "region", "truncate"};
    description.description = "Typed scalar comparison with validation, frozen fuzzy scores and per-field abstention.";
    RegisterScalarFunctionSetWithAlias(loader, functions, "text_match_score", {std::move(description)});
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
