#pragma once

#include "duckdb/main/extension/extension_loader.hpp"

#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <mutex>
#include <functional>
#include <unordered_map>
#include <optional>

namespace duckdb_re2 {
class RE2;
}

namespace duckdb {
namespace anofox {

/**
 * Supported PII entity types
 */
enum class PIIType {
    EMAIL,           // Email addresses
    PHONE,           // Phone numbers (international)
    CREDIT_CARD,     // Credit card numbers (Visa, MC, Amex, Discover)
    US_SSN,          // US Social Security Numbers
    IP_ADDRESS,      // IPv4 and IPv6 addresses
    IBAN,            // International Bank Account Numbers
    DE_TAX_ID,       // German Tax ID (Steueridentifikationsnummer)
    DATE_OF_BIRTH,   // A date following a birth keyword (geb., Geburtsdatum, DOB, born on)
    DE_SVNR,         // German pension insurance number (Rentenversicherungsnummer)
    DE_KVNR,         // German health insurance number (Krankenversichertennummer)
    DE_ID_CARD,      // German Personalausweis / Reisepass document number
    URL,             // HTTP(S) and FTP(S) URLs
    NAME,            // Person names (NER-based detection, PER entities)
    ORGANIZATION,    // Organization/company names (NER-based, ORG entities)
    LOCATION,        // Geographic locations (NER-based, LOC entities)
    MISC,            // Miscellaneous entities (NER-based, MISC entities - events, languages)
    US_PASSPORT,
    CRYPTO_ADDRESS,
    UK_NINO,
    MAC_ADDRESS,     // Network hardware addresses
    API_KEY,         // API keys (AWS, GitHub, generic)
    POSTAL_CODE,     // DE/AT/CH, NL and UK postcodes in an address context (opt-in)
    UNKNOWN
};

/**
 * Convert PIIType to string representation
 */
std::string PIITypeToString(PIIType type);

/**
 * Convert string to PIIType (case-insensitive)
 */
PIIType StringToPIIType(const std::string &str);

/**
 * True for types that are only detected when named explicitly (in
 * anofox_pii_enabled_types or as a type argument), never by default
 */
bool IsOptInPIIType(PIIType type);

/**
 * Masking strategies for PII
 */
enum class MaskStrategy {
    REDACT,    // Replace with [REDACTED] or similar
    HASH,      // Replace with SHA-256 hash (truncated)
    PARTIAL,   // Show partial value (e.g., ***-**-1234 for SSN)
    ASTERISK,  // Replace with asterisks (same length)
    NONE       // No masking (for detection only)
};

/**
 * Convert MaskStrategy to string
 */
std::string MaskStrategyToString(MaskStrategy strategy);

/**
 * Convert string to MaskStrategy (case-insensitive)
 */
MaskStrategy StringToMaskStrategy(const std::string &str);

/**
 * Convert string to MaskStrategy (case-insensitive); throws InvalidInputException
 * for a value that names no strategy, where StringToMaskStrategy returns NONE
 */
MaskStrategy ParseMaskStrategy(const std::string &str);

/**
 * Result of a PII detection match
 */
struct PIIMatch {
    PIIType type;              // Type of PII detected
    std::string matched_text;  // The actual matched text
    size_t start_pos;          // Start position in original string
    size_t end_pos;            // End position in original string (exclusive)
    double confidence;         // Confidence score (0.0 - 1.0)

    PIIMatch() : type(PIIType::UNKNOWN), start_pos(0), end_pos(0), confidence(0.0) {}

    PIIMatch(PIIType t, const std::string &text, size_t start, size_t end, double conf = 1.0)
        : type(t), matched_text(text), start_pos(start), end_pos(end), confidence(conf) {}

    // Convert to JSON representation
    std::string ToJSON() const;
};

/**
 * Byte classes that occur in a text, computed once per text in a single pass.
 * PIIRecognizer::CanMatch() reads them to skip patterns that cannot match.
 */
struct TextScanHints {
    size_t len = 0;          // Bytes
    size_t digit_count = 0;  // ASCII digits
    bool has_digit = false;
    bool has_at = false;
    bool has_colon = false;
    bool has_dot = false;
    bool has_slash = false;
    bool has_hyphen = false;
    bool has_upper = false;  // ASCII A-Z
    bool has_underscore = false;

