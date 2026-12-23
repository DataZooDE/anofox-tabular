#include "anofox_peg_dialect.hpp"

#include "anofox_check.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "duckdb/common/error_data.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/exception/parser_exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/database.hpp"
#include "duckdb/parser/expression/cast_expression.hpp"
#include "duckdb/parser/expression/constant_expression.hpp"
#include "duckdb/parser/expression/function_expression.hpp"
#include "duckdb/parser/expression/star_expression.hpp"
#include "duckdb/parser/expression/subquery_expression.hpp"
#include "duckdb/parser/parsed_data/create_info.hpp"
#include "duckdb/parser/parsed_expression_iterator.hpp"
#include "duckdb/parser/parser.hpp"
#include "duckdb/parser/qualified_name.hpp"
#include "duckdb/parser/query_node/select_node.hpp"
#include "duckdb/parser/statement/select_statement.hpp"
#include "duckdb/parser/tableref/basetableref.hpp"
#include "duckdb/parser/tableref/table_function_ref.hpp"
#include "duckdb_compat.hpp"
#include "yyjson.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#if ANOFOX_HAS_PEG_DIALECT_HEADERS
#include "duckdb/parser/peg/dialect_extension.hpp"
#include "duckdb/parser/peg/parsed_grammar.hpp"
#include "duckdb/parser/peg/transformer/peg_transformer.hpp"
#endif
#if ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
#include "duckdb/parser/grammar_change.hpp"
#include "duckdb/parser/grammar_extension.hpp"
#endif

namespace duckdb {
namespace anofox {

#if ANOFOX_HAS_PEG_DIALECT_HEADERS

struct TabularCheckEntryData {
	string check_name;
	string check_type;
	string column_name;
	//! duplicate_count: the key columns (column_name lists them for check names)
	vector<string> duplicate_columns;
	bool has_lower = false;
	bool has_upper = false;
	double lower = 0.0;
	double upper = 0.0;
	bool lower_exclusive = false;
	bool upper_exclusive = false;
	bool monitor_only = false;
	string pattern;
	vector<string> allowed_values;
	bool has_allowed_values = false;
	//! values_in_set whose set is not all string literals: the elements as SQL, compared typed
	vector<string> allowed_expressions;
	bool has_allowed_expressions = false;
	string agg;
	string mode;
	string expression;
	//! Whether TRY() can wrap the expression or the typed set (SupportsTry)
	bool supports_try = true;
	string question;
	string semantic_threshold;
	string semantic_model;
	bool has_semantic_allow_remote = false;
	bool semantic_allow_remote = false;
	string right_table;
	//! right_table as SQL identifiers, for the FROM clause of generated SQL
	string right_table_sql;
	vector<string> left_keys;
	vector<string> right_keys;
	string date_column;
	string count_column;
	string metric_column;
	string window_days;
	string k;
	string reference_date;
	string reference_time;
	string start_date;
	string end_date;
	bool has_fill_missing_days = false;
	bool fill_missing_days = false;
	bool has_fail_on_empty = false;
	bool fail_on_empty = false;
	vector<string> schema_columns;
	string category;
	string severity;
	//! The rule options given in the statement, in lower case
	vector<string> option_names;
	bool is_row_rule = false;
	string row_pred_sql;
};

namespace {

//===--------------------------------------------------------------------===//
// Small SQL, ParseResult & AST Helpers
//===--------------------------------------------------------------------===//

string IdStr(const Identifier &id) {
	return id.GetIdentifierName();
}

string QuoteLiteral(const string &s) {
	return "'" + StringUtil::Replace(s, "'", "''") + "'";
}

string QuoteIdent(const string &s) {
	return "\"" + StringUtil::Replace(s, "\"", "\"\"") + "\"";
}

//! The non-empty parts of a qualified name: [catalog,] [schema,] name
vector<string> QualifiedNameParts(const QualifiedName &qn) {
	vector<string> parts;
	for (const auto &part : {IdStr(qn.Catalog()), IdStr(qn.Schema()), IdStr(qn.Name())}) {
		if (!part.empty()) {
			parts.push_back(part);
		}
	}
	return parts;
}

//! A qualified name as the table-name argument (a VARCHAR) of an anofox_tab_* function: a part is
//! quoted only when the function could not read it otherwise ("raw leads", "sales.2025")
string QualifiedNameToString(const QualifiedName &qn) {
	auto parts = QualifiedNameParts(qn);
	for (auto &part : parts) {
		if (part.find_first_of(".\" \t\n\r\f\v") != string::npos) {
			part = QuoteIdent(part);
		}
	}
	return StringUtil::Join(parts, ".");
}

//! A qualified name as an SQL identifier, for a FROM clause of generated SQL
string QualifiedNameToSql(const QualifiedName &qn) {
	auto parts = QualifiedNameParts(qn);
	for (auto &part : parts) {
		part = QuoteIdent(part);
	}
	return StringUtil::Join(parts, ".");
}

//! Names as a comma-separated column list argument, read back by ParseCommaSeparatedColumns
string JoinColumnList(const vector<string> &names, const string &separator) {
	vector<string> entries;
	entries.reserve(names.size());
	for (const auto &name : names) {
		entries.push_back(ColumnListEntry(name));
	}
	return StringUtil::Join(entries, separator);
}

string JoinQuotedList(const vector<string> &items) {
	string out = "[";
	for (size_t i = 0; i < items.size(); i++) {
		if (i > 0) {
			out += ", ";
		}
		out += QuoteLiteral(items[i]);
	}
	out += "]";
	return out;
}

static ParseResult &UnwrapTabularNode(ParseResult &pr) {
	ParseResult *cur = &pr;
	while (true) {
		if (cur->Name() == "Expression") {
			break;
		}
		if (cur->type == ParseResultType::CHOICE) {
			cur = &cur->Cast<ChoiceParseResult>().GetResult();
			continue;
		}
		if (cur->type == ParseResultType::LIST) {
			auto &lp = cur->Cast<ListParseResult>();
			if (lp.GetChildren().size() == 1) {
				cur = &lp.GetChild(0);
				continue;
			}
		}
		break;
	}
	return *cur;
}

//! Peel any ChoiceParseResult and 1-child wrapper ListParseResult until reaching a
//! `Parens(...)` list of shape `'(' D ')'` (3 children).
static ParseResult &UnwrapToParens(ParseResult &pr) {
	ParseResult *cur = &pr;
	while (true) {
		if (cur->type == ParseResultType::CHOICE) {
			cur = &cur->Cast<ChoiceParseResult>().GetResult();
			continue;
		}
		if (cur->type == ParseResultType::LIST) {
			auto &lp = cur->Cast<ListParseResult>();
			if (lp.GetChildren().size() == 1) {
				cur = &lp.GetChild(0);
				continue;
			}
		}
		break;
	}
	return *cur;
}

//! Return the uppercased text of the first keyword, operator, identifier, or token
//! beneath nested ChoiceParseResult / ListParseResult nodes.
static string ExtractFirstToken(ParseResult &pr) {
	ParseResult *cur = &pr;
	while (true) {
		switch (cur->type) {
		case ParseResultType::CHOICE:
			cur = &cur->Cast<ChoiceParseResult>().GetResult();
			break;
		case ParseResultType::LIST: {
			auto &lp = cur->Cast<ListParseResult>();
			if (lp.GetChildren().size() == 0) {
				return string();
			}
			cur = &lp.GetChild(0);
			break;
		}
		case ParseResultType::OPTIONAL: {
			auto &opt = cur->Cast<OptionalParseResult>();
			if (!opt.HasResult()) {
				return string();
			}
			cur = &opt.GetResult();
			break;
		}
		case ParseResultType::KEYWORD:
			return StringUtil::Upper(cur->Cast<KeywordParseResult>().keyword);
		case ParseResultType::OPERATOR:
			return cur->Cast<OperatorParseResult>().operator_token;
		case ParseResultType::IDENTIFIER:
			return StringUtil::Upper(cur->Cast<IdentifierParseResult>().identifier.GetIdentifierName());
		case ParseResultType::TOKEN:
			return StringUtil::Upper(cur->Cast<TokenParseResult>().text);
		default:
			return string();
		}
	}
}

//! Parse SQL the dialect generated from fixed text; a failure is a bug of the dialect
unique_ptr<SelectStatement> ParseStandardSelect(const string &sql) {
	Parser parser(ParserOptions::Builtin());
	parser.ParseQuery(sql);
	if (parser.statements.size() != 1 || parser.statements[0]->type != StatementType::SELECT_STATEMENT) {
		throw InternalException("anofox_tabular PEG dialect generated invalid SELECT SQL: %s", sql);
	}
	return unique_ptr_cast<SQLStatement, SelectStatement>(std::move(parser.statements[0]));
}

unique_ptr<ParsedExpression> ParseStandardExpr(const string &expr_sql) {
	auto stmt = ParseStandardSelect("SELECT " + expr_sql);
	auto &node = stmt->node->Cast<SelectNode>();
	if (node.select_list.size() != 1) {
		throw InternalException("anofox_tabular PEG dialect generated invalid expression: %s", expr_sql);
	}
	return std::move(node.select_list[0]);
}

unique_ptr<SelectStatement> WrapAsSqlAudit(const string &sql_text) {
	return ParseStandardSelect("SELECT " + QuoteLiteral(sql_text) + " AS sql");
}

//! The cause of a parse failure; an internal or fatal error is not one and passes on
static string ParseFailureCause(const std::exception &ex) {
	ErrorData error(ex);
	if (error.Type() == ExceptionType::FATAL || error.Type() == ExceptionType::INTERNAL) {
		error.Throw();
	}
	return error.RawMessage();
}

//! Parse generated SQL that holds expressions of the statement: a failure is an error of the
//! statement that names the verb, and the verb whose SQL mode shows the generated SQL
unique_ptr<SelectStatement> ParseDialectSelect(const string &sql, const char *verb, const char *hint_verb) {
	string cause = "not a single SELECT statement";
	try {
		Parser parser(ParserOptions::Builtin());
		parser.ParseQuery(sql);
		if (parser.statements.size() == 1 && parser.statements[0]->type == StatementType::SELECT_STATEMENT) {
			return unique_ptr_cast<SQLStatement, SelectStatement>(std::move(parser.statements[0]));
		}
	} catch (const std::exception &ex) {
		cause = ParseFailureCause(ex);
	}
	AnofoxTrace(AnofoxLogLevel::Debug, string("peg: ") + verb + ": generated SQL does not parse: " + sql);
	throw ParserException("%s: invalid generated SQL: %s (inspect generated SQL with %s SQL ...)", verb, cause,
	                      hint_verb);
}

//! "<verb>: invalid <option> '<value>': <cause> (inspect generated SQL with <verb> SQL ...)"
[[noreturn]] static void ThrowInvalidOption(const char *verb, const string &option, const string &value,
                                            const string &cause) {
	throw ParserException("%s: invalid %s '%s': %s (inspect generated SQL with %s SQL ...)", verb, option, value,
	                      cause, verb);
}

//! Parse the text of the option or clause `option_name` as exactly one SQL expression
unique_ptr<ParsedExpression> ParseDialectExpr(const string &expr_sql, const char *verb, const char *option_name) {
	string cause = "not a single SQL expression";
	try {
		// In parentheses nothing can follow the expression; without them it cannot close them
		Parser grouped(ParserOptions::Builtin());
		grouped.ParseExpressionList("(" + expr_sql + "\n)");
		Parser parser(ParserOptions::Builtin());
		auto expressions = parser.ParseExpressionList(expr_sql);
		if (expressions.size() == 1) {
			return std::move(expressions[0]);
		}
	} catch (const std::exception &ex) {
		cause = ParseFailureCause(ex);
	}
	ThrowInvalidOption(verb, option_name, expr_sql, cause);
}

unique_ptr<SelectStatement> MakeTableFunctionSelect(const string &func_name, vector<FunctionArgument> args,
                                                    bool is_sql) {
	auto tf = make_uniq<TableFunctionRef>();
	tf->function = make_uniq<FunctionExpression>(Identifier(func_name), std::move(args));
	auto node = make_uniq<SelectNode>();
	node->select_list.push_back(make_uniq<StarExpression>());
	node->from_table = std::move(tf);
	auto stmt = make_uniq<SelectStatement>();
	stmt->node = std::move(node);
	if (is_sql) {
		return WrapAsSqlAudit(stmt->ToString());
	}
	return stmt;
}

unique_ptr<SelectStatement> MaybeWrapSql(unique_ptr<SelectStatement> stmt, bool is_sql) {
	if (is_sql) {
		return WrapAsSqlAudit(stmt->ToString());
	}
	return stmt;
}

//! A subquery source as the TABLE argument of an anofox_tab_*_query function
FunctionArgument SubqueryArg(unique_ptr<SelectStatement> inner_stmt) {
	auto subquery = make_uniq<SubqueryExpression>();
	subquery->SubqueryMutable() = std::move(inner_stmt);
	subquery->GetSubqueryTypeMutable() = SubqueryType::SCALAR;
	return FunctionArgument(unique_ptr<ParsedExpression>(std::move(subquery)));
}

//! The statement in a Parens(SelectStatementInternal) node
unique_ptr<SelectStatement> TransformSubquerySource(PEGTransformer &transformer, ParseResult &pr) {
	auto &inner_pr = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(pr));
	return transformer.Transform<unique_ptr<SelectStatement>>(inner_pr);
}

FunctionArgument NamedArg(const string &name, unique_ptr<ParsedExpression> expr) {
	expr->SetAlias(Identifier(name));
	return FunctionArgument(Identifier(name), std::move(expr));
}

FunctionArgument NamedStrArg(const string &name, const string &value) {
	return NamedArg(name, ConstantExpression::String(value));
}

string ExtractWithOptionValueSql(const FunctionArgument &arg) {
	return arg.GetExpression().ToString();
}

string UnquoteIfLiteral(const ParsedExpression &expr) {
	if (expr.GetExpressionType() == ExpressionType::VALUE_CONSTANT) {
		auto &lit = expr.Cast<ConstantExpression>().GetLiteral();
		if (lit.kind == LiteralKind::STRING) {
			return lit.text;
		}
	}
	return expr.ToString();
}

//! The text of a literal, also of a typed one: DATE '2026-01-31' and '2026-01-31'::DATE are casts
string LiteralText(const ParsedExpression &expr) {
	if (expr.GetExpressionClass() == ExpressionClass::CAST) {
		auto &child = expr.Cast<CastExpression>().Child();
		if (child.GetExpressionType() == ExpressionType::VALUE_CONSTANT) {
			return UnquoteIfLiteral(child);
		}
	}
	return UnquoteIfLiteral(expr);
}

static bool IsLiteralOfKind(const ParsedExpression &expr, LiteralKind kind) {
	return expr.GetExpressionType() == ExpressionType::VALUE_CONSTANT &&
	       expr.Cast<ConstantExpression>().GetLiteral().kind == kind;
}

string ToLowerAscii(string s) {
	return StringUtil::Lower(s);
}

//! Whether TRY() can wrap `expr`: DuckDB rejects it around a subquery or a volatile function. There
//! is no catalog at parse time, so only the volatile functions of DuckDB itself are known.
static bool SupportsTry(const ParsedExpression &expr) {
	static const vector<string> VOLATILE_FUNCTIONS = {"random",  "setseed", "uuid",    "gen_random_uuid", "uuidv4",
	                                                  "uuidv7",  "nextval", "currval", "error",           "write_log"};
	if (expr.HasSubquery()) {
		return false;
	}
	if (expr.GetExpressionClass() == ExpressionClass::FUNCTION) {
		const string name = ToLowerAscii(IdStr(expr.Cast<FunctionExpression>().FunctionName()));
		if (std::find(VOLATILE_FUNCTIONS.begin(), VOLATILE_FUNCTIONS.end(), name) != VOLATILE_FUNCTIONS.end()) {
			return false;
		}
	}
	bool supported = true;
	ParsedExpressionIterator::EnumerateChildren(
	    expr, [&](const ParsedExpression &child) { supported = supported && SupportsTry(child); });
	return supported;
}

vector<FunctionArgument> TransformOptWithOptions(PEGTransformer &transformer, OptionalParseResult &with_opt) {
	vector<FunctionArgument> out;
	if (!with_opt.HasResult()) {
		return out;
	}
	auto &with_list = UnwrapTabularNode(with_opt.GetResult()).Cast<ListParseResult>();
	auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(with_list.GetChild(1)));
	auto opt_prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
	out.reserve(opt_prs.size());
	for (auto &opt_pr : opt_prs) {
		out.push_back(transformer.Transform<FunctionArgument>(opt_pr.get()));
	}
	return out;
}

string FormatNamedArgsTail(const vector<FunctionArgument> &opts) {
	string out;
	for (const auto &arg : opts) {
		out += ", ";
		out += QuoteIdent(ToLowerAscii(IdStr(arg.GetName())));
		out += " := ";
		out += arg.GetExpression().ToString();
	}
	return out;
}

vector<string> TransformIdentList(PEGTransformer &transformer, ParseResult &pr) {
	auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(pr));
	auto prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
	vector<string> out;
	out.reserve(prs.size());
	for (auto &item : prs) {
		out.push_back(IdStr(transformer.Transform<Identifier>(item.get())));
	}
	return out;
}

vector<string> TransformOptIdentList(PEGTransformer &transformer, OptionalParseResult &opt) {
	if (!opt.HasResult()) {
		return {};
	}
	return TransformIdentList(transformer, opt.GetResult());
}

double ParseNumericBound(const ParsedExpression &expr, const char *ctx) {
	const string s = expr.ToString();
	// 1_000_000 is a number literal in SQL, but not as text that is cast to DOUBLE
	const string number = StringUtil::Replace(s, "_", "");
	Value out;
	string error;
	if (!duckdb_compat::TryCastValue(Value(number), LogicalType(LogicalTypeId::DOUBLE), out, &error) || out.IsNull()) {
		throw ParserException("%s: expected numeric bound, got '%s'", ctx, s);
	}
	const double val = out.GetValue<double>();
	if (!std::isfinite(val)) {
		throw ParserException("%s: numeric bound '%s' is out of range", ctx, s);
	}
	return val;
}

//! A boolean option (fail_on_empty := true): a typo is an error, not false
static bool ParseBooleanOption(const char *verb, const string &key, const string &val) {
	Value out;
	string error;
	if (!duckdb_compat::TryCastValue(Value(val), LogicalType(LogicalTypeId::BOOLEAN), out, &error) || out.IsNull()) {
		throw ParserException("%s: option '%s' must be true or false (got '%s')", verb, key, val);
	}
	return out.GetValue<bool>();
}

//! Reject WITH options the statement does not know, which would otherwise be ignored
static void ValidateAllowedWithOptions(const char *verb, const vector<FunctionArgument> &opts,
                                       const vector<string> &allowed) {
	for (const auto &opt : opts) {
		const string name = IdStr(opt.GetName());
		if (std::find(allowed.begin(), allowed.end(), ToLowerAscii(name)) != allowed.end()) {
			continue;
		}
		if (allowed.empty()) {
			throw ParserException("%s: unknown WITH option '%s' (no WITH options are supported)", verb, name);
		}
		throw ParserException("%s: unknown WITH option '%s' (supported: %s)", verb, name,
		                      StringUtil::Join(allowed, ", "));
	}
}

static bool HasWithOption(const vector<FunctionArgument> &opts, const string &key) {
	return std::any_of(opts.begin(), opts.end(),
	                   [&](const FunctionArgument &opt) { return ToLowerAscii(IdStr(opt.GetName())) == key; });
}

//! The literal `value` of a numeric or boolean option cast to `type`; anything that does not cast
//! is an error of the statement. An expression (a parameter, a function call) is left to the binder.
static void ValidateOptionLiteral(const char *verb, const FunctionArgument &opt, LogicalTypeId type,
                                  const char *expected) {
	auto &expr = opt.GetExpression();
	if (expr.GetExpressionType() != ExpressionType::VALUE_CONSTANT ||
	    IsLiteralOfKind(expr, LiteralKind::NULL_LITERAL)) {
		return;
	}
	const string text = UnquoteIfLiteral(expr);
	const bool is_string = IsLiteralOfKind(expr, LiteralKind::STRING);
	Value out;
	string error;
	const string number = is_string ? text : StringUtil::Replace(text, "_", "");
	if (!duckdb_compat::TryCastValue(Value(number), LogicalType(type), out, &error) || out.IsNull()) {
		ThrowInvalidOption(verb, IdStr(opt.GetName()), text, string("expected ") + expected);
	}
}

//! Validate the options whose name is in one of the lists (see ValidateOptionLiteral)
static void ValidateOptionLiterals(const char *verb, const vector<FunctionArgument> &opts,
                                   const vector<string> &integers, const vector<string> &numbers,
                                   const vector<string> &booleans = {}) {
	auto contains = [](const vector<string> &names, const string &name) {
		return std::find(names.begin(), names.end(), name) != names.end();
	};
	for (const auto &opt : opts) {
		const string name = ToLowerAscii(IdStr(opt.GetName()));
		if (contains(integers, name)) {
			ValidateOptionLiteral(verb, opt, LogicalTypeId::BIGINT, "an integer");
		} else if (contains(numbers, name)) {
			ValidateOptionLiteral(verb, opt, LogicalTypeId::DOUBLE, "a number");
		} else if (contains(booleans, name)) {
			ValidateOptionLiteral(verb, opt, LogicalTypeId::BOOLEAN, "true or false");
		}
	}
}

//! The strings of a list literal option (compare_columns := ['a', 'b']) or of a single string
static vector<string> ParseStringListOption(const char *verb, const FunctionArgument &opt) {
	auto &expr = opt.GetExpression();
	if (IsLiteralOfKind(expr, LiteralKind::STRING)) {
		return {UnquoteIfLiteral(expr)};
	}
	vector<string> out;
	bool valid = expr.GetExpressionClass() == ExpressionClass::FUNCTION;
	if (valid) {
		for (auto &child : expr.Cast<FunctionExpression>().GetArguments()) {
			valid = valid && !child.HasName() && IsLiteralOfKind(child.GetExpression(), LiteralKind::STRING);
			out.push_back(UnquoteIfLiteral(child.GetExpression()));
		}
	}
	if (!valid) {
		ThrowInvalidOption(verb, IdStr(opt.GetName()), expr.ToString(), "expected a list of strings such as ['a', 'b']");
	}
	return out;
}

//! window_days as the checks read it: 1 to MAX_WINDOW_DAYS
static int64_t ParseWindowDaysOption(const char *verb, const string &text) {
	Value days;
	string error;
	const bool digits = !text.empty() && text.find_first_not_of("0123456789") == string::npos;
	if (!digits || !duckdb_compat::TryCastValue(Value(text), LogicalType(LogicalTypeId::BIGINT), days, &error) ||
	    days.IsNull() || days.GetValue<int64_t>() < 1 || days.GetValue<int64_t>() > MAX_WINDOW_DAYS) {
		ThrowInvalidOption(verb, "window_days", text,
		                   "expected a positive integer of at most " + std::to_string(MAX_WINDOW_DAYS));
	}
	return days.GetValue<int64_t>();
}

//! k, the IQR factor: a finite number >= 0
static double ParseIqrFactorOption(const char *verb, const string &text) {
	Value k;
	string error;
	if (!duckdb_compat::TryCastValue(Value(StringUtil::Replace(text, "_", "")), LogicalType(LogicalTypeId::DOUBLE), k,
	                                 &error) ||
	    k.IsNull() || !std::isfinite(k.GetValue<double>()) || k.GetValue<double>() < 0) {
		ThrowInvalidOption(verb, "k", text, "expected a finite number >= 0");
	}
	return k.GetValue<double>();
}

