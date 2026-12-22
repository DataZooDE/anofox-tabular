#include "catch.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_peg_dialect.hpp"
#include "anofox_tabular_extension.hpp"

#include "duckdb.hpp"
#include "duckdb/main/connection.hpp"
#include "duckdb/parser/parser.hpp"
#include "duckdb_compat.hpp"

#include <atomic>
#include <string>
#include <utility>

using namespace duckdb;
using namespace duckdb::anofox;

namespace {

#define REQUIRE_NO_FAIL(x)                                                                                             \
	do {                                                                                                               \
		auto nf_result = (x);                                                                                          \
		INFO(nf_result->GetError());                                                                                   \
		REQUIRE(!nf_result->HasError());                                                                               \
	} while (0)

static string ColNameStr(const string &name) {
	return name;
}
template <class T>
static auto ColNameStr(const T &id) -> decltype(id.GetIdentifierName()) {
	return id.GetIdentifierName();
}

string GetScalarString(unique_ptr<QueryResult> res) {
	REQUIRE(res);
	REQUIRE(!res->HasError());
	auto chunk = res->Fetch();
	REQUIRE(chunk);
	REQUIRE(chunk->size() >= 1);
	return chunk->GetValue(0, 0).ToString();
}

int64_t GetScalarInt64(unique_ptr<QueryResult> res) {
	REQUIRE(res);
	REQUIRE(!res->HasError());
	auto chunk = res->Fetch();
	REQUIRE(chunk);
	REQUIRE(chunk->size() >= 1);
	return chunk->GetValue(0, 0).GetValue<int64_t>();
}

string ParseToSql(ClientContext &context, const string &sql) {
	auto stmts = duckdb_compat::ParseStatements(context, sql);
	REQUIRE(stmts.size() == 1);
	return stmts[0]->ToString();
}

void SetupTabular(DuckDB &db, Connection &con) {
	db.LoadStaticExtension<AnofoxTabularExtension>();
	REQUIRE_NO_FAIL(con.Query("SET anofox_tab_trace_level = 'warn'"));
	REQUIRE_NO_FAIL(con.Query("SET current_dialect = 'tabular'"));
}

void CheckError(Connection &con, const string &sql, const string &expected) {
	auto res = con.Query(sql);
	INFO(sql);
	REQUIRE(res->HasError());
	INFO(res->GetError());
	CHECK(res->GetError().find(expected) != string::npos);
}

//! The status of the single check in a TABULAR CHECK statement
string CheckStatus(Connection &con, const string &check_sql) {
	INFO(check_sql);
	return GetScalarString(con.Query("SELECT status FROM (" + check_sql + ")"));
}

std::atomic<int64_t> decide_calls {0};
std::atomic<bool> decide_stub_remote {false};

//! Stands in for anofox_decide: decide_probability answers 0.9, and decide_models() lists a local
//! default model and a hosted one. The macro is committed and not TEMP: the model lookup runs on a
//! sibling connection.
void RegisterDecideMock(DuckDB &db, Connection &con) {
	ExtensionLoader loader(*db.instance, "anofox_decide_mock");
	const LogicalType varchar(LogicalTypeId::VARCHAR);
	ScalarFunction probability("decide_probability", {varchar, varchar, varchar}, LogicalType(LogicalTypeId::DOUBLE),
	                           [](DataChunk &args, ExpressionState &, Vector &result) {
		                           for (idx_t row = 0; row < args.size(); row++) {
			                           decide_calls++;
			                           result.SetValue(row, Value::DOUBLE(0.9));
		                           }
	                           });
	FunctionDescription desc;
	desc.parameter_names = {"text", "question", "model"};
	// Allow model := '...' as a named argument on DuckDB 2.0 (RegisterScalarFunction only sets display names).
	duckdb_compat::NameArguments(probability, desc.parameter_names);
	RegisterScalarFunction(loader, std::move(probability), {std::move(desc)});

	ScalarFunction stub_provider(
	    "decide_mock_stub_provider", {varchar}, varchar, [](DataChunk &args, ExpressionState &, Vector &result) {
		    const bool remote = decide_stub_remote.load();
		    for (idx_t row = 0; row < args.size(); row++) {
			    const auto q = args.data[0].GetValue(row).ToString();
			    const bool binding = q.rfind("SELECT model, provider, mode, is_default FROM decide_models()", 0) == 0;
			    result.SetValue(row, Value(remote && !binding ? "openai" : "stub"));
		    }
	    });
	duckdb_compat::SetStability(stub_provider, FunctionStability::VOLATILE);
	RegisterScalarFunction(loader, std::move(stub_provider), {});

	ScalarFunction stub_mode(
	    "decide_mock_stub_mode", {varchar}, varchar, [](DataChunk &args, ExpressionState &, Vector &result) {
		    const bool remote = decide_stub_remote.load();
		    for (idx_t row = 0; row < args.size(); row++) {
			    const auto q = args.data[0].GetValue(row).ToString();
			    const bool binding = q.rfind("SELECT model, provider, mode, is_default FROM decide_models()", 0) == 0;
			    result.SetValue(row, Value(remote && !binding ? "remote" : "local"));
		    }
	    });
	duckdb_compat::SetStability(stub_mode, FunctionStability::VOLATILE);
	RegisterScalarFunction(loader, std::move(stub_mode), {});

	decide_stub_remote = false;
	REQUIRE_NO_FAIL(con.Query("CREATE OR REPLACE MACRO decide_models() AS TABLE "
	                          "SELECT 'stub' AS model, decide_mock_stub_provider(current_query()) AS provider, "
	                          "decide_mock_stub_mode(current_query()) AS \"mode\", true AS is_default "
	                          "UNION ALL SELECT 'hosted', 'openai', 'remote', false"));
	decide_calls = 0;
}

} // namespace

TEST_CASE("test/TABULAR PEG dialect registration and activation", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	db.LoadStaticExtension<AnofoxTabularExtension>();
	Connection con(db);

	CHECK(GetScalarString(con.Query("SELECT dialect_name FROM duckdb_dialects() WHERE dialect_name = 'tabular'")) ==
	      "tabular");

	REQUIRE_NO_FAIL(con.Query("SET current_dialect = 'tabular'"));
	CHECK(GetScalarString(con.Query("SELECT current_setting('current_dialect')")) == "tabular");
}

TEST_CASE("test/TABULAR PEG contextual keyword safety", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);

	// Standard SQL EXTRACT, MAP, CHECK, and identifiers matching dialect words remain untouched.
	CHECK(GetScalarInt64(con.Query("SELECT EXTRACT(YEAR FROM TIMESTAMP '2026-03-15 10:20:30')::BIGINT")) == 2026);
	CHECK(GetScalarInt64(con.Query("SELECT CAST(EXTRACT(EPOCH FROM TIMESTAMP '1970-01-01 00:00:42') AS BIGINT)")) == 42);
	CHECK(GetScalarString(con.Query("SELECT (MAP {'a': 1, 'b': 2})['a']::VARCHAR")) == "1");
	CHECK(GetScalarString(con.Query("SELECT (MAP(['x'], [9]))['x']::VARCHAR")) == "9");

	REQUIRE_NO_FAIL(con.Query("CREATE TEMP TABLE tabular (id INT CHECK (id > 0), mask VARCHAR, profile VARCHAR, "
	                          "diff VARCHAR, anomalies VARCHAR, validate VARCHAR, parse VARCHAR, match VARCHAR, "
	                          "scan VARCHAR, audit VARCHAR, extract VARCHAR, map VARCHAR, events VARCHAR, "
	                          "violation VARCHAR, quarantine VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO tabular VALUES (1,'m','p','d','a','v','pa','ma','s','au','e','mp','ev','vi','q')"));
	CHECK(GetScalarString(con.Query(
	          "SELECT tabular.mask, mask m, profile p, diff d, anomalies, validate, parse, match, scan, audit, "
	          "extract, map, events, violation, quarantine FROM tabular")) == "m");
	CHECK(GetScalarString(con.Query("SELECT mask FROM tabular WHERE mask = 'm'")) == "m");
	CHECK(GetScalarString(con.Query("SELECT tabular FROM (VALUES ('ok')) t(tabular)")) == "ok");
}

