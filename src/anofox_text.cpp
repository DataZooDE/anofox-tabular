#include "anofox_text_runtime.hpp"
#include "anofox_ner.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_tabular_banner.hpp"
#include "duckdb/common/platform.hpp"
#include "duckdb.hpp"

namespace duckdb {
namespace anofox {
namespace {
struct TextModelBindData : TableFunctionData {
    const TextModelMetadata *model = nullptr;
    std::string base;
};
struct TextModelState : GlobalTableFunctionState { idx_t offset = 0; };

unique_ptr<GlobalTableFunctionState> TextModelInit(ClientContext &, TableFunctionInitInput &) {
    return make_uniq<TextModelState>();
}

unique_ptr<FunctionData> TextStatusBind(ClientContext &, TableFunctionBindInput &,
                                       vector<LogicalType> &types, duckdb_compat::BindNames &names) {
    names = {"model", "task", "status", "path", "size_mb", "languages", "backend", "active"};
    types = {LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR,
             LogicalTypeId::DOUBLE, LogicalType::LIST(LogicalTypeId::VARCHAR), LogicalTypeId::VARCHAR, LogicalTypeId::BOOLEAN};
    return make_uniq<TextModelBindData>();
}

unique_ptr<FunctionData> TextDownloadBind(ClientContext &context, TableFunctionBindInput &input,
                                         vector<LogicalType> &types, duckdb_compat::BindNames &names) {
    if (input.inputs[0].IsNull()) throw BinderException("text_download_model: model cannot be NULL");
    const auto name = StringValue::Get(input.inputs[0]);
    const auto *model = FindTextModel(name);
    if (!model) {
        throw BinderException("text_download_model: unknown model '" + name + "'. Available models: " + TextModelNames());
    }
    auto data = make_uniq<TextModelBindData>();
    data->model = model; // immutable registry also fixes the revision for this bind
    Value base;
    duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_model_base_url", base);
    data->base = StringValue::Get(base);
    if (data->base == TEXT_MODEL_BASE_URL) data->base = model->base_url;
    names = {"model", "task", "path", "size_mb", "status"};
    types = {LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR,
             LogicalTypeId::DOUBLE, LogicalTypeId::VARCHAR};
    return std::move(data);
}

double ModelSize(const TextModelMetadata &model) {
    uint64_t size = 0;
    for (const auto &file : model.files) size += file.size;
    return static_cast<double>(size) / (1024.0 * 1024.0);
}

std::string ModelPath(const TextModelMetadata &model) {
    const auto dir = TextModelDir(model);
    return dir.empty() ? "" : (dir / model.files.front().name).string();
}

std::string ModelStatus(const TextModelMetadata &model) {
    if (!TextRuntimeUnavailableReason().empty()) return "not_available";
    const auto directory = TextModelDir(model);
    if (directory.empty()) return "not_downloaded";
    for (const auto &file : model.files) {
        try {
            if (!std::filesystem::is_regular_file(directory / file.name) ||
                !VerifyArtifact((directory / file.name).string(), file).empty()) return "not_downloaded";
        } catch (const std::filesystem::filesystem_error &) {
            return "not_downloaded";
        }
    }
    return "ready";
}

void TextStatusFunction(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
    TextInterruptScope interrupt(&context);
    auto &offset = input.global_state->Cast<TextModelState>().offset;
    const auto &models = GetTextModels();
    const auto snapshot = NERModelManager::Instance().GetStatusSnapshot();
    idx_t row = 0;
    while (offset < models.size() && row < STANDARD_VECTOR_SIZE) {
        const auto &model = models[offset++];
        output.data[0].SetValue(row, Value(model.name));
        output.data[1].SetValue(row, Value(model.task));
        output.data[2].SetValue(row, Value(ModelStatus(model)));
        output.data[3].SetValue(row, Value(ModelPath(model)));
        output.data[4].SetValue(row, Value::DOUBLE(ModelSize(model)));
        vector<Value> languages;
        for (const auto &language : model.languages) languages.emplace_back(language);
        output.data[5].SetValue(row, Value::LIST(LogicalTypeId::VARCHAR, std::move(languages)));
        output.data[6].SetValue(row, Value("ggml"));
        Value selected;
        const auto setting = "anofox_tab_text_" + model.task + "_model";
        const bool active = model.task == "ner" ? model.name == snapshot.selected_model_name :
            (duckdb_compat::TryGetContextSetting(context, setting, selected) && !selected.IsNull() &&
             StringValue::Get(selected) == model.name);
        output.data[7].SetValue(row, Value::BOOLEAN(active));
        ++row;
    }
    duckdb_compat::SetChildCardinality(output, row);
}

void TextDownloadFunction(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
    auto &state = input.global_state->Cast<TextModelState>();
    if (state.offset) { duckdb_compat::SetChildCardinality(output, 0); return; }
    TextInterruptScope interrupt(&context);
    const auto &data = input.bind_data->Cast<TextModelBindData>();
    const auto &model = *data.model;
    const auto unavailable = TextRuntimeUnavailableReason();
    if (!unavailable.empty()) {
        throw InvalidInputException("text_download_model: not available on " + DuckDB::Platform() + ": " + unavailable);
    }
    try {
        const auto error = DownloadTextModel(model, TextModelDir(model), data.base);
        if (!error.empty()) throw InvalidInputException("text_download_model: " + error);
    } catch (const std::filesystem::filesystem_error &e) {
        throw InvalidInputException("text_download_model: " + std::string(e.what()));
    }
    if (model.task == "ner") NERModelManager::Instance().RequestReload("text_download_model provisioned assets");
    output.data[0].SetValue(0, Value(model.name));
    output.data[1].SetValue(0, Value(model.task));
    output.data[2].SetValue(0, Value(ModelPath(model)));
    output.data[3].SetValue(0, Value::DOUBLE(ModelSize(model)));
    output.data[4].SetValue(0, Value("ready"));
    duckdb_compat::SetChildCardinality(output, 1);
    state.offset = 1;
}
} // namespace

void RegisterTextFunctions(ExtensionLoader &loader) {
    FunctionDescription status;
    status.description = "List registered local text models, verified cache state and the active task selections; never downloads.";
    status.examples = {"SELECT * FROM text_model_status();"};
    RegisterTableFunctionWithAlias(loader,
        TableFunction("anofox_tab_text_model_status", {}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, TextStatusFunction),
                      TextStatusBind, TextModelInit), "text_model_status", {std::move(status)});
    FunctionDescription download;
    download.description = "Download and SHA-256 verify a registered model, including when automatic downloads are disabled.";
    download.parameter_names = {"model"};
    download.examples = {"SELECT * FROM text_download_model('bert-multi');"};
    RegisterTableFunctionWithAlias(loader,
        TableFunction("anofox_tab_text_download_model", {LogicalTypeId::VARCHAR},
                      DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, TextDownloadFunction), TextDownloadBind, TextModelInit),
        "text_download_model", {std::move(download)});
}
} // namespace anofox
} // namespace duckdb
