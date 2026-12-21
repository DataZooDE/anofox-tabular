#pragma once
#include "anofox_text_record_formula.hpp"
#include "duckdb/common/types/column/column_data_collection.hpp"
#include "duckdb_compat.hpp"
#include <cstring>
#include <array>
#include "anofox_text_dedupe_storage.hpp"
#include "duckdb/storage/buffer_manager.hpp"
namespace duckdb {
namespace anofox {
namespace dedupe {
// Byte strings are stored as BLOB, so malformed UTF-8 keeps its row status
// without passing through DuckDB's validating VARCHAR Value constructor.
inline Value Bytes(const std::string &text) {
    return Value::BLOB(reinterpret_cast<const_data_ptr_t>(text.data()),text.size());
}
inline LogicalType PreparedFieldType() {
    return LogicalType::STRUCT({{"is_null",LogicalTypeId::BOOLEAN},{"fuzzy",LogicalTypeId::BOOLEAN},
        {"strings",LogicalType::LIST(LogicalTypeId::BLOB)},
        {"address",LogicalType::MAP(LogicalTypeId::VARCHAR,LogicalType::LIST(LogicalTypeId::VARCHAR))}});
}
inline LogicalType FieldEmbeddingMetaType() {
    return LogicalType::STRUCT({{"slot",LogicalTypeId::UBIGINT},
        {"dim",LogicalTypeId::UINTEGER},
        {"truncated",LogicalTypeId::BOOLEAN}});
}
struct FieldEmbeddingMeta {
    uint64_t slot = 0;
    uint32_t dim = 0;
    bool truncated = false;
};
inline Value EncodeFieldMeta(uint64_t slot, uint32_t dim, bool truncated) {
    return Value::STRUCT({{"slot",Value::UBIGINT(slot)},
        {"dim",Value::UINTEGER(dim)},
        {"truncated",Value::BOOLEAN(truncated)}});
}
inline FieldEmbeddingMeta DecodeFieldMeta(const Value &value) {
    const auto &parts = StructValue::GetChildren(value);
    return {parts[0].GetValue<uint64_t>(), parts[1].GetValue<uint32_t>(), parts[2].GetValue<bool>()};
}
inline Value EncodeField(const text_match::PreparedRecordField &field) {
    vector<Value> strings;
    for (const auto *value : {&field.original,&field.text,&field.normalized,&field.categorical_value,
                             &field.embedding_text,&field.kind,&field.input_status,&field.status,&field.equality_digest}) strings.push_back(Bytes(*value));
    vector<Value> keys,values;
    for (const auto &attribute : field.address) {
        keys.emplace_back(attribute.first);
        vector<Value> members;
        for (const auto &member : attribute.second) members.emplace_back(member);
        values.push_back(Value::LIST(LogicalTypeId::VARCHAR,members));
    }
    return Value::STRUCT({{"is_null",Value::BOOLEAN(field.is_null)},{"fuzzy",Value::BOOLEAN(field.fuzzy)},
        {"strings",Value::LIST(LogicalTypeId::BLOB,strings)},
        {"address",Value::MAP(LogicalTypeId::VARCHAR,LogicalType::LIST(LogicalTypeId::VARCHAR),keys,values)}});
}
inline text_match::PreparedRecordField DecodeField(const Value &value) {
    text_match::PreparedRecordField field;
    const auto &parts = StructValue::GetChildren(value);
    field.is_null = parts[0].GetValue<bool>(); field.fuzzy = parts[1].GetValue<bool>();
    const auto &strings = ListValue::GetChildren(parts[2]);
    size_t i = 0;
    for (auto *target : {&field.original,&field.text,&field.normalized,&field.categorical_value,
                         &field.embedding_text,&field.kind,&field.input_status,&field.status,&field.equality_digest}) *target = StringValue::Get(strings.at(i++));
    for (const auto &entry : MapValue::GetChildren(parts[3])) {
        const auto &pair = StructValue::GetChildren(entry);
        auto &members = field.address[pair[0].GetValue<string>()];
        for (const auto &member : ListValue::GetChildren(pair[1])) members.insert(member.GetValue<string>());
    }
    return field;
}
struct StoredRecord {
    Value id;
    uint64_t block;
    vector<text_match::PreparedRecordField> fields;
    vector<text_match::RecordEmbedding> embeddings;
    std::vector<float> retrieval;
};
class PreparedRows {
    ClientContext &context;
    struct Part {
        idx_t first, bytes = 0, maximum_row_bytes = 0;
        unique_ptr<ColumnDataCollection> rows;
    };
    BufferManager &manager;
    struct RetrievalIndex { uint64_t block,vector; uint32_t dimension; };
    ManagedAppendArray<RetrievalIndex> retrieval_index;
    ManagedAppendArray<std::array<float,768>> retrieval_vectors;
    mutable ManagedAppendArray<std::array<float,768>> field_vectors;
    vector<LogicalType> types;
    vector<Part> parts;
    idx_t count = 0, metadata_bytes = 0, decoded_parts = 0;
    idx_t max_row_bytes = 0, max_part_bytes = 0, max_id_bytes = 0;
    struct CachedPart {
        idx_t index=NumericLimits<idx_t>::Maximum(), stamp=0;
        unique_ptr<ScopedWorkspace> reservation;
        DataChunk chunk;
    };
    std::array<CachedPart,4> decoded_cache;
    std::array<CachedPart,3> id_cache;
    idx_t cache_clock=0;
    DataChunk append;
    DataChunk *fetched=nullptr;
    idx_t fetched_id_index=NumericLimits<idx_t>::Maximum();
    idx_t fetched_index = NumericLimits<idx_t>::Maximum();
public:
    PreparedRows(ClientContext &context, const LogicalType &id_type)
        : context(context), manager(BufferManager::GetBufferManager(context)),
          retrieval_index(manager),retrieval_vectors(manager),field_vectors(manager),
          types {id_type,LogicalTypeId::UBIGINT,LogicalType::LIST(PreparedFieldType()),
                 LogicalType::LIST(FieldEmbeddingMetaType())} {
        append.Initialize(context,types);
    }
    ~PreparedRows() { manager.FreeReservedMemory(metadata_bytes); }
    idx_t Count() const { return count; }
    idx_t DecodedParts() const { return decoded_parts; }
    idx_t PartCount() const { return parts.size(); }
    idx_t MaxRowBytes() const { return max_row_bytes; }
    idx_t MaxPartBytes() const { return max_part_bytes; }
    idx_t MaxIdBytes() const { return max_id_bytes; }
    static idx_t RowBytes(const StoredRecord &record) {
        idx_t bytes = 4096 + record.retrieval.size()*sizeof(float);
        if (!record.id.IsNull() && record.id.type().id()==LogicalTypeId::VARCHAR) bytes+=StringValue::Get(record.id).size();
        for (const auto &field : record.fields) {
            bytes += 1024;
            for (const auto *value : {&field.original,&field.text,&field.normalized,&field.categorical_value,
                 &field.embedding_text,&field.kind,&field.input_status,&field.status,&field.equality_digest}) bytes += value->size();
            for (const auto &attribute : field.address) {
                bytes += attribute.first.size()+128;
                for (const auto &member : attribute.second) bytes += member.size()+64;
            }
        }
        for (const auto &embedding : record.embeddings) bytes += embedding.vector.size()*sizeof(float)+64;
        return bytes;
    }
    std::vector<float> GetFieldVector(uint64_t slot, uint32_t dim) const {
        if (!dim) return {};
        if (dim > 768) throw InternalException("text_dedupe_clusters: invalid embedding dimension");
        const auto vector = field_vectors.Get(slot);
        return {vector.begin(), vector.begin() + dim};
    }
    void Append(const StoredRecord &record) {
        if (record.fields.size()!=record.embeddings.size()) throw InternalException("text_dedupe_clusters: inconsistent prepared row");
        fetched_id_index=NumericLimits<idx_t>::Maximum();
        for (auto &entry : decoded_cache) { entry.chunk.Destroy(); entry.reservation.reset(); entry.index=NumericLimits<idx_t>::Maximum(); }
        for (auto &entry : id_cache) { entry.chunk.Destroy(); entry.reservation.reset(); entry.index=NumericLimits<idx_t>::Maximum(); }
        fetched=nullptr; fetched_index = NumericLimits<idx_t>::Maximum();
        const auto bytes = RowBytes(record);
        if (bytes > 256ULL*1024*1024)
            throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
        // Each collection contains at most one bounded DuckDB chunk. A wide
        // row occupies its own part, rather than pinning 2048 wide rows at once.
        if (parts.empty() || parts.back().bytes+bytes > 1024*1024 || parts.back().rows->Count()==STANDARD_VECTOR_SIZE) {
            constexpr idx_t allowance = 65536; // index, collection and allocator metadata
            manager.ReserveMemory(allowance);
            metadata_bytes += allowance;
            Part part;
            part.first = count;
            part.rows = make_uniq<ColumnDataCollection>(context,types);
            parts.push_back(std::move(part));
        }
        append.Reset();
        append.SetValue(0,0,record.id); append.SetValue(1,0,Value::UBIGINT(record.block));
        vector<Value> fields,meta;
        fields.reserve(record.fields.size());
        meta.reserve(record.embeddings.size());
        for (const auto &field : record.fields) fields.push_back(EncodeField(field));
        for (const auto &embedding : record.embeddings) {
            if (embedding.vector.size() > 768)
                throw InternalException("text_dedupe_clusters: invalid embedding dimension");
            if (embedding.vector.empty()) {
                meta.push_back(EncodeFieldMeta(0,0,embedding.truncated));
            } else {
                const uint64_t slot = field_vectors.Size();
                std::array<float,768> vector {};
                std::copy(embedding.vector.begin(),embedding.vector.end(),vector.begin());
                field_vectors.Append(vector);
                meta.push_back(EncodeFieldMeta(slot,static_cast<uint32_t>(embedding.vector.size()),embedding.truncated));
            }
        }
        append.SetValue(2,0,Value::LIST(PreparedFieldType(),fields));
        append.SetValue(3,0,Value::LIST(FieldEmbeddingMetaType(),meta));
        duckdb_compat::SetChildCardinality(append,1);
        RetrievalIndex index {record.block,retrieval_vectors.Size(),static_cast<uint32_t>(record.retrieval.size())};
        if (record.retrieval.size()>768) throw InternalException("text_dedupe_clusters: invalid retrieval dimension");
        if (!record.retrieval.empty()) {
            std::array<float,768> vector {};
            std::copy(record.retrieval.begin(),record.retrieval.end(),vector.begin());
            retrieval_vectors.Append(vector);
        }
        retrieval_index.Append(index);
        parts.back().rows->Append(append);
        parts.back().bytes += bytes;
        parts.back().maximum_row_bytes=std::max(parts.back().maximum_row_bytes,bytes);
        max_row_bytes=std::max(max_row_bytes,bytes);
        max_part_bytes=std::max(max_part_bytes,parts.back().bytes);
        if (!record.id.IsNull() && record.id.type().id()==LogicalTypeId::VARCHAR)
            max_id_bytes=std::max<idx_t>(max_id_bytes,StringValue::Get(record.id).size());
        ++count;
        fetched_index = NumericLimits<idx_t>::Maximum();
    }
    idx_t StagingBytes(idx_t ordinal) const {
        if (ordinal>=Count()) throw OutOfRangeException("text_dedupe_clusters: prepared ordinal out of range");
        auto found=std::upper_bound(parts.begin(),parts.end(),ordinal,
            [](idx_t value,const Part &part) { return value<part.first; });
        return (found-1)->maximum_row_bytes;
    }
    idx_t Fetch(idx_t ordinal) {
        if (ordinal>=Count()) throw OutOfRangeException("text_dedupe_clusters: prepared ordinal out of range");
        auto found = std::upper_bound(parts.begin(),parts.end(),ordinal,
            [](idx_t value,const Part &part) { return value < part.first; });
        const auto chunk = idx_t(std::distance(parts.begin(),found)-1);
        const auto row = ordinal-parts[chunk].first;
        CachedPart *entry=nullptr;
        for (auto &cached : decoded_cache) if (cached.index==chunk) entry=&cached;
        if (!entry) {
            // Wide rows occupy a whole part. Retain only one such part so the
            // copied data and its reservation do not multiply under pressure.
            if (parts[chunk].bytes>1024*1024) for (auto &cached : decoded_cache) {
                cached.chunk.Destroy(); cached.reservation.reset();
                cached.index=NumericLimits<idx_t>::Maximum(); cached.stamp=0;
            }
            entry=&*std::min_element(decoded_cache.begin(),decoded_cache.end(),[](const CachedPart &a,const CachedPart &b) { return a.stamp<b.stamp; });
            entry->chunk.Destroy(); entry->reservation.reset(); entry->index=NumericLimits<idx_t>::Maximum();
            entry->reservation=make_uniq<ScopedWorkspace>(manager,parts[chunk].bytes);
            ColumnDataScanState scan;
            parts[chunk].rows->InitializeScan(scan,ColumnDataScanProperties::DISALLOW_ZERO_COPY);
            parts[chunk].rows->InitializeScanChunk(scan,entry->chunk);
            parts[chunk].rows->Scan(scan,entry->chunk);
            ++decoded_parts; entry->index=chunk;
        }
        entry->stamp=++cache_clock; fetched=&entry->chunk;
        return row;
    }
    uint64_t GetBlock(idx_t ordinal) { return retrieval_index.Get(ordinal).block; }
    std::vector<float> GetRetrieval(idx_t ordinal) {
        const auto index=retrieval_index.Get(ordinal);
        if (!index.dimension) return {};
        const auto vector=retrieval_vectors.Get(index.vector);
        return {vector.begin(),vector.begin()+index.dimension};
    }
    Value GetId(idx_t ordinal) {
        if (ordinal>=Count()) throw OutOfRangeException("text_dedupe_clusters: prepared ordinal out of range");
        auto found=std::upper_bound(parts.begin(),parts.end(),ordinal,
            [](idx_t value,const Part &part) { return value<part.first; });
        const auto index=idx_t(std::distance(parts.begin(),found)-1);
        CachedPart *entry=nullptr;
        for (auto &cached : id_cache) if (cached.index==index) entry=&cached;
        if (!entry) {
            entry=&*std::min_element(id_cache.begin(),id_cache.end(),[](const CachedPart &a,const CachedPart &b) { return a.stamp<b.stamp; });
            entry->chunk.Destroy(); entry->reservation.reset(); entry->index=NumericLimits<idx_t>::Maximum();
            // A whole-part allowance conservatively covers the projected IDs.
            entry->reservation=make_uniq<ScopedWorkspace>(manager,parts[index].bytes);
            ColumnDataScanState scan;
            parts[index].rows->InitializeScan(scan,vector<column_t>{0},ColumnDataScanProperties::DISALLOW_ZERO_COPY);
            parts[index].rows->InitializeScanChunk(scan,entry->chunk);
            parts[index].rows->Scan(scan,entry->chunk);
            entry->index=index;
        }
        entry->stamp=++cache_clock;
        return entry->chunk.GetValue(0,ordinal-parts[index].first);
    }

