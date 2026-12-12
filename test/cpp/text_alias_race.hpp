#pragma once
#include "anofox_text_settings.hpp"
#include <future>
#include <thread>

namespace text_alias_test {
struct Race {
    std::promise<void> started, finished;
    std::shared_future<void> secondDone = finished.get_future().share();
};
inline Race *&CurrentRace() { static Race *race = nullptr; return race; }
inline void SetCanonical(duckdb::ClientContext &context, duckdb::SetScope scope, duckdb::Value &value) {
    duckdb::anofox::SyncTextSetting(context, scope, value, "review_alias");
    CurrentRace()->started.set_value();
    // Force the old callback/write gap: B can finish before DuckDB writes A's
    // originating index. A statement-wide guard instead keeps B waiting here.
    CurrentRace()->secondDone.wait_for(std::chrono::milliseconds(100));
}
inline void SetAlias(duckdb::ClientContext &context, duckdb::SetScope scope, duckdb::Value &value) {
    duckdb::anofox::SyncTextSetting(context, scope, value, "review_canonical");
}
inline bool RunRace() {
    duckdb::DuckDB db(nullptr);
    duckdb::Connection a(db), b(db), reader(db);
    auto &config = duckdb::DBConfig::GetConfig(*a.context);
    duckdb::anofox::RegisterTextAliasPair(config, "review_canonical", "review_alias", "race fixture",
        duckdb::LogicalTypeId::BIGINT, duckdb::Value::BIGINT(0), SetCanonical, SetAlias);
    Race race;
    CurrentRace() = &race;
    bool firstOk = false, secondOk = false;
    std::thread first([&] { firstOk = !a.Query("SET GLOBAL review_canonical=17")->HasError(); });
    race.started.get_future().wait();
    std::thread second([&] {
        secondOk = !b.Query("SET GLOBAL review_alias=23")->HasError();
        race.finished.set_value();
    });
    first.join(); second.join(); CurrentRace() = nullptr;
    duckdb::Value canonical, alias;
    return firstOk && secondOk &&
        duckdb_compat::TryGetContextSetting(*reader.context, "review_canonical", canonical) &&
        duckdb_compat::TryGetContextSetting(*reader.context, "review_alias", alias) && canonical == alias;
}
}