//! A date option as 'YYYY-MM-DD'
static string ParseDateOption(const char *verb, const char *option, const string &text) {
	Value date;
	bool valid = false;
	try {
		// The cast throws for some texts ('yesterday') instead of returning false
		valid = duckdb_compat::TryCastValue(Value(text), LogicalType(LogicalTypeId::DATE), date) && !date.IsNull();
	} catch (const std::exception &) {
		valid = false;
	}
	if (!valid || StringUtil::Contains(date.ToString(), "infinity")) {
		ThrowInvalidOption(verb, option, text, "expected a date such as DATE '2026-01-31'");
	}
	return date.ToString();
}

//! A finite DOUBLE as an SQL literal that reads back as the same number (std::to_string would keep
//! six decimals: 0.0000004 is 0.000000)
static string DoubleLiteral(double value) {
	return Value::DOUBLE(value).ToString();
}

static double ParseSignedBound(PEGTransformer &transformer, ParseResult &pr, const char *ctx) {
	auto &lp = UnwrapTabularNode(pr).Cast<ListParseResult>();
	const bool neg = lp.Child<OptionalParseResult>(0).HasResult();
	auto num_expr = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 1);
	double val = ParseNumericBound(*num_expr, ctx);
	return neg ? -val : val;
}

//===--------------------------------------------------------------------===//
// Shared Rule Transformers (FunctionArgument / Bounds / Check Items)
//===--------------------------------------------------------------------===//

arena_ptr<TransformResultValue> TransformTabularWithOptionExpr(PEGTransformer &transformer,
                                                               ParseResult &parse_result) {
	auto &list_pr = parse_result.Cast<ListParseResult>();
	auto name_id = transformer.Transform<Identifier>(list_pr, 0);
	auto val_expr = transformer.Transform<unique_ptr<ParsedExpression>>(list_pr, 2);
	val_expr->SetAlias(name_id);
	return transformer.MakeResult<FunctionArgument>(FunctionArgument(name_id, std::move(val_expr)));
}

arena_ptr<TransformProcess> TransformTabularWithOptionProcess(PEGTransformer &transformer,
                                                              ParseResult &parse_result) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, parse_result,
	                                                         TransformTabularWithOptionExpr);
}

struct TabularBound {
	bool has_lower = false;
	bool has_upper = false;
	double lower = 0.0;
	double upper = 0.0;
	bool lower_exclusive = false;
	bool upper_exclusive = false;
};

TabularBound ParseCheckBound(PEGTransformer &transformer, OptionalParseResult &bound_opt) {
	TabularBound b;
	if (!bound_opt.HasResult()) {
		return b;
	}
	auto &node = UnwrapTabularNode(bound_opt.GetResult());
	const string head = ExtractFirstToken(node);
	auto &lp = node.Cast<ListParseResult>();
	if (head == "BETWEEN") {
		b.has_lower = true;
		b.has_upper = true;
		b.lower = ParseSignedBound(transformer, lp.GetChild(1), "TABULAR CHECK BETWEEN");
		b.upper = ParseSignedBound(transformer, lp.GetChild(3), "TABULAR CHECK BETWEEN");
		return b;
	}
	const double val = ParseSignedBound(transformer, lp.GetChild(1), "TABULAR CHECK bound");
	if (head == ">=" || head == ">") {
		b.has_lower = true;
		b.lower = val;
		b.lower_exclusive = (head == ">");
	} else if (head == "<=" || head == "<") {
		b.has_upper = true;
		b.upper = val;
		b.upper_exclusive = (head == "<");
	} else {
		b.has_lower = true;
		b.has_upper = true;
		b.lower = val;
		b.upper = val;
	}
	return b;
}

static bool IsDatasetOnlyCheckType(const string &check_type) {
	return check_type == "volume" || check_type == "null_rate" || check_type == "distinct_count" ||
	       check_type == "duplicate_count" || check_type == "agg" || check_type == "freshness" ||
	       check_type == "schema_check" || check_type == "occurrence" || check_type == "match_rate" ||
	       check_type == "semantic_check" || check_type == "rel_count_change" ||
	       check_type == "metric_anomaly_iqr" || check_type == "rolling_values_in_set";
}

static void ApplyBound(TabularCheckEntryData &e, const TabularBound &b) {
	e.has_lower = b.has_lower;
	e.has_upper = b.has_upper;
	e.lower = b.lower;
	e.upper = b.upper;
	e.lower_exclusive = b.lower_exclusive;
	e.upper_exclusive = b.upper_exclusive;
}

// Per-rule C++ helpers invoked directly by BuildCheckEntryData without registering
// standalone PEG transforms on collapsed sub-rules.
#define TABULAR_RULE_TRANSFORM(NAME, BODY)                                                                             \
	static TabularCheckEntryData NAME##Impl(PEGTransformer &transformer, ParseResult &pr) {                            \
		TabularCheckEntryData e;                                                                                       \
		BODY;                                                                                                          \
		return e;                                                                                                      \
	}

TABULAR_RULE_TRANSFORM(TransformRuleVolume, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "volume";
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(1)));
})
TABULAR_RULE_TRANSFORM(TransformRuleNullRate, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "null_rate";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(4)));
})
TABULAR_RULE_TRANSFORM(TransformRuleDistinctCount, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "distinct_count";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(4)));
})
TABULAR_RULE_TRANSFORM(TransformRuleUnique, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "duplicate_count";
	e.duplicate_columns = TransformIdentList(transformer, bp.GetChild(1));
	e.column_name = JoinColumnList(e.duplicate_columns, ", ");
	e.has_upper = true;
	e.upper = 0.0;
})
TABULAR_RULE_TRANSFORM(TransformRuleDupCount, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "duplicate_count";
	e.duplicate_columns = TransformIdentList(transformer, bp.GetChild(1));
	e.column_name = JoinColumnList(e.duplicate_columns, ", ");
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(2)));
})
TABULAR_RULE_TRANSFORM(TransformRuleValuesIn, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "values_in_set";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	auto &vals_inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(bp.GetChild(5)));
	auto expr_prs = PEGTransformerFactory::ExtractParseResultsFromList(vals_inner);
	vector<string> string_values;
	vector<string> raw_exprs;
	bool only_strings = true;
	for (auto &ep : expr_prs) {
		auto expr = transformer.Transform<unique_ptr<ParsedExpression>>(ep.get());
		only_strings = only_strings && IsLiteralOfKind(*expr, LiteralKind::STRING);
		e.supports_try = e.supports_try && SupportsTry(*expr);
		string_values.push_back(UnquoteIfLiteral(*expr));
		raw_exprs.push_back(expr->ToString());
	}
	// Strings are compared with the column as text; any other set is compared typed, as in a row
	// rule: the text of 1 is not the text of the DOUBLE 1.0
	if (only_strings) {
		e.has_allowed_values = true;
		e.allowed_values = std::move(string_values);
	} else {
		e.has_allowed_expressions = true;
		e.allowed_expressions = raw_exprs;
	}
	auto &bound_opt = bp.Child<OptionalParseResult>(6);
	if (!bound_opt.HasResult()) {
		e.is_row_rule = true;
		e.row_pred_sql = QuoteIdent(e.column_name) + " IN (" + StringUtil::Join(raw_exprs, ", ") + ")";
	} else {
		ApplyBound(e, ParseCheckBound(transformer, bound_opt));
	}
})
TABULAR_RULE_TRANSFORM(TransformRuleRegex, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "regex_match";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	e.pattern = transformer.Transform<string>(bp, 5);
	auto &bound_opt = bp.Child<OptionalParseResult>(6);
	if (!bound_opt.HasResult()) {
		e.is_row_rule = true;
		e.row_pred_sql =
		    "regexp_matches(CAST(" + QuoteIdent(e.column_name) + " AS VARCHAR), " + QuoteLiteral(e.pattern) + ")";
	} else {
		ApplyBound(e, ParseCheckBound(transformer, bound_opt));
	}
})
TABULAR_RULE_TRANSFORM(TransformRuleNotNull, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "not_null";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	e.is_row_rule = true;
	e.row_pred_sql = QuoteIdent(e.column_name) + " IS NOT NULL";
})
TABULAR_RULE_TRANSFORM(TransformRuleExpect, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "compliance";
	auto expr = transformer.Transform<unique_ptr<ParsedExpression>>(bp, 2);
	e.expression = expr->ToString();
	e.supports_try = SupportsTry(*expr);
	auto &bound_opt = bp.Child<OptionalParseResult>(4);
	if (!bound_opt.HasResult()) {
		e.is_row_rule = true;
		e.row_pred_sql = e.expression;
	} else {
		ApplyBound(e, ParseCheckBound(transformer, bound_opt));
	}
})
TABULAR_RULE_TRANSFORM(TransformRuleAgg, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "agg";
	e.agg = ToLowerAscii(IdStr(transformer.Transform<Identifier>(bp, 2)));
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 4));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(7)));
})
TABULAR_RULE_TRANSFORM(TransformRuleFreshness, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "freshness";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(4)));
})
TABULAR_RULE_TRANSFORM(TransformRuleSchema, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "schema_check";
	e.schema_columns = TransformIdentList(transformer, bp.GetChild(2));
})
TABULAR_RULE_TRANSFORM(TransformRuleOccurrence, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "occurrence";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(4)));
})
TABULAR_RULE_TRANSFORM(TransformRuleMatchRate, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "match_rate";
	e.left_keys = TransformIdentList(transformer, bp.GetChild(1));
	auto right_table = transformer.Transform<QualifiedName>(bp, 3);
	e.right_table = QualifiedNameToString(right_table);
	e.right_table_sql = QualifiedNameToSql(right_table);
	e.right_keys = TransformIdentList(transformer, bp.GetChild(4));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(5)));
})
TABULAR_RULE_TRANSFORM(TransformRuleSemantic, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "semantic_check";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	e.question = transformer.Transform<string>(bp, 4);
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(6)));
})
TABULAR_RULE_TRANSFORM(TransformRuleRelCountChange, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "rel_count_change";
	e.date_column = IdStr(transformer.Transform<Identifier>(bp, 2));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(4)));
})
TABULAR_RULE_TRANSFORM(TransformRuleMetricAnomalyIqr, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "metric_anomaly_iqr";
	e.date_column = IdStr(transformer.Transform<Identifier>(bp, 2));
	e.metric_column = IdStr(transformer.Transform<Identifier>(bp, 4));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(6)));
})
TABULAR_RULE_TRANSFORM(TransformRuleRollingValues, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "rolling_values_in_set";
	e.date_column = IdStr(transformer.Transform<Identifier>(bp, 2));
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 4));
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(6)));
})
TABULAR_RULE_TRANSFORM(TransformRuleExpr, {
	auto expr = transformer.Transform<unique_ptr<ParsedExpression>>(pr);
	e.check_type = "compliance";
	e.expression = expr->ToString();
	e.supports_try = SupportsTry(*expr);
	e.is_row_rule = true;
	e.row_pred_sql = e.expression;
})

#undef TABULAR_RULE_TRANSFORM

static void ApplyRuleOptionsToEntry(TabularCheckEntryData &entry, const vector<FunctionArgument> &opts) {
	for (const auto &arg : opts) {
		const string key = ToLowerAscii(IdStr(arg.GetName()));
		const string val = LiteralText(arg.GetExpression());
		entry.option_names.push_back(key);
		if (key == "category" || key == "severity") {
			auto &label = key == "category" ? entry.category : entry.severity;
			label = IsLiteralOfKind(arg.GetExpression(), LiteralKind::NULL_LITERAL) ? string() : val;
		} else if (key == "window_days") {
			entry.window_days = val;
		} else if (key == "k") {
			entry.k = val;
		} else if (key == "mode") {
			entry.mode = val;
		} else if (key == "threshold") {
			entry.semantic_threshold = val;
		} else if (key == "model") {
			entry.semantic_model = val;
		} else if (key == "count_column") {
			entry.count_column = val;
		} else if (key == "reference_date") {
			entry.reference_date = val;
		} else if (key == "reference_time") {
			entry.reference_time = val;
		} else if (key == "start_date") {
			entry.start_date = val;
		} else if (key == "end_date") {
			entry.end_date = val;
		} else if (key == "fill_missing_days") {
			entry.has_fill_missing_days = true;
			entry.fill_missing_days = ParseBooleanOption("TABULAR CHECK", key, val);
		} else if (key == "fail_on_empty") {
			entry.has_fail_on_empty = true;
			entry.fail_on_empty = ParseBooleanOption("TABULAR CHECK", key, val);
		} else if (key == "allow_remote") {
			entry.has_semantic_allow_remote = true;
			entry.semantic_allow_remote = ParseBooleanOption("TABULAR CHECK", key, val);
		} else if (key == "allowed_values") {
			auto &expr = arg.GetExpression();
			if (expr.GetExpressionClass() != ExpressionClass::FUNCTION) {
				ThrowInvalidOption("TABULAR CHECK", key, expr.ToString(), "expected a list such as ['a', 'b']");
			}
			entry.has_allowed_values = true;
			entry.allowed_values.clear();
			for (auto &child : expr.Cast<FunctionExpression>().GetArguments()) {
				entry.allowed_values.push_back(UnquoteIfLiteral(child.GetExpression()));
			}
			entry.has_allowed_expressions = false;
			entry.allowed_expressions.clear();
		} else {
			throw ParserException("TABULAR CHECK: unknown rule option '%s'", IdStr(arg.GetName()));
		}
	}
}

static string CleanDateLiteral(string s) {
	StringUtil::Trim(s);
	if (StringUtil::StartsWith(StringUtil::Upper(s), "DATE ")) {
		s = s.substr(5);
		StringUtil::Trim(s);
	}
	if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
		s = s.substr(1, s.size() - 2);
	}
	return s;
}

static string AutoCheckName(const TabularCheckEntryData &entry) {
	if (!entry.check_name.empty()) {
		return entry.check_name;
	}
	string base = entry.check_type;
	if (!entry.column_name.empty()) {
		string col = StringUtil::Replace(entry.column_name, ", ", "_");
		col = StringUtil::Replace(col, ",", "_");
		base += "_" + col;
	} else if (!entry.date_column.empty()) {
		base += "_" + entry.date_column;
	}
	return base;
}

//! TABULAR CHECK ... WITH (...)
struct TabularSuiteOptions {
	string filter_expr;
	string identifier_column;
	bool has_fail_on_empty = false;
	bool fail_on_empty = false;
	//! Whether the result has the columns category and severity
	bool include_metadata = false;
};

static TabularSuiteOptions ParseSuiteOptions(const vector<FunctionArgument> &suite_opts,
                                             const vector<TabularCheckEntryData> &entries) {
	TabularSuiteOptions out;
	bool has_include_metadata = false;
	for (const auto &opt : suite_opts) {
		const string k = ToLowerAscii(IdStr(opt.GetName()));
		const string val = UnquoteIfLiteral(opt.GetExpression());
		if (k == "filter" || k == "filter_expr") {
			out.filter_expr = val;
		} else if (k == "by" || k == "identifier_column") {
			out.identifier_column = val;
		} else if (k == "fail_on_empty") {
			out.has_fail_on_empty = true;
			out.fail_on_empty = ParseBooleanOption("TABULAR CHECK", k, val);
		} else if (k == "include_metadata") {
			has_include_metadata = true;
			out.include_metadata = ParseBooleanOption("TABULAR CHECK", k, val);
		} else {
			throw ParserException(
			    "TABULAR CHECK: unknown WITH option '%s' (supported: filter, by, fail_on_empty, include_metadata)",
			    IdStr(opt.GetName()));
		}
	}
	// A category or severity that is set is shown, unless the statement says otherwise
	if (!has_include_metadata) {
		out.include_metadata = std::any_of(entries.begin(), entries.end(), [](const TabularCheckEntryData &e) {
			return !e.category.empty() || !e.severity.empty();
		});
	}
	return out;
}

//! The check_name of each entry; a name used before gets a number (volume, volume_2)
static vector<string> NumberedCheckNames(const vector<TabularCheckEntryData> &entries) {
	std::unordered_map<string, idx_t> used_names;
	vector<string> out;
	out.reserve(entries.size());
	for (const auto &e : entries) {
		string name = AutoCheckName(e);
		const idx_t uses = ++used_names[name];
		out.push_back(uses == 1 ? name : name + "_" + std::to_string(uses));
	}
	return out;
}

static string SerializeCheckSpecsJson(const string &table_name, const vector<TabularCheckEntryData> &entries,
                                      const TabularSuiteOptions &suite) {
	using namespace duckdb_yyjson;
	const string &filter_expr = suite.filter_expr;
	const string &identifier_column = suite.identifier_column;

	struct MutDocFree {
		void operator()(yyjson_mut_doc *d) const {
			yyjson_mut_doc_free(d);
		}
	};
	std::unique_ptr<yyjson_mut_doc, MutDocFree> doc(yyjson_mut_doc_new(nullptr));
	yyjson_mut_val *arr = yyjson_mut_arr(doc.get());
	yyjson_mut_doc_set_root(doc.get(), arr);

	// By length: a string may contain NUL bytes
	auto add_str = [&](yyjson_mut_val *obj, const char *k, const string &v) {
		yyjson_mut_obj_add_strncpy(doc.get(), obj, k, v.data(), v.size());
	};
	auto add_str_list = [&](yyjson_mut_val *obj, const char *k, const vector<string> &values) {
		yyjson_mut_val *list = yyjson_mut_arr(doc.get());
		for (const auto &v : values) {
			yyjson_mut_arr_add_strncpy(doc.get(), list, v.data(), v.size());
		}
		yyjson_mut_obj_add_val(doc.get(), obj, k, list);
	};

	const auto names = NumberedCheckNames(entries);
	for (size_t i = 0; i < entries.size(); i++) {
		const auto &e = entries[i];
		yyjson_mut_val *obj = yyjson_mut_obj(doc.get());
		add_str(obj, "check_name", names[i]);
		add_str(obj, "check_type", e.check_type);
		add_str(obj, "table_name", table_name);
		if (!e.duplicate_columns.empty()) {
			add_str_list(obj, "column_name", e.duplicate_columns);
		} else if (!e.column_name.empty()) {
			add_str(obj, "column_name", e.column_name);
		}
		if (e.has_allowed_expressions) {
			add_str_list(obj, "allowed_expressions", e.allowed_expressions);
		}
		if (!e.category.empty()) {
			add_str(obj, "category", e.category);
		}
		if (!e.severity.empty()) {
			add_str(obj, "severity", e.severity);
		}
		if (e.has_lower) {
			yyjson_mut_obj_add_real(doc.get(), obj, "lower_threshold", e.lower);
		}
		if (e.has_lower && e.lower_exclusive) {
			yyjson_mut_obj_add_bool(doc.get(), obj, "lower_exclusive", true);
		}
		if (e.has_upper) {
			yyjson_mut_obj_add_real(doc.get(), obj, "upper_threshold", e.upper);
		}
		if (e.has_upper && e.upper_exclusive) {
			yyjson_mut_obj_add_bool(doc.get(), obj, "upper_exclusive", true);
		}
		if (e.monitor_only) {
			yyjson_mut_obj_add_bool(doc.get(), obj, "monitor_only", true);
		}
		if (!identifier_column.empty() && e.check_type != "schema_check") {
			add_str(obj, "identifier_column", identifier_column);
		}
		if (!filter_expr.empty() && e.check_type != "schema_check") {
			add_str(obj, "filter_expr", filter_expr);
		}

		yyjson_mut_val *params = yyjson_mut_obj(doc.get());
		bool has_params = false;
		auto mark_param = [&]() { has_params = true; };

		if (!e.pattern.empty()) {
			add_str(params, "pattern", e.pattern);
			mark_param();
		}
		if (e.has_allowed_values) {
			add_str_list(params, "allowed_values", e.allowed_values);
			mark_param();
		}
		if (!e.agg.empty()) {
			add_str(params, "agg", e.agg);
			mark_param();
		}
		if (!e.mode.empty()) {
			add_str(params, "mode", e.mode);
			mark_param();
		}
		if (!e.expression.empty()) {
			add_str(params, "expression", e.expression);
			mark_param();
		}
		if (!e.question.empty()) {
			add_str(params, "question", e.question);
			mark_param();
		}
		if (!e.semantic_threshold.empty()) {
			add_str(params, "threshold", e.semantic_threshold);
			mark_param();
		}
		if (!e.semantic_model.empty()) {
			add_str(params, "model", e.semantic_model);
			mark_param();
		}
		if (e.has_semantic_allow_remote) {
			yyjson_mut_obj_add_bool(doc.get(), params, "allow_remote", e.semantic_allow_remote);
			mark_param();
		}
		if (!e.right_table.empty()) {
			add_str(params, "right_table", e.right_table);
			mark_param();
		}
		if (!e.left_keys.empty()) {
			add_str_list(params, "left_keys", e.left_keys);
			mark_param();
		}
		if (!e.right_keys.empty()) {
			add_str_list(params, "right_keys", e.right_keys);
			mark_param();
		}
		if (!e.date_column.empty()) {
			add_str(params, "date_column", e.date_column);
			mark_param();
		}
		if (!e.count_column.empty()) {
			add_str(params, "count_column", e.count_column);
			mark_param();
		}
		if (!e.metric_column.empty()) {
			add_str(params, "metric_column", e.metric_column);
			mark_param();
		}
		if (!e.window_days.empty()) {
			add_str(params, "window_days", e.window_days);
			mark_param();
		}
		if (!e.k.empty()) {
			add_str(params, "k", e.k);
			mark_param();
		}
		if (!e.reference_date.empty()) {
			add_str(params, "reference_date", CleanDateLiteral(e.reference_date));
			mark_param();
		}
		if (!e.reference_time.empty()) {
			add_str(params, "reference_time", e.reference_time);
			mark_param();
		}
		if (!e.schema_columns.empty()) {
			add_str_list(params, "columns", e.schema_columns);
			mark_param();
		}
		if (e.has_fill_missing_days) {
			yyjson_mut_obj_add_bool(doc.get(), params, "fill_missing_days", e.fill_missing_days);
			mark_param();
		}
		if (e.has_fail_on_empty) {
			yyjson_mut_obj_add_bool(doc.get(), params, "fail_on_empty", e.fail_on_empty);
			mark_param();
		} else if (suite.has_fail_on_empty && e.check_type != "schema_check") {
			yyjson_mut_obj_add_bool(doc.get(), params, "fail_on_empty", suite.fail_on_empty);
			mark_param();
		}

		if (has_params) {
			yyjson_mut_obj_add_val(doc.get(), obj, "params", params);
		}
		yyjson_mut_arr_append(arr, obj);
	}

	size_t len = 0;
	char *raw = yyjson_mut_write(doc.get(), 0, &len);
	if (!raw) {
		throw InternalException("TABULAR CHECK: failed to serialize check suite JSON");
	}
	string json(raw, len);
	free(raw);
	return json;
}