    static TextScanHints Analyze(std::string_view text);
};

/**
 * Interface for PII pattern recognizers
 */
class PIIRecognizer {
public:
    virtual ~PIIRecognizer() = default;

    /**
     * Whether a text with these hints can hold a match of FindMatches() or
     * FindChecksumFailures(). False must be certain (a match is impossible);
     * true only means "scan it". Most patterns are case-insensitive, so
     * has_upper is of use only where Validate() or the pattern insists on case.
     */
    virtual bool CanMatch(const TextScanHints &hints) const {
        return true;
    }

    /**
     * Get the PII type this recognizer detects
     */
    virtual PIIType GetType() const = 0;

    /**
     * Get pattern name for display
     */
    virtual std::string GetName() const = 0;

    /**
     * Find all matches in the input text
     * @param text: Input text to scan
     * @return Vector of matches found
     */
    virtual std::vector<PIIMatch> FindMatches(const std::string &text) const = 0;

    /**
     * Validate a candidate match (e.g., checksum validation)
     * @param text: The matched text to validate
     * @return true if valid
     */
    virtual bool Validate(const std::string &text) const = 0;

    /**
     * Whether Validate() alone decides that a whole value is of this type:
     * true for types with a checksum or a complete format check. For the
     * others Validate() accepts any text (or checks only part of the format),
     * so a value counts only when FindMatches() covers all of it.
     */
    virtual bool HasStandaloneValidator() const {
        return false;
    }

    /**
     * Apply partial masking specific to this PII type
     * @param text: The text to partially mask
     * @return Partially masked text (e.g., ***-**-1234 for SSN)
     */
    virtual std::string GetPartialMask(const std::string &text) const = 0;

    /**
     * Find values that have the shape of this type but fail its checksum.
     * Only used when anofox_pii_require_checksum is false; the matches carry
     * a lowered confidence. Default: none (types without a checksum).
     */
    virtual std::vector<PIIMatch> FindChecksumFailures(const std::string &text) const {
        return {};
    }
};

/**
 * Compile a recognizer pattern; throws InvalidInputException when RE2 rejects
 * it.
 * @param name: Recognizer name for the error message
 * @param latin1_bytes: Match single bytes instead of UTF-8 characters, for a
 *        pattern written in terms of UTF-8 lead and continuation bytes
 */
std::unique_ptr<duckdb_re2::RE2> CompilePIIPattern(const std::string &name, const std::string &pattern,
                                                   bool case_sensitive, bool latin1_bytes = false);

/**
 * Find the leftmost match that starts at or after byte `offset` of `text` and
 * move `offset` behind it, so a loop over the calls visits the matches in text
 * order. The pattern always sees the whole text: \b and ^ look at the bytes
 * before `offset`, which a search in a substring would hide.
 * @param groups: Receives the match (groups[0]) and its capture groups as
 *        views into `text`; a group that took no part has data() == nullptr
 * @param group_count: Size of `groups`, 1 to 4
 */
bool FindNextPIIMatch(const duckdb_re2::RE2 &pattern, std::string_view text, size_t &offset,
                      std::string_view *groups, size_t group_count = 1);

/**
 * Base class for regex-based recognizers. The patterns run on RE2: linear in
 * the length of the text and without recursion, where std::regex backtracked
 * and could overflow the stack on long values.
 */
class RegexRecognizer : public PIIRecognizer {
public:
    RegexRecognizer(PIIType type, const std::string &name, const std::string &pattern, bool case_sensitive = false,
                    bool latin1_bytes = false);
    ~RegexRecognizer() override;

