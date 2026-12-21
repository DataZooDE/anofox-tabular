#include "anofox_text_dedupe_plan.hpp"
#include "anofox_text_dedupe_candidates.hpp"
#include "anofox_sql_utils.hpp"
#include "duckdb_compat.hpp"
#include <algorithm>
#include <cmath>

namespace duckdb {
namespace anofox {
namespace dedupe {
namespace {
constexpr const char *NAME = "text_dedupe_clusters";
string Literal(const string &value) { return "'" + EscapeSqlStringLiteral(value) + "'"; }
bool OrderedKey(const LogicalType &type) {
    if (type.IsIntegral() || type.id() == LogicalTypeId::DECIMAL) return true;
    switch (type.id()) {
    case LogicalTypeId::VARCHAR:
    case LogicalTypeId::UUID:
    case LogicalTypeId::DATE:
    case LogicalTypeId::TIME:
    case LogicalTypeId::TIME_TZ:
    case LogicalTypeId::TIMESTAMP:
    case LogicalTypeId::TIMESTAMP_SEC:
    case LogicalTypeId::TIMESTAMP_MS:
    case LogicalTypeId::TIMESTAMP_NS:
    case LogicalTypeId::TIMESTAMP_TZ:
        return true;
    default: return false;
    }
}
void CheckKey(const ResolvedColumn &column, const string &role) {
    if (!OrderedKey(column.type))
        throw BinderException(string(NAME) + ": " + role + " column " + Literal(column.name) + " has type " +
            column.type.ToString() + "; expected integer, decimal, date/time, UUID or VARCHAR");
}
string KeyExpression(const ResolvedColumn &column) {
    auto expression = QuoteSqlIdentifier(column.name);
    if (column.type.id() == LogicalTypeId::VARCHAR) expression += " COLLATE \"binary\"";
    return expression;
}
}
SQLPlan BindSQLPlan(ClientContext &context, TableFunctionBindInput &input) {
    SQLPlan plan;
    auto table = RequireNameArgument(input,0,NAME,"table");
    auto id_name = RequireNameArgument(input,1,NAME,"id_column");
    auto param = [&](const char *name) { return duckdb_compat::FindNamedParameter(input.named_parameters,name); };
    auto bounded = [&](const char *name, int64_t fallback, int64_t minimum, int64_t maximum) {
        auto value = param(name);
        if (!value) return fallback;
        if (value->IsNull() || value->GetValue<int64_t>() < minimum || value->GetValue<int64_t>() > maximum)
            throw BinderException(string(NAME) + ": " + name + " " + value->ToString() + " must be between " +
                std::to_string(minimum) + " and " + std::to_string(maximum));
        return value->GetValue<int64_t>();
    };
    plan.block_k = bounded("block_k",20,1,1000);
    plan.max_strict_group = bounded("max_strict_group",1000,2,1000);
    auto threshold = param("threshold");
    if (!threshold || threshold->IsNull()) {
        plan.threshold = 0.93;
    } else {
        plan.threshold = threshold->GetValue<double>();
        if (!std::isfinite(plan.threshold) || plan.threshold < 0 || plan.threshold > 1)
            throw BinderException(string(NAME) + ": threshold " + threshold->ToString() + " must be finite and between 0 and 1");
    }
    if (auto output = param("output")) {
        if (output->IsNull() || (output->ToString() != "clusters" && output->ToString() != "pairs"))
            throw BinderException(string(NAME) + ": output " + output->ToString() + " must be 'clusters' or 'pairs'");
        plan.pairs = output->ToString() == "pairs";
    }
    if (auto retrieval = param("retrieval")) {
        const auto val = retrieval->ToString();
        if (retrieval->IsNull() || (val != "auto" && val != "exact" && val != "duckir" && val != "vss"))
            throw BinderException(string(NAME) + ": retrieval " + val + " must be 'auto', 'exact', 'duckir' or 'vss'");
        if (!IS_DUCKDB_2_OR_LATER && (val == "duckir" || val == "vss"))
            throw BinderException(string(NAME) + ": retrieval '" + val + "' requires DuckDB 2.0+");
        plan.retrieval = val;
    }
    auto id = RequireRelationColumns(context,NAME,table,{id_name})[0];
    CheckKey(id,"id");
    plan.id_type = id.type;
    plan.id_column = id.name;
    vector<string> block_names;
    if (auto blocks = param("block_by")) {
        if (blocks->IsNull()) throw BinderException("text_dedupe_clusters: block_by cannot be NULL");
        for (const auto &value : ListValue::GetChildren(*blocks)) {
            auto name = RequireNonNullArgument(&value,NAME,"column");
            if (name.empty()) throw BinderException("text_dedupe_clusters: empty column name");
            block_names.push_back(name);
        }
        if (block_names.size() > 64) throw BinderException("text_dedupe_clusters: expected 0 to 64 block columns");
    }
    vector<ResolvedColumn> blocks;
    if (!block_names.empty()) blocks = RequireRelationColumns(context,NAME,table,block_names);
    for (const auto &block : blocks) {
        CheckKey(block,"block");
        plan.block_columns.push_back(block.name);
    }
    RejectDuplicateColumns(NAME,plan.block_columns);
    plan.fields = text_match::BuildDedupeTypePlan(context,input);
    if (std::count(plan.fields.categorical.begin(),plan.fields.categorical.end(),false) < 2)
        throw BinderException("text_dedupe_clusters: expected at least 2 non-KIND mapped columns; record scoring needs two usable ordinary fields");
    if (auto truncate = param("truncate")) plan.truncate = truncate->GetValue<bool>(); // shared plan validates NULL
    const auto id_expression = KeyExpression(id);
    auto duplicate_literal = "CAST(" + QuoteSqlIdentifier(id.name) + " AS VARCHAR)";
    if (!id.type.IsNumeric())
        duplicate_literal = "chr(39)||replace(" + duplicate_literal + ",chr(39),chr(39)||chr(39))||chr(39)";
    string projection = plan.fields.projection + "," + id_expression + " AS __dedupe_id," + QuoteSqlIdentifier(id.name) + " AS __dedupe_id_raw";
    string ordering;
    for (idx_t i=0;i<blocks.size();++i) {
        auto alias = "__dedupe_block_" + std::to_string(i);
        projection += "," + KeyExpression(blocks[i]) + " AS " + alias;
        if (!ordering.empty()) ordering += ",";
        ordering += alias + " NULLS FIRST";
    }
    if (!ordering.empty()) ordering += ",";
    ordering += "__dedupe_id";
    const auto valid = "CASE WHEN " + QuoteSqlIdentifier(id.name) + " IS NULL THEN error(" +
        Literal(string(NAME) + ": NULL id in column " + Literal(id.name)) + ") WHEN count(*) OVER(PARTITION BY " +
        id_expression + ")<>1 THEN error(" + Literal(string(NAME) + ": duplicate id ") + "||" + duplicate_literal +
        "||" + Literal(" in column " + Literal(id.name)) + ") ELSE true END __valid";
    plan.source_cte = "WITH __anofox_source_raw AS MATERIALIZED (SELECT * FROM " + BuildQueryTableRef(table) +
        "), __anofox_source AS MATERIALIZED (SELECT " + projection + "," + valid +
        " FROM __anofox_source_raw)" + plan.fields.ctes;
    plan.ordered_source = "SELECT * FROM __anofox_source WHERE __valid ORDER BY " + ordering;
    return plan;
}
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