static TabularCheckEntryData BuildCheckEntryData(PEGTransformer &transformer, ParseResult &pr) {
	auto &inner = UnwrapTabularNode(pr);
	const string head = ExtractFirstToken(inner);
	if (inner.Name() != "Expression" && inner.type == ParseResultType::LIST) {
		if (head == "VOLUME") {
			return TransformRuleVolumeImpl(transformer, inner);
		}
		if (head == "NULL_RATE") {
			return TransformRuleNullRateImpl(transformer, inner);
		}
		if (head == "DISTINCT_COUNT") {
			return TransformRuleDistinctCountImpl(transformer, inner);
		}
		if (head == "UNIQUE") {
			return TransformRuleUniqueImpl(transformer, inner);
		}
		if (head == "DUPLICATE_COUNT") {
			return TransformRuleDupCountImpl(transformer, inner);
		}
		if (head == "VALUES") {
			return TransformRuleValuesInImpl(transformer, inner);
		}
		if (head == "REGEX") {
			return TransformRuleRegexImpl(transformer, inner);
		}
		if (head == "NOT_NULL") {
			return TransformRuleNotNullImpl(transformer, inner);
		}
		if (head == "EXPECT") {
			return TransformRuleExpectImpl(transformer, inner);
		}
		if (head == "AGG") {
			return TransformRuleAggImpl(transformer, inner);
		}
		if (head == "FRESHNESS") {
			return TransformRuleFreshnessImpl(transformer, inner);
		}
		if (head == "SCHEMA") {
			return TransformRuleSchemaImpl(transformer, inner);
		}
		if (head == "OCCURRENCE") {
			return TransformRuleOccurrenceImpl(transformer, inner);
		}
		if (head == "MATCH_RATE") {
			return TransformRuleMatchRateImpl(transformer, inner);
		}
		if (head == "SEMANTIC") {
			return TransformRuleSemanticImpl(transformer, inner);
		}
		if (head == "REL_COUNT_CHANGE") {
			return TransformRuleRelCountChangeImpl(transformer, inner);
		}
		if (head == "METRIC_ANOMALY_IQR") {
			return TransformRuleMetricAnomalyIqrImpl(transformer, inner);
		}
		if (head == "ROLLING_VALUES") {
			return TransformRuleRollingValuesImpl(transformer, inner);
		}
	}
	return TransformRuleExprImpl(transformer, inner);
}

TabularCheckEntryData TransformOneCheckEntry(PEGTransformer &transformer, ParseResult &pr) {
	// TabularCheckEntry <- TabularCheckNamePrefix? TabularCheckBody TabularRuleOpts? TabularWarnFlag?
	auto &lp = UnwrapTabularNode(pr).Cast<ListParseResult>();
	if (lp.GetChildren().size() < 4) {
		throw InternalException("anofox_tabular PEG TabularCheckEntry: expected 4 children, got %llu:\n%s",
		                        static_cast<unsigned long long>(lp.GetChildren().size()), lp.ToString());
	}
	auto e = BuildCheckEntryData(transformer, lp.GetChild(1));
	if (lp.Child<OptionalParseResult>(0).HasResult()) {
		auto &pfx = UnwrapTabularNode(lp.Child<OptionalParseResult>(0).GetResult()).Cast<ListParseResult>();
		e.check_name = IdStr(transformer.Transform<Identifier>(pfx, 0));
	}
	auto &rule_opts_opt = lp.Child<OptionalParseResult>(2);
	if (rule_opts_opt.HasResult()) {
		auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(rule_opts_opt.GetResult()));
		auto opt_prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
		vector<FunctionArgument> rule_opts;
		for (auto &op : opt_prs) {
			rule_opts.push_back(transformer.Transform<FunctionArgument>(op.get()));
		}
		ApplyRuleOptionsToEntry(e, rule_opts);
	}
	if (lp.Child<OptionalParseResult>(3).HasResult()) {
		e.monitor_only = true;
	}
	return e;
}

vector<TabularCheckEntryData> TransformCheckEntries(PEGTransformer &transformer, ParseResult &parens_pr) {
	auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(parens_pr));
	auto prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
	vector<TabularCheckEntryData> out;
	out.reserve(prs.size());
	for (auto &pr : prs) {
		out.push_back(TransformOneCheckEntry(transformer, pr.get()));
	}
	return out;
}

//===--------------------------------------------------------------------===//
// Inline SQL for TABULAR CHECK ON (<subquery>)
//===--------------------------------------------------------------------===//

// run_checks_spec reads a table by name, which a subquery does not have, so a suite over a subquery
// is generated here as SQL over one MATERIALIZED CTE. Values, status and messages are those of
// run_checks (anofox_check_suite.cpp). The column types are unknown while parsing: where run_checks
// looks them up, this SQL asks typeof() or reads the value through its text.

constexpr const char *CHECK_SOURCE = "__anofox_sub";
constexpr const char *SUBQUERY_NAME = "<subquery>";
constexpr const char *NUMERIC_TYPE_PATTERN =
    "^(U?(TINYINT|SMALLINT|INTEGER|BIGINT|HUGEINT)|FLOAT|DOUBLE|DECIMAL.*)$";
constexpr const char *TIME_TYPE_PATTERN = "^(DATE|VARCHAR|TIMESTAMP.*)$";
constexpr const char *NULL_TEXT = "CAST(NULL AS VARCHAR)";

static LogicalType TextType() {
	return LogicalType(LogicalTypeId::VARCHAR);
}

static string TypeMatchesSQL(const string &column_sql, const char *pattern) {
	return "regexp_matches(typeof(" + column_sql + "), " + QuoteLiteral(pattern) + ")";
}

//! The value of a date or timestamp column as a UTC TIMESTAMP, NULL for text that does not parse. The
//! text of a TIMESTAMP WITH TIME ZONE holds its offset, so the instant does not depend on the session.
static string InlineTimestampSQL(const string &column_sql) {
	return UtcTimestampSQL("CAST(" + column_sql + " AS VARCHAR)", TextType(), true);
}

static string InlineInfiniteSQL(const string &column_sql) {
	return InfiniteTimeSQL("CAST(" + column_sql + " AS VARCHAR)", TextType(), "TIMESTAMP");
}

//! The identifier column as text; a TIMESTAMP WITH TIME ZONE as its UTC instant (UtcTextSQL)
static string InlineIdentifierSQL(const string &column) {
	const string col = QuoteIdent(column);
	return "CASE WHEN typeof(" + col + ") = 'TIMESTAMP WITH TIME ZONE' THEN CAST(" + InlineTimestampSQL(col) +
	       " AS VARCHAR) || '+00' ELSE CAST(" + col + " AS VARCHAR) END";
}

//! Replace ${today}, ${yesterday} and ${today+N} / ${today-N} / ${yesterday-N} by the UTC date
static string SubstituteDateTokensInline(const string &text) {
	string out;
	size_t pos = 0;
	while (true) {
		const size_t start = text.find("${", pos);
		if (start == string::npos) {
			return out + text.substr(pos);
		}
		const size_t end = text.find('}', start);
		const string token = end == string::npos ? text.substr(start) : text.substr(start + 2, end - start - 2);
		int64_t offset = 0;
		string rest;
		bool valid = end != string::npos;
		if (StringUtil::StartsWith(token, "today")) {
			rest = token.substr(5);
		} else if (StringUtil::StartsWith(token, "yesterday")) {
			offset = -1;
			rest = token.substr(9);
		} else {
			valid = false;
		}
		if (valid && !rest.empty()) {
			valid = (rest[0] == '+' || rest[0] == '-') && rest.size() >= 2 && rest.size() <= 7 &&
			        rest.find_first_not_of("0123456789", 1) == string::npos;
			if (valid) {
				const int64_t days = std::stoll(rest.substr(1));
				offset += rest[0] == '+' ? days : -days;
			}
		}
		if (!valid) {
			throw ParserException("unknown token '%s' (supported: ${today}, ${yesterday}, ${today+N}, ${today-N}, "
			                      "${yesterday-N})",
			                      end == string::npos ? token : "${" + token + "}");
		}
		out += text.substr(pos, start - pos) + "(CAST(" + UtcNowSQL() + " AS DATE) + (" + std::to_string(offset) + "))";
		pos = end + 1;
	}
}

//! The filter as SQL: a row on which it is NULL or fails is left out
static string InlineFilterSQL(const string &filter_expr) {
	if (filter_expr.empty()) {
		return string();
	}
	auto expr = ParseDialectExpr(SubstituteDateTokensInline(filter_expr), "TABULAR CHECK", "filter");
	const string sql = expr->ToString();
	return SupportsTry(*expr) ? "COALESCE(TRY((" + sql + ")), FALSE)" : "COALESCE((" + sql + "), FALSE)";
}

static string InlineReferenceDateSQL(const TabularCheckEntryData &e) {
	if (e.reference_date.empty()) {
		return "NULL";
	}
	const string text = CleanDateLiteral(e.reference_date);
	if (StringUtil::StartsWith(text, "${")) {
		return ParseDialectExpr(SubstituteDateTokensInline(text), "TABULAR CHECK", "reference_date")->ToString();
	}
	return "DATE " + QuoteLiteral(ParseDateOption("TABULAR CHECK", "reference_date", text));
}

static string InlineReferenceTimeSQL(const TabularCheckEntryData &e) {
	if (e.reference_time.empty()) {
		return UtcNowSQL();
	}
	if (StringUtil::StartsWith(e.reference_time, "${")) {
		auto date = ParseDialectExpr(SubstituteDateTokensInline(e.reference_time), "TABULAR CHECK", "reference_time");
		return "CAST(" + date->ToString() + " AS TIMESTAMP)";
	}
	// A time without an offset is UTC, one with an offset is converted (the core casts, not ICU's)
	Value with_zone;
	Value utc;
	bool valid = false;
	try {
		valid = duckdb_compat::TryCastValue(Value(e.reference_time), LogicalType(LogicalTypeId::TIMESTAMP_TZ),
		                                    with_zone) &&
		        !with_zone.IsNull() &&
		        duckdb_compat::TryCastValue(with_zone, LogicalType(LogicalTypeId::TIMESTAMP), utc) && !utc.IsNull();
	} catch (const std::exception &) {
		valid = false;
	}
	if (!valid || StringUtil::Contains(utc.ToString(), "infinity")) {
		ThrowInvalidOption("TABULAR CHECK", "reference_time", e.reference_time,
		                   "expected a timestamp (YYYY-MM-DD[ HH:MM[:SS]][+HH[:MM]])");
	}
	return "TIMESTAMP " + QuoteLiteral(utc.ToString());
}

//! The parts of one check over the subquery, assembled by BuildInlineCheckSQL
struct InlineCheck {
	//! SELECT with the columns value [, identifier, samples, nonfinite_count, ...]
	string inner_sql;
	//! inner_sql computes lower_threshold and upper_threshold (metric_anomaly_iqr)
	bool computed_thresholds = false;
	bool has_samples = false;
	bool has_nonfinite_count = false;
	//! A NULL value fails (freshness: data without a timestamp is not known to be fresh)
	bool null_value_fails = false;
	string null_message_sql = "'No value to evaluate; check passed trivially'";
	//! With fail_on_empty, a NULL value fails with this message
	string null_on_empty_message_sql;
	//! SQL expressions over __c appended to the message
	vector<string> message_suffixes;
	//! The column whose type must match type_pattern, else the row of the check is an 'error' row
	string typed_column;
	const char *type_pattern = nullptr;
	string expected_type;
};

static string CountSuffixSQL(const string &count_column, const string &text) {
	return "CASE WHEN __c." + count_column + " > 0 THEN '; ' || CAST(__c." + count_column + " AS VARCHAR) || " +
	       QuoteLiteral(text) + " ELSE '' END";
}

static string AllowedArraySQL(const TabularCheckEntryData &e) {
	if (!e.has_allowed_values) {
		throw ParserException("%s requires allowed_values", e.check_type);
	}
	return "CAST(" + JoinQuotedList(e.allowed_values) + " AS VARCHAR[])";
}

//! The CTE __anofox_rows(d DATE, inf, has_d [, extra]) of a time-aware check over the rows it reads
static string InlineDatedRowsSQL(InlineCheck &check, const TabularCheckEntryData &e, const string &extra,
                                 const string &rows) {
	const string date_id = QuoteIdent(e.date_column);
	const string infinite = InlineInfiniteSQL(date_id);
	check.typed_column = e.date_column;
	check.type_pattern = TIME_TYPE_PATTERN;
	check.expected_type = "DATE, TIMESTAMP, TIMESTAMP WITH TIME ZONE or a VARCHAR holding dates";
	check.message_suffixes.push_back(
	    CountSuffixSQL("__skipped_dates", " row(s) skipped (" + e.date_column + " is not a date)"));
	check.message_suffixes.push_back(CountSuffixSQL("__infinite_dates", " row(s) with an infinite date ignored"));
	return "WITH __anofox_rows AS MATERIALIZED (SELECT CASE WHEN " + infinite + " THEN NULL ELSE CAST(" +
	       InlineTimestampSQL(date_id) + " AS DATE) END AS d, " + infinite + " AS inf, " + date_id +
	       " IS NOT NULL AS has_d" + extra + " FROM " + rows + "), ";
}

constexpr const char *SKIPPED_DATES_SQL =
    ", (SELECT COUNT(*) FROM __anofox_rows WHERE has_d AND NOT inf AND d IS NULL) AS __skipped_dates"
    ", (SELECT COUNT(*) FROM __anofox_rows WHERE inf) AS __infinite_dates";

static InlineCheck BuildInlineTimeCheck(const TabularCheckEntryData &e, const string &rows) {
	InlineCheck check;
	const string ref_sql = InlineReferenceDateSQL(e);
	const string ref_cte = "__anofox_ref AS (SELECT COALESCE(" + ref_sql + ", MAX(d)) AS ref_d FROM ";
	if (e.check_type == "rel_count_change") {
		const int64_t window_days = e.window_days.empty() ? 7 : ParseWindowDaysOption("TABULAR CHECK", e.window_days);
		const string counted = e.count_column.empty() ? "" : ", " + QuoteIdent(e.count_column) + " AS cc";
		check.inner_sql =
		    InlineDatedRowsSQL(check, e, counted, rows) + "__anofox_daily AS (SELECT d, " +
		    (counted.empty() ? "COUNT(*)" : "COUNT(DISTINCT cc)") +
		    " AS c FROM __anofox_rows WHERE d IS NOT NULL GROUP BY 1), " + ref_cte +
		    "__anofox_daily), __anofox_b AS (SELECT r.ref_d, (SELECT c FROM __anofox_daily WHERE d = r.ref_d) AS ref_c, " +
		    BuildRelCountBaselineSQL("r.ref_d", window_days, e.fill_missing_days) +
		    " FROM __anofox_ref r) SELECT CAST(CASE WHEN baseline_avg IS NULL OR baseline_avg = 0 THEN NULL "
		    "ELSE (COALESCE(ref_c, 0) - baseline_avg) / baseline_avg END AS DOUBLE) AS value" +
		    SKIPPED_DATES_SQL + " FROM __anofox_b";
		return check;
	}
	if (e.check_type == "metric_anomaly_iqr") {
		const int64_t window_days = e.window_days.empty() ? 30 : ParseWindowDaysOption("TABULAR CHECK", e.window_days);
		const string k = "CAST('" + DoubleLiteral(e.k.empty() ? 1.5 : ParseIqrFactorOption("TABULAR CHECK", e.k)) +
		                 "' AS DOUBLE)";
		// AVG over the finite values: NaN and Inf are no measurements
		const string metric = ", CAST(" + QuoteIdent(e.metric_column) + " AS DOUBLE) AS mv";
		check.null_on_empty_message_sql =
		    "'No metric value on ' || CAST(__c.__ref_d AS VARCHAR) || ' (fail_on_empty)'";
		check.inner_sql =
		    InlineDatedRowsSQL(check, e, metric, rows) +
		    "__anofox_daily AS (SELECT d, AVG(mv) FILTER (WHERE isfinite(mv)) AS m FROM __anofox_rows "
		    "WHERE d IS NOT NULL GROUP BY 1), " +
		    ref_cte +
		    "__anofox_daily), __anofox_w AS (SELECT m FROM __anofox_daily, __anofox_ref WHERE d < ref_d AND d >= ref_d - " +
		    std::to_string(window_days) +
		    "), __anofox_s AS (SELECT QUANTILE_CONT(m, 0.25) FILTER (WHERE isfinite(m)) AS q1, "
		    "QUANTILE_CONT(m, 0.75) FILTER (WHERE isfinite(m)) AS q3 FROM __anofox_w) "
		    "SELECT CAST((SELECT m FROM __anofox_daily WHERE d = ref.ref_d) AS DOUBLE) AS value, "
		    "CAST(s.q1 - " + k + " * (s.q3 - s.q1) AS DOUBLE) AS lower_threshold, "
		    "CAST(s.q3 + " + k + " * (s.q3 - s.q1) AS DOUBLE) AS upper_threshold, ref.ref_d AS __ref_d" +
		    SKIPPED_DATES_SQL + " FROM __anofox_s s, __anofox_ref ref";
		check.computed_thresholds = true;
		return check;
	}
	// rolling_values_in_set
	const int64_t window_days = e.window_days.empty() ? 7 : ParseWindowDaysOption("TABULAR CHECK", e.window_days);
	const string allowed = AllowedArraySQL(e);
	check.inner_sql = InlineDatedRowsSQL(check, e, ", CAST(" + QuoteIdent(e.column_name) + " AS VARCHAR) AS v", rows) +
	                  ref_cte +
	                  "__anofox_rows), __anofox_win AS (SELECT v FROM __anofox_rows, __anofox_ref WHERE v IS NOT NULL "
	                  "AND d > ref_d - " +
	                  std::to_string(window_days) +
	                  " AND d <= ref_d) SELECT CAST(SUM(CASE WHEN list_contains(" + allowed +
	                  ", v) THEN 1 ELSE 0 END) AS DOUBLE) / NULLIF(COUNT(*), 0) AS value" + SKIPPED_DATES_SQL +
	                  " FROM __anofox_win";
	return check;
}

static string InlineMatchRateSQL(const TabularCheckEntryData &e, const string &filter_sql) {
	if (e.left_keys.size() != e.right_keys.size()) {
		throw ParserException("match_rate must list the same number of columns on both sides");
	}
	vector<string> left_columns, right_columns, conditions, left_text, not_null, is_null;
	for (size_t i = 0; i < e.left_keys.size(); i++) {
		const string alias = "k" + std::to_string(i);
		const string left = QuoteIdent(e.left_keys[i]);
		left_columns.push_back(left + " AS " + alias);
		right_columns.push_back(QuoteIdent(e.right_keys[i]) + " AS " + alias);
		conditions.push_back("l." + alias + " = r." + alias);
		left_text.push_back("l." + alias);
		// A NULL key matches nothing: null_rate reports it, the rate leaves it out
		not_null.push_back(left + " IS NOT NULL");
		is_null.push_back(left + " IS NULL");
	}
	const string filter_and = filter_sql.empty() ? "" : "(" + filter_sql + ") AND ";
	const string source = string(" FROM ") + CHECK_SOURCE + " WHERE " + filter_and;
	return "SELECT CAST(COUNT(r.matched) AS DOUBLE) / NULLIF(COUNT(*), 0) AS value, " +
	       SampleAggregateSQL(KeyTextSQL(left_text), "r.matched IS NULL") + " AS samples, (SELECT COUNT(*)" + source +
	       "(" + StringUtil::Join(is_null, " OR ") + ")) AS __null_keys FROM (SELECT " +
	       StringUtil::Join(left_columns, ", ") + source + StringUtil::Join(not_null, " AND ") +
	       ") l LEFT JOIN (SELECT DISTINCT " + StringUtil::Join(right_columns, ", ") + ", 1 AS matched FROM " +
	       e.right_table_sql + ") r ON " + StringUtil::Join(conditions, " AND ");
}

static string InlineDuplicateCountSQL(const TabularCheckEntryData &e, const string &rows, const string &identifier_sql) {
	vector<string> keys;
	for (auto &column : e.duplicate_columns) {
		keys.push_back(QuoteIdent(column));
	}
	const string key_group = StringUtil::Join(keys, ", ");
	const string value = "CAST(" + BuildDuplicateCountExpr(e.duplicate_columns) + " AS DOUBLE) AS value";
	const string limit = std::to_string(SAMPLE_LIMIT);
	const string base = "WITH __anofox_base AS (SELECT * FROM " + rows + "), __anofox_dup AS (SELECT ";
	if (identifier_sql.empty()) {
		return base + KeyTextSQL(keys) + " AS k FROM __anofox_base GROUP BY " + key_group +
		       " HAVING COUNT(*) > 1) SELECT " + value + ", (SELECT min(k, " + limit +
		       ") FROM __anofox_dup) AS samples FROM __anofox_base";
	}
	return base + identifier_sql + " AS identifier, " + KeyTextSQL(keys) + " AS k FROM __anofox_base GROUP BY " +
	       identifier_sql + ", " + key_group + " HAVING COUNT(*) > 1), __anofox_v AS (SELECT " + identifier_sql +
	       " AS identifier, " + value +
	       " FROM __anofox_base GROUP BY 1) SELECT __anofox_v.identifier, __anofox_v.value, (SELECT min(k, " + limit +
	       ") FROM __anofox_dup WHERE __anofox_dup.identifier IS NOT DISTINCT FROM __anofox_v.identifier) AS samples "
	       "FROM __anofox_v";
}