    PIIType GetType() const override;
    std::string GetName() const override;
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

protected:
    PIIType type_;
    std::string name_;
    std::unique_ptr<duckdb_re2::RE2> pattern_;
};

/**
 * Credit card number recognizer with Luhn checksum validation
 */
class CreditCardRecognizer : public RegexRecognizer {
public:
    CreditCardRecognizer();
    ~CreditCardRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! ScanCardChains drops chains of fewer than 13 digits
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 13;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
    std::vector<PIIMatch> FindChecksumFailures(const std::string &text) const override;

private:
    static bool LuhnCheck(const std::string &digits);
    //! True when the digits carry a known brand prefix (IIN range) and a length that brand issues
    static bool HasCardBrandPrefix(const std::string &digits);
    //! Card-shaped digit chains with a brand prefix: those that pass Luhn, or
    //! (checksum_failures) those that fail it, reported at the given confidence
    std::vector<PIIMatch> ScanCardChains(const std::string &text, bool checksum_failures, double confidence) const;
};

/**
 * US Social Security Number recognizer
 */
class USSSNRecognizer : public RegexRecognizer {
public:
    USSSNRecognizer();
    ~USSSNRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! 9 digits and two separators: 123-45-6789
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 9 && hints.len >= 11;
    }
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * IBAN recognizer with MOD-97 checksum validation
 */
class IBANRecognizer : public RegexRecognizer {
public:
    IBANRecognizer();
    ~IBANRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! Two check digits (the BBAN may be letters only) and the shortest registered length (NO, 15)
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 2 && hints.len >= 15;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
    std::vector<PIIMatch> FindChecksumFailures(const std::string &text) const override;

