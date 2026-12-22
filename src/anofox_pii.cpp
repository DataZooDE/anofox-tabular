#include "anofox_pii.hpp"
#include "anofox_ner.hpp"
#include "anofox_pii_names.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_id_column.hpp"
#include "anofox_phonenumber.hpp"
#include "anofox_phonenumber_metadata.hpp"
#include "anofox_money_currency.hpp"
#include "anofox_statement_settings.hpp"
#include "telemetry.hpp"

#include "duckdb/common/string_util.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"
#include "duckdb/execution/execution_context.hpp"
#include "duckdb/function/scalar_function.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/parallel/task_scheduler.hpp"
#include "duckdb/parser/tableref/subqueryref.hpp"
#include "anofox_duckdb_vectors.hpp"
#include "duckdb_compat.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <system_error>
#include <unordered_set>
#include <sstream>
#include <iomanip>
#include <cctype>
#include <iterator>
#include <cstring>
#include <cmath>
#include <limits>
#include <string_view>
#include <thread>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include "re2/re2.h"
#include "anofox_tabular_banner.hpp"

namespace duckdb {
namespace anofox {

namespace {
// Intrinsic noise floor for NER-based recognizers (PER/ORG/LOC/MISC).
// Entities below this confidence are model noise and are never reported.
// The user-configured anofox_pii_min_confidence threshold is applied
// centrally in PIIEngine::Detect() on top of this floor.
constexpr double NER_MIN_ENTITY_CONFIDENCE = 0.7;

bool IsNERType(PIIType type) {
    return type == PIIType::NAME || type == PIIType::ORGANIZATION || type == PIIType::LOCATION ||
           type == PIIType::MISC;
}

// Whether a detection over effective_types (empty = the default set, which
// includes the NER types) runs the NER recognizers
bool WantsNERTypes(const std::vector<PIIType> &effective_types) {
    return effective_types.empty() || std::any_of(effective_types.begin(), effective_types.end(), IsNERType);
}

// Whether the NER model cannot run: not downloaded (offline), failed to
// download or load, or a build without ggml. NAME then falls back to the
// name dictionary and ORGANIZATION, LOCATION and MISC are not detected.
bool NERUnavailable() {
#if HAVE_NER_GGML
    const auto status = NERModelManager::Instance().GetStatusSnapshot().status;
    return status == NERStatus::NOT_DOWNLOADED || status == NERStatus::FAILED || status == NERStatus::NOT_AVAILABLE;
#else
    return true;
#endif
}

// The status as reported by anofox_ner_status()
std::string NERStatusLabel(NERStatus status) {
    switch (status) {
        case NERStatus::NOT_LOADED: return "NOT_LOADED";
        case NERStatus::DOWNLOADING: return "DOWNLOADING";
        case NERStatus::LOADED: return "LOADED";
        case NERStatus::FAILED: return "FAILED";
        case NERStatus::NOT_AVAILABLE: return "NOT_AVAILABLE";
        case NERStatus::NOT_DOWNLOADED: return "NOT_DOWNLOADED";
        default: return "UNKNOWN";
    }
}

// Values a pii_scan_table run may push through the NER model before it logs a
// warning that the scan will take long
constexpr int64_t NER_LARGE_SCAN_VALUES = 100000;

// A character that belongs to a word: letters and digits (ASCII and
// Unicode), and the joiners '-' and '\'' ("Klaus-Peter", "O'Connor").
// Unicode punctuation and spaces ("„Sabine Weiß“", "«Jürgen»", no-break
// space) end a word, as in the NER tokenizer (ClassifyNERCodePoint).
bool IsWordCodePoint(uint32_t cp) {
    return cp == '-' || cp == '\'' || ClassifyNERCodePoint(cp) == NERCharClass::WORD ||
           ClassifyNERCodePoint(cp) == NERCharClass::IDEOGRAPH;
}

// Byte length of the word character starting at `pos`, 0 when the character
// there is no word character
size_t WordCharLengthAt(const std::string &text, size_t pos) {
    uint32_t cp = 0;
    const size_t length = DecodeUTF8CodePoint(text, pos, cp);
    return IsWordCodePoint(cp) ? length : 0;
}

// Byte length of the word character ending right before `pos`, 0 when the
// character there is no word character
size_t WordCharLengthBefore(const std::string &text, size_t pos) {
    size_t lead = pos - 1;
    while (lead > 0 && pos - lead < 4 && (static_cast<unsigned char>(text[lead]) & 0xC0) == 0x80) {
        lead--;
    }
    uint32_t cp = 0;
    if (DecodeUTF8CodePoint(text, lead, cp) != pos - lead) {
        // Not a complete UTF-8 character: a stray byte counts as a word byte
        return 1;
    }
    return IsWordCodePoint(cp) ? pos - lead : 0;
}

// Quotes, brackets and other punctuation around a name are not part of it;
// "." and "&" are ("Acme Inc.", "Schulze & Partner")
bool IsTrimmablePunctuation(uint32_t cp) {
    return cp != '.' && cp != '&' && ClassifyNERCodePoint(cp) == NERCharClass::PUNCT;
}

// NER spans come from subword tokens and can stop inside a word ("w[NAME]",
// "[LOCATION]ße"). Widen the span to whole words so masking never leaves part
// of a word in clear text; drop quotes and brackets the model tagged along at
// either end ("“David O'Connor”"). Returns false when nothing is left.
bool WidenToWords(const std::string &text, PIIMatch &match) {
    size_t start = match.start_pos;
    size_t end = match.end_pos;
    while (start > 0) {
        const size_t length = WordCharLengthBefore(text, start);
        if (length == 0) {
            break;
        }
        start -= length;
    }
    while (end < text.size()) {
        const size_t length = WordCharLengthAt(text, end);
        if (length == 0) {
            break;
        }
        end += length;
    }
    while (start < end) {
        uint32_t cp = 0;
        const size_t length = DecodeUTF8CodePoint(text, start, cp);
        if (!IsTrimmablePunctuation(cp)) {
            break;
        }
        start += length;
    }
    while (end > start) {
        size_t lead = end - 1;
        while (lead > start && end - lead < 4 && (static_cast<unsigned char>(text[lead]) & 0xC0) == 0x80) {
            lead--;
        }
        uint32_t cp = 0;
        DecodeUTF8CodePoint(text, lead, cp);
        // A trailing joiner is no part of the name either ("Wagner-" at the end of a span)
        if (!IsTrimmablePunctuation(cp)) {
            break;
        }
        end = lead;
    }
    if (start >= end) {
        return false;
    }
    if (start != match.start_pos || end != match.end_pos) {
        match.start_pos = start;
        match.end_pos = end;
        match.matched_text = text.substr(start, end - start);
    }
    return true;
}

// A NER span without any letter ("903", "12-04") names nobody; the
// multilingual models occasionally tag a bare number as ORG
bool ContainsLetter(const std::string &text) {
    size_t pos = 0;
    while (pos < text.size()) {
        uint32_t cp = 0;
        const size_t length = DecodeUTF8CodePoint(text, pos, cp);
        if (cp < 0x80 ? std::isalpha(static_cast<int>(cp)) != 0
                      : ClassifyNERCodePoint(cp) == NERCharClass::WORD ||
                            ClassifyNERCodePoint(cp) == NERCharClass::IDEOGRAPH) {
            return true;
        }
        pos += length;
    }
    return false;
}

// Words that label a PII field ("IBAN DE89...", "SSN: 123-...") rather than
// name an entity. The NER model tags some of them as ORG or LOC (#118).
bool IsFieldLabel(const std::string &text) {
    static const std::unordered_set<std::string> labels = {
        "IBAN", "BIC", "SWIFT", "SSN", "VAT", "VAT ID", "USTID", "UST-IDNR", "TIN", "NINO", "EIN",
        "ITIN", "PIN", "CVV", "CVC", "DOB", "ID", "EMAIL", "E-MAIL", "PHONE", "TEL", "FAX", "MOBILE",
        "URL", "IP", "MAC", "PASSPORT", "API KEY", "KVNR", "KV-NR", "EGK"};
    std::string upper;
    for (char c : text) {
        if (c == ':' || c == '.' || c == '#') {
            continue;
        }
        upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    while (!upper.empty() && std::isspace(static_cast<unsigned char>(upper.back()))) {
        upper.pop_back();
    }
    return labels.count(upper) > 0;
}

// An ISO 3166-1 alpha-2 country code ("DE", "GB") or ISO 4217 currency code
// ("EUR", "USD"), written in capitals. The NER model tags such codes in
// master data as ORG or LOC; on their own they identify nobody.
bool IsCountryOrCurrencyCode(const std::string &text) {
    const bool all_upper = !text.empty() && std::all_of(text.begin(), text.end(), [](char c) {
        return c >= 'A' && c <= 'Z';
    });
    if (!all_upper) {
        return false;
    }
    if (text.size() == 2) {
        // ISO 3166-1 alpha-2, officially assigned codes
        static const std::unordered_set<std::string> country_codes = {
            "AD", "AE", "AF", "AG", "AI", "AL", "AM", "AO", "AQ", "AR", "AS", "AT", "AU", "AW", "AX", "AZ", "BA",
            "BB", "BD", "BE", "BF", "BG", "BH", "BI", "BJ", "BL", "BM", "BN", "BO", "BQ", "BR", "BS", "BT", "BV",
            "BW", "BY", "BZ", "CA", "CC", "CD", "CF", "CG", "CH", "CI", "CK", "CL", "CM", "CN", "CO", "CR", "CU",
            "CV", "CW", "CX", "CY", "CZ", "DE", "DJ", "DK", "DM", "DO", "DZ", "EC", "EE", "EG", "EH", "ER", "ES",
            "ET", "FI", "FJ", "FK", "FM", "FO", "FR", "GA", "GB", "GD", "GE", "GF", "GG", "GH", "GI", "GL", "GM",
            "GN", "GP", "GQ", "GR", "GS", "GT", "GU", "GW", "GY", "HK", "HM", "HN", "HR", "HT", "HU", "ID", "IE",
            "IL", "IM", "IN", "IO", "IQ", "IR", "IS", "IT", "JE", "JM", "JO", "JP", "KE", "KG", "KH", "KI", "KM",
            "KN", "KP", "KR", "KW", "KY", "KZ", "LA", "LB", "LC", "LI", "LK", "LR", "LS", "LT", "LU", "LV", "LY",
            "MA", "MC", "MD", "ME", "MF", "MG", "MH", "MK", "ML", "MM", "MN", "MO", "MP", "MQ", "MR", "MS", "MT",
            "MU", "MV", "MW", "MX", "MY", "MZ", "NA", "NC", "NE", "NF", "NG", "NI", "NL", "NO", "NP", "NR", "NU",
            "NZ", "OM", "PA", "PE", "PF", "PG", "PH", "PK", "PL", "PM", "PN", "PR", "PS", "PT", "PW", "PY", "QA",
            "RE", "RO", "RS", "RU", "RW", "SA", "SB", "SC", "SD", "SE", "SG", "SH", "SI", "SJ", "SK", "SL", "SM",
            "SN", "SO", "SR", "SS", "ST", "SV", "SX", "SY", "SZ", "TC", "TD", "TF", "TG", "TH", "TJ", "TK", "TL",
            "TM", "TN", "TO", "TR", "TT", "TV", "TW", "TZ", "UA", "UG", "UM", "US", "UY", "UZ", "VA", "VC", "VE",
            "VG", "VI", "VN", "VU", "WF", "WS", "YE", "YT", "ZA", "ZM", "ZW"};
        return country_codes.count(text) > 0;
    }
    if (text.size() == 3) {
        return CurrencyRegistry::GetInstance().CurrencyExists(text);
    }
    return false;
}

// ---------------------------------------------------------------------------
// UTF-8 code point helpers for masking. Masks keep or replace whole
// characters: a byte-based substr can split a multi-byte sequence and yield
// invalid UTF-8 that DuckDB rejects ("Invalid unicode"). Input is valid UTF-8
// (DuckDB guarantees that for VARCHAR); a code point starts at every byte
// that is not a continuation byte (10xxxxxx).
// ---------------------------------------------------------------------------
bool IsUtf8Continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// Number of code points in text
size_t Utf8Length(std::string_view text) {
    return static_cast<size_t>(std::count_if(text.begin(), text.end(),
                                             [](char c) { return !IsUtf8Continuation(c); }));
}

// Byte offset at which code point number n starts (text.size() if n >= length)
size_t Utf8ByteOffset(std::string_view text, size_t n) {
    size_t seen = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (!IsUtf8Continuation(text[i])) {
            if (seen == n) {
                return i;
            }
            ++seen;
        }
    }
    return text.size();
}

// First n code points of text
std::string Utf8Prefix(std::string_view text, size_t n) {
    return std::string(text.substr(0, Utf8ByteOffset(text, n)));
}

// Last n code points of text
std::string Utf8Suffix(std::string_view text, size_t n) {
    const size_t length = Utf8Length(text);
    if (n >= length) {
        return std::string(text);
    }
    return std::string(text.substr(Utf8ByteOffset(text, length - n)));
}

// One '*' per character of text
std::string Utf8Stars(std::string_view text) {
    return std::string(Utf8Length(text), '*');
}

// ---------------------------------------------------------------------------
// Partial masks keep at most half of the letters and digits of a value and
// mask short values completely. Each recognizer has its own rule; ApplyMask()
// checks every result against the half rule and falls back to one '*' per
// character, so no type (also one added later) can reveal more.
// ---------------------------------------------------------------------------

// Words of at most this many characters are masked completely by partial
constexpr size_t PARTIAL_SHORT_WORD = 4;

// Letters and digits of text: ASCII letters and digits plus every non-ASCII
// code point. Counts what a partial mask reveals ('*' and separators are not
// counted).
size_t CountLettersAndDigits(std::string_view text) {
    size_t count = 0;
    for (char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) || (byte >= 0xC0)) {
            ++count;
        }
    }
    return count;
}

// True if text is well-formed UTF-8 (a byte-based partial mask of arbitrary
// pii_mask_value input could cut a character)
bool IsValidUtf8(std::string_view text) {
    size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        size_t extra = 0;
        if (lead < 0x80) {
            extra = 0;
        } else if ((lead & 0xE0) == 0xC0) {
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= text.size()) {
            return false;
        }
        for (size_t k = 1; k <= extra; ++k) {
            if (!IsUtf8Continuation(text[i + k])) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

// Partial mask of one word of an entity: words of at most
// PARTIAL_SHORT_WORD characters become stars, longer words keep their first
// `keep` characters but never more than half of them
std::string MaskWordKeepingPrefix(const std::string &word, size_t keep) {
    const size_t length = Utf8Length(word);
    if (length <= PARTIAL_SHORT_WORD) {
        return std::string(length, '*');
    }
    keep = std::min(keep, length / 2);
    return Utf8Prefix(word, keep) + std::string(length - keep, '*');
}

// anofox_tab_phonenumber_default_region of the running statement (defined
// with the statement configuration below)
std::string ActivePhoneDefaultRegion();

// E.164 form of a phone number ("+49301234567") as the phone module parses it:
// a number with +CC or the default region's international prefix (0049...) for
// that country, a national number (030 ...) for
// anofox_tab_phonenumber_default_region. Empty when the module does not accept
// the number as valid.
std::string PhoneToE164(const std::string &text) {
    try {
        const auto parts = phonenumber::PhoneNumberManager::Instance().Parse(text, "", ActivePhoneDefaultRegion());
        if (parts.IsValidNumber() && parts.country_code > 0 &&
            !parts.national_number.empty()) {
            return "+" + std::to_string(parts.country_code) + parts.national_number;
        }
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: phone hash falls back to the digits, not a valid number (len=" + std::to_string(text.size()) +
                   ", reason=" + parts.reason + ")";
        });
    } catch (const std::exception &) {
        // The error text may quote the number, so it is not logged
        AnofoxTraceLazy(AnofoxLogLevel::Debug, [&] {
            return "pii: phone hash falls back to the digits, the phone module raised an error (len=" +
                   std::to_string(text.size()) + ")";
        });
    }
    return std::string();
}

// Canonical form of a matched value for the HASH strategy, so differently
// formatted copies of one value (4111 1111 1111 1111 / 4111-1111-1111-1111)
// hash alike: phone numbers are hashed in their E.164 form (030 1234567,
// +49 (0)30 1234567 and 0049 30 1234567 alike with the default region DE),
// separators (space, dash, dot, slash, parentheses) are removed from other
// numeric identifiers and from phone numbers the phone module cannot parse,
// IBAN and UK NINO are upper-cased, e-mail addresses are lower-cased. Other
// types are hashed as matched.
std::string NormalizeForHash(PIIType type, const std::string &text) {
    if (type == PIIType::PHONE) {
        auto e164 = PhoneToE164(text);
        if (!e164.empty()) {
            return e164;
        }
    }
    switch (type) {
    case PIIType::PHONE:
    case PIIType::CREDIT_CARD:
    case PIIType::US_SSN:
    case PIIType::DE_TAX_ID:
    case PIIType::IBAN:
    case PIIType::UK_NINO:
    case PIIType::DE_SVNR:
    case PIIType::DE_KVNR:
    case PIIType::DE_ID_CARD: {
        const bool upper = type == PIIType::IBAN || type == PIIType::UK_NINO || type == PIIType::DE_SVNR ||
                           type == PIIType::DE_KVNR || type == PIIType::DE_ID_CARD;
        std::string normalized;
        normalized.reserve(text.size());
        for (char c : text) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '-' || c == '.' || c == '/' ||
                c == '(' || c == ')') {
                continue;
            }
            normalized += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        }
        return normalized;
    }
    case PIIType::EMAIL: {
        std::string normalized = StringUtil::Lower(text);
        StringUtil::Trim(normalized);
        return normalized;
    }
    default:
        return text;
    }
}

// ---------------------------------------------------------------------------
// Unicode space separators. Values copied from PDFs, spreadsheets and web
// forms separate digit groups with a no-break space (U+00A0), a narrow
// no-break space (U+202F, the French and Swiss thousands separator), a thin
// space (U+2009) or a figure space (U+2007): "+49 30 12345678" with U+00A0.
// The pattern recognizers and the hash and partial masks treat every space
// separator (Unicode category Zs) like an ASCII space.
// ---------------------------------------------------------------------------

// Byte length of the Unicode space separator other than U+0020 that starts
// at `pos`, 0 when there is none: U+00A0, U+1680, U+2000-U+200A, U+202F,
// U+205F and U+3000
size_t UnicodeSpaceLengthAt(const std::string &text, size_t pos) {
    const auto b0 = static_cast<unsigned char>(text[pos]);
    if (b0 < 0xC2) {
        return 0;
    }
    if (b0 == 0xC2) {
        return pos + 1 < text.size() && static_cast<unsigned char>(text[pos + 1]) == 0xA0 ? 2 : 0;
    }
    if (pos + 2 >= text.size()) {
        return 0;
    }
    const auto b1 = static_cast<unsigned char>(text[pos + 1]);
    const auto b2 = static_cast<unsigned char>(text[pos + 2]);
    const bool space = (b0 == 0xE1 && b1 == 0x9A && b2 == 0x80) ||                   // U+1680
                       (b0 == 0xE2 && b1 == 0x80 && (b2 <= 0x8A || b2 == 0xAF)) || // U+2000-U+200A, U+202F
                       (b0 == 0xE2 && b1 == 0x81 && b2 == 0x9F) ||                   // U+205F
                       (b0 == 0xE3 && b1 == 0x80 && b2 == 0x80);                     // U+3000
    return space ? 3 : 0;
}

bool IsLineBreakAt(const std::string &text, size_t pos) {
    return pos < text.size() && (text[pos] == '\n' || text[pos] == '\r');
}

bool IsBlankAt(const std::string &text, size_t pos) {
    return pos < text.size() && (text[pos] == ' ' || text[pos] == '\t');
}

// The text with every Unicode space separator replaced by one ASCII space,
// so the pattern recognizers (whose patterns and scanners know ' ' only) find
// "DE89<NBSP>3704<NBSP>..." like "DE89 3704 ...". Match offsets in the folded
// text are mapped back to byte offsets of the original text, and the matched
// text is taken from the original, so detection reports and masking replaces
// exactly the bytes of the input.
//
// With fold_line_breaks, a single line break (LF, CRLF or CR) together with
// the spaces and tabs around it also becomes one ASCII space: a mail client or
// ticket form that wraps "IBAN DE89 3704 0044 0532 0130 00" after "3704" puts
// the line break where the group separator was. A blank line (two line
// breaks with only spaces between them) is a paragraph break and stays.
// Callers count the folded line breaks inside a match (LineBreaksIn) to keep
// matches that span more than one of them out.
class SpaceFoldedText {
public:
    explicit SpaceFoldedText(const std::string &original, bool fold_line_breaks = false) : original_(original) {
        size_t copied = 0;  // original bytes before this are in folded_
        for (size_t pos = 0; pos < original.size(); ++pos) {
            size_t begin = pos;  // original bytes [begin, after) become one ' '
            size_t after = pos;
            bool line_break = false;
            if (fold_line_breaks && IsLineBreakAt(original, pos)) {
                after = pos + (original.compare(pos, 2, "\r\n") == 0 ? 2 : 1);
                while (begin > copied && IsBlankAt(original, begin - 1)) {
                    begin--;
                }
                while (IsBlankAt(original, after)) {
                    after++;
                }
                // A second line break before or after: a blank line, not a wrapped value
                if (IsLineBreakAt(original, after) || (begin > 0 && IsLineBreakAt(original, begin - 1))) {
                    pos = after - 1;
                    continue;
                }
                line_break = true;
            } else {
                const size_t length = UnicodeSpaceLengthAt(original, pos);
                if (length == 0) {
                    continue;
                }
                after = pos + length;
            }
            if (offsets_.empty()) {
                folded_.reserve(original.size());
                offsets_.reserve(original.size() + 1);
            }
            CopyRange(copied, begin);
            if (line_break) {
                line_breaks_.push_back(folded_.size());
            }
            folded_ += ' ';
            offsets_.push_back(begin);
            pos = after - 1;
            copied = after;
        }
        if (!offsets_.empty()) {
            CopyRange(copied, original.size());
            offsets_.push_back(original.size());
        }
    }

    // The text the pattern recognizers scan
    const std::string &Text() const {
        return offsets_.empty() ? original_ : folded_;
    }

    // Number of line breaks folded into spaces in [start, end) of Text()
    size_t LineBreaksIn(size_t start, size_t end) const {
        return static_cast<size_t>(std::lower_bound(line_breaks_.begin(), line_breaks_.end(), end) -
                                   std::lower_bound(line_breaks_.begin(), line_breaks_.end(), start));
    }

    bool HasLineBreaks() const {
        return !line_breaks_.empty();
    }

    // Map a match found in Text() onto the original text
    void MapToOriginal(PIIMatch &match) const {
        if (offsets_.empty()) {
            return;
        }
        match.start_pos = offsets_[match.start_pos];
        match.end_pos = offsets_[match.end_pos];
        match.matched_text = original_.substr(match.start_pos, match.end_pos - match.start_pos);
    }

private:
    void CopyRange(size_t from, size_t to) {
        folded_.append(original_, from, to - from);
        for (size_t i = from; i < to; ++i) {
            offsets_.push_back(i);
        }
    }

    const std::string &original_;
    std::string folded_;
    // Byte offset in original_ of each byte of folded_, plus the end; empty
    // when nothing was folded (folded_ is unused then)
    std::vector<size_t> offsets_;
    // Positions in folded_ of the spaces that replaced a line break, ascending
    std::vector<size_t> line_breaks_;
};

// text with every Unicode space separator replaced by one ASCII space
std::string FoldUnicodeSpaces(const std::string &text) {
    return SpaceFoldedText(text).Text();
}

// Types whose values are found also when wrapped over two lines: their
// checksums (MOD-97, Luhn) keep numbers on adjacent lines from joining into a
// false match. Phone numbers have no checksum and are not joined.
bool JoinsWrappedLines(PIIType type) {
    return type == PIIType::IBAN || type == PIIType::CREDIT_CARD;
}

// A value of `type` as its partial mask, hash and validation read it: Unicode
// spaces as ASCII spaces, and for the types that join wrapped lines a single
// line break too ("DE89 3704\n0044 ..." reads as "DE89 3704 0044 ...")
std::string FoldSeparators(PIIType type, const std::string &text) {
    if (JoinsWrappedLines(type) && text.find_first_of("\r\n") != std::string::npos) {
        const SpaceFoldedText folded(text, true);
        if (folded.LineBreaksIn(0, folded.Text().size()) <= 1) {
            return folded.Text();
        }
    }
    return FoldUnicodeSpaces(text);
}

// Whether text has a letter outside the (sorted, non-overlapping) spans of
// `covered`. A NER span that overlaps a pattern match is dropped and a NER
// span without a letter names nobody, so without such a letter the NER model
// cannot add anything to the pattern matches.
bool HasLetterOutside(const std::string &text, const std::vector<PIIMatch> &covered) {
    size_t pos = 0;
    auto span = covered.begin();
    while (pos < text.size()) {
        while (span != covered.end() && span->end_pos <= pos) {
            ++span;
        }
        if (span != covered.end() && span->start_pos <= pos) {
            pos = span->end_pos;
            continue;
        }
        uint32_t cp = 0;
        const size_t length = DecodeUTF8CodePoint(text, pos, cp);
        if (cp < 0x80 ? std::isalpha(static_cast<int>(cp)) != 0
                      : ClassifyNERCodePoint(cp) == NERCharClass::WORD ||
                            ClassifyNERCodePoint(cp) == NERCharClass::IDEOGRAPH) {
            return true;
        }
        pos += std::max<size_t>(length, 1);
    }
    return false;
}
} // anonymous namespace

// ============================================================================
// Type Conversion Functions
// ============================================================================

std::string PIITypeToString(PIIType type) {
    switch (type) {
        case PIIType::EMAIL: return "EMAIL";
        case PIIType::PHONE: return "PHONE";
        case PIIType::CREDIT_CARD: return "CREDIT_CARD";
        case PIIType::US_SSN: return "US_SSN";
        case PIIType::IP_ADDRESS: return "IP_ADDRESS";
        case PIIType::IBAN: return "IBAN";
        case PIIType::DE_TAX_ID: return "DE_TAX_ID";
        case PIIType::URL: return "URL";
        case PIIType::NAME: return "NAME";
        case PIIType::ORGANIZATION: return "ORGANIZATION";
        case PIIType::LOCATION: return "LOCATION";
        case PIIType::MISC: return "MISC";
        case PIIType::US_PASSPORT: return "US_PASSPORT";
        case PIIType::CRYPTO_ADDRESS: return "CRYPTO_ADDRESS";
        case PIIType::UK_NINO: return "UK_NINO";
        case PIIType::MAC_ADDRESS: return "MAC_ADDRESS";
        case PIIType::API_KEY: return "API_KEY";
        case PIIType::DATE_OF_BIRTH: return "DATE_OF_BIRTH";
        case PIIType::DE_SVNR: return "DE_SVNR";
        case PIIType::DE_KVNR: return "DE_KVNR";
        case PIIType::DE_ID_CARD: return "DE_ID_CARD";
        case PIIType::POSTAL_CODE: return "POSTAL_CODE";
        default: return "UNKNOWN";
    }
}

PIIType StringToPIIType(const std::string &str) {
    auto upper = StringUtil::Upper(str);
    StringUtil::Trim(upper);

    if (upper == "EMAIL") return PIIType::EMAIL;
    if (upper == "PHONE") return PIIType::PHONE;
    if (upper == "CREDIT_CARD" || upper == "CREDITCARD" || upper == "CC") return PIIType::CREDIT_CARD;
    if (upper == "US_SSN" || upper == "SSN") return PIIType::US_SSN;
    if (upper == "IP_ADDRESS" || upper == "IP") return PIIType::IP_ADDRESS;
    if (upper == "IBAN") return PIIType::IBAN;
    if (upper == "DE_TAX_ID" || upper == "STEUER_ID" || upper == "GERMAN_TAX_ID") return PIIType::DE_TAX_ID;
    if (upper == "URL") return PIIType::URL;
    if (upper == "NAME" || upper == "PERSON" || upper == "PERSON_NAME") return PIIType::NAME;
    if (upper == "ORGANIZATION" || upper == "ORG" || upper == "COMPANY") return PIIType::ORGANIZATION;
    if (upper == "LOCATION" || upper == "LOC" || upper == "PLACE" || upper == "GEO") return PIIType::LOCATION;
    if (upper == "MISC" || upper == "MISCELLANEOUS" || upper == "OTHER") return PIIType::MISC;
    if (upper == "US_PASSPORT" || upper == "PASSPORT") return PIIType::US_PASSPORT;
    if (upper == "CRYPTO_ADDRESS" || upper == "CRYPTO") return PIIType::CRYPTO_ADDRESS;
    if (upper == "UK_NINO" || upper == "NINO") return PIIType::UK_NINO;
    if (upper == "MAC_ADDRESS" || upper == "MAC") return PIIType::MAC_ADDRESS;
    if (upper == "API_KEY" || upper == "APIKEY" || upper == "KEY") return PIIType::API_KEY;
    if (upper == "DATE_OF_BIRTH" || upper == "DOB" || upper == "BIRTH_DATE") return PIIType::DATE_OF_BIRTH;
    if (upper == "DE_SVNR" || upper == "SVNR" || upper == "RVNR") return PIIType::DE_SVNR;
    if (upper == "DE_KVNR" || upper == "KVNR" || upper == "KRANKENVERSICHERTENNUMMER") return PIIType::DE_KVNR;
    if (upper == "DE_ID_CARD" || upper == "PERSONALAUSWEIS") return PIIType::DE_ID_CARD;
    if (upper == "POSTAL_CODE" || upper == "POSTCODE" || upper == "ZIP" || upper == "PLZ") return PIIType::POSTAL_CODE;
    return PIIType::UNKNOWN;
}

std::string MaskStrategyToString(MaskStrategy strategy) {
    switch (strategy) {
        case MaskStrategy::REDACT: return "REDACT";
        case MaskStrategy::HASH: return "HASH";
        case MaskStrategy::PARTIAL: return "PARTIAL";
        case MaskStrategy::ASTERISK: return "ASTERISK";
        default: return "NONE";
    }
}

MaskStrategy StringToMaskStrategy(const std::string &str) {
    auto upper = StringUtil::Upper(str);
    StringUtil::Trim(upper);

    if (upper == "REDACT" || upper == "REDACTED") return MaskStrategy::REDACT;
    if (upper == "HASH" || upper == "SHA256") return MaskStrategy::HASH;
    if (upper == "PARTIAL") return MaskStrategy::PARTIAL;
    if (upper == "ASTERISK" || upper == "ASTERISKS" || upper == "STAR" || upper == "STARS") return MaskStrategy::ASTERISK;
    return MaskStrategy::NONE;
}

MaskStrategy ParseMaskStrategy(const std::string &str) {
    auto parsed = StringToMaskStrategy(str);
    auto upper = StringUtil::Upper(str);
    StringUtil::Trim(upper);
    if (parsed == MaskStrategy::NONE && upper != "NONE") {
        throw InvalidInputException("Invalid mask strategy: " + str +
                                    ". Valid values: redact, hash, partial, asterisk, none (case-insensitive)");
    }
    return parsed;
}

// ============================================================================
// PII Configuration Singleton
// ============================================================================

bool IsOptInPIIType(PIIType type) {
    // POSTAL_CODE: too many plain 4-5 digit numbers look like one
    return type == PIIType::POSTAL_CODE;
}

bool PIIConfigSnapshot::IsTypeEnabled(PIIType type) const {
    if (enabled_types.empty()) {
        return !IsOptInPIIType(type);  // Default set: all types except opt-in ones
    }
    return std::find(enabled_types.begin(), enabled_types.end(), type) != enabled_types.end();
}

PIIConfig& PIIConfig::Get() {
    static PIIConfig instance;
    return instance;
}

PIIConfig::PIIConfig()
    : min_confidence_(DEFAULT_MIN_CONFIDENCE),
      default_mask_strategy_(MaskStrategy::REDACT),
      enabled_types_() {
}

PIIConfigSnapshot PIIConfig::Snapshot() const {
    std::lock_guard<std::mutex> guard(mutex_);
    PIIConfigSnapshot snapshot;
    snapshot.min_confidence = min_confidence_;
    snapshot.default_mask_strategy = default_mask_strategy_;
    snapshot.enabled_types = enabled_types_;
    snapshot.deep_validation = deep_validation_;
    snapshot.require_checksum = require_checksum_;
    snapshot.ner_required = NERModelManager::Instance().IsRequired();
    snapshot.phone_default_region = phonenumber::PhoneNumberManager::Instance().GetDefaultRegion();
    snapshot.hash_key = hash_key_;
    return snapshot;
}

