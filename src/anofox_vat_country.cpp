#include "anofox_vat.hpp"
#include "anofox_text_fold.hpp"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duckdb {

namespace {

// ----------------------------------------------------------------------------
// Syntax predicates
//
// One predicate per VAT number layout, for the national part without the country
// prefix. Each accepts exactly the strings that the regular expression in its
// comment matches as a whole. The character classes are ASCII only and do not
// depend on the locale.
// ----------------------------------------------------------------------------
constexpr bool IsDigit(char c) {
  return c >= '0' && c <= '9';
}

constexpr bool IsUpper(char c) {
  return c >= 'A' && c <= 'Z';
}

constexpr bool AllDigits(std::string_view s) {
  for (const char c : s) {
    if (!IsDigit(c)) {
      return false;
    }
  }
  return true;
}

// [0-9]{MIN,MAX}
template <size_t MIN, size_t MAX>
constexpr bool IsDigitRun(std::string_view s) {
  return s.size() >= MIN && s.size() <= MAX && AllDigits(s);
}

// U[0-9]{8}
constexpr bool IsSyntaxAT(std::string_view s) {
  return s.size() == 9 && s[0] == 'U' && AllDigits(s.substr(1));
}

// [0-1][0-9]{9}
constexpr bool IsSyntaxBE(std::string_view s) {
  return IsDigitRun<10, 10>(s) && s[0] <= '1';
}

// (?!12)[0-69][0-9]{7}[A-Z]
constexpr bool IsSyntaxCY(std::string_view s) {
  return s.size() == 9 && AllDigits(s.substr(0, 8)) && IsUpper(s[8]) && s[0] != '7' && s[0] != '8' &&
         !(s[0] == '1' && s[1] == '2');
}

// 10[0-9]{7}
constexpr bool IsSyntaxEE(std::string_view s) {
  return IsDigitRun<9, 9>(s) && s[0] == '1' && s[1] == '0';
}

// ([A-Z][0-9]{8}|[0-9]{8}[A-Z]|[A-Z][0-9]{7}[A-Z]): a letter at one end or both
constexpr bool IsSyntaxES(std::string_view s) {
  return s.size() == 9 && AllDigits(s.substr(1, 7)) && (IsUpper(s[0]) || IsDigit(s[0])) &&
         (IsUpper(s[8]) || IsDigit(s[8])) && (IsUpper(s[0]) || IsUpper(s[8]));
}

// [A-HJ-NP-Z0-9]: the letters I and O are not used
constexpr bool IsFrenchKeyChar(char c) {
  return IsDigit(c) || (IsUpper(c) && c != 'I' && c != 'O');
}

// [A-HJ-NP-Z0-9]{2}[0-9]{9}
constexpr bool IsSyntaxFR(std::string_view s) {
  return s.size() == 11 && IsFrenchKeyChar(s[0]) && IsFrenchKeyChar(s[1]) && AllDigits(s.substr(2));
}

// ([0-9]{9}|[0-9]{12}|(HA|GD)[0-9]{3}), for GB and XI
constexpr bool IsSyntaxGB(std::string_view s) {
  if (s.size() == 5) {
    return ((s[0] == 'H' && s[1] == 'A') || (s[0] == 'G' && s[1] == 'D')) && AllDigits(s.substr(2));
  }
  return IsDigitRun<9, 9>(s) || IsDigitRun<12, 12>(s);
}

// ([0-9][A-Z][0-9]{5}|[0-9]{7}[A-Z]?)[A-Z]
constexpr bool IsSyntaxIE(std::string_view s) {
  if (s.size() == 8) {
    return IsDigit(s[0]) && (IsDigit(s[1]) || IsUpper(s[1])) && AllDigits(s.substr(2, 5)) && IsUpper(s[7]);
  }
  return s.size() == 9 && AllDigits(s.substr(0, 7)) && IsUpper(s[7]) && IsUpper(s[8]);
}

// ([0-9]{7}1[0-9]|[0-9]{10}1[0-9]): the second-to-last digit is a 1
constexpr bool IsSyntaxLT(std::string_view s) {
  return (IsDigitRun<9, 9>(s) || IsDigitRun<12, 12>(s)) && s[s.size() - 2] == '1';
}

// [0-9]{9}B[0-9]{2}
constexpr bool IsSyntaxNL(std::string_view s) {
  return s.size() == 12 && AllDigits(s.substr(0, 9)) && s[9] == 'B' && AllDigits(s.substr(10));
}

// [1-9][0-9]{1,9}
constexpr bool IsSyntaxRO(std::string_view s) {
  return IsDigitRun<2, 10>(s) && s[0] != '0';
}

// [0-9]{10}01
constexpr bool IsSyntaxSE(std::string_view s) {
  return IsDigitRun<12, 12>(s) && s[10] == '0' && s[11] == '1';
}

}  // namespace

