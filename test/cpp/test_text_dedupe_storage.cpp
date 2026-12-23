#include "catch.hpp"
#include "duckdb.hpp"
#include "test_helpers.hpp"
#include "anofox_text_dedupe_storage.hpp"
#include "duckdb/storage/buffer_manager.hpp"

TEST_CASE("test/cpp/dedupe ordinal arrays spill and reload without changing values", "[text-dedupe]") {
    duckdb::DuckDB db(nullptr);
    duckdb::Connection con(db);
    auto temp = duckdb::TestCreatePath("dedupe-spill");
    REQUIRE_FALSE(con.Query("SET temp_directory='" + temp + "'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='8MB'")->HasError());
    auto &manager = duckdb::BufferManager::GetBufferManager(*con.context);
    constexpr size_t count = 4 * 1024 * 1024;
    duckdb::anofox::dedupe::ManagedArray<uint64_t> rows(manager,count);
    for (size_t i=0;i<count;i+=1021) rows.Set(i,uint64_t(i)*17+1);
    CHECK(manager.GetUsedSwap() > 0);
    for (size_t i=0;i<count;i+=1021) CHECK(rows.Get(i) == uint64_t(i)*17+1);
    CHECK(rows.Get(1) == 0);
    CHECK_THROWS(rows.Get(count));
}

TEST_CASE("test/cpp/dedupe managed components retain minima incident edges and exclusive counters", "[text-dedupe]") {
    duckdb::DuckDB db(nullptr);
    duckdb::Connection con(db);
    auto &manager = duckdb::BufferManager::GetBufferManager(*con.context);
    duckdb::anofox::dedupe::ManagedComponents state(manager,5);
    state.Accept(3,4,.9);
    state.Accept(2,3,.9);
    state.Accept(0,2,.8);
    CHECK(state.Root(4) == 0);
    CHECK(state.Get(state.Root(4)).size == 4);
    CHECK(state.Get(4).best_peer == 3);
    CHECK(state.Get(3).best_peer == 2);
    CHECK_FALSE(state.Get(1).has_best);
    state.Observe(0,true,true,true);
    state.Observe(0,false,true,true);
    state.Observe(0,false,false,true);
    state.Observe(0,false,false,false);
    auto row = state.Get(0);
    CHECK(row.candidates == 4);
    CHECK(row.abstained == 1);
    CHECK(row.vetoed == 1);
    CHECK(row.below_threshold == 1);
    CHECK(row.accepted == 1);
}

TEST_CASE("test/cpp/dedupe managed initialization releases reservations on interruption", "[text-dedupe]") {
    duckdb::DuckDB db(nullptr);
    duckdb::Connection con(db);
    auto &manager = duckdb::BufferManager::GetBufferManager(*con.context);
    const auto before = manager.GetUsedMemory();
    size_t calls = 0;
    CHECK_THROWS_WITH((duckdb::anofox::dedupe::ManagedComponents(manager,100000,[&] {
        if (++calls == 3) throw std::runtime_error("cancelled");
    })),"cancelled");
    CHECK(calls == 3);
    CHECK(manager.GetUsedMemory() == before);
}

#include "anofox_text_dedupe_rows.hpp"
TEST_CASE("test/cpp/dedupe prepared rows preserve guarded bytes and vector bits across spill", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET temp_directory='"+TestCreatePath("dedupe-prepared-spill")+"'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='16MB'")->HasError());
    PreparedRows store(*con.context,LogicalTypeId::BIGINT);
    StoredRecord row;
    row.block=7;
    duckdb::anofox::text_match::PreparedRecordField field;
    field.original=std::string(1024,'x')+std::string("\xff",1);
    field.input_status=field.status="invalid";
    field.kind="free_text";
    field.address["unit"].insert("2");
    row.fields.push_back(field);
    row.embeddings.push_back({{.25F,-.5F},true});
    row.retrieval={1.F,0.F};
    for (size_t i=0;i<24000;++i) { row.id=Value::BIGINT(i); store.Append(row); }
    CHECK(BufferManager::GetBufferManager(*con.context).GetUsedSwap()>0);
    for (size_t i : {size_t(0),size_t(2047),size_t(2048),size_t(23999)}) {
        const auto copy=store.Get(i);
        CHECK(copy.id==Value::BIGINT(i));
        CHECK(copy.fields[0].original==field.original);
        CHECK(copy.fields[0].address==field.address);
        CHECK(copy.embeddings[0].vector==row.embeddings[0].vector);
        CHECK(copy.embeddings[0].truncated);
        CHECK(copy.retrieval==row.retrieval);
    }
}