//! The value of one check; `identifier_sql` and `filter_sql` are empty without BY and filter
static InlineCheck BuildInlineCheck(const TabularCheckEntryData &e, const string &identifier_sql,
                                    const string &filter_sql) {
	const string where = filter_sql.empty() ? "" : " WHERE (" + filter_sql + ")";
	const string &type = e.check_type;
	const string col = QuoteIdent(e.column_name);
	string rows = CHECK_SOURCE + where;
	if (type == "rel_count_change" || type == "metric_anomaly_iqr" || type == "rolling_values_in_set") {
		return BuildInlineTimeCheck(e, rows);
	}
	InlineCheck check;
	if (type == "match_rate") {
		check.inner_sql = InlineMatchRateSQL(e, filter_sql);
		check.has_samples = true;
		check.message_suffixes.push_back(CountSuffixSQL("__null_keys", " row(s) with a NULL key excluded"));
		return check;
	}
	if (type == "duplicate_count") {
		check.inner_sql = InlineDuplicateCountSQL(e, rows, identifier_sql);
		check.has_samples = true;
		return check;
	}
	if (type == "occurrence") {
		const string mode = e.mode.empty() ? "max" : ToLowerAscii(e.mode);
		if (mode != "max" && mode != "min") {
			ThrowInvalidOption("TABULAR CHECK", "mode", e.mode, "expected 'max' or 'min'");
		}
		check.inner_sql = "WITH __anofox_counts AS (SELECT CAST(" + col + " AS VARCHAR) AS v, COUNT(*) AS c FROM " +
		                  CHECK_SOURCE + " WHERE " + col + " IS NOT NULL" +
		                  (filter_sql.empty() ? "" : " AND (" + filter_sql + ")") + " GROUP BY 1) SELECT CAST(" + mode +
		                  "(c) AS DOUBLE) AS value FROM __anofox_counts";
		return check;
	}

	// One aggregate over the rows, per partition with BY
	string value;
	string columns;
	const string non_null_rate = " THEN 1 ELSE 0 END) AS DOUBLE) / NULLIF(COUNT(" + col + "), 0)";
	if (type == "volume") {
		value = "CAST(COUNT(*) AS DOUBLE)";
	} else if (type == "null_rate") {
		value = "COALESCE(CAST(SUM(CASE WHEN " + col + " IS NULL THEN 1 ELSE 0 END) AS DOUBLE) / NULLIF(COUNT(*), 0), 0.0)";
	} else if (type == "distinct_count") {
		value = "CAST(COUNT(DISTINCT " + col + ") AS DOUBLE)";
	} else if (type == "regex_match") {
		value = "CAST(SUM(CASE WHEN " + col + " IS NOT NULL AND regexp_matches(CAST(" + col + " AS VARCHAR), " +
		        QuoteLiteral(e.pattern) + ")" + non_null_rate;
	} else if (type == "values_in_set") {
		string in_set;
		if (e.has_allowed_expressions) {
			in_set = "CASE WHEN " + col + " IN (" + StringUtil::Join(e.allowed_expressions, ", ") +
			         ") THEN TRUE ELSE FALSE END";
			// A value the typed comparison cannot convert is not in the set
			in_set = e.supports_try ? "TRY(" + in_set + ")" : in_set;
		} else {
			in_set = "list_contains(" + AllowedArraySQL(e) + ", CAST(" + col + " AS VARCHAR))";
		}
		rows = "(SELECT *, " + in_set + " AS __anofox_in_set FROM " + rows + ") __src";
		value = "CAST(SUM(CASE WHEN " + col + " IS NOT NULL AND __anofox_in_set" + non_null_rate;
		columns = ", " +
		          SampleAggregateSQL("CAST(" + col + " AS VARCHAR)",
		                             col + " IS NOT NULL AND __anofox_in_set IS DISTINCT FROM TRUE") +
		          " AS samples";
		check.has_samples = true;
	} else if (type == "compliance") {
		// CASE and one use of the expression, as in run_checks: TRUE compliant, FALSE not (also for
		// NULL), NULL where the expression fails
		const string outcome = "CASE WHEN (" + e.expression + ") THEN TRUE ELSE FALSE END";
		rows = "(SELECT *, " + (e.supports_try ? "TRY(" + outcome + ")" : outcome) + " AS __anofox_outcome FROM " + rows +
		       ") __src";
		value = "CAST(SUM(CASE WHEN __anofox_outcome THEN 1 ELSE 0 END) AS DOUBLE) / NULLIF(COUNT(*), 0)";
		columns = ", COUNT(*) FILTER (WHERE __anofox_outcome IS NULL) AS __unevaluated";
		check.message_suffixes.push_back(
		    CountSuffixSQL("__unevaluated", " row(s) could not be evaluated (counted as non-compliant)"));
	} else if (type == "agg") {
		static const vector<string> AGGREGATES = {"avg", "min", "max", "sum", "median", "stddev"};
		if (std::find(AGGREGATES.begin(), AGGREGATES.end(), e.agg) == AGGREGATES.end()) {
			throw ParserException("agg must be one of avg, min, max, sum, median, stddev (got '%s')", e.agg);
		}
		// Aggregated in the column's own type (an exact DECIMAL sum), over the finite values
		const string number = "TRY_CAST(" + col + " AS DOUBLE)";
		const string nonfinite = BuildNonFiniteCountExpr(number);
		value = "CASE WHEN " + nonfinite + " > 0 THEN CAST('nan' AS DOUBLE) ELSE TRY_CAST(" + e.agg + "(" + col +
		        ") FILTER (WHERE isfinite(" + number + ")) AS DOUBLE) END";
		columns = ", " + nonfinite + " AS nonfinite_count";
		check.has_nonfinite_count = true;
		check.typed_column = e.column_name;
		check.type_pattern = NUMERIC_TYPE_PATTERN;
		check.expected_type = "a numeric column for agg";
	} else if (type == "freshness") {
		const string timestamp = InlineTimestampSQL(col);
		const string infinite = InlineInfiniteSQL(col);
		value = "CAST(EXTRACT(EPOCH FROM (" + InlineReferenceTimeSQL(e) + " - MAX(" + timestamp + ") FILTER (WHERE NOT " +
		        infinite + "))) AS DOUBLE)";
		columns = ", COUNT(*) FILTER (WHERE " + infinite + ") AS __infinite, COUNT(*) FILTER (WHERE " + col +
		          " IS NOT NULL AND (" + timestamp + ") IS NULL) AS __skipped_timestamps";
		check.message_suffixes.push_back(
		    CountSuffixSQL("__skipped_timestamps", " row(s) skipped (" + e.column_name + " is not a timestamp)"));
		check.message_suffixes.push_back(CountSuffixSQL("__infinite", " row(s) with an infinite timestamp ignored"));
		check.null_value_fails = true;
		check.null_message_sql = "CASE WHEN __c.__skipped_timestamps > 0 THEN 'No timestamp values found' ELSE "
		                         "'No timestamp values found (table is empty or column is all NULL)' END";
		check.typed_column = e.column_name;
		check.type_pattern = TIME_TYPE_PATTERN;
		check.expected_type = "DATE, TIMESTAMP, TIMESTAMP WITH TIME ZONE or a VARCHAR holding timestamps";
	} else {
		throw InternalException("TABULAR CHECK: check_type '%s' has no inline SQL", type);
	}
	check.inner_sql = "SELECT " + (identifier_sql.empty() ? "" : identifier_sql + " AS identifier, ") + value +
	                  " AS value" + columns + " FROM " + rows + (identifier_sql.empty() ? "" : " GROUP BY 1");
	return check;
}

static string TextOrNullSQL(const string &text) {
	return text.empty() ? string(NULL_TEXT) : QuoteLiteral(text);
}

//! One row of the run_checks result schema over `from_sql`, from the SQL of its varying columns
static string InlineResultRowSQL(const TabularCheckEntryData &e, const string &check_name, bool include_metadata,
                                 const string &identifier, const string &value, const string &lower,
                                 const string &upper, const string &status, const string &message,
                                 const string &from_sql) {
	return "SELECT " + UtcNowSQL() + " AS run_ts, " + QuoteLiteral(check_name) + " AS check_name, " +
	       QuoteLiteral(e.check_type) + " AS check_type, " + QuoteLiteral(SUBQUERY_NAME) + " AS table_name, " +
	       TextOrNullSQL(e.column_name) + " AS column_name, " + identifier + " AS identifier, " + value + " AS value, " +
	       lower + " AS lower_threshold, " + upper + " AS upper_threshold, " + status + " AS status, " + message +
	       " AS message" +
	       (include_metadata ? ", " + TextOrNullSQL(e.category) + " AS category, " + TextOrNullSQL(e.severity) +
	                               " AS severity"
	                         : string()) +
	       (from_sql.empty() ? string() : " FROM " + from_sql);
}

//! The rule options a check type reads, besides the ones every check takes
static vector<string> ApplicableRuleOptions(const string &check_type) {
	static const std::unordered_map<string, vector<string>> OPTIONS = {
	    {"values_in_set", {"allowed_values"}},
	    {"freshness", {"reference_time"}},
	    {"occurrence", {"mode"}},
	    {"rel_count_change", {"count_column", "window_days", "reference_date", "fill_missing_days"}},
	    {"metric_anomaly_iqr", {"window_days", "k", "reference_date"}},
	    {"rolling_values_in_set", {"allowed_values", "window_days", "reference_date"}},
	};
	auto entry = OPTIONS.find(check_type);
	return entry == OPTIONS.end() ? vector<string>() : entry->second;
}

//! The configuration errors run_checks reports for a check: options and bounds it cannot use
static void ValidateInlineCheck(const TabularCheckEntryData &e, const string &identifier_column) {
	static const vector<string> PARTITIONED = {"volume",        "null_rate",       "distinct_count", "regex_match",
	                                           "values_in_set", "duplicate_count", "agg",            "compliance",
	                                           "freshness"};
	static const vector<string> RATES = {"null_rate",  "regex_match", "values_in_set",
	                                     "compliance", "match_rate",  "rolling_values_in_set"};
	auto contains = [](const vector<string> &names, const string &name) {
		return std::find(names.begin(), names.end(), name) != names.end();
	};
	auto allowed = ApplicableRuleOptions(e.check_type);
	for (auto common : {"fail_on_empty", "category", "severity"}) {
		allowed.push_back(common);
	}
	for (auto &option : e.option_names) {
		if (!contains(allowed, option)) {
			throw ParserException("option '%s' does not apply to %s (valid options: %s)", option, e.check_type,
			                      StringUtil::Join(allowed, ", "));
		}
	}
	if (!identifier_column.empty() && !contains(PARTITIONED, e.check_type)) {
		throw ParserException("identifier_column is not supported for check_type '%s'", e.check_type);
	}
	if (e.has_lower && e.has_upper && e.lower > e.upper) {
		throw ParserException("lower_threshold (%s) must not be greater than upper_threshold (%s)",
		                      DoubleLiteral(e.lower), DoubleLiteral(e.upper));
	}
	if (contains(RATES, e.check_type)) {
		for (auto &bound : {std::make_pair(e.has_lower, e.lower), std::make_pair(e.has_upper, e.upper)}) {
			if (bound.first && !(bound.second >= 0 && bound.second <= 1)) {
				throw ParserException("a threshold must be between 0 and 1 for a %s check (got %s)", e.check_type,
				                      DoubleLiteral(bound.second));
			}
		}
	}
}

//! One check over the subquery in the run_checks result schema
static string BuildInlineCheckSQL(const TabularCheckEntryData &e, const string &check_name,
                                  const TabularSuiteOptions &suite) {
	ValidateInlineCheck(e, suite.identifier_column);
	const string filter_sql = InlineFilterSQL(suite.filter_expr);
	const string identifier_sql = suite.identifier_column.empty() ? "" : InlineIdentifierSQL(suite.identifier_column);
	const bool grouped = !identifier_sql.empty();
	const bool has_filter = !filter_sql.empty();
	const bool fail_on_empty = e.has_fail_on_empty ? e.fail_on_empty : suite.fail_on_empty;
	auto check = BuildInlineCheck(e, identifier_sql, filter_sql);

	const string literal_lower = DoubleThresholdSQL(e.has_lower ? Value::DOUBLE(e.lower) : Value());
	const string literal_upper = DoubleThresholdSQL(e.has_upper ? Value::DOUBLE(e.upper) : Value());
	string lower = check.computed_thresholds ? "__c.lower_threshold" : literal_lower;
	string upper = check.computed_thresholds ? "__c.upper_threshold" : literal_upper;
	const string fail_status = e.monitor_only ? "'warn'" : "'fail'";
	string null_status = check.null_value_fails ? fail_status : "'pass'";
	string null_message = check.null_message_sql;
	if (fail_on_empty && !check.null_on_empty_message_sql.empty()) {
		null_status = fail_status;
		null_message = check.null_on_empty_message_sql;
	}

	// An exclusive bound is violated by the bound itself too
	const string below_op = e.lower_exclusive ? " <= " : " < ";
	const string above_op = e.upper_exclusive ? " >= " : " > ";
	const string below = "(" + lower + " IS NOT NULL AND __c.value" + below_op + lower + ")";
	const string above = "(" + upper + " IS NOT NULL AND __c.value" + above_op + upper + ")";
	const string unit = e.check_type == "freshness" ? " || ' seconds'" : "";
	const string value_text = RoundedNumberSQL("__c.value") + unit;
	const string value_prefix = "'" + e.check_type + " value ' || " + value_text;
	const string samples = check.has_samples ? " || " + SamplesSuffixSQL("__c.samples") : "";
	auto violation = [&](const string &op, const char *name, const string &bound) {
		return value_prefix + " || ' violates thresholds (' || " + value_text + " || '" + op + name + " ' || " +
		       RoundedNumberSQL(bound) + unit + " || ')'" + samples;
	};
	const bool monitor = !check.computed_thresholds && !e.has_lower && !e.has_upper;
	const string within = value_prefix + (monitor ? " || ': no thresholds configured (monitor)'"
	                                              : " || ' is within thresholds'");
	string nan_message = "'" + e.check_type + " value is NaN'";
	if (check.has_nonfinite_count) {
		nan_message += " || ': the column contains ' || CAST(__c.nonfinite_count AS VARCHAR) || ' NaN/Inf value(s)'";
	}

	string value = "__c.value";
	string status = "CASE WHEN __c.value IS NULL THEN " + null_status + " WHEN isnan(__c.value) THEN " + fail_status +
	                " WHEN " + below + " OR " + above + " THEN " + fail_status + " ELSE 'pass' END";
	string message = "(CASE WHEN __c.value IS NULL THEN " + null_message + " WHEN isnan(__c.value) THEN " + nan_message +
	                 " WHEN " + below + " THEN " + violation(below_op, "lower", lower) + " WHEN " + above + " THEN " +
	                 violation(above_op, "upper", upper) + " ELSE " + within + " END)";
	for (auto &suffix : check.message_suffixes) {
		message += " || " + suffix;
	}

	// __kept: the rows the check evaluates, __total: the rows the filter saw; per partition with BY
	auto counts = [&](const string &partition) {
		auto count = [&](bool filtered) {
			vector<string> conditions;
			if (filtered) {
				conditions.push_back("(" + filter_sql + ")");
			}
			if (!partition.empty()) {
				conditions.push_back(identifier_sql + " IS NOT DISTINCT FROM " + partition);
			}
			return string("(SELECT COUNT(*) FROM ") + CHECK_SOURCE +
			       (conditions.empty() ? "" : " WHERE " + StringUtil::Join(conditions, " AND ")) + ")";
		};
		return count(has_filter) + " AS __kept" + (has_filter ? ", " + count(false) + " AS __total" : "");
	};
	const bool needs_counts = has_filter || fail_on_empty;
	const string filter_suffix = has_filter ? " || '; filter matched ' || CAST(__c.__kept AS VARCHAR) || '/' || "
	                                          "CAST(__c.__total AS VARCHAR) || ' rows'"
	                                        : "";
	const string empty_message =
	    has_filter ? "'No rows to evaluate: filter matched 0/' || CAST(__c.__total AS VARCHAR) || ' rows (fail_on_empty)'"
	               : QuoteLiteral(string("No rows to evaluate: table '") + SUBQUERY_NAME + "' is empty (fail_on_empty)");
	message += filter_suffix;
	if (fail_on_empty) {
		value = "CASE WHEN __c.__kept = 0 THEN NULL ELSE " + value + " END";
		status = "CASE WHEN __c.__kept = 0 THEN " + fail_status + " ELSE " + status + " END";
		message = "CASE WHEN __c.__kept = 0 THEN " + empty_message + " ELSE " + message + " END";
	}
	string added = needs_counts ? ", " + counts(grouped ? "__i.identifier" : "") : "";
	if (check.type_pattern) {
		const string column = QuoteIdent(check.typed_column);
		added += ", (SELECT CASE WHEN " + TypeMatchesSQL(column, check.type_pattern) + " THEN NULL ELSE " +
		         QuoteLiteral("check '" + check_name + "' (" + e.check_type + ") cannot run: column '" +
		                      check.typed_column + "' has type ") +
		         " || typeof(" + column + ") || " + QuoteLiteral("; expected " + check.expected_type) + " END FROM " +
		         CHECK_SOURCE + " LIMIT 1) AS __type_error";
		auto unless_error = [](const string &sql) {
			return "CASE WHEN __c.__type_error IS NOT NULL THEN NULL ELSE " + sql + " END";
		};
		value = unless_error(value);
		lower = unless_error(lower);
		upper = unless_error(upper);
		status = "CASE WHEN __c.__type_error IS NOT NULL THEN 'error' ELSE " + status + " END";
		message = "CASE WHEN __c.__type_error IS NOT NULL THEN __c.__type_error ELSE " + message + " END";
	}
	string sql = InlineResultRowSQL(e, check_name, suite.include_metadata, grouped ? "__c.identifier" : NULL_TEXT, value,
	                                lower, upper, status, message,
	                                "(SELECT __i.*" + added + " FROM (" + check.inner_sql + ") __i) __c");
	if (grouped && needs_counts) {
		// A partitioned check has no partition when no row is left: one row still reports it
		sql += " UNION ALL " +
		       InlineResultRowSQL(e, check_name, suite.include_metadata, NULL_TEXT, "CAST(NULL AS DOUBLE)",
		                          literal_lower, literal_upper,
		                          fail_on_empty || check.null_value_fails ? fail_status : "'pass'",
		                          fail_on_empty ? empty_message
		                                        : (check.null_value_fails
		                                               ? "'No timestamp values found (table is empty or column is all NULL)'"
		                                               : "'No value to evaluate; check passed trivially'") +
		                                              filter_suffix,
		                          "(SELECT " + counts("") + ") __c WHERE __c.__kept = 0");
	}
	return sql;
}

//===--------------------------------------------------------------------===//
// Statement Transformers (SelectAtom & DescribeStatement)
//===--------------------------------------------------------------------===//

//! The rules of a suite that cannot give a verdict on the whole source
static void ValidateSuiteEntries(const vector<TabularCheckEntryData> &entries) {
	for (const auto &e : entries) {
		if (!e.start_date.empty() || !e.end_date.empty()) {
			throw ParserException(
			    "TABULAR CHECK: option '%s' does not apply to a suite, which gives one verdict per rule; use TABULAR "
			    "CHECK EVENTS ON <table> (%s ...) to check a range of days",
			    e.start_date.empty() ? "end_date" : "start_date", e.check_type);
		}
		if (e.is_row_rule && e.check_type == "not_null") {
			throw ParserException(
			    "TABULAR CHECK: not_null(%s) is a row-level rule; add ON VIOLATION TAG | DROP | QUARANTINE or use "
			    "null_rate(%s) <= 0",
			    e.column_name, e.column_name);
		}
		// Without a threshold the suite would only record the rate and always pass
		if (e.is_row_rule && !e.has_lower && !e.has_upper && !e.monitor_only) {
			string rule = AutoCheckName(e);
			if (e.check_name.empty() && !e.expression.empty()) {
				rule = e.expression;
			}
			throw ParserException(
			    "TABULAR CHECK: rule '%s' has no threshold bound in suite mode; add a bound such as '>= 1.0' (a plain "
			    "expression needs EXPECT(<expression>) >= 1.0), append WARN to monitor without failing, or add ON "
			    "VIOLATION TAG | DROP | QUARANTINE",
			    rule);
		}
	}
}

unique_ptr<SelectStatement> BuildCheckSuiteStmt(const string &table_name, bool is_sql,
                                                const vector<FunctionArgument> &suite_opts,
                                                const vector<TabularCheckEntryData> &entries) {
	ValidateSuiteEntries(entries);
	const auto suite = ParseSuiteOptions(suite_opts, entries);
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(SerializeCheckSpecsJson(table_name, entries, suite)));
	if (suite.include_metadata) {
		args.push_back(NamedArg("include_metadata", ParseStandardExpr("true")));
	}
	return MakeTableFunctionSelect("anofox_tab_run_checks_spec", std::move(args), is_sql);
}

//! A suite over a subquery, with the result of run_checks_spec (see BuildInlineCheckSQL)
unique_ptr<SelectStatement> BuildCheckSuiteSubqueryStmt(const string &inner_sql, bool is_sql,
                                                        const vector<FunctionArgument> &suite_opts,
                                                        const vector<TabularCheckEntryData> &entries) {
	for (const auto &e : entries) {
		if (e.check_type == "schema_check" || e.check_type == "semantic_check") {
			throw ParserException("TABULAR CHECK on a subquery does not support '%s'; materialize as a TEMP table",
			                      e.check_type);
		}
	}
	ValidateSuiteEntries(entries);
	const auto suite = ParseSuiteOptions(suite_opts, entries);
	const auto names = NumberedCheckNames(entries);
	vector<string> branches;
	branches.reserve(entries.size());
	for (size_t i = 0; i < entries.size(); i++) {
		string row;
		try {
			row = BuildInlineCheckSQL(entries[i], names[i], suite);
		} catch (const std::exception &ex) {
			// As in run_checks a check that is misconfigured is an 'error' row and the others still run
			const string cause = ParseFailureCause(ex);
			AnofoxTrace(AnofoxLogLevel::Warn, "peg: TABULAR CHECK: check '" + names[i] + "' cannot run: " + cause);
			const string null_double = "CAST(NULL AS DOUBLE)";
			row = InlineResultRowSQL(entries[i], names[i], suite.include_metadata, NULL_TEXT, null_double, null_double,
			                         null_double, "'error'",
			                         QuoteLiteral("check '" + names[i] + "' (" + entries[i].check_type +
			                                      ") cannot run: " + cause),
			                         "");
		}
		branches.push_back("(" + row + ")");
	}
	// The outer SELECT takes the CTEs and the ORDER BY of the statement the dialect form is part of
	const string sql = string("SELECT * FROM (WITH ") + CHECK_SOURCE + " AS MATERIALIZED (" + inner_sql +
	                   ") SELECT * FROM (" + StringUtil::Join(branches, " UNION ALL ") +
	                   ") AS __anofox_suite ORDER BY check_name NULLS LAST, identifier NULLS LAST) AS __anofox_checks";
	return MaybeWrapSql(ParseDialectSelect(sql, "TABULAR CHECK", "TABULAR CHECK"), is_sql);
}

unique_ptr<SelectStatement> BuildCheckViolationStmt(const string &source_sql, bool is_sql,
                                                    const vector<TabularCheckEntryData> &entries,
                                                    const string &mode_upper) {
	if (entries.empty()) {
		throw ParserException("TABULAR CHECK ... ON VIOLATION requires at least one row-level rule");
	}
	vector<string> wrapped_preds;
	vector<string> failed_cases;
	for (size_t i = 0; i < entries.size(); i++) {
		const auto &e = entries[i];
		if (IsDatasetOnlyCheckType(e.check_type)) {
			throw ParserException(
			    "TABULAR CHECK ... ON VIOLATION only supports row-level rules; dataset rule '%s' cannot filter rows",
			    e.check_type);
		}
		if (e.monitor_only || e.has_lower || e.has_upper) {
			throw ParserException(
			    "TABULAR CHECK ... ON VIOLATION: rule '%s' has a threshold bound or WARN, which apply to a whole table; "
			    "remove them to test each row, or run the rule as a suite without ON VIOLATION",
			    e.check_name.empty() ? e.check_type : e.check_name);
		}
		string pred = e.row_pred_sql.empty() ? e.expression : e.row_pred_sql;
		if (pred.empty()) {
			throw ParserException("TABULAR CHECK ... ON VIOLATION: rule '%s' cannot be evaluated per row",
			                      e.check_type);
		}
		string name = e.check_name.empty() ? ("rule_" + std::to_string(i + 1)) : e.check_name;
		string safe_pred = "COALESCE(CAST((" + pred + ") AS BOOLEAN), FALSE)";
		wrapped_preds.push_back(safe_pred);
		failed_cases.push_back("CASE WHEN NOT " + safe_pred + " THEN " + QuoteLiteral(name) + " END");
	}

	const string all_pass = "(" + StringUtil::Join(wrapped_preds, " AND ") + ")";
	const string failed_list =
	    "list_filter([" + StringUtil::Join(failed_cases, ", ") + "], lambda x: x IS NOT NULL)";

	string sql;
	if (mode_upper == "DROP") {
		sql = "SELECT * FROM " + source_sql + " WHERE " + all_pass;
	} else if (mode_upper == "TAG") {
		// Each rule is evaluated once per row: with a second evaluation for _check_passed, a volatile
		// rule (random() > 0.5) could contradict _failed_checks
		sql = "SELECT __anofox_tag.* EXCLUDE (__anofox_failed_checks), "
		      "len(__anofox_failed_checks) = 0 AS _check_passed, "
		      "__anofox_failed_checks AS _failed_checks "
		      "FROM (SELECT *, " +
		      failed_list + " AS __anofox_failed_checks FROM " + source_sql + ") AS __anofox_tag";
	} else if (mode_upper == "QUARANTINE") {
		// The rows are selected by the rules, not by _failed_checks: the source may already have a
		// column of that name (the output of ON VIOLATION TAG)
		sql = "SELECT *, " + failed_list + " AS _failed_checks FROM " + source_sql + " WHERE NOT " + all_pass;
	} else {
		throw ParserException("TABULAR CHECK ... ON VIOLATION: expected TAG, DROP, or QUARANTINE (got '%s')",
		                      mode_upper);
	}
	return MaybeWrapSql(ParseDialectSelect(sql, "TABULAR CHECK", "TABULAR CHECK"), is_sql);
}

