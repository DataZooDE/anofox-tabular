#include <algorithm>
#include "anofox_text_match_material_v3.hpp"
#include <iostream>
// Both declarations let the red fixture compile before the namespace cleanup.
namespace duckdb {
namespace material_v3 {}
namespace anofox {
namespace text_match {
namespace material_v3 {}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
static int MaterialZFixtures() {
	int failures = 0;
	using namespace duckdb::material_v3;
	using namespace duckdb::anofox::text_match::material_v3;
	if (Codes("Ventil ÄABC123") != std::set<std::string> {}) {
		std::cerr << "codes 0\n";
		++failures;
	}
	if (Measures("ventil äabc123") != "ventil äabc123") {
		std::cerr << "measures 0\n";
		++failures;
	}
	if (Codes("Ventil ÄXYZ789") != std::set<std::string> {}) {
		std::cerr << "codes 1\n";
		++failures;
	}
	if (Measures("ventil äxyz789") != "ventil äxyz789") {
		std::cerr << "measures 1\n";
		++failures;
	}
	if (Codes("Ventil _ABC123") != std::set<std::string> {}) {
		std::cerr << "codes 2\n";
		++failures;
	}
	if (Measures("ventil _abc123") != "ventil _abc123") {
		std::cerr << "measures 2\n";
		++failures;
	}
	if (Codes("Ventil ABC123_") != std::set<std::string> {}) {
		std::cerr << "codes 3\n";
		++failures;
	}
	if (Measures("ventil abc123_") != "ventil abc123_") {
		std::cerr << "measures 3\n";
		++failures;
	}
	if (Codes("Ventil DRUCKMINDERER ÖLFREI") != std::set<std::string> {}) {
		std::cerr << "codes 4\n";
		++failures;
	}
	if (Measures("ventil druckminderer ölfrei") != "ventil druckminderer ölfrei") {
		std::cerr << "measures 4\n";
		++failures;
	}
	if (Codes("Ventil DRUCKMINDERER OELFREI") != std::set<std::string> {"oelfrei"}) {
		std::cerr << "codes 5\n";
		++failures;
	}
	if (Measures("ventil druckminderer oelfrei") != "ventil druckminderer oelfrei") {
		std::cerr << "measures 5\n";
		++failures;
	}
	if (Codes("Ventil QUERNP_V2 DN25") != std::set<std::string> {}) {
		std::cerr << "codes 6\n";
		++failures;
	}
	if (Measures("ventil quernp_v2 dn25") != "ventil quernp_v2 dn25") {
		std::cerr << "measures 6\n";
		++failures;
	}
	if (Codes("Ventil QUERNP-V2 DN25") != std::set<std::string> {"quernp-v2"}) {
		std::cerr << "codes 7\n";
		++failures;
	}
	if (Measures("ventil quernp-v2 dn25") != "ventil quernp-v2 dn25") {
		std::cerr << "measures 7\n";
		++failures;
	}
	if (Codes("Passstift Ø6m6") != std::set<std::string> {}) {
		std::cerr << "codes 8\n";
		++failures;
	}
	if (Measures("passstift ø6m6") != "passstift ø6m6") {
		std::cerr << "measures 8\n";
		++failures;
	}
	if (Codes("Passstift Ø6h7") != std::set<std::string> {}) {
		std::cerr << "codes 9\n";
		++failures;
	}
	if (Measures("passstift ø6h7") != "passstift ø6h7") {
		std::cerr << "measures 9\n";
		++failures;
	}
	if (Codes("Durchfluss STRÖMUNGSWÄCHTER DN25") != std::set<std::string> {}) {
		std::cerr << "codes 10\n";
		++failures;
	}
	if (Measures("durchfluss strömungswächter dn25") != "durchfluss strömungswächter dn25") {
		std::cerr << "measures 10\n";
		++failures;
	}
	if (Codes("Durchfluss STRÖMUNGSMESSER DN25") != std::set<std::string> {}) {
		std::cerr << "codes 11\n";
		++failures;
	}
	if (Measures("durchfluss strömungsmesser dn25") != "durchfluss strömungsmesser dn25") {
		std::cerr << "measures 11\n";
		++failures;
	}
	if (Codes("Silikonöl") != std::set<std::string> {}) {
		std::cerr << "codes 12\n";
		++failures;
	}
	if (Measures("silikonöl") != "silikonöl") {
		std::cerr << "measures 12\n";
		++failures;
	}
	if (Codes("äSilikon") != std::set<std::string> {}) {
		std::cerr << "codes 13\n";
		++failures;
	}
	if (Measures("äsilikon") != "äsilikon") {
		std::cerr << "measures 13\n";
		++failures;
	}
	if (Codes("20×50mm") != std::set<std::string> {}) {
		std::cerr << "codes 14\n";
		++failures;
	}
	if (Measures("20×50mm") != "20×50mm") {
		std::cerr << "measures 14\n";
		++failures;
	}
	if (Codes("M20×1,5") != std::set<std::string> {"m20"}) {
		std::cerr << "codes 15\n";
		++failures;
	}
	if (Measures("m20×1,5") != "m20×1,5") {
		std::cerr << "measures 15\n";
		++failures;
	}
	if (Codes("L 275 mm") != std::set<std::string> {}) {
		std::cerr << "codes 16\n";
		++failures;
	}
	if (Measures("l 275 mm") != "275mm") {
		std::cerr << "measures 16\n";
		++failures;
	}
	if (Codes("Ethylen Propylen Dien Kautschuk") != std::set<std::string> {}) {
		std::cerr << "codes 17\n";
		++failures;
	}
	if (Measures("ethylen propylen dien kautschuk") != "epdm") {
		std::cerr << "measures 17\n";
		++failures;
	}
	if (Codes("ÄABC123") != std::set<std::string> {}) {
		std::cerr << "codes 18\n";
		++failures;
	}
	if (Measures("äabc123") != "äabc123") {
		std::cerr << "measures 18\n";
		++failures;
	}
	if (Codes("QUERNP_V2") != std::set<std::string> {}) {
		std::cerr << "codes 19\n";
		++failures;
	}
	if (Measures("quernp_v2") != "quernp_v2") {
		std::cerr << "measures 19\n";
		++failures;
	}
	if (Codes("Ø6m6") != std::set<std::string> {}) {
		std::cerr << "codes 20\n";
		++failures;
	}
	if (Measures("ø6m6") != "ø6m6") {
		std::cerr << "measures 20\n";
		++failures;
	}
	if (Codes("STRÖMUNGSWÄCHTER") != std::set<std::string> {}) {
		std::cerr << "codes 21\n";
		++failures;
	}
	if (Measures("strömungswächter") != "strömungswächter") {
		std::cerr << "measures 21\n";
		++failures;
	}
	if (Codes("ÖLFREI") != std::set<std::string> {}) {
		std::cerr << "codes 22\n";
		++failures;
	}
	if (Measures("ölfrei") != "ölfrei") {
		std::cerr << "measures 22\n";
		++failures;
	}
	if (Codes("Ventil QX-12 DN25") != std::set<std::string> {"qx-12"}) {
		std::cerr << "codes 23\n";
		++failures;
	}
	if (Measures("ventil qx-12 dn25") != "ventil qx-12 dn25") {
		std::cerr << "measures 23\n";
		++failures;
	}
	if (Codes("Ventil QX12 DN25") != std::set<std::string> {"qx12"}) {
		std::cerr << "codes 24\n";
		++failures;
	}
	if (Measures("ventil qx12 dn25") != "ventil qx12 dn25") {
		std::cerr << "measures 24\n";
		++failures;
	}
	if (Codes("GLRD SILO 32mm PN40 Viton75") != std::set<std::string> {"viton75"}) {
		std::cerr << "codes 25\n";
		++failures;
	}
	if (Measures("glrd silo 32mm pn40 viton75") != "glrd silo 32mm pn40 viton75") {
		std::cerr << "measures 25\n";
		++failures;
	}
	if (Codes("GLRD SILO 32mm PN40 FKM75") != std::set<std::string> {"fkm75"}) {
		std::cerr << "codes 26\n";
		++failures;
	}
	if (Measures("glrd silo 32mm pn40 fkm75") != "glrd silo 32mm pn40 fkm75") {
		std::cerr << "measures 26\n";
		++failures;
	}
	if (Codes("VENTIL QUERNP L275mm") != std::set<std::string> {"quernp", "ventil"}) {
		std::cerr << "codes 27\n";
		++failures;
	}
	if (Measures("ventil quernp l275mm") != "ventil quernp 275mm") {
		std::cerr << "measures 27\n";
		++failures;
	}
	if (Codes("AB12/34") != std::set<std::string> {"ab12"}) {
		std::cerr << "codes 28\n";
		++failures;
	}
	if (Measures("ab12/34") != "ab12/34") {
		std::cerr << "measures 28\n";
		++failures;
	}
	if (Codes("AB12/56") != std::set<std::string> {"ab12"}) {
		std::cerr << "codes 29\n";
		++failures;
	}
	if (Measures("ab12/56") != "ab12/56") {
		std::cerr << "measures 29\n";
		++failures;
	}
	if (Codes("Ventil C100 H200") != std::set<std::string> {}) {
		std::cerr << "codes 30\n";
		++failures;
	}
	if (Measures("ventil c100 h200") != "ventil c100 h200") {
		std::cerr << "measures 30\n";
		++failures;
	}
	if (Codes("Motor 230V 75kW") != std::set<std::string> {"230v", "75kw"}) {
		std::cerr << "codes 31\n";
		++failures;
	}
	if (Measures("motor 230v 75kw") != "motor 230v 75kw") {
		std::cerr << "measures 31\n";
		++failures;
	}
	return failures;
}
#ifdef MATERIAL_Z_STANDALONE
int main() {
	return MaterialZFixtures() ? 1 : 0;
}
#else
#include "catch.hpp"
TEST_CASE("test/cpp/material_v3_python_parity", "[text-match-material]") {
	REQUIRE(MaterialZFixtures() == 0);
}
#endif