TEST_CASE("test/TABULAR PEG AST lowering for all verbs and expressions", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);

	SECTION("TABULAR CHECK suite, SQL mode, EVENTS, and ON VIOLATION") {
		auto suite = ParseToSql(
		    *con.context,
		    "TABULAR CHECK ON orders WITH (filter := 'order_date >= ${today-7}', by = 'region') ("
		    "  volume >= 100,"
		    "  null_rate(email) <= 0.01,"
		    "  distinct_count(customer_id) >= 50,"
		    "  unique(order_id),"
		    "  values(status) IN ('open', 'paid') >= 0.99,"
		    "  regex(email) MATCHES '^[^@]+@[^@]+$' >= 0.98,"
		    "  expect(amount > 0 AND amount < 1000000) >= 0.995,"
		    "  agg(avg(amount)) BETWEEN 10 AND 500,"
		    "  freshness(updated_at) <= 3600,"
		    "  schema HAS (order_id, email, amount),"
		    "  match_rate(customer_id) IN customers(id) >= 0.99,"
		    "  semantic(notes, 'Valid business expense') >= 0.90 (threshold := 0.65) WARN,"
		    "  rel_count_change(order_date) BETWEEN -0.3 AND 0.5 (window_days := 14),"
		    "  metric_anomaly_iqr(order_date, amount) (window_days := 30, k := 3.0),"
		    "  rolling_values(order_date, status) (window_days := 14)"
		    ")");
		CHECK(suite.find("anofox_tab_run_checks_spec(") != string::npos);
		CHECK(suite.find("\"volume\"") != string::npos);
		CHECK(suite.find("\"null_rate\"") != string::npos);
		CHECK(suite.find("\"semantic_check\"") != string::npos);
		CHECK(suite.find("\"monitor_only\":true") != string::npos);
		CHECK(suite.find("\"identifier_column\":\"region\"") != string::npos);

		auto sql_mode = ParseToSql(*con.context, "TABULAR CHECK SQL ON orders (volume >= 100)");
		CHECK((sql_mode.find("AS sql") != string::npos || sql_mode.find("AS \"sql\"") != string::npos));
		CHECK(sql_mode.find("anofox_tab_run_checks_spec") != string::npos);

		auto ev = ParseToSql(
		    *con.context,
		    "TABULAR CHECK EVENTS ON orders (rel_count_change(order_date) (window_days := 14, start_date := DATE '2026-01-01', end_date := DATE '2026-01-31'))");
		CHECK(ev.find("anofox_tab_rel_count_change_events(") != string::npos);

		auto tag = ParseToSql(
		    *con.context,
		    "TABULAR CHECK ON raw_orders (pos_amt: amount > 0, not_null(customer_id), "
		    "valid_email: TABULAR VALIDATE EMAIL email) ON VIOLATION TAG");
		CHECK(tag.find("_check_passed") != string::npos);
		CHECK(tag.find("_failed_checks") != string::npos);
		CHECK(tag.find("anofox_tab_email_is_valid") != string::npos);

		auto drop = ParseToSql(*con.context,
		                       "TABULAR CHECK ON (SELECT * FROM raw_orders) (amount > 0) ON VIOLATION DROP");
		CHECK(drop.find("WHERE") != string::npos);
		CHECK(drop.find("COALESCE") != string::npos);

		auto quar = ParseToSql(*con.context,
		                       "TABULAR CHECK ON raw_orders (amount > 0) ON VIOLATION QUARANTINE");
		CHECK(quar.find("_failed_checks") != string::npos);
		// The rules select the rows, not the generated _failed_checks column
		REQUIRE(quar.rfind("WHERE") != string::npos);
		CHECK(quar.find("NOT", quar.rfind("WHERE")) != string::npos);
		CHECK(quar.find("len(") == string::npos);

		// Dataset-only rules rejected under ON VIOLATION
		auto bad = con.Query("TABULAR CHECK ON raw_orders (volume >= 100) ON VIOLATION DROP");
		REQUIRE(bad->HasError());
		CHECK(bad->GetError().find("ON VIOLATION") != string::npos);
	}

	SECTION("TABULAR MASK, SCAN PII, AUDIT PII") {
		auto m = ParseToSql(*con.context,
		                    "TABULAR MASK ON customers ("
		                    "  email USING partial,"
		                    "  full_name AS NAME USING partial,"
		                    "  notes (EMAIL, PHONE) USING redact"
		                    ")");
		CHECK(m.find("REPLACE") != string::npos);
		CHECK(m.find("anofox_tab_pii_mask(email, 'partial')") != string::npos);
		CHECK(m.find("anofox_tab_pii_mask_value(full_name, 'NAME', 'partial')") != string::npos);
		CHECK(m.find("anofox_tab_pii_mask(notes, 'redact',") != string::npos);

		auto ms = ParseToSql(*con.context, "TABULAR MASK ON (SELECT email FROM customers) (email USING hash)");
		CHECK(ms.find("anofox_tab_pii_mask(email, 'hash')") != string::npos);

		auto sc = ParseToSql(*con.context, "TABULAR SCAN PII ON customers (email, note)");
		CHECK(sc.find("anofox_tab_pii_scan_table('customers'") != string::npos);

		auto au = ParseToSql(*con.context, "TABULAR AUDIT PII ON customers (email) BY customer_id");
		CHECK(au.find("anofox_tab_pii_audit_table('customers'") != string::npos);
		CHECK(au.find("id_column := 'customer_id'") != string::npos);
	}

	SECTION("TABULAR EXTRACT default AS COLUMNS, explicit AS SPANS, subquery, expression") {
		auto cols = ParseToSql(*con.context, "TABULAR EXTRACT (quantity, unit) FROM order_notes.note WITH (threshold := 0.5)");
		CHECK(cols.find("anofox_tab_text_extract(") != string::npos);
		CHECK(cols.find("EXCLUDE (__anofox_spans)") != string::npos);
		CHECK((cols.find("s.\"type\" = 'quantity'") != string::npos ||
		       cols.find("s.type = 'quantity'") != string::npos));

		auto spans = ParseToSql(*con.context,
		                        "TABULAR EXTRACT (quantity, unit) FROM (SELECT id, note FROM order_notes).note AS SPANS");
		CHECK((spans.find("UNNEST(") != string::npos || spans.find("unnest(") != string::npos));
		CHECK(spans.find("anofox_tab_text_extract(") != string::npos);

		auto expr = ParseToSql(*con.context, "SELECT TABULAR EXTRACT (qty, unit) FROM note WITH (threshold := 0.4) FROM t");
		CHECK(expr.find("anofox_tab_text_extract(note,") != string::npos);
		CHECK(expr.find("threshold := 0.4") != string::npos);
	}

	SECTION("TABULAR MAP, MATCH, PROFILE, ANOMALIES, DIFF, SHOW TABULAR") {
		auto mp = ParseToSql(*con.context,
		                     "TABULAR MAP description FROM requests TO CATALOGUE materials (material_id, description) "
		                     "WITH (min_score := 0.75, numbers = true)");
		CHECK(mp.find("anofox_tab_text_map_to_catalogue('requests', 'description', 'materials', 'material_id', 'description'") != string::npos);
		CHECK(mp.find("min_score := 0.75") != string::npos);
		CHECK(mp.find("numbers := true") != string::npos);

		auto mt = ParseToSql(*con.context,
		                     "TABULAR MATCH ON candidate_pairs BY pair_id ("
		                     "  name_a = name_b AS company_name,"
		                     "  email_a = email_b AS email"
		                     ") WITH (region := 'DE', use_decide := false)");
		CHECK(mt.find("anofox_tab_text_match_records('candidate_pairs', 'pair_id'") != string::npos);
		CHECK(mt.find("kinds :=") != string::npos);
		CHECK(mt.find("'company_name'") != string::npos);

		auto mty = ParseToSql(*con.context, "TABULAR MATCH TYPES ON candidate_pairs (name_a = name_b)");
		CHECK(mty.find("anofox_tab_text_match_types('candidate_pairs'") != string::npos);

		auto pr = ParseToSql(*con.context, "TABULAR PROFILE ON orders (amount, email) WITH (exact := true)");
		CHECK(pr.find("anofox_tab_profile_table('orders'") != string::npos);
		CHECK(ParseToSql(*con.context, "TABULAR PROFILE SUMMARY ON orders").find("anofox_tab_profile_summary('orders')") != string::npos);
		CHECK(ParseToSql(*con.context, "TABULAR PROFILE CORRELATIONS ON orders (amount, qty)").find("anofox_tab_profile_correlations('orders'") != string::npos);
		CHECK(ParseToSql(*con.context, "TABULAR PROFILE SEMANTIC TYPES ON orders WITH (sample_size := 50)").find("anofox_tab_profile_semantic_types('orders'") != string::npos);

		auto iso1 = ParseToSql(*con.context, "TABULAR ANOMALIES ON readings (temperature) USING ISOLATION FOREST BY reading_id WITH (contamination := 0.05)");
		CHECK(iso1.find("anofox_tab_isolation_forest('readings', 'temperature'") != string::npos);
		auto iso2 = ParseToSql(*con.context, "TABULAR ANOMALIES ON readings (temperature, humidity) USING ISOLATION FOREST BY reading_id WITH (contamination := 0.05)");
		CHECK(iso2.find("anofox_tab_isolation_forest_mv('readings', 'temperature,humidity'") != string::npos);
		auto db1 = ParseToSql(*con.context, "TABULAR ANOMALIES ON readings (temperature) USING DBSCAN WITH (eps := 2.0)");
		CHECK(db1.find("anofox_tab_dbscan('readings', 'temperature'") != string::npos);
		auto db2 = ParseToSql(*con.context, "TABULAR ANOMALIES ON readings (temperature, humidity) USING DBSCAN");
		CHECK(db2.find("anofox_tab_dbscan_mv('readings', 'temperature,humidity'") != string::npos);
		auto ot = ParseToSql(*con.context, "TABULAR ANOMALIES ON staff (level, salary) USING OUTLIER TREE BY staff_id");
		CHECK(ot.find("anofox_tab_outlier_tree('staff', 'level,salary'") != string::npos);

		auto df = ParseToSql(*con.context, "TABULAR DIFF TABLE c1 AGAINST c2 ON (id) COMPARE (name, city) WITH (float_tolerance := 0.001, include_all := true)");
		CHECK(df.find("anofox_tab_diff_joindiff('c1', 'c2'") != string::npos);
		CHECK(df.find("float_tolerance := 0.001") != string::npos);
		auto dfh = ParseToSql(*con.context, "TABULAR DIFF c1 VS c2 ON (id) USING HASH");
		CHECK(dfh.find("anofox_tab_diff_hashdiff('c1', 'c2'") != string::npos);
		auto dfs = ParseToSql(*con.context, "TABULAR DIFF SCHEMA c1 TO c2");
		CHECK(dfs.find("anofox_tab_diff_schema('c1', 'c2')") != string::npos);

		CHECK(ParseToSql(*con.context, "SHOW TABULAR MODELS").find("anofox_tab_text_model_status()") != string::npos);
		CHECK(ParseToSql(*con.context, "SHOW TABULAR STATUS").find("anofox_contract_version()") != string::npos);
	}

	SECTION("Inline expressions: MASK, VALIDATE, PARSE, MATCH SCORE") {
		CHECK(ParseToSql(*con.context, "SELECT TABULAR MASK email USING partial FROM t")
		          .find("anofox_tab_pii_mask(email, 'partial')") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR MASK notes (EMAIL) USING redact FROM t")
		          .find("anofox_tab_pii_mask(notes, 'redact',") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR MASK full_name AS NAME USING asterisk FROM t")
		          .find("anofox_tab_pii_mask_value(full_name, 'NAME', 'asterisk')") != string::npos);

		CHECK(ParseToSql(*con.context, "SELECT * FROM t WHERE TABULAR VALIDATE EMAIL email AND amount > 0")
		          .find("anofox_tab_email_is_valid(email)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE EMAIL email VIA dns FROM t")
		          .find("anofox_tab_email_is_valid(email, 'dns')") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE PHONE p REGION 'DE' FROM t")
		          .find("anofox_tab_phonenumber_is_valid(p, 'DE')") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE VAT v VIA syntax FROM t")
		          .find("anofox_tab_vat_is_valid_syntax(v)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE VAT v VIA prefix FROM t")
		          .find("anofox_tab_vat_exists(v)") != string::npos);
		auto vies_res = con.Query("SELECT TABULAR VALIDATE VAT 'DE123456789' VIA vies");
		REQUIRE(vies_res->HasError());
		CHECK(vies_res->GetError().find("strictly offline") != string::npos);
		CHECK(vies_res->GetError().find("VIA prefix") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE IBAN i FROM t")
		          .find("anofox_tab_pii_is_valid_iban(i)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE SSN s FROM t")
		          .find("anofox_tab_pii_is_valid_ssn(s)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE CREDIT_CARD c FROM t")
		          .find("anofox_tab_pii_is_valid_credit_card(c)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE DE_TAX_ID x FROM t")
		          .find("anofox_tab_pii_is_valid_de_tax_id(x)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE NINO n FROM t")
		          .find("anofox_tab_pii_is_valid_nino(n)") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR VALIDATE CRYPTO k FROM t")
		          .find("anofox_tab_pii_is_valid_crypto_address(k)") != string::npos);

		CHECK(ParseToSql(*con.context, "SELECT TABULAR PARSE PHONE p REGION 'DE' FORMAT E164 FROM t")
		          .find("anofox_tab_phonenumber_format(p, 'DE', 'E164')") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR PARSE PHONE p REGION 'DE' FROM t")
		          .find("anofox_tab_phonenumber_parse(p, 'DE')") != string::npos);
		CHECK(ParseToSql(*con.context, "SELECT TABULAR PARSE VAT v FROM t")
		          .find("anofox_tab_vat_split(v)") != string::npos);

		auto ms = ParseToSql(*con.context, "SELECT TABULAR MATCH SCORE a AGAINST b AS email FROM t");
		CHECK(ms.find("anofox_tab_text_match_score(a, b, kind := 'email')") != string::npos);
	}
}

