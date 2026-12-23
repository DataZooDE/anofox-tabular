#include "catch.hpp"
#include "duckdb.hpp"
#include "anofox_tabular_extension.hpp"
#include "anofox_text_record_formula.hpp"
#include "anofox_text_match_material_v3.hpp"

using namespace duckdb;
using namespace duckdb::anofox::text_match;

static void EnsureExtensionLoaded(DuckDB &db, Connection &con, const string &name = "anofox_tabular_test") {
    auto loaded = con.Query("SELECT count(*) FROM duckdb_functions() WHERE function_name = 'anofox_tab_phonenumber_parse'");
    REQUIRE_FALSE(loaded->HasError());
    auto chunk = loaded->Fetch();
    REQUIRE(chunk);
    if (chunk->GetValue(0, 0).GetValue<int64_t>() == 0) {
        ExtensionLoader loader(*db.instance, name);
        AnofoxTabularExtension extension;
        extension.Load(loader);
    }
}

TEST_CASE("test/cpp/dedupe prepared strict record formulas match SQL statuses and counts", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_formula_test");
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    RecordFormulaEvaluator evaluator(*con.context);
    auto no_embedding = [](const PreparedRecordField &) -> RecordEmbedding {
        throw std::runtime_error("strict-only formula requested embedding");
    };
    const vector<RecordFieldPlan> plan {{"a",false,false},{"c",false,false},{"ka",true,false}};
    auto init = con.Query("CREATE TABLE fixture(id INTEGER,a VARCHAR,b VARCHAR,c VARCHAR,d VARCHAR,ka VARCHAR,kb VARCHAR)");
    REQUIRE_FALSE(init->HasError());
    for (const string &insert : {
        "(1,'x','x','y','y','FERT','FERT')",
        "(1,'x','x','y','z','FERT','FERT')",
        "(1,'x','x',NULL,'y','FERT','FERT')",
        "(1,'x','x','y','y','FERT','HALB')",
        "(1,NULL,NULL,NULL,NULL,NULL,NULL)"}) {
        REQUIRE_FALSE(con.Query("DELETE FROM fixture")->HasError());
        REQUIRE_FALSE(con.Query("INSERT INTO fixture VALUES " + insert)->HasError());
        auto source = con.Query("SELECT a,b,c,d,ka,kb FROM fixture");
        auto sql = con.Query("SELECT * EXCLUDE(record_pair_id) FROM text_match_records('fixture','id',['a','c','ka'],['b','d','kb'],kinds := MAP {'a':'identifier','c':'identifier','ka':'kind'})");
        REQUIRE_FALSE(sql->HasError());
        auto source_chunk = source->Fetch();
        auto sql_chunk = sql->Fetch();
        REQUIRE(source_chunk);
        REQUIRE(sql_chunk);
        vector<PreparedRecordField> a,b;
        for (idx_t i=0;i<3;++i) {
            auto kind = i==2 ? "kind" : "identifier";
            a.push_back(evaluator.Prepare(source_chunk->GetValue(2*i,0),kind,"DE"));
            b.push_back(evaluator.Prepare(source_chunk->GetValue(2*i+1,0),kind,"DE"));
        }
        auto actual = evaluator.ScoreRecord(a,b,plan,true,no_embedding);
        REQUIRE(actual.values.size() == sql->ColumnCount());
        // right_column differs intentionally: self-dedupe has one source mapping.
        for (idx_t i=0;i+1<actual.values.size();++i) {
            INFO(insert); INFO(i);
            const auto expected = sql_chunk->GetValue(i,0);
            if (expected.IsNull()) CHECK(actual.values[i].IsNull());
            else { REQUIRE_FALSE(actual.values[i].IsNull()); CHECK(actual.values[i] == expected); }
        }
    }
}

TEST_CASE("test/cpp/dedupe prepared fuzzy formulas use injected vectors without a model", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    RecordFormulaEvaluator evaluator(*con.context);
    size_t calls = 0;
    auto provider = [&](const PreparedRecordField &) {
        ++calls;
        return RecordEmbedding {{1.F,0.F},false};
    };
    auto field = evaluator.Prepare(Value("The blue chair."),"free_text","DE");
    auto result = evaluator.Score(field,field,true,provider);
    CHECK(StructValue::GetChildren(result)[0].GetValue<double>() == 1.);
    CHECK(calls == 2);
    auto invalid = evaluator.PrepareText(std::string("\xff",1),"free_text","DE");
    CHECK(invalid.status == "invalid");
    auto long_field = evaluator.Prepare(Value(std::string(65537,'x')),"free_text","DE");
    CHECK(long_field.status == "too_long");
    result = evaluator.Score(field,long_field,true,provider);
    CHECK(StructValue::GetChildren(result)[2] == Value("too_long"));
    CHECK(calls == 2);
}

