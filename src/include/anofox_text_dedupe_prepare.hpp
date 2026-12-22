#pragma once
#include "anofox_text_dedupe_rows.hpp"
#include "anofox_text_dedupe_cache.hpp"
#include "anofox_text_embed_load.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include "anofox_text_catalogue_parallel.hpp"
#include "anofox_text_dedupe_storage.hpp"
#include "anofox_text_runtime.hpp"
#include <chrono>
#include <openssl/sha.h>
#include "anofox_trace.hpp"

namespace duckdb {
namespace anofox {
namespace dedupe {
struct PreparedRowCounters { uint64_t strict_skipped=0,invalid_parts=0,too_long_parts=0; };
struct PreparedAppendResult : text_match::RecordRetrievalInput {
    vector<std::pair<idx_t,string>> strict_keys;
    bool retrieval_available=false;
};
// Execution-local preparation. A caller materializes and validates IDs before
// calling Append, and supplies the source-wide resolved kinds in column order.
class Preparation {
    ClientContext &context;
    text_match::RecordFormulaEvaluator formulas;
    EmbeddingCache cache;
    std::shared_ptr<text_embed::Embedder> model;
    std::function<text_match::RecordEmbedding(const std::string &)> injected;
    size_t workers;
    std::unique_ptr<catalogue::WorkPool> pool;
    bool truncate;
    string region;
public:
    PreparedRows rows;
    ManagedAppendArray<PreparedRowCounters> row_counters;
    uint64_t skipped_groups=0,skipped_members=0,omitted_pairs=0,hub_groups=0,hub_members=0;
    double strict_seconds=0;
    uint64_t invalid_parts=0,too_long_parts=0,truncated_fields=0,omitted_retrieval=0,largest_block=0;
    uint64_t total_cache_hits=0;
    double preparation_seconds=0,retrieval_seconds=0;
    Preparation(ClientContext &context, const LogicalType &id_type, string region, bool truncate,
                size_t workers, size_t cache_bytes,
                std::function<text_match::RecordEmbedding(const std::string &)> injected = {})
        : context(context), formulas(context), cache(BufferManager::GetBufferManager(context),cache_bytes),
          injected(std::move(injected)), workers((std::min)(size_t(MAX_TEXT_MAX_WORKERS),(std::max)(size_t(1),workers))),
          truncate(truncate), region(std::move(region)), rows(context,id_type),row_counters(BufferManager::GetBufferManager(context)) {}