    static StoredRecord DecodeRowChunk(DataChunk &chunk, idx_t row, const PreparedRows &rows) {
        StoredRecord result;
        result.id=chunk.GetValue(0,row); result.block=chunk.GetValue(1,row).GetValue<uint64_t>();
        const auto fields=chunk.GetValue(2,row), meta_list=chunk.GetValue(3,row);
        const auto &field_children=ListValue::GetChildren(fields);
        result.fields.reserve(field_children.size());
        for (const auto &field : field_children) result.fields.push_back(DecodeField(field));
        const auto &meta_children=ListValue::GetChildren(meta_list);
        result.embeddings.reserve(meta_children.size());
        for (const auto &meta_val : meta_children) {
            const auto meta = DecodeFieldMeta(meta_val);
            result.embeddings.push_back({rows.GetFieldVector(meta.slot, meta.dim), meta.truncated});
        }
        return result;
    }

    // Per-worker lock-free reader with a private LRU part cache.
    // Callers account for the cached part bytes in their single scoring budget.
    class Reader {
        const PreparedRows &owner;
        struct PrivatePart {
            idx_t index = NumericLimits<idx_t>::Maximum(), stamp = 0;
            DataChunk chunk;
        };
        std::array<PrivatePart,4> cache;
        idx_t clock = 0;
    public:
        explicit Reader(const PreparedRows &owner) : owner(owner) {}
        void Clear() {
            for (auto &entry : cache) {
                entry.chunk.Destroy();
                entry.index = NumericLimits<idx_t>::Maximum();
                entry.stamp = 0;
            }
        }
        StoredRecord GetForScoring(idx_t ordinal) {
            if (ordinal >= owner.count)
                throw OutOfRangeException("text_dedupe_clusters: prepared ordinal out of range");
            auto found = std::upper_bound(owner.parts.begin(), owner.parts.end(), ordinal,
                [](idx_t value, const Part &part) { return value < part.first; });
            const auto chunk_idx = idx_t(std::distance(owner.parts.begin(), found) - 1);
            const auto row = ordinal - owner.parts[chunk_idx].first;
            PrivatePart *entry = nullptr;
            for (auto &cached : cache) if (cached.index == chunk_idx) entry = &cached;
            if (!entry) {
                if (owner.parts[chunk_idx].bytes > 1024 * 1024) Clear();
                entry = &*std::min_element(cache.begin(), cache.end(),
                    [](const PrivatePart &a, const PrivatePart &b) { return a.stamp < b.stamp; });
                entry->chunk.Destroy();
                entry->index = NumericLimits<idx_t>::Maximum();
                ColumnDataScanState scan;
                owner.parts[chunk_idx].rows->InitializeScan(scan, ColumnDataScanProperties::DISALLOW_ZERO_COPY);
                owner.parts[chunk_idx].rows->InitializeScanChunk(scan, entry->chunk);
                owner.parts[chunk_idx].rows->Scan(scan, entry->chunk);
                entry->index = chunk_idx;
            }
            entry->stamp = ++clock;
            return DecodeRowChunk(entry->chunk, row, owner);
        }
    };

    StoredRecord Get(idx_t ordinal) {
        const auto row=Fetch(ordinal);
        StoredRecord result=DecodeRowChunk(*fetched,row,*this);
        result.retrieval=GetRetrieval(ordinal);
        return result;
    }
};
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
