#pragma once
#include <string>
namespace duckdb { namespace anofox { namespace text_types {
// Exact normalized names only; never substring or value-derived header hints.
// Canonical kind headers plus the quantity and description names in the design.
inline std::string HeaderHint(const std::string &name) {
 if(name=="mtart" || name=="material_type" || name=="product_kind") return "kind";
 if(name=="quantity" || name=="number") return "number";
 if(name=="identifier") return "identifier";
 if(name=="person_name" || name=="company_name") return name;
 if(name=="description" || name=="material_text") return "material_text";
 return "";
}
}}}
