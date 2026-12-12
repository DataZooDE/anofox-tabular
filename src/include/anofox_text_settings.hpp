#pragma once

#include "duckdb.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/client_config.hpp"
#include "duckdb_compat.hpp"
#include "duckdb_compat/logging.hpp"
#include "anofox_trace.hpp"
#include "duckdb/main/client_context_state.hpp"
#include <condition_variable>

namespace duckdb {
namespace anofox {

inline void WarnDeprecatedTextSetting(ClientContext &context, const std::string &deprecated,
                                     const std::string &replacement) {
    const auto message = deprecated + " is deprecated; use " + replacement + " instead";
    AnofoxTrace(AnofoxLogLevel::Warn, "text: " + message);
    // warnings_as_errors may throw: warn before changing SQL settings so a
    // rejected legacy SET cannot leave either alias changed.
    DUCKDB_LOG_WARNING(context, message);
}

// DuckDB writes the originating index AFTER OnSet returns. Keep GLOBAL
// writers serialized until statement/query completion, covering both writes.
// This gate is not a thread-owned mutex: DuckDB may finish on another worker.
class TextAliasWriteState : public ClientContextState {
public:
    void Acquire() {
        std::unique_lock<std::mutex> lock(Mutex());
        Changed().wait(lock, [this] { return Owner() == nullptr || Owner() == this; });
        Owner() = this;
    }
    void QueryEnd(ClientContext &, optional_ptr<ErrorData>) override { Release(); }
    void StatementEnd(ClientContext &) { Release(); } // 2.0 multi-statement queries
    ~TextAliasWriteState() override { Release(); }
private:
    static std::mutex &Mutex() { static std::mutex mutex; return mutex; }
    static std::condition_variable &Changed() { static std::condition_variable cv; return cv; }
    static TextAliasWriteState *&Owner() { static TextAliasWriteState *owner = nullptr; return owner; }
    void Release() {
        std::lock_guard<std::mutex> lock(Mutex());
        if (Owner() == this) { Owner() = nullptr; Changed().notify_all(); }
    }
};
inline void GuardTextAliasWrite(ClientContext &context, SetScope scope) {
    if (scope == SetScope::GLOBAL)
        context.registered_state->GetOrCreate<TextAliasWriteState>("anofox.text.alias.write")->Acquire();
}

inline void SyncTextSetting(ClientContext &context, SetScope scope, const Value &value,
                            const std::string &other) {
    GuardTextAliasWrite(context, scope);
    auto &config = DBConfig::GetConfig(context);
    ExtensionOption option;
    if (!config.TryGetExtensionOption(duckdb_compat::IdentifierType(other), option)) {
        throw InternalException("Missing text setting alias: " + other);
    }
    const auto index = option.setting_index.GetIndex();
    if (scope == SetScope::GLOBAL) config.SetOption(index, value);
    else ClientConfig::GetConfig(context).user_settings.SetUserSetting(index, value);
}

namespace text_setting_compat {
// DuckDB 2.0 RESET clears a session setting rather than storing its default.
// SFINAE selects the info/RESET hook on v2.0.1. v1.5.6 has no info hook
// and passes its default value through the ordinary setter on RESET.
template <class BASE>
struct AliasInfo : BASE {
    set_option_callback_t callback;
    std::string other;
    AliasInfo(set_option_callback_t cb, std::string name) : callback(cb), other(std::move(name)) {}
    void OnSet(ClientContext &context, SetScope scope, Value &parameter, bool reset) const override {
        GuardTextAliasWrite(context, scope);
        if (!reset) {
            callback(context, scope, parameter);
            return;
        }
        auto &config = DBConfig::GetConfig(context);
        ExtensionOption option;
        if (!config.TryGetExtensionOption(duckdb_compat::IdentifierType(other), option))
            throw InternalException("Missing text setting alias: " + other);
        auto effective = parameter;
        if (scope != SetScope::GLOBAL) {
            config.user_settings.TryGetSetting(option.setting_index.GetIndex(), effective);
        }
        callback(context, scope, effective);
        if (scope != SetScope::GLOBAL) {
            ClientConfig::GetConfig(context).user_settings.ClearSetting(option.setting_index.GetIndex());
        }
    }
};

template <class OPTION = ExtensionOption, class CONFIG>
auto Add(CONFIG &config, const std::string &name, const std::string &other, const std::string &description,
         LogicalType type, const Value &value, set_option_callback_t callback, int)
    -> decltype(std::declval<OPTION>().info, void()) {
    OPTION option;
    option.description = description;
    option.type = std::move(type);
    option.default_value = value;
    option.default_scope = SetScope::SESSION;
    using Base = std::remove_reference_t<decltype(*option.info)>;
    option.info = make_shared_ptr<AliasInfo<Base>>(callback, other);
    config.AddExtensionOption(duckdb_compat::IdentifierType(name), std::move(option));
}

template <class CONFIG>
void Add(CONFIG &config, const std::string &name, const std::string &, const std::string &description,
         LogicalType type, const Value &value, set_option_callback_t callback, long) {
    config.AddExtensionOption(duckdb_compat::IdentifierType(name), description, std::move(type), value, callback);
}
} // namespace text_setting_compat

inline void RegisterTextAliasPair(DBConfig &config, const std::string &name, const std::string &alias,
                                   const std::string &description, LogicalType type, const Value &value,
                                   set_option_callback_t setter, set_option_callback_t aliasSetter) {
    text_setting_compat::Add(config, name, alias, description, type, value, setter, 0);
    text_setting_compat::Add(config, alias, name, description, type, value, aliasSetter, 0);
}

} // namespace anofox
} // namespace duckdb