TEST_CASE("test/TABULAR PEG end-to-end DataZoo cleansing execution", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);

	REQUIRE_NO_FAIL(con.Query("CREATE TABLE raw_orders ("
	                          "order_id INT, customer_email VARCHAR, phone VARCHAR, vat_id VARCHAR, "
	                          "note VARCHAR, status VARCHAR, amount DOUBLE, order_date DATE)"));
	REQUIRE_NO_FAIL(con.Query(
	    "INSERT INTO raw_orders VALUES "
	    "(1, 'anna@example.de', '+49 171 1234567', 'DE123456789', 'Call +49 171 1234567', 'paid', 120.5, DATE '2026-01-01'),"
	    "(2, 'bad-email',       '030 987654',      'DE000',       'Mail b@example.com',   'open', -5.0,  DATE '2026-01-02'),"
	    "(3, 'carl@acme.com',   '+49 89 1234567',  'ATU99999999', 'No PII here',          'paid', 80.0,  DATE '2026-01-03')"));

	// 1. Report-table check suite
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON raw_orders ("
	          "  volume >= 3, null_rate(customer_email) <= 0.0, unique(order_id),"
	          "  values(status) IN ('paid', 'open') >= 1.0"
	          ")) WHERE status = 'pass'")) == 4);

	// 2. DLT-style ON VIOLATION TAG / DROP / QUARANTINE
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON raw_orders ("
	          "  pos_amt: amount > 0,"
	          "  valid_email: TABULAR VALIDATE EMAIL customer_email,"
	          "  not_null(order_id)"
	          ") ON VIOLATION DROP)")) == 2);

	CHECK(GetScalarString(con.Query(
	          "SELECT array_to_string(_failed_checks, ',') FROM (TABULAR CHECK ON raw_orders ("
	          "  pos_amt: amount > 0,"
	          "  valid_email: TABULAR VALIDATE EMAIL customer_email"
	          ") ON VIOLATION QUARANTINE)")) == "pos_amt,valid_email");

	// 3. CTE chaining: filter valid rows + mask PII + validate/parse
	auto cte_sql =
	    "WITH valid_orders AS ("
	    "  TABULAR CHECK ON raw_orders (amount > 0, TABULAR VALIDATE EMAIL customer_email) ON VIOLATION DROP"
	    "), masked AS ("
	    "  TABULAR MASK ON valid_orders ("
	    "    customer_email USING partial,"
	    "    note (PHONE) USING redact"
	    "  )"
	    ") "
	    "SELECT note, TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS e164 "
	    "FROM masked WHERE order_id = 1";
	auto cte_res = con.Query(cte_sql);
	INFO(cte_res->GetError());
	REQUIRE(!cte_res->HasError());
	auto chunk = cte_res->Fetch();
	REQUIRE(chunk);
	REQUIRE(chunk->size() == 1);
	CHECK(chunk->GetValue(0, 0).ToString() == "Call [PHONE]");
	CHECK(chunk->GetValue(1, 0).ToString() == "+491711234567");

	// 4. SQL inspection mode returns exact lowered SQL string without executing
	CHECK(GetScalarString(con.Query("TABULAR CHECK SQL ON raw_orders (volume >= 1)"))
	          .find("anofox_tab_run_checks_spec") != string::npos);

	// 5. SCAN PII, PROFILE, DIFF, ANOMALIES, MATCH SCORE (strict offline), SHOW TABULAR
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR SCAN PII ON raw_orders (customer_email)) WHERE pii_type = 'EMAIL'")) == 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR PROFILE ON raw_orders (amount, status))")) == 2);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR PROFILE SUMMARY ON raw_orders)")) == 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR DIFF TABLE raw_orders AGAINST raw_orders ON (order_id))")) == 0);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR DIFF SCHEMA raw_orders VS raw_orders)")) == 8);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR ANOMALIES ON raw_orders (amount) USING ISOLATION FOREST)")) >= 1);
	CHECK(GetScalarString(con.Query("SELECT (TABULAR MATCH SCORE 'a@example.com' AGAINST 'a@EXAMPLE.COM' AS email).score::VARCHAR")) == "1.0");
	CHECK(GetScalarString(con.Query("SELECT (TABULAR MATCH SCORE 'a@example.com' AGAINST 'A@EXAMPLE.COM' AS email).score::VARCHAR")) == "0.0");
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (SHOW TABULAR MODELS)")) >= 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (SHOW TABULAR STATUS)")) >= 3);

	// 6. EXPLAIN works cleanly on model-backed statements with 0 model calls
	REQUIRE_NO_FAIL(con.Query("EXPLAIN TABULAR EXTRACT (qty, unit) FROM raw_orders.note"));
	REQUIRE_NO_FAIL(con.Query("EXPLAIN TABULAR MAP note FROM raw_orders TO CATALOGUE raw_orders (order_id, note)"));

	// 7. ON VIOLATION TAG treats NULLs as rule failures
	REQUIRE_NO_FAIL(con.Query("CREATE TEMP TABLE null_orders (order_id INT, amount DOUBLE)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO null_orders VALUES (1, 10.0), (2, NULL), (3, -1.0)"));
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON null_orders (pos_amt: amount > 0) ON VIOLATION TAG) "
	          "WHERE _check_passed = false AND list_contains(_failed_checks, 'pos_amt')")) == 2);
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON null_orders (pos_amt: amount > 0) ON VIOLATION TAG) "
	          "WHERE _check_passed = true AND len(_failed_checks) = 0")) == 1);

	// 8. ON VIOLATION QUARANTINE and DROP over subquery sources
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON (SELECT * FROM null_orders) (pos_amt: amount > 0) ON VIOLATION DROP)")) == 1);
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON (SELECT * FROM null_orders) (pos_amt: amount > 0) ON VIOLATION QUARANTINE)")) == 2);

	// 9. TABULAR AUDIT PII execution
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR AUDIT PII ON raw_orders (customer_email) BY order_id) "
	          "WHERE pii_type = 'EMAIL'")) == 2);

	// 10. TABULAR MATCH & MATCH TYPES on strict offline column (no model downloads)
	REQUIRE_NO_FAIL(con.Query("CREATE TEMP TABLE email_pairs (pair_id INT, email_a VARCHAR, email_b VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query(
	    "INSERT INTO email_pairs VALUES (1, 'a@example.com', 'a@EXAMPLE.COM'), (2, 'a@example.com', 'b@example.com')"));
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR MATCH ON email_pairs BY pair_id (email_a = email_b AS email)) "
	          "WHERE record_strict_conflicts = 0")) == 1);
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR MATCH ON email_pairs BY pair_id (email_a = email_b AS email)) "
	          "WHERE record_strict_conflicts = 1")) == 1);
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR MATCH TYPES ON email_pairs (email_a = email_b AS email))")) == 1);

	// 11. PROFILE CORRELATIONS, DBSCAN, OUTLIER TREE, DIFF USING HASH
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE metrics (id INT, x DOUBLE, y DOUBLE, cat VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query(
	    "INSERT INTO metrics SELECT i, i::DOUBLE, (i * 2)::DOUBLE, CASE WHEN i % 2 = 0 THEN 'a' ELSE 'b' END "
	    "FROM range(1, 35) t(i)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO metrics VALUES (99, 1000.0, 2000.0, 'a')"));
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR PROFILE CORRELATIONS ON metrics (x, y))")) >= 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR ANOMALIES ON metrics (x) USING DBSCAN WITH (eps := 5.0, min_pts := 3))")) >= 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR ANOMALIES ON metrics (x, cat) USING OUTLIER TREE)")) >= 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR DIFF raw_orders AGAINST raw_orders ON (order_id) USING HASH)")) == 0);

	// 12. SQL inspection mode across verbs returns 1 row with a 'sql' column
	const char *sql_mode_queries[] = {
	    "TABULAR CHECK SQL ON raw_orders (volume >= 1)",
	    "TABULAR MASK SQL ON raw_orders (customer_email USING partial)",
	    "TABULAR PROFILE SQL ON raw_orders (amount)",
	    "TABULAR ANOMALIES SQL ON raw_orders (amount) USING ISOLATION FOREST",
	    "TABULAR DIFF SQL raw_orders AGAINST raw_orders ON (order_id)",
	    "TABULAR EXTRACT SQL (quantity, unit) FROM raw_orders.note",
	    "TABULAR MAP SQL note FROM raw_orders TO CATALOGUE raw_orders (order_id, note)",
	    "TABULAR MATCH SQL ON email_pairs BY pair_id (email_a = email_b AS email)",
	};
	for (const char *q : sql_mode_queries) {
		auto res = con.Query(q);
		INFO(q);
		INFO(res->GetError());
		REQUIRE(!res->HasError());
		CHECK(res->ColumnCount() == 1);
		CHECK(ColNameStr(res->ColumnName(0)) == "sql");
		auto ch = res->Fetch();
		REQUIRE(ch);
		CHECK(ch->size() == 1);
		CHECK(!ch->GetValue(0, 0).ToString().empty());
	}

	// 13. Offline execution check of generated TABULAR EXTRACT AS COLUMNS & AS SPANS projections
	REQUIRE_NO_FAIL(con.Query("CREATE TEMP TABLE order_notes (id INT, note VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO order_notes VALUES (1, '5 kg bolts')"));
	const string mock_spans =
	    "[{'type':'quantity','text':'5','start_pos':0::BIGINT,'end_pos':1::BIGINT,'confidence':0.9::DOUBLE},"
	    " {'type':'quantity','text':'10','start_pos':2::BIGINT,'end_pos':4::BIGINT,'confidence':0.6::DOUBLE},"
	    " {'type':'unit','text':'kg','start_pos':2::BIGINT,'end_pos':4::BIGINT,'confidence':0.95::DOUBLE}]";

	auto replace_extract_call = [&](string sql) {
		auto start = sql.find("anofox_tab_text_extract(");
		INFO(sql);
		REQUIRE(start != string::npos);
		int depth = 0;
		size_t end = start;
		for (; end < sql.size(); end++) {
			if (sql[end] == '(') {
				depth++;
			} else if (sql[end] == ')') {
				depth--;
				if (depth == 0) {
					break;
				}
			}
		}
		REQUIRE(end < sql.size());
		sql.replace(start, end - start + 1, mock_spans);
		return sql;
	};

	string cols_sql = replace_extract_call(
	    GetScalarString(con.Query("TABULAR EXTRACT SQL (quantity, unit) FROM order_notes.note")));
	auto cols_res = con.Query(cols_sql);
	INFO(cols_res->GetError());
	REQUIRE(!cols_res->HasError());
	auto cols_chunk = cols_res->Fetch();
	REQUIRE(cols_chunk);
	REQUIRE(cols_chunk->size() == 1);
	CHECK(cols_chunk->GetValue(2, 0).ToString() == "5");
	CHECK(cols_chunk->GetValue(3, 0).ToString() == "kg");

	string spans_sql = replace_extract_call(
	    GetScalarString(con.Query("TABULAR EXTRACT SQL (quantity, unit) FROM order_notes.note AS SPANS")));
	auto spans_res = con.Query(spans_sql);
	INFO(spans_res->GetError());
	REQUIRE(!spans_res->HasError());
	auto spans_chunk = spans_res->Fetch();
	REQUIRE(spans_chunk);
	CHECK(spans_chunk->size() == 3);

	// 14. TABULAR VALIDATE VAT VIA prefix executes offline
	CHECK(GetScalarString(con.Query("SELECT (TABULAR VALIDATE VAT 'DE1' VIA prefix)::VARCHAR")) == "true");
	CHECK(GetScalarString(con.Query("SELECT (TABULAR VALIDATE VAT 'DE' VIA prefix)::VARCHAR")) == "false");

	// 15. TABULAR DEDUPE lowering, SQL audit, duplicate-option errors, and strict-only offline execution
	auto d_basic = ParseToSql(*con.context, "TABULAR DEDUPE ON suppliers BY id (name, email)");
	CHECK(d_basic.find("anofox_tab_text_dedupe_clusters('suppliers', 'id', list_value('name', 'email'))") !=
	      string::npos);

	auto d_full = ParseToSql(
	    *con.context,
	    "TABULAR DEDUPE ON suppliers BY id (code AS identifier, second AS identifier) "
	    "BLOCK BY (blk) WITH (threshold = 1.0, output = 'pairs')");
	CHECK(d_full.find("anofox_tab_text_dedupe_clusters('suppliers', 'id', list_value('code', 'second')") !=
	      string::npos);
	CHECK(d_full.find("kinds := \"map\"(list_value('code', 'second'), list_value('identifier', 'identifier'))") !=
	      string::npos);
	CHECK(d_full.find("block_by := list_value('blk')") != string::npos);
	CHECK(d_full.find("threshold := 1.0") != string::npos);
	CHECK(d_full.find("output := 'pairs'") != string::npos);

	auto d_sql_res = con.Query("TABULAR DEDUPE SQL ON suppliers BY id (code AS identifier, second AS identifier)");
	INFO(d_sql_res->GetError());
	REQUIRE(!d_sql_res->HasError());
	CHECK(d_sql_res->ColumnCount() == 1);
	CHECK(ColNameStr(d_sql_res->ColumnName(0)) == "sql");
	auto d_sql_chunk = d_sql_res->Fetch();
	REQUIRE(d_sql_chunk);
	CHECK(d_sql_chunk->GetValue(0, 0).ToString().find("SELECT * FROM anofox_tab_text_dedupe_clusters(") !=
	      string::npos);

	auto dup_kinds = con.Query(
	    "TABULAR DEDUPE SQL ON suppliers BY id (code AS identifier, second AS identifier) "
	    "WITH (kinds = MAP {'code': 'identifier'})");
	REQUIRE(dup_kinds->HasError());
	CHECK(dup_kinds->GetError().find("kinds") != string::npos);

	auto dup_block = con.Query(
	    "TABULAR DEDUPE SQL ON suppliers BY id (code AS identifier, second AS identifier) "
	    "BLOCK BY (blk) WITH (block_by = ['blk'])");
	REQUIRE(dup_block->HasError());
	CHECK(dup_block->GetError().find("block_by") != string::npos);

	REQUIRE_NO_FAIL(con.Query("CREATE TEMP TABLE dedupe_src (id INT, code VARCHAR, second VARCHAR, blk VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query(
	    "INSERT INTO dedupe_src VALUES (1, 'same', 'ok', 'A'), (2, 'same', 'ok', 'A'), (3, 'same', 'other', 'A'), "
	    "(4, 'same', 'ok', 'B')"));
	CHECK(GetScalarInt64(con.Query(
	          "WITH c AS (TABULAR DEDUPE ON dedupe_src BY id (code AS identifier, second AS identifier) "
	          "BLOCK BY (blk) WITH (threshold = 1.0)) "
	          "SELECT count(*) FROM c WHERE cluster_id = 1 AND cluster_size = 2")) == 2);
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR DEDUPE ON dedupe_src BY id (code AS identifier, second AS identifier) "
	          "BLOCK BY (blk) WITH (threshold = 0.0, output = 'pairs')) WHERE is_edge = false AND veto_reason = 'strict_conflict'")) == 2);
}