TEST_CASE("test/cpp/dedupe maximum-width prepared records use bounded spill chunks", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET temp_directory='"+TestCreatePath("dedupe-wide-spill")+"'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='64MB'")->HasError());
    PreparedRows store(*con.context,LogicalTypeId::BIGINT);
    StoredRecord row;
    row.block=0;
    for (size_t i=0;i<64;++i) {
        duckdb::anofox::text_match::PreparedRecordField field;
        field.original=std::string(65536,char('a'+i%26));
        field.text=field.normalized=field.original;
        field.kind="free_text";
        field.status=field.input_status="ok";
        row.fields.push_back(std::move(field));
        row.embeddings.push_back({std::vector<float>(768,.125F),false});
    }
    for (size_t i=0;i<12;++i) { row.id=Value::BIGINT(i); store.Append(row); }
    CHECK(BufferManager::GetBufferManager(*con.context).GetUsedSwap()>0);
    for (size_t i : {size_t(0),size_t(11),size_t(5)}) {
        auto restored=store.Get(i);
        CHECK(restored.id==Value::BIGINT(i));
        REQUIRE(restored.fields.size()==64);
        for (size_t j=0;j<64;++j) CHECK(restored.fields[j].original==row.fields[j].original);
    }
}

#include "anofox_text_dedupe_cache.hpp"
TEST_CASE("test/cpp/dedupe embedding cache accounts bytes and separates execution policies", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    auto &manager=BufferManager::GetBufferManager(*con.context);
    const auto before=manager.GetUsedMemory();
    {
        EmbeddingCache cache(manager,4096);
        CHECK(manager.GetUsedMemory()==before); // F13: strict-only executions reserve no cache
        EmbeddingKey key {"revision","passage","free_text", "text",true,true};
        std::vector<float> value(768,.125F), found;
        CHECK_FALSE(cache.Find(key,found));
        cache.Insert(key,value);
        REQUIRE(cache.Find(key,found));
        CHECK(found==value);
        auto other=key;
        other.transform="material:measures";
        CHECK_FALSE(cache.Find(other,found));
        cache.Insert(other,value);
        CHECK_FALSE(cache.Find(key,found));
        CHECK(cache.Find(other,found));
        CHECK(cache.UsedBytes()<=cache.BudgetBytes());
        other.singleton=false;
        CHECK_FALSE(cache.Find(other,found));
        other=key; other.revision="another";
        CHECK_FALSE(cache.Find(other,found));
        other=key; other.truncate=false;
        CHECK_FALSE(cache.Find(other,found));
        other=key; other.role="query";
        CHECK_FALSE(cache.Find(other,found));
    }
    CHECK(manager.GetUsedMemory()==before);
    EmbeddingCache disabled(manager,0);
    EmbeddingKey key {"r","passage","free_text","a",true,true};
    std::vector<float> value(768,.125F),found;
    disabled.Insert(key,value);
    CHECK_FALSE(disabled.Find(key,found));
    CHECK(disabled.UsedBytes()==0);
}

#include "anofox_text_dedupe_prepare.hpp"
TEST_CASE("test/cpp/dedupe preparation connects singleton cache and guarded spill storage", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    std::atomic<size_t> calls {0};
    Preparation preparation(*con.context,LogicalTypeId::BIGINT,"DE",true,4,1024*1024,
        [&](const std::string &) { ++calls; return duckdb::anofox::text_match::RecordEmbedding {{1.F,0.F},false}; });
    vector<std::optional<std::string>> values {std::string("same"),std::string("same"),std::string("\xff",1)};
    vector<string> kinds {"free_text","free_text","free_text"};
    auto status=preparation.Append(Value::BIGINT(1),0,values,kinds);
    CHECK(status.invalid_parts==1);
    CHECK(calls==2); // one unique field plus joined retrieval
    preparation.Append(Value::BIGINT(2),0,values,kinds);
    CHECK(calls==2);
    auto row=preparation.rows.Get(1);
    CHECK(row.fields[2].status=="invalid");
    CHECK(row.embeddings[0].vector==row.embeddings[1].vector);
    CHECK(row.embeddings[2].vector.empty());
    CHECK(row.retrieval==std::vector<float> {1.F,0.F});
}

