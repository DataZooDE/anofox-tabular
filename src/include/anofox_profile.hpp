#pragma once

#include "duckdb.hpp"

namespace duckdb {
namespace anofox {

// Shared guarded semantic-model selection for profiling and record matching.
string ResolveSemanticModelForCaller(ClientContext &context,const Value &requested,bool allow_remote,const string &caller);
string GuardedSemanticChoiceSQL(const string &value,const string &labels,const string &model,bool allow_remote,const string &caller);
void RegisterProfileFunctions(ExtensionLoader &loader);

} // namespace anofox
} // namespace duckdb