TEST_CASE("test/TABULAR PEG grammar extension registration and activation", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularGrammarExtensionSupport()) {
		SUCCEED("PEG GrammarExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	db.LoadStaticExtension<AnofoxTabularExtension>();
	Connection con(db);
	REQUIRE_NO_FAIL(con.Query("SET anofox_tab_trace_level = 'warn'"));
	const string is_active = "SELECT active::VARCHAR FROM duckdb_grammar_extensions() WHERE name = 'tabular'";

	// Registered, but inactive until asked for
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM duckdb_grammar_extensions() "
	                               "WHERE name = 'tabular' AND length(description) > 0")) == 1);
	CHECK(GetScalarString(con.Query(is_active)) == "false");
	CHECK(con.Query("SHOW TABULAR MODELS")->HasError());

	REQUIRE_NO_FAIL(con.Query("SET active_grammar_extensions = ['tabular']"));
	CHECK(GetScalarString(con.Query(is_active)) == "true");
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (SHOW TABULAR MODELS)")) >= 1);
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (SHOW TABULAR STATUS)")) >= 3);
	REQUIRE_NO_FAIL(con.Query("SHOW TABULAR MODELS"));
	REQUIRE_NO_FAIL(con.Query("SHOW TABULAR STATUS"));

	// Statements, expressions and standard SQL side by side
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE g (id INT, email VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO g VALUES (1, 'a@example.com'), (2, 'nope')"));
	CHECK(CheckStatus(con, "TABULAR CHECK ON g (volume >= 2)") == "pass");
	CHECK(GetScalarInt64(con.Query(
	          "SELECT count(*) FROM (TABULAR CHECK ON g (TABULAR VALIDATE EMAIL email) ON VIOLATION DROP)")) == 1);
	CHECK(GetScalarInt64(con.Query("SELECT EXTRACT(YEAR FROM DATE '2026-03-15')::BIGINT")) == 2026);

	// The dialect takes precedence over active grammar extensions: no rule is added twice
	REQUIRE_NO_FAIL(con.Query("SET current_dialect = 'tabular'"));
	CHECK(CheckStatus(con, "TABULAR CHECK ON g (volume >= 2)") == "pass");
	REQUIRE_NO_FAIL(con.Query("RESET current_dialect"));

	REQUIRE_NO_FAIL(con.Query("RESET active_grammar_extensions"));
	CHECK(con.Query("SHOW TABULAR MODELS")->HasError());

	// The dialect alone, as before
	REQUIRE_NO_FAIL(con.Query("SET current_dialect = 'tabular'"));
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (SHOW TABULAR MODELS)")) >= 1);
}