namespace {

// The PII configuration of the statement running in `context` (see
// StatementSettings): a SET from another connection while the statement runs
// takes effect with the next statement, never between two of its chunks. The
// chunks share one snapshot instead of copying it (enabled types, hash key).
std::shared_ptr<const PIIConfigSnapshot> StatementPIIConfig(optional_ptr<ClientContext> context) {
    NERInterruptScope scope(context.get());
    return StatementSettingsShared<PIIConfigSnapshot>(context, "anofox_pii_statement_config",
                                                      [] { return PIIConfig::Get().Snapshot(); });
}

// The configuration the recognizers of this thread read options through while
// PIIEngine detects with a snapshot (anofox_pii_deep_validation in the phone
// recognizer); nullptr outside of detection
thread_local const PIIConfigSnapshot *active_config = nullptr;

// Makes `config` the active configuration of this thread for its lifetime
class ActiveConfigScope {
public:
    explicit ActiveConfigScope(const PIIConfigSnapshot &config) : previous_(active_config) {
        active_config = &config;
    }
    ~ActiveConfigScope() {
        active_config = previous_;
    }
    ActiveConfigScope(const ActiveConfigScope &) = delete;
    ActiveConfigScope &operator=(const ActiveConfigScope &) = delete;

private:
    const PIIConfigSnapshot *previous_;
};

bool DeepValidationEnabled() {
    return active_config ? active_config->deep_validation : PIIConfig::Get().IsDeepValidationEnabled();
}

// anofox_ner_required: a NER model that cannot run is an error, never a silent
// dictionary fallback
bool NERRequiredEnabled() {
    return active_config ? active_config->ner_required : PIIConfig::Get().Snapshot().ner_required;
}

// The statement's snapshot of anofox_tab_phonenumber_default_region; empty
// (the phone module's current default) outside of a statement configuration
std::string ActivePhoneDefaultRegion() {
    return active_config ? active_config->phone_default_region : std::string();
}

} // namespace

void PIIConfig::SetMinConfidence(double value) {
    if (value < MIN_CONFIDENCE || value > MAX_CONFIDENCE) {
        throw InvalidInputException("anofox_pii_min_confidence must be between " +
                                    std::to_string(MIN_CONFIDENCE) + " and " +
                                    std::to_string(MAX_CONFIDENCE));
    }
    std::lock_guard<std::mutex> guard(mutex_);
    min_confidence_ = value;
}

std::string PIIConfig::GetDefaultMaskStrategyString() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return StringUtil::Lower(MaskStrategyToString(default_mask_strategy_));
}

void PIIConfig::SetDefaultMaskStrategy(const std::string &strategy) {
    auto parsed = ParseMaskStrategy(strategy);
    std::lock_guard<std::mutex> guard(mutex_);
    default_mask_strategy_ = parsed;
}

namespace {
// anofox_pii_enabled_types as shown by SET and pii_config(); empty means all types
std::string EnabledTypesToString(const std::vector<PIIType> &types) {
    std::ostringstream oss;
    for (size_t i = 0; i < types.size(); i++) {
        if (i > 0) oss << ",";
        oss << PIITypeToString(types[i]);
    }
    return oss.str();
}
} // namespace

std::string PIIConfig::GetEnabledTypesString() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return EnabledTypesToString(enabled_types_);
}

void PIIConfig::SetEnabledTypes(const std::string &types_csv) {
    std::vector<PIIType> parsed_types;

    // Parse comma-separated list (empty = all types enabled)
    std::istringstream iss(types_csv);
    std::string token;
    while (std::getline(iss, token, ',')) {
        StringUtil::Trim(token);
        if (token.empty()) continue;

        // DEFAULT expands to the default set (every type except opt-in ones),
        // so 'DEFAULT,POSTAL_CODE' adds an opt-in type to it
        if (StringUtil::Upper(token) == "DEFAULT") {
            for (int t = 0; t < static_cast<int>(PIIType::UNKNOWN); t++) {
                const auto type = static_cast<PIIType>(t);
                if (!IsOptInPIIType(type) &&
                    std::find(parsed_types.begin(), parsed_types.end(), type) == parsed_types.end()) {
                    parsed_types.push_back(type);
                }
            }
            continue;
        }
        auto pii_type = StringToPIIType(token);
        if (pii_type == PIIType::UNKNOWN) {
            throw InvalidInputException("Unknown PII type: " + token);
        }
        if (std::find(parsed_types.begin(), parsed_types.end(), pii_type) == parsed_types.end()) {
            parsed_types.push_back(pii_type);
        }
    }

    std::lock_guard<std::mutex> guard(mutex_);
    enabled_types_ = std::move(parsed_types);
}

bool PIIConfig::IsDeepValidationEnabled() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return deep_validation_;
}

void PIIConfig::SetDeepValidation(bool enabled) {
    std::lock_guard<std::mutex> guard(mutex_);
    deep_validation_ = enabled;
}

void PIIConfig::SetRequireChecksum(bool enabled) {
    std::lock_guard<std::mutex> guard(mutex_);
    require_checksum_ = enabled;
}

void PIIConfig::SetHashKey(const std::string &key) {
    // HMAC() takes the key length as an int
    if (key.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        throw InvalidInputException("anofox_pii_hash_key is too long");
    }
    std::lock_guard<std::mutex> guard(mutex_);
    hash_key_ = key;
}

std::string PIIConfig::GetHashKey() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return hash_key_;
}

// ============================================================================
// PII Match Return Types (for idiomatic DuckDB API)
// ============================================================================

/**
 * Returns the STRUCT type for a single PII match:
 * STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE)
 */
LogicalType GetPIIMatchStructType() {
    child_list_t<LogicalType> struct_children;
    struct_children.emplace_back("type", LogicalType(LogicalTypeId::VARCHAR));
    struct_children.emplace_back("text", LogicalType(LogicalTypeId::VARCHAR));
    struct_children.emplace_back("start_pos", LogicalType(LogicalTypeId::BIGINT));
    struct_children.emplace_back("end_pos", LogicalType(LogicalTypeId::BIGINT));
    struct_children.emplace_back("confidence", LogicalType(LogicalTypeId::DOUBLE));
    return LogicalType::STRUCT(struct_children);
}

/**
 * Returns the LIST(STRUCT(...)) type for pii_detect return value
 */
LogicalType GetPIIMatchListType() {
    return LogicalType::LIST(GetPIIMatchStructType());
}

// ============================================================================
// PIIMatch Implementation
// ============================================================================

std::string PIIMatch::ToJSON() const {
    std::ostringstream oss;
    // Escape any special JSON characters in matched_text
    std::string escaped_text;
    for (char c : matched_text) {
        switch (c) {
            case '"': escaped_text += "\\\""; break;
            case '\\': escaped_text += "\\\\"; break;
            case '\n': escaped_text += "\\n"; break;
            case '\r': escaped_text += "\\r"; break;
            case '\t': escaped_text += "\\t"; break;
            default: escaped_text += c;
        }
    }
    oss << "{\"type\":\"" << PIITypeToString(type) << "\","
        << "\"text\":\"" << escaped_text << "\","
        << "\"start\":" << start_pos << ","
        << "\"end\":" << end_pos << ","
        << "\"confidence\":" << std::fixed << std::setprecision(2) << confidence << "}";
    return oss.str();
}

// ============================================================================
// RegexRecognizer Base Implementation
// ============================================================================

std::unique_ptr<duckdb_re2::RE2> CompilePIIPattern(const std::string &name, const std::string &pattern,
                                                   bool case_sensitive, bool latin1_bytes) {
    duckdb_re2::RE2::Options options;
    options.set_case_sensitive(case_sensitive);
    options.set_log_errors(false);
    if (latin1_bytes) {
        options.set_encoding(duckdb_re2::RE2::Options::EncodingLatin1);
    }
    auto compiled = std::make_unique<duckdb_re2::RE2>(duckdb_re2::StringPiece(pattern.data(), pattern.size()), options);
    if (!compiled->ok()) {
        throw InvalidInputException("Invalid regex pattern for %s: %s", name, compiled->error());
    }
    return compiled;
}

bool FindNextPIIMatch(const duckdb_re2::RE2 &pattern, std::string_view text, size_t &offset,
                      std::string_view *groups, size_t group_count) {
    std::array<duckdb_re2::StringPiece, 4> pieces;
    D_ASSERT(group_count >= 1 && group_count <= pieces.size());
    if (offset > text.size()) {
        return false;
    }
    // The whole text with a start offset, not a slice: \b looks at the byte before the offset
    if (!pattern.Match(duckdb_re2::StringPiece(text.data(), text.size()), offset, text.size(),
                       duckdb_re2::RE2::UNANCHORED, pieces.data(), static_cast<int>(group_count))) {
        offset = text.size() + 1;
        return false;
    }
    for (size_t i = 0; i < group_count; i++) {
        groups[i] = std::string_view(pieces[i].data(), pieces[i].size());
    }
    const auto start = static_cast<size_t>(groups[0].data() - text.data());
    offset = start + std::max<size_t>(groups[0].size(), 1);
    return true;
}

RegexRecognizer::RegexRecognizer(PIIType type, const std::string &name, const std::string &pattern,
                                 bool case_sensitive, bool latin1_bytes)
    : type_(type), name_(name), pattern_(CompilePIIPattern(name, pattern, case_sensitive, latin1_bytes)) {
}

RegexRecognizer::~RegexRecognizer() {}

PIIType RegexRecognizer::GetType() const {
    return type_;
}

std::string RegexRecognizer::GetName() const {
    return name_;
}

bool RegexRecognizer::Validate(const std::string &text) const {
    return true;  // Default: no checksum validation
}

std::vector<PIIMatch> RegexRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    std::string_view match;
    for (size_t offset = 0; FindNextPIIMatch(*pattern_, text, offset, &match);) {
        // Patterns that anchor on whitespace (RE2 has no lookbehind) consume
        // it; no PII value starts or ends with whitespace, so it is not part
        // of the match and must survive masking.
        auto start = static_cast<size_t>(match.data() - text.data());
        auto stop = start + match.size();
        while (start < stop && std::isspace(static_cast<unsigned char>(text[start]))) {
            start++;
        }
        while (stop > start && std::isspace(static_cast<unsigned char>(text[stop - 1]))) {
            stop--;
        }
        std::string matched_text = text.substr(start, stop - start);

        // Validate the match (e.g., checksum for credit cards)
        if (!matched_text.empty() && Validate(matched_text)) {
            PIIMatch pii_match(
                type_,
                matched_text,
                start,
                stop,
                1.0  // Full confidence for valid matches
            );
            matches.push_back(pii_match);
        }
    }
    return matches;
}

std::string RegexRecognizer::GetPartialMask(const std::string &text) const {
    // Default: keep the first and last character for 5 to 7 characters, the
    // first and last 2 from 8 characters on (at most a quarter at each end);
    // short values are masked completely
    const size_t length = Utf8Length(text);
    if (length <= PARTIAL_SHORT_WORD) {
        return std::string(length, '*');
    }
    const size_t keep = std::min<size_t>(2, length / 4);
    return Utf8Prefix(text, keep) + std::string(length - 2 * keep, '*') + Utf8Suffix(text, keep);
}

// ============================================================================
// Credit Card Recognizer
// ============================================================================

CreditCardRecognizer::CreditCardRecognizer()
    : RegexRecognizer(
        PIIType::CREDIT_CARD,
        "Credit Card",
        // FindMatches scans digit groups directly; the pattern only describes
        // the accepted shape: 13-19 digits, optionally in groups joined by one
        // space, dash or dot.
        R"(\b\d{4}(?:[ .\-]?\d{1,6}){1,6}\b)"
    ) {}

CreditCardRecognizer::~CreditCardRecognizer() {
    // Force non-inline destructor to emit vtable in this translation unit
    (void)type_;
}

namespace {

bool IsAsciiDigitAt(const std::string &text, size_t pos) {
    return pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos]));
}

bool IsAsciiWordAt(const std::string &text, size_t pos) {
    if (pos >= text.size()) {
        return false;
    }
    const auto c = static_cast<unsigned char>(text[pos]);
    return std::isalnum(c) || c == '_';
}

// Card numbers are at most 19 digits; longer chains of digit groups (tables
// of figures, long reference numbers) are not searched for card numbers.
constexpr size_t CARD_MAX_CHAIN_GROUPS = 32;

} // namespace

std::vector<PIIMatch> CreditCardRecognizer::FindMatches(const std::string &text) const {
    return ScanCardChains(text, false, 1.0);
}

std::vector<PIIMatch> CreditCardRecognizer::ScanCardChains(const std::string &text, bool checksum_failures,
                                                           double confidence) const {
    // A candidate is a chain of digit groups joined by one separator (space,
    // dash or dot) that is the same throughout: 4111111111111111,
    // 4111 1111 1111 1111, 3782-822463-10005, 4111.1111.1111.1111.
    // A chain that continues a longer token (DE89 3704 ..., a decimal
    // 1.4111..., a phone number +4111...) is skipped. Inside a chain of
    // space-separated groups the first run of groups with 13-19 digits that
    // passes the Luhn checksum and carries a brand prefix is a card number
    // ("Ref 12 4111 1111 1111 1111").
    std::vector<PIIMatch> matches;
    const size_t n = text.size();
    size_t pos = 0;
    while (pos < n) {
        if (!IsAsciiDigitAt(text, pos)) {
            pos++;
            continue;
        }
        // Collect the chain of groups as [begin, end) byte ranges
        std::vector<std::pair<size_t, size_t>> groups;
        char separator = 0;
        size_t end = pos;
        while (true) {
            const size_t group_begin = end;
            while (IsAsciiDigitAt(text, end)) {
                end++;
            }
            groups.emplace_back(group_begin, end);
            if (end < n && (text[end] == ' ' || text[end] == '-' || text[end] == '.') &&
                (separator == 0 || text[end] == separator) && IsAsciiDigitAt(text, end + 1)) {
                separator = text[end];
                end++;
                continue;
            }
            break;
        }
        const size_t chain_begin = pos;
        pos = end;

        // The chain must stand on its own
        if (chain_begin > 0) {
            const char before = text[chain_begin - 1];
            if (IsAsciiWordAt(text, chain_begin - 1) || before == '+') {
                continue;
            }
            if ((before == '.' || before == ',' || before == '-' || before == '/') && chain_begin >= 2 &&
                IsAsciiDigitAt(text, chain_begin - 2)) {
                continue;
            }
        }
        if (IsAsciiWordAt(text, end)) {
            continue;
        }
        if (end < n && (text[end] == '.' || text[end] == ',' || text[end] == '-' || text[end] == '/') &&
            IsAsciiDigitAt(text, end + 1)) {
            continue;
        }
        if (groups.size() > CARD_MAX_CHAIN_GROUPS) {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: digit chain too long for a card number (offset=" + std::to_string(chain_begin) + ")";
            });
            continue;
        }

        // Search the runs of groups [first, last], longest first. Groups
        // joined by dashes or dots form one token ("4111111111111111-01"),
        // which is a card number only as a whole; space-separated groups can
        // hold a card number next to other figures.
        const bool whole_chain_only = separator == '-' || separator == '.';
        size_t first = 0;
        while (first < groups.size()) {
            bool found = false;
            for (size_t last = groups.size(); last-- > first;) {
                if (whole_chain_only && (first != 0 || last + 1 != groups.size())) {
                    continue;
                }
                std::string digits;
                bool shape_ok = true;
                for (size_t g = first; g <= last; ++g) {
                    const size_t len = groups[g].second - groups[g].first;
                    // Separated: a 4-digit first group, 3-6 digits in the
                    // middle groups, 1-6 in the last (4-4-4-4, 4-6-5, 4-4-4-4-3)
                    if (last > first && ((g == first && len != 4) || (g > first && g < last && (len < 3 || len > 6)) ||
                                         (g == last && len > 6))) {
                        shape_ok = false;
                        break;
                    }
                    digits.append(text, groups[g].first, len);
                }
                if (!shape_ok || digits.size() < 13 || digits.size() > 19) {
                    continue;
                }
                // checksum_failures (anofox_pii_require_checksum = false) looks
                // for the same branded chains whose Luhn checksum fails
                if (!HasCardBrandPrefix(digits) || LuhnCheck(digits) == checksum_failures) {
                    AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                        return "pii: card candidate failed Luhn or brand check (offset=" +
                               std::to_string(groups[first].first) + ", len=" + std::to_string(digits.size()) + ")";
                    });
                    continue;
                }
                const size_t start = groups[first].first;
                const size_t stop = groups[last].second;
                matches.emplace_back(type_, text.substr(start, stop - start), start, stop, confidence);
                first = last + 1;
                found = true;
                break;
            }
            if (!found) {
                first++;
            }
        }
    }
    return matches;
}

bool CreditCardRecognizer::HasCardBrandPrefix(const std::string &digits) {
    // IIN ranges and issued lengths of the card brands:
    // Visa 4 (13, 16, 19); Mastercard 51-55, 2221-2720 (16); Amex 34, 37 (15);
    // Discover 6011, 644-649, 65 (16-19); Maestro 5018, 5020, 5038, 5893,
    // 6304, 6759, 6761-6763 (12-19); JCB 3528-3589 (16-19); Diners Club
    // 300-305, 36, 38, 39 (14-19); UnionPay 62 (16-19)
    const size_t len = digits.size();
    if (len < 4) {
        return false;
    }
    const int p2 = std::stoi(digits.substr(0, 2));
    const int p3 = std::stoi(digits.substr(0, 3));
    const int p4 = std::stoi(digits.substr(0, 4));
    auto in = [](int value, int low, int high) { return value >= low && value <= high; };

    if (digits[0] == '4') {
        return len == 13 || len == 16 || len == 19;
    }
    if (in(p2, 51, 55) || in(p4, 2221, 2720)) {
        return len == 16;
    }
    if (p2 == 34 || p2 == 37) {
        return len == 15;
    }
    if (p4 == 6011 || in(p3, 644, 649) || p2 == 65) {
        return in(static_cast<int>(len), 16, 19);
    }
    if (p4 == 5018 || p4 == 5020 || p4 == 5038 || p4 == 5893 || p4 == 6304 || p4 == 6759 || in(p4, 6761, 6763)) {
        return in(static_cast<int>(len), 12, 19);
    }
    if (in(p4, 3528, 3589)) {
        return in(static_cast<int>(len), 16, 19);
    }
    if (in(p3, 300, 305) || p2 == 36 || p2 == 38 || p2 == 39) {
        return in(static_cast<int>(len), 14, 19);
    }
    if (p2 == 62) {
        return in(static_cast<int>(len), 16, 19);
    }
    return false;
}

bool CreditCardRecognizer::Validate(const std::string &text) const {
    return LuhnCheck(text);
}

bool CreditCardRecognizer::LuhnCheck(const std::string &digits) {
    // Extract only digits
    std::string clean;
    for (char c : digits) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            clean += c;
        }
    }

    if (clean.length() < 13 || clean.length() > 19) {
        return false;
    }

    // Luhn algorithm
    int sum = 0;
    bool alternate = false;
    for (int i = static_cast<int>(clean.length()) - 1; i >= 0; --i) {
        int digit = clean[i] - '0';
        if (alternate) {
            digit *= 2;
            if (digit > 9) {
                digit -= 9;
            }
        }
        sum += digit;
        alternate = !alternate;
    }
    return (sum % 10 == 0);
}

std::string CreditCardRecognizer::GetPartialMask(const std::string &text) const {
    // Extract digits only
    std::string clean;
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            clean += c;
        }
    }

    if (clean.length() < 8) {
        return Utf8Stars(text);
    }

    // Last 4 digits, plus the first 4 (issuer) from 16 digits on, so at most
    // half of the digits: 4111********1111, Amex ***********0005
    const size_t first = clean.length() >= 16 ? 4 : 0;
    return clean.substr(0, first) + std::string(clean.length() - first - 4, '*') +
           clean.substr(clean.length() - 4);
}

// ============================================================================
// US SSN Recognizer
// ============================================================================

USSSNRecognizer::USSSNRecognizer()
    : RegexRecognizer(
        PIIType::US_SSN,
        "US SSN",
        // Matches XXX-XX-XXXX or XXX XX XXXX. Bare 9-digit numbers are left
        // out: contract, order and claim numbers look the same. Validate
        // rejects the numbers that are never issued (area 000, 666, 9xx, ...).
        R"(\b\d{3}-\d{2}-\d{4}\b|\b\d{3} \d{2} \d{4}\b)"
    ) {}

USSSNRecognizer::~USSSNRecognizer() {}

bool USSSNRecognizer::Validate(const std::string &text) const {
    // Extract digits
    std::string digits;
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits += c;
        }
    }

    if (digits.length() != 9) {
        return false;
    }

    // Area number (first 3 digits) cannot be 000, 666, or 900-999
    int area = std::stoi(digits.substr(0, 3));
    if (area == 0 || area == 666 || area >= 900) {
        return false;
    }

    // Group number (middle 2 digits) cannot be 00
    int group = std::stoi(digits.substr(3, 2));
    if (group == 0) {
        return false;
    }

    // Serial number (last 4 digits) cannot be 0000
    int serial = std::stoi(digits.substr(5, 4));
    if (serial == 0) {
        return false;
    }

    return true;
}

std::string USSSNRecognizer::GetPartialMask(const std::string &text) const {
    // Show as ***-**-XXXX (last 4 digits)
    std::string digits;
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits += c;
        }
    }

    // Last 4 of 9 digits; fewer than 8 digits are no SSN, mask them all
    if (digits.length() < 8) {
        return "***-**-****";
    }

    return "***-**-" + digits.substr(digits.length() - 4);
}

// ============================================================================
// IBAN Recognizer
// ============================================================================

IBANRecognizer::IBANRecognizer()
    : RegexRecognizer(
        PIIType::IBAN,
        "IBAN",
        // 2 letters + 2 check digits, then groups of four alphanumerics and a
        // shorter last group. The groups are either all compact or all
        // separated by the same single space or dash (DE89 3704 0044 ...,
        // DE89-3704-0044-..., DE89370400440532013000): one alternative each,
        // because RE2 has no backreferences.
        R"(\b[A-Z]{2}[0-9]{2}[A-Z0-9]{8,31}\b)"
        R"(|\b[A-Z]{2}[0-9]{2}(?: [A-Z0-9]{4}){2,7}(?: [A-Z0-9]{1,3})?\b)"
        R"(|\b[A-Z]{2}[0-9]{2}(?:-[A-Z0-9]{4}){2,7}(?:-[A-Z0-9]{1,3})?\b)"
    ) {}

IBANRecognizer::~IBANRecognizer() {}

std::vector<PIIMatch> IBANRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    std::string_view match;
    for (size_t offset = 0; FindNextPIIMatch(*pattern_, text, offset, &match);) {
        const auto start = static_cast<size_t>(match.data() - text.data());
        std::string candidate(match);
        // The separator between the groups, '\0' for a compact IBAN
        const char separator =
            candidate.size() > 4 && (candidate[4] == ' ' || candidate[4] == '-') ? candidate[4] : '\0';

        // A grouped IBAN can be followed by a word that looks like one more
        // group ("AT61 1904 3002 3457 3201 und"). When the checksum fails,
        // drop trailing groups until it holds or too little is left.
        bool valid = Validate(candidate);
        while (!valid && separator != '\0') {
            auto cut = candidate.rfind(separator);
            if (cut == std::string::npos || cut < 4) {
                break;
            }
            candidate.resize(cut);
            valid = Validate(candidate);
        }
        if (valid) {
            matches.emplace_back(type_, candidate, start, start + candidate.size(), 1.0);
        } else {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: IBAN candidate failed validation (offset=" + std::to_string(start) +
                       ", len=" + std::to_string(match.size()) + ")";
            });
        }
    }

    // IBANs typed with irregular grouping ("DE89 37040044 0532013000",
    // "DE 89 370 400 440 532 013 000"): from a country code at the start of a
    // word, collect upper-case letters and digits across single spaces or
    // dashes until the length registered for the country is reached. The
    // value must end there (no letter or digit directly after it) and pass
    // the registered-length and MOD-97 checks, which keep random digit runs out.
    // The pattern matches are disjoint and in text order; `next_known` is
    // the first one that does not end before i
    const size_t pattern_count = matches.size();
    size_t next_known = 0;
    for (size_t i = 0; i + 4 <= text.size(); i++) {
        if (!std::isupper(static_cast<unsigned char>(text[i])) || !std::isupper(static_cast<unsigned char>(text[i + 1])) ||
            (i > 0 && std::isalnum(static_cast<unsigned char>(text[i - 1])))) {
            continue;
        }
        while (next_known < pattern_count && matches[next_known].end_pos <= i) {
            next_known++;
        }
        if (next_known < pattern_count && matches[next_known].start_pos <= i) {
            continue;
        }
        const size_t expected = RegisteredLength(text.substr(i, 2));
        if (expected == 0) {
            continue;
        }
        size_t length = 0;
        size_t pos = i;
        bool separated = false;  // a separator was seen
        while (pos < text.size() && length < expected) {
            const auto c = static_cast<unsigned char>(text[pos]);
            if (std::isdigit(c) || std::isupper(c)) {
                // Country code letters, then two check digits, then the BBAN
                if ((length < 2 && !std::isupper(c)) || (length >= 2 && length < 4 && !std::isdigit(c))) {
                    break;
                }
                length++;
                pos++;
            } else if ((c == ' ' || c == '-') && length > 0 && pos + 1 < text.size() &&
                       std::isalnum(static_cast<unsigned char>(text[pos + 1]))) {
                separated = true;
                pos++;
            } else {
                break;
            }
        }
        if (!separated || length != expected ||
            (pos < text.size() && std::isalnum(static_cast<unsigned char>(text[pos])))) {
            continue;
        }
        const std::string candidate = text.substr(i, pos - i);
        if (!Validate(candidate)) {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: irregularly grouped IBAN candidate failed validation (offset=" + std::to_string(i) +
                       ", len=" + std::to_string(candidate.size()) + ")";
            });
            continue;
        }
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: IBAN with irregular grouping (offset=" + std::to_string(i) +
                   ", len=" + std::to_string(candidate.size()) + ")";
        });
        matches.emplace_back(type_, candidate, i, pos, 1.0);
        i = pos - 1;
    }
    std::sort(matches.begin(), matches.end(),
              [](const PIIMatch &a, const PIIMatch &b) { return a.start_pos < b.start_pos; });
    return matches;
}

bool IBANRecognizer::Validate(const std::string &text) const {
    return IsValidIban(text);
}

bool IBANRecognizer::IsValidIban(const std::string &iban) {
    // MOD-97 alone accepts about 1 in 97 hex ids that start with two letters
    // (md5 digests, object ids); a real IBAN also has a registered country
    // code and exactly that country's length.
    if (!Mod97Check(iban)) {
        return false;
    }
    std::string country;
    size_t length = 0;
    for (char c : iban) {
        if (c == ' ' || c == '-') {
            continue;
        }
        if (country.size() < 2) {
            country += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        length++;
    }
    const size_t expected = RegisteredLength(country);
    if (expected == 0 || expected != length) {
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: IBAN candidate passes MOD-97 but has no registered country/length (len=" +
                   std::to_string(length) + ")";
        });
        return false;
    }
    return true;
}

bool IBANRecognizer::Mod97Check(const std::string &iban) {
    // Remove spaces and convert to uppercase
    std::string clean;
    for (char c : iban) {
        if (c != ' ' && c != '-') {
            clean += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
    }

    if (clean.length() < 15 || clean.length() > 34) {
        return false;
    }

    // Move first 4 characters to end
    std::string rearranged = clean.substr(4) + clean.substr(0, 4);

    // Convert letters to numbers (A=10, B=11, ..., Z=35)
    std::string numeric;
    for (char c : rearranged) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            numeric += c;
        } else if (std::isalpha(static_cast<unsigned char>(c))) {
            int value = c - 'A' + 10;
            numeric += std::to_string(value);
        }
    }

    // Calculate MOD 97 in chunks to avoid overflow
    int remainder = 0;
    for (size_t i = 0; i < numeric.length(); i += 7) {
        std::string chunk = std::to_string(remainder) + numeric.substr(i, 7);
        remainder = std::stoll(chunk) % 97;
    }

    return remainder == 1;
}

std::string IBANRecognizer::GetPartialMask(const std::string &text) const {
    // Show country code + check digits + masked: DE89***********
    std::string clean;
    for (char c : text) {
        if (c != ' ' && c != '-') {
            clean += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
    }

    if (clean.length() < 10) {
        return Utf8Stars(clean);
    }

    // Country code and check digits, plus up to 4 trailing characters while
    // at most half of the IBAN stays readable: DE89**************3000
    const size_t last = std::min<size_t>(4, clean.length() / 2 - 4);
    return clean.substr(0, 4) + std::string(clean.length() - 4 - last, '*') +
           clean.substr(clean.length() - last);
}

// ============================================================================
// German Tax ID Recognizer
// ============================================================================

DETaxIDRecognizer::DETaxIDRecognizer()
    : RegexRecognizer(
        PIIType::DE_TAX_ID,
        "German Tax ID",
        // 11 digits, optionally with spaces
        R"(\b[1-9]\d[\s]?\d{3}[\s]?\d{3}[\s]?\d{3}\b)"
    ) {}

DETaxIDRecognizer::~DETaxIDRecognizer() {}

bool DETaxIDRecognizer::Validate(const std::string &text) const {
    return ChecksumValidate(text);
}

bool DETaxIDRecognizer::ChecksumValidate(const std::string &digits) {
    // Extract only digits
    std::string clean;
    for (char c : digits) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            clean += c;
        }
    }

    if (clean.length() != 11) {
        return false;
    }

    // Issued numbers never start with 0
    if (clean[0] == '0') {
        return false;
    }

    // German Tax ID checksum validation
    // One digit must appear exactly 2 or 3 times, others exactly once
    std::vector<int> counts(10, 0);
    for (size_t i = 0; i < 10; ++i) {
        counts[clean[i] - '0']++;
    }

    int duplicates = 0;
    int triplicates = 0;
    for (int count : counts) {
        // No digit appears more than three times (1122222222x has one duplicate too)
        if (count > 3) {
            return false;
        }
        if (count == 2) duplicates++;
        if (count == 3) triplicates++;
    }

    // Must have either one duplicate or one triplicate (with one missing digit)
    if (!((duplicates == 1 && triplicates == 0) ||
          (duplicates == 0 && triplicates == 1))) {
        return false;
    }

    // Check digit calculation (simplified - full algorithm is more complex)
    // The 11th digit is a check digit
    int product = 10;
    for (size_t i = 0; i < 10; ++i) {
        int sum = ((clean[i] - '0') + product) % 10;
        if (sum == 0) sum = 10;
        product = (sum * 2) % 11;
    }

    int check_digit = (11 - product) % 10;
    return (clean[10] - '0') == check_digit;
}

std::string DETaxIDRecognizer::GetPartialMask(const std::string &text) const {
    // Show as **-***-***-XXX (last 3 digits)
    std::string digits;
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits += c;
        }
    }

    // Last 3 of 11 digits; fewer than 9 digits are masked completely
    if (digits.length() < 9) {
        return "**-***-***-***";
    }

    return "**-***-***-" + digits.substr(digits.length() - 3);
}

// ============================================================================
// IP Address Recognizer
// ============================================================================

IPAddressRecognizer::IPAddressRecognizer()
    : RegexRecognizer(
        PIIType::IP_ADDRESS,
        "IP Address",
        // IPv4; IPv6 is found by FindMatches
        R"(\b(?:(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.){3}(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\b)"
    ) {}

IPAddressRecognizer::~IPAddressRecognizer() {}

namespace {

bool IsHexDigitChar(char c) {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

bool IsValidIPv4(const std::string &text) {
    size_t octets = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t dot = std::min(text.find('.', pos), text.size());
        const std::string octet = text.substr(pos, dot - pos);
        if (octet.empty() || octet.size() > 3 ||
            !std::all_of(octet.begin(), octet.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }) ||
            std::stoi(octet) > 255) {
            return false;
        }
        octets++;
        pos = dot + 1;
    }
    return octets == 4;
}