    size_t CacheEvictions() const { return cache.Evictions(); }
    size_t CacheHits() const { return total_cache_hits; }
    StoredRecord PrepareInputViews(const Value &id, uint64_t block,
                const vector<std::optional<std::string_view>> &values, const vector<string> &kinds) {
        if (values.size()!=kinds.size()) throw InternalException("text_dedupe_clusters: inconsistent source type plan");
        if (!id.IsNull() && id.type().id()==LogicalTypeId::VARCHAR && StringValue::Get(id).size()>1048576)
            throw InvalidInputException("text_dedupe_clusters: VARCHAR id exceeds maximum 1048576 bytes");
        const auto started=std::chrono::steady_clock::now();
        TextInterruptScope scope(&context);
        size_t staging=values.size()*128*1024;
        if (!id.IsNull() && id.type().id()==LogicalTypeId::VARCHAR) staging+=4*StringValue::Get(id).size();
        for (const auto &value : values) {
            // Guarded cells retain only a digest; never size workspace from
            // their potentially unbounded raw payload.
            if (value) staging+=16*std::min<size_t>(value->size(),65536);
        }
        ScopedWorkspace workspace(BufferManager::GetBufferManager(context),staging);
        StoredRecord record;
        record.id=id; record.block=block;
        for (idx_t i=0;i<values.size();++i) {
            TextInterruptScope::Check();
            record.fields.push_back(formulas.PrepareView(values[i],kinds[i],region));
        }
        preparation_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
        return record;
    }
    StoredRecord PrepareInput(const Value &id,uint64_t block,
            const vector<std::optional<std::string>> &values,const vector<string> &kinds) {
        vector<std::optional<std::string_view>> views;
        for (const auto &value : values) views.push_back(value ? std::optional<std::string_view>(*value) : std::nullopt);
        return PrepareInputViews(id,block,views,kinds);
    }
    PreparedAppendResult Append(const Value &id,uint64_t block,
            const vector<std::optional<std::string>> &values,const vector<string> &kinds) {
        vector<StoredRecord> input;
        input.push_back(PrepareInput(id,block,values,kinds));
        auto output=AppendBatch(std::move(input));
        return std::move(output[0]);
    }
    vector<PreparedAppendResult> AppendBatch(vector<StoredRecord> input) {
        TextInterruptScope scope(&context);
        const auto started=std::chrono::steady_clock::now();
        size_t staging=0;
        for (const auto &record : input) staging+=8*PreparedRows::RowBytes(record)+record.fields.size()*16384;
        ScopedWorkspace workspace(BufferManager::GetBufferManager(context),staging);
        vector<PreparedAppendResult> output(input.size());
        struct Request { EmbeddingKey key; size_t row,field; bool truncated; };
        std::vector<Request> requests;
        for (size_t row=0;row<input.size();++row) {
        auto &record=input[row];
        auto &retrieval=output[row];
        static_cast<text_match::RecordRetrievalInput &>(retrieval)=text_match::PrepareRecordRetrieval(record.fields);
        for (idx_t i=0;i<record.fields.size();++i) {
            const auto &field=record.fields[i];
            if (field.status=="ok" && !field.normalized.empty() &&
                (field.kind=="email" || field.kind=="vat" || field.kind=="iban" || field.kind=="identifier"))
                retrieval.strict_keys.emplace_back(i,field.normalized);
        }
        record.embeddings.resize(record.fields.size());
        const auto retrieval_slot=record.fields.size();
        auto request = [&](const std::string &text,const std::string &transform,size_t slot) {
            bool was_truncated=false;
            if (!injected) {
                if (!model) model=text_embed::LoadEmbedder(context,"granite-embedding-278m-multilingual");

            }
            requests.push_back({{injected ? "injected" : model->Spec().revision,"passage",transform,text,truncate,true},row,slot,was_truncated});
        };
        for (idx_t i=0;i<record.fields.size();++i) {
            const auto &field=record.fields[i];
            if (field.fuzzy && field.status=="ok") request(field.embedding_text,field.kind,i);
        }
        if (!retrieval.text.empty()) request(retrieval.text,"retrieval:joined-original",retrieval_slot);
        }
        std::map<EmbeddingKey,size_t> unique;
        std::vector<EmbeddingKey> missing;
        std::vector<std::vector<float>> vectors(requests.size());
        std::vector<bool> cache_hits(requests.size(),false);
        for (size_t i=0;i<requests.size();++i) {
            bool cached_truncated=false;
            if (cache.Find(requests[i].key,vectors[i],&cached_truncated)) { requests[i].truncated |= cached_truncated; cache_hits[i]=true; ++total_cache_hits; }
            else if (unique.emplace(requests[i].key,missing.size()).second) missing.push_back(requests[i].key);
        }
        std::vector<text_match::RecordEmbedding> results(missing.size());
        // Each job has one fixed-shape input. Never enable runtime coalescing or
        // consume scalar-match vectors produced with a different batch shape.
        if (!missing.empty()) {
        if (!pool) pool=std::make_unique<catalogue::WorkPool>(workers);
        AnofoxTrace(AnofoxLogLevel::Info,"text_dedupe: phase=embedding");
        results=catalogue::ParallelMap(missing.size(),workers,[&](size_t i) {
            TextInterruptScope worker_scope(&context);
            TextInterruptScope::Check();
            if (injected) return injected(missing[i].text);
            std::vector<bool> flags;
            auto value=model->Embed({missing[i].text},text_embed::Kind::Passage,true,truncate,false,&flags);
            if (!value[0] && !(flags[0] && !truncate)) throw InternalException("text_dedupe_clusters: missing singleton embedding");
            return text_match::RecordEmbedding {value[0] ? *value[0] : std::vector<float>{},flags[0]};
        },pool.get());
        }
        for (size_t i=0;i<missing.size();++i) cache.Insert(missing[i],results[i].vector,results[i].truncated);
        for (size_t i=0;i<requests.size();++i) {
            auto &request=requests[i];
            auto &record=input[request.row];
            const auto retrieval_slot=record.fields.size();
            bool was_truncated=request.truncated;
            if (!cache_hits[i]) {
                const auto &result=results.at(unique.at(request.key));
                vectors[i]=result.vector;
                was_truncated |= result.truncated;
            }
            if (request.field==retrieval_slot) {
                if (truncate || !was_truncated) record.retrieval=std::move(vectors[i]);
                else ++omitted_retrieval;
            } else record.embeddings[request.field]={std::move(vectors[i]),was_truncated};
        }
        for (size_t row=0;row<input.size();++row) {
            TextInterruptScope::Check();
            auto &record=input[row]; auto &retrieval=output[row];
        invalid_parts+=retrieval.invalid_parts; too_long_parts+=retrieval.too_long_parts;
        for (const auto &embedding : record.embeddings) truncated_fields+=embedding.truncated;
        retrieval.retrieval_available=!record.retrieval.empty();
        if (AnofoxTraceConfig::Get().ShouldLog(AnofoxLogLevel::Trace)) {
            // Hash the unrounded FP32 bytes in field order, then retrieval.
            // Length framing also distinguishes omitted vectors.
            std::string bytes;
            auto add=[&](const std::vector<float> &vector) {
                const uint64_t size=vector.size();
                bytes.append(reinterpret_cast<const char *>(&size),sizeof(size));
                if (!vector.empty()) bytes.append(reinterpret_cast<const char *>(vector.data()),vector.size()*sizeof(float));
            };
            for (const auto &embedding : record.embeddings) add(embedding.vector);
            add(record.retrieval);
            unsigned char hash[SHA256_DIGEST_LENGTH];
            SHA256(reinterpret_cast<const unsigned char *>(bytes.data()),bytes.size(),hash);
            const char *hex="0123456789abcdef";
            std::string digest;
            for (auto byte : hash) { digest+=hex[byte>>4]; digest+=hex[byte&15]; }
            AnofoxTrace(AnofoxLogLevel::Trace,"text_dedupe: prepared_vectors ordinal="+std::to_string(rows.Count())+" sha256="+digest);
        }
        rows.Append(record);
        row_counters.Append({0,retrieval.invalid_parts,retrieval.too_long_parts});
        }
        if (model) model->Runtime().ReleaseMappedPages();
        preparation_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
        return output;
    }
};
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