TEST_CASE("test/cpp/dedupe retrieval skips guarded parts before joining original strings", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    RecordFormulaEvaluator evaluator(*con.context);
    vector<PreparedRecordField> fields {
        evaluator.PrepareText(std::string("\xff",1),"free_text","DE"),
        evaluator.PrepareText(std::string(65537,'x'),"material_text","DE"),
        evaluator.Prepare(Value("  valid text  "),"free_text","DE"),
        evaluator.Prepare(Value("\t\n"),"person_name","DE"),
        evaluator.Prepare(Value("original text"),"company_name","DE"),
        evaluator.Prepare(Value("strict"),"identifier","DE")
    };
    auto retrieval = PrepareRecordRetrieval(fields);
    CHECK(retrieval.text == "  valid text   | original text");
    CHECK(retrieval.invalid_parts == 1);
    CHECK(retrieval.too_long_parts == 1);
    CHECK(fields[0].status == "invalid");
    CHECK(fields[1].status == "too_long");
    CHECK(PrepareRecordRetrieval({}).text.empty());
}

TEST_CASE("test/cpp/dedupe malformed phone guards retain identifier status counting", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    RecordFormulaEvaluator evaluator(*con.context);
    vector<PreparedRecordField> fields {
        evaluator.Prepare(Value("x"),"identifier","DE"),
        evaluator.Prepare(Value("y"),"identifier","DE"),
        evaluator.PrepareText(std::string("\xff",1),"phone","DE")
    };
    auto result = evaluator.ScoreRecord(fields,fields,{{"a",false,false},{"b",false,false},{"p",false,false}},true,
        [](const PreparedRecordField &) -> RecordEmbedding { throw std::runtime_error("unexpected embedding"); });
    CHECK(result.orientation.status == "invalid");
    CHECK_FALSE(result.orientation.score.has_value());
    CHECK(result.values[5] == Value::BIGINT(0)); // A raw-invalid cell is filled.
    CHECK(result.values[6] == Value::BIGINT(1));
}

#include "anofox_text_dedupe_plan.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_function_alias.hpp"

TEST_CASE("test/cpp/dedupe source plan validates binary IDs inside caller transaction", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_plan_test");
    ExtensionLoader loader(*db.instance,"dedupe_plan_test");
    TableFunction fn("dedupe_plan_test",{LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR,LogicalType::LIST(LogicalTypeId::VARCHAR)},nullptr,nullptr);
    fn.bind_replace = [](ClientContext &context,TableFunctionBindInput &input) -> unique_ptr<TableRef> {
        auto plan = duckdb::anofox::dedupe::BindSQLPlan(context,input);
        return duckdb::anofox::ParseSubquery(plan.source_cte + " " + plan.ordered_source,context,"dedupe test plan");
    };
    duckdb_compat::AddNamedParameter(fn,"threshold",LogicalTypeId::DOUBLE);
    duckdb_compat::AddNamedParameter(fn,"kinds",LogicalType::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR));
    loader.RegisterFunction(fn);
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    REQUIRE_FALSE(con.Query("CREATE TEMP TABLE d(id VARCHAR COLLATE NOCASE,a VARCHAR,b VARCHAR)")->HasError());
    REQUIRE_FALSE(con.Query("INSERT INTO d VALUES ('a','x','y'),('A','x','y')")->HasError());
    const string call = "SELECT __dedupe_id FROM dedupe_plan_test('d','id',['a','b'],threshold := 1,kinds := MAP {'a':'identifier','b':'identifier'})";
    auto result = con.Query(call);
    REQUIRE_FALSE(result->HasError());
    auto chunk = result->Fetch();
    REQUIRE(chunk);
    REQUIRE(chunk->size() == 2);
    CHECK(chunk->GetValue(0,0) == Value("A"));
    CHECK(chunk->GetValue(0,1) == Value("a"));
    REQUIRE_FALSE(con.Query("INSERT INTO d VALUES ('a',NULL,NULL)")->HasError());
    result = con.Query(call);
    REQUIRE(result->HasError());
    CHECK(result->GetError().find("duplicate id 'a' in column 'id'") != string::npos);
}

#include "anofox_text_dedupe_execution.hpp"
TEST_CASE("test/cpp/dedupe preparation operator executes TEMP input and expires handles", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_prepare_test");
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    REQUIRE_FALSE(con.Query("CREATE TEMP TABLE d AS SELECT i id,'x' a,'y' b FROM range(2) t(i)")->HasError());
    auto result=con.Query("SELECT * FROM __anofox_text_dedupe_prepare((SELECT id,0::UBIGINT block,id::UBIGINT ordinal,[a,b] vals,['identifier','identifier'] kinds FROM d ORDER BY id),'DE',true)");
    REQUIRE_FALSE(result->HasError());
    auto chunk=result->Fetch();
    REQUIRE(chunk);
    REQUIRE(chunk->size()==2);
    CHECK(chunk->GetValue(0,0)==Value::BIGINT(0));
    CHECK(chunk->GetValue(2,1)==Value::UBIGINT(1));
    CHECK(ListValue::GetChildren(chunk->GetValue(4,0)).size()==2);
    auto handle=chunk->GetValue(1,0).GetValue<uint64_t>();
    while (result->Fetch()) {}
    CHECK_THROWS(duckdb::anofox::dedupe::GetPreparedExecution(*con.context,handle));
}