// RFC 4291 text forms: eight groups of 1-4 hex digits, one "::" for a run of
// zero groups, and an IPv4 address in place of the last two groups
// (::ffff:192.0.2.1). Addresses without any decimal digit (cafe::beef, and
// C++ or Rust paths such as a::b) are not reported.
bool IsValidIPv6(const std::string &text) {
    if (text.size() < 3 || text.find(":::") != std::string::npos ||
        std::none_of(text.begin(), text.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        return false;
    }
    const size_t compressed = text.find("::");
    if (compressed != std::string::npos && text.find("::", compressed + 1) != std::string::npos) {
        return false;
    }
    std::vector<std::string> parts;
    auto split = [&parts](const std::string &side) {
        if (side.empty()) {
            return;
        }
        size_t pos = 0;
        while (pos <= side.size()) {
            const size_t colon = std::min(side.find(':', pos), side.size());
            parts.push_back(side.substr(pos, colon - pos));
            pos = colon + 1;
        }
    };
    if (compressed == std::string::npos) {
        split(text);
    } else {
        split(text.substr(0, compressed));
        split(text.substr(compressed + 2));
    }
    size_t group_count = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto &part = parts[i];
        if (part.find('.') != std::string::npos) {
            if (i + 1 != parts.size() || !IsValidIPv4(part)) {
                return false;
            }
            group_count += 2;
            continue;
        }
        if (part.empty() || part.size() > 4 || !std::all_of(part.begin(), part.end(), IsHexDigitChar)) {
            return false;
        }
        group_count++;
    }
    return compressed == std::string::npos ? group_count == 8 : (group_count >= 1 && group_count <= 7);
}

} // namespace

std::vector<PIIMatch> IPAddressRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> ipv6_matches;
    const size_t n = text.size();
    auto is_ipv6_char = [&text](size_t pos) {
        return IsHexDigitChar(text[pos]) || text[pos] == ':' || text[pos] == '.';
    };
    size_t pos = 0;
    while (pos < n) {
        if (!is_ipv6_char(pos)) {
            pos++;
            continue;
        }
        size_t begin = pos;
        size_t end = pos;
        while (end < n && is_ipv6_char(end)) {
            end++;
        }
        pos = end;
        if (std::count(text.begin() + static_cast<std::ptrdiff_t>(begin), text.begin() + static_cast<std::ptrdiff_t>(end), ':') < 2) {
            continue;
        }
        // A label colon or sentence punctuation around the address is not
        // part of it ("IP:2001:db8::1.", "2001:db8::1: unreachable")
        if (text[begin] == ':' && (begin + 1 >= end || text[begin + 1] != ':')) {
            begin++;
        } else if (begin > 0 && IsAsciiWordAt(text, begin - 1)) {
            continue;
        }
        while (end > begin && text[end - 1] == '.') {
            end--;
        }
        if (end - begin >= 2 && text[end - 1] == ':' && text[end - 2] != ':') {
            end--;
        }
        if (IsAsciiWordAt(text, pos) && text[pos] != '%') {
            continue;
        }
        std::string candidate = text.substr(begin, end - begin);
        if (!IsValidIPv6(candidate)) {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: IPv6 candidate rejected (offset=" + std::to_string(begin) +
                       ", len=" + std::to_string(candidate.size()) + ")";
            });
            continue;
        }
        // Zone index of a link-local address: fe80::1%eth0
        if (end == pos && end < n && text[end] == '%') {
            size_t zone_end = end + 1;
            while (zone_end < n && (IsAsciiWordAt(text, zone_end) || text[zone_end] == '-' || text[zone_end] == '.')) {
                zone_end++;
            }
            if (zone_end > end + 1) {
                end = zone_end;
                pos = zone_end;
            }
        }
        ipv6_matches.emplace_back(type_, text.substr(begin, end - begin), begin, end, 1.0);
    }

    // IPv4, except the IPv4 tail of an IPv6 address (::ffff:192.0.2.1)
    std::vector<PIIMatch> matches;
    for (auto &match : RegexRecognizer::FindMatches(text)) {
        const bool inside_ipv6 = std::any_of(ipv6_matches.begin(), ipv6_matches.end(), [&match](const PIIMatch &v6) {
            return match.start_pos < v6.end_pos && v6.start_pos < match.end_pos;
        });
        if (!inside_ipv6) {
            matches.push_back(std::move(match));
        }
    }
    matches.insert(matches.end(), ipv6_matches.begin(), ipv6_matches.end());
    std::sort(matches.begin(), matches.end(),
              [](const PIIMatch &a, const PIIMatch &b) { return a.start_pos < b.start_pos; });
    return matches;
}

std::string IPAddressRecognizer::GetPartialMask(const std::string &text) const {
    // For IPv4: show first octet, mask rest: 192.***.***.**
    auto dot_pos = text.find('.');
    if (dot_pos != std::string::npos && dot_pos < text.length()) {
        return text.substr(0, dot_pos + 1) + "***.***.**";
    }
    // IPv6: show first group
    auto colon_pos = text.find(':');
    if (colon_pos != std::string::npos) {
        return text.substr(0, colon_pos + 1) + "****:****:****:****:****:****:****";
    }
    return std::string(text.length(), '*');
}

// ============================================================================
// URL Recognizer
// ============================================================================

URLRecognizer::URLRecognizer()
    : RegexRecognizer(
        PIIType::URL,
        "URL",
        // Only the scheme: FindMatches extends the match over the rest of the URL in a loop
        R"(\b(?:https?|ftps?)://)"
    ) {}

URLRecognizer::~URLRecognizer() {}

std::vector<PIIMatch> URLRecognizer::FindMatches(const std::string &text) const {
    // Characters a URL cannot contain; the URL ends before the first of them
    auto ends_url = [](unsigned char c) {
        return std::isspace(c) || c == '<' || c == '>' || c == '"' || c == '{' || c == '}' || c == '|' ||
               c == '\\' || c == '^' || c == '[' || c == ']' || c == '`';
    };
    // The match ends on a word character, as the former trailing \b did
    auto is_word = [](unsigned char c) { return std::isalnum(c) || c == '_'; };

    std::vector<PIIMatch> matches;
    std::string_view scheme;
    for (size_t offset = 0; FindNextPIIMatch(*pattern_, text, offset, &scheme);) {
        const auto start = static_cast<size_t>(scheme.data() - text.data());
        const size_t body = start + scheme.size();
        size_t stop = body;
        while (stop < text.size() && !ends_url(static_cast<unsigned char>(text[stop]))) {
            stop++;
        }
        while (stop > body && !is_word(static_cast<unsigned char>(text[stop - 1]))) {
            stop--;
        }
        if (stop > body) {
            std::string matched_text = text.substr(start, stop - start);
            if (Validate(matched_text)) {
                matches.emplace_back(type_, matched_text, start, stop, 1.0);
            }
        }
        // Continue after the URL (a scheme inside its query belongs to it), or after the scheme
        offset = (std::max)(stop, body);
    }
    return matches;
}

std::string URLRecognizer::GetPartialMask(const std::string &text) const {
    // Keep the scheme and the top-level domain; mask every other host label
    // and replace path, query and fragment with "/***":
    // https://crm.example.com/customers/4711 -> https://***.*******.com/***
    // (a host such as anna-schmidt.blog can name a person)
    size_t protocol_end = text.find("://");
    if (protocol_end == std::string::npos) {
        return Utf8Stars(text);
    }

    const size_t host_start = protocol_end + 3;
    size_t host_end = text.find_first_of("/?#", host_start);
    const bool has_path = host_end != std::string::npos;
    if (!has_path) {
        host_end = text.size();
    }
    const std::string host = text.substr(host_start, host_end - host_start);

    // The TLD stays readable when it is letters only (no port, no IP octet)
    size_t tld_start = host.rfind('.');
    if (tld_start != std::string::npos) {
        const std::string tld = host.substr(tld_start + 1);
        const bool letters_only = !tld.empty() && std::all_of(tld.begin(), tld.end(), [](char c) {
            return std::isalpha(static_cast<unsigned char>(c));
        });
        if (!letters_only) {
            tld_start = std::string::npos;
        }
    }

    std::string masked_host;
    const std::string_view masked_part = std::string_view(host).substr(0, tld_start == std::string::npos ? host.size() : tld_start);
    size_t label_start = 0;
    while (label_start <= masked_part.size()) {
        size_t dot = masked_part.find('.', label_start);
        if (dot == std::string_view::npos) {
            dot = masked_part.size();
        }
        masked_host += Utf8Stars(masked_part.substr(label_start, dot - label_start));
        if (dot < masked_part.size()) {
            masked_host += '.';
        }
        label_start = dot + 1;
    }
    if (tld_start != std::string::npos) {
        masked_host += host.substr(tld_start);
    }

    return text.substr(0, host_start) + masked_host + (has_path ? "/***" : "");
}

// ============================================================================
// Email Recognizer
// ============================================================================

namespace {

// Email pattern with non-ASCII letters (jörg, müller, weiß, пётр).
// The pattern matches bytes (RE2 in Latin-1 mode), so such a letter is a UTF-8
// sequence: a lead byte C3-DF, E1 or E3-EF and one or two continuation bytes.
// C2 and E2 are left out so NBSP, quotes and dashes (« » „ “ –) around an
// address stay outside it. The pattern lists both cases and is case-sensitive:
// Latin-1 case folding would add other lead bytes (F0-FE) to the class.
// The local part and each domain label start with a letter or digit, labels
// also end with one. The local part has at most 64 characters and a label at
// most 63 (RFC 5321); the bounds keep every match attempt short.
std::string BuildEmailPattern() {
    const std::string utf8_letter = R"([\xC3-\xDF\xE1\xE3-\xEF][\x80-\xBF]{1,2})";
    const std::string alnum = "(?:[A-Za-z0-9]|" + utf8_letter + ")";
    const std::string label = alnum + "(?:(?:[A-Za-z0-9-]|" + utf8_letter + "){0,61}" + alnum + ")?";
    const std::string local = alnum + "(?:[A-Za-z0-9.!#$%&'*+/=?^_`{|}~-]|" + utf8_letter + "){0,63}";
    return local + "@" + label + R"((?:\.)" + label + ")*";
}

// Bytes that can be part of a local part when scanning back from the '@': the
// ASCII characters of the pattern and the bytes of the non-ASCII letters it
// accepts. The URL delimiters '/', '?', '#', '&' and '=' end the local part
// although RFC 5322 allows them: in practice they separate an address from
// the path or query before it ("/users/anna@corp.com",
// "?email=max@web.de&id=7"), and an address that absorbed them would be
// reported, hashed and masked as "email=max@web.de".
bool IsEmailLocalByte(unsigned char c) {
    if (c >= 0x80) {
        return c <= 0xBF || (c >= 0xC3 && c <= 0xDF) || c == 0xE1 || (c >= 0xE3 && c <= 0xEF);
    }
    return std::isalnum(c) || std::strchr(".!$%'*+^_`{|}~-", c) != nullptr;
}

// A byte that can start the local part: an ASCII letter or digit, or the lead
// byte of an accepted non-ASCII letter.
bool IsEmailAlnumStart(unsigned char c) {
    return std::isalnum(c) || (c >= 0xC3 && c <= 0xDF) || c == 0xE1 || (c >= 0xE3 && c <= 0xEF);
}

// Upper bound of the bytes an address can span after its '@': 253 characters
// of domain, of which non-ASCII letters take up to three bytes.
constexpr size_t EMAIL_DOMAIN_MAX_BYTES = 3 * 253;

} // namespace

EmailRecognizer::EmailRecognizer()
    : RegexRecognizer(
        PIIType::EMAIL,
        "Email",
        BuildEmailPattern(),
        true,  // case_sensitive
        true   // latin1_bytes
    ) {}

std::vector<PIIMatch> EmailRecognizer::FindMatches(const std::string &text) const {
    // Every address contains an '@', so the pattern only runs where there is
    // one and never scans long tokens such as base64 attachments.
    // The local part is the run of local-part bytes before the '@', starting
    // at its first letter or digit (the start the leftmost match would pick).
    // Runs of different '@' do not overlap, so the backward scans are linear
    // in total; the match itself is bounded by the pattern.
    std::vector<PIIMatch> matches;
    size_t consumed = 0;  // Bytes before this belong to an earlier match or '@'
    for (size_t at = text.find('@'); at != std::string::npos; at = text.find('@', at + 1)) {
        size_t start = at;
        while (start > consumed && IsEmailLocalByte(static_cast<unsigned char>(text[start - 1]))) {
            start--;
        }
        while (start < at && !IsEmailAlnumStart(static_cast<unsigned char>(text[start]))) {
            start++;
        }
        if (start == at) {
            consumed = at + 1;
            continue;
        }
        const size_t window_end = std::min(text.size(), at + 1 + EMAIL_DOMAIN_MAX_BYTES);
        const duckdb_re2::StringPiece window(text.data() + start, window_end - start);
        duckdb_re2::StringPiece match;
        if (!pattern_->Match(window, 0, window.size(), duckdb_re2::RE2::ANCHOR_START, &match, 1)) {
            // E.g. a local part over 64 characters or no domain after the '@'
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: no email address around '@' (offset=" + std::to_string(at) + ")";
            });
            consumed = at + 1;
            continue;
        }
        const size_t stop = start + match.size();
        matches.emplace_back(type_, text.substr(start, stop - start), start, stop, 1.0);
        consumed = stop;
        at = stop - 1;
    }
    return matches;
}

EmailRecognizer::~EmailRecognizer() {}

std::string EmailRecognizer::GetPartialMask(const std::string &text) const {
    // Keep the first character of the local part and the top-level domain;
    // every other character becomes '*' (dots between domain labels stay):
    // jane.doe@acme-corp.com -> j*******@*********.com, ab@cd.de -> a*@**.de.
    // The domain is masked too: a company or personal domain identifies the
    // person as well as the local part does. Characters are code points.
    auto at_pos = text.rfind('@');
    if (at_pos == std::string::npos) {
        return Utf8Stars(text);
    }

    const std::string local = text.substr(0, at_pos);
    const std::string domain = text.substr(at_pos + 1);
    const size_t local_length = Utf8Length(local);
    std::string masked = local_length >= 2 ? Utf8Prefix(local, 1) + std::string(local_length - 1, '*')
                                           : std::string(local_length, '*');
    masked += '@';

    const size_t tld_start = domain.rfind('.');
    size_t label_start = 0;
    while (true) {
        size_t dot = domain.find('.', label_start);
        if (dot == std::string::npos) {
            break;
        }
        masked += Utf8Stars(std::string_view(domain).substr(label_start, dot - label_start)) + ".";
        label_start = dot + 1;
    }
    if (tld_start == std::string::npos) {
        masked += Utf8Stars(domain);
    } else {
        masked += domain.substr(tld_start + 1);
    }
    return masked;
}

// ============================================================================
// Identifiers that look like keys or MAC addresses
// ============================================================================

namespace {

bool IsHexRun(const std::string &text, size_t pos, size_t count) {
    if (pos + count > text.size()) {
        return false;
    }
    return std::all_of(text.begin() + static_cast<std::ptrdiff_t>(pos),
                       text.begin() + static_cast<std::ptrdiff_t>(pos + count),
                       [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

// A canonical 8-4-4-4-12 UUID starting at pos (any case)
bool IsUuidAt(const std::string &text, size_t pos) {
    static constexpr size_t GROUPS[] = {8, 4, 4, 4, 12};
    size_t i = pos;
    for (size_t g = 0; g < 5; g++) {
        if (g > 0) {
            if (i >= text.size() || text[i] != '-') {
                return false;
            }
            i++;
        }
        if (!IsHexRun(text, i, GROUPS[g])) {
            return false;
        }
        i += GROUPS[g];
    }
    return true;
}

// A UUID, or a md5/sha1/sha256 hex digest (32, 40 or 64 hex characters in
// one case). These identify records and files; they are no secrets.
bool IsUuidOrHexDigest(const std::string &text) {
    if (text.size() == 36 && IsUuidAt(text, 0)) {
        return true;
    }
    if ((text.size() != 32 && text.size() != 40 && text.size() != 64) || !IsHexRun(text, 0, text.size())) {
        return false;
    }
    const bool has_lower = std::any_of(text.begin(), text.end(), [](char c) { return c >= 'a' && c <= 'f'; });
    const bool has_upper = std::any_of(text.begin(), text.end(), [](char c) { return c >= 'A' && c <= 'F'; });
    return !(has_lower && has_upper);
}

} // namespace

// ============================================================================
// MAC Address Recognizer
// ============================================================================

MACAddressRecognizer::MACAddressRecognizer()
    : RegexRecognizer(
        PIIType::MAC_ADDRESS,
        "MAC Address",
        // Matches: XX:XX:XX:XX:XX:XX, XX-XX-XX-XX-XX-XX, XXXX.XXXX.XXXX, XXXXXXXXXXXX.
        // FindMatches drops the dotted and bare candidates that are other
        // numbers (IsOtherIdentifier).
        R"(\b(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\b)"
        R"(|\b(?:[0-9A-Fa-f]{4}\.){2}[0-9A-Fa-f]{4}\b)"
        R"(|\b[0-9A-Fa-f]{12}\b)"
    ) {}

MACAddressRecognizer::~MACAddressRecognizer() {
    (void)type_;
}

namespace {

// Whether a candidate in the dotted (XXXX.XXXX.XXXX) or bare (XXXXXXXXXXXX)
// form is another identifier; `reason` names it for the trace.
bool IsOtherIdentifier(const std::string &text, const PIIMatch &match, const char *&reason) {
    const auto &value = match.matched_text;
    const bool dotted = value.size() == 14 && value[4] == '.';
    const bool bare = value.size() == 12;
    if (!dotted && !bare) {
        return false;
    }
    // Digit-only groups are card, account or reference numbers
    // (4111.1111.1111.1111), a bare run of digits a phone or order number
    // (the digits of +491711234567)
    if (std::none_of(value.begin(), value.end(), [](char c) { return std::isalpha(static_cast<unsigned char>(c)); })) {
        reason = "no hex letter";
        return true;
    }
    if (dotted) {
        // "aabb.ccdd.eeff.0011" has four groups, no MAC has
        const bool group_before = match.start_pos >= 2 && text[match.start_pos - 1] == '.' &&
                                  IsHexDigitChar(text[match.start_pos - 2]);
        const bool group_after = match.end_pos + 1 < text.size() && text[match.end_pos] == '.' &&
                                 IsHexDigitChar(text[match.end_pos + 1]);
        reason = "more than three dotted groups";
        return group_before || group_after;
    }
    auto digits_at = [&value](size_t begin, size_t end) {
        return std::all_of(value.begin() + static_cast<std::ptrdiff_t>(begin),
                           value.begin() + static_cast<std::ptrdiff_t>(end),
                           [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
    };
    if (std::none_of(value.begin(), value.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        reason = "no digit";
        return true;
    }
    // The body of a Dutch VAT number: 9 digits, B, 2 digits (NL 004495445B01)
    if (digits_at(0, 9) && (value[9] == 'B' || value[9] == 'b') && digits_at(10, 12)) {
        reason = "Dutch VAT number";
        return true;
    }
    // The last group of a UUID ("9531985d-5d9d-49f8-9818-e811892f902b")
    reason = "last group of a UUID";
    return match.start_pos >= 24 && IsUuidAt(text, match.start_pos - 24);
}

} // namespace

std::vector<PIIMatch> MACAddressRecognizer::FindMatches(const std::string &text) const {
    auto matches = RegexRecognizer::FindMatches(text);
    matches.erase(std::remove_if(matches.begin(), matches.end(),
                                 [&text](const PIIMatch &match) {
                                     const char *reason = "";
                                     if (!IsOtherIdentifier(text, match, reason)) {
                                         return false;
                                     }
                                     AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                                         return "pii: MAC candidate rejected (offset=" +
                                                std::to_string(match.start_pos) + ", reason=" + reason + ")";
                                     });
                                     return true;
                                 }),
                  matches.end());
    return matches;
}

std::string MACAddressRecognizer::GetPartialMask(const std::string &text) const {
    // Show first octet (manufacturer OUI), mask rest
    // Detect separator style
    if (text.find(':') != std::string::npos) {
        // XX:XX:XX:XX:XX:XX -> XX:XX:**:**:**:**
        if (text.length() >= 8) {
            return text.substr(0, 5) + ":**:**:**:**";
        }
    } else if (text.find('-') != std::string::npos) {
        // XX-XX-XX-XX-XX-XX -> XX-XX-**-**-**-**
        if (text.length() >= 8) {
            return text.substr(0, 5) + "-**-**-**-**";
        }
    } else if (text.find('.') != std::string::npos) {
        // XXXX.XXXX.XXXX -> XXXX.****.****
        if (text.length() >= 4) {
            return text.substr(0, 4) + ".****.****";
        }
    } else {
        // XXXXXXXXXXXX -> XXXX********
        if (text.length() >= 4) {
            return text.substr(0, 4) + std::string(text.length() - 4, '*');
        }
    }
    return std::string(text.length(), '*');
}

// ============================================================================
// UK NINO Recognizer
// ============================================================================

UKNINORecognizer::UKNINORecognizer()
    : RegexRecognizer(
        PIIType::UK_NINO,
        "UK National Insurance Number",
        // Matches: AB123456C or AB 12 34 56 C (with optional spaces)
        R"(\b[A-CEGHJ-PR-TW-Z][A-CEGHJ-NPR-TW-Z]\s?\d{2}\s?\d{2}\s?\d{2}\s?[A-D]\b)"
    ) {}

UKNINORecognizer::~UKNINORecognizer() {
    (void)type_;
}

bool UKNINORecognizer::Validate(const std::string &text) const {
    // Remove spaces and uppercase
    std::string clean;
    for (char c : text) {
        if (c != ' ') {
            clean += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
    }

    if (clean.length() != 9) return false;

    // Extract prefix (first 2 chars)
    std::string prefix = clean.substr(0, 2);

    // Forbidden prefixes
    static const std::vector<std::string> forbidden = {
        "BG", "GB", "NK", "KN", "TN", "NT", "ZZ"
    };
    for (const auto &fb : forbidden) {
        if (prefix == fb) return false;
    }

    // Suffix must be A, B, C, or D
    char suffix = clean[8];
    if (suffix != 'A' && suffix != 'B' && suffix != 'C' && suffix != 'D') {
        return false;
    }

    return true;
}

std::string UKNINORecognizer::GetPartialMask(const std::string &text) const {
    // Remove spaces and uppercase
    std::string clean;
    for (char c : text) {
        if (c != ' ') {
            clean += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
    }

    if (clean.length() < 9) {
        return "** ** ** ** *";
    }

    // Show first 2 and last 1: AB ** ** ** C
    return clean.substr(0, 2) + " ** ** ** " + clean.substr(8, 1);
}

// ============================================================================
// US Passport Recognizer
// ============================================================================

USPassportRecognizer::USPassportRecognizer()
    : RegexRecognizer(
        PIIType::US_PASSPORT,
        "US Passport",
        // Matches 1 letter + 8 digits. Bare 9-digit passport numbers are not
        // matched: without a checksum they are indistinguishable from any
        // other 9-digit reference number.
        R"(\b[A-Z]\d{8}\b)"
    ) {}

USPassportRecognizer::~USPassportRecognizer() {
    (void)type_;
}

std::string USPassportRecognizer::GetPartialMask(const std::string &text) const {
    // Show first character (the letter), mask the digits
    const size_t length = Utf8Length(text);
    if (length <= PARTIAL_SHORT_WORD) {
        return std::string(length, '*');
    }
    return Utf8Prefix(text, 1) + std::string(length - 1, '*');
}

// ============================================================================
// Phone Recognizer (pattern-based, lightweight)
// ============================================================================

PhoneRecognizer::PhoneRecognizer()
    : RegexRecognizer(
        PIIType::PHONE,
        "Phone Number",
        // Group 1: a number that starts at the beginning of the text or after
        // any character that is no letter, digit or '+' (whitespace, quotes,
        // '=', ',', '>', '|', '/', ...; RE2 has no lookaround, so that
        // character is consumed and FindMatches reports group 1 only). This
        // covers JSON values, CSV fields, HTML cells and "tel=+49...":
        // - international: +CC or 00CC followed by a separator or "(", then
        //   up to six digit groups or a parenthesised group such as "(0)",
        //   "(415)": +49 (0) 221 4711-0, +491711234567, 0049(0)171-2345678
        // - compact 00CC...: 00491712345678 (Validate() requires the phone
        //   module to accept it, so order numbers stay unmatched)
        // - national: an area code 0XX..0XXXXX, compact numbers are not
        //   matched; "(089) 123 456 78", "0171 1234567", "089/12345678",
        //   "089 / 12345678", "089-123456-78"
        // The number must end at the end of text or at a character that is no
        // letter, digit or '+' ("</td>", '"', '&', ...). The pattern consumes
        // that character too; FindMatches goes on right behind the number, so
        // it can also be the character before the next one.
        // Group 2: a US/NANP number without "+", at the same boundaries:
        // dashes only with an optional country code 1 ("212-555-0123",
        // "1-212-555-0123") or a parenthesised area code after the country
        // code 1 ("1 (212) 555-0123"). Area code and exchange start with 2-9,
        // as in every NANP number, so dates (2026-10-31), ZIP+4 (10001-1234),
        // SSNs (123-45-6789) and invoice numbers keep their shape apart.
        // Group 3: US style (555) 123-4567 anywhere.
        // Dots are no separator in national numbers so dates (25.10.2026),
        // amounts and version strings stay unmatched; Validate() checks the
        // digit count.
        R"((?:^|[^A-Za-z0-9+]))"
        R"((?:(\+\d{1,3}(?:[ \-./]?\(\d{1,4}\)|[ \-./]?\d{1,5}){1,6})"
        R"(|00[1-9]\d{0,2}(?:[ \-./]?\(\d{1,4}\)|[ \-./]\d{1,5})(?:[ \-./]?\(\d{1,4}\)|[ \-./]?\d{1,5}){0,5})"
        R"(|00[1-9]\d{6,13})"
        R"(|(?:\(0[1-9]\d{1,4}\) ?|0[1-9]\d{1,4}(?: ?/ ?|[ \-]))\d{2,8}(?:[ \-/]\d{1,8}){0,3}))"
        R"(|(1[ \-]?\([2-9]\d{2}\)[ \-.]?[2-9]\d{2}[ \-.]?\d{4}|(?:1-)?[2-9]\d{2}-[2-9]\d{2}-\d{4})))"
        R"((?:$|[^A-Za-z0-9+]))"
        R"(|(\(\d{3}\)[\s\-\.]?\d{3}[\s\-\.]?\d{4}))"
    ) {}

PhoneRecognizer::~PhoneRecognizer() {
    (void)type_;
}

namespace {

bool IsAsciiDigitChar(char c) {
    return c >= '0' && c <= '9';
}

bool IsAsciiAlnumChar(char c) {
    return IsAsciiDigitChar(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

// Whether the lower-case ASCII `word` stands at text[pos], ignoring ASCII case
bool HasWordAt(const std::string &text, size_t pos, std::string_view word) {
    if (pos > text.size() || text.size() - pos < word.size()) {
        return false;
    }
    for (size_t i = 0; i < word.size(); ++i) {
        const char c = text[pos + i];
        if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != word[i]) {
            return false;
        }
    }
    return true;
}

size_t SkipWhitespace(const std::string &text, size_t pos) {
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) {
        ++pos;
    }
    return pos;
}

// Byte length of the phone keyword at text[pos], 0 when none stands there. The
// longest keyword wins: what follows a shorter one ("tel" in "telefon") is
// never a label or a number.
size_t PhoneKeywordLength(const std::string &text, size_t pos) {
    static constexpr std::array<std::string_view, 16> KEYWORDS = {
        {"telefonnummer", "mobiltelefon", "mobilnummer", "handynummer", "telefon", "telefax", "tel.-nr", "tel.nr",
         "mobile", "mobil", "handy", "phone", "cell", "tel", "fon", "fax"}};
    for (const auto keyword : KEYWORDS) {
        if (HasWordAt(text, pos, keyword)) {
            return keyword.size();
        }
    }
    return 0;
}

// The position after an optional label of a phone keyword: ".", "-Nr", "Nr.",
// " no.", " number"; `pos` when there is none
size_t SkipPhoneLabel(const std::string &text, size_t pos) {
    if (HasWordAt(text, pos, ".")) {
        return pos + 1;
    }
    const auto skip_dot = [&text](size_t end) { return HasWordAt(text, end, ".") ? end + 1 : end; };
    const size_t nr = HasWordAt(text, pos, "-") ? pos + 1 : pos;
    if (HasWordAt(text, nr, "nr")) {
        return skip_dot(nr + 2);
    }
    const size_t word = SkipWhitespace(text, pos);
    if (word > pos && HasWordAt(text, word, "number")) {
        return word + 6;
    }
    if (word > pos && HasWordAt(text, word, "no")) {
        return skip_dot(word + 2);
    }
    return pos;
}

// The [start, end) spans of compact national numbers (0, then 1-9, 7 to 15
// digits in all) right after a phone keyword that starts a word. Ignoring case,
// and with any whitespace for "_", this is the pattern
//   (^|[^A-Za-z0-9])KEYWORD([.]|-?nr[.]?|_+no[.]?|_+number)?_*:?_*(0[1-9][0-9]{5,13})(?![0-9A-Za-z])
// in one pass over the text, also for "Tel" before a long run of spaces.
std::vector<std::pair<size_t, size_t>> FindKeywordPhoneNumbers(const std::string &text) {
    constexpr size_t MIN_DIGITS = 7;
    constexpr size_t MAX_DIGITS = 15;
    std::vector<std::pair<size_t, size_t>> numbers;
    size_t pos = 0;
    while (pos < text.size()) {
        const bool word_start = pos == 0 || !IsAsciiAlnumChar(text[pos - 1]);
        const size_t keyword = word_start ? PhoneKeywordLength(text, pos) : 0;
        if (keyword == 0) {
            ++pos;
            continue;
        }
        size_t start = SkipWhitespace(text, SkipPhoneLabel(text, pos + keyword));
        if (HasWordAt(text, start, ":")) {
            start = SkipWhitespace(text, start + 1);
        }
        size_t end = start;
        while (end < text.size() && end - start <= MAX_DIGITS && IsAsciiDigitChar(text[end])) {
            ++end;
        }
        const size_t digits = end - start;
        const bool is_number = digits >= MIN_DIGITS && digits <= MAX_DIGITS && text[start] == '0' &&
                               text[start + 1] != '0' && (end == text.size() || !IsAsciiAlnumChar(text[end]));
        if (is_number) {
            numbers.emplace_back(start, end);
        }
        // Go on behind the label and the whitespace: no keyword starts inside
        // them, and a long run of spaces is not read again
        pos = is_number ? end : start;
    }
    return numbers;
}

} // namespace

std::vector<PIIMatch> PhoneRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    std::array<std::string_view, 4> groups;
    for (size_t offset = 0; FindNextPIIMatch(*pattern_, text, offset, groups.data(), groups.size());) {
        const size_t group = groups[1].data() ? 1 : (groups[2].data() ? 2 : 3);
        if (groups[group].empty()) {
            continue;
        }
        // Groups 1 and 2 stand at a token boundary; group 3 (555) 123-4567 anywhere
        const bool bounded = group == 1 || group == 2;
        const auto start = static_cast<size_t>(groups[group].data() - text.data());
        const std::string number(groups[group]);
        // Go on right behind the number: the boundary character after it can
        // also be the one before the next number ("+49 30 1234567,+49 ...")
        offset = start + number.size();

        // A number without "+" right after a digit and a separator (space,
        // '/', '.') continues a longer digit sequence, e.g. the
        // "0044 0532 0130 00" groups of an IBAN. A dash joins it to any
        // letter or digit before ("20261027-0001", the groups of a UUID).
        if (bounded && number[0] != '+' && start >= 2) {
            const auto before = static_cast<unsigned char>(text[start - 1]);
            const auto previous = static_cast<unsigned char>(text[start - 2]);
            const bool continues = (before == '-' && std::isalnum(previous)) ||
                                   ((std::isspace(before) || before == '/' || before == '.') && std::isdigit(previous));
            if (continues) {
                AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                    return "pii: phone candidate continues a digit sequence (offset=" + std::to_string(start) +
                           ", len=" + std::to_string(number.size()) + ")";
                });
                continue;
            }
        }
        // Likewise a dash right after the number that leads on to letters or
        // digits ("0123-4567-8901-abcdef...") makes it part of a longer token
        const size_t stop = start + number.size();
        if (bounded && stop + 1 < text.size() && text[stop] == '-' &&
            std::isalnum(static_cast<unsigned char>(text[stop + 1]))) {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: phone candidate continues into a longer token (offset=" + std::to_string(start) +
                       ", len=" + std::to_string(number.size()) + ")";
            });
            continue;
        }
        // A NANP number without "+" is validated as the +1 number it is, so
        // deep validation judges it for the US whatever the default region
        std::string validated = number;
        if (group == 2) {
            std::string digits;
            for (char c : number) {
                if (std::isdigit(static_cast<unsigned char>(c))) {
                    digits += c;
                }
            }
            validated = "+1 " + digits.substr(digits.size() - 10);
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: NANP phone candidate validated as a +1 number (offset=" + std::to_string(start) +
                       ", len=" + std::to_string(number.size()) + ")";
            });
        }
        if (Validate(validated)) {
            matches.emplace_back(type_, number, start, start + number.size(), 1.0);
        }
    }

    // A compact national number ("01701234567") has the shape of an order or
    // claim number, so it is matched only right after a phone keyword:
    // "Tel 0170...", "Tel.: 0170...", "Telefon: 0221...", "Mobil", "Handy",
    // "phone". The keyword is a whole word ("Hotel", "Telefonat" do not count)
    // and only ':', '.', a "-Nr." / "no." label and spaces may stand between.
    // The main pattern's matches are disjoint and in text order: the first one
    // ending after a keyword number's start is the only one it can overlap
    const size_t main_count = matches.size();
    for (const auto &span : FindKeywordPhoneNumbers(text)) {
        const size_t start = span.first;
        const size_t stop = span.second;
        const std::string number = text.substr(start, stop - start);
        // Skip numbers the main pattern found already (it never matches a compact one, but a
        // number inside a longer match must not be reported twice)
        const auto main_end = matches.begin() + static_cast<std::ptrdiff_t>(main_count);
        const auto candidate = std::partition_point(matches.begin(), main_end,
                                                    [start](const PIIMatch &m) { return m.end_pos <= start; });
        const bool known = candidate != main_end && candidate->start_pos < stop;
        if (known || !Validate(number)) {
            continue;
        }
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: compact phone number after a phone keyword (offset=" + std::to_string(start) +
                   ", len=" + std::to_string(number.size()) + ")";
        });
        matches.emplace_back(type_, number, start, stop, 1.0);
    }
    std::sort(matches.begin(), matches.end(),
              [](const PIIMatch &a, const PIIMatch &b) { return a.start_pos < b.start_pos; });
    return matches;
}

