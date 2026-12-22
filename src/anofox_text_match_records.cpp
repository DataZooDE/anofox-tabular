#include "anofox_profile.hpp"
#include "anofox_text_record_plan.hpp"
#include "anofox_text_match_headers.hpp"
#include "anofox_phonenumber.hpp"
#include "anofox_phonenumber_metadata.hpp"
#include "anofox_text_match.hpp"
#include "anofox_text_match_rules.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_sql_utils.hpp"
#include <map>
#include <set>

namespace duckdb {
namespace anofox {
namespace text_match {
namespace {
string Literal(const string &s) {
	return "'" + EscapeSqlStringLiteral(s) + "'";
}
string TrimSQL(const string &expression) {
	return "trim(" + expression +
	       ", ' ' || chr(9) || chr(10) || chr(11) || chr(12) || chr(13) || chr(160) || chr(8199) || chr(8239))";
}
string NativeKind(const LogicalType &type, const string &column, const string &caller = "text_match_records") {
	if (type.id() == LogicalTypeId::VARCHAR)
		return "";
	if (type.id() == LogicalTypeId::DATE)
		return "date";
	if (type.IsIntegral() || type.id() == LogicalTypeId::DECIMAL)
		return "number";
	if (type == LogicalType::STRUCT({{"amount", LogicalType::DECIMAL(18, 3)}, {"currency", LogicalTypeId::VARCHAR}}))
		return "money";
	throw BinderException(caller + ": column " + Literal(column) + " has unsupported mapped type " + type.ToString() + "; serialize explicitly to VARCHAR without losing precision, or select categorical kind");
}
string Serialize(const string &name, const LogicalType &type) {
	auto column = QuoteSqlIdentifier(name);
	if (NativeKind(type, name) == "money")
		return "CASE WHEN " + column + " IS NULL THEN NULL WHEN " + column + ".amount IS NULL OR " + column +
		       ".currency IS NULL THEN '__invalid_money__' ELSE " + column + ".currency || ' ' || CAST(" + column +
		       ".amount AS VARCHAR) END";
	return "CAST(" + column + " AS VARCHAR)";
}
unique_ptr<TableRef> BindPlan(ClientContext &context, TableFunctionBindInput &input, bool typesOnly,
                               RecordTypePlan *dedupePlan = nullptr) {
	const string fn = dedupePlan ? "text_dedupe_clusters" : typesOnly ? "text_match_types" : "text_match_records";
	auto table = RequireNameArgument(input, 0, fn, "table"),
	     id = typesOnly ? string() : RequireNameArgument(input, 1, fn, "pair_id_column");
	auto param = [&](const char *name) {
		return duckdb_compat::FindNamedParameter(input.named_parameters, name);
	};
	auto flag = [&](const char *name, bool fallback) {
		auto value = param(name);
		if (!value)
			return fallback;
		if (value->IsNull())
			throw BinderException(fn + ": NULL flag " + name);
		return value->template GetValue<bool>();
	};
	bool truncate = flag("truncate", true), decide = flag("use_decide", false), remote = flag("allow_remote", false);
	auto sample = param("sample_size");
	if (sample && (sample->IsNull() || sample->GetValue<int64_t>() < 20 || sample->GetValue<int64_t>() > 10000))
		throw BinderException(fn + ": sample_size " + sample->ToString() + " must be between 20 and 10000");
	// model is an alias for decide_model; NULL means "not chosen" in either spelling.
	const auto decide_model_param = param("decide_model"), model_param = param("model");
	if (decide_model_param && model_param &&
	    (decide_model_param->IsNull() != model_param->IsNull() ||
	     (!model_param->IsNull() && decide_model_param->ToString() != model_param->ToString())))
		throw BinderException(fn + ": conflicting decide_model and model options; supply only one or identical values");
	auto effective_model_param = decide_model_param ? decide_model_param : model_param;
	if (effective_model_param && effective_model_param->IsNull())
		effective_model_param = nullptr;
	if (!decide && (remote || effective_model_param != nullptr))
		throw BinderException(fn + ": unused decide options; allow_remote/decide_model require use_decide := true "
		                           "(model is an alias for decide_model)");
	string decideModel;
	auto region = param("region");
	Value regionSetting;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_phonenumber_default_region", regionSetting);
	auto regionCode =
	    phonenumber::NormalizeRegionCode(region && !region->IsNull() ? region->ToString() : regionSetting.ToString());
	if (!phonenumber::GetMetadataForRegion(regionCode))
		throw BinderException(fn + ": unknown region " + Literal(region && !region->IsNull() ? region->ToString() : regionSetting.ToString()) + "; use a supported phone region code");
	string regionSQL = Literal(regionCode);
	auto names = [&](idx_t index) {
		if (input.inputs[index].IsNull())
			throw BinderException(fn + ": column lists cannot be NULL");
		vector<string> result;
		for (auto &value : ListValue::GetChildren(input.inputs[index])) {
			auto name = RequireNonNullArgument(&value, fn, "column");
			if (name.empty())
				throw BinderException(fn + ": empty column name");
			result.push_back(name);
		}
		if (result.empty() || result.size() > 64)
			throw BinderException(fn + ": expected 1 to 64 mapped columns");
		return result;
	};
	auto left = names(dedupePlan ? 2 : typesOnly ? 1 : 2);
	auto right = dedupePlan ? left : names(typesOnly ? 2 : 3);
	if (left.size() != right.size())
		throw BinderException(fn + ": column lists must have equal length");
	auto lc = RequireRelationColumns(context, fn, table, left), rc = RequireRelationColumns(context, fn, table, right);
	vector<string> ln, rn;
	for (auto &c : lc)
		ln.push_back(c.name);
	for (auto &c : rc)
		rn.push_back(c.name);
	RejectDuplicateColumns(fn, ln);
	RejectDuplicateColumns(fn, rn);
	if (!typesOnly) {
		auto idType = RequireRelationColumns(context, fn, table, {id})[0].type;
		if (idType.id() == LogicalTypeId::LIST || idType.id() == LogicalTypeId::STRUCT ||
		    idType.id() == LogicalTypeId::MAP || idType.id() == LogicalTypeId::ARRAY ||
		    idType.id() == LogicalTypeId::UNION)
			throw BinderException(fn + ": pair ID must be scalar/orderable");
	}
	std::map<string, string> kinds;
	auto options = duckdb_compat::FindNamedParameter(input.named_parameters, "kinds");
	if (options) {
		if (options->IsNull())
			throw BinderException(fn + ": kinds cannot be NULL");
		for (auto &entry : MapValue::GetChildren(*options)) {
			auto &children = StructValue::GetChildren(entry);
			auto key = RequireNonNullArgument(&children[0], fn, "kinds key"),
			     kind = RequireNonNullArgument(&children[1], fn, "kind");
			if (std::find(left.begin(), left.end(), key) == left.end())
                throw BinderException(fn + ": unknown kinds key " + Literal(key) + "; keys must name left columns");
            if (!kinds.emplace(key, kind).second)
                throw BinderException(fn + ": duplicate kinds key " + Literal(key) + "; specify each left column once");
		}
	}
	string fields, plans, joins, typeRows,
	    projection = typesOnly ? string() : QuoteSqlIdentifier(id) + " AS __anofox_id";
	const vector<string> supported = {"email",   "phone",         "vat",        "iban",        "number",
	                                  "date",    "money",         "identifier", "person_name", "company_name",
	                                  "address", "material_text", "free_text"};
	for (idx_t i = 0; i < left.size(); ++i) {
		auto found = kinds.find(left[i]);
        auto kind = found == kinds.end() ? "auto" : found->second;
        auto header = StringUtil::Lower(left[i]);
        StringUtil::Trim(header);
        if (kind == "auto" && text_types::HeaderHint(header) == "kind")
            kind = "kind";
        string native;
        if (kind == "kind") {
            for (auto *column : {&lc[i], &rc[i]})
                if (column->type.IsNested())
                    throw BinderException(fn + ": KIND requires a scalar column; " + column->name +
                                          " has type " + column->type.ToString());
        } else {
            auto nativeLeft = NativeKind(lc[i].type, lc[i].name, fn), nativeRight = NativeKind(rc[i].type, rc[i].name, fn);
            if (!nativeLeft.empty() && !nativeRight.empty() && nativeLeft != nativeRight)
                throw BinderException(fn + ": incompatible native families for " + left[i]);
            native = nativeLeft.empty() ? nativeRight : nativeLeft;
        }
		if (!native.empty()) {
			if (kind == "auto")
				kind = native;
			else if (kind != native && !(kind == "identifier" && native == "number"))
				throw BinderException(fn + ": kind contradicts native type for column " + Literal(left[i]) + ": kind " + Literal(kind) + ", left type " + lc[i].type.ToString() + ", right type " + rc[i].type.ToString() + "; use the native kind or serialize explicitly");
		}

		double weight;
		try {
			weight = kind == "auto" ? 0 : RecordWeight(kind);
		} catch (const std::invalid_argument &) {
			throw BinderException(fn + ": column " + Literal(left[i]) + ": unknown kind " + Literal(kind) + "; accepted kinds: auto, email, phone, vat, iban, number, date, money, identifier, person_name, company_name, address, material_text, free_text, kind");
		}
		auto a = "__anofox_left_" + std::to_string(i), b = "__anofox_right_" + std::to_string(i);
		if (!projection.empty())
			projection += ",";
        auto serialize = [&](const string &name, const LogicalType &type) {
            return kind == "kind" ? "CAST(" + QuoteSqlIdentifier(name) + " AS VARCHAR)" : Serialize(name, type);
        };
        projection += serialize(lc[i].name, lc[i].type) + " AS " + a + "," +
                      serialize(rc[i].name, rc[i].type) + " AS " + b;
		auto filled = "(" + a + " IS NOT NULL AND " + b + " IS NOT NULL AND length(" + TrimSQL(a) + ")>0 AND length(" +
		              TrimSQL(b) + ")>0)";
		auto scalar = [&](const string &selected) {
			return "anofox_tab_text_match_score(" + a + "," + b +
			       ",kind := " + Literal(selected == "kind" ? "identifier" : selected) + ",region := " + regionSQL +
			       ",truncate := " + string(truncate ? "true" : "false") + ")";
		};
		string typeKind = Literal(kind),
		       method = Literal(found != kinds.end() && found->second != "auto" ? "override"
			                    : !native.empty()                               ? "native"
			                                                                    : "header"),
		       sampled = "0::BIGINT", share = "1.0::DOUBLE", typeFrom = "", typeEvidence = "[]::VARCHAR[]",
		       confidence = "";
		string call, weightSQL = std::to_string(weight);
		if (kind != "auto")
			call = scalar(kind);
		else {
			if (decide && decideModel.empty())
				decideModel = ResolveSemanticModelForCaller(
				    context, effective_model_param ? *effective_model_param : Value(), remote, fn);
			auto tag = "__anofox_plan_" + std::to_string(i), sampleTag = tag + "_sample", votesTag = tag + "_votes",
			     rankTag = tag + "_rank";
			plans += ", " + sampleTag + " AS MATERIALIZED (SELECT value FROM (SELECT DISTINCT value FROM (SELECT " + a +
			         " COLLATE \"binary\" AS value FROM __anofox_source WHERE __valid UNION ALL SELECT " + b +
			         " COLLATE \"binary\" AS value FROM __anofox_source WHERE __valid) u WHERE value IS NOT NULL AND "
                         "CASE WHEN __anofox_text_match_input_status(value)<>'ok' THEN false ELSE length(" +
                         TrimSQL("value") + ")>0 END) d ORDER BY hash(value),value LIMIT " +
			         std::to_string(sample ? sample->GetValue<int64_t>() : 200) + ")";
            auto rawVotes = votesTag + "_raw";
            plans += ", " + rawVotes + " AS MATERIALIZED (SELECT " + TrimSQL("value") + " AS value,__anofox_text_match_detect(value," +
                     regionSQL + "," + Literal(header) + ") kind FROM " + sampleTag + ")";
            // Column-only promotion: significant-zero identifiers establish an
            // identifier family, unless signed/fractional numeric text is present.
            plans += ", " + votesTag + " AS MATERIALIZED (SELECT CASE WHEN bool_or(kind='phone' AND starts_with(value,'+')) OVER() AND "
                     "bool_and(kind IN ('phone','identifier','number','free_text','material_text') AND "
                     "regexp_full_match(value,'[+]?[0-9 /()-]+') AND "
                     "length(regexp_replace(value,'[^0-9]','','g')) BETWEEN 7 AND 15 AND "
                     "(starts_with(value,'+') OR starts_with(value,'0'))) OVER() THEN 'phone' WHEN kind='number' AND "
                     "bool_or(kind='identifier') OVER() AND NOT bool_or("
                     "regexp_full_match(" + TrimSQL("value") + ",'[+-][0-9]+([.][0-9]+)?|[0-9]+[.][0-9]+')) OVER() "
                     "THEN 'identifier' ELSE kind END kind FROM " + rawVotes + ")";

			plans += ", " + rankTag +
			         " AS (SELECT kind,count(*) n,sum(count(*)) OVER() total,lead(count(*),1,0) OVER(ORDER BY count(*) "
			         "DESC,kind) runner FROM " +
			         votesTag + " GROUP BY kind)";
			plans += ", " + tag + " AS MATERIALIZED (SELECT coalesce((SELECT kind FROM " + rankTag +
			         " WHERE kind<>'__ambiguous' AND (CASE WHEN total<20 THEN n=total WHEN kind IN "
			         "('email','phone','vat','iban','number','date','money','identifier') THEN n::DOUBLE/total>=.8 "
			         "ELSE n::DOUBLE/total>=.9 AND (n-runner)::DOUBLE/total>=.1 END) ORDER BY n DESC,kind LIMIT "
			         "1),'__ambiguous') kind)";
			auto base = tag + "_base";
			if (decide) {
				// The base CTE is the one just appended; keep its deterministic result.
				auto marker = ", " + tag + " AS MATERIALIZED";
				auto position = plans.rfind(marker);
				plans.replace(position, marker.size(), ", " + base + " AS MATERIALIZED");
				string labels = "[";
				for (auto &label : supported) {
					if (labels.size() > 1)
						labels += ",";
					labels += Literal(label);
				}
				labels += "]";
				auto dist = tag + "_distributions", answers = tag + "_answers", votes = tag + "_choices",
				     winner = tag + "_winner", fallback = tag + "_decided";
				auto guarded = GuardedSemanticChoiceSQL("value", labels, decideModel, remote, fn);
				auto eligible =
				    "(SELECT kind='__ambiguous' FROM " + base + ") AND NOT EXISTS (SELECT 1 FROM " + votesTag +
				    " WHERE kind IN "
					"('__ambiguous','email','phone','vat','iban','number','date','money','identifier','address'))";
				plans += ", " + dist + " AS MATERIALIZED (SELECT value," + guarded + " distribution FROM " + sampleTag +
				         " WHERE " + eligible + ")";
				plans +=
				    ", " + answers + " AS MATERIALIZED (SELECT * FROM " + dist + " WHERE distribution IS NOT NULL)";
				plans += ", " + votes +
				         " AS (SELECT value,label,ord,row_number() OVER(PARTITION BY value ORDER BY "
				         "map_extract_value(distribution,label) DESC NULLS LAST,ord) rank FROM " +
				         answers + " CROSS JOIN unnest(" + labels + ") WITH ORDINALITY t(label,ord))";
				plans += ", " + winner + " AS (SELECT label,count(*)::DOUBLE/nullif((SELECT count(*) FROM " +
				         sampleTag + "),0) AS __vote_share FROM " + votes +
				         " WHERE rank=1 GROUP BY label ORDER BY count(*) DESC,min(ord) LIMIT 1)";
				plans +=
				    ", " + fallback +
				    " AS (SELECT label,__vote_share,(SELECT avg(coalesce(map_extract_value(distribution,label),0)) FROM " +
				    answers + ") confidence FROM " + winner + ")";
				plans +=
				    ", " + tag +
				    " AS MATERIALIZED (SELECT CASE WHEN b.kind<>'__ambiguous' THEN b.kind WHEN d.__vote_share>=.8 AND "
					"d.confidence>=.8 THEN d.label ELSE '__ambiguous' END kind, CASE WHEN b.kind='__ambiguous' AND "
					"d.__vote_share>=.8 AND d.confidence>=.8 THEN true ELSE false END decided,d.__vote_share,d.confidence FROM " +
				    base + " b LEFT JOIN " + fallback + " d ON true)";
			}
			joins += " CROSS JOIN " + tag;
			typeKind = "nullif(" + tag + ".kind,'__ambiguous')";
			method = "CASE WHEN " + tag + ".kind='__ambiguous' THEN 'none' ELSE 'validator' END";
			sampled = "(SELECT count(*) FROM " + sampleTag + ")::BIGINT";
			share = "coalesce((SELECT n::DOUBLE/total FROM " + rankTag + " WHERE kind=" + tag + ".kind),0)::DOUBLE";
			if (decide) {
				method = "CASE WHEN " + tag + ".decided THEN 'decide' ELSE " + method + " END";
				confidence = "CASE WHEN " + tag + ".decided THEN " + tag + ".confidence ELSE " + share + " END";
				share = "CASE WHEN " + tag + ".decided THEN " + tag + ".__vote_share ELSE " + share + " END";
			}
			typeFrom = " FROM " + tag;
			typeEvidence =
			    "CASE WHEN " + tag + ".kind='__ambiguous' THEN ['unresolved_column_type'] ELSE []::VARCHAR[] END";
			call = "CASE " + tag + ".kind";
			weightSQL = "CASE " + tag + ".kind";
			for (auto &selected : supported) {
				call += " WHEN " + Literal(selected) + " THEN " + scalar(selected);
				weightSQL += " WHEN " + Literal(selected) + " THEN " + std::to_string(RecordWeight(selected));
			}
			call += " ELSE struct_pack(score := NULL::DOUBLE,kind := NULL::VARCHAR,status := CASE WHEN " + filled +
			        " THEN 'ambiguous' ELSE 'missing' END,components := MAP {}::MAP(VARCHAR,DOUBLE),evidence := "
			        "['unresolved_column_type'],truncated_a := false,truncated_b := false) END";
			weightSQL += " ELSE 0 END";
		}
        // Route malformed/oversize cells through the scalar's status-only path,
        // even when column inference could not choose a comparison kind.
        auto inputStatus = [&](const string &column) {
            return "__anofox_text_match_input_status(" + column + ")";
        };
        auto badInput = "(" + inputStatus(a) + " IN ('too_long','invalid') OR " +
                        inputStatus(b) + " IN ('too_long','invalid'))";
        call = "CASE WHEN " + badInput + " THEN " + scalar("identifier") + " ELSE " + call + " END";
		const bool lostZeros = kind == "identifier" && native == "number";
        if (dedupePlan) {
            dedupePlan->columns.push_back(lc[i].name);
            dedupePlan->categorical.push_back(kind == "kind");
            dedupePlan->lost_zeros.push_back(lostZeros);
        }
		if (lostZeros)
			typeEvidence = "['numeric_storage_lost_leading_zeros']";
		if (i)
			typeRows += " UNION ALL ";
		typeRows += "SELECT " + std::to_string(i) + " __ord," + Literal(left[i]) + " column_name," + Literal(right[i]) +
		            " right_column," + typeKind + " kind," + method + " AS type_method," + sampled + " sampled_count," + share +
		            " type_share," + (confidence.empty() ? share : confidence) + " type_confidence," + typeEvidence +
		            " type_evidence" + typeFrom;
		if (i)
			fields += ",";
		fields += "struct_pack(ord := " + std::to_string(i) + ", column_name := " + Literal(left[i]) +
		          ", right_column := " + Literal(right[i]) +
		          ", categorical := " + string(kind == "kind" ? "true" : "false") +
		          ", lost_zeros := " + string(lostZeros ? "true" : "false") + ", kind_equal := CASE WHEN " + badInput +
              " THEN NULL ELSE nfc_normalize(" +
		          TrimSQL(a) + ")=nfc_normalize(" + TrimSQL(b) + ") END, filled := CASE WHEN " + badInput + " THEN (" + a + " IS NOT NULL AND " + b + " IS NOT NULL) ELSE " + filled + " END" + ", weight := " + weightSQL +
		          ", r := CASE WHEN __valid THEN " + call + " ELSE NULL END)";
	}
	if (decide && decideModel.empty())
		throw BinderException(
		    fn + ": unused decide options; all mapped kinds are fixed by native types, headers or overrides");
	if (dedupePlan) {
        dedupePlan->projection = projection;
        dedupePlan->ctes = plans;
        dedupePlan->type_rows = typeRows;
        dedupePlan->region = regionCode;
        return nullptr;
    }
	if (typesOnly)
		return ParseSubquery("WITH __anofox_source AS MATERIALIZED (SELECT " + projection + ",true __valid FROM " +
		                         BuildQueryTableRef(table) + ")" + plans + " SELECT * EXCLUDE(__ord) FROM (" +
		                         typeRows + ") __anofox_types ORDER BY __ord",
		                     context, fn + ": failed to bind detection plan");
	string sql =
	    "WITH __anofox_source AS MATERIALIZED (SELECT " + projection + ", CASE WHEN " + QuoteSqlIdentifier(id) +
	    " IS NULL OR count(*) OVER (PARTITION BY " + QuoteSqlIdentifier(id) +
	    ")<>1 THEN error('text_match_records: pair IDs must be unique and non-NULL') ELSE true END __valid FROM " +
	    BuildQueryTableRef(table) + ")" + plans +
	    ", __anofox_fields AS MATERIALIZED (SELECT __anofox_id AS record_pair_id, unnest([" + fields +
	    "]) f FROM __anofox_source" + joins + "), __anofox_agg AS (SELECT record_pair_id,";
	sql += "count(*) FILTER(WHERE NOT f.categorical)::BIGINT m, count(*) FILTER(WHERE NOT f.categorical AND "
	       "f.filled AND NOT list_contains(f.r.evidence,'unresolved_column_type') AND NOT (coalesce(f.r.kind,'') IN ('phone','vat') AND f.r.status='invalid'))::BIGINT filled, count(*) FILTER(WHERE NOT f.categorical AND f.r.status='ok')::BIGINT usable,";
	for (auto status : {"invalid", "ambiguous", "unavailable", "too_long"})
		sql += "count(*) FILTER(WHERE NOT f.categorical AND f.filled AND NOT list_contains(f.r.evidence,'unresolved_column_type') AND NOT (coalesce(f.r.kind,'') IN ('phone','vat') AND f.r.status='invalid') AND f.r.status=" + Literal(status) +
		       ")::BIGINT n_" + status + ",";
	sql += "count(*) FILTER(WHERE NOT f.categorical AND f.r.status='invalid')::BIGINT reported_invalid, "
           "bool_or(f.categorical AND f.r.status='invalid') kind_invalid, "
           "bool_or(f.categorical AND f.r.status='too_long') kind_too_long, "
           "bool_or(f.categorical AND f.filled AND NOT f.kind_equal) kc, sum(f.r.score*f.weight) FILTER(WHERE NOT "
	       "f.categorical AND f.filled) numerator, sum(f.weight) FILTER(WHERE NOT f.categorical AND f.filled AND "
	       "f.r.status='ok') denominator,";
	sql +=
	    "count(*) FILTER(WHERE NOT f.categorical AND f.r.score=0 AND (map_contains(f.r.components,'normalized_equal') "
		"OR coalesce(f.r.components['strict_conflict'],0)=1 OR coalesce(f.r.components['attribute_conflict'],0)=1))::BIGINT conflicts,";
	sql +=
	    "list(struct_pack(column_name := f.column_name,right_column := f.right_column,score := CASE WHEN f.categorical "
		"THEN NULL::DOUBLE ELSE f.r.score END,status := coalesce(f.r.status,'missing'),components := CASE WHEN "
		"f.categorical THEN MAP {}::MAP(VARCHAR,DOUBLE) ELSE coalesce(f.r.components,MAP {}::MAP(VARCHAR,DOUBLE)) "
		"END,evidence := CASE WHEN f.categorical AND f.filled AND NOT f.kind_equal THEN ['kind_conflict'] ELSE "
		"list_concat(coalesce(f.r.evidence,[]::VARCHAR[]),CASE WHEN f.lost_zeros THEN "
		"['numeric_storage_lost_leading_zeros'] ELSE []::VARCHAR[] END) END,truncated_a := "
		"coalesce(f.r.truncated_a,false),truncated_b := coalesce(f.r.truncated_b,false)) ORDER BY f.ord) record_fields "
		"FROM __anofox_fields GROUP BY record_pair_id), __anofox_status AS (SELECT *, CASE WHEN usable<2 THEN "
		"'insufficient' WHEN kind_invalid THEN 'invalid' WHEN kind_too_long THEN 'too_long' WHEN kc THEN 'ok' WHEN n_invalid>0 THEN 'invalid' WHEN n_ambiguous>0 THEN 'ambiguous' WHEN "
		"n_unavailable>0 THEN 'unavailable' WHEN n_too_long>0 THEN 'too_long' ELSE 'ok' END status FROM __anofox_agg) "
		"SELECT record_pair_id, CASE WHEN status<>'ok' THEN NULL WHEN kc THEN 0 ELSE numerator/denominator END::DOUBLE "
		"record_score,status record_status,CASE WHEN m=0 THEN 0 ELSE usable::DOUBLE/m END record_coverage,usable "
		"record_compared_columns,m record_total_columns,(m-filled)::BIGINT record_missing_columns,reported_invalid "
		"record_invalid_columns,n_ambiguous record_ambiguous_columns,n_unavailable "
		"record_unavailable_columns,n_too_long record_too_long_columns,conflicts record_strict_conflicts,record_fields "
		"FROM __anofox_status";
	return ParseSubquery(sql, context, fn + ": failed to bind comparison plan");
}
unique_ptr<TableRef> RecordsBind(ClientContext &context, TableFunctionBindInput &input) {
	return BindPlan(context, input, false);
}
unique_ptr<TableRef> TypesBind(ClientContext &context, TableFunctionBindInput &input) {
	return BindPlan(context, input, true);
}
} // namespace
RecordTypePlan BuildDedupeTypePlan(ClientContext &context, TableFunctionBindInput &input) {
    RecordTypePlan result;
    BindPlan(context, input, true, &result);
    return result;
}
void RegisterRecordFunctions(ExtensionLoader &loader) {
	TableFunction fn("anofox_tab_text_match_records",
	                 {LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR, LogicalType::LIST(LogicalTypeId::VARCHAR),
	                  LogicalType::LIST(LogicalTypeId::VARCHAR)},
	                 nullptr, nullptr);
	fn.bind_replace = RecordsBind;
	duckdb_compat::NameArguments(fn, {"table_name", "pair_id_column", "left_columns", "right_columns"});
	for (auto name : {"use_decide", "allow_remote", "truncate"})
		duckdb_compat::AddNamedParameter(fn, name, LogicalTypeId::BOOLEAN);
	for (auto name : {"region", "decide_model", "model"})
		duckdb_compat::AddNamedParameter(fn, name, LogicalTypeId::VARCHAR);
	duckdb_compat::AddNamedParameter(fn, "sample_size", LogicalTypeId::BIGINT);
	duckdb_compat::AddNamedParameter(fn, "kinds", LogicalType::MAP(LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR));
	FunctionDescription recordDescription;
	recordDescription.description =
	    "Compares mapped column pairs per record using validator-first type inference, optional decide classification, "
	    "weighted scores and strict conflict counts. Optional arguments are named-only; output renames the key column "
	    "to record_pair_id, and address columns load libpostal (~3 GB RSS on first use).";
	recordDescription.parameter_names = {"table_name", "pair_id_column", "left_columns", "right_columns"};
	RegisterTableFunctionWithAlias(loader, fn, "text_match_records", {std::move(recordDescription)});
	TableFunction types(
	    "anofox_tab_text_match_types",
	    {LogicalTypeId::VARCHAR, LogicalType::LIST(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalTypeId::VARCHAR)},
	    nullptr, nullptr);
	types.bind_replace = TypesBind;
	duckdb_compat::NameArguments(types, {"table_name", "left_columns", "right_columns"});
	for (auto name : {"use_decide", "allow_remote"})
		duckdb_compat::AddNamedParameter(types, name, LogicalTypeId::BOOLEAN);
	for (auto name : {"region", "decide_model", "model"})
		duckdb_compat::AddNamedParameter(types, name, LogicalTypeId::VARCHAR);
	duckdb_compat::AddNamedParameter(types, "sample_size", LogicalTypeId::BIGINT);
	duckdb_compat::AddNamedParameter(types, "kinds", LogicalType::MAP(LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR));
	FunctionDescription typesDescription;
	typesDescription.description =
	    "Inspects mapped column pairs and reports inferred semantic kinds, inference method and evidence without scoring rows. "
	    "Optional arguments are named-only.";
	typesDescription.parameter_names = {"table_name", "left_columns", "right_columns"};
	RegisterTableFunctionWithAlias(loader, types, "text_match_types", {std::move(typesDescription)});
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