TEST_CASE("test/cpp/dedupe retrieval operator consumes materialized preparation without downloading", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_retrieval_test");
    auto result=con.Query("WITH p AS MATERIALIZED (SELECT * FROM __anofox_text_dedupe_prepare((SELECT i,0::UBIGINT,i::UBIGINT,['x','y'],['identifier','identifier'] FROM range(3) t(i) ORDER BY i),'DE',true)) SELECT * FROM __anofox_text_dedupe_knn((SELECT handle,min(ordinal)::UBIGINT,count(*)::UBIGINT,0::UBIGINT,0::UBIGINT FROM p GROUP BY handle,block_ordinal),1)");
    REQUIRE_FALSE(result->HasError());
    CHECK(result->RowCount()==0);
}

TEST_CASE("test/cpp/dedupe guarded fields retain bounded equality evidence", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    RecordFormulaEvaluator evaluator(*con.context);
    auto no_embedding=[](const PreparedRecordField &) -> RecordEmbedding { throw std::runtime_error("unexpected embedding"); };
    for (const string raw : {string(17000000,'x'),string(65536,'\xff')}) {
        const auto a=evaluator.PrepareText(raw,"identifier","DE");
        const auto b=evaluator.PrepareText(raw,"identifier","DE");
        const auto c=evaluator.PrepareText(raw+"x","identifier","DE");
        CHECK(a.original.size()<=64);
        const auto equal=evaluator.Score(a,b,true,no_embedding);
        const auto unequal=evaluator.Score(a,c,true,no_embedding);
        const auto &eq=MapValue::GetChildren(StructValue::GetChildren(equal)[3]);
        const auto &ne=MapValue::GetChildren(StructValue::GetChildren(unequal)[3]);
        CHECK(StructValue::GetChildren(eq[0])[1]==Value::DOUBLE(1));
        CHECK(StructValue::GetChildren(ne[0])[1]==Value::DOUBLE(0));
    }
}

TEST_CASE("test/cpp/dedupe preparation rejects nonmonotonic ordinals and blocks", "[text-dedupe]") {
    for (const string input : {
        "SELECT 7 id,0::UBIGINT block,1::UBIGINT ordinal,['x','y'] vals,['identifier','identifier'] kinds",
        "SELECT i id,(1-i)::UBIGINT block,i::UBIGINT ordinal,['x','y'] vals,['identifier','identifier'] kinds FROM range(2) t(i) ORDER BY i"}) {
        DuckDB db(nullptr);
        Connection con(db);
        EnsureExtensionLoaded(db, con, "dedupe_ordinal_test");
        auto result=con.Query("SELECT * FROM __anofox_text_dedupe_prepare(("+input+"),'DE',true)");
        REQUIRE(result->HasError());
        CHECK(result->GetError().find("non-monotonic prepared")!=string::npos);
    }
}

TEST_CASE("test/cpp/dedupe production ScoreRecord aggregates 64 nonassociating fields serially", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    RecordFormulaEvaluator evaluator(*con.context);
    vector<PreparedRecordField> fields;
    vector<RecordFieldPlan> plan;
    for (idx_t i=0;i<64;++i) {
        fields.push_back(evaluator.Prepare(Value(std::to_string(i)),"material_text","DE"));
        plan.push_back({std::to_string(i),false,false});
    }
    auto scorer=[](const PreparedRecordField &a,const PreparedRecordField &) {
        const auto score=a.original=="0" ? 1. : 0x1p-54;
        return Value::STRUCT({{"score",Value::DOUBLE(score)},{"kind",Value("material_text")},{"status",Value("ok")},
            {"components",Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,{}, {})},
            {"evidence",Value::LIST(LogicalTypeId::VARCHAR,{})},{"truncated_a",Value::BOOLEAN(false)},
            {"truncated_b",Value::BOOLEAN(false)}});
    };
    auto no_embedding=[](const PreparedRecordField &) -> RecordEmbedding { throw std::runtime_error("unexpected embedding"); };
    const auto result=evaluator.ScoreRecord(fields,fields,plan,true,no_embedding,scorer);
    CHECK(result.orientation.score==std::optional<double>(1./64.));
    CHECK(result.values[3]==Value::BIGINT(64));
    CHECK(ListValue::GetChildren(result.values[11]).size()==64);
}