bool PhoneRecognizer::Validate(const std::string &text) const {
    // E.164 numbers have at most 15 digits; fewer than 7 is a short code or
    // a fragment rather than a phone number.
    size_t digit_count = 0;
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digit_count++;
        }
    }
    if (digit_count < 7 || digit_count > 15) {
        return false;
    }
    // The 00 of an international prefix is no part of the number itself;
    // without this, SSN-like "001-45-6789" would pass as a phone number.
    if (text.compare(0, 2, "00") == 0 && digit_count - 2 < 8) {
        return false;
    }
    // A compact 00CC... number ("00491712345678") has the shape of an order or
    // account number, so it is a phone number only when the phone module
    // accepts it as +CC... (a valid length and number range for that country)
    if (text.compare(0, 2, "00") == 0 && digit_count == text.size()) {
        try {
            const auto parts = phonenumber::PhoneNumberManager::Instance().Parse("+" + text.substr(2), "");
            if (!parts.valid) {
                AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                    return "pii: compact 00 number is no valid phone number (len=" + std::to_string(text.size()) +
                           ", reason=" + parts.reason + ")";
                });
                return false;
            }
        } catch (const std::exception &) {
            // The error text may quote the number, so it is not logged (here and below)
            AnofoxTraceLazy(AnofoxLogLevel::Debug, [&] {
                return "pii: compact 00 number not judged, dropped: the phone module raised an error (len=" +
                       std::to_string(text.size()) + ")";
            });
            return false;
        }
    }

    // Without deep validation, the pattern and the digit count are enough
    if (!DeepValidationEnabled()) {
        return true;
    }
    try {
        return PassesDeepValidation(text);
    } catch (const std::exception &) {
        AnofoxTraceLazy(AnofoxLogLevel::Debug, [&] {
            return "pii: phone deep validation raised an error, keeping the match (len=" +
                   std::to_string(text.size()) + ")";
        });
        return true;
    }
}

bool PhoneRecognizer::PassesDeepValidation(const std::string &text) {
    // The phone module judges a number written with +CC (or the default
    // region's international prefix) for that country and a national number
    // for anofox_tab_phonenumber_default_region. A match is rejected only
    // when the number has an impossible length there. A national number in
    // another country's format (0171 1234567 with the default region US,
    // which has no trunk prefix 0) cannot be judged and is kept, so deep
    // validation never unmasks a number just because the region differs.
    auto &manager = phonenumber::PhoneNumberManager::Instance();
    const auto default_region = ActivePhoneDefaultRegion();
    const auto parts = manager.Parse(text, "", default_region);
    // A possible length is enough: a number outside every known range may be
    // newly allocated, and masking errs on the side of masking
    if (parts.valid) {
        return true;
    }
    if (parts.reason != phonenumber::PhoneNumberInvalidReason::INVALID_LENGTH) {
        // Unknown country code or unsupported region: no judgement possible
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: phone deep validation cannot judge the number (len=" + std::to_string(text.size()) +
                   ", reason=" + parts.reason + ")";
        });
        return true;
    }
    std::string digits;
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits += c;
        }
    }
    const bool international = !text.empty() && text[0] == '+';
    if (!international) {
        const auto region = manager.EffectiveDefaultRegion(default_region);
        const auto *metadata = phonenumber::GetMetadataForRegion(region);
        const bool region_idd = metadata && phonenumber::InternationalPrefixLength(digits, *metadata) > 0;
        const bool region_trunk = metadata && !metadata->national_prefix.empty() &&
                                  digits.compare(0, metadata->national_prefix.size(), metadata->national_prefix) == 0;
        if (!region_idd && !region_trunk && !digits.empty() && digits[0] == '0') {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
                return "pii: phone deep validation keeps the number (len=" + std::to_string(text.size()) +
                       "): not in the national format of " + region;
            });
            return true;
        }
    }
    AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
        return "pii: phone deep validation rejects the number (len=" + std::to_string(text.size()) +
               ", reason=" + parts.reason + ")";
    });
    return false;
}

std::string PhoneRecognizer::GetPartialMask(const std::string &text) const {
    // Extract digits only
    std::string digits;
    bool has_plus = (!text.empty() && text[0] == '+');
    for (char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits += c;
        }
    }

    if (digits.length() <= PARTIAL_SHORT_WORD) {
        return Utf8Stars(text);
    }

    // Show the last 4 digits, never more than half of them
    const size_t keep = std::min<size_t>(4, digits.length() / 2);
    std::string prefix = has_plus ? "+***-***-" : "***-***-";
    return prefix + digits.substr(digits.length() - keep);
}

// ============================================================================
// API Key Recognizer
// ============================================================================

APIKeyRecognizer::APIKeyRecognizer()
    : RegexRecognizer(
        PIIType::API_KEY,
        "API Key",
        // Matches: AWS keys (AKIA...), GitHub tokens (ghp_, gho_, ghs_, ghr_), generic high-entropy
        R"(\bAKIA[0-9A-Z]{16}\b|\bgh[pors]_[A-Za-z0-9]{36,255}\b|\b[A-Za-z0-9_\-]{32,64}\b)"
    ) {}

APIKeyRecognizer::~APIKeyRecognizer() {
    (void)type_;
}

std::vector<PIIMatch> APIKeyRecognizer::FindMatches(const std::string &text) const {
    // A generic high-entropy run next to '+' or '/' is a piece of a longer
    // base64 or path token (an inline attachment, a data URI), not a key on
    // its own; AWS and GitHub keys are recognised by their prefix anyway.
    auto matches = RegexRecognizer::FindMatches(text);
    auto is_base64_joint = [&text](size_t pos) { return pos < text.size() && (text[pos] == '+' || text[pos] == '/'); };
    matches.erase(std::remove_if(matches.begin(), matches.end(),
                                 [&](const PIIMatch &match) {
                                     const auto &value = match.matched_text;
                                     const bool prefixed = value.compare(0, 4, "AKIA") == 0 ||
                                                           (value.size() > 4 && value.compare(0, 2, "gh") == 0 && value[3] == '_');
                                     return !prefixed && ((match.start_pos > 0 && is_base64_joint(match.start_pos - 1)) ||
                                                          is_base64_joint(match.end_pos));
                                 }),
                  matches.end());
    return matches;
}

double APIKeyRecognizer::CalculateShannonEntropy(const std::string &text) {
    if (text.empty()) return 0.0;

    std::unordered_map<char, int> freq;
    for (char c : text) {
        freq[c]++;
    }

    double entropy = 0.0;
    double len = static_cast<double>(text.length());
    for (const auto &pair : freq) {
        double p = static_cast<double>(pair.second) / len;
        entropy -= p * std::log2(p);
    }
    return entropy;
}

bool APIKeyRecognizer::Validate(const std::string &text) const {
    // AWS keys - specific prefix, always valid
    if (text.length() >= 4 && text.substr(0, 4) == "AKIA") {
        return true;
    }

    // GitHub tokens - specific prefix patterns
    if (text.length() >= 4 && text.substr(0, 2) == "gh") {
        char type_char = text[2];
        if ((type_char == 'p' || type_char == 'o' || type_char == 's' || type_char == 'r') &&
            text[3] == '_') {
            return true;
        }
    }

    // UUIDs and md5/sha1/sha256 digests are hex identifiers, not secrets
    if (IsUuidOrHexDigest(text)) {
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: API key candidate is a UUID or hex digest (len=" + std::to_string(text.size()) + ")";
        });
        return false;
    }

    // Generic pattern - require high entropy to reduce false positives
    // Minimum 32 chars and entropy >= 3.5 bits/char
    if (text.length() >= 32) {
        double entropy = CalculateShannonEntropy(text);
        return entropy >= 3.5;
    }

    return false;
}

std::string APIKeyRecognizer::GetPartialMask(const std::string &text) const {
    // AWS keys: show AKIA prefix
    if (text.length() >= 4 && text.substr(0, 4) == "AKIA") {
        return "AKIA" + std::string(text.length() - 4, '*');
    }

    // GitHub tokens: show gh*_ prefix
    if (text.length() >= 4 && text.substr(0, 2) == "gh" && text[3] == '_') {
        return text.substr(0, 4) + std::string(text.length() - 4, '*');
    }

    // Generic: show first 4 chars
    if (text.length() > 8) {
        return text.substr(0, 4) + std::string(text.length() - 4, '*');
    }

    return std::string(text.length(), '*');
}

// ============================================================================
// Cryptocurrency Address Recognizer (Bitcoin, Ethereum)
// ============================================================================

CryptoAddressRecognizer::CryptoAddressRecognizer()
    : RegexRecognizer(
        PIIType::CRYPTO_ADDRESS,
        "Crypto Address",
        // Three patterns combined:
        // Bitcoin legacy/P2SH (starts with 1 or 3)
        // Bitcoin SegWit (starts with bc1)
        // Ethereum (starts with 0x)
        R"(\b([13][a-km-zA-HJ-NP-Z1-9]{25,34})\b|\b(bc1[a-z0-9]{39,87})\b|\b(0x[0-9a-fA-F]{40})\b)"
    ) {}

CryptoAddressRecognizer::~CryptoAddressRecognizer() {
    (void)type_;  // Force vtable emission
}

bool CryptoAddressRecognizer::Validate(const std::string &text) const {
    if (text.empty()) return false;

    // Bitcoin legacy/P2SH (starts with 1 or 3)
    if (text[0] == '1' || text[0] == '3') {
        return ValidateBitcoinAddress(text);
    }

    // Bitcoin SegWit (starts with bc1)
    if (text.length() >= 3 && text.substr(0, 3) == "bc1") {
        // Bech32 checksum validation is complex - accept format match
        return text.length() >= 42 && text.length() <= 90;
    }

    // Ethereum (starts with 0x)
    if (text.length() >= 2 && text.substr(0, 2) == "0x") {
        return ValidateEthereumAddress(text);
    }

    return false;
}

bool CryptoAddressRecognizer::ValidateBitcoinAddress(const std::string &address) {
    try {
        std::vector<uint8_t> decoded = DecodeBase58(address);

        // Need at least 25 bytes: 1 version + 20 hash + 4 checksum
        if (decoded.size() < 25) return false;

        // Split into payload and checksum
        size_t payload_size = decoded.size() - 4;
        std::vector<uint8_t> payload(decoded.begin(), decoded.begin() + payload_size);
        std::vector<uint8_t> expected_checksum(decoded.end() - 4, decoded.end());

        // Double SHA-256 hash
        unsigned char hash1[SHA256_DIGEST_LENGTH];
        unsigned char hash2[SHA256_DIGEST_LENGTH];
        if (!SHA256(payload.data(), payload.size(), hash1) || !SHA256(hash1, SHA256_DIGEST_LENGTH, hash2)) {
            throw InvalidInputException("pii: SHA-256 computation failed");
        }

        // Compare first 4 bytes of hash2 with checksum
        return std::equal(expected_checksum.begin(), expected_checksum.end(), hash2);

    } catch (const std::invalid_argument &) {
        return false;  // a character outside the Base58 alphabet
    }
}

std::vector<uint8_t> CryptoAddressRecognizer::DecodeBase58(const std::string &input) {
    // Immutable reverse lookup table. Initialization of the function-local
    // static is thread-safe (C++11 magic statics) and the table is never
    // mutated afterwards, so concurrent lookups are race-free.
    static const std::array<int, 256> BASE58_LOOKUP = [] {
        std::array<int, 256> table{};
        table.fill(-1);
        const char *alphabet = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
        for (int i = 0; i < 58; ++i) {
            table[static_cast<unsigned char>(alphabet[i])] = i;
        }
        return table;
    }();

    // Count leading '1's (represent leading zeros in output)
    size_t leading_zeros = 0;
    for (char c : input) {
        if (c == '1') leading_zeros++;
        else break;
    }

    // Convert Base58 to big integer then to bytes
    std::vector<uint8_t> result;
    result.reserve(input.size() * 733 / 1000 + 1);  // log(58) / log(256)

    for (char c : input) {
        int carry = BASE58_LOOKUP[static_cast<unsigned char>(c)];
        if (carry < 0) {
            throw std::invalid_argument("Invalid Base58 character");
        }
        for (size_t i = 0; i < result.size(); ++i) {
            carry += 58 * result[i];
            result[i] = carry % 256;
            carry /= 256;
        }
        while (carry > 0) {
            result.push_back(carry % 256);
            carry /= 256;
        }
    }

    // Reverse to get big-endian
    std::reverse(result.begin(), result.end());

    // Add leading zeros
    result.insert(result.begin(), leading_zeros, 0);

    return result;
}

bool CryptoAddressRecognizer::ValidateEthereumAddress(const std::string &address) {
    // Must be exactly 42 chars: 0x + 40 hex
    if (address.length() != 42 || address.substr(0, 2) != "0x") {
        return false;
    }

    // Validate hex characters
    for (size_t i = 2; i < address.length(); ++i) {
        char c = address[i];
        if (!((c >= '0' && c <= '9') ||
              (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) {
            return false;
        }
    }

    return true;
}

std::string CryptoAddressRecognizer::GetPartialMask(const std::string &text) const {
    // Show first 4 and last 4 characters: bc1q****...****5mdq
    if (text.length() <= 8) {
        return std::string(text.length(), '*');
    }

    return text.substr(0, 4) + std::string(text.length() - 8, '*') +
           text.substr(text.length() - 4);
}

// ============================================================================
// Name Recognizer (Dictionary-based)
// ============================================================================

namespace {

// Warns, once per process, that detection runs without the NER model
// (anofox_ner_required is false): the results are then less complete than the
// type list suggests
void WarnNERSkippedOnce() {
    static std::atomic<bool> warned {false};
    // A muted trace must not use up the warning
    if (!AnofoxTraceConfig::Get().ShouldLog(AnofoxLogLevel::Warn) || warned.exchange(true, std::memory_order_relaxed)) {
        return;
    }
    const auto snapshot = NERModelManager::Instance().GetStatusSnapshot();
    const std::string &model =
        snapshot.selected_model_name.empty() ? snapshot.model_name : snapshot.selected_model_name;
    AnofoxTrace(AnofoxLogLevel::Warn,
                "pii: the NER model '" + model + "' cannot run (status " + NERStatusLabel(snapshot.status) +
                    "): NAME falls back to the name dictionary, ORGANIZATION, LOCATION and MISC are skipped. "
                    "SET anofox_ner_required = true to get an error instead; text_download_model('" +
                    model + "') downloads the model. This warning is logged once per process");
}

// The entities the NER model finds in text, loading the model on first use.
// Without a usable model, or when the inference fails: an error if
// anofox_ner_required is set, else no entities and a warning (`failure_message`
// and the reason).
std::vector<NEREntity> ExtractNEREntities(const std::string &text, const char *failure_message) {
    const bool required = NERRequiredEnabled();
    auto &ner = NERModelManager::Instance();
    if (!ner.IsAvailable()) {
        ner.EnsureInitialized();
    }
    if (!ner.IsAvailable()) {
        if (!required) {
            WarnNERSkippedOnce();
            return {};
        }
        ner.RequireAvailable();
    }
    try {
        return ner.ExtractEntities(text, required);
    } catch (const InterruptException &) {
        throw;
    } catch (const InvalidInputException &e) {
        if (required) {
            throw;  // names anofox_ner_required already
        }
        AnofoxTrace(AnofoxLogLevel::Warn, std::string(failure_message) + ": " + e.what());
    } catch (const std::exception &e) {
        if (required) {
            throw InvalidInputException("anofox_ner_required is true but NER inference failed: %s", e.what());
        }
        AnofoxTrace(AnofoxLogLevel::Warn, std::string(failure_message) + ": " + e.what());
    }
    return {};
}

// Type, position and confidence of a model entity, never its text
void TraceNEREntity(PIIType type, const NEREntity &entity) {
    AnofoxTraceLazy(AnofoxLogLevel::Debug, [&] {
        return "pii: detected " + PIITypeToString(type) + " (offset=" + std::to_string(entity.start_pos) +
               ", len=" + std::to_string(entity.text.size()) +
               ", confidence=" + std::to_string(entity.confidence) + ")";
    });
}

// Helper: split string into words
std::vector<std::string> SplitIntoWords(const std::string &str) {
    std::vector<std::string> words;
    std::istringstream iss(str);
    std::string word;
    while (iss >> word) {
        words.push_back(word);
    }
    return words;
}

// Byte length of the UTF-8 character at text[pos] if it is a letter, else 0.
// ASCII letters and non-ASCII characters count as letters, except the Latin-1
// punctuation and symbols (U+00A0-U+00BF, U+00D7, U+00F7) and the general
// punctuation block U+2000-U+206F (dashes, quotes, ...).
size_t Utf8LetterLength(const std::string &text, size_t pos) {
    const auto c = static_cast<unsigned char>(text[pos]);
    if (c < 0x80) {
        return std::isalpha(c) ? 1 : 0;
    }
    size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (len == 0 || pos + len > text.size()) {
        return 0;
    }
    const auto c1 = static_cast<unsigned char>(text[pos + 1]);
    if ((c == 0xC2 && c1 >= 0xA0) || (c == 0xC3 && (c1 == 0x97 || c1 == 0xB7)) ||
        (c == 0xE2 && (c1 == 0x80 || c1 == 0x81))) {
        return 0;
    }
    return len;
}

// Whether the UTF-8 character at text[pos] is an uppercase letter: A-Z, the
// Latin-1 capitals (U+00C0-U+00DE without U+00D7) and the capitals of Latin
// Extended-A (U+0100-U+017F; even code points, odd ones in U+0139-U+0148 and
// U+0179-U+017E).
bool IsUpperLetterAt(const std::string &text, size_t pos) {
    const auto c = static_cast<unsigned char>(text[pos]);
    if (c < 0x80) {
        return c >= 'A' && c <= 'Z';
    }
    if (pos + 1 >= text.size()) {
        return false;
    }
    const auto c1 = static_cast<unsigned char>(text[pos + 1]);
    if (c == 0xC3) {
        return c1 >= 0x80 && c1 <= 0x9E && c1 != 0x97;
    }
    if (c == 0xC4 || c == 0xC5) {
        const unsigned cp = ((c & 0x1Fu) << 6) | (c1 & 0x3Fu);
        if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) {
            return cp % 2 == 1;
        }
        return cp % 2 == 0 && cp != 0x138;
    }
    return false;
}

// Lowercase ASCII and Latin-1 capitals (U+00C0-U+00DE), enough to look a
// name up in the lowercase dictionary ("JÜRGEN" -> "jürgen")
std::string LowerLatin(const std::string &str) {
    std::string result = str;
    for (size_t i = 0; i < result.size(); ++i) {
        const auto c = static_cast<unsigned char>(result[i]);
        if (c < 0x80) {
            result[i] = static_cast<char>(std::tolower(c));
        } else if (c == 0xC3 && i + 1 < result.size()) {
            const auto c1 = static_cast<unsigned char>(result[i + 1]);
            if (c1 >= 0x80 && c1 <= 0x9E && c1 != 0x97) {
                result[i + 1] = static_cast<char>(c1 + 0x20);
            }
            ++i;
        }
    }
    return result;
}

// A word of the text for the name fallback: a maximal run of letters, digits
// and the inner joiners '-' and '\'' ("Klaus-Peter", "O'Brien")
struct FallbackWord {
    std::string text;
    size_t start;
    size_t end;
    bool capitalised;  // letters only, uppercase first letter, a lowercase letter after it
};

std::vector<FallbackWord> SplitFallbackWords(const std::string &text) {
    std::vector<FallbackWord> words;
    size_t pos = 0;
    while (pos < text.size()) {
        const auto c = static_cast<unsigned char>(text[pos]);
        const size_t letter = Utf8LetterLength(text, pos);
        if (letter == 0 && !std::isdigit(c)) {
            // Skip a separator (one whole UTF-8 character)
            const size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
            pos += std::min(len, text.size() - pos);
            continue;
        }
        const size_t start = pos;
        bool letters_only = true;
        bool has_lower = false;
        size_t chars = 0;
        while (pos < text.size()) {
            const auto b = static_cast<unsigned char>(text[pos]);
            const size_t len = Utf8LetterLength(text, pos);
            if (len > 0) {
                if (chars > 0 && !IsUpperLetterAt(text, pos)) {
                    has_lower = true;
                }
                chars++;
                pos += len;
            } else if (std::isdigit(b)) {
                letters_only = false;
                chars++;
                pos++;
            } else if ((b == '-' || b == '\'') && pos + 1 < text.size() && Utf8LetterLength(text, pos + 1) > 0 &&
                       pos > start) {
                // An inner joiner; the following part restarts the case check
                pos++;
            } else {
                break;
            }
        }
        FallbackWord word {text.substr(start, pos - start), start, pos, false};
        word.capitalised = letters_only && has_lower && chars >= 2 && chars <= 30 && IsUpperLetterAt(text, start);
        words.push_back(std::move(word));
    }
    return words;
}

// Lowercase name particles that may sit between a given name and a surname
// ("Ursula von der Leyen", "Vincent van Gogh")
bool IsNameParticle(const std::string &word) {
    static const std::unordered_set<std::string> particles = {"von", "van", "der", "den", "de",  "zu",
                                                              "vom", "zum", "zur", "di",  "da", "del"};
    return particles.count(word) > 0;
}

} // anonymous namespace

NameRecognizer::NameRecognizer() = default;

NameRecognizer::~NameRecognizer() = default;

PIIType NameRecognizer::GetType() const {
    return PIIType::NAME;
}

std::string NameRecognizer::GetName() const {
    return "Person Name";
}

std::vector<PIIMatch> NameRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    for (const auto &entity : ExtractNEREntities(text, "pii: NER extraction failed, falling back to dictionary")) {
        // Only include PER (person) entities above the intrinsic NER noise
        // floor. The user-configured threshold (anofox_pii_min_confidence) is
        // applied centrally in PIIEngine::Detect() on top of this floor.
        if (entity.label == "PER" && entity.confidence >= NER_MIN_ENTITY_CONFIDENCE) {
            matches.emplace_back(PIIType::NAME, entity.text, entity.start_pos, entity.end_pos, entity.confidence);
        }
    }
    // Without a person from the model: fall back to dictionary-based detection
    return matches.empty() ? ExtractWithDictionary(text) : matches;
}

std::vector<PIIMatch> NameRecognizer::ExtractWithDictionary(const std::string &text) {
    // A capitalised word whose given name is in the dictionary starts a name
    // ("Sabine", "Jürgen", "Klaus-Peter"); up to two following capitalised
    // words separated by single spaces, optionally behind name particles
    // ("von der"), extend it to the full name ("Sabine Weiß", "Peter Müller").
    // Words are whole words (no match inside "Annabelle") and Unicode-aware.
    std::vector<PIIMatch> matches;
    const auto words = SplitFallbackWords(text);
    const auto &given_names = CommonGivenNames();

    auto is_given_name = [&given_names](const FallbackWord &word) {
        if (!word.capitalised) {
            return false;
        }
        const auto lower = LowerLatin(word.text);
        if (given_names.count(lower) > 0) {
            return true;
        }
        // Double names: the first part decides ("Klaus-Peter", "Anna-Lena")
        const auto hyphen = lower.find('-');
        return hyphen != std::string::npos && given_names.count(lower.substr(0, hyphen)) > 0;
    };
    auto single_space_between = [&text](size_t end, size_t next_start) {
        return next_start == end + 1 && text[end] == ' ';
    };

    for (size_t i = 0; i < words.size(); ++i) {
        if (!is_given_name(words[i])) {
            continue;
        }
        size_t name_end = words[i].end;
        size_t last = i;
        size_t surnames = 0;
        size_t j = i + 1;
        while (j < words.size() && surnames < 2 && single_space_between(words[j - 1].end, words[j].start)) {
            // Skip particles, but only when a capitalised word follows them
            size_t k = j;
            while (k < words.size() && IsNameParticle(words[k].text) && k + 1 < words.size() &&
                   single_space_between(words[k].end, words[k + 1].start)) {
                k++;
            }
            if (!words[k].capitalised) {
                break;
            }
            name_end = words[k].end;
            last = k;
            surnames++;
            j = k + 1;
        }
        matches.emplace_back(PIIType::NAME, text.substr(words[i].start, name_end - words[i].start), words[i].start,
                             name_end, 0.5);  // lower confidence for dictionary-based detection
        i = last;
    }

    return matches;
}

bool NameRecognizer::Validate(const std::string &text) const {
    // Name validation is probabilistic - dictionary match already done in FindMatches
    return true;
}

std::string NameRecognizer::GetPartialMask(const std::string &text) const {
    // Mask: "Anna Schmidt" -> "**** S******" (short words are masked completely)
    std::vector<std::string> words = SplitIntoWords(text);
    std::string masked;

    for (size_t i = 0; i < words.size(); ++i) {
        if (i > 0) masked += " ";

        masked += MaskWordKeepingPrefix(words[i], 1);
    }

    return masked;
}

// ============================================================================
// OrganizationRecognizer Implementation (NER-based ORG entities)
// ============================================================================

OrganizationRecognizer::OrganizationRecognizer() : type_(PIIType::ORGANIZATION) {}

OrganizationRecognizer::~OrganizationRecognizer() = default;

PIIType OrganizationRecognizer::GetType() const {
    return type_;
}

std::string OrganizationRecognizer::GetName() const {
    return "Organization Name";
}

std::vector<PIIMatch> OrganizationRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    for (const auto &entity : ExtractNEREntities(text, "pii: NER extraction failed for organizations")) {
        // Only include ORG entities above the intrinsic NER noise floor; the
        // user-configured threshold is applied centrally in
        // PIIEngine::Detect() on top of this floor.
        if (entity.label == "ORG" && entity.confidence >= NER_MIN_ENTITY_CONFIDENCE) {
            matches.emplace_back(PIIType::ORGANIZATION, entity.text, entity.start_pos, entity.end_pos,
                                 entity.confidence);
            TraceNEREntity(PIIType::ORGANIZATION, entity);
        }
    }
    return matches;
}

bool OrganizationRecognizer::Validate(const std::string &text) const {
    return true;
}

std::string OrganizationRecognizer::GetPartialMask(const std::string &text) const {
    // Mask: "Microsoft Corp" -> "Mic****** ****"
    std::vector<std::string> words = SplitIntoWords(text);
    std::string masked;

    for (size_t i = 0; i < words.size(); ++i) {
        if (i > 0) masked += " ";

        masked += MaskWordKeepingPrefix(words[i], 3);
    }

    return masked;
}

// ============================================================================
// LocationRecognizer Implementation (NER-based LOC entities)
// ============================================================================

LocationRecognizer::LocationRecognizer() : type_(PIIType::LOCATION) {}

LocationRecognizer::~LocationRecognizer() = default;

PIIType LocationRecognizer::GetType() const {
    return type_;
}

std::string LocationRecognizer::GetName() const {
    return "Location";
}

std::vector<PIIMatch> LocationRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    for (const auto &entity : ExtractNEREntities(text, "pii: NER extraction failed for locations")) {
        // Only include LOC entities above the intrinsic NER noise floor; the
        // user-configured threshold is applied centrally in
        // PIIEngine::Detect() on top of this floor.
        if (entity.label == "LOC" && entity.confidence >= NER_MIN_ENTITY_CONFIDENCE) {
            matches.emplace_back(PIIType::LOCATION, entity.text, entity.start_pos, entity.end_pos,
                                 entity.confidence);
            TraceNEREntity(PIIType::LOCATION, entity);
        }
    }
    return matches;
}

bool LocationRecognizer::Validate(const std::string &text) const {
    return true;
}

std::string LocationRecognizer::GetPartialMask(const std::string &text) const {
    // Mask: "Frankfurt am Main" -> "Fra****** ** ****"; words of up to 4
    // characters are masked completely ("Rome" -> "****", "New York" -> "*** ****")
    std::vector<std::string> words = SplitIntoWords(text);
    std::string masked;

    for (size_t i = 0; i < words.size(); ++i) {
        if (i > 0) masked += " ";

        if (i == 0) {
            masked += MaskWordKeepingPrefix(words[i], 3);
        } else {
            masked += Utf8Stars(words[i]);
        }
    }

    return masked;
}

// ============================================================================
// MiscRecognizer Implementation (NER-based MISC entities)
// ============================================================================

MiscRecognizer::MiscRecognizer() : type_(PIIType::MISC) {}

MiscRecognizer::~MiscRecognizer() = default;

PIIType MiscRecognizer::GetType() const {
    return type_;
}

std::string MiscRecognizer::GetName() const {
    return "Miscellaneous Entity";
}

std::vector<PIIMatch> MiscRecognizer::FindMatches(const std::string &text) const {
    std::vector<PIIMatch> matches;
    for (const auto &entity : ExtractNEREntities(text, "pii: NER extraction failed for misc entities")) {
        // Only include MISC entities above the intrinsic NER noise floor; the
        // user-configured threshold is applied centrally in
        // PIIEngine::Detect() on top of this floor.
        if (entity.label == "MISC" && entity.confidence >= NER_MIN_ENTITY_CONFIDENCE) {
            matches.emplace_back(PIIType::MISC, entity.text, entity.start_pos, entity.end_pos, entity.confidence);
            TraceNEREntity(PIIType::MISC, entity);
        }
    }
    return matches;
}

bool MiscRecognizer::Validate(const std::string &text) const {
    return true;
}

std::string MiscRecognizer::GetPartialMask(const std::string &text) const {
    // Mask: "Nobel Prize" -> "No*** Pr***"
    std::vector<std::string> words = SplitIntoWords(text);
    std::string masked;

    for (size_t i = 0; i < words.size(); ++i) {
        if (i > 0) masked += " ";

        masked += MaskWordKeepingPrefix(words[i], 3);
    }

    return masked;
}

// ============================================================================
// TextScanHints Implementation
// ============================================================================

TextScanHints TextScanHints::Analyze(std::string_view text) {
    TextScanHints hints;
    hints.len = text.size();
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            hints.digit_count++;
            continue;
        }
        if (c >= 'A' && c <= 'Z') {
            hints.has_upper = true;
            continue;
        }
        switch (c) {
            case '@': hints.has_at = true; break;
            case ':': hints.has_colon = true; break;
            case '.': hints.has_dot = true; break;
            case '/': hints.has_slash = true; break;
            case '-': hints.has_hyphen = true; break;
            case '_': hints.has_underscore = true; break;
            default: break;
        }
    }
    hints.has_digit = hints.digit_count > 0;
    return hints;
}

// ============================================================================
// PIIEngine Implementation
// ============================================================================

PIIEngine::PIIEngine() {
    InitializeDefaultRecognizers();
}

PIIEngine& PIIEngine::Instance() {
    static PIIEngine instance;
    return instance;
}

