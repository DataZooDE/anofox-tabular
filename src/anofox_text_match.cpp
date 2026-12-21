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
	static const std::regex grammar(R"([+-]?[0-9]+(\.[0-9]+)?)");
	if (!std::regex_match(s, grammar))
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
		static const std::regex uuid("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}");
		if (std::regex_match(s, uuid))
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
		static const std::regex iso(R"([0-9]{4}-[0-9]{2}-[0-9]{2})");
		if (!std::regex_match(s, iso))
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
Value FuzzyText(FormulaHost &state, const std::string &a, const std::string &b, bool truncate, bool rawEqual,
                const std::string &kind, const Attributes &addressA, const Attributes &addressB,
                bool unresolved, bool ta, bool tb, bool eligible, double dot,
                const std::string &measureA, const std::string &measureB) {
    TextInterruptScope scope(&state.GetContext());
    auto hostLength = [&](const std::string &text) { return HostUnits(state, text); };
    auto status = eligible ? "ok" : "too_long";
	vector<Value> evidence;
	Value addressParts(LogicalTypeId::DOUBLE), addressCoverage(LogicalTypeId::DOUBLE);
	Value companyCore(LogicalTypeId::DOUBLE), companyLegal(LogicalTypeId::DOUBLE), companyInitialism(LogicalTypeId::DOUBLE), companyUnmatched(LogicalTypeId::DOUBLE), companyPenalty(LogicalTypeId::DOUBLE);
	Value codeConflict(LogicalTypeId::DOUBLE), codePenalty(LogicalTypeId::DOUBLE);
	Value numeric(LogicalTypeId::DOUBLE), present(LogicalTypeId::DOUBLE), conflict(LogicalTypeId::DOUBLE);
	Value me(LogicalTypeId::DOUBLE), jaro(LogicalTypeId::DOUBLE), lev(LogicalTypeId::DOUBLE),
	    dam(LogicalTypeId::DOUBLE), ds(LogicalTypeId::DOUBLE);
	Value score(LogicalTypeId::DOUBLE), cosine(LogicalTypeId::DOUBLE), jw(LogicalTypeId::DOUBLE),
	    jaccard(LogicalTypeId::DOUBLE);
	if (std::string(status) == "ok") {

		auto lexical = [&](const std::string &input) {
			auto lower = ReferenceFold(input);
			duckdb_re2::RE2::GlobalReplace(&lower, duckdb_re2::RE2("[ \t\r\n\v\f]+"), " ");
			return lower;
		};
		auto x = lexical(a), y = lexical(b);
		if ((kind == "person_name" || kind == "address") && x == y) {
			dot = 1.0;
		}
		cosine = Value::DOUBLE(dot);
		score = Value::DOUBLE(FuzzyScore(kind, dot, 0, 0));
		if (kind == "material_text") {
			auto aa = MaterialAttributes(x), bb = MaterialAttributes(y);
			for (auto &reason : MaterialConflicts(aa, bb))
				evidence.emplace_back(reason);
			conflict = Value::DOUBLE(!evidence.empty());
			auto na = text_numbers::Tokens(x), nb = text_numbers::Tokens(y);
			for (auto &attribute : aa)
				for (auto &v : attribute.second)
					na.insert(attribute.first + ":" + v);
			for (auto &attribute : bb)
				for (auto &v : attribute.second)
					nb.insert(attribute.first + ":" + v);
			numeric = Value::DOUBLE(text_numbers::Jaccard(na, nb));
			present = Value::DOUBLE(!na.empty() || !nb.empty());
			x = measureA;
			y = measureB;
		}
		if ((kind == "person_name" || kind == "company_name" || kind == "material_text")) {
			auto name = [&](const std::string &text) {
				auto clean = text;
                if (kind == "company_name") duckdb_re2::RE2::GlobalReplace(&clean, duckdb_re2::RE2("&"), " & ");
				static const duckdb_re2::RE2 punctuation("[^\\p{L}\\p{N}_]+");
				static const duckdb_re2::RE2 companyPunctuation("[^\\p{L}\\p{N}_&]+");
				duckdb_re2::RE2::GlobalReplace(&clean, kind == "company_name" ? companyPunctuation : punctuation, " ");
				StringUtil::Trim(clean);
				return clean;
			};
			x = name(x);
			y = name(y);
			if (kind == "company_name") {
				auto canonical = [](const std::string &text) {
					auto split = StringUtil::Split(text, ' ');
					auto tokens = ExpandLegal(std::vector<std::string>(split.begin(), split.end()));
					std::string out;
					for (auto &token : tokens) {
						if (!out.empty())
							out += ' ';
						out += token;
					}
					return out;
				};
				x = canonical(x);
				y = canonical(y);
			}
		}
		if (kind == "material_text" || (CodePointCount(x) <= 512 && CodePointCount(y) <= 512))
			jw = HostValue(state, "jaro_winkler_similarity", {Value(x), Value(y)}, LogicalTypeId::DOUBLE);
		if ((kind == "person_name" || kind == "company_name" || kind == "material_text")) {
			auto leftTokens = StringUtil::Split(truncate ? ClassicWindow(x) : x, ' ');
			auto rightTokens = StringUtil::Split(truncate ? ClassicWindow(y) : y, ' ');
            std::set<std::string> legalLeft, legalRight;
            if (kind == "company_name") {
                auto extract = [](vector<string> &tokens, std::set<std::string> &forms) {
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
                };
                extract(leftTokens, legalLeft); extract(rightTokens, legalRight);
            }
            // Resolve each distinct token pair once, retaining original-order
            // summation so duplicates preserve the exact naive ME result.
            std::set<std::string> uniqueLeft(leftTokens.begin(), leftTokens.end());
            std::set<std::string> uniqueRight(rightTokens.begin(), rightTokens.end());
            std::map<std::string, double> leftBest, rightBest;
            for (const auto &left : uniqueLeft) {
                TextInterruptScope::Check();
                for (const auto &right : uniqueRight) {
                    auto similarity = HostValue(state, "jaro_winkler_similarity", {Value(left), Value(right)}, LogicalTypeId::DOUBLE).GetValue<double>();
                    leftBest[left] = std::max(leftBest[left], similarity);
                    rightBest[right] = std::max(rightBest[right], similarity);
                }
            }
            double leftSum = 0, rightSum = 0;
            for (const auto &token : leftTokens) leftSum += leftBest[token];
            for (const auto &token : rightTokens) rightSum += rightBest[token];

			double tokenScore =
			    leftTokens.empty() || rightTokens.empty() ? 0 : (leftSum / leftTokens.size() + rightSum / rightTokens.size()) / 2;
			me = Value::DOUBLE(tokenScore);
			score = Value::DOUBLE(FuzzyScore(kind, dot, jw.IsNull() ? 0 : jw.GetValue<double>(), tokenScore));
            if (kind == "company_name") {
                auto acronym = [](const vector<string> &a, const vector<string> &b) {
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
                };
                bool initialism = acronym(leftTokens, rightTokens) || acronym(rightTokens, leftTokens);
                size_t unmatched = 0, intersection = 0;
                for (auto &t : leftTokens) unmatched += !CompanyGenericTokens().count(t) && leftBest[t] < .9;
                for (auto &t : rightTokens) unmatched += !CompanyGenericTokens().count(t) && rightBest[t] < .9;
                if (initialism) unmatched = 0;
                for (auto &t : legalLeft) intersection += legalRight.count(t);
                double legal = legalLeft.empty() || legalRight.empty() ? .5 : double(intersection) / (legalLeft.size()+legalRight.size()-intersection);
                double core = std::max(tokenScore, double(initialism));
                double penalty = std::min(.6, .1 * unmatched);
                companyCore = Value::DOUBLE(core); companyLegal = Value::DOUBLE(legal);
                companyInitialism = Value::DOUBLE(initialism); companyUnmatched = Value::DOUBLE(unmatched);
                companyPenalty = Value::DOUBLE(penalty);
                score = Value::DOUBLE(std::max(0., std::min(1., .10*std::max(0., std::min(1., dot)) + .85*core + .05*legal - penalty)));
                if (!legalLeft.empty() && !legalRight.empty() && legalLeft != legalRight) evidence.emplace_back("legal_conflict");
                if (unmatched) evidence.emplace_back("unmatched_distinctive_token");
            }
			if (kind != "material_text") {
				jaro = HostValue(state, "jaro_similarity", {Value(x), Value(y)}, LogicalTypeId::DOUBLE);
				lev = Value::DOUBLE(HostInteger(state, "levenshtein", {Value(x), Value(y)}).GetValue<int64_t>());
				dam =
				    Value::DOUBLE(HostInteger(state, "damerau_levenshtein", {Value(x), Value(y)}).GetValue<int64_t>());
				auto length = std::max(hostLength(x), hostLength(y));
				ds = Value::DOUBLE(length ? 1 - dam.GetValue<double>() / length : 1);
			}
		}
		if (kind == "address") {
			size_t jointly = 0, equal = 0, total = 0;
			std::set<std::string> attributes;
			for (auto &entry : addressA)
				attributes.insert(entry.first);
			for (auto &entry : addressB)
				attributes.insert(entry.first);
			for (auto &key : attributes) {
                if (key == "_street" || ((key == "unit" || key == "level") && !CorroboratedUnit(addressA, addressB)))
                    continue;
				++total;
				auto left = addressA.find(key), right = addressB.find(key);
				if (left == addressA.end() || right == addressB.end() || left->second.size() != 1 ||
				    right->second.size() != 1)
					continue;
				++jointly;
				if (left->second == right->second)
					++equal;
				else
					evidence.emplace_back("address_conflict:" + key);
			}
			addressParts = jointly ? Value::DOUBLE(double(equal) / jointly) : Value(LogicalTypeId::DOUBLE);
			addressCoverage = Value::DOUBLE(total ? double(jointly) / total : 0);
			conflict = Value::DOUBLE(!evidence.empty());
		}
		if ((kind == "material_text" || kind == "address") && !evidence.empty())
			score = Value::DOUBLE(0);
		if (kind == "material_text") {
            bool different = material_v3::CodeConflict(a,b);
            codeConflict=Value::DOUBLE(different);codePenalty=Value::DOUBLE(different?.1:0.);
            score=Value::DOUBLE(std::max(0.,score.GetValue<double>()-(different?.1:0.)));
            if(different)evidence.emplace_back("material_code_conflict");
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
	                      {"status", Value(status)},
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
            auto nationalPhone = [](const std::string &v) {
                static const std::regex shape("0[0-9 /()-]*");
                auto digits = std::count_if(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; });
                return digits >= 7 && digits <= 15 && std::regex_match(v, shape);
            };
            if (left.kind == "phone" && left.valid && nationalPhone(y))
                right = {"phone", Normalize(y, "phone", data.region), true};
            if (right.kind == "phone" && right.valid && nationalPhone(x))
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
        std::vector<std::optional<std::string>> texts;
        std::vector<bool> eligible, truncatedA, truncatedB;
        for (auto &row : pending) {
            bool ta = false, tb = false;
            row.measureA = row.kind == "material_text" ? material_v3::Measures(ReferenceFold(row.a)) : row.a;
            const auto &embedA = row.measureA;
            row.measureB = row.kind == "material_text" ? material_v3::Measures(ReferenceFold(row.b)) : row.b;
            const auto &embedB = row.measureB;
            if (injected) {
                ta=providers->embedding(embedA).truncated;
                tb=providers->embedding(embedB).truncated;
            } else {
                const auto &spec=model->Spec();
                text_embed::Tokenize(model->Tokenizer(), embedA, text_embed::Kind::Passage, true,
                                     spec.vocabulary_rows, &ta, spec.uses_prefix);
                text_embed::Tokenize(model->Tokenizer(), embedB, text_embed::Kind::Passage, true,
                                     spec.vocabulary_rows, &tb, spec.uses_prefix);
            }
            // Bound classic whole-string and token work independently of model truncation.
            constexpr size_t MAX_CLASSIC_WORK = 262144;
            auto unitsA = CodePointCount(row.a), unitsB = CodePointCount(row.b);
            bool withinBudget = !unitsB || unitsA <= MAX_CLASSIC_WORK / unitsB;
            bool ok = (data.truncate || withinBudget) && (data.truncate || (!ta && !tb)) &&
                ((row.kind != "person_name" && row.kind != "company_name" && row.kind != "address") ||
                 (CodePointCount(row.a) <= 512 && CodePointCount(row.b) <= 512));
            eligible.push_back(ok);
            truncatedA.push_back(ta); truncatedB.push_back(tb);
            if (ok) {
                texts.emplace_back(embedA);
                texts.emplace_back(embedB);
            }
        }
        // One chunk request lets the shared embedder schedule cache misses over
        // its worker pool, exactly as text_embed does.
        std::vector<std::optional<std::vector<float>>> vectors;
        if (injected) {
            for (const auto &text : texts) vectors.emplace_back(providers->embedding(*text).vector);
        } else vectors=model->Embed(texts,text_embed::Kind::Passage,true,data.truncate);
        size_t offset = 0;
        for (size_t j = 0; j < pending.size(); ++j) {
            auto &row = pending[j];
            double dot = 0;
            if (eligible[j]) {
                for (size_t k = 0; k < vectors[offset]->size(); ++k)
                    dot += double((*vectors[offset])[k]) * (*vectors[offset + 1])[k];
                dot = std::max(-1.0, std::min(1.0, dot));
                offset += 2;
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
    ScalarFunction probe("probe", {}, LogicalTypeId::BOOLEAN, nullptr);
    EnsureHostCall(impl->host, "length", 1, LogicalTypeId::BIGINT);
    if (!HasDefaults(probe, 0)) EnsureHostCall(impl->host, "strlen", 1, LogicalTypeId::BIGINT);
    EnsureHostCall(impl->host, "hamming", 2, LogicalTypeId::BIGINT);
    EnsureHostCall(impl->host, "jaro_winkler_similarity", 2, LogicalTypeId::DOUBLE);
    EnsureHostCall(impl->host, "jaro_similarity", 2, LogicalTypeId::DOUBLE);
    EnsureHostCall(impl->host, "levenshtein", 2, LogicalTypeId::BIGINT);
    EnsureHostCall(impl->host, "damerau_levenshtein", 2, LogicalTypeId::BIGINT);
    EnsureHostCall(impl->host, "lower", 1, LogicalTypeId::VARCHAR);
    EnsureHostCall(impl->host, "nfc_normalize", 1, LogicalTypeId::VARCHAR);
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
    const bool raw_equal = a.equality_digest.empty() && b.equality_digest.empty()
        ? a.original == b.original
        : !a.equality_digest.empty() && a.equality_digest == b.equality_digest;
    const bool bad_input = a.input_status == "invalid" || a.input_status == "too_long" ||
                           b.input_status == "invalid" || b.input_status == "too_long";
    if (a.kind.empty() && !bad_input) {
        bool filled = !a.is_null && !b.is_null && !a.text.empty() && !b.text.empty();
        return Value::STRUCT({{"score",Value(LogicalTypeId::DOUBLE)}, {"kind",Value(LogicalTypeId::VARCHAR)},
            {"status",Value(filled ? "ambiguous" : "missing")},
            {"components",Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,{}, {})},
            {"evidence",Value::LIST(LogicalTypeId::VARCHAR,{Value("unresolved_column_type")})},
            {"truncated_a",Value::BOOLEAN(false)}, {"truncated_b",Value::BOOLEAN(false)}});
    }
    if (a.is_null || b.is_null) return Value(ResultType());
    auto kind = a.kind;
    // Input guards precede empty/validator checks, with left-to-right precedence.
    std::string status = a.input_status != "ok" ? a.input_status : b.input_status;
    if (status == "ok") {
        if (a.text.empty() || b.text.empty()) status = "missing";
        else if (a.status != "ok") status = a.status;
        else if (b.status != "ok") status = b.status;
    }
    if (status == "unavailable" && kind == "address") return AddressUnavailable(raw_equal);
    if (status == "ok" && a.fuzzy) {
        auto left = provider(a), right = provider(b);
        constexpr size_t MAX_CLASSIC_WORK = 262144;
        const auto na = CodePointCount(a.text), nb = CodePointCount(b.text);
        bool budget = !nb || na <= MAX_CLASSIC_WORK / nb;
        bool eligible = (truncate || budget) && (truncate || (!left.truncated && !right.truncated)) &&
            ((kind != "person_name" && kind != "company_name" && kind != "address") || (na <= 512 && nb <= 512));
        double dot = 0;
        if (eligible) {
            if (left.vector.size() != right.vector.size() || left.vector.empty())
                throw InternalException("text_dedupe_clusters: invalid embedding provider dimensions");
            for (size_t i = 0; i < left.vector.size(); ++i) dot += double(left.vector[i]) * right.vector[i];
            dot = std::max(-1.,std::min(1.,dot));
        }
        return FuzzyText(impl->host,a.text,b.text,truncate,raw_equal,kind,a.address,b.address,
                         false,left.truncated,right.truncated,eligible,dot,a.embedding_text,b.embedding_text);
    }
    // Malformed input has the records caller's identifier status-only schema.
    if (a.input_status == "invalid" || a.input_status == "too_long" ||
        b.input_status == "invalid" || b.input_status == "too_long") kind = "identifier";
    if (kind == "kind") kind = "identifier";
    auto keys = ComponentKeys(kind);
    vector<Value> values(keys.size(),Value(LogicalTypeId::DOUBLE));
    values[0] = Value::DOUBLE(raw_equal);
    Value score(LogicalTypeId::DOUBLE);
    if (status == "ok") {
        score = Value::DOUBLE(a.normalized == b.normalized);
        values[1] = score;
        if (kind == "identifier") values[2] = Hamming(impl->host,a.normalized,b.normalized);
    }
    return Value::STRUCT({{"score",score}, {"kind",kind.empty() ? Value(LogicalTypeId::VARCHAR) : Value(kind)},
        {"status",Value(status)}, {"components",Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,keys,values)},
        {"evidence",Value::LIST(LogicalTypeId::VARCHAR,kind.empty() ? vector<Value>{Value("unresolved_column_type")} : vector<Value>{})},
        {"truncated_a",Value::BOOLEAN(false)}, {"truncated_b",Value::BOOLEAN(false)}});
}

PreparedRecordScore RecordFormulaEvaluator::ScoreRecord(const vector<PreparedRecordField> &a,
        const vector<PreparedRecordField> &b, const vector<RecordFieldPlan> &plan, bool truncate,
        const RecordEmbeddingProvider &provider,
        const std::function<Value(const PreparedRecordField &,const PreparedRecordField &)> &field_scorer) {
    if (a.size() != b.size() || a.size() != plan.size())
        throw InternalException("text_dedupe_clusters: inconsistent record field plan");
    int64_t total = 0, filled = 0, usable = 0, invalid = 0, ambiguous = 0, unavailable = 0, too_long = 0;
    int64_t reported_invalid = 0, conflicts = 0;
    bool kind_invalid = false, kind_long = false, kind_conflict = false;
    double numerator = 0, denominator = 0;
    vector<Value> diagnostics;
    auto contains = [](const Value &list, const string &word) {
        if (list.IsNull()) return false;
        for (auto &value : ListValue::GetChildren(list)) if (value == Value(word)) return true;
        return false;
    };
    for (idx_t i = 0; i < plan.size(); ++i) {
        auto value = field_scorer ? field_scorer(a[i],b[i]) : Score(a[i],b[i],truncate,provider);
        vector<Value> parts;
        if (value.IsNull()) {
            const auto result_type = ResultType();
            for (const auto &child : StructType::GetChildTypes(result_type)) parts.emplace_back(child.second);
        } else parts = StructValue::GetChildren(value);
        const auto status = value.IsNull() || parts[2].IsNull() ? "missing" : parts[2].GetValue<string>();
        bool bad = a[i].input_status == "invalid" || a[i].input_status == "too_long" ||
                   b[i].input_status == "invalid" || b[i].input_status == "too_long";
        bool present = !a[i].is_null && !b[i].is_null && (bad || (!a[i].text.empty() && !b[i].text.empty()));
        bool kc = plan[i].categorical && present && !bad && a[i].categorical_value != b[i].categorical_value;
        if (plan[i].categorical) {
            kind_invalid |= status == "invalid";
            kind_long |= status == "too_long";
            kind_conflict |= kc;
        } else {
            ++total;
            const bool soft_invalid = !parts[1].IsNull() && status == "invalid" &&
                                      (parts[1].GetValue<string>() == "phone" || parts[1].GetValue<string>() == "vat");
            bool counts_filled = present && !contains(parts[4],"unresolved_column_type") && !soft_invalid;
            filled += counts_filled;
            usable += status == "ok";
            invalid += counts_filled && status == "invalid";
            ambiguous += counts_filled && status == "ambiguous";
            unavailable += counts_filled && status == "unavailable";
            too_long += counts_filled && status == "too_long";
            reported_invalid += status == "invalid";
            const auto weight = a[i].kind.empty() ? 0 : RecordWeight(a[i].kind);
            // Deliberately serial in column ord order, including each rounding.
            if (present && !parts[0].IsNull()) numerator += parts[0].GetValue<double>() * weight;
            if (present && status == "ok") denominator += weight;
            if (!parts[0].IsNull() && parts[0].GetValue<double>() == 0 && !parts[3].IsNull()) {
                bool strict = false;
                for (auto &entry : MapValue::GetChildren(parts[3])) {
                    const auto &kv = StructValue::GetChildren(entry);
                    auto key = kv[0].GetValue<string>();
                    strict |= key == "normalized_equal" ||
                        ((key == "strict_conflict" || key == "attribute_conflict") && !kv[1].IsNull() && kv[1].GetValue<double>() == 1);
                }
                conflicts += strict;
            }
        }
        vector<Value> evidence;
        if (kc) evidence.emplace_back("kind_conflict");
        else {
            if (!parts[4].IsNull()) evidence = ListValue::GetChildren(parts[4]);
            if (plan[i].lost_zeros) evidence.emplace_back("numeric_storage_lost_leading_zeros");
        }
        diagnostics.push_back(Value::STRUCT({{"column_name",Value(plan[i].column)}, {"right_column",Value(plan[i].column)},
            {"score",plan[i].categorical ? Value(LogicalTypeId::DOUBLE) : parts[0]}, {"status",Value(status)},
            {"components",plan[i].categorical || parts[3].IsNull() ? Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,{}, {}) : parts[3]},
            {"evidence",Value::LIST(LogicalTypeId::VARCHAR,evidence)},
            {"truncated_a",parts[5].IsNull() ? Value::BOOLEAN(false) : parts[5]},
            {"truncated_b",parts[6].IsNull() ? Value::BOOLEAN(false) : parts[6]}}));
    }
    PreparedRecordScore result;
    auto &orientation = result.orientation;
    orientation.status = usable < 2 ? "insufficient" : kind_invalid ? "invalid" : kind_long ? "too_long" :
        kind_conflict ? "ok" : invalid ? "invalid" : ambiguous ? "ambiguous" : unavailable ? "unavailable" :
        too_long ? "too_long" : "ok";
    orientation.strict_conflicts = conflicts;
    orientation.kind_conflict = kind_conflict;
    if (orientation.status == "ok") orientation.score = kind_conflict ? 0 : numerator / denominator;
    result.values = {orientation.score ? Value::DOUBLE(*orientation.score) : Value(LogicalTypeId::DOUBLE),
        Value(orientation.status),Value::DOUBLE(total ? double(usable) / total : 0),Value::BIGINT(usable),
        Value::BIGINT(total),Value::BIGINT(total-filled),Value::BIGINT(reported_invalid),Value::BIGINT(ambiguous),
        Value::BIGINT(unavailable),Value::BIGINT(too_long),Value::BIGINT(conflicts),Value::LIST(diagnostics)};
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
