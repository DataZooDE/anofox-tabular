#include "anofox_peg_dialect.hpp"

#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/database.hpp"
#include "duckdb/parser/expression/constant_expression.hpp"
#include "duckdb/parser/expression/function_expression.hpp"
#include "duckdb/parser/expression/star_expression.hpp"
#include "duckdb/parser/parsed_data/create_info.hpp"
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
	string agg;
	string mode;
	string expression;
	string question;
	string semantic_threshold;
	string semantic_model;
	bool has_semantic_allow_remote = false;
	bool semantic_allow_remote = false;
	string right_table;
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

string ToLowerAscii(string s) {
	return StringUtil::Lower(s);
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
		out += IdStr(arg.GetName());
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
	e.column_name = JoinColumnList(TransformIdentList(transformer, bp.GetChild(1)), ", ");
	e.has_upper = true;
	e.upper = 0.0;
})
TABULAR_RULE_TRANSFORM(TransformRuleDupCount, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "duplicate_count";
	e.column_name = JoinColumnList(TransformIdentList(transformer, bp.GetChild(1)), ", ");
	ApplyBound(e, ParseCheckBound(transformer, bp.Child<OptionalParseResult>(2)));
})
TABULAR_RULE_TRANSFORM(TransformRuleValuesIn, {
	auto &bp = pr.Cast<ListParseResult>();
	e.check_type = "values_in_set";
	e.column_name = IdStr(transformer.Transform<Identifier>(bp, 2));
	auto &vals_inner = PEGTransformerFactory::ExtractResultFromParens(UnwrapToParens(bp.GetChild(5)));
	auto expr_prs = PEGTransformerFactory::ExtractParseResultsFromList(vals_inner);
	e.has_allowed_values = true;
	vector<string> raw_exprs;
	for (auto &ep : expr_prs) {
		auto expr = transformer.Transform<unique_ptr<ParsedExpression>>(ep.get());
		e.allowed_values.push_back(UnquoteIfLiteral(*expr));
		raw_exprs.push_back(expr->ToString());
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
	e.right_table = QualifiedNameToString(transformer.Transform<QualifiedName>(bp, 3));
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
	e.is_row_rule = true;
	e.row_pred_sql = e.expression;
})

#undef TABULAR_RULE_TRANSFORM

static void ApplyRuleOptionsToEntry(TabularCheckEntryData &entry, const vector<FunctionArgument> &opts) {
	for (const auto &arg : opts) {
		const string key = ToLowerAscii(IdStr(arg.GetName()));
		const string val = UnquoteIfLiteral(arg.GetExpression());
		if (key == "window_days") {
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
			if (expr.GetExpressionType() == ExpressionType::FUNCTION) {
				auto &fn = expr.Cast<FunctionExpression>();
				entry.has_allowed_values = true;
				entry.allowed_values.clear();
				for (auto &child : fn.GetArguments()) {
					entry.allowed_values.push_back(UnquoteIfLiteral(child.GetExpression()));
				}
			}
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

static string SerializeCheckSpecsJson(const string &table_name, const vector<TabularCheckEntryData> &entries,
                                      const vector<FunctionArgument> &suite_opts) {
	using namespace duckdb_yyjson;
	string filter_expr;
	string identifier_column;
	bool suite_fail_on_empty = false;
	bool has_suite_fail_on_empty = false;

	for (const auto &opt : suite_opts) {
		const string k = ToLowerAscii(IdStr(opt.GetName()));
		if (k == "filter" || k == "filter_expr") {
			filter_expr = UnquoteIfLiteral(opt.GetExpression());
		} else if (k == "by" || k == "identifier_column") {
			identifier_column = UnquoteIfLiteral(opt.GetExpression());
		} else if (k == "fail_on_empty") {
			has_suite_fail_on_empty = true;
			suite_fail_on_empty = ParseBooleanOption("TABULAR CHECK", k, UnquoteIfLiteral(opt.GetExpression()));
		} else {
			throw ParserException("TABULAR CHECK: unknown WITH option '%s' (supported: filter, by, fail_on_empty)",
			                      IdStr(opt.GetName()));
		}
	}

	struct MutDocFree {
		void operator()(yyjson_mut_doc *d) const {
			yyjson_mut_doc_free(d);
		}
	};
	std::unique_ptr<yyjson_mut_doc, MutDocFree> doc(yyjson_mut_doc_new(nullptr));
	yyjson_mut_val *arr = yyjson_mut_arr(doc.get());
	yyjson_mut_doc_set_root(doc.get(), arr);

	auto add_str = [&](yyjson_mut_val *obj, const char *k, const string &v) {
		yyjson_mut_obj_add_strcpy(doc.get(), obj, k, v.c_str());
	};

	std::unordered_map<string, idx_t> used_names;
	for (const auto &e : entries) {
		string name = AutoCheckName(e);
		auto it = used_names.find(name);
		if (it == used_names.end()) {
			used_names[name] = 1;
		} else {
			it->second++;
			name += "_" + std::to_string(it->second);
		}

		yyjson_mut_val *obj = yyjson_mut_obj(doc.get());
		add_str(obj, "check_name", name);
		add_str(obj, "check_type", e.check_type);
		add_str(obj, "table_name", table_name);
		if (!e.column_name.empty()) {
			add_str(obj, "column_name", e.column_name);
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
			yyjson_mut_val *av = yyjson_mut_arr(doc.get());
			for (const auto &v : e.allowed_values) {
				yyjson_mut_arr_add_strcpy(doc.get(), av, v.c_str());
			}
			yyjson_mut_obj_add_val(doc.get(), params, "allowed_values", av);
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
			yyjson_mut_val *lk = yyjson_mut_arr(doc.get());
			for (const auto &v : e.left_keys) {
				yyjson_mut_arr_add_strcpy(doc.get(), lk, v.c_str());
			}
			yyjson_mut_obj_add_val(doc.get(), params, "left_keys", lk);
			mark_param();
		}
		if (!e.right_keys.empty()) {
			yyjson_mut_val *rk = yyjson_mut_arr(doc.get());
			for (const auto &v : e.right_keys) {
				yyjson_mut_arr_add_strcpy(doc.get(), rk, v.c_str());
			}
			yyjson_mut_obj_add_val(doc.get(), params, "right_keys", rk);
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
			yyjson_mut_val *sc = yyjson_mut_arr(doc.get());
			for (const auto &v : e.schema_columns) {
				yyjson_mut_arr_add_strcpy(doc.get(), sc, v.c_str());
			}
			yyjson_mut_obj_add_val(doc.get(), params, "columns", sc);
			mark_param();
		}
		if (e.has_fill_missing_days) {
			yyjson_mut_obj_add_bool(doc.get(), params, "fill_missing_days", e.fill_missing_days);
			mark_param();
		}
		if (e.has_fail_on_empty) {
			yyjson_mut_obj_add_bool(doc.get(), params, "fail_on_empty", e.fail_on_empty);
			mark_param();
		} else if (has_suite_fail_on_empty && e.check_type != "schema_check") {
			yyjson_mut_obj_add_bool(doc.get(), params, "fail_on_empty", suite_fail_on_empty);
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
// Statement Transformers (SelectAtom & DescribeStatement)
//===--------------------------------------------------------------------===//

unique_ptr<SelectStatement> BuildCheckSuiteStmt(const string &table_name, bool is_sql,
                                                const vector<FunctionArgument> &suite_opts,
                                                const vector<TabularCheckEntryData> &entries) {
	for (const auto &e : entries) {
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
	const string spec_json = SerializeCheckSpecsJson(table_name, entries, suite_opts);
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(spec_json));
	return MakeTableFunctionSelect("anofox_tab_run_checks_spec", std::move(args), is_sql);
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
		sql = "SELECT *, " + all_pass + " AS _check_passed, " + failed_list + " AS _failed_checks FROM " + source_sql;
	} else if (mode_upper == "QUARANTINE") {
		// The rows are selected by the rules, not by _failed_checks: the source may already have a
		// column of that name (the output of ON VIOLATION TAG)
		sql = "SELECT *, " + failed_list + " AS _failed_checks FROM " + source_sql + " WHERE NOT " + all_pass;
	} else {
		throw ParserException("TABULAR CHECK ... ON VIOLATION: expected TAG, DROP, or QUARANTINE (got '%s')",
		                      mode_upper);
	}
	return MaybeWrapSql(ParseStandardSelect(sql), is_sql);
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
	string fn_name;
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));

	auto push_date_opt = [&](const char *name, const string &raw) {
		if (!raw.empty()) {
			args.push_back(NamedArg(name, ParseStandardExpr("DATE " + QuoteLiteral(CleanDateLiteral(raw)))));
		}
	};

	if (e.check_type == "rel_count_change") {
		fn_name = "anofox_tab_rel_count_change_events";
		args.emplace_back(ConstantExpression::String(e.date_column));
		args.emplace_back(e.count_column.empty() ? duckdb_compat::ParsedConstant(Value())
		                                         : ConstantExpression::String(e.count_column));
		args.emplace_back(e.window_days.empty() ? ParseStandardExpr("7") : ParseStandardExpr(e.window_days));
		args.emplace_back(e.has_lower ? ParseStandardExpr(std::to_string(e.lower)) : ParseStandardExpr("-0.5"));
		args.emplace_back(e.has_upper ? ParseStandardExpr(std::to_string(e.upper)) : ParseStandardExpr("0.5"));
		if (!e.reference_date.empty()) {
			args.emplace_back(ParseStandardExpr("DATE " + QuoteLiteral(CleanDateLiteral(e.reference_date))));
		}
		if (e.has_fill_missing_days) {
			args.push_back(NamedArg("fill_missing_days", ParseStandardExpr(e.fill_missing_days ? "true" : "false")));
		}
	} else if (e.check_type == "metric_anomaly_iqr") {
		fn_name = "anofox_tab_metric_anomaly_iqr_events";
		args.emplace_back(ConstantExpression::String(e.date_column));
		args.emplace_back(e.metric_column.empty() ? duckdb_compat::ParsedConstant(Value())
		                                          : ConstantExpression::String(e.metric_column));
		args.emplace_back(e.window_days.empty() ? ParseStandardExpr("30") : ParseStandardExpr(e.window_days));
		args.emplace_back(e.k.empty() ? ParseStandardExpr("1.5") : ParseStandardExpr(e.k));
		args.emplace_back(ConstantExpression::String(e.mode.empty() ? "both" : e.mode));
		if (!e.reference_date.empty()) {
			args.emplace_back(ParseStandardExpr("DATE " + QuoteLiteral(CleanDateLiteral(e.reference_date))));
		}
	} else if (e.check_type == "rolling_values_in_set") {
		fn_name = "anofox_tab_rolling_values_in_set_events";
		args.emplace_back(ConstantExpression::String(e.column_name));
		args.emplace_back(ParseStandardExpr(JoinQuotedList(e.allowed_values)));
		args.emplace_back(ConstantExpression::String(e.date_column));
		args.emplace_back(e.window_days.empty() ? ParseStandardExpr("7") : ParseStandardExpr(e.window_days));
		args.emplace_back(e.has_lower ? ParseStandardExpr(std::to_string(e.lower)) : ParseStandardExpr("1.0"));
		if (!e.reference_date.empty()) {
			args.emplace_back(ParseStandardExpr("DATE " + QuoteLiteral(CleanDateLiteral(e.reference_date))));
		}
	} else {
		throw ParserException(
		    "TABULAR CHECK EVENTS only supports rel_count_change, metric_anomaly_iqr, and rolling_values (got '%s')",
		    e.check_type);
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
	return MaybeWrapSql(ParseStandardSelect(sql), is_sql);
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

arena_ptr<TransformResultValue> TransformTabularScanPiiExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 5));
	auto cols = TransformOptIdentList(transformer, lp.Child<OptionalParseResult>(6));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	if (!cols.empty()) {
		args.push_back(NamedStrArg("columns", StringUtil::Join(cols, ",")));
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
		args.push_back(NamedStrArg("columns", StringUtil::Join(cols, ",")));
	}
	auto &by_opt = lp.Child<OptionalParseResult>(7);
	if (by_opt.HasResult()) {
		auto &by_lp = UnwrapTabularNode(by_opt.GetResult()).Cast<ListParseResult>();
		args.push_back(NamedStrArg("id_column", IdStr(transformer.Transform<Identifier>(by_lp, 1))));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_pii_audit_table", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularAuditPiiProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularAuditPiiExpr);
}

// --- TABULAR EXTRACT --------------------------------------------------------

static unique_ptr<SelectStatement> BuildTabularExtractStmt(const vector<string> &labels, const string &source_sql,
                                                           const string &col_name, bool as_spans, bool is_sql,
                                                           const vector<FunctionArgument> &opts) {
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
	return MaybeWrapSql(ParseStandardSelect(sql), is_sql);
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
			args.emplace_back(sample_size_sql.empty() ? ParseStandardExpr("1000000")
			                                          : ParseStandardExpr(sample_size_sql));
		}
		if (!exact_sql.empty()) {
			args.emplace_back(ParseStandardExpr(exact_sql));
		}
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_profile_table", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularProfileProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularProfileExpr);
}

// --- TABULAR ANOMALIES ------------------------------------------------------

arena_ptr<TransformResultValue> TransformTabularAnomaliesExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(2).HasResult();
	const string tbl = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	auto cols = TransformIdentList(transformer, lp.GetChild(5));
	if (cols.empty()) {
		throw ParserException("TABULAR ANOMALIES requires at least one column");
	}
	const bool multi = cols.size() > 1;
	const string algo_head = ExtractFirstToken(lp.GetChild(7));
	string id_col;
	if (lp.Child<OptionalParseResult>(8).HasResult()) {
		auto &by_lp = UnwrapTabularNode(lp.Child<OptionalParseResult>(8).GetResult()).Cast<ListParseResult>();
		id_col = IdStr(transformer.Transform<Identifier>(by_lp, 1));
	}
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(9));
	std::unordered_map<string, string> opt_map;
	for (const auto &o : opts) {
		opt_map[ToLowerAscii(IdStr(o.GetName()))] = ExtractWithOptionValueSql(o);
	}
	auto get_opt = [&](const char *k, const char *def) -> string {
		auto it = opt_map.find(k);
		return it != opt_map.end() ? it->second : string(def);
	};

	const bool is_iso_forest = algo_head == "ISOLATION";
	const bool is_dbscan = algo_head == "DBSCAN";
	if (is_iso_forest) {
		vector<string> allowed = {"n_trees", "sample_size", "contamination", "output_mode", "seed"};
		if (multi) {
			for (auto key : {"ndim", "coef_type", "scoring_metric", "weight_column", "ntry", "prob_pick_avg_gain"}) {
				allowed.push_back(key);
			}
		}
		ValidateAllowedWithOptions("TABULAR ANOMALIES USING ISOLATION FOREST", opts, allowed);
	} else if (is_dbscan) {
		ValidateAllowedWithOptions("TABULAR ANOMALIES USING DBSCAN", opts, {"eps", "min_pts", "output_mode"});
	} else {
		ValidateAllowedWithOptions("TABULAR ANOMALIES USING OUTLIER TREE", opts,
		                           {"output_mode", "max_depth", "max_perc_outliers", "min_size_numeric",
		                            "min_size_categ", "z_norm", "z_outlier"});
	}
	// BY <id> names the rows, so it selects the row-level output unless output_mode is given
	const char *default_mode = "'summary'";
	if (!id_col.empty()) {
		default_mode = is_iso_forest ? "'scores'" : (is_dbscan ? "'clusters'" : "'outliers'");
	}

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(tbl));
	// The multi-column functions and outlier_tree read a column list, the others one name
	const bool takes_list = multi || (!is_iso_forest && !is_dbscan);
	args.emplace_back(ConstantExpression::String(takes_list ? JoinColumnList(cols, ",") : cols[0]));
	string fn_name;

	if (is_iso_forest) {
		fn_name = multi ? "anofox_tab_isolation_forest_mv" : "anofox_tab_isolation_forest";
		if (!opt_map.empty() || !id_col.empty()) {
			args.emplace_back(ParseStandardExpr(get_opt("n_trees", "100")));
			args.emplace_back(ParseStandardExpr(get_opt("sample_size", "256")));
			args.emplace_back(ParseStandardExpr(get_opt("contamination", "0.1")));
			args.emplace_back(ParseStandardExpr(get_opt("output_mode", default_mode)));
			const bool has_mv_extra = multi && (opt_map.count("ndim") || opt_map.count("coef_type") ||
			                                    opt_map.count("scoring_metric") || opt_map.count("weight_column") ||
			                                    opt_map.count("ntry") || opt_map.count("prob_pick_avg_gain"));
			if (opt_map.count("seed") || has_mv_extra) {
				args.emplace_back(ParseStandardExpr(get_opt("seed", "NULL")));
			}
			if (has_mv_extra) {
				args.emplace_back(ParseStandardExpr(get_opt("ndim", "1")));
				args.emplace_back(ParseStandardExpr(get_opt("coef_type", "'uniform'")));
				args.emplace_back(ParseStandardExpr(get_opt("scoring_metric", "'depth'")));
				args.emplace_back(ParseStandardExpr(get_opt("weight_column", "NULL")));
				args.emplace_back(ParseStandardExpr(get_opt("ntry", "1")));
				args.emplace_back(ParseStandardExpr(get_opt("prob_pick_avg_gain", "0.0")));
			}
		}
	} else if (is_dbscan) {
		fn_name = multi ? "anofox_tab_dbscan_mv" : "anofox_tab_dbscan";
		if (!opt_map.empty() || !id_col.empty()) {
			args.emplace_back(ParseStandardExpr(get_opt("eps", "0.5")));
			args.emplace_back(ParseStandardExpr(get_opt("min_pts", "5")));
			args.emplace_back(ParseStandardExpr(get_opt("output_mode", default_mode)));
		}
	} else {
		fn_name = "anofox_tab_outlier_tree";
		args.emplace_back(ParseStandardExpr(get_opt("output_mode", default_mode)));
		if (opt_map.count("max_depth") || opt_map.count("max_perc_outliers") || opt_map.count("min_size_numeric") ||
		    opt_map.count("min_size_categ") || opt_map.count("z_norm") || opt_map.count("z_outlier")) {
			args.emplace_back(ParseStandardExpr(get_opt("max_depth", "4")));
			args.emplace_back(ParseStandardExpr(get_opt("max_perc_outliers", "0.01")));
			args.emplace_back(ParseStandardExpr(get_opt("min_size_numeric", "25")));
			args.emplace_back(ParseStandardExpr(get_opt("min_size_categ", "75")));
			args.emplace_back(ParseStandardExpr(get_opt("z_norm", "2.67")));
			args.emplace_back(ParseStandardExpr(get_opt("z_outlier", "8.0")));
		}
	}

	if (!id_col.empty()) {
		args.push_back(NamedStrArg("id_column", id_col));
	}
	return transformer.MakeResult<unique_ptr<SelectStatement>>(MakeTableFunctionSelect(fn_name, std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularAnomaliesProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularAnomaliesExpr);
}

// --- TABULAR DIFF -----------------------------------------------------------

arena_ptr<TransformResultValue> TransformTabularDiffSchemaExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string src = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	const string tgt = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 6));
	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(src));
	args.emplace_back(ConstantExpression::String(tgt));
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect("anofox_tab_diff_schema", std::move(args), is_sql));
}
arena_ptr<TransformProcess> TransformTabularDiffSchemaProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDiffSchemaExpr);
}