void PIIEngine::InitializeDefaultRecognizers() {
    // Original 7 recognizers
    recognizers_.push_back(std::make_unique<EmailRecognizer>());
    recognizers_.push_back(std::make_unique<CreditCardRecognizer>());
    recognizers_.push_back(std::make_unique<USSSNRecognizer>());
    recognizers_.push_back(std::make_unique<IBANRecognizer>());
    recognizers_.push_back(std::make_unique<DETaxIDRecognizer>());
    recognizers_.push_back(std::make_unique<IPAddressRecognizer>());
    recognizers_.push_back(std::make_unique<URLRecognizer>());

    // New recognizers (Phase 2 expansion)
    recognizers_.push_back(std::make_unique<MACAddressRecognizer>());
    recognizers_.push_back(std::make_unique<UKNINORecognizer>());
    recognizers_.push_back(std::make_unique<USPassportRecognizer>());
    recognizers_.push_back(std::make_unique<PhoneRecognizer>());
    // CryptoAddress must be before APIKey - crypto addresses are high-entropy
    // strings that would otherwise match the generic API_KEY pattern
    recognizers_.push_back(std::make_unique<CryptoAddressRecognizer>());
    recognizers_.push_back(std::make_unique<APIKeyRecognizer>());

    // German insurance data (F24): context-gated or checksum-validated
    recognizers_.push_back(std::make_unique<DateOfBirthRecognizer>());
    recognizers_.push_back(std::make_unique<DESVNRRecognizer>());
    recognizers_.push_back(std::make_unique<DEKVNRRecognizer>());
    recognizers_.push_back(std::make_unique<DEIDCardRecognizer>());
    recognizers_.push_back(std::make_unique<PostalCodeRecognizer>());  // opt-in

    // NER-based recognizers (Person, Organization, Location, Misc entities)
    recognizers_.push_back(std::make_unique<NameRecognizer>());          // PER entities
    recognizers_.push_back(std::make_unique<OrganizationRecognizer>());  // ORG entities
    recognizers_.push_back(std::make_unique<LocationRecognizer>());      // LOC entities
    recognizers_.push_back(std::make_unique<MiscRecognizer>());          // MISC entities
}

std::vector<PIIType> PIIEngine::GetSupportedTypes() const {
    std::vector<PIIType> types;
    for (const auto &recognizer : recognizers_) {
        types.push_back(recognizer->GetType());
    }
    return types;
}

void PIIEngine::RegisterRecognizer(std::unique_ptr<PIIRecognizer> recognizer) {
    recognizers_.push_back(std::move(recognizer));
}

const PIIRecognizer* PIIEngine::GetRecognizer(PIIType type) const {
    for (const auto &recognizer : recognizers_) {
        if (recognizer->GetType() == type) {
            return recognizer.get();
        }
    }
    return nullptr;
}

bool PIIEngine::ValidateType(const std::string &text, PIIType type) const {
    auto recognizer = GetRecognizer(type);
    if (!recognizer) {
        return false;
    }

    // Unicode space separators count as spaces, as in detection, and so does
    // a single line break in a wrapped IBAN or card number
    const std::string folded = FoldSeparators(type, text);

    // A checksum or format check that judges a bare value on its own; the
    // pattern search would only repeat it
    if (recognizer->HasStandaloneValidator()) {
        return recognizer->Validate(folded);
    }

    // The other types have no such check (Validate() accepts any text): the
    // pattern must match the entire text
    const auto matches = recognizer->FindMatches(folded);
    return std::any_of(matches.begin(), matches.end(),
                       [&folded](const PIIMatch &match) { return match.matched_text == folded; }) &&
           recognizer->Validate(folded);
}

std::vector<PIIMatch> PIIEngine::Detect(
    const std::string &text,
    const std::vector<PIIType> &types
) const {
    return Detect(text, types, PIIConfig::Get().Snapshot());
}

std::vector<PIIMatch> PIIEngine::Detect(
    const std::string &text,
    const std::vector<PIIType> &types,
    const PIIConfigSnapshot &config
) const {
    // An explicit non-empty types argument overrides the configured filter
    const std::vector<PIIType> &effective_types = !types.empty() ? types : config.enabled_types;

    // anofox_ner_required: no silent dictionary fallback when the NER model cannot run
    if (config.ner_required && WantsNERTypes(effective_types)) {
        NERModelManager::Instance().RequireModel();
    }

    bool run_ner = false;
    auto matches = DetectPatterns(text, effective_types, config, run_ner);
    if (!run_ner) {
        return matches;
    }
    return AddNERMatches(text, effective_types, config, std::move(matches));
}

namespace {

// Whether a recognizer of `type` runs for effective_types; without a filter,
// opt-in types stay off
bool IsSelectedType(PIIType type, const std::vector<PIIType> &effective_types) {
    return effective_types.empty()
               ? !IsOptInPIIType(type)
               : std::find(effective_types.begin(), effective_types.end(), type) != effective_types.end();
}

// The matches of one recognizer in text at or above the configured minimum
// confidence, with the checksum failures when anofox_pii_require_checksum is
// false (mistyped IBANs, card numbers, reported at lower confidence)
std::vector<PIIMatch> RecognizerMatches(const PIIRecognizer &recognizer, const std::string &text,
                                        const PIIConfigSnapshot &config) {
    auto matches = recognizer.FindMatches(text);
    if (!config.require_checksum) {
        auto failures = recognizer.FindChecksumFailures(text);
        std::move(failures.begin(), failures.end(), std::back_inserter(matches));
    }
    matches.erase(std::remove_if(matches.begin(), matches.end(),
                                 [&config](const PIIMatch &match) { return match.confidence < config.min_confidence; }),
                  matches.end());
    return matches;
}

// Adds to `matches` (the matches of `recognizer` in the text without folded
// line breaks, mapped to the original) the values wrapped over two lines: the
// recognizer's validated matches in the line-folded text that span exactly one
// folded line break and overlap no match found on a single line. Checksum
// failures are not looked for across lines: without a valid checksum, two
// unrelated numbers on adjacent lines could join into a false match.
void AddWrappedMatches(const PIIRecognizer &recognizer, const SpaceFoldedText &wrapped,
                       const PIIConfigSnapshot &config, std::vector<PIIMatch> &matches) {
    const size_t single_line_count = matches.size();
    for (auto &match : recognizer.FindMatches(wrapped.Text())) {
        if (match.confidence < config.min_confidence || wrapped.LineBreaksIn(match.start_pos, match.end_pos) != 1) {
            continue;
        }
        wrapped.MapToOriginal(match);
        const bool overlaps = std::any_of(matches.begin(), matches.begin() + single_line_count,
                                          [&match](const PIIMatch &known) {
                                              return match.start_pos < known.end_pos && known.start_pos < match.end_pos;
                                          });
        if (overlaps) {
            continue;
        }
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [&] {
            return "pii: " + PIITypeToString(match.type) + " wrapped over two lines (offset=" +
                   std::to_string(match.start_pos) + ")";
        });
        matches.push_back(std::move(match));
    }
}

} // namespace

std::vector<PIIMatch> PIIEngine::DetectPatterns(const std::string &text, const std::vector<PIIType> &effective_types,
                                                const PIIConfigSnapshot &config, bool &run_ner) const {
    const ActiveConfigScope active_scope(config);
    const SpaceFoldedText folded(text);
    // The same text with single line breaks folded too, for the types that
    // find values wrapped over two lines (built only when a line break is there)
    std::optional<SpaceFoldedText> wrapped;
    if (text.find_first_of("\r\n") != std::string::npos) {
        wrapped.emplace(text, true);
    }
    // Folding a line break changes none of the counted characters and never
    // makes the text longer, so the hints hold for `wrapped` too
    const auto hints = TextScanHints::Analyze(folded.Text());
    bool wants_ner = false;
    std::vector<PIIMatch> all_matches;
    for (const auto &recognizer : recognizers_) {
        const auto type = recognizer->GetType();
        if (!IsSelectedType(type, effective_types)) {
            continue;
        }
        if (IsNERType(type)) {
            wants_ner = true;
            continue;
        }
        if (!recognizer->CanMatch(hints)) {
            continue;
        }
        auto matches = RecognizerMatches(*recognizer, folded.Text(), config);
        for (auto &match : matches) {
            folded.MapToOriginal(match);
        }
        if (JoinsWrappedLines(type) && wrapped && wrapped->HasLineBreaks()) {
            AddWrappedMatches(*recognizer, *wrapped, config, matches);
        }
        std::move(matches.begin(), matches.end(), std::back_inserter(all_matches));
    }
    auto resolved = ResolveOverlaps(std::move(all_matches));
    // A value made of pattern matches only ("max.mustermann@example.com",
    // "+49 30 12345678") gives the NER model nothing to find: skip inference
    run_ner = wants_ner && HasLetterOutside(text, resolved);
    if (wants_ner && !run_ner) {
        AnofoxTraceLazy(AnofoxLogLevel::Trace, [] {
            return std::string("pii: NER skipped, the pattern matches cover every letter of the value");
        });
    }
    return resolved;
}

std::vector<PIIMatch> PIIEngine::AddNERMatches(const std::string &text, const std::vector<PIIType> &effective_types,
                                               const PIIConfigSnapshot &config, std::vector<PIIMatch> matches) const {
    // The NER recognizers read anofox_ner_required from `config`
    const ActiveConfigScope active_scope(config);
    // NER recognizers see the original text: the tokenizer splits on Unicode spaces itself
    for (const auto &recognizer : recognizers_) {
        const auto type = recognizer->GetType();
        if (!IsNERType(type) || !IsSelectedType(type, effective_types)) {
            continue;
        }
        for (auto &match : RecognizerMatches(*recognizer, text, config)) {
            if (!WidenToWords(text, match) || !ContainsLetter(match.matched_text) ||
                IsFieldLabel(match.matched_text) || IsCountryOrCurrencyCode(match.matched_text)) {
                continue;
            }
            matches.push_back(std::move(match));
        }
    }
    return ResolveOverlaps(std::move(matches));
}

std::vector<PIIMatch> PIIEngine::ResolveOverlaps(std::vector<PIIMatch> matches) {
    // An email address inside a URL ("https://shop.example.com/unsubscribe?email=max@web.de")
    // is the personal data of that URL: the URL yields to the EMAIL, so the address is
    // reported, hashed and masked like the same address in a CRM column, and redaction keeps
    // scheme, host and path. Without EMAIL among the types the URL is matched as a whole.
    // The authority of a URL (between "://" and the first '/', '?' or '#') may start with
    // userinfo closed by '@' ("https://user:password@host/path"). An email-shaped span there
    // ("password@host") is the userinfo, not an email address: a URL with userinfo never
    // yields, so the whole URL is one match and neither user name nor password stays
    // readable, even when its query also holds an address.
    std::vector<std::pair<size_t, size_t>> email_spans;
    for (const auto &match : matches) {
        if (match.type == PIIType::EMAIL) {
            email_spans.emplace_back(match.start_pos, match.end_pos);
        }
    }
    if (!email_spans.empty()) {
        const auto url_contains_email = [&email_spans](const PIIMatch &url) {
            if (url.type != PIIType::URL) {
                return false;
            }
            const auto scheme_end = url.matched_text.find("://");
            if (scheme_end != std::string::npos) {
                const size_t authority_start = scheme_end + 3;
                const size_t authority_end = url.matched_text.find_first_of("/?#", authority_start);
                const auto authority = std::string_view(url.matched_text)
                                           .substr(authority_start, authority_end == std::string::npos
                                                                        ? std::string_view::npos
                                                                        : authority_end - authority_start);
                if (authority.find('@') != std::string_view::npos) {
                    return false;
                }
            }
            return std::any_of(email_spans.begin(), email_spans.end(), [&url](const std::pair<size_t, size_t> &span) {
                return span.first >= url.start_pos && span.second <= url.end_pos;
            });
        };
        const auto first_url = std::remove_if(matches.begin(), matches.end(), url_contains_email);
        if (first_url != matches.end()) {
            AnofoxTraceLazy(AnofoxLogLevel::Trace, [] {
                return std::string("pii: a URL with an email address inside yields to the EMAIL match");
            });
            matches.erase(first_url, matches.end());
        }
    }

    // Deterministic priority: earlier start wins; on ties prefer the longer
    // match, then the higher confidence, then the lower PIIType enumeration
    // value (more specific, checksum-validated types come first).
    std::sort(matches.begin(), matches.end(),
              [](const PIIMatch &a, const PIIMatch &b) {
                  if (a.start_pos != b.start_pos) {
                      return a.start_pos < b.start_pos;
                  }
                  auto a_len = a.end_pos - a.start_pos;
                  auto b_len = b.end_pos - b.start_pos;
                  if (a_len != b_len) {
                      return a_len > b_len;
                  }
                  if (a.confidence != b.confidence) {
                      return a.confidence > b.confidence;
                  }
                  return static_cast<int>(a.type) < static_cast<int>(b.type);
              });

    // Greedily keep non-overlapping matches so Mask() replaces each region
    // of the input exactly once. Pattern matches (validated formats such as
    // IBAN or card numbers) are placed first; a NER span is kept only where it
    // overlaps none of them, so a NER guess like "IBAN DE" can never leave the
    // rest of an account number unmasked.
    // The kept spans are disjoint, so they are ordered by start and by end
    // alike: only the kept span that starts last before a match ends can
    // overlap it. Looking that one up keeps the resolution O(n log n) for
    // values with many matches (a mail export with 100,000 addresses).
    std::vector<PIIMatch> resolved;
    resolved.reserve(matches.size());
    std::map<size_t, size_t> kept_spans;  // start -> end of every kept match
    auto overlaps_kept = [&kept_spans](const PIIMatch &match) {
        auto next = kept_spans.lower_bound(match.end_pos);
        if (next == kept_spans.begin()) {
            return false;
        }
        const auto &previous = *std::prev(next);
        return match.start_pos < previous.second && previous.first < match.end_pos;
    };
    for (bool ner_pass : {false, true}) {
        for (auto &match : matches) {
            // An empty match covers nothing to mask
            if (IsNERType(match.type) != ner_pass || match.start_pos >= match.end_pos || overlaps_kept(match)) {
                continue;
            }
            kept_spans.emplace(match.start_pos, match.end_pos);
            resolved.push_back(std::move(match));
        }
    }
    std::sort(resolved.begin(), resolved.end(),
              [](const PIIMatch &a, const PIIMatch &b) { return a.start_pos < b.start_pos; });
    return resolved;
}

std::vector<std::vector<PIIMatch>> PIIEngine::DetectBatch(
    const std::vector<std::string> &texts,
    const std::vector<PIIType> &types
) const {
    return DetectBatch(texts, types, PIIConfig::Get().Snapshot());
}

namespace {

// Texts per thread that make a thread for the pattern search worth its start
constexpr size_t PATTERN_TEXTS_PER_THREAD = 128;

// Calls fn(i) for every i in [0, count) on up to max_threads threads (the
// calling one included). Each call works on its own text and result slot, so
// the outcome does not depend on the number of threads. An error or an
// interrupt stops all threads and is rethrown here.
template <class FN>
void ForEachText(size_t count, size_t max_threads, FN &&fn) {
    const size_t threads = std::min(max_threads, count / PATTERN_TEXTS_PER_THREAD);
    if (threads <= 1) {
        for (size_t i = 0; i < count; ++i) {
            fn(i);
        }
        return;
    }
    constexpr size_t BLOCK = 32;
    auto *context = NERInterruptScope::Context();
    std::atomic<size_t> next {0};
    std::mutex error_mutex;
    std::exception_ptr error;
    auto work = [&] {
        // The interrupt scope is thread-local
        NERInterruptScope scope(context);
        try {
            for (size_t begin = next.fetch_add(BLOCK); begin < count; begin = next.fetch_add(BLOCK)) {
                for (size_t i = begin; i < std::min(begin + BLOCK, count); ++i) {
                    fn(i);
                }
            }
        } catch (...) {
            next.store(count);
            std::lock_guard<std::mutex> guard(error_mutex);
            if (!error) {
                error = std::current_exception();
            }
        }
    };
    std::vector<std::thread> helpers;
    helpers.reserve(threads - 1);
    try {
        while (helpers.size() + 1 < threads) {
            helpers.emplace_back(work);
        }
    } catch (const std::system_error &) {
        // No more threads available: the ones there are do the work
        AnofoxTrace(AnofoxLogLevel::Debug,
                    "pii: pattern search runs on " + std::to_string(helpers.size() + 1) + " thread(s)");
    }
    work();
    for (auto &helper : helpers) {
        helper.join();
    }
    if (error) {
        std::rethrow_exception(error);
    }
}

} // namespace

std::vector<std::vector<PIIMatch>> PIIEngine::DetectBatch(
    const std::vector<std::string> &texts,
    const std::vector<PIIType> &types,
    const PIIConfigSnapshot &config,
    size_t max_threads
) const {
    std::vector<std::vector<PIIMatch>> all_results(texts.size());

    if (texts.empty()) {
        return all_results;
    }

    const std::vector<PIIType> &effective_types = !types.empty() ? types : config.enabled_types;
    if (config.ner_required && WantsNERTypes(effective_types)) {
        NERModelManager::Instance().RequireModel();
    }

    // Pattern matches first: they tell which texts still need the NER model
    std::vector<char> needs_ner(texts.size(), 0);  // not vector<bool>: written by several threads
    ForEachText(texts.size(), max_threads, [&](size_t i) {
        NERInterruptScope::Check();
        bool run_ner = false;
        all_results[i] = DetectPatterns(texts[i], effective_types, config, run_ner);
        needs_ner[i] = run_ner ? 1 : 0;
    });
    std::vector<size_t> ner_rows;
    for (size_t i = 0; i < texts.size(); ++i) {
        if (needs_ner[i]) {
            ner_rows.push_back(i);
        }
    }
    AddNERMatchesBatch(texts, ner_rows, effective_types, config, all_results);
    return all_results;
}

void PIIEngine::AddNERMatchesBatch(const std::vector<std::string> &texts, const std::vector<size_t> &rows,
                                   const std::vector<PIIType> &effective_types, const PIIConfigSnapshot &config,
                                   std::vector<std::vector<PIIMatch>> &matches) const {
    if (rows.empty()) {
        return;
    }
    auto &ner = NERModelManager::Instance();
    if (!ner.IsAvailable()) {
        ner.EnsureInitialized();
    }
    // Without a model the recognizers fall back to the dictionary, or throw
    // when anofox_ner_required is set (ExtractNEREntities)
    const bool batch_ready = ner.IsAvailable();
    std::vector<std::vector<NEREntity>> entities;
    if (batch_ready) {
        std::vector<std::string> ner_texts;
        ner_texts.reserve(rows.size());
        for (const auto row : rows) {
            ner_texts.push_back(texts[row]);
        }
        entities = ner.ExtractEntitiesBatch(ner_texts, config.ner_required);
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        NERInterruptScope::Check();
        const auto row = rows[i];
        if (batch_ready) {
            // The recognizers keep their existing filtering, widening and
            // dictionary fallback. Scope is thread-local and independent of
            // LRU capacity/evictions; no second model call is needed.
            NERResultScope result_scope(texts[row], entities[i]);
            matches[row] = AddNERMatches(texts[row], effective_types, config, std::move(matches[row]));
        } else {
            matches[row] = AddNERMatches(texts[row], effective_types, config, std::move(matches[row]));
        }
    }
}

std::vector<bool> PIIEngine::ContainsBatch(
    const std::vector<std::string> &texts,
    const std::vector<PIIType> &types,
    const PIIConfigSnapshot &config
) const {
    std::vector<bool> contains(texts.size(), false);
    if (texts.empty()) {
        return contains;
    }

    const std::vector<PIIType> &effective_types = !types.empty() ? types : config.enabled_types;
    if (config.ner_required && WantsNERTypes(effective_types)) {
        NERModelManager::Instance().RequireModel();
    }

    // One pattern match settles a text: only texts without any go on to the
    // NER model, so their match lists start empty
    std::vector<size_t> ner_rows;
    for (size_t i = 0; i < texts.size(); ++i) {
        NERInterruptScope::Check();
        bool needs_ner = false;
        const bool found = !DetectPatterns(texts[i], effective_types, config, needs_ner).empty();
        contains[i] = found;
        if (!found && needs_ner) {
            ner_rows.push_back(i);
        }
    }
    if (ner_rows.size() == 1) {
        const auto row = ner_rows.front();
        contains[row] = !AddNERMatches(texts[row], effective_types, config, {}).empty();
        return contains;
    }
    std::vector<std::vector<PIIMatch>> ner_matches(texts.size());
    AddNERMatchesBatch(texts, ner_rows, effective_types, config, ner_matches);
    for (const auto row : ner_rows) {
        contains[row] = !ner_matches[row].empty();
    }
    return contains;
}

namespace {

// The first 16 hex characters (64 bits) of the SHA-256 of text, or of its
// HMAC-SHA-256 when a key is set (anofox_pii_hash_key)
std::string HashHex(const std::string &text, const std::string &key) {
    constexpr unsigned int HASH_BYTES = 8;
    const auto *data = reinterpret_cast<const unsigned char *>(text.data());
    unsigned char hash[EVP_MAX_MD_SIZE];
    if (key.empty()) {
        if (!SHA256(data, text.size(), hash)) {
            throw InvalidInputException("pii: SHA-256 computation failed");
        }
    } else {
        if (key.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
            throw InvalidInputException("anofox_pii_hash_key is too long");
        }
        unsigned int hash_len = 0;
        if (!HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), data, text.size(), hash, &hash_len) ||
            hash_len < HASH_BYTES) {
            throw InvalidInputException("pii: HMAC-SHA-256 computation failed");
        }
    }
    static const char *HEX_DIGITS = "0123456789abcdef";
    std::string hex;
    hex.reserve(2 * HASH_BYTES);
    for (unsigned int i = 0; i < HASH_BYTES; ++i) {
        hex += HEX_DIGITS[hash[i] >> 4];
        hex += HEX_DIGITS[hash[i] & 0x0F];
    }
    return hex;
}

} // namespace

std::string PIIEngine::ApplyMask(const PIIMatch &match, MaskStrategy strategy) const {
    switch (strategy) {
        case MaskStrategy::REDACT:
            return "[" + PIITypeToString(match.type) + "]";

        case MaskStrategy::HASH: {
            // Pseudonym: a hash of the normalised value, so equal values join
            // across formats. Without anofox_pii_hash_key it is an unsalted
            // SHA-256 and no anonymisation: small value spaces (phone numbers,
            // card numbers) can be brute-forced back to the value. With a key
            // that needs the key.
            // Unicode space separators count as spaces: "DE89<NBSP>3704 ..."
            // hashes like "DE89 3704 ...", and so does "DE89 3704\n0044 ..."
            const std::string normalized = NormalizeForHash(match.type, FoldSeparators(match.type, match.matched_text));
            return active_config ? HashHex(normalized, active_config->hash_key)
                                 : HashHex(normalized, PIIConfig::Get().GetHashKey());
        }

        case MaskStrategy::PARTIAL: {
            // Type-specific partial mask, checked against the half rule: a
            // partial mask that reveals more than half of the letters and
            // digits of the value (or is no valid UTF-8, possible for
            // arbitrary pii_mask_value input) falls back to one '*' per
            // character
            const auto *recognizer = GetRecognizer(match.type);
            if (!recognizer) {
                return Utf8Stars(match.matched_text);
            }
            // The type's partial mask reads separators as ASCII spaces (and
            // writes them so); a wrapped IBAN or card number reads as one line
            std::string masked = recognizer->GetPartialMask(FoldSeparators(match.type, match.matched_text));
            if (!IsValidUtf8(masked) ||
                CountLettersAndDigits(masked) > CountLettersAndDigits(match.matched_text) / 2) {
                AnofoxTraceLazy(AnofoxLogLevel::Debug, [&] {
                    return "pii: partial mask of a " + PIITypeToString(match.type) +
                           " value reveals too much, masking it completely";
                });
                return Utf8Stars(match.matched_text);
            }
            return masked;
        }

        case MaskStrategy::ASTERISK:
            // One '*' per character, not per byte
            return Utf8Stars(match.matched_text);

        default:
            return match.matched_text;
    }
}

std::string PIIEngine::MaskValue(const std::string &value, PIIType type, MaskStrategy strategy) const {
    // Nothing to mask in an empty value; a redact label or hash would claim one
    if (value.empty()) {
        return value;
    }
    return ApplyMask(PIIMatch(type, value, 0, value.size(), 1.0), strategy);
}

std::string PIIEngine::Mask(
    const std::string &text,
    MaskStrategy strategy,
    const std::vector<PIIType> &types
) const {
    return Mask(text, strategy, types, PIIConfig::Get().Snapshot());
}

std::string PIIEngine::Mask(
    const std::string &text,
    MaskStrategy strategy,
    const std::vector<PIIType> &types,
    const PIIConfigSnapshot &config
) const {
    return MaskFromMatches(text, Detect(text, types, config), strategy, config);
}

std::string PIIEngine::MaskFromMatches(
    const std::string &text,
    const std::vector<PIIMatch> &matches,
    MaskStrategy strategy,
    const PIIConfigSnapshot &config
) const {
    if (matches.empty()) {
        return text;
    }
    // The HASH strategy reads the hash key and the phone default region of `config`
    const ActiveConfigScope active_scope(config);

    // The matches do not overlap and are sorted by position, so each region
    // of the input is replaced exactly once.
    // Build the result front to back: the text between matches, then each
    // match's mask. Linear in the length of the value also for values with
    // many matches (replacing in place moves the tail once per match).
    std::string result;
    result.reserve(text.size());
    size_t copied = 0;
    for (const auto &match : matches) {
        result.append(text, copied, match.start_pos - copied);
        result += ApplyMask(match, strategy);
        copied = match.end_pos;
    }
    result.append(text, copied, std::string::npos);

    return result;
}

// ============================================================================
// DuckDB Scalar Functions
// ============================================================================

namespace {

// The client context whose interrupt stops NER inference in a scalar function (see
// NERInterruptScope); nullptr when the expression is evaluated without one
static ClientContext *InterruptContext(ExpressionState &state) {
    return state.HasContext() ? &state.GetContext() : nullptr;
}

// The matches of each text. One text stays on the scalar path; without any text
// (an all-NULL chunk) the NER model is not initialized.
std::vector<std::vector<PIIMatch>> DetectTexts(const std::vector<std::string> &texts, const std::vector<PIIType> &types,
                                               const PIIConfigSnapshot &config, size_t max_threads = 1) {
    const auto &engine = PIIEngine::Instance();
    std::vector<std::vector<PIIMatch>> matches;
    if (texts.size() == 1) {
        matches.push_back(engine.Detect(texts[0], types, config));
    } else if (!texts.empty()) {
        matches = engine.DetectBatch(texts, types, config, max_threads);
    }
    return matches;
}

// The arguments of a scalar function call, read per row. A chunk of constants
// counts as one row, whose result becomes a constant vector.
class PIIArguments {
public:
    explicit PIIArguments(DataChunk &args)
        : all_constant_(args.AllConstant()),
          count_(all_constant_ ? MinValue<idx_t>(args.size(), 1) : args.size()),
          formats_(args.ColumnCount()) {
        for (idx_t col = 0; col < args.ColumnCount(); ++col) {
            args.data[col].ToUnifiedFormat(args.size(), formats_[col]);
        }
    }

    bool AllConstant() const {
        return all_constant_;
    }

    idx_t Count() const {
        return count_;
    }

    //! Whether any argument of the row is NULL, which makes its result NULL
    bool HasNull(idx_t row) const {
        return std::any_of(formats_.begin(), formats_.end(), [row](const UnifiedVectorFormat &format) {
            return !format.validity.RowIsValid(format.sel->get_index(row));
        });
    }

    template <class T>
    const T &Get(idx_t col, idx_t row) const {
        const auto &format = formats_[col];
        return UnifiedVectorFormat::GetData<T>(format)[format.sel->get_index(row)];
    }

    std::string GetString(idx_t col, idx_t row) const {
        return Get<string_t>(col, row).GetString();
    }

private:
    bool all_constant_;
    idx_t count_;
    std::vector<UnifiedVectorFormat> formats_;
};

// How to mask one row: the strategy and the type filter (empty = the enabled types)
struct PIIMaskRequest {
    MaskStrategy strategy;
    std::vector<PIIType> types;
};

// Shared implementation of the masking scalars that detect first: masks
// argument 0 of every row as parse_row(row, config) asks. Rows with the same
// type filter are detected as one batch; the strategy may differ per row.
template <class PARSE_ROW>
void ExecutePIIMask(const PIIArguments &arguments, ExpressionState &state, Vector &result, PARSE_ROW &&parse_row) {
    NERInterruptScope interrupt_scope(InterruptContext(state));
    const auto &engine = PIIEngine::Instance();
    // One configuration for the whole statement; all reads go through it
    const auto statement_config = StatementPIIConfig(StatementContext(state));
    const auto &config = *statement_config;

    result.SetVectorType(VectorType::FLAT_VECTOR);
    auto masked = duckdb_compat::FlatData<string_t>(result);

    struct Batch {
        std::vector<std::string> texts;
        std::vector<std::pair<idx_t, MaskStrategy>> rows;  // result row and strategy of each text
    };
    std::map<std::vector<PIIType>, Batch> batches;
    for (idx_t row = 0; row < arguments.Count(); ++row) {
        if (arguments.HasNull(row)) {
            FlatVector::SetNull(result, row, true);
            continue;
        }
        FlatVector::SetNull(result, row, false);
        const PIIMaskRequest request = parse_row(row, config);
        auto &batch = batches[request.types];
        batch.texts.push_back(arguments.GetString(0, row));
        batch.rows.emplace_back(row, request.strategy);
    }

    for (const auto &entry : batches) {
        const auto &batch = entry.second;
        const auto matches = DetectTexts(batch.texts, entry.first, config);
        for (size_t i = 0; i < batch.texts.size(); ++i) {
            masked[batch.rows[i].first] = StringVector::AddString(
                result, engine.MaskFromMatches(batch.texts[i], matches[i], batch.rows[i].second, config));
        }
    }

    if (arguments.AllConstant()) {
        result.SetVectorType(VectorType::CONSTANT_VECTOR);
    }
}

// Shared implementation of the scalars that reduce the matches of a text to one
// value: compute(texts, config) returns one T per non-NULL text of the chunk
template <class T, class COMPUTE>
void ExecutePIISummary(const PIIArguments &arguments, ExpressionState &state, Vector &result, COMPUTE &&compute) {
    NERInterruptScope interrupt_scope(InterruptContext(state));
    const auto statement_config = StatementPIIConfig(StatementContext(state));
    const auto &config = *statement_config;

    result.SetVectorType(VectorType::FLAT_VECTOR);
    auto values = duckdb_compat::FlatData<T>(result);

    std::vector<std::string> texts;
    std::vector<idx_t> rows;  // result row of each text
    texts.reserve(arguments.Count());
    rows.reserve(arguments.Count());
    for (idx_t row = 0; row < arguments.Count(); ++row) {
        if (arguments.HasNull(row)) {
            FlatVector::SetNull(result, row, true);
            continue;
        }
        FlatVector::SetNull(result, row, false);
        texts.push_back(arguments.GetString(0, row));
        rows.push_back(row);
    }

    const auto computed = compute(texts, config);
    for (size_t i = 0; i < rows.size(); ++i) {
        values[rows[i]] = computed[i];
    }

    if (arguments.AllConstant()) {
        result.SetVectorType(VectorType::CONSTANT_VECTOR);
    }
}

// Writes matches into rows offset, offset + 1, ... of a match STRUCT vector
// (GetPIIMatchStructType) that has room for them. Fetches the child data on
// every call: growing the list around it may reallocate the vectors.
void WritePIIMatches(Vector &match_structs, idx_t offset, const std::vector<PIIMatch> &matches) {
    auto &struct_children = StructVector::GetEntries(match_structs);
    auto &type_vec = anofox::VectorRef(struct_children[0]);  // VARCHAR: type
    auto &text_vec = anofox::VectorRef(struct_children[1]);  // VARCHAR: text
    auto type_data = duckdb_compat::FlatData<string_t>(type_vec);
    auto text_data = duckdb_compat::FlatData<string_t>(text_vec);
    auto start_data = duckdb_compat::FlatData<int64_t>(anofox::VectorRef(struct_children[2]));
    auto end_data = duckdb_compat::FlatData<int64_t>(anofox::VectorRef(struct_children[3]));
    auto confidence_data = duckdb_compat::FlatData<double>(anofox::VectorRef(struct_children[4]));
    for (idx_t i = 0; i < matches.size(); i++) {
        const auto &match = matches[i];
        type_data[offset + i] = StringVector::AddString(type_vec, PIITypeToString(match.type));
        text_data[offset + i] = StringVector::AddString(text_vec, match.matched_text);
        start_data[offset + i] = static_cast<int64_t>(match.start_pos);
        end_data[offset + i] = static_cast<int64_t>(match.end_pos);
        confidence_data[offset + i] = match.confidence;
    }
}

// Shared implementation for all detect-style scalars: runs Detect() with the
// given type filter and writes the matches directly into the LIST(STRUCT)
// result vector. The input is normalized once per chunk and match rows are
// written into the list child vectors without per-row Value materialization.
void ExecutePIIDetectToList(DataChunk &args, ExpressionState &state, Vector &result, const std::vector<PIIType> &filter) {
    // One configuration for the whole statement; all reads go through it
    const auto config = StatementPIIConfig(StatementContext(state));
    result.SetVectorType(VectorType::FLAT_VECTOR);

    // Get list entries data and child struct vector
    auto list_entries = duckdb_compat::FlatData<list_entry_t>(result);
    auto &child_struct = ListVector::GetEntry(result);

    // Reset list size
    ListVector::SetListSize(result, 0);

    UnifiedVectorFormat input_data;
    args.data[0].ToUnifiedFormat(args.size(), input_data);
    auto input_values = UnifiedVectorFormat::GetData<string_t>(input_data);

    std::vector<std::string> texts;
    texts.reserve(args.size());
    for (idx_t row = 0; row < args.size(); ++row) {
        const auto input_idx = input_data.sel->get_index(row);
        if (input_data.validity.RowIsValid(input_idx)) texts.push_back(input_values[input_idx].GetString());
    }
    const auto batch_matches = DetectTexts(texts, filter, *config);
    size_t valid_row = 0;

    for (idx_t row = 0; row < args.size(); row++) {
        auto input_idx = input_data.sel->get_index(row);
        if (!input_data.validity.RowIsValid(input_idx)) {
            FlatVector::SetNull(result, row, true);
            continue;
        }
        FlatVector::SetNull(result, row, false);

        const auto &matches = batch_matches[valid_row++];

        // Set list entry for this row and reserve space in the child vector
        auto offset = ListVector::GetListSize(result);
        list_entries[row].offset = offset;
        list_entries[row].length = matches.size();
        ListVector::Reserve(result, offset + matches.size());
        WritePIIMatches(child_struct, offset, matches);
        ListVector::SetListSize(result, offset + matches.size());
    }

    // Fix for constant folding: Convert to CONSTANT_VECTOR when all inputs are constant
    // This prevents assertion failures in DuckDB's expression evaluator which expects
    // constant input arguments to produce constant result vectors
    if (args.AllConstant()) {
        result.SetVectorType(VectorType::CONSTANT_VECTOR);
    }
}

// anofox_tab_pii_detect(text) -> LIST(STRUCT(...)) of matches (alias: pii_detect)
// Returns idiomatic DuckDB types that can be queried with unnest, dot notation, etc.
struct PIIDetectFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        NERInterruptScope interrupt_scope(InterruptContext(state));
        ExecutePIIDetectToList(args, state, result, {});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// anofox_tab_pii_mask(text, strategy) -> masked text (alias: pii_mask)
struct PIIMaskFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        const PIIArguments arguments(args);
        ExecutePIIMask(arguments, state, result, [&](idx_t row, const PIIConfigSnapshot &) {
            return PIIMaskRequest {ParseMaskStrategy(arguments.GetString(1, row)), {}};
        });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_mask", {LogicalType::VARCHAR, LogicalType::VARCHAR},
                              LogicalType::VARCHAR, Execute);
    }
};