arena_ptr<TransformResultValue> TransformTabularCheckSuiteExpr(PEGTransformer &transformer,
                                                               ParseResult &parse_result) {
	auto &lp = parse_result.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	auto suite_opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(5));
	auto entries = TransformCheckEntries(transformer, lp.GetChild(6));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(BuildCheckSuiteStmt(tbl, is_sql, suite_opts, entries));
}

arena_ptr<TransformProcess> TransformTabularCheckSuiteProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularCheckSuiteExpr);
}

arena_ptr<TransformResultValue> TransformTabularCheckSuiteSubqueryExpr(PEGTransformer &transformer,
                                                                       ParseResult &parse_result) {
	auto &lp = parse_result.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	auto inner_stmt = TransformSubquerySource(transformer, lp.GetChild(4));
	auto suite_opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(5));
	auto entries = TransformCheckEntries(transformer, lp.GetChild(6));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildCheckSuiteSubqueryStmt(inner_stmt->ToString(), is_sql, suite_opts, entries));
}

arena_ptr<TransformProcess> TransformTabularCheckSuiteSubqueryProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularCheckSuiteSubqueryExpr);
}

//! The options and bounds one check type takes in TABULAR CHECK EVENTS
static void ValidateEventsEntry(const TabularCheckEntryData &e) {
	const char *verb = "TABULAR CHECK EVENTS";
	vector<string> allowed;
	string rule = e.check_type;
	bool takes_lower = true;
	bool takes_upper = true;
	if (e.check_type == "rel_count_change") {
		allowed = {"window_days", "count_column", "reference_date", "start_date", "end_date", "fill_missing_days"};
	} else if (e.check_type == "metric_anomaly_iqr") {
		allowed = {"window_days", "k", "mode", "reference_date", "start_date", "end_date"};
		takes_lower = false;
		takes_upper = false;
	} else if (e.check_type == "rolling_values_in_set") {
		rule = "rolling_values";
		allowed = {"window_days", "allowed_values", "reference_date", "start_date", "end_date"};
		takes_upper = false;
	} else {
		throw ParserException(
		    "TABULAR CHECK EVENTS only supports rel_count_change, metric_anomaly_iqr, and rolling_values (got '%s')",
		    e.check_type);
	}
	for (auto &option : e.option_names) {
		if (std::find(allowed.begin(), allowed.end(), option) == allowed.end()) {
			throw ParserException("%s: option '%s' does not apply to %s (supported: %s; inspect generated SQL with "
			                      "%s SQL ...)",
			                      verb, option, rule, StringUtil::Join(allowed, ", "), verb);
		}
	}
	if (e.monitor_only) {
		throw ParserException("%s: WARN does not apply to %s; the events have no status", verb, rule);
	}
	if (e.has_lower && !takes_lower) {
		throw ParserException("%s: %s takes no bounds; its thresholds are computed from the window (options k and mode)",
		                      verb, rule);
	}
	if (e.has_upper && !takes_upper) {
		throw ParserException("%s: %s takes %s", verb, rule,
		                      takes_lower ? "a lower bound only, such as >= 0.95"
		                                  : "no bounds; its thresholds are computed from the window (options k and mode)");
	}
	if (e.has_lower && e.has_upper && e.lower > e.upper) {
		throw ParserException("%s: the lower bound %s of %s is greater than the upper bound %s", verb,
		                      DoubleLiteral(e.lower), rule, DoubleLiteral(e.upper));
	}
	if (e.check_type == "rolling_values_in_set" && !e.has_allowed_values) {
		throw ParserException("%s: rolling_values requires the option allowed_values, such as (allowed_values := "
		                      "['a', 'b'])",
		                      verb);
	}
}

arena_ptr<TransformResultValue> TransformTabularCheckEventsExpr(PEGTransformer &transformer,
                                                                ParseResult &parse_result) {
	auto &lp = parse_result.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	auto entries = TransformCheckEntries(transformer, lp.GetChild(6));
	if (entries.size() != 1) {
		throw ParserException("TABULAR CHECK EVENTS expects exactly one time-aware check rule");
	}
	const auto &e = entries[0];
	if (e.lower_exclusive || e.upper_exclusive) {
		throw ParserException("TABULAR CHECK EVENTS takes inclusive bounds only; use '%s' instead of '%s'",
		                      e.lower_exclusive ? ">=" : "<=", e.lower_exclusive ? ">" : "<");
	}
	ValidateEventsEntry(e);
	const char *verb = "TABULAR CHECK EVENTS";
	string fn_name;
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));

	auto date_expr = [&](const char *name, const string &raw) {
		return ParseStandardExpr("DATE " + QuoteLiteral(ParseDateOption(verb, name, CleanDateLiteral(raw))));
	};
	auto push_date_opt = [&](const char *name, const string &raw) {
		if (!raw.empty()) {
			args.push_back(NamedArg(name, date_expr(name, raw)));
		}
	};
	auto window_expr = [&](int64_t default_days) {
		return ParseStandardExpr(
		    std::to_string(e.window_days.empty() ? default_days : ParseWindowDaysOption(verb, e.window_days)));
	};
	auto bound_expr = [&](bool has_bound, double bound, const char *default_bound) {
		return ParseStandardExpr(has_bound ? DoubleLiteral(bound) : string(default_bound));
	};

	if (e.check_type == "rel_count_change") {
		fn_name = "anofox_tab_rel_count_change_events";
		args.emplace_back(ConstantExpression::String(e.date_column));
		args.emplace_back(e.count_column.empty() ? duckdb_compat::ParsedConstant(Value())
		                                         : ConstantExpression::String(e.count_column));
		args.emplace_back(window_expr(7));
		args.emplace_back(bound_expr(e.has_lower, e.lower, "-0.5"));
		args.emplace_back(bound_expr(e.has_upper, e.upper, "0.5"));
		if (!e.reference_date.empty()) {
			args.emplace_back(date_expr("reference_date", e.reference_date));
		}
		if (e.has_fill_missing_days) {
			args.push_back(NamedArg("fill_missing_days", ParseStandardExpr(e.fill_missing_days ? "true" : "false")));
		}
	} else if (e.check_type == "metric_anomaly_iqr") {
		fn_name = "anofox_tab_metric_anomaly_iqr_events";
		args.emplace_back(ConstantExpression::String(e.date_column));
		args.emplace_back(e.metric_column.empty() ? duckdb_compat::ParsedConstant(Value())
		                                          : ConstantExpression::String(e.metric_column));
		args.emplace_back(window_expr(30));
		args.emplace_back(ParseStandardExpr(e.k.empty() ? "1.5" : DoubleLiteral(ParseIqrFactorOption(verb, e.k))));
		const string mode = e.mode.empty() ? "both" : ToLowerAscii(e.mode);
		if (mode != "both" && mode != "upper" && mode != "lower") {
			ThrowInvalidOption(verb, "mode", e.mode, "expected 'both', 'upper' or 'lower'");
		}
		args.emplace_back(ConstantExpression::String(mode));
		if (!e.reference_date.empty()) {
			args.emplace_back(date_expr("reference_date", e.reference_date));
		}
	} else {
		fn_name = "anofox_tab_rolling_values_in_set_events";
		args.emplace_back(ConstantExpression::String(e.column_name));
		args.emplace_back(ParseStandardExpr(JoinQuotedList(e.allowed_values)));
		args.emplace_back(ConstantExpression::String(e.date_column));
		args.emplace_back(window_expr(7));
		args.emplace_back(bound_expr(e.has_lower, e.lower, "1.0"));
		if (!e.reference_date.empty()) {
			args.emplace_back(date_expr("reference_date", e.reference_date));
		}
	}
	push_date_opt("start_date", e.start_date);
	push_date_opt("end_date", e.end_date);
	return transformer.MakeResult<unique_ptr<SelectStatement>>(MakeTableFunctionSelect(fn_name, std::move(args), is_sql));
}

arena_ptr<TransformProcess> TransformTabularCheckEventsProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularCheckEventsExpr);
}

arena_ptr<TransformResultValue> TransformTabularCheckViolationTableExpr(PEGTransformer &transformer,
                                                                        ParseResult &parse_result) {
	auto &lp = parse_result.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string tbl = QualifiedNameToSql(transformer.Transform<QualifiedName>(lp, 4));
	auto entries = TransformCheckEntries(transformer, lp.GetChild(5));
	const string mode = StringUtil::Upper(IdStr(transformer.Transform<Identifier>(lp, 8)));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(BuildCheckViolationStmt(tbl, is_sql, entries, mode));
}

arena_ptr<TransformProcess> TransformTabularCheckViolationTableProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularCheckViolationTableExpr);
}

arena_ptr<TransformResultValue> TransformTabularCheckViolationSubqueryExpr(PEGTransformer &transformer,
                                                                           ParseResult &parse_result) {
	auto &lp = parse_result.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	auto &inner_stmt_pr = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(lp.GetChild(4)));
	auto inner_stmt = transformer.Transform<unique_ptr<SelectStatement>>(inner_stmt_pr);
	auto entries = TransformCheckEntries(transformer, lp.GetChild(5));
	const string mode = StringUtil::Upper(IdStr(transformer.Transform<Identifier>(lp, 8)));
	const string src = "(" + inner_stmt->ToString() + ") AS __anofox_src";
	return transformer.MakeResult<unique_ptr<SelectStatement>>(BuildCheckViolationStmt(src, is_sql, entries, mode));
}

arena_ptr<TransformProcess> TransformTabularCheckViolationSubqueryProcess(PEGTransformer &transformer,
                                                                          ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr,
	                                                         TransformTabularCheckViolationSubqueryExpr);
}

// --- TABULAR MASK / SCAN PII / AUDIT PII ------------------------------------

static string BuildMaskEntrySql(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = UnwrapTabularNode(pr).Cast<ListParseResult>();
	const idx_t n = lp.GetChildren().size();
	if (n == 5) {
		const string col = IdStr(transformer.Transform<Identifier>(lp, 0));
		const string qcol = QuoteIdent(col);
		const string pii_type = IdStr(transformer.Transform<Identifier>(lp, 2));
		const string strategy = IdStr(transformer.Transform<Identifier>(lp, 4));
		return "anofox_tab_pii_mask_value(" + qcol + ", " + QuoteLiteral(pii_type) + ", " + QuoteLiteral(strategy) +
		       ") AS " + qcol;
	}
	if (n == 4) {
		const string col = IdStr(transformer.Transform<Identifier>(lp, 0));
		const string qcol = QuoteIdent(col);
		auto types = TransformIdentList(transformer, lp.GetChild(1));
		const string strategy = IdStr(transformer.Transform<Identifier>(lp, 3));
		return "anofox_tab_pii_mask(" + qcol + ", " + QuoteLiteral(strategy) + ", " + JoinQuotedList(types) + ") AS " +
		       qcol;
	}
	const string col = IdStr(transformer.Transform<Identifier>(lp, 0));
	const string qcol = QuoteIdent(col);
	const string strategy = IdStr(transformer.Transform<Identifier>(lp, 2));
	return "anofox_tab_pii_mask(" + qcol + ", " + QuoteLiteral(strategy) + ") AS " + qcol;
}

static unique_ptr<SelectStatement> BuildTabularMaskStmt(PEGTransformer &transformer, ListParseResult &lp,
                                                        const string &src_sql) {
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(lp.GetChild(5)));
	auto entry_prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
	vector<string> replacements;
	replacements.reserve(entry_prs.size());
	for (auto &ep : entry_prs) {
		replacements.push_back(BuildMaskEntrySql(transformer, ep.get()));
	}
	const string sql = "SELECT * REPLACE (" + StringUtil::Join(replacements, ", ") + ") FROM " + src_sql;
	return MaybeWrapSql(ParseDialectSelect(sql, "TABULAR MASK", "TABULAR MASK"), is_sql);
}

arena_ptr<TransformResultValue> TransformTabularMaskTableExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const string tbl = QualifiedNameToSql(transformer.Transform<QualifiedName>(lp, 4));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(BuildTabularMaskStmt(transformer, lp, tbl));
}
arena_ptr<TransformProcess> TransformTabularMaskTableProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMaskTableExpr);
}

arena_ptr<TransformResultValue> TransformTabularMaskSubqueryExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto &inner_pr = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(lp.GetChild(4)));
	auto inner_stmt = transformer.Transform<unique_ptr<SelectStatement>>(inner_pr);
	const string src = "(" + inner_stmt->ToString() + ") AS __anofox_src";
	return transformer.MakeResult<unique_ptr<SelectStatement>>(BuildTabularMaskStmt(transformer, lp, src));
}
arena_ptr<TransformProcess> TransformTabularMaskSubqueryProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMaskSubqueryExpr);
}

//! The column of BY <column>, empty without the clause
static string TransformOptByClause(PEGTransformer &transformer, OptionalParseResult &by_opt) {
	if (!by_opt.HasResult()) {
		return string();
	}
	auto &by_lp = UnwrapTabularNode(by_opt.GetResult()).Cast<ListParseResult>();
	return IdStr(transformer.Transform<Identifier>(by_lp, 1));
}

//! SCAN PII / AUDIT PII ON (<subquery>): the *_query function reads the subquery as its TABLE argument
static unique_ptr<SelectStatement> BuildPiiSubqueryStmt(PEGTransformer &transformer, ListParseResult &lp,
                                                        const char *function_name, const string &id_col) {
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	vector<FunctionArgument> args;
	args.push_back(SubqueryArg(TransformSubquerySource(transformer, lp.GetChild(5))));
	auto cols = TransformOptIdentList(transformer, lp.Child<OptionalParseResult>(6));
	if (!cols.empty()) {
		args.push_back(NamedArg("columns", ParseStandardExpr(JoinQuotedList(cols))));
	}
	if (!id_col.empty()) {
		args.push_back(NamedStrArg("id_column", id_col));
	}
	return MakeTableFunctionSelect(function_name, std::move(args), is_sql);
}

arena_ptr<TransformResultValue> TransformTabularScanPiiSubqueryExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildPiiSubqueryStmt(transformer, lp, "anofox_tab_pii_scan_query", ""));
}
arena_ptr<TransformProcess> TransformTabularScanPiiSubqueryProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularScanPiiSubqueryExpr);
}

arena_ptr<TransformResultValue> TransformTabularAuditPiiSubqueryExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const string id_col = TransformOptByClause(transformer, lp.Child<OptionalParseResult>(7));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildPiiSubqueryStmt(transformer, lp, "anofox_tab_pii_audit_query", id_col));
}
arena_ptr<TransformProcess> TransformTabularAuditPiiSubqueryProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularAuditPiiSubqueryExpr);
}

arena_ptr<TransformResultValue> TransformTabularScanPiiExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	auto cols = TransformOptIdentList(transformer, lp.Child<OptionalParseResult>(6));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	if (!cols.empty()) {
		args.push_back(NamedStrArg("columns", JoinColumnList(cols, ",")));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_pii_scan_table", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularScanPiiProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularScanPiiExpr);
}

arena_ptr<TransformResultValue> TransformTabularAuditPiiExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	auto cols = TransformOptIdentList(transformer, lp.Child<OptionalParseResult>(6));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	if (!cols.empty()) {
		args.push_back(NamedStrArg("columns", JoinColumnList(cols, ",")));
	}
	const string id_col = TransformOptByClause(transformer, lp.Child<OptionalParseResult>(7));
	if (!id_col.empty()) {
		args.push_back(NamedStrArg("id_column", id_col));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_pii_audit_table", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularAuditPiiProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularAuditPiiExpr);
}

// --- TABULAR EXTRACT --------------------------------------------------------

static void ValidateExtractOptions(const vector<FunctionArgument> &opts) {
	ValidateAllowedWithOptions("TABULAR EXTRACT", opts, {"threshold", "model"});
	ValidateOptionLiterals("TABULAR EXTRACT", opts, {}, {"threshold"});
}

static unique_ptr<SelectStatement> BuildTabularExtractStmt(const vector<string> &labels, const string &source_sql,
                                                           const string &col_name, bool as_spans, bool is_sql,
                                                           const vector<FunctionArgument> &opts) {
	ValidateExtractOptions(opts);
	const string call_sql = "anofox_tab_text_extract(" + QuoteIdent(col_name) + ", " + JoinQuotedList(labels) +
	                        FormatNamedArgsTail(opts) + ") AS __anofox_spans";
	const string base = "(SELECT *, " + call_sql + " FROM " + source_sql + ") AS __src";
	string sql;
	if (as_spans) {
		sql = "SELECT __src.* EXCLUDE (__anofox_spans), "
		      "__span.type, __span.text, __span.start_pos, __span.end_pos, __span.confidence "
		      "FROM " +
		      base + ", UNNEST(__src.__anofox_spans) AS __u(__span)";
	} else {
		vector<string> proj;
		proj.push_back("__src.* EXCLUDE (__anofox_spans)");
		for (const auto &label : labels) {
			proj.push_back("list_extract(list_transform(list_reverse_sort(list_transform("
			               "list_filter(__anofox_spans, lambda s: s.type = " +
			               QuoteLiteral(label) +
			               "), lambda s: {'c': s.confidence, 'p': -s.start_pos, 't': s.text})), "
			               "lambda x: x.t), 1) AS " +
			               QuoteIdent(label));
		}
		sql = "SELECT " + StringUtil::Join(proj, ", ") + " FROM " + base;
	}
	return MaybeWrapSql(ParseDialectSelect(sql, "TABULAR EXTRACT", "TABULAR EXTRACT"), is_sql);
}

static bool ParseExtractAsSpans(OptionalParseResult &mode_opt) {
	if (!mode_opt.HasResult()) {
		return false; // default: AS COLUMNS
	}
	auto &lp = UnwrapTabularNode(mode_opt.GetResult()).Cast<ListParseResult>();
	return ExtractFirstToken(lp.GetChild(1)) == "SPANS";
}

arena_ptr<TransformResultValue> TransformTabularExtractTableExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	auto labels = TransformIdentList(transformer, lp.GetChild(3));
	auto qn = transformer.Transform<QualifiedName>(lp, 5);
	if (qn.Schema().empty() && qn.Catalog().empty()) {
		throw ParserException("TABULAR EXTRACT FROM requires <table>.<column> (got '%s')", IdStr(qn.Name()));
	}
	// The last part is the column: <table>.<column> arrives as schema.name
	string src_tbl;
	if (!qn.Catalog().empty()) {
		src_tbl += QuoteIdent(IdStr(qn.Catalog())) + ".";
	}
	src_tbl += QuoteIdent(IdStr(qn.Schema()));
	const string col = IdStr(qn.Name());
	const bool as_spans = ParseExtractAsSpans(lp.Child<OptionalParseResult>(6));
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(7));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildTabularExtractStmt(labels, src_tbl, col, as_spans, is_sql, opts));
}
arena_ptr<TransformProcess> TransformTabularExtractTableProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularExtractTableExpr);
}

arena_ptr<TransformResultValue> TransformTabularExtractSubqueryExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	auto labels = TransformIdentList(transformer, lp.GetChild(3));
	auto &inner_pr = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(lp.GetChild(5)));
	auto inner_stmt = transformer.Transform<unique_ptr<SelectStatement>>(inner_pr);
	const string col = IdStr(transformer.Transform<Identifier>(lp, 7));
	const bool as_spans = ParseExtractAsSpans(lp.Child<OptionalParseResult>(8));
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(9));
	const string src = "(" + inner_stmt->ToString() + ") AS __anofox_sub";
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildTabularExtractStmt(labels, src, col, as_spans, is_sql, opts));
}
arena_ptr<TransformProcess> TransformTabularExtractSubqueryProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularExtractSubqueryExpr);
}

// --- TABULAR MAP (value -> catalogue) ---------------------------------------

arena_ptr<TransformResultValue> TransformTabularMapExpr(PEGTransformer &transformer, ParseResult &pr) {
	// 'TABULAR' 'MAP' TabularSqlFlag? ColLabelOrString 'FROM' QualifiedName 'TO' 'CATALOGUE' QualifiedName '(' ColLabelOrString ',' ColLabelOrString ')' TabularWithOptions?
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string text_col = IdStr(transformer.Transform<Identifier>(lp, 3));
	const string src_tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	const string cat_tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 8));
	const string cat_id = IdStr(transformer.Transform<Identifier>(lp, 10));
	const string cat_desc = IdStr(transformer.Transform<Identifier>(lp, 12));

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(src_tbl));
	args.emplace_back(ConstantExpression::String(text_col));
	args.emplace_back(ConstantExpression::String(cat_tbl));
	args.emplace_back(ConstantExpression::String(cat_id));
	args.emplace_back(ConstantExpression::String(cat_desc));
	for (auto &o : TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(14))) {
		args.push_back(std::move(o));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_text_map_to_catalogue", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularMapProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMapExpr);
}

// --- TABULAR MATCH & TABULAR MATCH TYPES ------------------------------------

static void AppendMatchPairs(PEGTransformer &transformer, ParseResult &parens_pr, vector<FunctionArgument> &args) {
	auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(parens_pr));
	auto prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
	vector<string> left_cols;
	vector<string> right_cols;
	vector<pair<string, string>> kinds;
	for (auto &pr : prs) {
		auto &ep = UnwrapTabularNode(pr.get()).Cast<ListParseResult>();
		string l = IdStr(transformer.Transform<Identifier>(ep, 0));
		string r = IdStr(transformer.Transform<Identifier>(ep, 2));
		left_cols.push_back(l);
		right_cols.push_back(r);
		if (ep.Child<OptionalParseResult>(3).HasResult()) {
			auto &as_lp = UnwrapTabularNode(ep.Child<OptionalParseResult>(3).GetResult()).Cast<ListParseResult>();
			kinds.emplace_back(l, IdStr(transformer.Transform<Identifier>(as_lp, 1)));
		}
	}
	args.emplace_back(ParseStandardExpr(JoinQuotedList(left_cols)));
	args.emplace_back(ParseStandardExpr(JoinQuotedList(right_cols)));
	if (!kinds.empty()) {
		string map_sql = "MAP {";
		for (size_t i = 0; i < kinds.size(); i++) {
			if (i > 0) {
				map_sql += ", ";
			}
			map_sql += QuoteLiteral(kinds[i].first) + ": " + QuoteLiteral(kinds[i].second);
		}
		map_sql += "}";
		args.push_back(NamedArg("kinds", ParseStandardExpr(map_sql)));
	}
}

arena_ptr<TransformResultValue> TransformTabularMatchRecordsExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	const string pair_id = IdStr(transformer.Transform<Identifier>(lp, 6));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	args.emplace_back(ConstantExpression::String(pair_id));
	AppendMatchPairs(transformer, lp.GetChild(7), args);
	for (auto &o : TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(8))) {
		args.push_back(std::move(o));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_text_match_records", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularMatchRecordsProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMatchRecordsExpr);
}

