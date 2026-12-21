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

TEST_CASE("dedupe prepared strict record formulas match SQL statuses and counts", "[text-dedupe]") {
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

TEST_CASE("dedupe prepared fuzzy formulas use injected vectors without a model", "[text-dedupe]") {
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

TEST_CASE("dedupe retrieval skips guarded parts before joining original strings", "[text-dedupe]") {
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

TEST_CASE("dedupe malformed phone guards retain identifier status counting", "[text-dedupe]") {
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

TEST_CASE("dedupe source plan validates binary IDs inside caller transaction", "[text-dedupe]") {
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
TEST_CASE("dedupe preparation operator executes TEMP input and expires handles", "[text-dedupe]") {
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

TEST_CASE("dedupe retrieval operator consumes materialized preparation without downloading", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    EnsureExtensionLoaded(db, con, "dedupe_retrieval_test");
    auto result=con.Query("WITH p AS MATERIALIZED (SELECT * FROM __anofox_text_dedupe_prepare((SELECT i,0::UBIGINT,i::UBIGINT,['x','y'],['identifier','identifier'] FROM range(3) t(i) ORDER BY i),'DE',true)) SELECT * FROM __anofox_text_dedupe_knn((SELECT handle,min(ordinal)::UBIGINT,count(*)::UBIGINT,0::UBIGINT,0::UBIGINT FROM p GROUP BY handle,block_ordinal),1)");
    REQUIRE_FALSE(result->HasError());
    CHECK(result->RowCount()==0);
}

TEST_CASE("dedupe guarded fields retain bounded equality evidence", "[text-dedupe]") {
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

TEST_CASE("dedupe preparation rejects nonmonotonic ordinals and blocks", "[text-dedupe]") {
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

TEST_CASE("dedupe production ScoreRecord aggregates 64 nonassociating fields serially", "[text-dedupe]") {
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

TEST_CASE("dedupe full record parity covers statuses unequal fuzzy kinds auto and stub decide", "[text-dedupe]") {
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
#include <cstdlib>
TEST_CASE("dedupe singleton embedding reports truncation from its tokenization", "[text-dedupe]") {
    if (!std::getenv("ANOFOX_TEXT_EMBED_MODELS_READY")) return;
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

TEST_CASE("material attribute conflicts handle delimited specs, voltages, and elastomer aliases", "[text-dedupe]") {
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

TEST_CASE("dedupe invalid vat passes through when two usable fields remain", "[text-dedupe]") {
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