// anofox_tab_pii_mask(text, strategy, types) -> masked text for only the named PII types
struct PIIMaskWithTypesFunction {
    static std::vector<PIIType> ParseTypesList(const list_entry_t &entry,
                                               const UnifiedVectorFormat &child_format,
                                               const string_t *child_data) {
        if (entry.length == 0) {
            throw InvalidInputException("pii_mask: types list cannot be empty");
        }
        std::vector<PIIType> parsed_types;
        for (idx_t j = 0; j < entry.length; j++) {
            const auto child_idx = child_format.sel->get_index(entry.offset + j);
            if (!child_format.validity.RowIsValid(child_idx)) {
                throw InvalidInputException("pii_mask: types list cannot contain NULL");
            }
            std::string token = child_data[child_idx].GetString();
            StringUtil::Trim(token);
            if (token.empty()) {
                throw InvalidInputException("pii_mask: types list cannot contain empty strings");
            }
            if (StringUtil::Upper(token) == "DEFAULT") {
                for (int t = 0; t < static_cast<int>(PIIType::UNKNOWN); t++) {
                    const auto type = static_cast<PIIType>(t);
                    if (!IsOptInPIIType(type) &&
                        std::find(parsed_types.begin(), parsed_types.end(), type) == parsed_types.end()) {
                        parsed_types.push_back(type);
                    }
                }
                continue;
            }
            auto pii_type = StringToPIIType(token);
            if (pii_type == PIIType::UNKNOWN) {
                throw InvalidInputException("Unknown PII type: " + token);
            }
            if (std::find(parsed_types.begin(), parsed_types.end(), pii_type) == parsed_types.end()) {
                parsed_types.push_back(pii_type);
            }
        }
        return parsed_types;
    }

    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        const PIIArguments arguments(args);
        UnifiedVectorFormat child_fmt;
        auto &elem_vec = ListVector::GetEntry(args.data[2]);
        elem_vec.ToUnifiedFormat(ListVector::GetListSize(args.data[2]), child_fmt);
        const auto child_data = UnifiedVectorFormat::GetData<string_t>(child_fmt);

        ExecutePIIMask(arguments, state, result, [&](idx_t row, const PIIConfigSnapshot &) {
            // An invalid strategy is reported before an invalid type
            const auto strategy = ParseMaskStrategy(arguments.GetString(1, row));
            return PIIMaskRequest {strategy, ParseTypesList(arguments.Get<list_entry_t>(2, row), child_fmt, child_data)};
        });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_mask",
                              {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR),
                               LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR))},
                              LogicalType(LogicalTypeId::VARCHAR), Execute);
    }
};

// anofox_tab_pii_mask with default strategy (redact)
struct PIIMaskDefaultFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIMask(PIIArguments(args), state, result, [](idx_t, const PIIConfigSnapshot &) {
            return PIIMaskRequest {MaskStrategy::REDACT, {}};
        });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_mask", {LogicalType::VARCHAR},
                              LogicalType::VARCHAR, Execute);
    }
};

// anofox_tab_pii_contains(text) -> boolean (true if any PII found) (alias: pii_contains)
struct PIIContainsFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIISummary<bool>(PIIArguments(args), state, result,
                                [](const std::vector<std::string> &texts, const PIIConfigSnapshot &config) {
                                    return PIIEngine::Instance().ContainsBatch(texts, {}, config);
                                });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_contains", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// anofox_tab_pii_count(text) -> integer (count of PII matches) (alias: pii_count)
struct PIICountFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIISummary<int64_t>(PIIArguments(args), state, result,
                                   [](const std::vector<std::string> &texts, const PIIConfigSnapshot &config) {
                                       std::vector<int64_t> counts;
                                       counts.reserve(texts.size());
                                       for (const auto &matches : DetectTexts(texts, {}, config)) {
                                           counts.push_back(static_cast<int64_t>(matches.size()));
                                       }
                                       return counts;
                                   });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_count", {LogicalType::VARCHAR},
                              LogicalType::BIGINT, Execute);
    }
};

// ============================================================================
// Individual Validation Functions
// ============================================================================

// Template for type-specific validators
template<PIIType Type>
struct PIIIsValidFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        auto &engine = PIIEngine::Instance();
        // anofox_pii_deep_validation (phone numbers) as of the statement start
        const auto config = StatementPIIConfig(StatementContext(state));
        const ActiveConfigScope active_scope(*config);

        UnaryExecutor::Execute<string_t, bool>(
            args.data[0], result, args.size(),
            [&](string_t input) {
                std::string text = input.GetString();
                return engine.ValidateType(text, Type);
            }
        );
    }
};

// pii_is_valid_ssn(text) -> boolean
struct PIIIsValidSSNFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        PIIIsValidFunction<PIIType::US_SSN>::Execute(args, state, result);
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_is_valid_ssn", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// pii_is_valid_iban(text) -> boolean
struct PIIIsValidIBANFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        PIIIsValidFunction<PIIType::IBAN>::Execute(args, state, result);
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_is_valid_iban", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// pii_is_valid_credit_card(text) -> boolean
struct PIIIsValidCreditCardFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        PIIIsValidFunction<PIIType::CREDIT_CARD>::Execute(args, state, result);
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_is_valid_credit_card", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// pii_is_valid_nino(text) -> boolean (UK National Insurance Number)
struct PIIIsValidNINOFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        PIIIsValidFunction<PIIType::UK_NINO>::Execute(args, state, result);
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_is_valid_nino", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// pii_is_valid_de_tax_id(text) -> boolean (German Tax ID)
struct PIIIsValidDETaxIDFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        PIIIsValidFunction<PIIType::DE_TAX_ID>::Execute(args, state, result);
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_is_valid_de_tax_id", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// pii_is_valid_crypto_address(text) -> boolean (Bitcoin/Ethereum)
struct PIIIsValidCryptoFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        PIIIsValidFunction<PIIType::CRYPTO_ADDRESS>::Execute(args, state, result);
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_is_valid_crypto_address", {LogicalType::VARCHAR},
                              LogicalType::BOOLEAN, Execute);
    }
};

// ============================================================================
// Type-Specific Detection Functions
// ============================================================================

// pii_detect_emails(text) -> LIST(STRUCT(...))
struct PIIDetectEmailsFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIDetectToList(args, state, result, {PIIType::EMAIL});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect_emails", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// pii_detect_phones(text) -> LIST(STRUCT(...))
struct PIIDetectPhonesFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIDetectToList(args, state, result, {PIIType::PHONE});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect_phones", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// pii_detect_credit_cards(text) -> LIST(STRUCT(...))
struct PIIDetectCreditCardsFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIDetectToList(args, state, result, {PIIType::CREDIT_CARD});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect_credit_cards", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// pii_detect_ssns(text) -> LIST(STRUCT(...))
struct PIIDetectSSNsFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIDetectToList(args, state, result, {PIIType::US_SSN});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect_ssns", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// pii_detect_names(text) -> LIST(STRUCT(...))
struct PIIDetectNamesFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        NERInterruptScope interrupt_scope(InterruptContext(state));
        ExecutePIIDetectToList(args, state, result, {PIIType::NAME});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect_names", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// pii_detect_ibans(text) -> LIST(STRUCT(...))
struct PIIDetectIBANsFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIDetectToList(args, state, result, {PIIType::IBAN});
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_detect_ibans", {LogicalType::VARCHAR},
                              GetPIIMatchListType(), Execute);
    }
};

// ============================================================================
// Batch Detection Function
// ============================================================================

// pii_detect_batch(texts VARCHAR[]) -> LIST(LIST(STRUCT(...)))
// Returns an array of results, one for each input text; a NULL list gives NULL,
// a NULL text in a list a NULL result list
struct PIIDetectBatchFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        NERInterruptScope interrupt_scope(InterruptContext(state));
        const auto config = StatementPIIConfig(StatementContext(state));

        // A chunk of constants counts as one row, whose result becomes a constant vector
        const bool all_constant = args.AllConstant();
        const idx_t row_count = all_constant ? MinValue<idx_t>(args.size(), 1) : args.size();

        UnifiedVectorFormat list_format;
        args.data[0].ToUnifiedFormat(args.size(), list_format);
        const auto lists = UnifiedVectorFormat::GetData<list_entry_t>(list_format);
        UnifiedVectorFormat text_format;
        ListVector::GetEntry(args.data[0]).ToUnifiedFormat(ListVector::GetListSize(args.data[0]), text_format);
        const auto text_values = UnifiedVectorFormat::GetData<string_t>(text_format);

        // The non-NULL texts of all lists of the chunk, detected as one batch
        std::vector<std::string> texts;
        idx_t element_count = 0;
        for (idx_t row = 0; row < row_count; row++) {
            const auto list_idx = list_format.sel->get_index(row);
            if (!list_format.validity.RowIsValid(list_idx)) {
                continue;
            }
            const auto &list = lists[list_idx];
            element_count += list.length;
            for (idx_t i = 0; i < list.length; i++) {
                const auto text_idx = text_format.sel->get_index(list.offset + i);
                if (text_format.validity.RowIsValid(text_idx)) {
                    texts.push_back(text_values[text_idx].GetString());
                }
            }
        }
        const auto text_matches = DetectTexts(texts, {}, *config);
        idx_t match_count = 0;
        for (const auto &matches : text_matches) {
            match_count += matches.size();
        }

        // Write the lists at both levels; Reserve before fetching any data pointer
        result.SetVectorType(VectorType::FLAT_VECTOR);
        ListVector::Reserve(result, element_count);
        auto &inner_lists = ListVector::GetEntry(result);
        ListVector::Reserve(inner_lists, match_count);
        auto &match_structs = ListVector::GetEntry(inner_lists);
        auto outer_entries = duckdb_compat::FlatData<list_entry_t>(result);
        auto inner_entries = duckdb_compat::FlatData<list_entry_t>(inner_lists);

        size_t next_text = 0;
        idx_t next_element = 0;
        idx_t next_match = 0;
        for (idx_t row = 0; row < row_count; row++) {
            const auto list_idx = list_format.sel->get_index(row);
            if (!list_format.validity.RowIsValid(list_idx)) {
                FlatVector::SetNull(result, row, true);
                continue;
            }
            FlatVector::SetNull(result, row, false);
            const auto &list = lists[list_idx];
            outer_entries[row].offset = next_element;
            outer_entries[row].length = list.length;
            for (idx_t i = 0; i < list.length; i++, next_element++) {
                inner_entries[next_element].offset = next_match;
                inner_entries[next_element].length = 0;
                const bool valid = text_format.validity.RowIsValid(text_format.sel->get_index(list.offset + i));
                FlatVector::SetNull(inner_lists, next_element, !valid);
                if (!valid) {
                    continue;
                }
                const auto &matches = text_matches[next_text++];
                inner_entries[next_element].length = matches.size();
                WritePIIMatches(match_structs, next_match, matches);
                next_match += matches.size();
            }
        }
        ListVector::SetListSize(inner_lists, match_count);
        ListVector::SetListSize(result, element_count);

        if (all_constant) {
            result.SetVectorType(VectorType::CONSTANT_VECTOR);
        }
    }

    static ScalarFunction GetFunction() {
        // Input: LIST(VARCHAR), Output: LIST(LIST(STRUCT(...)))
        auto inner_list = GetPIIMatchListType();
        auto outer_list = LogicalType::LIST(inner_list);

        return ScalarFunction("anofox_tab_pii_detect_batch",
                              {LogicalType::LIST(LogicalType::VARCHAR)},
                              outer_list, Execute);
    }
};

// ============================================================================
// Advanced Masking Functions
// ============================================================================

// pii_mask_column(value, pii_type, strategy) -> VARCHAR
// Masks a specific PII type in the value using the given strategy
// Useful for UPDATE statements where you know the column contains a specific PII type
struct PIIMaskColumnFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        // The type and strategy are read per row; a NULL argument yields NULL for that row.
        // A value without a match of the requested type stays as it is.
        const PIIArguments arguments(args);
        ExecutePIIMask(arguments, state, result, [&](idx_t row, const PIIConfigSnapshot &) {
            const auto type_name = arguments.GetString(1, row);
            const auto pii_type = StringToPIIType(type_name);
            if (pii_type == PIIType::UNKNOWN) {
                throw InvalidInputException("Unknown PII type: %s", type_name);
            }
            return PIIMaskRequest {ParseMaskStrategy(arguments.GetString(2, row)), {pii_type}};
        });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_mask_column",
                              {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR},
                              LogicalType::VARCHAR, Execute);
    }
};

// pii_mask_value(value, pii_type, strategy) -> VARCHAR
// Masks the whole non-NULL value as the given PII type, without detection: for
// columns known to hold PII where detection finds nothing ('Li', '01511234567').
// Type and strategy are read per row; a NULL argument yields NULL.
struct PIIMaskValueFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        auto &engine = PIIEngine::Instance();
        // The key and the phone default region of the HASH strategy, as of the statement start
        const auto config = StatementPIIConfig(StatementContext(state));
        const ActiveConfigScope active_scope(*config);

        TernaryExecutor::Execute<string_t, string_t, string_t, string_t>(
            args.data[0], args.data[1], args.data[2], result, args.size(),
            [&](string_t input, string_t type_str, string_t strategy_str) {
                auto pii_type = StringToPIIType(type_str.GetString());
                if (pii_type == PIIType::UNKNOWN) {
                    throw InvalidInputException("Unknown PII type: %s", type_str.GetString());
                }
                auto strategy = ParseMaskStrategy(strategy_str.GetString());
                return StringVector::AddString(result, engine.MaskValue(input.GetString(), pii_type, strategy));
            }
        );
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_mask_value",
                              {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR},
                              LogicalType::VARCHAR, Execute);
    }
};

// pii_redact_column(value, strategy) -> VARCHAR
// Shorthand for masking without specifying type - masks all PII types
struct PIIRedactColumnFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        // The strategy is read per row; a NULL argument yields NULL for that row.
        const PIIArguments arguments(args);
        ExecutePIIMask(arguments, state, result, [&](idx_t row, const PIIConfigSnapshot &) {
            return PIIMaskRequest {ParseMaskStrategy(arguments.GetString(1, row)), {}};
        });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_redact_column",
                              {LogicalType::VARCHAR, LogicalType::VARCHAR},
                              LogicalType::VARCHAR, Execute);
    }
};

// pii_redact_column(value) -> VARCHAR (overload with default strategy)
struct PIIRedactColumnDefaultFunction {
    static void Execute(DataChunk &args, ExpressionState &state, Vector &result) {
        ExecutePIIMask(PIIArguments(args), state, result, [](idx_t, const PIIConfigSnapshot &config) {
            return PIIMaskRequest {config.default_mask_strategy, {}};
        });
    }

    static ScalarFunction GetFunction() {
        return ScalarFunction("anofox_tab_pii_redact_column",
                              {LogicalType::VARCHAR},
                              LogicalType::VARCHAR, Execute);
    }
};

// ============================================================================
// pii_status() Table Function
// ============================================================================

struct PIIStatusState : public GlobalTableFunctionState {
    idx_t current_index = 0;
    std::vector<PIIType> types;

    PIIStatusState() {
        types = PIIEngine::Instance().GetSupportedTypes();
    }
};

unique_ptr<GlobalTableFunctionState> PIIStatusInit(ClientContext &, TableFunctionInitInput &) {
    return make_uniq<PIIStatusState>();
}

unique_ptr<FunctionData> PIIStatusBind(ClientContext &, TableFunctionBindInput &,
                                        vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_status");

    names.emplace_back("pii_type");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("recognizer_name");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("enabled");
    return_types.emplace_back(LogicalTypeId::BOOLEAN);

    names.emplace_back("pattern_info");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    return nullptr;
}

void PIIStatusFunction(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
    auto &state = input.global_state->Cast<PIIStatusState>();

    if (state.current_index >= state.types.size()) {
        duckdb_compat::SetChildCardinality(output, 0);
        return;
    }

    // Static maps for recognizer metadata
    static const std::unordered_map<PIIType, std::string> recognizer_names = {
        {PIIType::EMAIL, "Email"},
        {PIIType::PHONE, "Phone"},
        {PIIType::CREDIT_CARD, "Credit Card"},
        {PIIType::US_SSN, "US SSN"},
        {PIIType::IP_ADDRESS, "IP Address"},
        {PIIType::IBAN, "IBAN"},
        {PIIType::DE_TAX_ID, "German Tax ID"},
        {PIIType::URL, "URL"},
        {PIIType::NAME, "Person Name"},
        {PIIType::ORGANIZATION, "Organization Name"},
        {PIIType::LOCATION, "Location"},
        {PIIType::MISC, "Miscellaneous Entity"},
        {PIIType::US_PASSPORT, "US Passport"},
        {PIIType::CRYPTO_ADDRESS, "Crypto Address"},
        {PIIType::UK_NINO, "UK NINO"},
        {PIIType::MAC_ADDRESS, "MAC Address"},
        {PIIType::API_KEY, "API Key"},
        {PIIType::DATE_OF_BIRTH, "Date of Birth"},
        {PIIType::DE_SVNR, "German Social Insurance Number"},
        {PIIType::DE_KVNR, "German Health Insurance Number"},
        {PIIType::DE_ID_CARD, "German ID Card / Passport"},
        {PIIType::POSTAL_CODE, "Postal Code"},
        {PIIType::UNKNOWN, "Unknown"}
    };

    static const std::unordered_map<PIIType, std::string> pattern_info = {
        {PIIType::EMAIL, "RFC 5322 email pattern"},
        {PIIType::PHONE, "International (+XX, 00XX) and national (0XX) formats; compact numbers after a phone keyword"},
        {PIIType::CREDIT_CARD, "Card brand prefixes (IIN) with Luhn validation"},
        {PIIType::US_SSN, "XXX-XX-XXXX format with area validation"},
        {PIIType::IP_ADDRESS, "IPv4 and IPv6 formats"},
        {PIIType::IBAN, "ISO 13616: registered country, its length and MOD-97 checksum"},
        {PIIType::DE_TAX_ID, "11-digit Steueridentifikationsnummer"},
        {PIIType::URL, "HTTP, HTTPS, FTP and FTPS URLs"},
#if HAVE_NER_GGML
        {PIIType::NAME, "ggml NER model (anofox_tab_text_ner_model), PER entities; name dictionary fallback"},
        {PIIType::ORGANIZATION, "ggml NER model (anofox_tab_text_ner_model), ORG entities (companies, institutions)"},
        {PIIType::LOCATION, "ggml NER model (anofox_tab_text_ner_model), LOC entities (cities, countries, regions)"},
        {PIIType::MISC, "ggml NER model distilbert-en only, MISC entities (events, nationalities, products)"},
#else
        {PIIType::NAME, "Dictionary-based name detection (200+ first names)"},
        {PIIType::ORGANIZATION, "Needs the NER model, which this build does not include"},
        {PIIType::LOCATION, "Needs the NER model, which this build does not include"},
        {PIIType::MISC, "Needs the NER model, which this build does not include"},
#endif
        {PIIType::US_PASSPORT, "Letter + 8 digits"},
        {PIIType::CRYPTO_ADDRESS, "Bitcoin (P2PKH/P2SH/SegWit) and Ethereum"},
        {PIIType::UK_NINO, "UK National Insurance Number format"},
        {PIIType::MAC_ADDRESS, "Colon/hyphen/dot formats; bare hex needs letter+digit"},
        {PIIType::API_KEY, "AWS/GitHub tokens and high-entropy strings"},
        {PIIType::DATE_OF_BIRTH, "Date after a birth keyword (geb., Geburtsdatum, DOB, born on), real calendar date"},
        {PIIType::DE_SVNR, "Rentenversicherungsnummer with check digit"},
        {PIIType::DE_KVNR, "Krankenversichertennummer: letter + 9 digits with check digit, after a keyword (KVNR, Versichertennummer, eGK)"},
        {PIIType::DE_ID_CARD, "9-character document number; check digit or keyword (Personalausweis, Reisepass) required"},
        {PIIType::POSTAL_CODE, "DE/AT/CH, NL and UK postcodes next to an address (off by default)"},
        {PIIType::UNKNOWN, "Unknown pattern"}
    };

    const auto config = StatementPIIConfig(&context);

    // Calculate how many rows to output in this batch
    idx_t remaining = state.types.size() - state.current_index;
    idx_t count = MinValue<idx_t>(remaining, STANDARD_VECTOR_SIZE);

    duckdb_compat::SetChildCardinality(output, count);

    for (idx_t i = 0; i < count; i++) {
        PIIType type = state.types[state.current_index + i];

        // Column 0: pii_type
        output.SetValue(0, i, Value(PIITypeToString(type)));

        // Column 1: recognizer_name
        auto name_it = recognizer_names.find(type);
        std::string name = (name_it != recognizer_names.end()) ? name_it->second : "Unknown";
        output.SetValue(1, i, Value(name));

        // Column 2: enabled under anofox_pii_enabled_types (opt-in types are off by default)
        output.SetValue(2, i, Value::BOOLEAN(config->IsTypeEnabled(type)));

        // Column 3: pattern_info
        auto info_it = pattern_info.find(type);
        std::string info = (info_it != pattern_info.end()) ? info_it->second : "No description";
        output.SetValue(3, i, Value(info));
    }

    state.current_index += count;
}

TableFunction CreatePIIStatusFunction() {
    return TableFunction("anofox_tab_pii_status", {}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIStatusFunction), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIStatusBind), PIIStatusInit);
}

// ============================================================================
// anofox_ner_status() Table Function
// ============================================================================

struct NERStatusState : public GlobalTableFunctionState {
    bool returned = false;
};

unique_ptr<GlobalTableFunctionState> NERStatusInit(ClientContext &, TableFunctionInitInput &) {
    return make_uniq<NERStatusState>();
}

unique_ptr<FunctionData> NERStatusBind(ClientContext &, TableFunctionBindInput &,
                                       vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
    PostHogTelemetry::Instance().RecordFunctionCall("anofox_ner_status");

    names.emplace_back("onnx_available");
    return_types.emplace_back(LogicalTypeId::BOOLEAN);

    names.emplace_back("model_status");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("model_path");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("model_size_mb");
    return_types.emplace_back(LogicalTypeId::DOUBLE);

    names.emplace_back("status_message");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("backend");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("max_batch_size");
    return_types.emplace_back(LogicalTypeId::UBIGINT);

    // Same value as onnx_available, whose name dates from the former ONNX backend
    names.emplace_back("ner_available");
    return_types.emplace_back(LogicalTypeId::BOOLEAN);

    return nullptr;
}

void NERStatusFunction(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
    NERInterruptScope interrupt_scope(&context);
    auto &state = input.global_state->Cast<NERStatusState>();

    if (state.returned) {
        duckdb_compat::SetChildCardinality(output, 0);
        return;
    }

    duckdb_compat::SetChildCardinality(output, 1);

#if HAVE_NER_GGML
    auto &ner = NERModelManager::Instance();
    // Single consistent snapshot: status, message and paths are read under
    // one lock so a concurrently loading model cannot produce torn strings
    auto snapshot = ner.GetStatusSnapshot();

    output.data[5].SetValue(0, Value("ggml"));
    output.data[6].SetValue(0, Value::UBIGINT(snapshot.max_batch_size));

    // onnx_available (keep column name for backward compatibility)
    output.data[0].SetValue(0, Value::BOOLEAN(true));
    output.data[7].SetValue(0, Value::BOOLEAN(true));

    // model_status
    output.data[1].SetValue(0, Value(NERStatusLabel(snapshot.status)));

    // model_path
    output.data[2].SetValue(0, Value(snapshot.model_path));

    // model_size_mb
    output.data[3].SetValue(0, Value::DOUBLE(ner.GetModelSizeMB()));

    // status_message
    output.data[4].SetValue(0, Value(snapshot.message));
#else
    // ggml not compiled in
    output.data[5].SetValue(0, Value("ggml"));
    output.data[6].SetValue(0, Value::UBIGINT(0));
    output.data[0].SetValue(0, Value::BOOLEAN(false));
    output.data[7].SetValue(0, Value::BOOLEAN(false));
    output.data[1].SetValue(0, Value("NOT_AVAILABLE"));
    output.data[2].SetValue(0, Value("N/A"));
    output.data[3].SetValue(0, Value::DOUBLE(0.0));
    output.data[4].SetValue(0, Value("ggml not compiled in - using dictionary fallback for NAME detection"));
#endif

    state.returned = true;
}

TableFunction CreateNERStatusFunction() {
    return TableFunction("anofox_ner_status", {}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, NERStatusFunction), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, NERStatusBind), NERStatusInit);
}

// ============================================================================
// Shared by the PII table functions
// ============================================================================
//
// pii_scan_query and pii_audit_query read a subquery argument, chunk by chunk, as part of the
// caller's own query. pii_scan_table and pii_audit_table resolve a table name and its columns and
// are replaced by a call of them. So all four see what the caller sees: TEMP tables, the changes
// of an open transaction, the search path.

// One column of the input: its position and type, and whether it is scanned
struct PIIScanColumn {
    std::string name;
    LogicalType type;
    idx_t input_idx;
    bool scan;
};

// Whether a column of this type holds text: VARCHAR (JSON included) or a nested type (STRUCT,
// LIST, ARRAY, MAP, UNION, in any combination) with a VARCHAR somewhere inside. Such a column
// is scanned as its VARCHAR rendering ({'email': max@web.de}, [a@x.de, b@y.de]); numbers,
// dates, BLOBs and nested types of only those hold no free text and are skipped.
static bool ContainsText(const LogicalType &type) {
    switch (type.id()) {
    case LogicalTypeId::VARCHAR:
        return true;
    case LogicalTypeId::LIST:
        return ContainsText(ListType::GetChildType(type));
    case LogicalTypeId::ARRAY:
        return ContainsText(ArrayType::GetChildType(type));
    case LogicalTypeId::MAP:
        return ContainsText(MapType::KeyType(type)) || ContainsText(MapType::ValueType(type));
    case LogicalTypeId::STRUCT:
    case LogicalTypeId::UNION:
        for (const auto &child : StructType::GetChildTypes(type)) {
            if (ContainsText(child.second)) {
                return true;
            }
        }
        return false;
    default:
        return false;
    }
}

// The names and types of the columns of a table or query
struct PIISourceColumns {
    vector<string> names;
    vector<LogicalType> types;
};

// The columns of the subquery argument
static PIISourceColumns PIIQueryColumns(const TableFunctionBindInput &input) {
    PIISourceColumns source;
    for (const auto &name : input.input_table_names) {
        source.names.push_back(duckdb_compat::Str(name));
    }
    source.types = input.input_table_types;
    return source;
}

// The columns of a table or view as the caller sees it; a missing table is a BinderException
static PIISourceColumns PIITableColumns(ClientContext &context, const std::string &function_name,
                                        const std::string &table_name) {
    PIISourceColumns source;
    for (auto &column : RequireRelationColumns(context, function_name, table_name, {}, true)) {
        source.names.push_back(std::move(column.name));
        source.types.push_back(std::move(column.type));
    }
    return source;
}

// The columns a scan reports, in input order. Without a filter: every column, columns that hold
// text (ContainsText) scanned and the others marked as skipped. With a filter: exactly the named
// columns (matched case-insensitively, an unknown name is an error), all scanned: a column of any
// other type is read as its VARCHAR rendering.
static std::vector<PIIScanColumn> PlanPIIColumns(const std::string &function_name, const std::string &source_name,
                                                 const PIISourceColumns &source, const vector<string> &column_filter) {
    std::vector<bool> selected(source.names.size(), false);
    if (column_filter.empty()) {
        for (idx_t i = 0; i < source.names.size(); i++) {
            selected[i] = ContainsText(source.types[i]);
        }
    } else {
        for (auto idx : MatchColumnNames(function_name, source_name, source.names, column_filter)) {
            selected[idx] = true;
        }
    }

    std::vector<PIIScanColumn> plan;
    for (idx_t i = 0; i < source.names.size(); i++) {
        if (selected[i] || column_filter.empty()) {
            plan.push_back(PIIScanColumn {source.names[i], source.types[i], i, selected[i]});
        }
    }
    return plan;
}

// The non-NULL values of a column of the chunk as text, appended to texts, and their row numbers,
// appended to rows
static void CollectPIITexts(ClientContext &context, DataChunk &input, const PIIScanColumn &column,
                            std::vector<std::string> &texts, std::vector<idx_t> &rows) {
    const auto collect = [&](Vector &values) {
        UnifiedVectorFormat format;
        values.ToUnifiedFormat(input.size(), format);
        const auto data = UnifiedVectorFormat::GetData<string_t>(format);
        for (idx_t row = 0; row < input.size(); row++) {
            const auto idx = format.sel->get_index(row);
            if (format.validity.RowIsValid(idx)) {
                texts.push_back(data[idx].GetString());
                rows.push_back(row);
            }
        }
    };
    auto &source = input.data[column.input_idx];
    if (column.type.id() == LogicalTypeId::VARCHAR) {
        collect(source);
        return;
    }
    Vector rendered(LogicalType {LogicalTypeId::VARCHAR});
    VectorOperations::Cast(context, source, rendered, input.size());
    collect(rendered);
}

// 'text' as an SQL string literal
static std::string PIIStringLiteral(const std::string &text) {
    return "'" + EscapeSqlStringLiteral(text) + "'";
}

// The column filter of the PII table functions: a list of column names (['a', 'b']) or a
// comma-separated string ('a, b'; a name with a comma in double quotes), given by name
// (columns := ...) or, for pii_scan_table / pii_audit_table, as the second argument. NULL or an
// empty list means every column that holds text.
static const char *PII_COLUMNS_PARAMETER = "columns";