TEST_CASE("test/TABULAR PEG quoted table and column names", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);

	for (const string table : {"\"raw leads\"", "\"sales.2025\"", "\"a\"\"b\"", "\"order\"", "\"t WHERE 1=0 --\"",
	                           "main.\"raw.leads 2\""}) {
		INFO(table);
		REQUIRE_NO_FAIL(con.Query("CREATE TABLE " + table + " (id INT, email VARCHAR, amount DOUBLE)"));
		REQUIRE_NO_FAIL(con.Query("INSERT INTO " + table +
		                          " VALUES (1, 'a@example.com', 10.0), (2, 'b@example.com', -5.0), (3, NULL, 7.0)"));

		// Verbs that splice the name into generated SQL
		CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR MASK ON " + table + " (email USING redact))")) ==
		      3);
		CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR CHECK ON " + table +
		                               " (amount > 0) ON VIOLATION DROP)")) == 2);
		CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR CHECK ON " + table +
		                               " (amount > 0) ON VIOLATION QUARANTINE)")) == 1);
		CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR CHECK ON " + table +
		                               " (amount > 0) ON VIOLATION TAG)")) == 3);

		// Verbs that pass the name as a string argument
		CHECK(CheckStatus(con, "TABULAR CHECK ON " + table + " (volume BETWEEN 3 AND 3)") == "pass");
		CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR PROFILE ON " + table + " (amount))")) == 1);
		CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR DIFF TABLE " + table + " AGAINST " + table +
		                               " ON (id))")) == 0);
		REQUIRE_NO_FAIL(con.Query("TABULAR SCAN PII ON " + table + " (email)"));
		REQUIRE_NO_FAIL(con.Query("TABULAR ANOMALIES ON " + table + " (amount) USING DBSCAN BY id"));
	}

	// EXTRACT needs a model to run: inspect the generated SQL
	for (const string table : {"\"raw leads\"", "\"sales.2025\"", "\"a\"\"b\"", "\"order\"", "\"t WHERE 1=0 --\""}) {
		INFO(table);
		CHECK(GetScalarString(con.Query("TABULAR EXTRACT SQL (quantity) FROM " + table + ".email"))
		          .find("FROM " + table) != string::npos);
	}

	// A comma or a quote in a column name does not split a column list
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE odd_columns (\"last, first\" VARCHAR, \"a\"\"b\" DOUBLE, c DOUBLE)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO odd_columns SELECT 'n' || i, i, 2 * i FROM range(20) t(i)"));
	CHECK(CheckStatus(con, "TABULAR CHECK ON odd_columns (unique(\"last, first\"))") == "pass");
	CHECK(CheckStatus(con, "TABULAR CHECK ON odd_columns (unique(\"last, first\", \"a\"\"b\"))") == "pass");
	CHECK(CheckStatus(con, "TABULAR CHECK ON odd_columns (match_rate(\"last, first\") IN odd_columns(\"last, first\") "
	                       ">= 1.0)") == "pass");
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM (TABULAR ANOMALIES ON odd_columns (\"a\"\"b\", c) "
	                               "USING DBSCAN BY \"last, first\")")) == 20);
}