arena_ptr<TransformResultValue> TransformTabularMatchTypesExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	AppendMatchPairs(transformer, lp.GetChild(6), args);
	for (auto &o : TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(7))) {
		args.push_back(std::move(o));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_text_match_types", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularMatchTypesProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMatchTypesExpr);
}

// --- TABULAR DEDUPE ---------------------------------------------------------

arena_ptr<TransformResultValue> TransformTabularDedupeExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	const string id_col = IdStr(transformer.Transform<Identifier>(lp, 6));

	auto &inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(lp.GetChild(7)));
	auto col_prs = PEGTransformerFactory::ExtractParseResultsFromList(inner);
	vector<string> cols;
	vector<pair<string, string>> kinds;
	for (auto &cpr : col_prs) {
		auto &ep = UnwrapTabularNode(cpr.get()).Cast<ListParseResult>();
		string col = IdStr(transformer.Transform<Identifier>(ep, 0));
		cols.push_back(col);
		if (ep.Child<OptionalParseResult>(1).HasResult()) {
			auto &as_lp = UnwrapTabularNode(ep.Child<OptionalParseResult>(1).GetResult()).Cast<ListParseResult>();
			kinds.emplace_back(col, IdStr(transformer.Transform<Identifier>(as_lp, 1)));
		}
	}

	vector<string> block_cols;
	if (lp.Child<OptionalParseResult>(8).HasResult()) {
		auto &bb_lp = UnwrapTabularNode(lp.Child<OptionalParseResult>(8).GetResult()).Cast<ListParseResult>();
		block_cols = TransformIdentList(transformer, bb_lp.GetChild(2));
	}

	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(9));
	for (const auto &o : opts) {
		const string key = ToLowerAscii(IdStr(o.GetName()));
		if (key == "kinds" && !kinds.empty()) {
			throw ParserException("TABULAR DEDUPE: cannot specify both inline AS <kind> and WITH (kinds = ...)");
		}
		if (key == "block_by" && !block_cols.empty()) {
			throw ParserException("TABULAR DEDUPE: cannot specify both BLOCK BY (...) and WITH (block_by = ...)");
		}
	}

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	args.emplace_back(ConstantExpression::String(id_col));
	args.emplace_back(ParseStandardExpr(JoinQuotedList(cols)));
	if (!kinds.empty()) {
		string map_sql = "MAP {";
		for (size_t i = 0; i < kinds.size(); i++) {
			if (i > 0) {
				map_sql += ", ";
			}
			map_sql += QuoteLiteral(kinds[i].first) + ": " + QuoteLiteral(kinds[i].second);
		}
		map_sql += "}";
		args.push_back(NamedArg("kinds", ParseStandardExpr(map_sql)));
	}
	if (!block_cols.empty()) {
		args.push_back(NamedArg("block_by", ParseStandardExpr(JoinQuotedList(block_cols))));
	}
	for (auto &o : opts) {
		args.push_back(std::move(o));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_text_dedupe_clusters", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularDedupeProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDedupeExpr);
}

// --- TABULAR PROFILE --------------------------------------------------------

arena_ptr<TransformResultValue> TransformTabularProfileExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	string mode = "table";
	if (lp.Child<OptionalParseResult>(2).HasResult()) {
		const string head = ExtractFirstToken(lp.Child<OptionalParseResult>(2).GetResult());
		if (head == "SUMMARY") {
			mode = "summary";
		} else if (head == "CORRELATIONS") {
			mode = "correlations";
		} else {
			mode = "semantic";
		}
	}
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	auto cols = TransformOptIdentList(transformer, lp.Child<OptionalParseResult>(6));
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(7));

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));

	if (mode == "summary") {
		if (!cols.empty()) {
			throw ParserException("TABULAR PROFILE SUMMARY profiles the whole table and takes no column list");
		}
		ValidateAllowedWithOptions("TABULAR PROFILE SUMMARY", opts, {});
		return transformer.MakeResult<unique_ptr<SelectStatement>>(
		    MakeTableFunctionSelect("anofox_tab_profile_summary", std::move(args), is_sql));
	}
	if (mode == "correlations") {
		ValidateAllowedWithOptions("TABULAR PROFILE CORRELATIONS", opts, {});
		if (!cols.empty()) {
			args.emplace_back(ParseStandardExpr(JoinQuotedList(cols)));
		}
		return transformer.MakeResult<unique_ptr<SelectStatement>>(
		    MakeTableFunctionSelect("anofox_tab_profile_correlations", std::move(args), is_sql));
	}
	if (mode == "semantic") {
		ValidateAllowedWithOptions("TABULAR PROFILE SEMANTIC TYPES", opts,
		                           {"columns", "labels", "sample_size", "use_decide", "allow_remote", "model"});
		ValidateOptionLiterals("TABULAR PROFILE SEMANTIC TYPES", opts, {"sample_size"}, {},
		                       {"use_decide", "allow_remote"});
		if (!cols.empty() && HasWithOption(opts, "columns")) {
			throw ParserException(
			    "TABULAR PROFILE SEMANTIC TYPES: cannot specify both an inline column list and WITH (columns = ...)");
		}
		if (!cols.empty()) {
			args.push_back(NamedArg("columns", ParseStandardExpr(JoinQuotedList(cols))));
		}
		for (auto &o : opts) {
			args.push_back(std::move(o));
		}
		return transformer.MakeResult<unique_ptr<SelectStatement>>(
		    MakeTableFunctionSelect("anofox_tab_profile_semantic_types", std::move(args), is_sql));
	}

	ValidateOptionLiterals("TABULAR PROFILE", opts, {"sample_size"}, {}, {"exact"});
	string sample_size_sql;
	string exact_sql;
	for (const auto &o : opts) {
		const string k = ToLowerAscii(IdStr(o.GetName()));
		if (k == "sample_size") {
			sample_size_sql = ExtractWithOptionValueSql(o);
		} else if (k == "exact") {
			exact_sql = ExtractWithOptionValueSql(o);
		} else if (k == "columns" && cols.empty()) {
			args.emplace_back(o.GetExpression().Copy());
		} else {
			throw ParserException("TABULAR PROFILE: unknown WITH option '%s' (supported: sample_size, exact)",
			                      IdStr(o.GetName()));
		}
	}
	if (!cols.empty() || !sample_size_sql.empty() || !exact_sql.empty()) {
		if (args.size() == 1) {
			args.emplace_back(cols.empty() ? duckdb_compat::ParsedConstant(Value())
			                               : ParseStandardExpr(JoinQuotedList(cols)));
		}
		if (!sample_size_sql.empty() || !exact_sql.empty()) {
			args.emplace_back(sample_size_sql.empty()
			                      ? ParseStandardExpr("1000000")
			                      : ParseDialectExpr(sample_size_sql, "TABULAR PROFILE", "sample_size"));
		}
		if (!exact_sql.empty()) {
			args.emplace_back(ParseDialectExpr(exact_sql, "TABULAR PROFILE", "exact"));
		}
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_profile_table", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularProfileProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularProfileExpr);
}

// --- TABULAR ANOMALIES ------------------------------------------------------

//! TABULAR ANOMALIES after its source: the columns, the algorithm, BY and WITH
struct TabularAnomaliesSpec {
	vector<string> columns;
	bool multi = false;
	bool is_iso_forest = false;
	bool is_dbscan = false;
	string id_col;
	vector<FunctionArgument> opts;
	//! output_mode when the statement does not set it, as SQL
	const char *default_mode = "'summary'";

	//! The multi-column functions and outlier_tree read a column list, the others one name
	bool TakesColumnList() const {
		return multi || (!is_iso_forest && !is_dbscan);
	}
};

//! The table and the subquery rule have the same children behind the source
static TabularAnomaliesSpec TransformAnomaliesSpec(PEGTransformer &transformer, ListParseResult &lp) {
	TabularAnomaliesSpec spec;
	spec.columns = TransformIdentList(transformer, lp.GetChild(5));
	if (spec.columns.empty()) {
		throw ParserException("TABULAR ANOMALIES requires at least one column");
	}
	spec.multi = spec.columns.size() > 1;
	const string algo_head = ExtractFirstToken(lp.GetChild(7));
	spec.is_iso_forest = algo_head == "ISOLATION";
	spec.is_dbscan = algo_head == "DBSCAN";
	spec.id_col = TransformOptByClause(transformer, lp.Child<OptionalParseResult>(8));
	spec.opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(9));

	if (spec.is_iso_forest) {
		vector<string> allowed = {"n_trees", "sample_size", "contamination", "output_mode", "seed"};
		if (spec.multi) {
			for (auto key : {"ndim", "coef_type", "scoring_metric", "weight_column", "ntry", "prob_pick_avg_gain"}) {
				allowed.push_back(key);
			}
		}
		ValidateAllowedWithOptions("TABULAR ANOMALIES USING ISOLATION FOREST", spec.opts, allowed);
	} else if (spec.is_dbscan) {
		vector<string> allowed = {"eps", "min_pts", "output_mode"};
		if (spec.multi) {
			allowed.push_back("metric");
		}
		ValidateAllowedWithOptions("TABULAR ANOMALIES USING DBSCAN", spec.opts, allowed);
	} else {
		ValidateAllowedWithOptions("TABULAR ANOMALIES USING OUTLIER TREE", spec.opts,
		                           {"output_mode", "max_depth", "max_perc_outliers", "min_size_numeric",
		                            "min_size_categ", "z_norm", "z_outlier"});
	}
	ValidateOptionLiterals("TABULAR ANOMALIES", spec.opts,
	                       {"n_trees", "sample_size", "seed", "ndim", "ntry", "min_pts", "max_depth",
	                        "min_size_numeric", "min_size_categ"},
	                       {"contamination", "eps", "prob_pick_avg_gain", "max_perc_outliers", "z_norm", "z_outlier"});
	// BY <id> names the rows, so it selects the row-level output unless output_mode is given
	if (!spec.id_col.empty()) {
		spec.default_mode = spec.is_iso_forest ? "'scores'" : (spec.is_dbscan ? "'clusters'" : "'outliers'");
	}
	return spec;
}

arena_ptr<TransformResultValue> TransformTabularAnomaliesExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	auto spec = TransformAnomaliesSpec(transformer, lp);
	std::unordered_map<string, string> opt_map;
	for (const auto &o : spec.opts) {
		opt_map[ToLowerAscii(IdStr(o.GetName()))] = ExtractWithOptionValueSql(o);
	}
	auto opt_expr = [&](const char *name, const char *default_sql) {
		auto it = opt_map.find(name);
		return it == opt_map.end() ? ParseStandardExpr(default_sql)
		                           : ParseDialectExpr(it->second, "TABULAR ANOMALIES", name);
	};
	auto has_any = [&](const vector<string> &names) {
		return std::any_of(names.begin(), names.end(), [&](const string &name) { return opt_map.count(name) > 0; });
	};

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	args.emplace_back(
	    ConstantExpression::String(spec.TakesColumnList() ? JoinColumnList(spec.columns, ",") : spec.columns[0]));
	const bool has_settings = !opt_map.empty() || !spec.id_col.empty();
	string fn_name;

	if (spec.is_iso_forest) {
		fn_name = spec.multi ? "anofox_tab_isolation_forest_mv" : "anofox_tab_isolation_forest";
		if (has_settings) {
			args.emplace_back(opt_expr("n_trees", "100"));
			args.emplace_back(opt_expr("sample_size", "256"));
			args.emplace_back(opt_expr("contamination", "0.1"));
			args.emplace_back(opt_expr("output_mode", spec.default_mode));
			const bool has_mv_extra =
			    has_any({"ndim", "coef_type", "scoring_metric", "weight_column", "ntry", "prob_pick_avg_gain"});
			if (has_any({"seed"}) || has_mv_extra) {
				args.emplace_back(opt_expr("seed", "NULL"));
			}
			if (has_mv_extra) {
				args.emplace_back(opt_expr("ndim", "1"));
				args.emplace_back(opt_expr("coef_type", "'uniform'"));
				args.emplace_back(opt_expr("scoring_metric", "'depth'"));
				args.emplace_back(opt_expr("weight_column", "NULL"));
				args.emplace_back(opt_expr("ntry", "1"));
				args.emplace_back(opt_expr("prob_pick_avg_gain", "0.0"));
			}
		}
	} else if (spec.is_dbscan) {
		fn_name = spec.multi ? "anofox_tab_dbscan_mv" : "anofox_tab_dbscan";
		if (has_settings) {
			args.emplace_back(opt_expr("eps", "0.5"));
			args.emplace_back(opt_expr("min_pts", "5"));
			args.emplace_back(opt_expr("output_mode", spec.default_mode));
		}
		if (has_any({"metric"})) {
			args.push_back(NamedArg("metric", opt_expr("metric", "NULL")));
		}
	} else {
		fn_name = "anofox_tab_outlier_tree";
		args.emplace_back(opt_expr("output_mode", spec.default_mode));
		if (has_any({"max_depth", "max_perc_outliers", "min_size_numeric", "min_size_categ", "z_norm", "z_outlier"})) {
			args.emplace_back(opt_expr("max_depth", "4"));
			args.emplace_back(opt_expr("max_perc_outliers", "0.01"));
			args.emplace_back(opt_expr("min_size_numeric", "25"));
			args.emplace_back(opt_expr("min_size_categ", "75"));
			args.emplace_back(opt_expr("z_norm", "2.67"));
			args.emplace_back(opt_expr("z_outlier", "8.0"));
		}
	}

	if (!spec.id_col.empty()) {
		args.push_back(NamedStrArg("id_column", spec.id_col));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(MakeTableFunctionSelect(fn_name, std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularAnomaliesProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularAnomaliesExpr);
}

//! ANOMALIES ON (<subquery>): the *_query functions take the subquery, the columns and named options
arena_ptr<TransformResultValue> TransformTabularAnomaliesSubqueryExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	vector<FunctionArgument> args;
	args.push_back(SubqueryArg(TransformSubquerySource(transformer, lp.GetChild(4))));
	auto spec = TransformAnomaliesSpec(transformer, lp);
	string fn_name = "anofox_tab_outlier_tree_query";
	if (spec.is_iso_forest) {
		fn_name = spec.multi ? "anofox_tab_isolation_forest_mv_query" : "anofox_tab_isolation_forest_query";
	} else if (spec.is_dbscan) {
		fn_name = spec.multi ? "anofox_tab_dbscan_mv_query" : "anofox_tab_dbscan_query";
	}
	if (spec.TakesColumnList()) {
		args.emplace_back(ParseStandardExpr(JoinQuotedList(spec.columns)));
	} else {
		args.emplace_back(ConstantExpression::String(spec.columns[0]));
	}
	const bool has_output_mode = HasWithOption(spec.opts, "output_mode");
	for (auto &o : spec.opts) {
		args.push_back(NamedArg(ToLowerAscii(IdStr(o.GetName())), o.GetExpression().Copy()));
	}
	if (!spec.id_col.empty()) {
		if (!has_output_mode) {
			args.push_back(NamedArg("output_mode", ParseStandardExpr(spec.default_mode)));
		}
		args.push_back(NamedStrArg("id_column", spec.id_col));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(MakeTableFunctionSelect(fn_name, std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularAnomaliesSubqueryProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularAnomaliesSubqueryExpr);
}

// --- TABULAR DIFF -----------------------------------------------------------

static unique_ptr<SelectStatement> BuildDiffSchemaStmt(PEGTransformer &transformer, ListParseResult &lp, bool is_sql) {
	// The rule with SQL has one more child in front of the source
	const idx_t source_idx = is_sql ? 4 : 3;
	const string src = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, source_idx));
	const string tgt = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, source_idx + 2));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(src));
	args.emplace_back(ConstantExpression::String(tgt));
	return MakeTableFunctionSelect("anofox_tab_diff_schema", std::move(args), is_sql);
}

arena_ptr<TransformResultValue> TransformTabularDiffSchemaPlainExpr(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildDiffSchemaStmt(transformer, pr.Cast<ListParseResult>(), false));
}
arena_ptr<TransformProcess> TransformTabularDiffSchemaPlainProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDiffSchemaPlainExpr);
}

arena_ptr<TransformResultValue> TransformTabularDiffSchemaWithSqlExpr(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildDiffSchemaStmt(transformer, pr.Cast<ListParseResult>(), true));
}
arena_ptr<TransformProcess> TransformTabularDiffSchemaWithSqlProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDiffSchemaWithSqlExpr);
}

//! One side of TABULAR DIFF: a named table or a subquery
struct TabularDiffSourceData {
	bool is_subquery = false;
	//! The table-name argument of the diff functions, or "<subquery>" for messages
	string name;
	//! A query that returns the rows of the side
	string query_sql;
};

static bool HasTransformProcess(const ParseResult &pr) {
	auto rule = pr.GetRule();
	return rule && rule->transform_process != nullptr;
}

static TabularDiffSourceData TransformDiffSource(PEGTransformer &transformer, ParseResult &pr) {
	ParseResult *cur = &pr;
	while (!HasTransformProcess(*cur)) {
		if (cur->Name() == "TabularDiffSubquerySource" || cur->Name() == "Parens(SelectStatementInternal)") {
			break;
		}
		if (cur->type == ParseResultType::CHOICE) {
			cur = &cur->Cast<ChoiceParseResult>().GetResult();
		} else if (cur->type == ParseResultType::LIST && cur->Cast<ListParseResult>().GetChildren().size() == 1) {
			cur = &cur->Cast<ListParseResult>().GetChild(0);
		} else {
			break;
		}
	}
	TabularDiffSourceData source;
	source.is_subquery = !HasTransformProcess(*cur) || cur->Name() == "TabularDiffSubquerySource" ||
	                     cur->Name() == "Parens(SelectStatementInternal)";
	if (source.is_subquery) {
		source.name = SUBQUERY_NAME;
		source.query_sql = TransformSubquerySource(transformer, *cur)->ToString();
	} else {
		auto name = transformer.Transform<QualifiedName>(*cur);
		source.name = QualifiedNameToString(name);
		source.query_sql = "SELECT * FROM " + QualifiedNameToSql(name);
	}
	return source;
}

//! A diff with a subquery on a side. diff_joindiff and diff_hashdiff read tables by name, so the
//! query they generate (anofox_diff.cpp) is generated here over one CTE per side. The column types
//! are unknown while parsing: float_tolerance and float_precision ask typeof().
struct InlineDiff {
	TabularDiffSourceData source;
	TabularDiffSourceData target;
	vector<string> keys;
	vector<string> compare_columns;
	bool use_hash = false;
	bool include_all = false;
	//! 0 compares exactly
	double float_tolerance = 0;
	//! Negative: no rounding
	int64_t float_precision = -1;
};

constexpr const char *DIFF_SOURCE_CTE = "__anofox_s_src";
constexpr const char *DIFF_TARGET_CTE = "__anofox_t_src";
constexpr const char *DIFF_SOURCE_MARKER = "__anofox_diff_s_present";
constexpr const char *DIFF_TARGET_MARKER = "__anofox_diff_t_present";
constexpr const char *DIFF_KEY_GUARD_FILTER = " WHERE (SELECT __anofox_key_guard.ok FROM __anofox_key_guard)";

//! One row with the message for the smallest repeated key of a side, no row when the key is unique
static string InlineRepeatedKeySQL(const InlineDiff &diff, bool is_source) {
	vector<string> keys;
	string description;
	for (auto &key : diff.keys) {
		const string column = "__anofox_keys." + QuoteIdent(key);
		description += " || " + QuoteLiteral((keys.empty() ? "" : ", ") + key + " = ") + " || COALESCE(CAST(" + column +
		               " AS VARCHAR), 'NULL')";
		keys.push_back(column);
	}
	const string key_list = StringUtil::Join(keys, ", ");
	const string prefix = string(diff.use_hash ? "diff_hashdiff" : "diff_joindiff") +
	                      ": primary key is not unique in " + (is_source ? "source" : "target") + " table '" +
	                      (is_source ? diff.source : diff.target).name + "' (";
	return string("(SELECT ") + (is_source ? "0" : "1") + " AS side, " + QuoteLiteral(prefix) + description +
	       " || ' appears ' || CAST(COUNT(*) AS VARCHAR) || ' times)' AS msg FROM " +
	       (is_source ? DIFF_SOURCE_CTE : DIFF_TARGET_CTE) + " AS __anofox_keys GROUP BY " + key_list +
	       " HAVING COUNT(*) > 1 ORDER BY " + key_list + " LIMIT 1)";
}

//! Whether a compare column differs between the rows s and t. NULL equals NULL only.
static string InlineDiffersSQL(const InlineDiff &diff, const string &column) {
	const string source = "s." + QuoteIdent(column);
	const string target = "t." + QuoteIdent(column);
	const string both_numeric =
	    TypeMatchesSQL(source, NUMERIC_TYPE_PATTERN) + " AND " + TypeMatchesSQL(target, NUMERIC_TYPE_PATTERN);
	string differs = source + " IS DISTINCT FROM " + target;
	if (diff.float_precision >= 0) {
		auto is_float = [](const string &side) { return "typeof(" + side + ") IN ('FLOAT', 'DOUBLE')"; };
		auto rounded = [&](const string &side) {
			const string number = "TRY_CAST(" + side + " AS DOUBLE)";
			return "CASE WHEN " + is_float(side) + " THEN round(" + number + ", " +
			       std::to_string(diff.float_precision) + ") ELSE " + number + " END";
		};
		differs = "CASE WHEN " + both_numeric + " AND (" + is_float(source) + " OR " + is_float(target) + ") THEN (" +
		          rounded(source) + ") IS DISTINCT FROM (" + rounded(target) + ") ELSE " + differs + " END";
	}
	if (diff.float_tolerance > 0) {
		differs = "(" + differs + " AND NOT (" + both_numeric + " AND COALESCE(abs(TRY_CAST(" + source +
		          " AS DOUBLE) - TRY_CAST(" + target + " AS DOUBLE)) <= CAST('" + DoubleLiteral(diff.float_tolerance) +
		          "' AS DOUBLE), FALSE)))";
	}
	return "(" + differs + ")";
}

//! The output columns of the diff over the joined sides s and t
static string InlineDiffSelectSQL(const InlineDiff &diff, const string &key_select) {
	const string added = string("s.") + DIFF_SOURCE_MARKER + " IS NULL";
	const string removed = string("t.") + DIFF_TARGET_MARKER + " IS NULL";
	vector<string> differs;
	vector<string> changed;
	for (auto &column : diff.compare_columns) {
		differs.push_back(InlineDiffersSQL(diff, column));
		changed.push_back("CASE WHEN " + differs.back() + " THEN " + QuoteLiteral(column) + " END");
	}
	string excluded = DIFF_TARGET_MARKER;
	for (auto &key : diff.keys) {
		excluded += ", " + QuoteIdent(key);
	}
	return "SELECT CASE WHEN " + added + " THEN 'added' WHEN " + removed + " THEN 'removed' WHEN " +
	       StringUtil::Join(differs, " OR ") + " THEN 'changed' ELSE 'unchanged' END AS diff_type, " + key_select +
	       ", t.* EXCLUDE (" + excluded + "), CASE WHEN " + added + " OR " + removed +
	       " THEN CAST(NULL AS VARCHAR[]) ELSE list_filter(CAST([" + StringUtil::Join(changed, ", ") +
	       "] AS VARCHAR[]), lambda x: x IS NOT NULL) END AS changed_columns";
}