static vector<string> ParsePIIColumnFilter(const TableFunctionBindInput &input, const std::string &function_name) {
    const Value *columns = nullptr;
    if (input.inputs.size() > 1) {
        columns = &input.inputs[1];
    }
    const auto *named = duckdb_compat::FindNamedParameter(input.named_parameters, PII_COLUMNS_PARAMETER);
    if (named) {
        if (columns) {
            throw BinderException("%s: give the column filter either as the second argument or as columns := ..., "
                                  "not both",
                                  function_name);
        }
        columns = named;
    }
    vector<string> column_filter;
    if (!columns || columns->IsNull()) {
        return column_filter;
    }
    const auto reject_type = [&] {
        throw BinderException("%s: columns must be a VARCHAR ('a, b') or a VARCHAR[] (['a', 'b']), got %s",
                              function_name, columns->type().ToString());
    };
    if (columns->type().id() == LogicalTypeId::VARCHAR) {
        column_filter = ParseCommaSeparatedColumns(StringValue::Get(*columns));
    } else if (columns->type().id() == LogicalTypeId::LIST) {
        for (const auto &name : ListValue::GetChildren(*columns)) {
            if (name.IsNull()) {
                throw BinderException("%s: columns must not contain NULL", function_name);
            }
            if (name.type().id() != LogicalTypeId::VARCHAR) {
                reject_type();
            }
            column_filter.push_back(StringValue::Get(name));
        }
    } else {
        reject_type();
    }
    AnofoxTrace(AnofoxLogLevel::Debug,
                function_name + ": column filter of " + std::to_string(column_filter.size()) + " column(s)");
    return column_filter;
}

// include_values := false keeps the matched text out of the result of the PII table functions:
// each match reads as its type label ("[EMAIL]"). Default true.
static const char *PII_INCLUDE_VALUES_PARAMETER = "include_values";

static void AddPIIIncludeValuesParameter(TableFunction &function) {
    duckdb_compat::AddNamedParameter(function, PII_INCLUDE_VALUES_PARAMETER, LogicalType(LogicalTypeId::BOOLEAN));
}

static bool ParsePIIIncludeValues(const TableFunctionBindInput &input, const std::string &function_name) {
    const auto *include_values = duckdb_compat::FindNamedParameter(input.named_parameters, PII_INCLUDE_VALUES_PARAMETER);
    if (!include_values) {
        return true;
    }
    if (include_values->IsNull()) {
        throw BinderException("%s: include_values must not be NULL", function_name);
    }
    return include_values->GetValue<bool>();
}

// ============================================================================
// pii_audit_query() / pii_audit_table() Table Functions - Row-level PII audit
// ============================================================================

// The strategy of the masked_value column; NULL or omitted: anofox_pii_default_mask_strategy
static const char *PII_MASK_STRATEGY_PARAMETER = "mask_strategy";

static std::optional<MaskStrategy> ParsePIIMaskStrategy(const TableFunctionBindInput &input) {
    const auto *strategy = duckdb_compat::FindNamedParameter(input.named_parameters, PII_MASK_STRATEGY_PARAMETER);
    if (!strategy || strategy->IsNull()) {
        return std::nullopt;
    }
    return ParseMaskStrategy(strategy->ToString());
}

struct PIIAuditQueryBindData : public TableFunctionData {
    std::vector<PIIScanColumn> columns;         // The scanned columns only
    IdColumn id_column;                         // Optional pass-through identifier (#108)
    idx_t id_input_idx = 0;                     // Its position in the input
    bool include_values = true;                 // false: no matched text in clear in the output
    std::optional<MaskStrategy> mask_strategy;  // Unset = anofox_pii_default_mask_strategy
};

struct PIIAuditTableResult {
    int64_t row_id;
    std::string column_name;
    PIIType pii_type;
    std::string original_value;
    std::string masked_value;
    std::string matched_text;
    int64_t start_pos;
    int64_t end_pos;
    double confidence;
    Value id_value;  // id_column value of the row (unused without id_column)

    PIIAuditTableResult() : row_id(0), pii_type(PIIType::UNKNOWN),
                            start_pos(0), end_pos(0), confidence(0.0) {}
};

// The configuration snapshot of the whole audit, and the rows read so far. A query with several
// pipelines (UNION ALL) has one local state per pipeline, so the counter is atomic.
struct PIIAuditQueryState : public GlobalTableFunctionState {
    std::shared_ptr<const PIIConfigSnapshot> config;
    std::atomic<int64_t> rows_read {0};
};

// The matches of the current input chunk that are not emitted yet: neither the input nor the
// full match set is materialized
struct PIIAuditQueryLocalState : public LocalTableFunctionState {
    bool chunk_ingested = false;  // the current input chunk is in `pending`
    std::vector<PIIAuditTableResult> pending;
    idx_t pending_offset = 0;
};

static unique_ptr<GlobalTableFunctionState> PIIAuditQueryInit(ClientContext &context, TableFunctionInitInput &) {
    auto state = make_uniq<PIIAuditQueryState>();
    state->config = StatementPIIConfig(&context);
    return state;
}

static unique_ptr<LocalTableFunctionState> PIIAuditQueryInitLocal(ExecutionContext &, TableFunctionInitInput &,
                                                                  GlobalTableFunctionState *) {
    return make_uniq<PIIAuditQueryLocalState>();
}

// The id_column := '<col>' parameter as a position in the source columns; invalid when not given.
// (BindIdColumn resolves it through a sibling connection, which does not see TEMP tables.)
static optional_idx ResolvePIIIdColumn(const TableFunctionBindInput &input, const std::string &function_name,
                                       const std::string &source_name, const PIISourceColumns &source) {
    const auto *param = duckdb_compat::FindNamedParameter(input.named_parameters, ID_COLUMN_PARAMETER);
    if (!param || param->IsNull()) {
        return optional_idx();
    }
    const auto requested = param->ToString();
    if (requested.empty()) {
        throw BinderException("%s: id_column must be a non-empty column name", function_name);
    }
    for (idx_t i = 0; i < source.names.size(); i++) {
        if (StringUtil::CIEquals(source.names[i], requested)) {
            return optional_idx(i);
        }
    }
    throw BinderException("%s: id_column '%s' not found in table '%s'", function_name, requested, source_name);
}

// The output columns of an audit; an id_column named like one of them is an error
static void AddPIIAuditColumns(const std::string &function_name, const IdColumn &id_column,
                               vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
    names.emplace_back("row_id");
    return_types.emplace_back(LogicalTypeId::BIGINT);

    names.emplace_back("column_name");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("pii_type");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("original_value");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("masked_value");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("start_pos");
    return_types.emplace_back(LogicalTypeId::BIGINT);

    names.emplace_back("end_pos");
    return_types.emplace_back(LogicalTypeId::BIGINT);

    names.emplace_back("confidence");
    return_types.emplace_back(LogicalTypeId::DOUBLE);

    names.emplace_back("matched_text");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    InsertIdColumn(id_column, function_name, return_types, names);
}

static unique_ptr<FunctionData> PIIAuditQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                  vector<LogicalType> &return_types,
                                                  duckdb_compat::BindNames &names) {
    static const std::string FUNCTION_NAME = "pii_audit_query";
    const auto source = PIIQueryColumns(input);
    auto bind_data = make_uniq<PIIAuditQueryBindData>();
    for (auto &column : PlanPIIColumns(FUNCTION_NAME, "<query>", source, ParsePIIColumnFilter(input, FUNCTION_NAME))) {
        if (column.scan) {
            bind_data->columns.push_back(std::move(column));
        }
    }
    bind_data->include_values = ParsePIIIncludeValues(input, FUNCTION_NAME);
    bind_data->mask_strategy = ParsePIIMaskStrategy(input);
    const auto id_idx = ResolvePIIIdColumn(input, FUNCTION_NAME, "<query>", source);
    if (id_idx.IsValid()) {
        bind_data->id_input_idx = id_idx.GetIndex();
        bind_data->id_column = IdColumn {source.names[id_idx.GetIndex()], source.types[id_idx.GetIndex()]};
    }
    AddPIIAuditColumns(FUNCTION_NAME, bind_data->id_column, return_types, names);
    AnofoxTrace(AnofoxLogLevel::Debug,
                "pii_audit_query: auditing " + std::to_string(bind_data->columns.size()) + " column(s)");
    return bind_data;
}

// Detects the PII of one input chunk, column by column, into local.pending
static void AuditPIIChunk(ClientContext &context, const PIIAuditQueryBindData &bind_data, PIIAuditQueryState &state,
                          PIIAuditQueryLocalState &local, DataChunk &input) {
    const auto &engine = PIIEngine::Instance();
    const auto &config = *state.config;
    const auto mask_strategy = bind_data.mask_strategy.value_or(config.default_mask_strategy);
    // 1-based; NULL rows keep their position in the numbering
    const auto first_row_id = state.rows_read.fetch_add(static_cast<int64_t>(input.size())) + 1;

    // The values of all columns as one batch: those of column i end at column_ends[i]
    std::vector<std::string> texts;
    std::vector<idx_t> rows;
    std::vector<size_t> column_ends;
    for (const auto &column : bind_data.columns) {
        CollectPIITexts(context, input, column, texts, rows);
        column_ends.push_back(texts.size());
    }
    // enabled_types and min_confidence of the snapshot are applied by the engine
    const auto threads = static_cast<size_t>(TaskScheduler::GetScheduler(context).NumberOfThreads());
    const auto text_matches = DetectTexts(texts, {}, config, threads);

    size_t column_pos = 0;
    for (size_t i = 0; i < texts.size(); i++) {
        while (i >= column_ends[column_pos]) {
            column_pos++;
        }
        const auto &text = texts[i];
        const auto &matches = text_matches[i];
        if (matches.empty()) {
            continue;
        }
        // Masking covers the whole value, so it is identical for every match
        // of this value; compute it once
        const std::string masked = engine.MaskFromMatches(text, matches, mask_strategy, config);
        const std::string original =
            bind_data.include_values ? text : engine.MaskFromMatches(text, matches, MaskStrategy::REDACT, config);
        const Value id_value =
            bind_data.id_column.Enabled() ? input.data[bind_data.id_input_idx].GetValue(rows[i]) : Value();

        for (const auto &match : matches) {
            PIIAuditTableResult res;
            res.row_id = first_row_id + static_cast<int64_t>(rows[i]);
            res.column_name = bind_data.columns[column_pos].name;
            res.pii_type = match.type;
            res.original_value = original;
            res.masked_value = masked;
            res.matched_text = bind_data.include_values
                                   ? match.matched_text
                                   : engine.MaskValue(match.matched_text, match.type, MaskStrategy::REDACT);
            res.start_pos = static_cast<int64_t>(match.start_pos);
            res.end_pos = static_cast<int64_t>(match.end_pos);
            res.confidence = match.confidence;
            res.id_value = id_value;
            local.pending.push_back(std::move(res));
        }
    }
}

static OperatorResultType PIIAuditQueryFunction(ExecutionContext &execution, TableFunctionInput &data,
                                                DataChunk &input, DataChunk &output) {
    auto &bind_data = data.bind_data->Cast<PIIAuditQueryBindData>();
    auto &state = data.global_state->Cast<PIIAuditQueryState>();
    auto &local = data.local_state->Cast<PIIAuditQueryLocalState>();

    // The same input chunk comes back until its matches are drained (HAVE_MORE_OUTPUT)
    if (!local.chunk_ingested) {
        NERInterruptScope interrupt_scope(&execution.client);
        ThrowIfInterrupted(execution.client);
        try {
            AuditPIIChunk(execution.client, bind_data, state, local, input);
        } catch (const Exception &) {
            // Already a DuckDB error; wrapping it would show its JSON serialisation
            throw;
        } catch (const std::exception &e) {
            throw InvalidInputException("pii_audit_query: Failed to audit the input - %s", e.what());
        }
        local.chunk_ingested = true;
    }

    // Emit up to STANDARD_VECTOR_SIZE pending match rows
    const idx_t count = MinValue<idx_t>(local.pending.size() - local.pending_offset, STANDARD_VECTOR_SIZE);
    duckdb_compat::SetChildCardinality(output, count);

    // With id_column the id sits at index 1 and shifts the rest by one
    const idx_t id_col = bind_data.id_column.Enabled() ? 1 : 0;
    const idx_t base = 1 + id_col;
    auto &column_name_vec = output.data[base];
    auto &pii_type_vec = output.data[base + 1];
    auto &original_value_vec = output.data[base + 2];
    auto &masked_value_vec = output.data[base + 3];
    auto row_ids = duckdb_compat::FlatData<int64_t>(output.data[0]);
    auto column_names = duckdb_compat::FlatData<string_t>(column_name_vec);
    auto pii_types = duckdb_compat::FlatData<string_t>(pii_type_vec);
    auto original_values = duckdb_compat::FlatData<string_t>(original_value_vec);
    auto masked_values = duckdb_compat::FlatData<string_t>(masked_value_vec);
    auto start_positions = duckdb_compat::FlatData<int64_t>(output.data[base + 4]);
    auto end_positions = duckdb_compat::FlatData<int64_t>(output.data[base + 5]);
    auto confidences = duckdb_compat::FlatData<double>(output.data[base + 6]);
    auto &matched_text_vec = output.data[base + 7];
    auto matched_texts = duckdb_compat::FlatData<string_t>(matched_text_vec);

    for (idx_t i = 0; i < count; i++) {
        const auto &res = local.pending[local.pending_offset + i];
        row_ids[i] = res.row_id;
        if (id_col) {
            output.data[id_col].SetValue(i, res.id_value);
        }
        column_names[i] = StringVector::AddString(column_name_vec, res.column_name);
        pii_types[i] = StringVector::AddString(pii_type_vec, PIITypeToString(res.pii_type));
        original_values[i] = StringVector::AddString(original_value_vec, res.original_value);
        masked_values[i] = StringVector::AddString(masked_value_vec, res.masked_value);
        start_positions[i] = res.start_pos;
        end_positions[i] = res.end_pos;
        confidences[i] = res.confidence;
        matched_texts[i] = StringVector::AddString(matched_text_vec, res.matched_text);
    }

    local.pending_offset += count;
    if (local.pending_offset < local.pending.size()) {
        return OperatorResultType::HAVE_MORE_OUTPUT;
    }
    local.pending.clear();
    local.pending_offset = 0;
    local.chunk_ingested = false;
    return OperatorResultType::NEED_MORE_INPUT;
}

static void AddPIIMaskStrategyParameter(TableFunction &function) {
    duckdb_compat::AddNamedParameter(function, PII_MASK_STRATEGY_PARAMETER, LogicalType(LogicalTypeId::VARCHAR));
}

static void AddPIIColumnsParameter(TableFunction &function) {
    // ANY: a VARCHAR or a VARCHAR[] (ParsePIIColumnFilter)
    duckdb_compat::AddNamedParameter(function, PII_COLUMNS_PARAMETER, LogicalType(LogicalTypeId::ANY));
}

static TableFunction CreatePIIAuditQueryFunction() {
    TableFunction function("anofox_tab_pii_audit_query", {LogicalType(LogicalTypeId::TABLE)}, nullptr,
                           DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIAuditQueryBind), PIIAuditQueryInit);
    function.in_out_function = PIIAuditQueryFunction;
    function.init_local = PIIAuditQueryInitLocal;
    function.order_preservation_type = OrderPreservationType::INSERTION_ORDER;
    AddIdColumnParameter(function);
    AddPIIColumnsParameter(function);
    AddPIIIncludeValuesParameter(function);
    AddPIIMaskStrategyParameter(function);
    return function;
}

// pii_audit_table(...) -> SELECT * FROM anofox_tab_pii_audit_query((SELECT <columns> FROM <table>), ...)
static unique_ptr<TableRef> PIIAuditTableBindReplace(ClientContext &context, TableFunctionBindInput &input) {
    MarkStatementAlwaysRebind(input);
    static const std::string FUNCTION_NAME = "pii_audit_table";
    PostHogTelemetry::Instance().RecordFunctionCall(FUNCTION_NAME);

    const auto table_name = RequireNonNullArgument(input, 0, FUNCTION_NAME, "table_name");
    const auto column_filter = ParsePIIColumnFilter(input, FUNCTION_NAME);
    const bool include_values = ParsePIIIncludeValues(input, FUNCTION_NAME);
    const auto mask_strategy = ParsePIIMaskStrategy(input);

    // A missing table, an unknown column or a bad id_column is an error of pii_audit_table, not of
    // the generated query
    const auto source = PIITableColumns(context, FUNCTION_NAME, table_name);
    const auto plan = PlanPIIColumns(FUNCTION_NAME, table_name, source, column_filter);
    const auto id_idx = ResolvePIIIdColumn(input, FUNCTION_NAME, table_name, source);
    std::string id_name;
    if (id_idx.IsValid()) {
        id_name = source.names[id_idx.GetIndex()];
        vector<LogicalType> return_types;
        duckdb_compat::BindNames names;
        AddPIIAuditColumns(FUNCTION_NAME, IdColumn {id_name, source.types[id_idx.GetIndex()]}, return_types, names);
    }

    std::vector<std::string> scanned;
    bool id_scanned = false;
    for (const auto &column : plan) {
        if (column.scan) {
            scanned.push_back(column.name);
            id_scanned = id_scanned || (id_idx.IsValid() && column.input_idx == id_idx.GetIndex());
        }
    }
    // Without any column to audit the output is empty, but still has its columns
    const bool nothing_to_scan = scanned.empty();
    if (nothing_to_scan) {
        scanned.push_back(id_idx.IsValid() ? id_name : source.names[0]);
        id_scanned = true;
    }

    std::string select_list;
    std::string column_list;
    for (const auto &name : scanned) {
        const std::string separator = select_list.empty() ? "" : ", ";
        select_list += separator + QuoteSqlIdentifier(name);
        column_list += separator + PIIStringLiteral(name);
    }
    if (id_idx.IsValid() && !id_scanned) {
        select_list += ", " + QuoteSqlIdentifier(id_name);
    }

    std::string sql = "SELECT * FROM anofox_tab_pii_audit_query((SELECT " + select_list + " FROM " +
                      BuildQueryTableRef(table_name) + (nothing_to_scan ? " LIMIT 0" : "") + "), columns := [" +
                      column_list + "], include_values := " + (include_values ? "true" : "false");
    if (id_idx.IsValid()) {
        sql += ", id_column := " + PIIStringLiteral(id_name);
    }
    if (mask_strategy) {
        sql += ", mask_strategy := " + PIIStringLiteral(MaskStrategyToString(*mask_strategy));
    }
    sql += ")";
    AnofoxTrace(AnofoxLogLevel::Debug, "pii_audit_table: auditing " +
                                           std::to_string(nothing_to_scan ? 0 : scanned.size()) + " column(s)");
    return ParseSubquery(sql, context, FUNCTION_NAME + ": failed to plan table audit");
}

// The overloads of pii_scan_table / pii_audit_table: (table_name), with the column filter as
// columns := ..., and (table_name, columns) where ANY accepts a VARCHAR, a VARCHAR[] or NULL
// without ambiguity between two 2-argument overloads
template <class ADD_PARAMETERS>
static TableFunctionSet CreatePIITableFunctionSet(const std::string &name, table_function_bind_replace_t bind_replace,
                                                  ADD_PARAMETERS &&add_parameters) {
    TableFunctionSet set {duckdb_compat::FunctionName(name)};
    const LogicalType varchar(LogicalTypeId::VARCHAR);
    const vector<vector<LogicalType>> signatures = {{varchar}, {varchar, LogicalType(LogicalTypeId::ANY)}};
    for (const auto &arguments : signatures) {
        TableFunction function(duckdb_compat::FunctionName(name), arguments, nullptr, nullptr);
        function.bind_replace = bind_replace;
        add_parameters(function, arguments.size() == 1);
        set.AddFunction(function);
    }
    return set;
}

static TableFunctionSet CreatePIIAuditTableFunctionSet() {
    return CreatePIITableFunctionSet("anofox_tab_pii_audit_table",
                                     DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIAuditTableBindReplace),
                                     [](TableFunction &function, bool named_columns) {
                                         AddIdColumnParameter(function);
                                         if (named_columns) {
                                             AddPIIColumnsParameter(function);
                                         }
                                         AddPIIIncludeValuesParameter(function);
                                         AddPIIMaskStrategyParameter(function);
                                     });
}

// ============================================================================
// pii_scan_query() / pii_scan_table() Table Functions - PII summary per column
// ============================================================================

struct PIIScanQueryBindData : public TableFunctionData {
    std::vector<PIIScanColumn> columns;  // Columns to report, scanned or skipped
    bool include_values = true;          // false: no matched text in clear in the output
};

// One output row of a scan: a PII type found in a column (status "scanned"), or a column
// without any match ("no_match") or skipped for its type ("skipped (DATE)"); the last two
// have pii_type UNKNOWN (output NULL)
struct PIIScanTableResult {
    std::string column_name;
    PIIType pii_type;
    int64_t match_count;
    std::vector<std::string> sample_values;
    double confidence;       // mean match confidence, set once the column is scanned
    double confidence_sum;   // running sum of match confidences
    int64_t values_scanned;  // non-NULL values of the column that were scanned
    std::string status;
    std::vector<std::string> checked_types;  // PII types applied to the column (sorted)
    std::string ner_model;                   // NER model that ran on the column ("" = none)

    PIIScanTableResult()
        : pii_type(PIIType::UNKNOWN), match_count(0), confidence(1.0), confidence_sum(0.0), values_scanned(0),
          status("scanned") {}
};

PIIScanTableResult MakePIIScanStatusRow(const std::string &column_name, int64_t values_scanned,
                                        const std::string &status) {
    PIIScanTableResult row;
    row.column_name = column_name;
    row.values_scanned = values_scanned;
    row.status = status;
    return row;
}

// What the scan found in one column so far
struct PIIColumnSummary {
    int64_t values_scanned = 0;
    std::unordered_map<PIIType, PIIScanTableResult> types;
};

// Scan state: the input is streamed, only the (small) summaries per column are kept.
//
// The summary is emitted at the end of the input. DuckDB calls the end once per pipeline, and a
// query can have several (UNION ALL, RIGHT and FULL joins) without telling which is the last. So
// one pipeline owns the summary: the first that reads a text, or, when none did, the first that
// ends. A text from another pipeline is an error, never a value silently left out.
struct PIIScanQueryState : public GlobalTableFunctionState {
    std::atomic<idx_t> pipelines {0};
    // Configuration snapshot taken once for the whole scan
    std::shared_ptr<const PIIConfigSnapshot> config;
    // Whether the configured types include NER types, and the values scanned
    // so far (for the large-scan warning, logged once per scan)
    bool wants_ner = false;
    int64_t total_values = 0;
    bool large_scan_warned = false;
    std::vector<PIIColumnSummary> summaries;  // one per column of the bind data

    // Called for the texts of a pipeline (numbered from 1), before they are scanned
    void Claim(idx_t pipeline) {
        std::lock_guard<std::mutex> guard(mutex_);
        if (finished_ || (owner_ != 0 && owner_ != pipeline)) {
            throw InvalidInputException(
                "pii_scan_query: DuckDB runs this query in several parts (UNION ALL, RIGHT or FULL JOIN), which "
                "cannot be summarised together. Materialize it first: "
                "pii_scan_query((WITH s AS MATERIALIZED (<query>) SELECT * FROM s))");
        }
        owner_ = pipeline;
    }

    // Called at the end of a pipeline: whether it emits the summary
    bool Finish(idx_t pipeline) {
        std::lock_guard<std::mutex> guard(mutex_);
        if (finished_ || (owner_ != 0 && owner_ != pipeline)) {
            return false;
        }
        finished_ = true;
        return true;
    }

private:
    std::mutex mutex_;
    idx_t owner_ = 0;  // 0 = none yet
    bool finished_ = false;
};

struct PIIScanQueryLocalState : public LocalTableFunctionState {
    explicit PIIScanQueryLocalState(idx_t pipeline_p) : pipeline(pipeline_p) {}

    const idx_t pipeline;
    bool ended = false;
    std::vector<PIIScanTableResult> pending;  // output rows not emitted yet
    idx_t pending_offset = 0;
};

// The PII types a scan applies under the configuration, sorted by name: the enabled
// types, without ORGANIZATION, LOCATION and MISC while the NER model cannot run (NAME
// then still runs on the name dictionary). An empty enabled list means the default
// set (every type except the opt-in POSTAL_CODE).
static std::vector<std::string> CheckedPIITypes(const PIIConfigSnapshot &config, bool ner_unavailable) {
    std::vector<std::string> types;
    for (const auto type : PIIEngine::Instance().GetSupportedTypes()) {
        if (!config.IsTypeEnabled(type)) {
            continue;
        }
        if (ner_unavailable && IsNERType(type) && type != PIIType::NAME) {
            continue;
        }
        types.push_back(PIITypeToString(type));
    }
    std::sort(types.begin(), types.end());
    types.erase(std::unique(types.begin(), types.end()), types.end());
    return types;
}

// The name of the NER model that runs, or "" when it cannot run
static std::string ActiveNERModelName() {
    if (NERUnavailable()) {
        return std::string();
    }
#if HAVE_NER_GGML
    return NERModelManager::Instance().GetStatusSnapshot().model_name;
#else
    return std::string();
#endif
}

static unique_ptr<GlobalTableFunctionState> PIIScanQueryInit(ClientContext &context, TableFunctionInitInput &input) {
    auto state = make_uniq<PIIScanQueryState>();
    state->config = StatementPIIConfig(&context);
    state->wants_ner = WantsNERTypes(state->config->enabled_types);
    state->summaries.resize(input.bind_data->Cast<PIIScanQueryBindData>().columns.size());
    return state;
}

static unique_ptr<LocalTableFunctionState> PIIScanQueryInitLocal(ExecutionContext &, TableFunctionInitInput &,
                                                                 GlobalTableFunctionState *global_state) {
    return make_uniq<PIIScanQueryLocalState>(++global_state->Cast<PIIScanQueryState>().pipelines);
}

static unique_ptr<FunctionData> PIIScanQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                 vector<LogicalType> &return_types,
                                                 duckdb_compat::BindNames &names) {
    static const std::string FUNCTION_NAME = "pii_scan_query";
    auto bind_data = make_uniq<PIIScanQueryBindData>();
    bind_data->columns = PlanPIIColumns(FUNCTION_NAME, "<query>", PIIQueryColumns(input),
                                        ParsePIIColumnFilter(input, FUNCTION_NAME));
    bind_data->include_values = ParsePIIIncludeValues(input, FUNCTION_NAME);

    // Define output columns
    names.emplace_back("column_name");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("pii_type");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    names.emplace_back("match_count");
    return_types.emplace_back(LogicalTypeId::BIGINT);

    names.emplace_back("sample_values");
    return_types.emplace_back(LogicalType::LIST(LogicalTypeId::VARCHAR));

    names.emplace_back("confidence");
    return_types.emplace_back(LogicalTypeId::DOUBLE);

    names.emplace_back("values_scanned");
    return_types.emplace_back(LogicalTypeId::BIGINT);

    names.emplace_back("status");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    // The record of what the scan checked: the PII types applied to the column and
    // the NER model that ran on it, so "no_match" can be read correctly
    names.emplace_back("checked_types");
    return_types.emplace_back(LogicalType::LIST(LogicalTypeId::VARCHAR));

    names.emplace_back("ner_model");
    return_types.emplace_back(LogicalTypeId::VARCHAR);

    AnofoxTrace(AnofoxLogLevel::Debug,
                "pii_scan_query: reporting " + std::to_string(bind_data->columns.size()) + " column(s)");
    return bind_data;
}

// Adds the matches of one input chunk to the summaries
static void ScanPIIChunk(ClientContext &context, const PIIScanQueryBindData &bind_data, PIIScanQueryState &state,
                         idx_t pipeline, DataChunk &input) {
    // The values of all columns as one batch: those of column i end at column_ends[i]
    std::vector<std::string> texts;
    std::vector<idx_t> rows;
    std::vector<size_t> column_ends;
    for (const auto &column : bind_data.columns) {
        if (column.scan) {
            CollectPIITexts(context, input, column, texts, rows);
        }
        column_ends.push_back(texts.size());
    }
    if (texts.empty()) {
        return;
    }
    state.Claim(pipeline);

    const auto threads = static_cast<size_t>(TaskScheduler::GetScheduler(context).NumberOfThreads());
    const auto text_matches = DetectTexts(texts, {}, *state.config, threads);
    state.total_values += static_cast<int64_t>(texts.size());
    if (state.wants_ner && !state.large_scan_warned && state.total_values > NER_LARGE_SCAN_VALUES &&
        !NERUnavailable()) {
        state.large_scan_warned = true;
        AnofoxTrace(AnofoxLogLevel::Warn,
                    "pii_scan_query: the input has more than " + std::to_string(NER_LARGE_SCAN_VALUES) +
                        " values to scan with the NER model (NAME, ORGANIZATION, LOCATION, MISC), "
                        "which takes tens of milliseconds per distinct text value. To scan faster, "
                        "restrict anofox_pii_enabled_types to the pattern-based types you need");
    }

    // In column and row order, so the samples are the first matches of each column
    const auto &engine = PIIEngine::Instance();
    size_t text_idx = 0;
    for (size_t column_idx = 0; column_idx < bind_data.columns.size(); column_idx++) {
        auto &summary = state.summaries[column_idx];
        summary.values_scanned += static_cast<int64_t>(column_ends[column_idx] - text_idx);
        for (; text_idx < column_ends[column_idx]; text_idx++) {
            for (const auto &match : text_matches[text_idx]) {
                auto &res = summary.types[match.type];
                res.match_count++;
                // Keep up to 5 samples
                if (res.sample_values.size() < 5) {
                    res.sample_values.push_back(
                        bind_data.include_values
                            ? match.matched_text
                            : engine.MaskValue(match.matched_text, match.type, MaskStrategy::REDACT));
                }
                res.confidence_sum += match.confidence;
            }
        }
    }
}

static OperatorResultType PIIScanQueryFunction(ExecutionContext &execution, TableFunctionInput &data,
                                               DataChunk &input, DataChunk &output) {
    auto &bind_data = data.bind_data->Cast<PIIScanQueryBindData>();
    auto &state = data.global_state->Cast<PIIScanQueryState>();
    auto &local = data.local_state->Cast<PIIScanQueryLocalState>();
    NERInterruptScope interrupt_scope(&execution.client);
    ThrowIfInterrupted(execution.client);

    // The summary comes at the end of the input (PIIScanQueryFinish)
    duckdb_compat::SetChildCardinality(output, 0);
    try {
        ScanPIIChunk(execution.client, bind_data, state, local.pipeline, input);
    } catch (const Exception &) {
        // Already a DuckDB error; wrapping it would show its JSON serialisation
        throw;
    } catch (const std::exception &e) {
        throw InvalidInputException("pii_scan_query: Failed to scan the input - %s", e.what());
    }
    return OperatorResultType::NEED_MORE_INPUT;
}

// The output rows of the scan, in column order
static std::vector<PIIScanTableResult> MakePIIScanRows(const PIIScanQueryBindData &bind_data,
                                                       PIIScanQueryState &state) {
    // NER types were requested but the model could not run: say so in the status, so a clean
    // result is not mistaken for "no names". Judged after the scan: the first NER call loads
    // (or fails to load) the model
    const bool ner_unavailable = NERUnavailable();
    const std::string ner_note = state.wants_ner && ner_unavailable ? " (NER unavailable)" : "";
    const auto checked_types = CheckedPIITypes(*state.config, ner_unavailable);
    const std::string ner_model = state.wants_ner ? ActiveNERModelName() : std::string();
    AnofoxTrace(AnofoxLogLevel::Debug, "pii_scan_query: checked " + std::to_string(checked_types.size()) +
                                           " type(s) on " + std::to_string(state.total_values) +
                                           " value(s), NER model '" + ner_model + "'");

    std::vector<PIIScanTableResult> rows;
    for (size_t column_idx = 0; column_idx < bind_data.columns.size(); column_idx++) {
        const auto &column = bind_data.columns[column_idx];
        auto &summary = state.summaries[column_idx];
        // A column that is not scanned is still reported, so the result
        // accounts for every column of the input
        if (!column.scan) {
            rows.push_back(MakePIIScanStatusRow(column.name, 0, "skipped (" + column.type.ToString() + ")"));
            continue;
        }
        if (summary.types.empty()) {
            auto row = MakePIIScanStatusRow(column.name, summary.values_scanned, "no_match" + ner_note);
            row.checked_types = checked_types;
            row.ner_model = ner_model;
            rows.push_back(std::move(row));
            continue;
        }

        // Ordered by pii_type so the output order does not depend on hash
        // order. confidence is the mean of the match confidences (1.0 for
        // regex matches, the model score for NER matches)
        const auto first_row = static_cast<std::ptrdiff_t>(rows.size());
        for (auto &[type, res] : summary.types) {
            res.column_name = column.name;
            res.pii_type = type;
            res.confidence = res.confidence_sum / static_cast<double>(res.match_count);
            res.values_scanned = summary.values_scanned;
            res.status += ner_note;
            res.checked_types = checked_types;
            res.ner_model = ner_model;
            rows.push_back(std::move(res));
        }
        std::sort(rows.begin() + first_row, rows.end(), [](const PIIScanTableResult &a, const PIIScanTableResult &b) {
            return PIITypeToString(a.pii_type) < PIITypeToString(b.pii_type);
        });
    }
    return rows;
}