TEST_CASE("test/cpp/dedupe full record parity covers statuses unequal fuzzy kinds auto and stub decide", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_full_parity");
    ExtensionLoader loader(*db.instance,"dedupe_full_parity");
    auto embedding=[](const string &text) {
        return RecordEmbedding {text.size()%2 ? std::vector<float>{1.F,0.F} : std::vector<float>{.6F,.8F},false};
    };
    SetRecordFormulaProviders(*con.context,embedding,true);
    ScalarFunction decide("decide_choice_distribution",{LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR,
        LogicalType::LIST(LogicalTypeId::VARCHAR),LogicalTypeId::VARCHAR},
        LogicalType::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE),
        [](DataChunk &args,ExpressionState &,Vector &result) {
            for (idx_t row=0;row<args.size();++row) {
                const auto labels=args.GetValue(2,row);
                vector<Value> keys=ListValue::GetChildren(labels),values;
                for (idx_t i=0;i<keys.size();++i) values.push_back(Value::DOUBLE(i==0 ? 1 : 0));
                result.SetValue(row,Value::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE,keys,values));
            }
        });
    loader.RegisterFunction(decide);
    REQUIRE_FALSE(con.Query("CREATE OR REPLACE MACRO decide_models() AS TABLE SELECT 'stub' model,'stub' provider,'local' \"mode\",true is_default")->HasError());
    struct Case { string kind,left,right; bool address=true,automatic=false,decide=false,lost=false,insufficient=false; };
    const vector<Case> cases {
        {"person_name","'Anna Meyer'","'Anne Meier'"},
        {"company_name","'Acme GmbH'","'Acme Trading Ltd'"},
        {"address","'12 Main Street Berlin'","'14 Main Street Berlin'"},
        {"material_text","'blue valve DN 20'","'red valve DN 25'"},
        {"free_text","'blue wooden chair'","'green metal chair'"},
        {"identifier","NULL::VARCHAR","'x'"},
        {"phone","'not a phone'","'+4930123456'"},
        {"identifier","repeat('x',65537)","repeat('y',65537)"},
        {"address","'12 Main Street Berlin'","'14 Main Street Berlin'",false},
        {"kind","'FERT'","'HALB'"},
        {"identifier","10","11",true,false,false,true},
        {"auto","'valid@example.com'","'other@example.com'",true,true},
        {"auto","'valid@example.com'","'not-an-email'",true,true},
        {"auto","'Anna Meyer'","'Acme GmbH'",true,true,true},
        {"identifier","NULL::VARCHAR","NULL::VARCHAR",true,false,false,false,true}
    };
    for (const auto &fixture : cases) {
        INFO(fixture.kind); INFO(fixture.left); INFO(fixture.right);
        SetRecordFormulaProviders(*con.context,embedding,fixture.address);
        REQUIRE_FALSE(con.Query("DROP TABLE IF EXISTS full_parity")->HasError());
        const string ordinary=fixture.insufficient ? "NULL::VARCHAR" : "'shared'";
        REQUIRE_FALSE(con.Query("CREATE TABLE full_parity AS SELECT 1 id,"+ordinary+" a0,"+ordinary+" b0,"+
            ordinary+" a1,"+ordinary+" b1,"+fixture.left+" a2,"+fixture.right+" b2")->HasError());
        string options="kinds := MAP {'a0':'identifier','a1':'identifier'";
        if (!fixture.automatic) options+=",'a2':'"+fixture.kind+"'";
        options+="}";
        if (fixture.decide) options+=",use_decide := true,decide_model := 'stub'";
        auto types=con.Query("SELECT * FROM text_match_types('full_parity',['a0','a1','a2'],['b0','b1','b2'],"+options+")");
        INFO((types->HasError() ? types->GetError() : string()));
        REQUIRE_FALSE(types->HasError());
        auto type_chunk=types->Fetch(); REQUIRE(type_chunk); REQUIRE(type_chunk->size()==3);
        if (fixture.decide) CHECK(type_chunk->GetValue(3,2)==Value("decide"));
        auto expected=con.Query("SELECT * EXCLUDE(record_pair_id) FROM text_match_records('full_parity','id',['a0','a1','a2'],['b0','b1','b2'],"+options+")");
        REQUIRE_FALSE(expected->HasError());
        auto expected_chunk=expected->Fetch(); REQUIRE(expected_chunk);
        auto raw=con.Query("SELECT a0,b0,a1,b1,CAST(a2 AS VARCHAR),CAST(b2 AS VARCHAR) FROM full_parity");
        auto source=raw->Fetch(); REQUIRE(source);
        REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
        RecordFormulaEvaluator evaluator(*con.context);
        vector<PreparedRecordField> a,b;
        vector<RecordFieldPlan> plan;
        for (idx_t i=0;i<3;++i) {
            auto value=type_chunk->GetValue(2,i);
            auto kind=value.IsNull() ? string() : value.GetValue<string>();
            a.push_back(evaluator.Prepare(source->GetValue(2*i,0),kind,"DE"));
            b.push_back(evaluator.Prepare(source->GetValue(2*i+1,0),kind,"DE"));
            plan.push_back({"a"+std::to_string(i),kind=="kind",i==2 && fixture.lost});
        }
        auto actual=evaluator.ScoreRecord(a,b,plan,true,[&](const PreparedRecordField &field) { return embedding(field.embedding_text); });
        REQUIRE(actual.values.size()==expected->ColumnCount());
        for (idx_t col=0;col<actual.values.size();++col) {
            auto wanted=expected_chunk->GetValue(col,0);
            if (col==11) {
                vector<Value> fields;
                for (const auto &field : ListValue::GetChildren(wanted)) {
                    auto parts=StructValue::GetChildren(field); parts[1]=parts[0];
                    fields.push_back(Value::STRUCT(field.type(),std::move(parts)));
                }
                wanted=Value::LIST(fields);
            }
            INFO(col); INFO(wanted.ToString()); INFO(actual.values[col].ToString());
            // The existing SQL reduction and serial kernel may differ by an
            // ulp; the binding contract permits 1e-12 for injected aggregation.
            if (wanted.IsNull()) CHECK(actual.values[col].IsNull());
            else {
                REQUIRE_FALSE(actual.values[col].IsNull());
                if (col==0) CHECK(std::abs(actual.values[col].GetValue<double>()-wanted.GetValue<double>())<=1e-12);
                else CHECK(actual.values[col]==wanted);
            }
        }
        REQUIRE_FALSE(con.Query("ROLLBACK")->HasError());
    }
    SetRecordFormulaProviders(*con.context,{},std::nullopt);
}