static string BuildInlineDiffSQL(const InlineDiff &diff) {
	// The guard fails with the same message on every run: source before target, the smallest key
	string sql = string("WITH ") + DIFF_SOURCE_CTE + " AS MATERIALIZED (" + diff.source.query_sql + "), " +
	             DIFF_TARGET_CTE + " AS MATERIALIZED (" + diff.target.query_sql +
	             "), __anofox_key_guard AS MATERIALIZED (SELECT (SELECT error(msg) FROM (SELECT msg FROM (" +
	             InlineRepeatedKeySQL(diff, true) + " UNION ALL " + InlineRepeatedKeySQL(diff, false) +
	             ") AS __anofox_repeated ORDER BY side LIMIT 1) AS __anofox_first) IS NULL AS ok)";
	auto marked_side = [](const char *marker, const char *cte, const char *filter) {
		return string("(SELECT true AS ") + marker + ", * FROM " + cte + filter + ")";
	};
	vector<string> key_select;
	vector<string> conditions;
	if (!diff.use_hash) {
		for (auto &key : diff.keys) {
			const string column = QuoteIdent(key);
			key_select.push_back("COALESCE(s." + column + ", t." + column + ") AS " + column);
			conditions.push_back("s." + column + " IS NOT DISTINCT FROM t." + column);
		}
		sql += " SELECT * FROM (" + InlineDiffSelectSQL(diff, StringUtil::Join(key_select, ", ")) + " FROM " +
		       marked_side(DIFF_SOURCE_MARKER, DIFF_SOURCE_CTE, DIFF_KEY_GUARD_FILTER) + " AS s FULL OUTER JOIN " +
		       marked_side(DIFF_TARGET_MARKER, DIFF_TARGET_CTE, DIFF_KEY_GUARD_FILTER) + " AS t ON " +
		       StringUtil::Join(conditions, " AND ") + ") AS __anofox_diff";
	} else {
		// As GenerateHashDiffSQL: join keys and row hashes, then compare the rows of the keys that
		// differ exactly. Values that are equal in two types may hash differently, which costs a
		// comparison but reports no change.
		vector<string> compared;
		for (auto &column : diff.compare_columns) {
			compared.push_back(QuoteIdent(column));
		}
		const string row_hash = "hash(" + StringUtil::Join(compared, ", ") + ") AS __anofox_hash";
		vector<string> side_keys;
		vector<string> carried_keys;
		vector<string> source_conditions = {string("k.") + DIFF_SOURCE_MARKER + " = s." + DIFF_SOURCE_MARKER};
		vector<string> target_conditions = {string("k.") + DIFF_TARGET_MARKER + " = t." + DIFF_TARGET_MARKER};
		for (size_t i = 0; i < diff.keys.size(); i++) {
			const string column = QuoteIdent(diff.keys[i]);
			const string pk = "__anofox_pk_" + std::to_string(i);
			const string s_pk = "__anofox_s_pk_" + std::to_string(i);
			const string t_pk = "__anofox_t_pk_" + std::to_string(i);
			side_keys.push_back(column + " AS " + pk);
			carried_keys.push_back("s." + pk + " AS " + s_pk + ", t." + pk + " AS " + t_pk);
			conditions.push_back("s." + pk + " IS NOT DISTINCT FROM t." + pk);
			key_select.push_back("COALESCE(k." + s_pk + ", k." + t_pk + ") AS " + column);
			source_conditions.push_back("s." + column + " IS NOT DISTINCT FROM k." + s_pk);
			target_conditions.push_back("t." + column + " IS NOT DISTINCT FROM k." + t_pk);
		}
		auto hashed_side = [&](const char *marker, const char *cte) {
			return string("(SELECT true AS ") + marker + ", " + StringUtil::Join(side_keys, ", ") + ", " + row_hash +
			       " FROM " + cte + DIFF_KEY_GUARD_FILTER + ")";
		};
		sql += string(", __anofox_s_hashes AS ") + hashed_side(DIFF_SOURCE_MARKER, DIFF_SOURCE_CTE) +
		       ", __anofox_t_hashes AS " + hashed_side(DIFF_TARGET_MARKER, DIFF_TARGET_CTE) +
		       ", __anofox_diff_keys AS MATERIALIZED (SELECT s." + DIFF_SOURCE_MARKER + ", t." + DIFF_TARGET_MARKER +
		       ", " + StringUtil::Join(carried_keys, ", ") +
		       " FROM __anofox_s_hashes AS s FULL OUTER JOIN __anofox_t_hashes AS t ON " +
		       StringUtil::Join(conditions, " AND ") + " WHERE s." + DIFF_SOURCE_MARKER + " IS NULL OR t." +
		       DIFF_TARGET_MARKER + " IS NULL OR s.__anofox_hash IS DISTINCT FROM t.__anofox_hash)";
		sql += " SELECT * FROM (" + InlineDiffSelectSQL(diff, StringUtil::Join(key_select, ", ")) +
		       " FROM __anofox_diff_keys AS k LEFT JOIN " + marked_side(DIFF_SOURCE_MARKER, DIFF_SOURCE_CTE, "") +
		       " AS s ON " + StringUtil::Join(source_conditions, " AND ") + " LEFT JOIN " +
		       marked_side(DIFF_TARGET_MARKER, DIFF_TARGET_CTE, "") + " AS t ON " +
		       StringUtil::Join(target_conditions, " AND ") + ") AS __anofox_diff";
	}
	if (!diff.include_all) {
		sql += " WHERE __anofox_diff.diff_type != 'unchanged'";
	}
	// The outer SELECT takes the CTEs and the ORDER BY of the statement the dialect form is part of
	return "SELECT * FROM (" + sql + ") AS __anofox_tabular_diff";
}

//! The WITH options of an inline diff; NULL is the default of an option, as in the diff functions
static void ApplyInlineDiffOptions(InlineDiff &diff, const vector<FunctionArgument> &opts) {
	const char *verb = "TABULAR DIFF";
	for (const auto &opt : opts) {
		if (IsLiteralOfKind(opt.GetExpression(), LiteralKind::NULL_LITERAL)) {
			continue;
		}
		const string name = ToLowerAscii(IdStr(opt.GetName()));
		const string text = LiteralText(opt.GetExpression());
		if (name == "compare_columns") {
			diff.compare_columns = ParseStringListOption(verb, opt);
		} else if (name == "include_all") {
			diff.include_all = ParseBooleanOption(verb, name, text);
		} else if (name == "float_precision") {
			const string normalized =
			    IsLiteralOfKind(opt.GetExpression(), LiteralKind::STRING) ? text : StringUtil::Replace(text, "_", "");
			Value number;
			string error;
			if (!duckdb_compat::TryCastValue(Value(normalized), LogicalType(LogicalTypeId::INTEGER), number, &error) ||
			    number.IsNull() || number.GetValue<int32_t>() < 0) {
				ThrowInvalidOption(verb, name, text, "expected an integer >= 0");
			}
			diff.float_precision = number.GetValue<int32_t>();
		} else {
			const string normalized =
			    IsLiteralOfKind(opt.GetExpression(), LiteralKind::STRING) ? text : StringUtil::Replace(text, "_", "");
			Value number;
			string error;
			if (!duckdb_compat::TryCastValue(Value(normalized), LogicalType(LogicalTypeId::DOUBLE), number, &error) ||
			    number.IsNull() || !std::isfinite(number.GetValue<double>()) || number.GetValue<double>() < 0) {
				ThrowInvalidOption(verb, name, text, "expected a finite number >= 0");
			}
			diff.float_tolerance = number.GetValue<double>();
		}
	}
}

static unique_ptr<SelectStatement> BuildDiffTableStmt(PEGTransformer &transformer, ListParseResult &lp, bool is_sql) {
	// The rule with SQL has one more child in front of the source
	const idx_t source_idx = is_sql ? 4 : 3;
	auto source = TransformDiffSource(transformer, lp.GetChild(source_idx));
	auto target = TransformDiffSource(transformer, lp.GetChild(source_idx + 2));
	auto keys = TransformIdentList(transformer, lp.GetChild(source_idx + 4));
	auto &cmp_opt = lp.Child<OptionalParseResult>(source_idx + 5);
	vector<string> cmp_cols;
	if (cmp_opt.HasResult()) {
		auto &cmp_lp = UnwrapTabularNode(cmp_opt.GetResult()).Cast<ListParseResult>();
		cmp_cols = TransformIdentList(transformer, cmp_lp.GetChild(1));
	}
	const bool use_hash = lp.Child<OptionalParseResult>(source_idx + 6).HasResult();
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(source_idx + 7));
	const bool is_inline = source.is_subquery || target.is_subquery;
	if (use_hash) {
		vector<string> allowed = {"compare_columns", "float_precision"};
		if (!is_inline) {
			allowed.push_back("bisection_threshold");
			allowed.push_back("bisection_factor");
		}
		ValidateAllowedWithOptions("TABULAR DIFF USING HASH", opts, allowed);
	} else {
		ValidateAllowedWithOptions("TABULAR DIFF", opts, {"compare_columns", "include_all", "float_tolerance"});
	}
	if (!cmp_cols.empty() && HasWithOption(opts, "compare_columns")) {
		throw ParserException("TABULAR DIFF: cannot specify both COMPARE (...) and WITH (compare_columns = ...)");
	}
	ValidateOptionLiterals("TABULAR DIFF", opts, {"float_precision"}, {"float_tolerance"}, {"include_all"});

	if (is_inline) {
		InlineDiff diff;
		diff.source = std::move(source);
		diff.target = std::move(target);
		diff.keys = std::move(keys);
		diff.compare_columns = std::move(cmp_cols);
		diff.use_hash = use_hash;
		ApplyInlineDiffOptions(diff, opts);
		if (diff.compare_columns.empty()) {
			throw ParserException("TABULAR DIFF on a subquery source requires COMPARE (...) to list compared columns (or "
			                      "materialize as TEMP tables)");
		}
		return MaybeWrapSql(ParseDialectSelect(BuildInlineDiffSQL(diff), "TABULAR DIFF", "TABULAR DIFF"), is_sql);
	}

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(source.name));
	args.emplace_back(ConstantExpression::String(target.name));
	if (keys.size() == 1) {
		args.emplace_back(ConstantExpression::String(keys[0]));
	} else {
		args.emplace_back(ParseStandardExpr(JoinQuotedList(keys)));
	}
	if (!cmp_cols.empty()) {
		args.push_back(NamedArg("compare_columns", ParseStandardExpr(JoinQuotedList(cmp_cols))));
	}
	for (auto &o : opts) {
		args.push_back(std::move(o));
	}
	return MakeTableFunctionSelect(use_hash ? "anofox_tab_diff_hashdiff" : "anofox_tab_diff_joindiff", std::move(args),
	                               is_sql);
}

arena_ptr<TransformResultValue> TransformTabularDiffTablePlainExpr(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildDiffTableStmt(transformer, pr.Cast<ListParseResult>(), false));
}
arena_ptr<TransformProcess> TransformTabularDiffTablePlainProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDiffTablePlainExpr);
}

arena_ptr<TransformResultValue> TransformTabularDiffTableWithSqlExpr(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    BuildDiffTableStmt(transformer, pr.Cast<ListParseResult>(), true));
}
arena_ptr<TransformProcess> TransformTabularDiffTableWithSqlProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDiffTableWithSqlExpr);
}

// --- SHOW TABULAR MODELS / STATUS -------------------------------------------

arena_ptr<TransformResultValue> TransformShowTabularModelsExpr(PEGTransformer &transformer, ParseResult &) {
	vector<FunctionArgument> args;
	auto stmt = MakeTableFunctionSelect("anofox_tab_text_model_status", std::move(args), false);
	return transformer.MakeResult<unique_ptr<QueryNode>>(std::move(stmt->node));
}
arena_ptr<TransformProcess> TransformShowTabularModelsProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformShowTabularModelsExpr);
}

arena_ptr<TransformResultValue> TransformShowTabularStatusExpr(PEGTransformer &transformer, ParseResult &) {
	string sql =
	    "SELECT 'contract' AS component, 'ready' AS status, anofox_contract_version() AS detail "
	    "UNION ALL "
	    "SELECT 'ner', model_status, status_message FROM anofox_ner_status() "
	    "UNION ALL "
	    "SELECT 'phone', CASE WHEN initialized THEN 'ready' ELSE 'uninitialized' END, "
	    "'default_region=' || default_region FROM anofox_tab_phonenumber_status() "
	    "UNION ALL "
	    "SELECT 'pii', CASE WHEN count(*) FILTER (WHERE enabled) > 0 THEN 'ready' ELSE 'disabled' END, "
	    "count(*) FILTER (WHERE enabled)::VARCHAR || ' types enabled' FROM anofox_tab_pii_status() "
	    "UNION ALL "
	    "SELECT 'text:' || model, status, 'task=' || task || ' backend=' || backend "
	    "FROM anofox_tab_text_model_status()";
#if HAVE_LIBPOSTAL
	sql += " UNION ALL SELECT 'postal', CASE WHEN data_present THEN 'ready' ELSE 'not_downloaded' END, data_dir "
	       "FROM anofox_tab_postal_status()";
#endif
	auto stmt = ParseStandardSelect(sql);
	return transformer.MakeResult<unique_ptr<QueryNode>>(std::move(stmt->node));
}
arena_ptr<TransformProcess> TransformShowTabularStatusProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformShowTabularStatusExpr);
}

//===--------------------------------------------------------------------===//
// Inline Expression Transformers (SingleExpression)
//===--------------------------------------------------------------------===//

arena_ptr<TransformResultValue> TransformTabularExtractExprExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto labels = TransformIdentList(transformer, lp.GetChild(2));
	auto text_expr = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 4);
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(5));
	ValidateExtractOptions(opts);

	vector<FunctionArgument> args;
	args.emplace_back(std::move(text_expr));
	args.emplace_back(ParseStandardExpr(JoinQuotedList(labels)));
	for (auto &o : opts) {
		args.push_back(std::move(o));
	}
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_text_extract"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularExtractExprProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularExtractExprExpr);
}

arena_ptr<TransformResultValue> TransformTabularMaskAsTypeExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 2);
	const string pii_type = IdStr(transformer.Transform<Identifier>(lp, 4));
	const string strategy = IdStr(transformer.Transform<Identifier>(lp, 6));
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	args.emplace_back(ConstantExpression::String(pii_type));
	args.emplace_back(ConstantExpression::String(strategy));
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_pii_mask_value"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularMaskAsTypeProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMaskAsTypeExpr);
}

arena_ptr<TransformResultValue> TransformTabularMaskTypesExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 2);
	auto types = TransformIdentList(transformer, lp.GetChild(3));
	const string strategy = IdStr(transformer.Transform<Identifier>(lp, 5));
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	args.emplace_back(ConstantExpression::String(strategy));
	args.emplace_back(ParseStandardExpr(JoinQuotedList(types)));
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_pii_mask"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularMaskTypesProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMaskTypesExpr);
}

arena_ptr<TransformResultValue> TransformTabularMaskBasicExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 2);
	const string strategy = IdStr(transformer.Transform<Identifier>(lp, 4));
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	args.emplace_back(ConstantExpression::String(strategy));
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_pii_mask"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularMaskBasicProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMaskBasicExpr);
}

arena_ptr<TransformResultValue> TransformTabularValidateEmailExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	if (lp.Child<OptionalParseResult>(4).HasResult()) {
		auto &vp = UnwrapTabularNode(lp.Child<OptionalParseResult>(4).GetResult()).Cast<ListParseResult>();
		args.emplace_back(ConstantExpression::String(ToLowerAscii(IdStr(transformer.Transform<Identifier>(vp, 1)))));
	}
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_email_is_valid"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularValidateEmailProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularValidateEmailExpr);
}

arena_ptr<TransformResultValue> TransformTabularValidatePhoneExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	if (lp.Child<OptionalParseResult>(4).HasResult()) {
		auto &rp = UnwrapTabularNode(lp.Child<OptionalParseResult>(4).GetResult()).Cast<ListParseResult>();
		args.emplace_back(ConstantExpression::String(transformer.Transform<string>(rp, 1)));
	} else {
		args.emplace_back(duckdb_compat::ParsedConstant(Value()));
	}
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_phonenumber_is_valid"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularValidatePhoneProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularValidatePhoneExpr);
}

arena_ptr<TransformResultValue> TransformTabularValidateVatExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	string fn_name = "anofox_tab_vat_is_valid";
	if (lp.Child<OptionalParseResult>(4).HasResult()) {
		auto &vp = UnwrapTabularNode(lp.Child<OptionalParseResult>(4).GetResult()).Cast<ListParseResult>();
		const string stage = ToLowerAscii(IdStr(transformer.Transform<Identifier>(vp, 1)));
		if (stage == "syntax") {
			fn_name = "anofox_tab_vat_is_valid_syntax";
		} else if (stage == "prefix") {
			fn_name = "anofox_tab_vat_exists";
		} else if (stage == "vies") {
			throw ParserException(
			    "TABULAR VALIDATE VAT: VIA vies is not supported (VAT validation is strictly offline; "
			    "use VIA prefix for prefix+digit check, VIA syntax, or VIA checksum)");
		} else if (stage != "checksum") {
			throw ParserException("TABULAR VALIDATE VAT: unsupported VIA stage '%s' (expected prefix, syntax, checksum)",
			                      stage);
		}
	}
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	auto fn = make_uniq<FunctionExpression>(Identifier(fn_name), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularValidateVatProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularValidateVatExpr);
}

arena_ptr<TransformResultValue> TransformTabularValidateSimpleExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const string dom = ExtractFirstToken(lp.GetChild(2));
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	string fn_name;
	if (dom == "IBAN") {
		fn_name = "anofox_tab_pii_is_valid_iban";
	} else if (dom == "SSN") {
		fn_name = "anofox_tab_pii_is_valid_ssn";
	} else if (dom == "CREDIT_CARD") {
		fn_name = "anofox_tab_pii_is_valid_credit_card";
	} else if (dom == "DE_TAX_ID") {
		fn_name = "anofox_tab_pii_is_valid_de_tax_id";
	} else if (dom == "NINO") {
		fn_name = "anofox_tab_pii_is_valid_nino";
	} else if (dom == "CRYPTO") {
		fn_name = "anofox_tab_pii_is_valid_crypto_address";
	} else {
		throw ParserException("TABULAR VALIDATE: unsupported domain '%s'", dom);
	}
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	auto fn = make_uniq<FunctionExpression>(Identifier(fn_name), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularValidateSimpleProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularValidateSimpleExpr);
}

arena_ptr<TransformResultValue> TransformTabularParseAddressExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_postal_parse_address"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularParseAddressProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularParseAddressExpr);
}

arena_ptr<TransformResultValue> TransformTabularParseVatExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_vat_split"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularParseVatProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularParseVatExpr);
}

arena_ptr<TransformResultValue> TransformTabularParsePhoneExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto val = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	vector<FunctionArgument> args;
	args.emplace_back(std::move(val));
	if (lp.Child<OptionalParseResult>(4).HasResult()) {
		auto &rp = UnwrapTabularNode(lp.Child<OptionalParseResult>(4).GetResult()).Cast<ListParseResult>();
		args.emplace_back(ConstantExpression::String(transformer.Transform<string>(rp, 1)));
	} else {
		args.emplace_back(duckdb_compat::ParsedConstant(Value()));
	}
	string fn_name = "anofox_tab_phonenumber_parse";
	if (lp.Child<OptionalParseResult>(5).HasResult()) {
		auto &fp = UnwrapTabularNode(lp.Child<OptionalParseResult>(5).GetResult()).Cast<ListParseResult>();
		args.emplace_back(ConstantExpression::String(StringUtil::Upper(IdStr(transformer.Transform<Identifier>(fp, 1)))));
		fn_name = "anofox_tab_phonenumber_format";
	}
	auto fn = make_uniq<FunctionExpression>(Identifier(fn_name), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularParsePhoneProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularParsePhoneExpr);
}

arena_ptr<TransformResultValue> TransformTabularMatchScoreExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	auto lhs = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 3);
	auto rhs = transformer.Transform<unique_ptr<ParsedExpression>>(lp, 5);
	vector<FunctionArgument> args;
	args.emplace_back(std::move(lhs));
	args.emplace_back(std::move(rhs));
	if (lp.Child<OptionalParseResult>(6).HasResult()) {
		auto &ap = UnwrapTabularNode(lp.Child<OptionalParseResult>(6).GetResult()).Cast<ListParseResult>();
		args.push_back(NamedStrArg("kind", ToLowerAscii(IdStr(transformer.Transform<Identifier>(ap, 1)))));
	}
	for (auto &o : TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(7))) {
		args.push_back(std::move(o));
	}
	auto fn = make_uniq<FunctionExpression>(Identifier("anofox_tab_text_match_score"), std::move(args));
	return transformer.MakeResult<unique_ptr<ParsedExpression>>(unique_ptr<ParsedExpression>(std::move(fn)));
}
arena_ptr<TransformProcess> TransformTabularMatchScoreProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularMatchScoreExpr);
}

//===--------------------------------------------------------------------===//
// Dialect & Grammar Extension Classes, SFINAE Registration
//===--------------------------------------------------------------------===//

class TabularDialectExtension final : public DialectExtension {
public:
	TabularDialectExtension() : DialectExtension("tabular") {
	}

	void ApplyGrammarChanges(GrammarChangesInput &input) override {
		BuildTabularGrammarChanges(input.parsed_grammar);
	}
};

template <class EXT = DialectExtension>
auto RegisterDialectImpl(DatabaseInstance &db, int)
    -> decltype(EXT::Register(std::declval<DBConfig &>(), std::declval<shared_ptr<EXT>>()), bool()) {
	auto &config = DBConfig::GetConfig(db);
	EXT::Register(config, make_shared_ptr<TabularDialectExtension>());
	return true;
}

template <class EXT = DialectExtension>
bool RegisterDialectImpl(DatabaseInstance &, long) {
	return false;
}

#if ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
class TabularGrammarExtension final : public GrammarExtension {
public:
	TabularGrammarExtension() : GrammarExtension("tabular", "Anofox Tabular SQL syntax") {
	}

	vector<GrammarChange> GetChanges() const override {
		return BuildTabularGrammarChangeList();
	}
};

template <class EXT = GrammarExtension>
auto RegisterGrammarImpl(DatabaseInstance &db, int)
    -> decltype(EXT::Register(std::declval<DatabaseInstance &>(), std::declval<shared_ptr<EXT>>()), bool()) {
	EXT::Register(db, make_shared_ptr<TabularGrammarExtension>());
	return true;
}

template <class EXT = GrammarExtension>
bool RegisterGrammarImpl(DatabaseInstance &, long) {
	return false;
}

//! Collects the grammar as GrammarChange objects, with the ParsedGrammar calls AppendTabularGrammar uses
struct GrammarChangeCollector {
	vector<GrammarChange> changes;

	void AddRule(const string &rule_definition, grammar_transform_process_function_t transform_process = nullptr) {
		changes.push_back(GrammarChange::AddRule(rule_definition, std::move(transform_process)));
	}
	void PrependChoice(const string &rule_name, const string &choice) {
		changes.push_back(GrammarChange::PrependChoice(rule_name, choice));
	}
};
#endif