static OperatorFinalizeResultType PIIScanQueryFinish(ExecutionContext &execution, TableFunctionInput &data,
                                                     DataChunk &output) {
    auto &bind_data = data.bind_data->Cast<PIIScanQueryBindData>();
    auto &state = data.global_state->Cast<PIIScanQueryState>();
    auto &local = data.local_state->Cast<PIIScanQueryLocalState>();
    if (!local.ended) {
        local.ended = true;
        if (state.Finish(local.pipeline)) {
            NERInterruptScope interrupt_scope(&execution.client);
            local.pending = MakePIIScanRows(bind_data, state);
        }
    }

    const idx_t count = MinValue<idx_t>(local.pending.size() - local.pending_offset, STANDARD_VECTOR_SIZE);
    duckdb_compat::SetChildCardinality(output, count);

    const auto text_list = [](const std::vector<std::string> &texts) {
        vector<Value> values;
        for (const auto &text : texts) {
            values.emplace_back(text);
        }
        return Value::LIST(LogicalTypeId::VARCHAR, std::move(values));
    };
    const Value null_text {LogicalType(LogicalTypeId::VARCHAR)};
    for (idx_t i = 0; i < count; i++) {
        const auto &res = local.pending[local.pending_offset + i];
        // Rows without a match (no_match, skipped) have no type, samples or confidence
        const bool has_match = res.pii_type != PIIType::UNKNOWN;
        output.data[0].SetValue(i, Value(res.column_name));
        output.data[1].SetValue(i, has_match ? Value(PIITypeToString(res.pii_type)) : null_text);
        output.data[2].SetValue(i, Value::BIGINT(res.match_count));
        output.data[3].SetValue(i, text_list(res.sample_values));
        output.data[4].SetValue(i, has_match ? Value::DOUBLE(res.confidence)
                                             : Value(LogicalType(LogicalTypeId::DOUBLE)));
        output.data[5].SetValue(i, Value::BIGINT(res.values_scanned));
        output.data[6].SetValue(i, Value(res.status));
        // checked_types is empty for skipped columns, ner_model NULL when the
        // model did not run on the column
        output.data[7].SetValue(i, text_list(res.checked_types));
        output.data[8].SetValue(i, res.ner_model.empty() ? null_text : Value(res.ner_model));
    }
    local.pending_offset += count;
    return local.pending_offset < local.pending.size() ? OperatorFinalizeResultType::HAVE_MORE_OUTPUT
                                                       : OperatorFinalizeResultType::FINISHED;
}

static TableFunction CreatePIIScanQueryFunction() {
    TableFunction function("anofox_tab_pii_scan_query", {LogicalType(LogicalTypeId::TABLE)}, nullptr,
                           DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIScanQueryBind), PIIScanQueryInit);
    function.in_out_function = PIIScanQueryFunction;
    function.in_out_function_final = PIIScanQueryFinish;
    function.init_local = PIIScanQueryInitLocal;
    function.order_preservation_type = OrderPreservationType::INSERTION_ORDER;
    AddPIIColumnsParameter(function);
    AddPIIIncludeValuesParameter(function);
    return function;
}

// pii_scan_table(...) -> SELECT * FROM anofox_tab_pii_scan_query((<rows of the table>), ...)
//
// A base table is read directly. Any other source (a view, a file) is materialized first, because
// it may
// - run in several pipelines (UNION ALL, RIGHT and FULL joins), see PIIScanQueryState;
// - be known to be empty (WHERE false): DuckDB then drops the call itself and with it the row
//   per column. A row of NULLs, which adds no value to the scan, prevents that.
// Without a column to scan only that row is read.
static unique_ptr<TableRef> PIIScanTableBindReplace(ClientContext &context, TableFunctionBindInput &input) {
    MarkStatementAlwaysRebind(input);
    static const std::string FUNCTION_NAME = "pii_scan_table";
    PostHogTelemetry::Instance().RecordFunctionCall(FUNCTION_NAME);

    const auto table_name = RequireNonNullArgument(input, 0, FUNCTION_NAME, "table_name");
    const auto column_filter = ParsePIIColumnFilter(input, FUNCTION_NAME);
    const bool include_values = ParsePIIIncludeValues(input, FUNCTION_NAME);

    // A missing table or an unknown column is an error of pii_scan_table, not of the generated query
    const auto source = PIITableColumns(context, FUNCTION_NAME, table_name);
    const auto plan = PlanPIIColumns(FUNCTION_NAME, table_name, source, column_filter);
    const bool any_scanned =
        std::any_of(plan.begin(), plan.end(), [](const PIIScanColumn &column) { return column.scan; });

    // Without a filter all columns are passed on: the skipped ones are reported as well
    std::string select_list = "*";
    std::string arguments;
    if (!column_filter.empty()) {
        select_list.clear();
        std::string column_list;
        for (const auto &column : plan) {
            const std::string separator = select_list.empty() ? "" : ", ";
            select_list += separator + QuoteSqlIdentifier(column.name);
            column_list += separator + PIIStringLiteral(column.name);
        }
        arguments = ", columns := [" + column_list + "]";
    }
    arguments += std::string(", include_values := ") + (include_values ? "true" : "false");

    const std::string table_rows = "SELECT " + select_list + " FROM " + BuildQueryTableRef(table_name);
    const auto relation = LookupRelation(context, table_name);
    const bool read_directly = any_scanned && relation.found && !relation.is_view;
    std::string rows = table_rows;
    if (!read_directly) {
        const std::string null_row = "SELECT __anofox_none.* FROM (SELECT 1) AS __anofox_one LEFT JOIN (" +
                                     table_rows + " LIMIT 0) AS __anofox_none ON TRUE";
        rows = "WITH __anofox_pii_source AS MATERIALIZED (" +
               (any_scanned ? table_rows + " UNION ALL " + null_row : null_row) +
               ") SELECT * FROM __anofox_pii_source";
    }
    AnofoxTrace(AnofoxLogLevel::Debug, "pii_scan_table: reporting " + std::to_string(plan.size()) + " column(s)" +
                                           (read_directly ? "" : ", source materialized"));
    return ParseSubquery("SELECT * FROM anofox_tab_pii_scan_query((" + rows + ")" + arguments + ")", context,
                         FUNCTION_NAME + ": failed to plan table scan");
}

static TableFunctionSet CreatePIIScanTableFunctionSet() {
    return CreatePIITableFunctionSet("anofox_tab_pii_scan_table",
                                     DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIScanTableBindReplace),
                                     [](TableFunction &function, bool named_columns) {
                                         if (named_columns) {
                                             AddPIIColumnsParameter(function);
                                         }
                                         AddPIIIncludeValuesParameter(function);
                                     });
}

} // anonymous namespace

// ============================================================================
// Telemetry Bind Functions for PII Scalar Functions
// ============================================================================

unique_ptr<FunctionData> PIIDetectBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect");
    return nullptr;
}

unique_ptr<FunctionData> PIIMaskBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_mask");
    return nullptr;
}

unique_ptr<FunctionData> PIIContainsBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_contains");
    return nullptr;
}

unique_ptr<FunctionData> PIICountBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_count");
    return nullptr;
}

unique_ptr<FunctionData> PIIIsValidSSNBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_is_valid_ssn");
    return nullptr;
}

unique_ptr<FunctionData> PIIIsValidIBANBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_is_valid_iban");
    return nullptr;
}

unique_ptr<FunctionData> PIIIsValidCreditCardBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_is_valid_credit_card");
    return nullptr;
}

unique_ptr<FunctionData> PIIIsValidNINOBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_is_valid_nino");
    return nullptr;
}

unique_ptr<FunctionData> PIIIsValidDETaxIDBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_is_valid_de_tax_id");
    return nullptr;
}

unique_ptr<FunctionData> PIIIsValidCryptoBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_is_valid_crypto_address");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectEmailsBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_emails");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectPhonesBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_phones");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectCreditCardsBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_credit_cards");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectSSNsBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_ssns");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectNamesBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_names");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectIBANsBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_ibans");
    return nullptr;
}

unique_ptr<FunctionData> PIIDetectBatchBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_detect_batch");
    return nullptr;
}

unique_ptr<FunctionData> PIIMaskColumnBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_mask_column");
    return nullptr;
}

unique_ptr<FunctionData> PIIMaskValueBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_mask_value");
    return nullptr;
}

unique_ptr<FunctionData> PIIRedactColumnBind(ClientContext &) {
    PostHogTelemetry::Instance().RecordFunctionCall("pii_redact_column");
    return nullptr;
}

// ============================================================================
// PII Configuration Option Setters
// ============================================================================

// Shown instead of a configured anofox_pii_hash_key
static constexpr const char *REDACTED_HASH_KEY = "<redacted>";
static constexpr const char *HASH_KEY_DESCRIPTION =
    "Secret key of the 'hash' masking strategy: with a key it is an HMAC-SHA-256 instead of an unkeyed SHA-256 "
    "(empty = no key). The key is never shown";

void SetPIIMinConfidenceOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_pii_min_confidence cannot be NULL");
    }
    auto value = parameter.GetValue<double>();
    PIIConfig::Get().SetMinConfidence(value);
    parameter = Value::DOUBLE(value);
}

void SetPIIDefaultMaskStrategyOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_pii_default_mask_strategy cannot be NULL");
    }
    auto strategy = parameter.ToString();
    // 'none' is valid as an explicit argument, but as the default it would
    // silently turn pii_redact_column(value) and pii_audit_table.masked_value
    // into pass-throughs of raw PII. Unknown names still raise the generic
    // "Invalid mask strategy" error from ParseMaskStrategy
    if (ParseMaskStrategy(strategy) == MaskStrategy::NONE) {
        throw InvalidInputException("anofox_pii_default_mask_strategy cannot be 'none': a default that "
                                    "disables masking would expose raw PII. Use redact, hash, partial or "
                                    "asterisk (pass 'none' explicitly to pii_mask and friends instead)");
    }
    PIIConfig::Get().SetDefaultMaskStrategy(strategy);
    // Stored by its canonical lower-case name, like the default 'redact'
    parameter = Value(PIIConfig::Get().GetDefaultMaskStrategyString());
}

void SetPIIEnabledTypesOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        PIIConfig::Get().SetEnabledTypes("");  // Reset to all types
        parameter = Value("");
        return;
    }
    auto types_csv = parameter.ToString();
    PIIConfig::Get().SetEnabledTypes(types_csv);
    parameter = Value(PIIConfig::Get().GetEnabledTypesString());
}

void SetPIIRequireChecksumOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_pii_require_checksum cannot be NULL");
    }
    PIIConfig::Get().SetRequireChecksum(BooleanValue::Get(parameter));
}

void SetPIIHashKeyOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_pii_hash_key cannot be NULL (RESET anofox_pii_hash_key clears the key)");
    }
    const auto key = parameter.ToString();
    PIIConfig::Get().SetHashKey(key);
    // DuckDB keeps `parameter` as the value current_setting() and
    // duckdb_settings() show: never the key itself
    parameter = Value(key.empty() ? "" : REDACTED_HASH_KEY);
    AnofoxTrace(AnofoxLogLevel::Debug, key.empty() ? "pii: hash key cleared, the hash strategy uses plain SHA-256"
                                                   : "pii: hash key set, the hash strategy uses HMAC-SHA-256");
}

void SetPIIDeepValidationOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_pii_deep_validation cannot be NULL");
    }
    auto enabled = BooleanValue::Get(parameter);
    PIIConfig::Get().SetDeepValidation(enabled);
}

// ============================================================================
// pii_config() Table Function
// ============================================================================

struct PIIConfigData : TableFunctionData {
    bool done = false;
};

struct PIIConfigState : GlobalTableFunctionState {
    idx_t current_row = 0;
};

unique_ptr<FunctionData> PIIConfigBind(ClientContext &, TableFunctionBindInput &,
                                       vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
    return_types.push_back(LogicalType::VARCHAR);  // option_name
    return_types.push_back(LogicalType::VARCHAR);  // option_value
    return_types.push_back(LogicalType::VARCHAR);  // description

    names.emplace_back("option_name");
    names.emplace_back("option_value");
    names.emplace_back("description");

    return make_uniq<PIIConfigData>();
}

unique_ptr<GlobalTableFunctionState> PIIConfigInit(ClientContext &, TableFunctionInitInput &) {
    return make_uniq<PIIConfigState>();
}

void PIIConfigFunction(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
    auto &state = input.global_state->Cast<PIIConfigState>();

    struct ConfigOption {
        const char* name;
        std::string value;
        const char* description;
    };

    // Single consistent snapshot of the configuration. Each value is shown as
    // current_setting() and duckdb_settings() show it: the strategy in lower
    // case, the confidence as a DOUBLE prints, the default type set empty
    const auto statement_config = StatementPIIConfig(&context);
    const auto &config = *statement_config;
    const auto enabled_types_str = EnabledTypesToString(config.enabled_types);

    std::vector<ConfigOption> options = {
        {"anofox_pii_min_confidence",
         Value::DOUBLE(config.min_confidence).ToString(),
         "Minimum confidence of a PII match (0.0 - 1.0); applies to every match: pattern matches have 1.0, " "checksum failures 0.6, dictionary names 0.5, NER matches the model score"},
        {"anofox_pii_default_mask_strategy",
         StringUtil::Lower(MaskStrategyToString(config.default_mask_strategy)),
         "Default masking strategy (redact, hash, partial, asterisk; none is rejected)"},
        {"anofox_pii_enabled_types",
         enabled_types_str,
         "Comma-separated list of PII types to detect (empty = all types except POSTAL_CODE; DEFAULT stands " "for that set)"},
        {"anofox_pii_deep_validation",
         config.deep_validation ? "true" : "false",
         "Validate detected phone numbers with the built-in phone module and drop those whose length is " "impossible for their country"},
        {"anofox_pii_require_checksum",
         config.require_checksum ? "true" : "false",
         "Drop IBAN and credit card matches that fail their checksum (false: report them at confidence 0.6)"},
        {"anofox_pii_hash_key",
         config.hash_key.empty() ? "" : REDACTED_HASH_KEY,
         HASH_KEY_DESCRIPTION}
    };

    if (state.current_row >= options.size()) {
        duckdb_compat::SetChildCardinality(output, 0);
        return;
    }

    idx_t remaining = options.size() - state.current_row;
    idx_t count = MinValue<idx_t>(remaining, STANDARD_VECTOR_SIZE);

    duckdb_compat::SetChildCardinality(output, count);

    for (idx_t i = 0; i < count; i++) {
        const auto &opt = options[state.current_row + i];
        output.SetValue(0, i, Value(opt.name));
        output.SetValue(1, i, Value(opt.value));
        output.SetValue(2, i, Value(opt.description));
    }

    state.current_row += count;
}

TableFunction CreatePIIConfigFunction() {
    TableFunction func("anofox_tab_pii_config", {}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIConfigFunction), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PIIConfigBind), PIIConfigInit);
    return func;
}

// ============================================================================
// Registration
// ============================================================================

void RegisterPIIOptions(ExtensionLoader &loader) {
    auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());

    config.AddExtensionOption("anofox_pii_min_confidence",
                              "Minimum confidence of a PII match (0.0 - 1.0); applies to every match: pattern matches have 1.0, " "checksum failures 0.6, dictionary names 0.5, NER matches the model score",
                              LogicalTypeId::DOUBLE,
                              Value::DOUBLE(PIIConfig::DEFAULT_MIN_CONFIDENCE),
                              SetPIIMinConfidenceOption);

    config.AddExtensionOption("anofox_pii_default_mask_strategy",
                              "Default masking strategy (redact, hash, partial, asterisk; none is rejected)",
                              LogicalTypeId::VARCHAR,
                              Value(PIIConfig::DEFAULT_MASK_STRATEGY),
                              SetPIIDefaultMaskStrategyOption);

    config.AddExtensionOption("anofox_pii_enabled_types",
                              "Comma-separated list of PII types to detect (empty = all types except POSTAL_CODE; DEFAULT stands " "for that set)",
                              LogicalTypeId::VARCHAR,
                              Value(""),
                              SetPIIEnabledTypesOption);

    config.AddExtensionOption("anofox_pii_deep_validation",
                              "Validate detected phone numbers with the built-in phone module and drop those whose length is " "impossible for their country (default: false)",
                              LogicalTypeId::BOOLEAN,
                              Value::BOOLEAN(false),
                              SetPIIDeepValidationOption);

    config.AddExtensionOption("anofox_pii_require_checksum",
                              "Drop IBAN and credit card matches that fail their checksum (false: report them "
                              "at confidence 0.6 so mistyped values can still be masked)",
                              LogicalTypeId::BOOLEAN,
                              Value::BOOLEAN(true),
                              SetPIIRequireChecksumOption);

    config.AddExtensionOption("anofox_pii_hash_key",
                              HASH_KEY_DESCRIPTION,
                              LogicalTypeId::VARCHAR,
                              Value(""),
                              SetPIIHashKeyOption);

    AnofoxTrace(AnofoxLogLevel::Debug, "PII configuration options registered");
}

void RegisterPIIFunctions(ExtensionLoader &loader) {
    // anofox_tab_pii_detect (alias: pii_detect)
    {
        FunctionDescription desc;
        desc.description = "Detects all PII entities in a text string and returns them as a list of structs with type, value, start, and end positions.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect('Contact John at john@example.com or +1-555-123-4567');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_func = PIIDetectFunction::GetFunction();
        pii_detect_func.SetBindCallback(&ScalarContextBind<PIIDetectBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_func, "pii_detect", {std::move(desc)});
    }
    // anofox_tab_pii_mask (alias: pii_mask) - with function set for overloads
    {
        FunctionDescription desc;
        desc.description = "Masks detected PII in a text string using the specified strategy ('redact', 'hash', 'partial', 'asterisk', 'none'). Defaults to 'redact'. Optionally pass a list of PII types to restrict masking to those types without changing anofox_pii_enabled_types.";
        desc.parameter_names = {"text", "strategy", "types"};
        desc.examples = {"SELECT pii_mask('Call me at +1-555-123-4567');",
                         "SELECT pii_mask('john@example.com', 'hash');",
                         "SELECT pii_mask('john@example.com +1-555-123-4567', 'redact', ['EMAIL']);"};
        desc.categories = {"pii", "masking"};
        ScalarFunctionSet mask_set("anofox_tab_pii_mask");
        auto pii_mask_types_func = PIIMaskWithTypesFunction::GetFunction();
        pii_mask_types_func.SetBindCallback(&ScalarContextBind<PIIMaskBind>::Bind);
        mask_set.AddFunction(pii_mask_types_func);
        auto pii_mask_func = PIIMaskFunction::GetFunction();
        pii_mask_func.SetBindCallback(&ScalarContextBind<PIIMaskBind>::Bind);
        mask_set.AddFunction(pii_mask_func);
        auto pii_mask_default_func = PIIMaskDefaultFunction::GetFunction();
        pii_mask_default_func.SetBindCallback(&ScalarContextBind<PIIMaskBind>::Bind);
        mask_set.AddFunction(pii_mask_default_func);
        RegisterScalarFunctionSetWithAlias(loader, mask_set, "pii_mask", {std::move(desc)});
    }
    // anofox_tab_pii_contains (alias: pii_contains)
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the text contains any PII of the specified type (e.g., 'email', 'phone', 'ssn').";
        desc.parameter_names = {"text", "pii_type"};
        desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_contains('Contact us at info@company.com', 'email');"};
        desc.categories = {"pii", "detection"};
        auto pii_contains_func = PIIContainsFunction::GetFunction();
        pii_contains_func.SetBindCallback(&ScalarContextBind<PIIContainsBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_contains_func, "pii_contains", {std::move(desc)});
    }
    // anofox_tab_pii_count (alias: pii_count)
    {
        FunctionDescription desc;
        desc.description = "Returns the total count of PII entities detected in the text.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_count('John at john@example.com, tel: +1-555-0100');"};
        desc.categories = {"pii", "detection"};
        auto pii_count_func = PIICountFunction::GetFunction();
        pii_count_func.SetBindCallback(&ScalarContextBind<PIICountBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_count_func, "pii_count", {std::move(desc)});
    }
    // Individual validation functions
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the string is a valid US Social Security Number (SSN).";
        desc.parameter_names = {"ssn"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_is_valid_ssn('123-45-6789');"};
        desc.categories = {"pii", "validation"};
        auto pii_valid_ssn_func = PIIIsValidSSNFunction::GetFunction();
        pii_valid_ssn_func.SetBindCallback(&ScalarContextBind<PIIIsValidSSNBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_valid_ssn_func, "pii_is_valid_ssn", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the string is a valid IBAN (International Bank Account Number).";
        desc.parameter_names = {"iban"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_is_valid_iban('DE89370400440532013000');"};
        desc.categories = {"pii", "validation"};
        auto pii_valid_iban_func = PIIIsValidIBANFunction::GetFunction();
        pii_valid_iban_func.SetBindCallback(&ScalarContextBind<PIIIsValidIBANBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_valid_iban_func, "pii_is_valid_iban", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the string is a valid credit card number (uses Luhn algorithm).";
        desc.parameter_names = {"card_number"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_is_valid_credit_card('4111111111111111');"};
        desc.categories = {"pii", "validation"};
        auto pii_valid_cc_func = PIIIsValidCreditCardFunction::GetFunction();
        pii_valid_cc_func.SetBindCallback(&ScalarContextBind<PIIIsValidCreditCardBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_valid_cc_func, "pii_is_valid_credit_card", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the string is a valid UK National Insurance Number (NINO).";
        desc.parameter_names = {"nino"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_is_valid_nino('AB123456C');"};
        desc.categories = {"pii", "validation"};
        auto pii_valid_nino_func = PIIIsValidNINOFunction::GetFunction();
        pii_valid_nino_func.SetBindCallback(&ScalarContextBind<PIIIsValidNINOBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_valid_nino_func, "pii_is_valid_nino", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the string is a valid German tax identification number (Steueridentifikationsnummer).";
        desc.parameter_names = {"tax_id"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_is_valid_de_tax_id('12345678901');"};
        desc.categories = {"pii", "validation"};
        auto pii_valid_de_tax_func = PIIIsValidDETaxIDFunction::GetFunction();
        pii_valid_de_tax_func.SetBindCallback(&ScalarContextBind<PIIIsValidDETaxIDBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_valid_de_tax_func, "pii_is_valid_de_tax_id", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Returns TRUE if the string is a valid cryptocurrency wallet address (Bitcoin, Ethereum, etc.).";
        desc.parameter_names = {"address"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_is_valid_crypto_address('1A1zP1eP5QGefi2DMPTfTL5SLmv7Divf');"};
        desc.categories = {"pii", "validation"};
        auto pii_valid_crypto_func = PIIIsValidCryptoFunction::GetFunction();
        pii_valid_crypto_func.SetBindCallback(&ScalarContextBind<PIIIsValidCryptoBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_valid_crypto_func, "pii_is_valid_crypto_address", {std::move(desc)});
    }
    // Type-specific detection functions
    {
        FunctionDescription desc;
        desc.description = "Detects all email addresses in the text and returns them as a list of structs.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect_emails('Contact jane@example.com or bob@company.org');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_emails_func = PIIDetectEmailsFunction::GetFunction();
        pii_detect_emails_func.SetBindCallback(&ScalarContextBind<PIIDetectEmailsBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_emails_func, "pii_detect_emails", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Detects all phone numbers in the text and returns them as a list of structs.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect_phones('Call +1-555-0100 or 0800 123 456');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_phones_func = PIIDetectPhonesFunction::GetFunction();
        pii_detect_phones_func.SetBindCallback(&ScalarContextBind<PIIDetectPhonesBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_phones_func, "pii_detect_phones", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Detects all credit card numbers in the text and returns them as a list of structs.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect_credit_cards('Pay with 4111111111111111');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_cc_func = PIIDetectCreditCardsFunction::GetFunction();
        pii_detect_cc_func.SetBindCallback(&ScalarContextBind<PIIDetectCreditCardsBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_cc_func, "pii_detect_credit_cards", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Detects all Social Security Numbers (SSNs) in the text and returns them as a list of structs.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect_ssns('SSN: 123-45-6789');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_ssns_func = PIIDetectSSNsFunction::GetFunction();
        pii_detect_ssns_func.SetBindCallback(&ScalarContextBind<PIIDetectSSNsBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_ssns_func, "pii_detect_ssns", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Detects all person names in the text using NLP and returns them as a list of structs.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect_names('Signed by John Smith and Jane Doe');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_names_func = PIIDetectNamesFunction::GetFunction();
        pii_detect_names_func.SetBindCallback(&ScalarContextBind<PIIDetectNamesBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_names_func, "pii_detect_names", {std::move(desc)});
    }
    {
        FunctionDescription desc;
        desc.description = "Detects all IBAN numbers in the text and returns them as a list of structs.";
        desc.parameter_names = {"text"};
        desc.parameter_types = {LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_detect_ibans('Bank: DE89370400440532013000');"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_ibans_func = PIIDetectIBANsFunction::GetFunction();
        pii_detect_ibans_func.SetBindCallback(&ScalarContextBind<PIIDetectIBANsBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_ibans_func, "pii_detect_ibans", {std::move(desc)});
    }
    // Batch detection function
    {
        FunctionDescription desc;
        desc.description = "Runs all PII detectors on an array of text strings and returns a combined list of all detected entities per input.";
        desc.parameter_names = {"texts"};
        desc.parameter_types = {LogicalType::LIST(LogicalType::VARCHAR)};
        desc.examples = {"SELECT pii_detect_batch(['john@example.com', 'SSN: 123-45-6789']);"};
        desc.categories = {"pii", "detection"};
        auto pii_detect_batch_func = PIIDetectBatchFunction::GetFunction();
        pii_detect_batch_func.SetBindCallback(&ScalarContextBind<PIIDetectBatchBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_detect_batch_func, "pii_detect_batch", {std::move(desc)});
    }
    // Advanced masking functions
    {
        FunctionDescription desc;
        desc.description = "Masks a value of a specific PII type using the specified strategy ('redact', 'hash', 'partial').";
        desc.parameter_names = {"value", "pii_type", "strategy"};
        desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_mask_column('john@example.com', 'email', 'hash');"};
        desc.categories = {"pii", "masking"};
        auto pii_mask_column_func = PIIMaskColumnFunction::GetFunction();
        pii_mask_column_func.SetBindCallback(&ScalarContextBind<PIIMaskColumnBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_mask_column_func, "pii_mask_column", {std::move(desc)});
    }
    // pii_mask_value(value, pii_type, strategy) - mask a whole value of a known type
    {
        FunctionDescription desc;
        desc.description = "Masks a whole value as the given PII type, without detection: for columns known to hold "
                           "PII ('redact', 'partial', 'asterisk', 'hash', 'none').";
        desc.parameter_names = {"value", "pii_type", "strategy"};
        desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR};
        desc.examples = {"SELECT pii_mask_value('Li', 'NAME', 'redact');",
                         "SELECT pii_mask_value('01511234567', 'PHONE', 'partial');"};
        desc.categories = {"pii", "masking"};
        auto pii_mask_value_func = PIIMaskValueFunction::GetFunction();
        pii_mask_value_func.SetBindCallback(&ScalarContextBind<PIIMaskValueBind>::Bind);
        RegisterScalarFunctionWithAlias(loader, pii_mask_value_func, "pii_mask_value", {std::move(desc)});
    }
    // pii_redact_column(value, strategy?) - mask all PII, optional strategy
    {
        FunctionDescription desc;
        desc.description = "Detects and redacts all PII in a text value using the specified strategy. Defaults to 'redact'.";
        desc.parameter_names = {"value", "strategy"};
        desc.examples = {"SELECT pii_redact_column('john@example.com');", "SELECT pii_redact_column('john@example.com', 'hash');"};
        desc.categories = {"pii", "masking"};
        ScalarFunctionSet redact_column_set("anofox_tab_pii_redact_column");
        auto pii_redact_column_func = PIIRedactColumnFunction::GetFunction();
        pii_redact_column_func.SetBindCallback(&ScalarContextBind<PIIRedactColumnBind>::Bind);
        redact_column_set.AddFunction(pii_redact_column_func);
        auto pii_redact_column_default_func = PIIRedactColumnDefaultFunction::GetFunction();
        pii_redact_column_default_func.SetBindCallback(&ScalarContextBind<PIIRedactColumnBind>::Bind);
        redact_column_set.AddFunction(pii_redact_column_default_func);
        RegisterScalarFunctionSetWithAlias(loader, redact_column_set, "pii_redact_column", {std::move(desc)});
    }
    // anofox_tab_pii_status (alias: pii_status)
    {
        FunctionDescription desc;
        desc.description = "Returns the current configuration and status of the PII detection module.";
        desc.examples = {"SELECT * FROM pii_status();"};
        desc.categories = {"pii", "status"};
        auto pii_status_func = CreatePIIStatusFunction();
        RegisterTableFunctionWithAlias(loader, pii_status_func, "pii_status", {std::move(desc)});
    }
    // anofox_tab_pii_scan_table (alias: pii_scan_table)
    {
        FunctionDescription desc;
        desc.description = "Scans all string columns of a table and returns a summary of detected PII types per column.";
        desc.parameter_names = {"table_name", "columns"};
        desc.examples = {"SELECT * FROM pii_scan_table('customers');"};
        desc.categories = {"pii", "audit"};
        auto pii_scan_set = CreatePIIScanTableFunctionSet();
        RegisterTableFunctionSetWithAlias(loader, pii_scan_set, "pii_scan_table", {std::move(desc)});
    }
    // anofox_tab_pii_audit_table (alias: pii_audit_table)
    {
        FunctionDescription desc;
        desc.description = "Returns a row-level audit of PII detected in all string columns of a table.";
        desc.parameter_names = {"table_name", "columns"};
        desc.examples = {"SELECT * FROM pii_audit_table('customers');"};
        desc.categories = {"pii", "audit"};
        auto pii_audit_set = CreatePIIAuditTableFunctionSet();
        RegisterTableFunctionSetWithAlias(loader, pii_audit_set, "pii_audit_table", {std::move(desc)});
    }
    // anofox_tab_pii_scan_query (alias: pii_scan_query)
    {
        FunctionDescription desc;
        desc.description = "Scans all string columns of a query result and returns a summary of detected PII types per column.";
        desc.parameter_names = {"query"};
        desc.examples = {"SELECT * FROM pii_scan_query((SELECT * FROM customers WHERE country = 'DE'));"};
        desc.categories = {"pii", "audit"};
        RegisterTableFunctionWithAlias(loader, CreatePIIScanQueryFunction(), "pii_scan_query", {std::move(desc)});
    }
    // anofox_tab_pii_audit_query (alias: pii_audit_query)
    {
        FunctionDescription desc;
        desc.description = "Returns a row-level audit of PII detected in all string columns of a query result.";
        desc.parameter_names = {"query"};
        desc.examples = {"SELECT * FROM pii_audit_query((SELECT * FROM customers WHERE country = 'DE'));"};
        desc.categories = {"pii", "audit"};
        RegisterTableFunctionWithAlias(loader, CreatePIIAuditQueryFunction(), "pii_audit_query", {std::move(desc)});
    }
    // anofox_ner_status - NER model status (no alias, direct name)
    {
        FunctionDescription desc;
        desc.description = "Returns the status of the NER (Named Entity Recognition) model used for name detection.";
        desc.examples = {"SELECT * FROM anofox_ner_status();"};
        desc.categories = {"pii", "status"};
        auto ner_status_func = CreateNERStatusFunction();
        CreateTableFunctionInfo ner_info(ner_status_func);
        ner_info.descriptions = {std::move(desc)};
        loader.RegisterFunction(ner_info);
    }
    // anofox_tab_pii_config (alias: pii_config)
    {
        FunctionDescription desc;
        desc.description = "Returns the current configuration settings of the PII detection module.";
        desc.examples = {"SELECT * FROM pii_config();"};
        desc.categories = {"pii", "config"};
        auto pii_config_func = CreatePIIConfigFunction();
        RegisterTableFunctionWithAlias(loader, pii_config_func, "pii_config", {std::move(desc)});
    }

    AnofoxTrace(AnofoxLogLevel::Debug, "PII detection functions registered");
}

} // namespace anofox
} // namespace duckdb