    //! Length of an IBAN registered for the two-letter country code (SWIFT
    //! IBAN registry), 0 for an unknown country
    static size_t RegisteredLength(const std::string &country);

private:
    static bool Mod97Check(const std::string &iban);
    //! MOD-97 checksum plus a registered country and its IBAN length
    static bool IsValidIban(const std::string &iban);
};

/**
 * German Tax ID (Steueridentifikationsnummer) recognizer
 */
class DETaxIDRecognizer : public RegexRecognizer {
public:
    DETaxIDRecognizer();
    ~DETaxIDRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! 11 digits
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 11;
    }
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    static bool ChecksumValidate(const std::string &digits);
};

/**
 * IP Address recognizer (IPv4 and IPv6)
 */
class IPAddressRecognizer : public RegexRecognizer {
public:
    IPAddressRecognizer();
    ~IPAddressRecognizer() override;
    //! IPv4: four octets joined by dots; IPv6: colons and at least one decimal digit (IsValidIPv6)
    bool CanMatch(const TextScanHints &hints) const override {
        return (hints.has_dot && hints.digit_count >= 4) || (hints.has_colon && hints.has_digit);
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * URL recognizer
 */
class URLRecognizer : public RegexRecognizer {
public:
    URLRecognizer();
    ~URLRecognizer() override;
    //! "://" after the scheme
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.has_colon && hints.has_slash;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * Email recognizer (reuses existing email validation logic)
 */
class EmailRecognizer : public RegexRecognizer {
public:
    EmailRecognizer();
    ~EmailRecognizer() override;
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.has_at;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * MAC Address recognizer (network hardware addresses)
 */
class MACAddressRecognizer : public RegexRecognizer {
public:
    MACAddressRecognizer();
    ~MACAddressRecognizer() override;
    //! AA:BB:CC:DD:EE:FF and aabb.ccdd.eeff need no digit; the bare 12-character form needs one
    bool CanMatch(const TextScanHints &hints) const override {
        return (hints.len >= 17 && (hints.has_colon || hints.has_hyphen)) || (hints.len >= 14 && hints.has_dot) ||
               (hints.len >= 12 && hints.has_digit);
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * UK National Insurance Number recognizer
 */
class UKNINORecognizer : public RegexRecognizer {
public:
    UKNINORecognizer();
    ~UKNINORecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! Three letters and 6 digits
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 6 && hints.len >= 9;
    }
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * US Passport number recognizer
 */
class USPassportRecognizer : public RegexRecognizer {
public:
    USPassportRecognizer();
    ~USPassportRecognizer() override;
    //! A letter and 8 digits
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 8 && hints.len >= 9;
    }
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * Phone number recognizer (pattern-based, lightweight)
 */
class PhoneRecognizer : public RegexRecognizer {
public:
    PhoneRecognizer();
    ~PhoneRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! Validate() rejects numbers of fewer than 7 digits
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 7;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    //! Deep validation (anofox_pii_deep_validation): false only when the phone module can judge
    //! the number and finds its length impossible
    static bool PassesDeepValidation(const std::string &text);
};

/**
 * API Key recognizer (AWS, GitHub, generic high-entropy)
 */
class APIKeyRecognizer : public RegexRecognizer {
public:
    APIKeyRecognizer();
    ~APIKeyRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! 32 characters, or an AWS key: "AKIA" in capitals (Validate) and 16 more. No digit is required.
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.len >= 32 || (hints.len >= 20 && hints.has_upper);
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    static double CalculateShannonEntropy(const std::string &text);
};

/**
 * Cryptocurrency Address recognizer (Bitcoin, Ethereum)
 */
class CryptoAddressRecognizer : public RegexRecognizer {
public:
    CryptoAddressRecognizer();
    ~CryptoAddressRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! Every form starts with a digit or has one in its prefix (1.../3..., bc1..., 0x...)
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.has_digit && hints.len >= 26;
    }
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    static bool ValidateBitcoinAddress(const std::string &address);
    static std::vector<uint8_t> DecodeBase58(const std::string &input);
    static bool ValidateEthereumAddress(const std::string &address);
};

/**
 * Date of birth recognizer: a date (DD.MM.YYYY, YYYY-MM-DD, DD/MM/YYYY,
 * "12. März 1985", "March 12, 1985") that follows a birth keyword within a few
 * words. Plain dates are not matched. Implemented in
 * anofox_pii_recognizers_extra.cpp.
 */
class DateOfBirthRecognizer : public RegexRecognizer {
public:
    DateOfBirthRecognizer();
    ~DateOfBirthRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! The shortest date is 5.5.80, behind a keyword of at least three letters
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 4 && hints.len >= 9;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    std::unique_ptr<duckdb_re2::RE2> keyword_;
};

/**
 * German pension insurance number (Rentenversicherungsnummer, often called
 * Sozialversicherungsnummer): area, birth date, initial, serial, check digit
 */
class DESVNRRecognizer : public RegexRecognizer {
public:
    DESVNRRecognizer();
    ~DESVNRRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! 11 digits and a letter
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 11 && hints.len >= 12;
    }
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;
};

/**
 * German health insurance number (Krankenversichertennummer, KVNR): a letter
 * and 9 digits whose last digit is the check digit; matched only after a
 * keyword (Krankenversichertennummer, Versichertennummer, KVNR, eGK, ...)
 */
class DEKVNRRecognizer : public RegexRecognizer {
public:
    DEKVNRRecognizer();
    ~DEKVNRRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! A letter in capitals (Validate) and 9 digits
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 9 && hints.has_upper;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    std::unique_ptr<duckdb_re2::RE2> keyword_;
};

/**
 * German Personalausweis / Reisepass document number with the ICAO 9303
 * check digit; without the check digit a keyword must precede it
 */
class DEIDCardRecognizer : public RegexRecognizer {
public:
    DEIDCardRecognizer();
    ~DEIDCardRecognizer() override;
    bool HasStandaloneValidator() const override {
        return true;
    }
    //! Case-sensitive pattern: a capital first, at least one digit (Validate), 9 characters
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.has_upper && hints.has_digit && hints.len >= 9;
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    std::unique_ptr<duckdb_re2::RE2> keyword_;
};

/**
 * Postal codes (DE/AT/CH, NL, UK) in an address context. Opt-in type.
 */
class PostalCodeRecognizer : public RegexRecognizer {
public:
    PostalCodeRecognizer();
    ~PostalCodeRecognizer() override;
    //! DE/AT/CH and NL codes have 4 digits or more; UK codes have two and capitals (M1 1AE)
    bool CanMatch(const TextScanHints &hints) const override {
        return hints.digit_count >= 4 || (hints.digit_count >= 2 && hints.has_upper);
    }
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    std::unique_ptr<duckdb_re2::RE2> dach_;
    std::unique_ptr<duckdb_re2::RE2> nl_;
    std::unique_ptr<duckdb_re2::RE2> uk_;
    std::unique_ptr<duckdb_re2::RE2> keyword_;
    std::unique_ptr<duckdb_re2::RE2> street_;
};

/**
 * Person Name recognizer (NER-based detection, PER entities)
 * Uses the ggml NER model (anofox_ner_model) with dictionary fallback
 */
class NameRecognizer : public PIIRecognizer {
public:
    NameRecognizer();
    ~NameRecognizer() override;

    PIIType GetType() const override;
    std::string GetName() const override;
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

    /**
     * The dictionary fallback used when the NER model is not available or
     * finds no person: a capitalised given name from the dictionary
     * (CommonGivenNames) plus up to two following capitalised words.
     * Unicode-aware (Latin letters with diacritics), whole words only;
     * matches have confidence 0.5.
     */
    static std::vector<PIIMatch> ExtractWithDictionary(const std::string &text);
};

/**
 * Organization Name recognizer (NER-based detection, ORG entities)
 * Uses the ggml NER model (anofox_ner_model) to detect company/organization names
 */
class OrganizationRecognizer : public PIIRecognizer {
public:
    OrganizationRecognizer();
    ~OrganizationRecognizer() override;

    PIIType GetType() const override;
    std::string GetName() const override;
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    PIIType type_;
};

/**
 * Location recognizer (NER-based detection, LOC entities)
 * Uses the ggml NER model (anofox_ner_model) to detect geographic locations
 */
class LocationRecognizer : public PIIRecognizer {
public:
    LocationRecognizer();
    ~LocationRecognizer() override;

    PIIType GetType() const override;
    std::string GetName() const override;
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    PIIType type_;
};

/**
 * Miscellaneous Entity recognizer (NER-based detection, MISC entities)
 * Uses the ggml NER model (anofox_ner_model) to detect misc entities (events, languages, etc.; only distilbert-en tags them)
 */
class MiscRecognizer : public PIIRecognizer {
public:
    MiscRecognizer();
    ~MiscRecognizer() override;

    PIIType GetType() const override;
    std::string GetName() const override;
    std::vector<PIIMatch> FindMatches(const std::string &text) const override;
    bool Validate(const std::string &text) const override;
    std::string GetPartialMask(const std::string &text) const override;

private:
    PIIType type_;
};

/**
 * Immutable value snapshot of the PII configuration.
 *
 * Worker threads must never read the mutable PIIConfig singleton directly;
 * the SQL functions take one snapshot per statement (StatementSettings in
 * anofox_statement_settings.hpp) and read all options through it. This avoids
 * data races with concurrent SET callbacks mutating the singleton, and a SET
 * from another connection never changes the configuration between two chunks
 * of a running statement.
 */
struct PIIConfigSnapshot {
    double min_confidence = 0.5;
    MaskStrategy default_mask_strategy = MaskStrategy::REDACT;
    std::vector<PIIType> enabled_types;  // Empty = all types enabled
    bool deep_validation = false;
    bool require_checksum = true;  // false: report checksum failures (IBAN, card) at lower confidence
    bool ner_required = false;     // anofox_ner_required: error instead of dictionary fallback without NER
    std::string phone_default_region;  // anofox_tab_phonenumber_default_region (PHONE hash, deep validation)
    std::string hash_key;  // anofox_pii_hash_key, a secret: never log or return it. Empty = unkeyed SHA-256

    bool IsTypeEnabled(PIIType type) const;
};

/**
 * PII Detection Engine
 * Main class for detecting and masking PII in text
 */
class PIIEngine {
public:
    PIIEngine();
    ~PIIEngine() = default;

    /**
     * Get singleton instance
     */
    static PIIEngine& Instance();

    /**
     * Detect all PII in input text using a snapshot of the current
     * configuration (convenience overload).
     */
    std::vector<PIIMatch> Detect(
        const std::string &text,
        const std::vector<PIIType> &types = {}
    ) const;

    /**
     * Detect all PII in input text.
     *
     * Configuration semantics (applied centrally here):
     * - An explicit non-empty `types` argument overrides the configured
     *   `enabled_types` filter; otherwise the snapshot filter applies.
     * - Matches below the snapshot `min_confidence` are dropped.
     * - Overlapping matches are resolved deterministically (see
     *   ResolveOverlaps), so the result contains non-overlapping matches
     *   sorted by position.
     *
     * @param text: Input text to scan
     * @param types: Optional filter for specific PII types (empty = use config)
     * @param config: Configuration snapshot taken by the caller
     * @return Vector of non-overlapping matches, sorted by position
     */
    std::vector<PIIMatch> Detect(
        const std::string &text,
        const std::vector<PIIType> &types,
        const PIIConfigSnapshot &config
    ) const;

    /**
     * Batch detection of PII in multiple texts using a snapshot of the
     * current configuration (convenience overload).
     */
    std::vector<std::vector<PIIMatch>> DetectBatch(
        const std::vector<std::string> &texts,
        const std::vector<PIIType> &types = {}
    ) const;

    /**
     * Batch detection of PII in multiple texts
     * Pre-warms NER cache for efficiency when processing many texts
     * @param texts: Vector of input texts to scan
     * @param types: Optional filter for specific PII types (empty = use config)
     * @param config: Configuration snapshot taken by the caller
     * @param max_threads: Upper bound of the threads that match the patterns
     *        of a large batch; the result does not depend on it
     * @return Vector of match vectors (one per input text)
     */
    std::vector<std::vector<PIIMatch>> DetectBatch(
        const std::vector<std::string> &texts,
        const std::vector<PIIType> &types,
        const PIIConfigSnapshot &config,
        size_t max_threads = 1
    ) const;

    /**
     * Whether each text holds any PII: DetectBatch() reduced to "is there a
     * match". A text with a pattern match is never sent to the NER model.
     * @return One flag per input text
     */
    std::vector<bool> ContainsBatch(
        const std::vector<std::string> &texts,
        const std::vector<PIIType> &types,
        const PIIConfigSnapshot &config
    ) const;

    /**
     * Mask all PII in input text using a snapshot of the current
     * configuration (convenience overload).
     */
    std::string Mask(
        const std::string &text,
        MaskStrategy strategy,
        const std::vector<PIIType> &types = {}
    ) const;

    /**
     * Mask all PII in input text. Detection (and thus configuration
     * filtering and overlap resolution) is shared with Detect(), so each
     * region of the input is replaced exactly once.
     * @param text: Input text to process
     * @param strategy: Masking strategy to apply
     * @param types: Optional filter for specific PII types (empty = use config)
     * @param config: Configuration snapshot taken by the caller
     * @return Text with PII masked
     */
    std::string Mask(
        const std::string &text,
        MaskStrategy strategy,
        const std::vector<PIIType> &types,
        const PIIConfigSnapshot &config
    ) const;

    /**
     * Mask the given matches of a text (Mask() without the detection).
     * @param text: Input text the matches were found in
     * @param matches: Result of Detect() or DetectBatch() for `text`:
     *        non-overlapping and sorted by position
     * @param strategy: Masking strategy to apply
     * @param config: Configuration snapshot the matches were detected with
     * @return Text with the matches masked
     */
    std::string MaskFromMatches(
        const std::string &text,
        const std::vector<PIIMatch> &matches,
        MaskStrategy strategy,
        const PIIConfigSnapshot &config
    ) const;

    /**
     * Mask a whole value as the given PII type, without detection
     * (pii_mask_value). redact gives the type label, asterisk one '*' per
     * character, partial the type's partial mask, hash the type's normalised
     * hash, none the value. An empty value stays empty.
     */
    std::string MaskValue(const std::string &value, PIIType type, MaskStrategy strategy) const;

    /**
     * Get list of supported PII types
     */
    std::vector<PIIType> GetSupportedTypes() const;

    /**
     * Register a custom recognizer
     */
    void RegisterRecognizer(std::unique_ptr<PIIRecognizer> recognizer);

    /**
     * Validate a text for a specific PII type
     * First checks if text matches the pattern, then validates checksum if applicable
     * @param text: Input text to validate
     * @param type: PII type to validate against
     * @return true if text is valid for the specified type
     */
    bool ValidateType(const std::string &text, PIIType type) const;

private:
    std::vector<std::unique_ptr<PIIRecognizer>> recognizers_;

    /**
     * Initialize default recognizers
     */
    void InitializeDefaultRecognizers();

    /**
     * Resolve overlapping matches deterministically.
     *
     * Priority: the match with the earlier start position wins; on ties the
     * longer match wins, then the higher confidence, then the lower PIIType
     * enumeration value (more specific, checksum-validated types come first
     * in the enumeration). Lower-priority matches overlapping a kept match
     * are dropped, so masking can replace each region exactly once.
     */
    static std::vector<PIIMatch> ResolveOverlaps(std::vector<PIIMatch> matches);

    /**
     * First detection phase: the matches of the pattern (non-NER)
     * recognizers among effective_types, resolved. Unicode space separators
     * count as ASCII spaces; offsets refer to `text`. Sets run_ner when a NER
     * recognizer is selected and could add a match: when some letter of the
     * text lies outside the pattern matches.
     */
    std::vector<PIIMatch> DetectPatterns(const std::string &text, const std::vector<PIIType> &effective_types,
                                         const PIIConfigSnapshot &config, bool &run_ner) const;

    /**
     * Second detection phase: add the matches of the selected NER
     * recognizers to the resolved pattern matches and resolve again.
     */
    std::vector<PIIMatch> AddNERMatches(const std::string &text, const std::vector<PIIType> &effective_types,
                                        const PIIConfigSnapshot &config, std::vector<PIIMatch> matches) const;

    /**
     * AddNERMatches() for several texts with one batched model run: for each
     * index in `rows`, matches[row] holds the pattern matches of texts[row]
     * and is replaced by the complete result.
     */
    void AddNERMatchesBatch(const std::vector<std::string> &texts, const std::vector<size_t> &rows,
                            const std::vector<PIIType> &effective_types, const PIIConfigSnapshot &config,
                            std::vector<std::vector<PIIMatch>> &matches) const;

    /**
     * Apply masking to a single match
     */
    std::string ApplyMask(const PIIMatch &match, MaskStrategy strategy) const;

    /**
     * Get recognizer for a specific type
     */
    const PIIRecognizer* GetRecognizer(PIIType type) const;
};

/**
 * Column-level PII scan result
 */
struct PIIScanResult {
    std::string column_name;
    PIIType pii_type;
    int64_t match_count;
    std::vector<std::string> sample_values;  // Up to 5 sample matches
    double confidence;  // Average confidence across matches

    PIIScanResult() : pii_type(PIIType::UNKNOWN), match_count(0), confidence(0.0) {}
};

/**
 * Row-level PII audit result
 */
struct PIIAuditResult {
    int64_t row_id;
    std::string column_name;
    PIIType pii_type;
    std::string original_value;
    std::string masked_value;
    size_t start_pos;
    size_t end_pos;
    double confidence;

    PIIAuditResult() : row_id(0), pii_type(PIIType::UNKNOWN), start_pos(0), end_pos(0), confidence(0.0) {}
};

/**
 * PII Configuration Singleton
 * Manages runtime configuration for PII detection and masking.
 *
 * All accessors are mutex-guarded; the query path takes a PIIConfigSnapshot
 * via Snapshot() once per statement and reads through it.
 */
class PIIConfig {
public:
    static PIIConfig& Get();

    // Thread-safe value snapshot for use on the query path
    PIIConfigSnapshot Snapshot() const;

    // Confidence threshold for NER-based detection (0.0 - 1.0)
    void SetMinConfidence(double value);

    // Default masking strategy
    std::string GetDefaultMaskStrategyString() const;
    void SetDefaultMaskStrategy(const std::string &strategy);

    // Enabled PII types filter (empty = all types enabled)
    std::string GetEnabledTypesString() const;
    void SetEnabledTypes(const std::string &types_csv);

    // Deep validation for emails and phones (uses existing validators)
    bool IsDeepValidationEnabled() const;
    void SetDeepValidation(bool enabled);

    // Checksum gate for IBAN and credit card matches
    void SetRequireChecksum(bool enabled);

    // Secret key of the HASH strategy: with a key it is HMAC-SHA-256, without
    // one (empty) unkeyed SHA-256. The key must not reach logs or results.
    void SetHashKey(const std::string &key);
    std::string GetHashKey() const;

    // Configuration limits
    static constexpr double MIN_CONFIDENCE = 0.0;
    static constexpr double MAX_CONFIDENCE = 1.0;
    static constexpr double DEFAULT_MIN_CONFIDENCE = 0.5;
    static constexpr const char* DEFAULT_MASK_STRATEGY = "redact";

private:
    PIIConfig();
    ~PIIConfig() = default;
    PIIConfig(const PIIConfig&) = delete;
    PIIConfig& operator=(const PIIConfig&) = delete;

    mutable std::mutex mutex_;
    double min_confidence_;
    MaskStrategy default_mask_strategy_;
    std::vector<PIIType> enabled_types_;  // Empty = all types
    bool deep_validation_ = false;        // Use email/phone validators
    bool require_checksum_ = true;        // Drop IBAN/card matches failing the checksum
    std::string hash_key_;                // Secret of the HASH strategy (empty = unkeyed)
};

/**
 * Register PII configuration options with DuckDB
 */
void RegisterPIIOptions(ExtensionLoader &loader);

/**
 * Register PII functions with DuckDB
 */
void RegisterPIIFunctions(ExtensionLoader &loader);

} // namespace anofox
} // namespace duckdb