#include "anofox_text_dedupe_candidates.hpp"
TEST_CASE("test/cpp/dedupe blocked retrieval candidates stream canonical ties from prepared storage", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    Preparation preparation(*con.context,LogicalTypeId::BIGINT,"DE",true,2,0,
        [](const std::string &) { return duckdb::anofox::text_match::RecordEmbedding {{1.F,0.F},false}; });
    for (size_t i=0;i<5;++i)
        preparation.Append(Value::BIGINT(i),i<3 ? 0 : 1,{std::string("same"),std::string("same")},{"free_text","free_text"});
    BlockCandidates candidates(*con.context,preparation.rows,0,3,1);
    REQUIRE(candidates.Count()==3);
    CHECK(candidates.Get(0)==Pair {0,1});
    CHECK(candidates.Get(1)==Pair {0,1});
    CHECK(candidates.Get(2)==Pair {0,2});
    BlockCandidates second(*con.context,preparation.rows,3,2,1);
    REQUIRE(second.Count()==2);
    CHECK(second.Get(0)==Pair {3,4});
    CHECK(second.Get(1)==Pair {3,4});
    CHECK_THROWS(BlockCandidates(*con.context,preparation.rows,2,2,1));
    CHECK_THROWS(BlockCandidates(*con.context,preparation.rows,4,2,1));
    CHECK_THROWS(BlockCandidates(*con.context,preparation.rows,0,3,0));
    CHECK_THROWS(candidates.Get(3));
    Preparation strict(*con.context,LogicalTypeId::BIGINT,"DE",true,1,0);
    strict.Append(Value::BIGINT(1),0,{std::string("x"),std::string("y")},{"identifier","identifier"});
    BlockCandidates none(*con.context,strict.rows,0,1,10);
    CHECK(none.Count()==0);
}

TEST_CASE("test/cpp/dedupe cache hits preserve injected truncation metadata", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    Preparation preparation(*con.context,LogicalTypeId::BIGINT,"DE",false,2,1024*1024,
        [](const std::string &) { return duckdb::anofox::text_match::RecordEmbedding {{1.F,0.F},true}; });
    for (size_t i=0;i<2;++i) {
        preparation.Append(Value::BIGINT(i),0,{std::string("same"),std::string("same")},{"free_text","free_text"});
        const auto row=preparation.rows.Get(i);
        CHECK(row.embeddings[0].truncated);
        CHECK(row.embeddings[1].truncated);
        CHECK(row.retrieval.empty());
    }
}

TEST_CASE("test/cpp/dedupe prepared storage accounts large VARCHAR ID payloads", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    StoredRecord row;
    row.block=0; row.id=Value("small");
    const auto small=PreparedRows::RowBytes(row);
    row.id=Value(string(2*1024*1024,'x'));
    CHECK(PreparedRows::RowBytes(row)>=small+2*1024*1024-5);
    PreparedRows rows(*con.context,LogicalTypeId::VARCHAR);
    rows.Append(row);
    CHECK(rows.StagingBytes(0)>=2*1024*1024);
    CHECK(rows.Get(0).id==row.id);
}

TEST_CASE("test/cpp/dedupe retrieval sweeps do not decode prepared field payloads", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    PreparedRows rows(*con.context,LogicalTypeId::BIGINT);
    for (size_t i=0;i<5;++i) {
        StoredRecord row;
        row.id=Value::BIGINT(i); row.block=7;
        row.retrieval={1.F,0.F};
        duckdb::anofox::text_match::PreparedRecordField field;
        field.original=string(800000,'x');
        row.fields.push_back(field); row.embeddings.resize(1);
        rows.Append(row);
    }
    const auto before=rows.DecodedParts();
    BlockCandidates candidates(*con.context,rows,0,5,2);
    CHECK(candidates.Count()==10);
    CHECK(rows.DecodedParts()==before);
    for (size_t i=0;i<5;++i) {
        CHECK(rows.GetBlock(i)==7);
        CHECK(rows.GetRetrieval(i)==std::vector<float>{1.F,0.F});
    }
    CHECK(rows.DecodedParts()==before);
    for (size_t i=0;i<5;++i) CHECK(rows.GetId(i)==Value::BIGINT(i));
    CHECK(rows.DecodedParts()==before); // Output ID lookups must not decode field payloads.
}

#include <condition_variable>
TEST_CASE("test/cpp/dedupe row tiles fill eight singleton executors across rows", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    std::mutex mutex;
    std::condition_variable ready;
    size_t active=0,peak=0;
    bool released=false;
    Preparation preparation(*con.context,LogicalTypeId::BIGINT,"DE",true,8,0,
        [&](const std::string &) {
            std::unique_lock<std::mutex> guard(mutex);
            ++active; peak=std::max(peak,active);
            if (peak==8) { released=true; ready.notify_all(); }
            ready.wait_for(guard,std::chrono::seconds(2),[&] { return released; });
            --active;
            return duckdb::anofox::text_match::RecordEmbedding {{1.F,0.F},false};
        });
    vector<StoredRecord> input;
    for (size_t i=0;i<32;++i)
        input.push_back(preparation.PrepareInput(Value::BIGINT(i),0,
            {"unique text "+std::to_string(i),"id-"+std::to_string(i)},{"free_text","identifier"}));
    const auto output=preparation.AppendBatch(std::move(input));
    CHECK(peak==8);
    REQUIRE(output.size()==32);
    REQUIRE(preparation.rows.Count()==32);
    for (size_t i=0;i<32;++i) {
        CHECK(preparation.rows.Get(i).id==Value::BIGINT(i));
        CHECK(output[i].retrieval_available);
    }
}