VATRegistry& VATRegistry::Instance() {
  static VATRegistry instance;
  return instance;
}

VATRegistry::VATRegistry() {
  InitializeCountries();
  // Greece: the VAT prefix EL maps to the ISO code GR and back. GB and XI
  // (Northern Ireland) are distinct VAT prefixes and are never mapped onto
  // each other, otherwise vat_format('GB...', 'iso') would yield 'XI...'.
  vat_to_iso_["EL"] = "GR";
  iso_to_vat_["GR"] = "EL";
}

void VATRegistry::InitializeCountries() {
  // 27 EU member states plus the United Kingdom under two prefixes:
  // GB (Great Britain) and XI (Northern Ireland, own prefix since 2021).
  // Format: country_code, country_name, syntax predicate (for the national part
  // without country prefix), is_eu_member, has_checksum
  //
  // has_checksum is only set for countries whose check-digit algorithm is
  // implemented (and verified with known examples) in anofox_vat_checksum.cpp.
  // All other countries are validated by syntax only.
  countries_["AT"] = {"AT", "Austria", IsSyntaxAT, true, true};
  countries_["BE"] = {"BE", "Belgium", IsSyntaxBE, true, true};
  countries_["BG"] = {"BG", "Bulgaria", IsDigitRun<9, 10>, true, false};
  countries_["CY"] = {"CY", "Cyprus", IsSyntaxCY, true, false};
  countries_["CZ"] = {"CZ", "Czech Republic", IsDigitRun<8, 10>, true, false};
  countries_["DE"] = {"DE", "Germany", IsDigitRun<9, 9>, true, true};
  countries_["DK"] = {"DK", "Denmark", IsDigitRun<8, 8>, true, true};
  countries_["EE"] = {"EE", "Estonia", IsSyntaxEE, true, false};
  countries_["ES"] = {"ES", "Spain", IsSyntaxES, true, true};
  countries_["FI"] = {"FI", "Finland", IsDigitRun<8, 8>, true, true};
  countries_["FR"] = {"FR", "France", IsSyntaxFR, true, true};
  countries_["GB"] = {"GB", "United Kingdom", IsSyntaxGB, false, false};
  countries_["XI"] = {"XI", "United Kingdom", IsSyntaxGB, false, false};
  countries_["GR"] = {"GR", "Greece", IsDigitRun<9, 9>, true, true};
  countries_["HR"] = {"HR", "Croatia", IsDigitRun<11, 11>, true, false};
  countries_["HU"] = {"HU", "Hungary", IsDigitRun<8, 8>, true, false};
  countries_["IE"] = {"IE", "Ireland", IsSyntaxIE, true, true};
  countries_["IT"] = {"IT", "Italy", IsDigitRun<11, 11>, true, true};
  countries_["LT"] = {"LT", "Lithuania", IsSyntaxLT, true, false};
  countries_["LU"] = {"LU", "Luxembourg", IsDigitRun<8, 8>, true, true};
  countries_["LV"] = {"LV", "Latvia", IsDigitRun<11, 11>, true, false};
  countries_["MT"] = {"MT", "Malta", IsDigitRun<8, 8>, true, false};
  countries_["NL"] = {"NL", "Netherlands", IsSyntaxNL, true, true};
  countries_["PL"] = {"PL", "Poland", IsDigitRun<10, 10>, true, true};
  countries_["PT"] = {"PT", "Portugal", IsDigitRun<9, 9>, true, true};
  countries_["RO"] = {"RO", "Romania", IsSyntaxRO, true, false};
  countries_["SE"] = {"SE", "Sweden", IsSyntaxSE, true, true};
  countries_["SI"] = {"SI", "Slovenia", IsDigitRun<8, 8>, true, true};
  countries_["SK"] = {"SK", "Slovakia", IsDigitRun<10, 10>, true, false};
}