#include "anofox_text_embed_load.hpp"
#include "test_fixture_env.hpp"
TEST_CASE("test/cpp/dedupe singleton embedding reports truncation from its tokenization", "[text-dedupe]") {
    if (!anofox_test::RequireFixtureEnv("ANOFOX_TEXT_EMBED_MODELS_READY", "dedupe singleton embedding truncation")) {
        return;
    }
    using namespace duckdb;
    using namespace duckdb::anofox;
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_tokenization");
    TextInterruptScope scope(con.context.get());
    auto model=text_embed::LoadEmbedder(*con.context,"granite-embedding-278m-multilingual");
    std::string long_text;
    for (int i=0;i<1000;++i) long_text+=" industrial valve";
    std::vector<bool> flags;
    auto result=model->Embed({"blue valve",long_text},text_embed::Kind::Passage,true,false,false,&flags);
    REQUIRE(flags.size()==2);
    CHECK_FALSE(flags[0]);
    CHECK(flags[1]);
    CHECK(result[0].has_value());
    CHECK_FALSE(result[1].has_value());
}

TEST_CASE("test/cpp/material attribute conflicts handle delimited specs, voltages, and elastomer aliases", "[text-dedupe]") {
    auto contains = [](const std::vector<std::string> &v, const std::string &needle) {
        return std::find(v.begin(), v.end(), needle) != v.end();
    };

    auto a = MaterialAttributes("refrigerant chiller vorta-19 dn65 pn16 l350mm en-gjs-400 epdm 24vdc");
    auto b = MaterialAttributes("refrigerant chiller, vorta-19, dn, 80, pn, 63, 150, mm, en-gjs-400, epdm, 400vac");
    auto conflicts = MaterialConflicts(a, b);
    CHECK(contains(conflicts, "attribute_conflict:dn"));
    CHECK(contains(conflicts, "attribute_conflict:pn"));
    CHECK(contains(conflicts, "attribute_conflict:mm"));
    CHECK(contains(conflicts, "attribute_conflict:voltage"));

    auto norm_a = MaterialAttributes("valve dn: 25 pn: 16 l: 150, mm ethylene-propylene 24 v dc");
    auto norm_b = MaterialAttributes("valve dn25 pn16 l150mm epdm 24vdc");
    CHECK(MaterialConflicts(norm_a, norm_b).empty());

    auto rub_conflicts = MaterialConflicts(MaterialAttributes("seal fkm 24vdc"),
                                           MaterialAttributes("seal ethylene-propylene 24vdc"));
    CHECK(contains(rub_conflicts, "attribute_conflict:rubber"));

    CHECK(contains(MaterialConflicts(MaterialAttributes("motor 24vdc"), MaterialAttributes("motor 400vac")),
                   "attribute_conflict:voltage"));
    CHECK(contains(MaterialConflicts(MaterialAttributes("motor 24vdc"), MaterialAttributes("motor 24vac")),
                   "attribute_conflict:voltage"));
    CHECK(MaterialConflicts(MaterialAttributes("motor 24vdc"), MaterialAttributes("motor standard")).empty());
    CHECK(MaterialConflicts(MaterialAttributes("motor 24,5 vdc"), MaterialAttributes("motor 24.5 v dc")).empty());
    CHECK(contains(MaterialConflicts(MaterialAttributes("motor 24,5 vdc"), MaterialAttributes("motor 245 vdc")),
                   "attribute_conflict:voltage"));

    auto measured = material_v3::Measures("valve, dn, 80, 150, mm, ethylene-propylene");
    CHECK(measured.find("150mm") != std::string::npos);
    CHECK(measured.find("epdm") != std::string::npos);
}

