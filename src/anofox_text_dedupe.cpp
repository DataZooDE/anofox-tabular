#include "anofox_text_dedupe_plan.hpp"
#include "anofox_text_dedupe_execution.hpp"
#include "anofox_text_dedupe_storage.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include <chrono>
#include "anofox_duckdb_vectors.hpp"
#include "duckdb/execution/execution_context.hpp"

namespace duckdb {
namespace anofox {
namespace dedupe {
namespace {
string Lit(const string &s) { return "'"+EscapeSqlStringLiteral(s)+"'"; }
struct ScoreBind : TableFunctionData {
    LogicalType id_type;
    vector<LogicalType> types;
    vector<text_match::RecordFieldPlan> fields;
    double threshold;
    bool pairs,truncate;
};
LogicalType EvidenceType() {
    return LogicalType::LIST(LogicalType::STRUCT({{"column_name",LogicalTypeId::VARCHAR},
        {"right_column",LogicalTypeId::VARCHAR},{"score",LogicalTypeId::DOUBLE},{"status",LogicalTypeId::VARCHAR},
        {"components",LogicalType::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::DOUBLE)},
        {"evidence",LogicalType::LIST(LogicalTypeId::VARCHAR)},{"truncated_a",LogicalTypeId::BOOLEAN},
        {"truncated_b",LogicalTypeId::BOOLEAN}}));
}
unique_ptr<FunctionData> BindScore(ClientContext &,TableFunctionBindInput &input,
        vector<LogicalType> &types,duckdb_compat::BindNames &names) {
    const auto pair_type=LogicalType::STRUCT({{"a",LogicalTypeId::UBIGINT},{"b",LogicalTypeId::UBIGINT},{"sources",LogicalTypeId::BIGINT}});
    if (input.input_table_types.size()!=4 || input.input_table_types[1]!=LogicalTypeId::UBIGINT ||
        input.input_table_types[2]!=pair_type || input.input_table_types[3]!=LogicalTypeId::UBIGINT) throw BinderException("text_dedupe_clusters: invalid scoring input");
    auto bind=make_uniq<ScoreBind>();
    bind->id_type=input.input_table_types[0];
    bind->threshold=input.inputs[1].GetValue<double>();
    bind->pairs=input.inputs[2].GetValue<bool>(); bind->truncate=input.inputs[3].GetValue<bool>();
    const auto &columns=ListValue::GetChildren(input.inputs[4]);
    const auto &categorical=ListValue::GetChildren(input.inputs[5]);
    const auto &lost=ListValue::GetChildren(input.inputs[6]);
    if (columns.size()!=categorical.size() || columns.size()!=lost.size())
        throw BinderException("text_dedupe_clusters: inconsistent scoring plan");
    for (idx_t i=0;i<columns.size();++i)
        bind->fields.push_back({columns[i].GetValue<string>(),categorical[i].GetValue<bool>(),lost[i].GetValue<bool>()});
    auto add=[&](const char *name,const LogicalType &type) { names.emplace_back(name); types.push_back(type); };
    if (bind->pairs) {
        add("a",bind->id_type); add("b",bind->id_type);
        add("record_score",LogicalTypeId::DOUBLE); add("record_status",LogicalTypeId::VARCHAR);
        add("record_coverage",LogicalTypeId::DOUBLE);
        for (auto name : {"record_compared_columns","record_total_columns","record_missing_columns","record_invalid_columns",
                          "record_ambiguous_columns","record_unavailable_columns","record_too_long_columns","record_strict_conflicts"})
            add(name,LogicalTypeId::BIGINT);
        add("record_fields",EvidenceType());
        for (auto name : {"veto_reason","veto_orientation","score_orientation"}) add(name,LogicalTypeId::VARCHAR);
        add("candidate_sources",LogicalType::LIST(LogicalTypeId::VARCHAR)); add("is_edge",LogicalTypeId::BOOLEAN);
        add("threshold",LogicalTypeId::DOUBLE); add("score_method",LogicalTypeId::VARCHAR);
    } else {
        add("id",bind->id_type); add("cluster_id",bind->id_type); add("cluster_size",LogicalTypeId::BIGINT);
        add("best_match_id",bind->id_type); add("best_score",LogicalTypeId::DOUBLE);
        for (auto name : {"candidate_count","abstained_count","vetoed_count","below_threshold_count",
                          "strict_groups_skipped_count","retrieval_invalid_parts","retrieval_too_long_parts"}) add(name,LogicalTypeId::BIGINT);
        add("score_method",LogicalTypeId::VARCHAR); add("threshold",LogicalTypeId::DOUBLE);
    }
    bind->types=types;
    return std::move(bind);
}
struct ScoreState : GlobalTableFunctionState {
    struct BudgetReservation {
        BufferManager &manager;
        size_t bytes;
        BudgetReservation(BufferManager &manager, size_t bytes) : manager(manager), bytes(bytes) {
            manager.ReserveMemory(bytes);
        }
        BudgetReservation(const BudgetReservation &) = delete;
        BudgetReservation &operator=(const BudgetReservation &) = delete;
        ~BudgetReservation() { manager.FreeReservedMemory(bytes); }
    };
    struct WorkerState {
        unique_ptr<text_match::RecordFormulaEvaluator> evaluator;
        unique_ptr<PreparedRows::Reader> reader;
        idx_t left_ordinal = NumericLimits<idx_t>::Maximum();
        unique_ptr<StoredRecord> left;
    };
    std::shared_ptr<Preparation> preparation;
    unique_ptr<ManagedComponents> components;
    unique_ptr<ColumnDataCollection> results;
    DataChunk append;
    idx_t position = 0;
    bool summarized = false;
    bool workers_ready = false;
    size_t active_workers = 1;
    idx_t batch_limit = STANDARD_VECTOR_SIZE;
    unique_ptr<BudgetReservation> budget;
    unique_ptr<catalogue::WorkPool> pool;
    vector<WorkerState> workers;
    uint64_t candidates = 0, embedding = 0, strict = 0, abstained = 0, vetoed = 0, accepted = 0;
    double scoring_seconds = 0;
    void ReleaseScoringResources() {
        pool.reset();
        for (auto &worker : workers) {
            worker.left.reset();
            if (worker.reader) worker.reader->Clear();
        }
        workers.clear();
        budget.reset();
        workers_ready = false;
    }
    ~ScoreState() override { ReleaseScoringResources(); }
};
void InitScoringWorkers(ClientContext &context, const ScoreBind &bind, ScoreState &state) {
    if (state.workers_ready) return;
    auto &rows = state.preparation->rows;
    auto &manager = BufferManager::GetBufferManager(context);
    Value thread_setting;
    duckdb_compat::TryGetContextSetting(context, "threads", thread_setting);
    const auto requested_workers = std::min<size_t>(8, std::max<int64_t>(1, thread_setting.GetValue<int64_t>()));
    const size_t max_row = rows.MaxRowBytes();
    const size_t max_part = rows.MaxPartBytes();
    const size_t cache_slots = max_part > 1024 * 1024 ? 1 : std::min<size_t>(4, std::max<size_t>(1, rows.PartCount()));
    const size_t reader_cache = cache_slots * max_part;
    const size_t per_pair_output = bind.fields.size() * 4096 + 4096 +
        (bind.id_type.id() == LogicalTypeId::VARCHAR ? 2 * rows.MaxIdBytes() : 0);
    const size_t worker_base = 6 * max_row + bind.fields.size() * 4096 + reader_cache;
    const size_t per_worker_peak = worker_base + per_pair_output;
    constexpr size_t MAX_SCORING_BUDGET = 256ULL * 1024 * 1024;
    if (per_worker_peak > MAX_SCORING_BUDGET)
        throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
    const size_t desired = std::min<size_t>(MAX_SCORING_BUDGET,
        requested_workers * worker_base + std::min<size_t>(STANDARD_VECTOR_SIZE, 2048) * per_pair_output);
    const size_t soft_cap = std::max<size_t>(per_worker_peak, static_cast<size_t>(manager.GetMaxMemory() / 2));
    size_t budget_bytes = std::min(desired, soft_cap);
    for (;;) {
        if (budget_bytes < per_worker_peak)
            throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
        try {
            state.budget = make_uniq<ScoreState::BudgetReservation>(manager, budget_bytes);
            break;
        } catch (const OutOfMemoryException &) {
            if (budget_bytes == per_worker_peak)
                throw OutOfMemoryException("text_dedupe_clusters: insufficient memory for dedupe workspace");
            budget_bytes = std::max(per_worker_peak, budget_bytes / 2);
        }
    }
    state.active_workers = std::min<size_t>(requested_workers, std::max<size_t>(1, budget_bytes / per_worker_peak));
    state.batch_limit = std::max<idx_t>(state.active_workers,
        (budget_bytes - state.active_workers * worker_base) / per_pair_output);
    state.workers.reserve(state.active_workers);
    for (size_t w = 0; w < state.active_workers; ++w) {
        ScoreState::WorkerState worker;
        worker.evaluator = make_uniq<text_match::RecordFormulaEvaluator>(context);
        worker.evaluator->WarmUp();
        worker.reader = make_uniq<PreparedRows::Reader>(rows);
        state.workers.push_back(std::move(worker));
    }
    if (state.active_workers > 1)
        state.pool = make_uniq<catalogue::WorkPool>(state.active_workers);
    state.workers_ready = true;
    AnofoxTrace(AnofoxLogLevel::Debug, "text_dedupe: scoring_workers=" + std::to_string(state.active_workers) +
        " scoring_budget=" + std::to_string(budget_bytes) +
        " per_worker_peak=" + std::to_string(per_worker_peak) +
        " batch_limit=" + std::to_string(state.batch_limit));
}
unique_ptr<GlobalTableFunctionState> InitScore(ClientContext &context,TableFunctionInitInput &input) {
    const auto &bind=input.bind_data->Cast<ScoreBind>();
    auto state=make_uniq<ScoreState>();
    if (bind.pairs) {
        state->results=make_uniq<ColumnDataCollection>(context,bind.types);
        state->append.Initialize(context,bind.types);
    }
    return std::move(state);
}
OperatorResultType Score(ExecutionContext &execution,TableFunctionInput &data,DataChunk &input,DataChunk &output) {
    TextInterruptScope scope(&execution.client);
    const auto &bind=data.bind_data->Cast<ScoreBind>();
    auto &state=data.global_state->Cast<ScoreState>();
    const auto started=std::chrono::steady_clock::now();
    struct Scored {
        Value left_id,right_id;
        PairScore pair;
        text_match::PreparedRecordScore forward,reverse;
    };
    if (!state.preparation && input.size()) {
        state.preparation=GetPreparedExecution(execution.client,input.GetValue(1,0).GetValue<uint64_t>());
        state.components=make_uniq<ManagedComponents>(BufferManager::GetBufferManager(execution.client),
            state.preparation->rows.Count(),[] { TextInterruptScope::Check(); });
    }
    idx_t base=0;
    while (base<input.size()) {
      const auto step=state.workers_ready ? state.batch_limit : input.size()-base;
      const auto count=std::min<idx_t>(step,input.size()-base);
      bool has_candidates=false;
      for (idx_t j=0;j<count;++j) {
          if (!input.GetValue(2,base+j).IsNull()) { has_candidates=true; break; }
      }
      std::vector<Scored> scored;
      idx_t batch_count=count;
      if (has_candidates) {
          InitScoringWorkers(execution.client,bind,state);
          batch_count=std::min<idx_t>(state.batch_limit,input.size()-base);
          std::vector<size_t> keys;
          std::vector<Pair> jobs;
          keys.reserve(batch_count);
          jobs.reserve(batch_count);
          for (idx_t j=0;j<batch_count;++j) {
              auto value=input.GetValue(2,base+j);
              if (value.IsNull()) { keys.push_back(NumericLimits<size_t>::Maximum()); jobs.emplace_back(0,0); }
              else { const auto &p=StructValue::GetChildren(value); keys.push_back(p[0].GetValue<uint64_t>()); jobs.emplace_back(keys.back(),p[1].GetValue<uint64_t>()); }
          }
          scored=ScoreOrderedRunsWithWorker(keys,state.active_workers,[&](size_t worker_id,size_t begin,size_t end) {
              TextInterruptScope worker_scope(&execution.client);
              auto &worker=state.workers[worker_id];
              std::vector<Scored> results;
              results.reserve(end-begin);
              for (size_t j=begin;j<end;++j) {
                  TextInterruptScope::Check();
                  Scored result;
                  if (keys[j]==NumericLimits<size_t>::Maximum()) { results.push_back(std::move(result)); continue; }
                  if (worker.left_ordinal!=jobs[j].first) {
                      worker.left=make_uniq<StoredRecord>(worker.reader->GetForScoring(jobs[j].first));
                      worker.left_ordinal=jobs[j].first;
                  }
                  StoredRecord right=worker.reader->GetForScoring(jobs[j].second);
                  auto provider=[&](const text_match::PreparedRecordField &field) {
                      for (idx_t f=0;f<worker.left->fields.size();++f) {
                          if (&field==&worker.left->fields[f]) return worker.left->embeddings[f];
                          if (&field==&right.fields[f]) return right.embeddings[f];
                      }
                      throw InternalException("text_dedupe_clusters: field outside prepared pair");
                  };
                  result.left_id=worker.left->id; result.right_id=right.id;
                  result.pair=ScorePair(jobs[j].first,jobs[j].second,bind.threshold,[&](size_t x,size_t) {
                      auto &orientation=x==jobs[j].first ? result.forward : result.reverse;
                      orientation=worker.evaluator->ScoreRecord(x==jobs[j].first ? worker.left->fields : right.fields,
                          x==jobs[j].first ? right.fields : worker.left->fields,bind.fields,bind.truncate,provider);
                      return orientation.orientation;
                  });
                  results.push_back(std::move(result));
              }
              return results;
          },state.pool.get());
      }
      for (idx_t i=base;i<base+batch_count;++i) {
        TextInterruptScope::Check();
        if (!input.GetValue(3,i).IsNull()) {
            const auto ordinal=input.GetValue(3,i).GetValue<uint64_t>();
            const auto counters=state.preparation->row_counters.Get(ordinal);
            auto row=state.components->Get(ordinal);
            row.strict_groups_skipped=counters.strict_skipped;
            row.retrieval_invalid_parts=counters.invalid_parts;
            row.retrieval_too_long_parts=counters.too_long_parts;
            state.components->Set(ordinal,row);
            continue;
        }
        const auto pair_value=input.GetValue(2,i);
        if (pair_value.IsNull()) throw InternalException("text_dedupe_clusters: missing candidate");
        const auto &candidate=StructValue::GetChildren(pair_value);
        const auto a=candidate[0].GetValue<uint64_t>(), b=candidate[1].GetValue<uint64_t>();
        const auto sources_bits=candidate[2].GetValue<int64_t>();
        if (!state.candidates) AnofoxTrace(AnofoxLogLevel::Info,"text_dedupe: phase=scoring");
        auto &result=scored[i-base];
        auto &pair=result.pair;
        auto &forward=result.forward;
        auto &reverse=result.reverse;
        ++state.candidates;
        state.embedding+=bool(sources_bits&1); state.strict+=bool(sources_bits&2);
        const bool abstained=pair.chosen.status!="ok";
        const bool vetoed=!pair.veto_reason.empty();
        state.abstained+=abstained; state.vetoed+=!abstained && vetoed; state.accepted+=pair.is_edge;
        for (auto row : {a,b}) state.components->Observe(row,abstained,vetoed,!pair.is_edge);
        if (pair.is_edge) state.components->Accept(a,b,*pair.chosen.score);
        if (!bind.pairs) continue;
        auto &values=pair.score_orientation=="a_to_b" ? forward.values : reverse.values;
        state.append.Reset();
        idx_t col=0;
        auto put=[&](const Value &value) { state.append.SetValue(col++,0,value); };
        put(result.left_id); put(result.right_id);
        for (const auto &value : values) put(value);
        put(pair.veto_reason.empty() ? Value(LogicalTypeId::VARCHAR) : Value(pair.veto_reason));
        put(pair.veto_orientation.empty() ? Value(LogicalTypeId::VARCHAR) : Value(pair.veto_orientation));
        put(Value(pair.score_orientation));
        vector<Value> sources;
        const auto bits=sources_bits;
        if (bits&1) sources.emplace_back("embedding");
        if (bits&2) sources.emplace_back("strict");
        put(Value::LIST(LogicalTypeId::VARCHAR,sources)); put(Value::BOOLEAN(pair.is_edge));
        put(Value::DOUBLE(bind.threshold)); put(Value("typed_records"));
        duckdb_compat::SetChildCardinality(state.append,1);
        state.results->Append(state.append);
      }
      base+=batch_count;
    }
    state.scoring_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
    duckdb_compat::SetChildCardinality(output,0);
    return OperatorResultType::NEED_MORE_INPUT;
}
OperatorFinalizeResultType FinishScore(ExecutionContext &execution,TableFunctionInput &data,DataChunk &output) {
    TextInterruptScope scope(&execution.client);
    const auto &bind=data.bind_data->Cast<ScoreBind>();
    auto &state=data.global_state->Cast<ScoreState>();
    if (!state.preparation) return OperatorFinalizeResultType::FINISHED;
    TextInterruptScope::Check();
    if (!state.summarized) {
        state.ReleaseScoringResources();
        state.summarized=true;
        for (idx_t row=0;row<state.preparation->rows.Count();++row) {
            if (!(row%1024)) TextInterruptScope::Check();
            const auto component=state.components->Get(row);
            if (component.parent==row && component.size>50)
                AnofoxTrace(AnofoxLogLevel::Warn,"text_dedupe: chaining component cluster_id="+
                    state.preparation->rows.GetId(row).ToString()+" size="+std::to_string(component.size)+
                    " accepted_edges="+std::to_string(component.component_edges)+" threshold="+std::to_string(bind.threshold)+
                    "; connected endpoints may disagree");
        }
        AnofoxTrace(AnofoxLogLevel::Info,"text_dedupe: candidates="+std::to_string(state.candidates)+
            " embedding="+std::to_string(state.embedding)+" strict="+std::to_string(state.strict)+
            " abstained="+std::to_string(state.abstained)+" vetoed="+std::to_string(state.vetoed)+
            " accepted="+std::to_string(state.accepted)+" skipped_groups="+std::to_string(state.preparation->skipped_groups)+
            " skipped_memberships="+std::to_string(state.preparation->skipped_members)+" omitted_group_pairs="+std::to_string(state.preparation->omitted_pairs)+
            " scoring_seconds="+std::to_string(state.scoring_seconds)+
            " cache_hits="+std::to_string(state.preparation->CacheHits())+
            " cache_evictions="+std::to_string(state.preparation->CacheEvictions())+
            " preparation_seconds="+std::to_string(state.preparation->preparation_seconds)+
            " retrieval_seconds="+std::to_string(state.preparation->retrieval_seconds)+
            " strict_seconds="+std::to_string(state.preparation->strict_seconds)+
            " largest_block="+std::to_string(state.preparation->largest_block)+
            " retrieval_invalid_parts="+std::to_string(state.preparation->invalid_parts)+
            " retrieval_too_long_parts="+std::to_string(state.preparation->too_long_parts)+
            " truncated_fields="+std::to_string(state.preparation->truncated_fields)+
            " omitted_retrieval="+std::to_string(state.preparation->omitted_retrieval)+
            " identical_text_hub_groups="+std::to_string(state.preparation->hub_groups)+
            " identical_text_hub_members="+std::to_string(state.preparation->hub_members));
    }
    if (bind.pairs) {
        if (state.position>=state.results->ChunkCount()) return OperatorFinalizeResultType::FINISHED;
        state.results->FetchChunk(state.position++,output);
    } else {
        const auto end=std::min<idx_t>(state.preparation->rows.Count(),state.position+STANDARD_VECTOR_SIZE);
        if (end==state.position) return OperatorFinalizeResultType::FINISHED;
        idx_t emitted=0;
        for (;state.position<end;++state.position,++emitted) {
            TextInterruptScope::Check();
            const auto row=state.components->Get(state.position);
            const auto root=state.components->Root(state.position);
            const auto component=state.components->Get(root);
            idx_t col=0;
            auto put=[&](const Value &value) { output.SetValue(col++,emitted,value); };
            put(state.preparation->rows.GetId(state.position)); put(state.preparation->rows.GetId(root));
            put(Value::BIGINT(component.size));
            put(row.has_best ? state.preparation->rows.GetId(row.best_peer) : Value(bind.id_type));
            put(row.has_best ? Value::DOUBLE(row.best_score) : Value(LogicalTypeId::DOUBLE));
            for (auto value : {row.candidates,row.abstained,row.vetoed,row.below_threshold,row.strict_groups_skipped,
                               row.retrieval_invalid_parts,row.retrieval_too_long_parts}) put(Value::BIGINT(value));
            put(Value("typed_records")); put(Value::DOUBLE(bind.threshold));
        }
        duckdb_compat::SetChildCardinality(output,emitted);
    }
    return OperatorFinalizeResultType::HAVE_MORE_OUTPUT;
}
unique_ptr<TableRef> BindDedupe(ClientContext &context,TableFunctionBindInput &input) {
    auto plan=BindSQLPlan(context,input);
    string block_order,values="[",columns="[",categorical="[",lost="[";
    for (idx_t i=0;i<plan.block_columns.size();++i) {
        if (i) block_order+=",";
        block_order+="__dedupe_block_"+std::to_string(i)+" NULLS FIRST";
    }
    for (idx_t i=0;i<plan.fields.columns.size();++i) {
        if (i) { values+=","; columns+=","; categorical+=","; lost+=","; }
        values+="__anofox_left_"+std::to_string(i);
        columns+=Lit(plan.fields.columns[i]);
        categorical+=plan.fields.categorical[i] ? "true" : "false";
        lost+=plan.fields.lost_zeros[i] ? "true" : "false";
    }
    values+="]"; columns+="]"; categorical+="]"; lost+="]";
    const auto block=block_order.empty() ? "0::UBIGINT" : "(dense_rank() OVER(ORDER BY "+block_order+")-1)::UBIGINT";
    const auto order=block_order.empty() ? "__dedupe_id" : block_order+",__dedupe_id";
    const string typed_null="(SELECT id_template FROM __dedupe_prepared WHERE false LIMIT 1)";
    string sql=plan.source_cte+
        ", __dedupe_types AS MATERIALIZED ("+plan.fields.type_rows+")"+
        ", __dedupe_prepared AS MATERIALIZED (SELECT * FROM __anofox_text_dedupe_prepare((SELECT __dedupe_id_raw,"+
        block+",(row_number() OVER(ORDER BY "+order+")-1)::UBIGINT,"+values+",(SELECT list(kind ORDER BY __ord) FROM __dedupe_types) FROM __anofox_source WHERE __valid ORDER BY "+
        order+"),"+Lit(plan.fields.region)+","+(plan.truncate ? "true" : "false")+"))"+
        ", __dedupe_keys AS MATERIALIZED (SELECT handle,ordinal,block_ordinal,unnest(strict_keys) AS strict_key FROM __dedupe_prepared)"+
        ", __dedupe_groups AS MATERIALIZED (SELECT *,count(*) OVER(PARTITION BY block_ordinal,strict_key)::UBIGINT n,dense_rank() OVER(ORDER BY block_ordinal,strict_key)::UBIGINT group_id FROM __dedupe_keys)"+
        ", __dedupe_strict AS (SELECT *,2::BIGINT bits FROM __anofox_text_dedupe_strict((SELECT handle,group_id,block_ordinal,strict_key.column_ordinal::UBIGINT,n,ordinal FROM __dedupe_groups ORDER BY group_id,ordinal),"+
        std::to_string(plan.max_strict_group)+","+columns+"))"+
        ", __dedupe_hubs AS (SELECT block_ordinal,count(*)::UBIGINT hub_groups,sum(n)::UBIGINT hub_members FROM (SELECT block_ordinal,count(*) n FROM __dedupe_prepared WHERE retrieval_text IS NOT NULL GROUP BY block_ordinal,retrieval_text HAVING count(*)>"+
        std::to_string(plan.block_k)+") GROUP BY block_ordinal)"+
        ", __dedupe_blocks AS (SELECT handle,block_ordinal,min(ordinal)::UBIGINT AS block_start,count(*)::UBIGINT n FROM __dedupe_prepared GROUP BY handle,block_ordinal)"+
        ", __dedupe_candidates AS MATERIALIZED (SELECT handle,a,b,bit_or(bits) bits FROM (SELECT *,1::BIGINT bits FROM __anofox_text_dedupe_knn((SELECT handle,block_start,n,coalesce(hub_groups,0)::UBIGINT,coalesce(hub_members,0)::UBIGINT FROM __dedupe_blocks LEFT JOIN __dedupe_hubs USING(block_ordinal) ORDER BY block_ordinal),"+
        std::to_string(plan.block_k)+",retrieval := "+Lit(plan.retrieval)+") UNION ALL SELECT * FROM __dedupe_strict) GROUP BY handle,a,b)"+
        ", __dedupe_events AS (SELECT id_template,handle,NULL::STRUCT(a UBIGINT,b UBIGINT,sources BIGINT) candidate,ordinal row_ordinal FROM __dedupe_prepared UNION ALL SELECT "+typed_null+",handle,struct_pack(a:=a,b:=b,sources:=bits),NULL::UBIGINT FROM __dedupe_candidates)"+
        " SELECT * FROM __anofox_text_dedupe_score((SELECT * FROM __dedupe_events ORDER BY row_ordinal NULLS LAST,candidate.a,candidate.b),"+
        Value::DOUBLE(plan.threshold).ToSQLString()+","+(plan.pairs ? "true" : "false")+","+(plan.truncate ? "true" : "false")+","+
        columns+","+categorical+","+lost+")";
    return ParseSubquery(sql,context,"text_dedupe_clusters: failed to bind execution plan");
}
} // namespace
void RegisterDedupeFunctions(ExtensionLoader &loader) {
    RegisterDedupeInternalFunctions(loader);
    TableFunction score("__anofox_text_dedupe_score",{LogicalTypeId::TABLE,LogicalTypeId::DOUBLE,LogicalTypeId::BOOLEAN,
        LogicalTypeId::BOOLEAN,LogicalType::LIST(LogicalTypeId::VARCHAR),LogicalType::LIST(LogicalTypeId::BOOLEAN),
        LogicalType::LIST(LogicalTypeId::BOOLEAN)},nullptr,BindScore,InitScore);
    score.in_out_function=Score; score.in_out_function_final=FinishScore;
    score.order_preservation_type=OrderPreservationType::INSERTION_ORDER;
    loader.RegisterFunction(score);
    TableFunction fn("anofox_tab_text_dedupe_clusters",{LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR,LogicalType::LIST(LogicalTypeId::VARCHAR)},nullptr,nullptr);
    fn.bind_replace=BindDedupe;
    duckdb_compat::NameArguments(fn,{"table_name","id_column","columns"});
    for (auto name : {"use_decide","allow_remote","truncate"}) duckdb_compat::AddNamedParameter(fn,name,LogicalTypeId::BOOLEAN);
    for (auto name : {"region","decide_model","output","retrieval"}) duckdb_compat::AddNamedParameter(fn,name,LogicalTypeId::VARCHAR);
    for (auto name : {"sample_size","block_k","max_strict_group"}) duckdb_compat::AddNamedParameter(fn,name,LogicalTypeId::BIGINT);
    duckdb_compat::AddNamedParameter(fn,"threshold",LogicalTypeId::DOUBLE);
    duckdb_compat::AddNamedParameter(fn,"block_by",LogicalType::LIST(LogicalTypeId::VARCHAR));
    duckdb_compat::AddNamedParameter(fn,"kinds",LogicalType::MAP(LogicalTypeId::VARCHAR,LogicalTypeId::VARCHAR));
    FunctionDescription description;
    description.parameter_names={"table_name","id_column","columns"};
    description.description=
        "Deduplicates records in a table using validator-first semantic kind inference, typed record scoring, "
        "strict-key exact blocking, and tiered kNN retrieval (defaults: block_k = 20, threshold = 0.93, "
        "retrieval = 'auto'). Optional arguments are named-only; retrieval := 'auto' uses Exact AVX2 up to "
        "2,048 rows per block and tries local duckir -> vss -> Exact AVX2 above 2,048 rows on DuckDB 2.0+.";
    description.examples={
        "SELECT * FROM text_dedupe_clusters('suppliers', 'id', ['name', 'address', 'vat'])",
        "SELECT * FROM text_dedupe_clusters('suppliers', 'id', ['name', 'city'], block_by := ['country'], output := 'pairs')"
    };
    RegisterTableFunctionWithAlias(loader,fn,"text_dedupe_clusters",{std::move(description)});
}
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