arena_ptr<TransformResultValue> TransformTabularDiffTableExpr(PEGTransformer &transformer, ParseResult &pr) {
	auto &lp = pr.Cast<ListParseResult>();
	const bool is_sql = lp.Child<OptionalParseResult>(3).HasResult();
	const string src = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 4));
	const string tgt = QualifiedNameToString(transformer.Transform<QualifiedName>(lp, 6));
	auto keys = TransformIdentList(transformer, lp.GetChild(8));
	auto &cmp_opt = lp.Child<OptionalParseResult>(9);
	vector<string> cmp_cols;
	if (cmp_opt.HasResult()) {
		auto &cmp_lp = UnwrapTabularNode(cmp_opt.GetResult()).Cast<ListParseResult>();
		cmp_cols = TransformIdentList(transformer, cmp_lp.GetChild(1));
	}
	const bool use_hash = lp.Child<OptionalParseResult>(10).HasResult();
	auto opts = TransformOptWithOptions(transformer, lp.Child<OptionalParseResult>(11));
	if (use_hash) {
		if (!cmp_cols.empty()) {
			throw ParserException("TABULAR DIFF: COMPARE (...) is not supported with USING HASH, which always compares "
			                      "whole rows; drop one of the two");
		}
		ValidateAllowedWithOptions("TABULAR DIFF USING HASH", opts,
		                           {"float_precision", "bisection_threshold", "bisection_factor"});
	} else {
		ValidateAllowedWithOptions("TABULAR DIFF", opts, {"compare_columns", "include_all", "float_tolerance"});
		if (!cmp_cols.empty() && HasWithOption(opts, "compare_columns")) {
			throw ParserException("TABULAR DIFF: cannot specify both COMPARE (...) and WITH (compare_columns = ...)");
		}
	}

	vector<FunctionArgument> args;
	args.emplace_back(ConstantExpression::String(src));
	args.emplace_back(ConstantExpression::String(tgt));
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
	return transformer.MakeResult<unique_ptr<SelectStatement>>(
	    MakeTableFunctionSelect(use_hash ? "anofox_tab_diff_hashdiff" : "anofox_tab_diff_joindiff", std::move(args),
	                            is_sql));
}
arena_ptr<TransformProcess> TransformTabularDiffTableProcess(PEGTransformer &transformer, ParseResult &pr) {
	return transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, TransformTabularDiffTableExpr);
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
	g.PrependChoice("SelectAtom", "TabularCheckSuite");
	g.PrependChoice("SelectAtom", "TabularCheckEvents");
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
	g.PrependChoice("SelectAtom", "TabularScanPii");
	g.PrependChoice("SelectAtom", "TabularAuditPii");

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
	g.PrependChoice("SelectAtom", "TabularAnomaliesAtom");

	// 8. TABULAR DIFF
	g.AddRule("TabularCompareClause <- 'COMPARE' TabularIdentList");
	g.AddRule("TabularUsingHash <- 'USING' 'HASH'");
	g.AddRule("TabularDiffTable <- 'TABULAR' 'DIFF' 'TABLE'? TabularSqlFlag? QualifiedName TabularVsOp QualifiedName "
	          "'ON' TabularIdentList TabularCompareClause? TabularUsingHash? TabularWithOptions?",
	          TransformTabularDiffTableProcess);
	g.AddRule("TabularDiffSchema <- 'TABULAR' 'DIFF' 'SCHEMA' TabularSqlFlag? QualifiedName TabularVsOp QualifiedName",
	          TransformTabularDiffSchemaProcess);
	g.PrependChoice("SelectAtom", "TabularDiffTable");
	g.PrependChoice("SelectAtom", "TabularDiffSchema");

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