TEST_CASE("test/cpp/dedupe invalid vat passes through when two usable fields remain", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    RecordFormulaEvaluator evaluator(*con.context);
    const vector<RecordFieldPlan> plan {{"a", false, false}, {"b", false, false}, {"v", false, false}};
    auto no_embedding = [](const PreparedRecordField &) -> RecordEmbedding {
        throw std::runtime_error("unexpected embedding");
    };

    for (const string &bad_vat : {"CHE-123.456.789 MWST", "DE123456789"}) {
        vector<PreparedRecordField> fields {
            evaluator.Prepare(Value("x"), "identifier", "DE"),
            evaluator.Prepare(Value("y"), "identifier", "DE"),
            evaluator.Prepare(Value(bad_vat), "vat", "DE")
        };
        auto result = evaluator.ScoreRecord(fields, fields, plan, true, no_embedding);
        CHECK(result.orientation.status == "ok");
        REQUIRE(result.orientation.score.has_value());
        CHECK(*result.orientation.score == Approx(1.0));
        CHECK(result.values[6] == Value::BIGINT(1)); // record_invalid_columns
        auto field_list = ListValue::GetChildren(result.values[11]);
        REQUIRE(field_list.size() == 3);
        CHECK(StructValue::GetChildren(field_list[2])[3] == Value("invalid"));
    }

    // Raw malformed UTF-8 in a VAT column MUST still force record_status = 'invalid'.
    vector<PreparedRecordField> corrupt_fields {
        evaluator.Prepare(Value("x"), "identifier", "DE"),
        evaluator.Prepare(Value("y"), "identifier", "DE"),
        evaluator.PrepareText(std::string("\xff", 1), "vat", "DE")
    };
    auto corrupt_result = evaluator.ScoreRecord(corrupt_fields, corrupt_fields, plan, true, no_embedding);
    CHECK(corrupt_result.orientation.status == "invalid");
    CHECK_FALSE(corrupt_result.orientation.score.has_value());
    CHECK(corrupt_result.values[6] == Value::BIGINT(1));
}