TEST_CASE("test/TABULAR PEG ON VIOLATION over sources with _failed_checks", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE leads (id INT, email VARCHAR, amount DOUBLE)"));
	REQUIRE_NO_FAIL(
	    con.Query("INSERT INTO leads VALUES (1, 'a@example.com', 10.0), (2, 'b@example.com', -5.0), (3, NULL, 7.0)"));

	// TAG then QUARANTINE: row 2 failed the first step only, row 3 fails the second
	const string chained = "(TABULAR CHECK ON (TABULAR CHECK ON leads (pos: amount > 0) ON VIOLATION TAG) "
	                       "(has_email: email IS NOT NULL) ON VIOLATION QUARANTINE)";
	CHECK(GetScalarInt64(con.Query("SELECT count(*) FROM " + chained)) == 1);
	CHECK(GetScalarInt64(con.Query("SELECT id::BIGINT FROM " + chained)) == 3);

	// A stored _failed_checks column of an earlier run does not decide which rows are quarantined
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE stale AS SELECT 1 AS id, 10.0 AS amount, ['old'] AS _failed_checks "
	                          "UNION ALL SELECT 2, -5.0, []::VARCHAR[]"));
	auto res = con.Query("TABULAR CHECK ON stale (pos: amount > 0) ON VIOLATION QUARANTINE");
	INFO(res->GetError());
	REQUIRE(!res->HasError());
	auto chunk = res->Fetch();
	REQUIRE(chunk);
	REQUIRE(chunk->size() == 1);
	REQUIRE(chunk->ColumnCount() == 4);
	CHECK(chunk->GetValue(0, 0).ToString() == "2");
	auto failed_items = ListValue::GetChildren(chunk->GetValue(3, 0));
	REQUIRE(failed_items.size() == 1);
	CHECK(failed_items[0].ToString() == "pos");

	// A threshold or WARN has no meaning for a single row
	CheckError(con, "TABULAR CHECK ON leads (EXPECT(amount > 0) >= 0.9) ON VIOLATION DROP",
	           "has a threshold bound or WARN");
	CheckError(con, "TABULAR CHECK ON leads (pos: amount > 0 WARN) ON VIOLATION QUARANTINE",
	           "has a threshold bound or WARN");
}

