"""Generate immutable C++ expectations from the unchanged Python reference."""
import json
from pathlib import Path
from material_v3_candidates import codes,normalize_material,normal
H=Path(__file__).resolve().parent
texts=['Ventil ÄABC123','Ventil ÄXYZ789','Ventil _ABC123','Ventil ABC123_', 'Ventil DRUCKMINDERER ÖLFREI','Ventil DRUCKMINDERER OELFREI','Ventil QUERNP_V2 DN25','Ventil QUERNP-V2 DN25','Passstift Ø6m6','Passstift Ø6h7','Durchfluss STRÖMUNGSWÄCHTER DN25','Durchfluss STRÖMUNGSMESSER DN25','Silikonöl','äSilikon','20×50mm','M20×1,5','L\u00a0275\u2003mm','Ethylen\u2003Propylen\u00a0Dien Kautschuk','ÄABC123','QUERNP_V2','Ø6m6','STRÖMUNGSWÄCHTER','ÖLFREI','Ventil QX-12 DN25','Ventil QX12 DN25','GLRD SILO 32mm PN40 Viton75','GLRD SILO 32mm PN40 FKM75','VENTIL QUERNP L275mm','AB12/34','AB12/56','Ventil C100 H200','Motor 230V 75kW']
rows=[dict(text=t,folded=normal(t),codes=sorted(codes(t,True)),measures=normalize_material(t,'both')) for t in texts]
(H/'material-z-fixtures.json').write_text(json.dumps(rows,ensure_ascii=False,indent=2)+'\n')
q=lambda x:json.dumps(x,ensure_ascii=False)
lines=['#include <algorithm>','#include "anofox_text_match_material_v3.hpp"','#include <iostream>', '// Both declarations let the red fixture compile before the namespace cleanup.', 'namespace duckdb { namespace material_v3 {} namespace anofox { namespace text_match { namespace material_v3 {} } } }', 'static int MaterialZFixtures() {','int failures=0;','using namespace duckdb::material_v3;', 'using namespace duckdb::anofox::text_match::material_v3;']
for i,r in enumerate(rows):
 lines.append('if (Codes('+q(r['text'])+') != std::set<std::string>{'+','.join(q(x) for x in r['codes'])+'}) { std::cerr << "codes '+str(i)+'\\n"; ++failures; }')
 lines.append('if (Measures('+q(r['folded'])+') != '+q(r['measures'])+') { std::cerr << "measures '+str(i)+'\\n"; ++failures; }')
lines+=['return failures;','}', '#ifdef MATERIAL_Z_STANDALONE', 'int main() { return MaterialZFixtures() ? 1 : 0; }', '#else', '#include "catch.hpp"', 'TEST_CASE("test/cpp/material_v3_python_parity", "[text-match-material]") { REQUIRE(MaterialZFixtures() == 0); }', '#endif']
(H.parents[2]/'test/cpp/test_text_match_material_z.cpp').write_text('\n'.join(lines)+'\n')
