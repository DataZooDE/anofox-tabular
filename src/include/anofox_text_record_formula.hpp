#pragma once
#include "duckdb.hpp"
#include "anofox_text_match_material.hpp"
#include <functional>
#include <optional>
#include <string_view>


namespace duckdb {
namespace anofox {
namespace text_match {
struct Orientation {
    std::string status;
    std::optional<double> score;
    uint64_t strict_conflicts=0;
    bool kind_conflict=false;
};
struct PreparedRecordField {
    bool is_null = false, fuzzy = false;
    std::string equality_digest;
    std::string original, text, normalized, categorical_value, embedding_text, kind, input_status, status;
    Attributes address;
};
struct RecordEmbedding {
    std::vector<float> vector;
    bool truncated = false;
};
// Scoped to one caller context. Injection changes execution dependencies, never
// the SQL record aggregate or field formulas. Empty providers restore runtime defaults.
void SetRecordFormulaProviders(ClientContext &context,
    std::function<RecordEmbedding(const std::string &)> embedding,
    std::optional<bool> address_available = std::nullopt);
struct RecordRetrievalInput {
    std::string text;
    uint64_t invalid_parts = 0, too_long_parts = 0;
};
RecordRetrievalInput PrepareRecordRetrieval(const vector<PreparedRecordField> &fields);
// Provider owns scheduling, truncation policy, cache keys and memory accounting.
// Formulas receive vectors only; they never load a model or call the SQL scorer.
using RecordEmbeddingProvider = std::function<RecordEmbedding(const PreparedRecordField &)>;
struct RecordFieldPlan {
    std::string column;
    bool categorical = false, lost_zeros = false;
};
struct PreparedRecordScore {
    Orientation orientation;
    // Same order/types as records output, excluding record_pair_id.
    vector<Value> values;
};
class RecordFormulaEvaluator {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit RecordFormulaEvaluator(ClientContext &context);
    ~RecordFormulaEvaluator();
    void WarmUp();
    PreparedRecordField Prepare(const Value &value, const std::string &kind, const std::string &region);
    PreparedRecordField PrepareView(const std::optional<std::string_view> &value, const std::string &kind, const std::string &region);
    PreparedRecordField PrepareText(const std::optional<std::string> &value, const std::string &kind, const std::string &region);
    Value Score(const PreparedRecordField &a, const PreparedRecordField &b, bool truncate,
                const RecordEmbeddingProvider &provider);
    PreparedRecordScore ScoreRecord(const vector<PreparedRecordField> &a, const vector<PreparedRecordField> &b,
                                    const vector<RecordFieldPlan> &plan, bool truncate,
                                    const RecordEmbeddingProvider &provider,
                                    const std::function<Value(const PreparedRecordField &,const PreparedRecordField &)> &field_scorer = {});
};
} // namespace text_match
} // namespace anofox
} // namespace duckdb