TEST_CASE("test/TABULAR PEG suite thresholds", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE sales (id INT, email VARCHAR, status VARCHAR, amount DECIMAL(10,2), "
	                          "sold_on DATE)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO sales VALUES "
	                          "(1, 'a@example.com', 'paid', 10.10, DATE '2026-01-01'), "
	                          "(2, 'b@example.com', 'paid', 20.20, DATE '2026-01-02'), "
	                          "(3, 'c@example.com', 'open', 0.00, DATE '2026-01-03'), "
	                          "(4, NULL, 'paid', 0.00, DATE '2026-01-04')"));
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE empty_sales (id INT)"));

	SECTION("row rules need a bound or WARN in suite mode") {
		for (const string rule : {"amount > 0", "EXPECT(amount > 0)", "VALUES(status) IN ('paid')",
		                          "REGEX(email) MATCHES '@'", "pos: amount > 0"}) {
			CheckError(con, "TABULAR CHECK ON sales (" + rule + ")", "no threshold bound in suite mode");
			CHECK(CheckStatus(con, "TABULAR CHECK ON sales (" + rule + " WARN)") != "error");
		}
		CheckError(con, "TABULAR CHECK ON sales (not_null(id))", "null_rate(id) <= 0");

		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (EXPECT(amount > 0) >= 1.0)") == "fail");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (EXPECT(amount >= 0) >= 1.0)") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (VALUES(status) IN ('paid', 'open') >= 1.0)") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (REGEX(email) MATCHES '@' >= 1.0)") == "pass");

		// Rules with a threshold of their own need no bound
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (schema HAS (id, amount))") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (schema HAS (id, missing))") == "fail");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (unique(id))") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (metric_anomaly_iqr(sold_on, amount))") != "error");
	}

	SECTION("strict bounds") {
		CHECK(CheckStatus(con, "TABULAR CHECK ON empty_sales (VOLUME > 0)") == "fail");
		CHECK(CheckStatus(con, "TABULAR CHECK ON empty_sales (VOLUME >= 0)") == "pass");
		REQUIRE_NO_FAIL(con.Query("INSERT INTO empty_sales VALUES (1)"));
		CHECK(CheckStatus(con, "TABULAR CHECK ON empty_sales (VOLUME > 0)") == "pass");

		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (NULL_RATE(email) < 0.25)") == "fail");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (NULL_RATE(email) <= 0.25)") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (NULL_RATE(email) < 0.26)") == "pass");

		// The sum is exactly 30.30
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (AGG(SUM(amount)) > 30.30)") == "fail");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (AGG(SUM(amount)) >= 30.30)") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (AGG(SUM(amount)) > 30.29)") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (AGG(SUM(amount)) < 30.30)") == "fail");

		auto strict = ParseToSql(*con.context, "TABULAR CHECK ON sales (volume > 0, null_rate(email) < 0.5)");
		CHECK(strict.find("\"lower_exclusive\":true") != string::npos);
		CHECK(strict.find("\"upper_exclusive\":true") != string::npos);
		auto inclusive = ParseToSql(*con.context, "TABULAR CHECK ON sales (volume >= 0, null_rate(email) <= 0.5)");
		CHECK(inclusive.find("_exclusive") == string::npos);

		// The _events functions take inclusive bounds only
		CheckError(con, "TABULAR CHECK EVENTS ON sales (rel_count_change(sold_on) > -0.5)", "inclusive bounds only");
	}

	SECTION("numeric bounds and boolean options") {
		CHECK(GetScalarInt64(con.Query(
		          "SELECT upper_threshold::BIGINT FROM (TABULAR CHECK ON sales (volume <= 1_000_000))")) == 1000000);
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (volume >= 1_000_000)") == "fail");
		CHECK(con.Query("TABULAR CHECK ON sales (volume <= 1e400)")->HasError());

		CheckError(con, "TABULAR CHECK ON sales (volume >= 1 (fail_on_empty := 'ture'))", "must be true or false");
		CheckError(con, "TABULAR CHECK ON sales WITH (fail_on_empty := 'ture') (volume >= 1)", "must be true or false");
		CHECK(CheckStatus(con, "TABULAR CHECK ON sales (volume >= 1 (fail_on_empty := true))") == "pass");
	}
}