bool VATRegistry::IsValidCountry(std::string_view code) const {
  return countries_.find(NormalizeCountryCode(code)) != countries_.end();
}

bool VATRegistry::IsEUMember(std::string_view code) const {
  auto it = countries_.find(NormalizeCountryCode(code));
  if (it == countries_.end()) {
    return false;
  }
  return it->second.is_eu_member;
}

std::string VATRegistry::GetCountryName(std::string_view code) const {
  auto it = countries_.find(NormalizeCountryCode(code));
  if (it == countries_.end()) {
    return "";
  }
  return it->second.country_name;
}

bool VATRegistry::IsValidSyntax(const std::string& country,
                                const std::string& digits) const {
  auto it = countries_.find(country);
  if (it == countries_.end()) {
    return false;
  }
  return it->second.is_valid_syntax(digits);
}

std::string VATRegistry::NormalizeVAT(std::string_view input) const {
  std::string result;
  result.reserve(input.size());
  // Convert to uppercase and remove spaces, punctuation
  auto append_normalized = [&result](std::string_view text) {
    for (const char c : text) {
      if (IsDigit(c) || IsUpper(c)) {
        result += c;
      } else if (c >= 'a' && c <= 'z') {
        result += static_cast<char>(c - 'a' + 'A');
      }
    }
  };
  const bool is_ascii =
      std::all_of(input.begin(), input.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
  if (is_ascii) {
    append_normalized(input);
  } else {
    // Full-width letters and digits (East Asian input methods) become ASCII first,
    // otherwise they would be deleted as non-ASCII bytes
    append_normalized(anofox::FoldFullWidthForms(input));
  }
  return result;
}

std::string VATRegistry::NormalizeCountryCode(std::string_view code) const {
  return ConvertVATToISO(NormalizeVAT(code));
}

std::optional<std::pair<std::string, std::string>> VATRegistry::SplitVAT(
    std::string_view input) const {
  if (input.length() < 2) {
    return std::nullopt;
  }
  return SplitNormalizedVAT(NormalizeVAT(input));
}

std::optional<std::pair<std::string, std::string>> VATRegistry::SplitNormalizedVAT(
    std::string_view normalized) const {
  if (normalized.length() < 2) {
    return std::nullopt;
  }
  auto iso_country = ConvertVATToISO(std::string(normalized.substr(0, 2)));
  if (countries_.find(iso_country) == countries_.end()) {
    return std::nullopt;
  }
  return std::make_pair(std::move(iso_country), std::string(normalized.substr(2)));
}

std::string VATRegistry::ConvertVATToISO(
    const std::string& vat_country) const {
  auto it = vat_to_iso_.find(vat_country);
  if (it != vat_to_iso_.end()) {
    return it->second;
  }
  return vat_country;
}

std::string VATRegistry::ConvertISOToVAT(
    const std::string& iso_country) const {
  auto it = iso_to_vat_.find(iso_country);
  if (it != iso_to_vat_.end()) {
    return it->second;
  }
  return iso_country;
}

}  // namespace duckdb