//! The TABULAR grammar, the single source for the dialect (GRAMMAR = ParsedGrammar) and the grammar
//! extension (GRAMMAR = GrammarChangeCollector). Every rule it adds is named Tabular*.
template <class GRAMMAR>
void AppendTabularGrammar(GRAMMAR &g) {
	// Shared contextual helpers (ZERO ReservedKeyword additions)
	g.AddRule("TabularSqlFlag <- 'SQL'");
	g.AddRule("TabularWithOption <- ColLabelOrString ('=' / ':=') Expression", TransformTabularWithOptionProcess);
	g.AddRule("TabularWithOptions <- 'WITH' Parens(List(TabularWithOption))");
	g.AddRule("TabularIdentList <- Parens(List(ColLabelOrString))");
	g.AddRule("TabularVsOp <- 'AGAINST' / 'TO' / 'VS'");
	g.AddRule("TabularByClause <- 'BY' ColLabelOrString");
	g.AddRule("TabularViaClause <- 'VIA' ColLabelOrString");
	g.AddRule("TabularRegionClause <- 'REGION' StringLiteral");
	g.AddRule("TabularFormatClause <- 'FORMAT' ColLabelOrString");
	g.AddRule("TabularAsClause <- 'AS' ColLabelOrString");

	// Bounds & check rules (sub-rules dispatched directly by BuildCheckEntryData)
	g.AddRule("TabularOpGte <- '>='");
	g.AddRule("TabularOpLte <- '<='");
	g.AddRule("TabularOpGt <- '>'");
	g.AddRule("TabularOpLt <- '<'");
	g.AddRule("TabularOpEq <- '='");
	g.AddRule("TabularCheckCompareOp <- TabularOpGte / TabularOpLte / TabularOpGt / TabularOpLt / TabularOpEq");
	g.AddRule("TabularSignedBound <- '-'? NumberLiteral");
	g.AddRule("TabularCheckBetween <- 'BETWEEN' TabularSignedBound 'AND' TabularSignedBound");
	g.AddRule("TabularCheckCompare <- TabularCheckCompareOp TabularSignedBound");
	g.AddRule("TabularCheckBound <- TabularCheckBetween / TabularCheckCompare");

	g.AddRule("TabularCheckNamePrefix <- ColLabelOrString ':'");
	g.AddRule("TabularRuleOpts <- Parens(List(TabularWithOption))");
	g.AddRule("TabularWarnFlag <- 'WARN'");

	g.AddRule("TabularRuleVolume <- 'VOLUME' TabularCheckBound?");
	g.AddRule("TabularRuleNullRate <- 'NULL_RATE' '(' ColLabelOrString ')' TabularCheckBound?");
	g.AddRule("TabularRuleDistinctCount <- 'DISTINCT_COUNT' '(' ColLabelOrString ')' TabularCheckBound?");
	g.AddRule("TabularRuleUnique <- 'UNIQUE' TabularIdentList");
	g.AddRule("TabularRuleDupCount <- 'DUPLICATE_COUNT' TabularIdentList TabularCheckBound?");
	g.AddRule("TabularRuleValuesIn <- 'VALUES' '(' ColLabelOrString ')' 'IN' Parens(List(Expression)) "
	          "TabularCheckBound?");
	g.AddRule("TabularRuleRegex <- 'REGEX' '(' ColLabelOrString ')' 'MATCHES' StringLiteral TabularCheckBound?");
	g.AddRule("TabularRuleNotNull <- 'NOT_NULL' '(' ColLabelOrString ')'");
	g.AddRule("TabularRuleExpect <- 'EXPECT' '(' Expression ')' TabularCheckBound?");
	g.AddRule("TabularRuleAgg <- 'AGG' '(' ColLabelOrString '(' ColLabelOrString ')' ')' TabularCheckBound?");
	g.AddRule("TabularRuleFreshness <- 'FRESHNESS' '(' ColLabelOrString ')' TabularCheckBound?");
	g.AddRule("TabularRuleSchema <- 'SCHEMA' 'HAS' TabularIdentList");
	g.AddRule("TabularRuleOccurrence <- 'OCCURRENCE' '(' ColLabelOrString ')' TabularCheckBound?");
	g.AddRule("TabularRuleMatchRate <- 'MATCH_RATE' TabularIdentList 'IN' QualifiedName TabularIdentList "
	          "TabularCheckBound?");
	g.AddRule("TabularRuleSemantic <- 'SEMANTIC' '(' ColLabelOrString ',' StringLiteral ')' TabularCheckBound?");
	g.AddRule("TabularRuleRelCountChange <- 'REL_COUNT_CHANGE' '(' ColLabelOrString ')' TabularCheckBound?");
	g.AddRule("TabularRuleMetricAnomalyIqr <- 'METRIC_ANOMALY_IQR' '(' ColLabelOrString ',' ColLabelOrString ')' "
	          "TabularCheckBound?");
	g.AddRule("TabularRuleRollingValues <- 'ROLLING_VALUES' '(' ColLabelOrString ',' ColLabelOrString ')' "
	          "TabularCheckBound?");

	g.AddRule("TabularCheckBody <- TabularRuleVolume / TabularRuleNullRate / TabularRuleDistinctCount / "
	          "TabularRuleUnique / TabularRuleDupCount / TabularRuleValuesIn / TabularRuleRegex / "
	          "TabularRuleNotNull / TabularRuleExpect / TabularRuleAgg / TabularRuleFreshness / "
	          "TabularRuleSchema / TabularRuleOccurrence / TabularRuleMatchRate / TabularRuleSemantic / "
	          "TabularRuleRelCountChange / TabularRuleMetricAnomalyIqr / TabularRuleRollingValues / "
	          "Expression");
	g.AddRule("TabularCheckEntry <- TabularCheckNamePrefix? TabularCheckBody TabularRuleOpts? TabularWarnFlag?");

	// 1. TABULAR CHECK (prepend least-specific first so ON VIOLATION and EVENTS are tried first!)
	g.AddRule("TabularCheckSuite <- 'TABULAR' 'CHECK' TabularSqlFlag? 'ON' QualifiedName TabularWithOptions? "
	          "Parens(List(TabularCheckEntry))",
	          TransformTabularCheckSuiteProcess);
	g.AddRule("TabularCheckEvents <- 'TABULAR' 'CHECK' 'EVENTS' TabularSqlFlag? 'ON' QualifiedName "
	          "Parens(List(TabularCheckEntry))",
	          TransformTabularCheckEventsProcess);
	g.AddRule("TabularCheckViolationSubquery <- 'TABULAR' 'CHECK' TabularSqlFlag? 'ON' "
	          "Parens(SelectStatementInternal) Parens(List(TabularCheckEntry)) 'ON' 'VIOLATION' ColLabelOrString",
	          TransformTabularCheckViolationSubqueryProcess);
	g.AddRule("TabularCheckViolationTable <- 'TABULAR' 'CHECK' TabularSqlFlag? 'ON' QualifiedName "
	          "Parens(List(TabularCheckEntry)) 'ON' 'VIOLATION' ColLabelOrString",
	          TransformTabularCheckViolationTableProcess);
	g.AddRule("TabularCheckSuiteSubquery <- 'TABULAR' 'CHECK' TabularSqlFlag? 'ON' Parens(SelectStatementInternal) "
	          "TabularWithOptions? Parens(List(TabularCheckEntry))",
	          TransformTabularCheckSuiteSubqueryProcess);
	g.PrependChoice("SelectAtom", "TabularCheckSuite");
	g.PrependChoice("SelectAtom", "TabularCheckEvents");
	g.PrependChoice("SelectAtom", "TabularCheckSuiteSubquery");
	g.PrependChoice("SelectAtom", "TabularCheckViolationSubquery");
	g.PrependChoice("SelectAtom", "TabularCheckViolationTable");

	// 2. TABULAR MASK, SCAN PII, AUDIT PII
	g.AddRule("TabularMaskEntryAsType <- ColLabelOrString 'AS' ColLabelOrString 'USING' ColLabelOrString");
	g.AddRule("TabularMaskEntryTypes <- ColLabelOrString TabularIdentList 'USING' ColLabelOrString");
	g.AddRule("TabularMaskEntryBasic <- ColLabelOrString 'USING' ColLabelOrString");
	g.AddRule("TabularMaskEntry <- TabularMaskEntryAsType / TabularMaskEntryTypes / TabularMaskEntryBasic");
	g.AddRule("TabularMaskTable <- 'TABULAR' 'MASK' TabularSqlFlag? 'ON' QualifiedName Parens(List(TabularMaskEntry))",
	          TransformTabularMaskTableProcess);
	g.AddRule("TabularMaskSubquery <- 'TABULAR' 'MASK' TabularSqlFlag? 'ON' Parens(SelectStatementInternal) "
	          "Parens(List(TabularMaskEntry))",
	          TransformTabularMaskSubqueryProcess);
	g.AddRule("TabularScanPii <- 'TABULAR' 'SCAN' 'PII' TabularSqlFlag? 'ON' QualifiedName TabularIdentList?",
	          TransformTabularScanPiiProcess);
	g.AddRule("TabularAuditPii <- 'TABULAR' 'AUDIT' 'PII' TabularSqlFlag? 'ON' QualifiedName TabularIdentList? "
	          "TabularByClause?",
	          TransformTabularAuditPiiProcess);
	g.PrependChoice("SelectAtom", "TabularMaskTable");
	g.PrependChoice("SelectAtom", "TabularMaskSubquery");
	g.AddRule("TabularScanPiiSubquery <- 'TABULAR' 'SCAN' 'PII' TabularSqlFlag? 'ON' Parens(SelectStatementInternal) "
	          "TabularIdentList?",
	          TransformTabularScanPiiSubqueryProcess);
	g.AddRule("TabularAuditPiiSubquery <- 'TABULAR' 'AUDIT' 'PII' TabularSqlFlag? 'ON' "
	          "Parens(SelectStatementInternal) TabularIdentList? TabularByClause?",
	          TransformTabularAuditPiiSubqueryProcess);
	g.PrependChoice("SelectAtom", "TabularScanPii");
	g.PrependChoice("SelectAtom", "TabularAuditPii");
	g.PrependChoice("SelectAtom", "TabularScanPiiSubquery");
	g.PrependChoice("SelectAtom", "TabularAuditPiiSubquery");

	// 3. TABULAR EXTRACT (SelectAtom)
	g.AddRule("TabularExtractColumnsKw <- 'COLUMNS'");
	g.AddRule("TabularExtractSpansKw <- 'SPANS'");
	g.AddRule("TabularExtractMode <- 'AS' (TabularExtractColumnsKw / TabularExtractSpansKw)");
	g.AddRule("TabularExtractTable <- 'TABULAR' 'EXTRACT' TabularSqlFlag? TabularIdentList 'FROM' QualifiedName "
	          "TabularExtractMode? TabularWithOptions?",
	          TransformTabularExtractTableProcess);
	g.AddRule("TabularExtractSubquery <- 'TABULAR' 'EXTRACT' TabularSqlFlag? TabularIdentList 'FROM' "
	          "Parens(SelectStatementInternal) '.' ColLabelOrString TabularExtractMode? TabularWithOptions?",
	          TransformTabularExtractSubqueryProcess);
	g.PrependChoice("SelectAtom", "TabularExtractTable");
	g.PrependChoice("SelectAtom", "TabularExtractSubquery");

	// 4. TABULAR MAP ... TO CATALOGUE ...
	g.AddRule("TabularMapAtom <- 'TABULAR' 'MAP' TabularSqlFlag? ColLabelOrString 'FROM' QualifiedName 'TO' 'CATALOGUE' "
	          "QualifiedName '(' ColLabelOrString ',' ColLabelOrString ')' TabularWithOptions?",
	          TransformTabularMapProcess);
	g.PrependChoice("SelectAtom", "TabularMapAtom");

	// 5. TABULAR MATCH & TABULAR MATCH TYPES
	g.AddRule("TabularMatchPair <- ColLabelOrString '=' ColLabelOrString TabularAsClause?");
	g.AddRule("TabularMatchRecords <- 'TABULAR' 'MATCH' TabularSqlFlag? 'ON' QualifiedName 'BY' ColLabelOrString "
	          "Parens(List(TabularMatchPair)) TabularWithOptions?",
	          TransformTabularMatchRecordsProcess);
	g.AddRule("TabularMatchTypes <- 'TABULAR' 'MATCH' 'TYPES' TabularSqlFlag? 'ON' QualifiedName "
	          "Parens(List(TabularMatchPair)) TabularWithOptions?",
	          TransformTabularMatchTypesProcess);
	g.PrependChoice("SelectAtom", "TabularMatchRecords");
	g.PrependChoice("SelectAtom", "TabularMatchTypes");

	// 5b. TABULAR DEDUPE
	g.AddRule("TabularDedupeCol <- ColLabelOrString TabularAsClause?");
	g.AddRule("TabularBlockByClause <- 'BLOCK' 'BY' TabularIdentList");
	g.AddRule("TabularDedupeAtom <- 'TABULAR' 'DEDUPE' TabularSqlFlag? 'ON' QualifiedName 'BY' ColLabelOrString "
	          "Parens(List(TabularDedupeCol)) TabularBlockByClause? TabularWithOptions?",
	          TransformTabularDedupeProcess);
	g.PrependChoice("SelectAtom", "TabularDedupeAtom");

	// 6. TABULAR PROFILE
	g.AddRule("TabularProfileSummary <- 'SUMMARY'");
	g.AddRule("TabularProfileCorrelations <- 'CORRELATIONS'");
	g.AddRule("TabularProfileSemantic <- 'SEMANTIC' 'TYPES'");
	g.AddRule("TabularProfileMode <- TabularProfileSemantic / TabularProfileCorrelations / TabularProfileSummary");
	g.AddRule("TabularProfileAtom <- 'TABULAR' 'PROFILE' TabularProfileMode? TabularSqlFlag? 'ON' QualifiedName "
	          "TabularIdentList? TabularWithOptions?",
	          TransformTabularProfileProcess);
	g.PrependChoice("SelectAtom", "TabularProfileAtom");

	// 7. TABULAR ANOMALIES
	g.AddRule("TabularAlgoIsoForest <- 'ISOLATION' 'FOREST'");
	g.AddRule("TabularAlgoDbscan <- 'DBSCAN'");
	g.AddRule("TabularAlgoOutlierTree <- 'OUTLIER' 'TREE'");
	g.AddRule("TabularAnomalyAlgo <- TabularAlgoIsoForest / TabularAlgoDbscan / TabularAlgoOutlierTree");
	g.AddRule("TabularAnomaliesAtom <- 'TABULAR' 'ANOMALIES' TabularSqlFlag? 'ON' QualifiedName TabularIdentList "
	          "'USING' TabularAnomalyAlgo TabularByClause? TabularWithOptions?",
	          TransformTabularAnomaliesProcess);
	g.AddRule("TabularAnomaliesSubquery <- 'TABULAR' 'ANOMALIES' TabularSqlFlag? 'ON' Parens(SelectStatementInternal) "
	          "TabularIdentList 'USING' TabularAnomalyAlgo TabularByClause? TabularWithOptions?",
	          TransformTabularAnomaliesSubqueryProcess);
	g.PrependChoice("SelectAtom", "TabularAnomaliesAtom");
	g.PrependChoice("SelectAtom", "TabularAnomaliesSubquery");

	// 8. TABULAR DIFF
	g.AddRule("TabularCompareClause <- 'COMPARE' TabularIdentList");
	g.AddRule("TabularUsingHash <- 'USING' 'HASH'");
	g.AddRule("TabularDiffSubquerySource <- Parens(SelectStatementInternal)");
	g.AddRule("TabularDiffSource <- TabularDiffSubquerySource / QualifiedName");
	// 'SQL' is also a valid table name, which an optional flag would swallow: one rule with and one
	// without it, and the one with it is tried first (prepended last). DIFF sql VS b fails there and
	// is read by the plain rule.
	g.AddRule("TabularDiffTablePlain <- 'TABULAR' 'DIFF' 'TABLE'? TabularDiffSource TabularVsOp TabularDiffSource 'ON' "
	          "TabularIdentList TabularCompareClause? TabularUsingHash? TabularWithOptions?",
	          TransformTabularDiffTablePlainProcess);
	g.AddRule("TabularDiffTableWithSql <- 'TABULAR' 'DIFF' 'TABLE'? 'SQL' TabularDiffSource TabularVsOp "
	          "TabularDiffSource 'ON' TabularIdentList TabularCompareClause? TabularUsingHash? TabularWithOptions?",
	          TransformTabularDiffTableWithSqlProcess);
	g.AddRule("TabularDiffSchemaPlain <- 'TABULAR' 'DIFF' 'SCHEMA' QualifiedName TabularVsOp QualifiedName",
	          TransformTabularDiffSchemaPlainProcess);
	g.AddRule("TabularDiffSchemaWithSql <- 'TABULAR' 'DIFF' 'SCHEMA' 'SQL' QualifiedName TabularVsOp QualifiedName",
	          TransformTabularDiffSchemaWithSqlProcess);
	g.PrependChoice("SelectAtom", "TabularDiffTablePlain");
	g.PrependChoice("SelectAtom", "TabularDiffTableWithSql");
	g.PrependChoice("SelectAtom", "TabularDiffSchemaPlain");
	g.PrependChoice("SelectAtom", "TabularDiffSchemaWithSql");

	// 9. SHOW TABULAR MODELS / STATUS
	g.AddRule("TabularShowModels <- 'SHOW' 'TABULAR' 'MODELS'", TransformShowTabularModelsProcess);
	g.AddRule("TabularShowStatus <- 'SHOW' 'TABULAR' 'STATUS'", TransformShowTabularStatusProcess);
	g.PrependChoice("DescribeStatement", "TabularShowModels");
	g.PrependChoice("DescribeStatement", "TabularShowStatus");

	// 10. Expression-level forms (SingleExpression — all TABULAR-prefixed)
	g.AddRule("TabularDomIban <- 'IBAN'");
	g.AddRule("TabularDomSsn <- 'SSN'");
	g.AddRule("TabularDomCreditCard <- 'CREDIT_CARD'");
	g.AddRule("TabularDomDeTaxId <- 'DE_TAX_ID'");
	g.AddRule("TabularDomNino <- 'NINO'");
	g.AddRule("TabularDomCrypto <- 'CRYPTO'");
	g.AddRule("TabularValidateSimpleDomain <- TabularDomIban / TabularDomSsn / TabularDomCreditCard / "
	          "TabularDomDeTaxId / TabularDomNino / TabularDomCrypto");

	g.AddRule("TabularMatchScoreExpr <- 'TABULAR' 'MATCH' 'SCORE' BaseExpression 'AGAINST' BaseExpression "
	          "TabularAsClause? TabularWithOptions?",
	          TransformTabularMatchScoreProcess);
	g.AddRule("TabularParseAddressExpr <- 'TABULAR' 'PARSE' 'ADDRESS' BaseExpression",
	          TransformTabularParseAddressProcess);
	g.AddRule("TabularParseVatExpr <- 'TABULAR' 'PARSE' 'VAT' BaseExpression", TransformTabularParseVatProcess);
	g.AddRule("TabularParsePhoneExpr <- 'TABULAR' 'PARSE' 'PHONE' BaseExpression TabularRegionClause? "
	          "TabularFormatClause?",
	          TransformTabularParsePhoneProcess);
	g.AddRule("TabularValidateSimpleExpr <- 'TABULAR' 'VALIDATE' TabularValidateSimpleDomain BaseExpression",
	          TransformTabularValidateSimpleProcess);
	g.AddRule("TabularValidateVatExpr <- 'TABULAR' 'VALIDATE' 'VAT' BaseExpression TabularViaClause?",
	          TransformTabularValidateVatProcess);
	g.AddRule("TabularValidatePhoneExpr <- 'TABULAR' 'VALIDATE' 'PHONE' BaseExpression TabularRegionClause?",
	          TransformTabularValidatePhoneProcess);
	g.AddRule("TabularValidateEmailExpr <- 'TABULAR' 'VALIDATE' 'EMAIL' BaseExpression TabularViaClause?",
	          TransformTabularValidateEmailProcess);
	g.AddRule("TabularMaskBasicExpr <- 'TABULAR' 'MASK' BaseExpression 'USING' ColLabelOrString",
	          TransformTabularMaskBasicProcess);
	g.AddRule("TabularMaskTypesExpr <- 'TABULAR' 'MASK' ColumnReference TabularIdentList 'USING' ColLabelOrString",
	          TransformTabularMaskTypesProcess);
	g.AddRule("TabularMaskAsTypeExpr <- 'TABULAR' 'MASK' BaseExpression 'AS' ColLabelOrString 'USING' ColLabelOrString",
	          TransformTabularMaskAsTypeProcess);
	g.AddRule("TabularExtractExpr <- 'TABULAR' 'EXTRACT' TabularIdentList 'FROM' BaseExpression TabularWithOptions?",
	          TransformTabularExtractExprProcess);

	g.PrependChoice("SingleExpression", "TabularMatchScoreExpr");
	g.PrependChoice("SingleExpression", "TabularParseAddressExpr");
	g.PrependChoice("SingleExpression", "TabularParseVatExpr");
	g.PrependChoice("SingleExpression", "TabularParsePhoneExpr");
	g.PrependChoice("SingleExpression", "TabularValidateSimpleExpr");
	g.PrependChoice("SingleExpression", "TabularValidateVatExpr");
	g.PrependChoice("SingleExpression", "TabularValidatePhoneExpr");
	g.PrependChoice("SingleExpression", "TabularValidateEmailExpr");
	g.PrependChoice("SingleExpression", "TabularMaskBasicExpr");
	g.PrependChoice("SingleExpression", "TabularMaskTypesExpr");
	g.PrependChoice("SingleExpression", "TabularMaskAsTypeExpr");
	g.PrependChoice("SingleExpression", "TabularExtractExpr");
}

} // anonymous namespace

void BuildTabularGrammarChanges(ParsedGrammar &g) {
	AppendTabularGrammar(g);
}

#if ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
vector<GrammarChange> BuildTabularGrammarChangeList() {
	GrammarChangeCollector collector;
	AppendTabularGrammar(collector);
	return std::move(collector.changes);
}
#endif

#endif // ANOFOX_HAS_PEG_DIALECT_HEADERS

void RegisterTabularPegDialect(DatabaseInstance &db) {
#if ANOFOX_HAS_PEG_DIALECT_HEADERS
	try {
		if (!RegisterDialectImpl(db, 0)) {
			AnofoxTrace(AnofoxLogLevel::Debug, "peg: this DuckDB build has no DialectExtension::Register");
		}
	} catch (InvalidInputException &ex) {
		// The extension was loaded into this database before
		if (string(ex.what()).find("already registered") == string::npos) {
			throw;
		}
		AnofoxTrace(AnofoxLogLevel::Debug, "peg: the 'tabular' dialect is already registered");
	}
#endif
#if ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
	try {
		if (!RegisterGrammarImpl(db, 0)) {
			AnofoxTrace(AnofoxLogLevel::Debug, "peg: this DuckDB build has no GrammarExtension::Register");
		}
	} catch (InvalidInputException &ex) {
		if (string(ex.what()).find("already exists") == string::npos) {
			throw;
		}
		AnofoxTrace(AnofoxLogLevel::Debug, "peg: the 'tabular' grammar extension is already registered");
	}
#endif
	(void)db; // unused without the 2.0 headers
}

void RegisterTabularPegDialect(ExtensionLoader &loader) {
	RegisterTabularPegDialect(loader.GetDatabaseInstance());
}

bool HasTabularPegDialectSupport() {
	return ANOFOX_HAS_PEG_DIALECT_HEADERS != 0;
}

bool HasTabularGrammarExtensionSupport() {
	return ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS != 0;
}

} // namespace anofox
} // namespace duckdb