TEST_CASE("test/TABULAR PEG option validation and row-level ANOMALIES", "[tabular_peg_dialect][anofox_tabular]") {
	if (!HasTabularPegDialectSupport()) {
		SUCCEED("PEG DialectExtension not present on this DuckDB line");
		return;
	}
	DuckDB db(nullptr);
	Connection con(db);
	SetupTabular(db, con);
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE readings AS SELECT i::INT AS id, i::DOUBLE AS x, (i * 2)::DOUBLE AS y, "
	                          "CASE WHEN i % 2 = 0 THEN 'a' ELSE 'b' END AS cat FROM range(1, 36) t(i)"));

	SECTION("unknown WITH options are rejected") {
		for (const string statement : {
		         "TABULAR ANOMALIES ON readings (x) USING ISOLATION FOREST WITH (n_tres := 10)",
		         "TABULAR ANOMALIES ON readings (x) USING ISOLATION FOREST WITH (ndim := 2)",
		         "TABULAR ANOMALIES ON readings (x, y) USING ISOLATION FOREST WITH (eps := 2.0)",
		         "TABULAR ANOMALIES ON readings (x) USING DBSCAN WITH (epsilon := 2.0)",
		         "TABULAR ANOMALIES ON readings (x, cat) USING OUTLIER TREE WITH (depth := 3)",
		         "TABULAR PROFILE ON readings WITH (exakt := true)",
		         "TABULAR PROFILE SUMMARY ON readings WITH (sample_size := 10)",
		         "TABULAR PROFILE CORRELATIONS ON readings (x, y) WITH (exact := true)",
		         "TABULAR PROFILE SEMANTIC TYPES ON readings WITH (sample := 10)",
		         "TABULAR DIFF readings AGAINST readings ON (id) WITH (tolerance := 0.1)",
		         "TABULAR DIFF readings AGAINST readings ON (id) USING HASH WITH (float_tolerance := 0.1)",
		     }) {
			CheckError(con, statement, "unknown WITH option");
		}
		CheckError(con, "TABULAR DIFF readings AGAINST readings ON (id) COMPARE (x) USING HASH",
		           "COMPARE (...) is not supported with USING HASH");
		CheckError(con, "TABULAR PROFILE SUMMARY ON readings (x)", "takes no column list");
	}

	SECTION("BY id returns the rows without an output_mode") {
		for (const string statement : {
		         "TABULAR ANOMALIES ON readings (x) USING ISOLATION FOREST BY id",
		         "TABULAR ANOMALIES ON readings (x, y) USING ISOLATION FOREST BY id",
		         "TABULAR ANOMALIES ON readings (x) USING DBSCAN BY id",
		         "TABULAR ANOMALIES ON readings (x, y) USING DBSCAN BY id",
		         "TABULAR ANOMALIES ON readings (x) USING DBSCAN BY id WITH (eps := 2.0)",
		     }) {
			INFO(statement);
			CHECK(GetScalarInt64(con.Query("SELECT count(DISTINCT id) FROM (" + statement + ")")) == 35);
		}
		// Only outliers are listed here, so the rows depend on the data
		REQUIRE_NO_FAIL(con.Query("SELECT id FROM (TABULAR ANOMALIES ON readings (x, cat) USING OUTLIER TREE BY id)"));
	}
}

TEST_CASE("test/semantic_check blocks hosted models unless allow_remote is set", "[semantic_check][anofox_tabular]") {
	DuckDB db(nullptr);
	db.LoadStaticExtension<AnofoxTabularExtension>();
	Connection con(db);
	REQUIRE_NO_FAIL(con.Query("SET anofox_tab_trace_level = 'warn'"));
	RegisterDecideMock(db, con);
	REQUIRE_NO_FAIL(con.Query("CREATE TABLE docs (body VARCHAR)"));
	REQUIRE_NO_FAIL(con.Query("INSERT INTO docs VALUES ('Refund please'), ('Hello'), (NULL)"));

	SECTION("direct semantic_check") {
		CheckError(con, "SELECT * FROM semantic_check('docs', 'body', 'q', model := 'hosted')", "runs remotely");
		CheckError(con, "SELECT * FROM semantic_check('docs', 'body', 'q', model := 'hosted', allow_remote := false)",
		           "runs remotely");
		CheckError(con, "SELECT * FROM semantic_check('docs', 'body', 'q', model := 'nope')",
		           "is not in decide_models()");
		CHECK(decide_calls.load() == 0);

		CHECK(GetScalarString(con.Query(
		          "SELECT status FROM semantic_check('docs', 'body', 'q', model := 'hosted', allow_remote := true)")) ==
		      "pass");
		CHECK(decide_calls.load() > 0);
		// Local models need no flag, named or as the default
		CHECK(GetScalarString(
		          con.Query("SELECT status FROM semantic_check('docs', 'body', 'q', model := 'stub')")) == "pass");
		CHECK(GetScalarString(con.Query("SELECT status FROM semantic_check('docs', 'body', 'q')")) == "pass");
	}

	SECTION("a hosted default model is blocked as well") {
		REQUIRE_NO_FAIL(con.Query("CREATE OR REPLACE MACRO decide_models() AS TABLE "
		                          "SELECT 'hosted' AS model, 'openai' AS provider, 'remote' AS \"mode\", "
		                          "true AS is_default"));
		CheckError(con, "SELECT * FROM semantic_check('docs', 'body', 'q')", "runs remotely");
		CHECK(decide_calls.load() == 0);
	}

	SECTION("runtime guard blocks a model that becomes remote after bind") {
		REQUIRE_NO_FAIL(con.Query("PREPARE sem_check AS SELECT status FROM semantic_check('docs', 'body', 'q', model := 'stub')"));
		// Flip the model state without modifying the catalog so EXECUTE runs the already-bound plan.
		decide_stub_remote = true;
		CheckError(con, "EXECUTE sem_check", "missing or remote");
		decide_stub_remote = false;
		CHECK(decide_calls.load() == 0);
	}

	SECTION("run_checks") {
		REQUIRE_NO_FAIL(con.Query(
		    "CREATE TABLE semantic_suite AS SELECT * FROM (VALUES "
		    "('a_local', 'semantic_check', 'docs', 'body', '{\"question\": \"q\", \"model\": \"stub\"}', 1.0::DOUBLE), "
		    "('b_remote', 'semantic_check', 'docs', 'body', '{\"question\": \"q\", \"model\": \"hosted\"}', 1.0::DOUBLE), "
		    "('c_allowed', 'semantic_check', 'docs', 'body', "
		    "'{\"question\": \"q\", \"model\": \"hosted\", \"allow_remote\": true}', 1.0::DOUBLE)"
		    ") t(check_name, check_type, table_name, column_name, params, lower_threshold)"));
		CHECK(GetScalarString(con.Query("SELECT string_agg(check_name || '=' || status, ',' ORDER BY check_name) "
		                                "FROM run_checks('semantic_suite')")) ==
		      "a_local=pass,b_remote=error,c_allowed=pass");
		CHECK(GetScalarString(con.Query("SELECT message FROM run_checks('semantic_suite') "
		                                "WHERE check_name = 'b_remote'"))
		          .find("runs remotely") != string::npos);
	}

	SECTION("TABULAR CHECK") {
		if (!HasTabularPegDialectSupport()) {
			SUCCEED("PEG DialectExtension not present on this DuckDB line");
			return;
		}
		REQUIRE_NO_FAIL(con.Query("SET current_dialect = 'tabular'"));
		CHECK(ParseToSql(*con.context, "TABULAR CHECK ON docs (semantic(body, 'q') >= 0.9 (allow_remote := true))")
		          .find("\"allow_remote\":true") != string::npos);
		CHECK(CheckStatus(con, "TABULAR CHECK ON docs (semantic(body, 'q') >= 0.9 (model := 'hosted'))") == "error");
		CHECK(CheckStatus(con, "TABULAR CHECK ON docs (semantic(body, 'q') >= 0.9 "
		                       "(model := 'hosted', allow_remote := false))") == "error");
		CHECK(decide_calls.load() == 0);
		CHECK(CheckStatus(con, "TABULAR CHECK ON docs (semantic(body, 'q') >= 0.9 "
		                       "(model := 'hosted', allow_remote := true))") == "pass");
		CHECK(CheckStatus(con, "TABULAR CHECK ON docs (semantic(body, 'q') >= 0.9)") == "pass");
		CheckError(con, "TABULAR CHECK ON docs (semantic(body, 'q') >= 0.9 (allow_remote := 'ja'))",
		           "must be true or false");
	}
}