TEST_CASE("test/cpp/dedupe large VARCHAR IDs spill under a low memory limit", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET temp_directory='"+TestCreatePath("dedupe-large-id-spill")+"'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='32MB'")->HasError());
    auto &manager=BufferManager::GetBufferManager(*con.context);
    PreparedRows rows(*con.context,LogicalTypeId::VARCHAR);
    const string prefix(512*1024,'x');
    for (size_t i=0;i<96;++i) {
        StoredRecord row;
        row.id=Value(prefix+std::to_string(i)); row.block=0;
        ScopedWorkspace staging(manager,4*PreparedRows::RowBytes(row));
        rows.Append(row);
    }
    CHECK(manager.GetUsedSwap()>0);
    CHECK(manager.GetUsedMemory()<=manager.GetMaxMemory());
    const auto decoded=rows.DecodedParts();
    for (size_t i : {size_t(0),size_t(47),size_t(95)}) CHECK(rows.GetId(i)==Value(prefix+std::to_string(i)));
    CHECK(rows.DecodedParts()==decoded);
}

TEST_CASE("test/cpp/dedupe scattered peers retain four decoded parts", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    PreparedRows rows(*con.context,LogicalTypeId::BIGINT);
    for (idx_t i=0;i<800;++i) {
        StoredRecord row;
        row.id=Value::BIGINT(i); row.block=0;
        rows.Append(row);
    }
    for (int repeat=0;repeat<3;++repeat)
        for (auto ordinal : {0,260,520,780}) CHECK(rows.Get(ordinal).id.GetValue<int64_t>()==ordinal);
    CHECK(rows.DecodedParts()==4);
}

TEST_CASE("test/cpp/dedupe concurrent real PreparedRows kNN matches serial under spill", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET temp_directory='"+TestCreatePath("dedupe-knn-concurrent-spill")+"'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='12MB'")->HasError());
    auto &manager=BufferManager::GetBufferManager(*con.context);
    PreparedRows rows(*con.context,LogicalTypeId::BIGINT);
    constexpr size_t count=2100;
    for (size_t i=0;i<count;++i) {
        StoredRecord row;
        row.id=Value::BIGINT(static_cast<int64_t>(i));
        row.block=0;
        row.retrieval.assign(768,0.F);
        row.retrieval[i%16]=0.8F;
        row.retrieval[16+(i%37)]=0.6F;
        rows.Append(row);
    }
    CHECK(manager.GetUsedSwap()>0);
    std::vector<Pair> serial,parallel;
    auto read=[&](size_t i) { return rows.GetRetrieval(i); };
    ForEachExactCandidate(count,768,5,4*1024*1024,read,[&](Pair p) { serial.push_back(p); },[] {},1);
    ForEachExactCandidate(count,768,5,4*1024*1024,read,[&](Pair p) { parallel.push_back(p); },[] {},4);
    REQUIRE_FALSE(serial.empty());
    CHECK(parallel==serial);
}

TEST_CASE("test/cpp/dedupe BlockCandidates minimum scratch includes k*sizeof(Pair)", "[text-dedupe]") {
    using namespace duckdb;
    using namespace duckdb::anofox::dedupe;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET memory_limit='8MB'")->HasError());
    REQUIRE_FALSE(con.Query("SET max_temp_directory_size='0B'")->HasError());
    PreparedRows rows(*con.context,LogicalTypeId::BIGINT);
    for (idx_t i=0;i<2;++i) {
        StoredRecord row;
        row.id=Value::BIGINT(i);
        row.block=0;
        row.retrieval.assign(768,i==0 ? 1.F : 0.F);
        rows.Append(row);
    }
    // For dim=768, k=1000: old minimum (missing k*sizeof(Pair)) is 22,232 B,
    // while the true kernel minimum (including k*sizeof(Pair)) is 38,232 B.
    // With temp spill disabled, leave 1 block (256 KiB) for ManagedArray<OrdinalPair>
    // plus ~36 KiB so the halving shrink loop lands on 31,250 B, strictly inside the gap.
    auto &manager=BufferManager::GetBufferManager(*con.context);
    const auto headroom=manager.GetBlockAllocSize()+36*1024;
    const auto used=manager.GetUsedMemory();
    const auto limit=manager.GetMaxMemory();
    REQUIRE(limit>used+headroom);
    const auto hold=limit-used-headroom;
    manager.ReserveMemory(hold);
    struct Release { BufferManager &m; size_t bytes; ~Release() { m.FreeReservedMemory(bytes); } } release {manager,hold};
    CHECK_THROWS_AS(BlockCandidates(*con.context,rows,0,2,1000),InvalidInputException);
}