#include "anofox_text_dedupe_kernel.hpp"
#include <cstring>
#include <map>
TEST_CASE("test/cpp/dedupe pair evaluator is bit-identical to scoring both record orientations", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("BEGIN TRANSACTION")->HasError());
    // Makes address evidence available without libpostal and its assets.
    SetRecordFormulaProviders(*con.context, {}, true);
    RecordFormulaEvaluator single(*con.context);
    RecordPairEvaluator paired(*con.context);
    paired.WarmUp();

    const auto embed = [](const std::string &text) {
        size_t sum = 0;
        for (const char c : text) sum = sum * 31 + static_cast<unsigned char>(c);
        return RecordEmbedding {{static_cast<float>(sum % 17) / 17.F, static_cast<float>(sum % 5) / 5.F, .1F},
                                text.size() > 40};
    };
    const auto check_orientation = [](const Orientation &actual, const Orientation &expected) {
        CHECK(actual.status == expected.status);
        CHECK(actual.strict_conflicts == expected.strict_conflicts);
        CHECK(actual.kind_conflict == expected.kind_conflict);
        REQUIRE(actual.score.has_value() == expected.score.has_value());
        if (expected.score) {
            INFO(*actual.score); INFO(*expected.score);
            CHECK(std::memcmp(&*actual.score, &*expected.score, sizeof(double)) == 0);
        }
    };
    struct Scores { Orientation forward, reverse; };
    const auto compare = [&](const vector<PreparedRecordField> &a, const vector<PreparedRecordField> &b,
                             const vector<RecordFieldPlan> &plan, bool truncate) {
        std::map<const PreparedRecordField *, RecordEmbedding> stored;
        for (const auto *side : {&a, &b})
            for (const auto &field : *side)
                if (field.fuzzy && field.status == "ok") stored.emplace(&field, embed(field.embedding_text));
        const RecordEmbeddingProvider by_value = [&](const PreparedRecordField &field) { return stored.at(&field); };
        const RecordEmbeddingRefProvider by_reference =
            [&](const PreparedRecordField &field) -> const RecordEmbedding & { return stored.at(&field); };

        const auto forward = single.ScoreRecord(a, b, plan, truncate, by_value);
        const auto reverse = single.ScoreRecord(b, a, plan, truncate, by_value);
        for (const double threshold : {0., .5, 1.}) {
            const auto expected = duckdb::anofox::dedupe::ScorePair(0, 1, threshold, [&](size_t left, size_t) {
                return left == 0 ? forward.orientation : reverse.orientation;
            });
            const auto &expected_values = expected.score_orientation == "a_to_b" ? forward.values : reverse.values;
            for (const bool diagnostics : {false, true}) {
                INFO("truncate=" << truncate << " threshold=" << threshold << " diagnostics=" << diagnostics);
                const auto actual = paired.ScorePairRecords(a, b, plan, truncate, by_reference, diagnostics);
                check_orientation(actual.forward, forward.orientation);
                check_orientation(actual.reverse, reverse.orientation);
                const auto pair = duckdb::anofox::dedupe::ScorePairFromOrientations(actual.forward, actual.reverse, threshold);
                check_orientation(pair.chosen, expected.chosen);
                CHECK(pair.score_orientation == expected.score_orientation);
                CHECK(pair.veto_reason == expected.veto_reason);
                CHECK(pair.veto_orientation == expected.veto_orientation);
                CHECK(pair.is_edge == expected.is_edge);
                if (!diagnostics) {
                    CHECK(actual.chosen_values.empty());
                    continue;
                }
                REQUIRE(actual.chosen_values.size() == expected_values.size());
                for (idx_t col = 0; col < expected_values.size(); ++col) {
                    const auto &value = actual.chosen_values[col], &wanted = expected_values[col];
                    INFO(col); INFO(value.ToString()); INFO(wanted.ToString());
                    CHECK(value.type() == wanted.type());
                    REQUIRE(value.IsNull() == wanted.IsNull());
                    if (!wanted.IsNull()) CHECK(value == wanted);
                }
            }
        }
        return Scores {forward.orientation, reverse.orientation};
    };

    using Text = std::optional<std::string>;
    struct Fixture { std::string kind; Text left, right; };
    const Text null = std::nullopt, malformed = std::string("\xff", 1), oversize = std::string(65537, 'x');
    const vector<Fixture> fixtures {
        {"person_name", Text("Anna Meyer"), Text("Anne Meier")},
        {"person_name", Text("Anna  MEYER"), Text("anna meyer")},
        {"person_name", Text("Anna Anna Meyer"), Text("Meyer, Anna")},
        {"person_name", Text("..."), Text("Anna Meyer")},
        {"company_name", Text("Acme GmbH"), Text("Acme Trading Ltd")},
        {"company_name", Text("M\xc3\xbcller&S\xc3\xb6hne GmbH & Co. KG"), Text("Mueller und Soehne Gesellschaft mbH")},
        {"company_name", Text("International Business Machines"), Text("IBM")},
        {"company_name", Text("GmbH"), Text("GmbH & Co. KG")},
        {"address", Text("12 Main Street, Berlin"), Text("14 Main Street, Berlin")},
        {"address", Text("12 Main Street, Berlin"), Text("12 main street,  Berlin")},
        {"address", Text("Main Street"), Text("7 Harbour Road")},
        {"material_text", Text("blue valve DN 20"), Text("red valve DN 25")},
        {"material_text", Text("blue valve DN 20 epdm"), Text("valve DN20 ethylene-propylene blue")},
        {"material_text", Text("pump AB-1200 steel"), Text("steel pump AB-1300 spare")},
        {"material_text", Text("hex\tbolt  steel"), Text("steel hex bolt, zinc plated, box of 100 pieces")},
        {"free_text", Text("blue wooden chair"), Text("green metal chair")},
        {"free_text", Text("a text that is longer than the injected token limit"), Text("short text")},
        {"identifier", Text("ID-7"), Text(" ID-7 ")},
        {"identifier", Text("ID-7"), Text("ID-8")},
        {"number", Text("10.0"), Text("+10")},
        {"number", Text("10"), Text("11")},
        {"number", Text("ten"), Text("10")},
        {"email", Text("test@EXAMPLE.com"), Text("test@example.com")},
        {"phone", Text("030 1234567"), Text("+49 30 1234567")},
        {"phone", Text("not a phone"), Text("+49 30 1234567")},
        {"vat", Text("ATU51959202"), Text("ATU51959202")},
        {"vat", Text("DE123456789"), Text("ATU51959202")},
        {"iban", Text("DE89 3704 0044 0532 0130 00"), Text("de89370400440532013000")},
        {"date", Text("2024-01-01"), Text("2024-01-02")},
        {"date", Text("2024-13-01"), Text("2024-01-02")},
        {"money", Text("EUR 10.50"), Text("eur 10.5")},
        {"kind", Text("FERT"), Text("FERT")},
        {"kind", Text("FERT"), Text("HALB")},
        {"kind", null, Text("HALB")},
        {"kind", malformed, oversize},
        {"", Text("x"), Text("y")},
        {"", Text("  "), null},
        {"", malformed, oversize},
        // Guards apply left to right, so these report a different status per direction.
        {"identifier", malformed, oversize},
        {"phone", Text("not a phone"), oversize},
        {"vat", malformed, Text("DE123456789")},
        {"free_text", oversize, malformed},
        {"material_text", malformed, Text("blue valve DN 20")},
        {"company_name", oversize, null},
        {"address", Text("  "), malformed},
        {"person_name", Text("  "), Text("Anna Meyer")},
        {"email", Text("  "), Text("invalid@")},
        {"identifier", null, Text("x")},
        {"identifier", null, null}
    };

    size_t asymmetric = 0;
    vector<PreparedRecordField> all_left, all_right;
    vector<RecordFieldPlan> all_plan;
    const auto append = [&](const Fixture &fixture, vector<PreparedRecordField> &a, vector<PreparedRecordField> &b,
                            vector<RecordFieldPlan> &plan) {
        a.push_back(single.PrepareText(fixture.left, fixture.kind, "DE"));
        b.push_back(single.PrepareText(fixture.right, fixture.kind, "DE"));
        plan.push_back({"c" + std::to_string(plan.size()), fixture.kind == "kind", fixture.kind == "identifier"});
    };
    for (size_t i = 0; i < fixtures.size(); ++i) {
        const auto &fixture = fixtures[i];
        INFO("fixture=" << i << " kind=" << fixture.kind);
        // Without the two anchors most records are 'insufficient'.
        for (const bool anchored : {false, true}) {
            vector<PreparedRecordField> a, b;
            vector<RecordFieldPlan> plan;
            if (anchored) {
                append({"identifier", Text("X-1"), Text("X-1")}, a, b, plan);
                append({"number", Text("1.50"), Text("1.5")}, a, b, plan);
            }
            append(fixture, a, b, plan);
            for (const bool truncate : {true, false}) {
                const auto scores = compare(a, b, plan, truncate);
                compare(b, a, plan, truncate);
                asymmetric += scores.forward.status != scores.reverse.status;
                if (anchored && truncate && scores.forward.status == "ok" && !scores.forward.kind_conflict)
                    append(fixture, all_left, all_right, all_plan);
            }
        }
    }
    CHECK(asymmetric > 0);

    // One wide record: the weighted sums round once per field, in column order.
    REQUIRE(all_plan.size() > 20);
    const auto wide = compare(all_left, all_right, all_plan, true);
    CHECK(wide.forward.status == "ok");
    CHECK(wide.forward.strict_conflicts > 0);

    // Address evidence that is not available abstains the same way in both forms.
    SetRecordFormulaProviders(*con.context, {}, false);
    {
        vector<PreparedRecordField> a, b;
        vector<RecordFieldPlan> plan;
        append({"identifier", Text("X-1"), Text("X-1")}, a, b, plan);
        append({"number", Text("1"), Text("1")}, a, b, plan);
        append({"address", Text("12 Main Street, Berlin"), Text("14 Main Street, Berlin")}, a, b, plan);
        CHECK(compare(a, b, plan, true).forward.status == "unavailable");
    }
    SetRecordFormulaProviders(*con.context, {}, std::nullopt);

    // Both records of a pair are prepared with one kind per column.
    const RecordEmbeddingRefProvider no_embedding = [](const PreparedRecordField &) -> const RecordEmbedding & {
        throw std::runtime_error("unexpected embedding");
    };
    const vector<PreparedRecordField> identifier {single.PrepareText(Text("1"), "identifier", "DE")};
    const vector<PreparedRecordField> number {single.PrepareText(Text("1"), "number", "DE")};
    vector<RecordFieldPlan> one_column;
    one_column.push_back({"c", false, false});
    CHECK_THROWS_AS(paired.ScorePairRecords(identifier, number, one_column, true, no_embedding, false), InternalException);
}

#include <iostream>
#include <iomanip>
TEST_CASE("dedupe token executor throughput measurement", "[.][text-dedupe-benchmark]") {
    using namespace duckdb;
    using namespace duckdb::anofox;
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_benchmark");
    TextInterruptScope scope(con.context.get());
    auto model=text_embed::LoadEmbedder(*con.context,"granite-embedding-278m-multilingual");
    for (size_t target : {16,64,256}) {
        std::vector<std::string> texts;
        for (size_t i=0;i<32;++i) {
            bool found=false;
            for (size_t words=0;words<target;++words) {
                std::string text="item "+std::to_string(i);
                for (size_t j=0;j<words;++j) text+=" valve";
                auto tokens=text_embed::Tokenize(model->Tokenizer(),text,text_embed::Kind::Passage,true,
                    model->Spec().vocabulary_rows,nullptr,model->Spec().uses_prefix);
                if (tokens->size()==target) { texts.push_back(text); found=true; break; }
            }
            REQUIRE(found);
        }
        std::vector<std::vector<float>> baseline;
        for (size_t workers : {1,2,4,8}) {
            catalogue::WorkPool pool(workers);
            auto start=std::chrono::steady_clock::now();
            auto output=catalogue::ParallelMap(texts.size(),workers,[&](size_t i) {
                TextInterruptScope worker_scope(con.context.get());
                return *model->Embed({texts[i]},text_embed::Kind::Passage,true,true,false)[0];
            },&pool);
            const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
            if (baseline.empty()) baseline=output;
            CHECK(output==baseline);
            std::cout<<std::setprecision(17)<<"DEDUPE_TOKEN_BENCH {\"tokens\":"<<target<<",\"executors\":"<<workers
                     <<",\"requests\":"<<texts.size()<<",\"seconds\":"<<elapsed<<",\"embeddings_per_second\":"<<texts.size()/elapsed<<"}\n";
        }
    }
}
