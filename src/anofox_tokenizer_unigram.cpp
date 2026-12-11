#include "anofox_tokenizer_unigram.hpp"
#include "anofox_trace.hpp"
#include "yyjson.hpp"
#include "utf8proc.hpp"
#include "re2/re2.h"

#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>

namespace duckdb {
namespace anofox {
namespace {
using namespace duckdb_yyjson;
using Offset = std::pair<size_t, size_t>;
struct Rune {
    uint32_t cp;
    Offset offset;
};
using Text = std::vector<Rune>;

constexpr size_t MAX_PIPELINE_DEPTH = 8;
constexpr size_t MAX_PIPELINE_NODES = 128;
constexpr size_t MAX_INPUT_BYTES = 64 * 1024;
constexpr size_t MAX_NORMALIZED_RUNES = 256 * 1024;
constexpr size_t MAX_PIECE_BYTES = 1024;
constexpr size_t MAX_ASSET_BYTES = 64 * 1024 * 1024;
constexpr int64_t TOKEN_ID_LIMIT = int64_t(1) << 31;

[[noreturn]] void Invalid(const std::string &message) {
    throw std::invalid_argument("unigram_tokenizer: " + message);
}
std::string RequireString(yyjson_val *v) {
    if (!yyjson_is_str(v)) {
        Invalid("expected a JSON string");
    }
    return {yyjson_get_str(v), yyjson_get_len(v)};
}
std::string RequireField(yyjson_val *v, const char *key) {
    return RequireString(yyjson_obj_get(v, key));
}
bool Flag(yyjson_val *v, const char *key, bool fallback = false) {
    auto f = yyjson_obj_get(v, key);
    if (!f) {
        return fallback;
    }
    if (!yyjson_is_bool(f)) {
        Invalid(std::string("expected boolean ") + key);
    }
    return yyjson_get_bool(f);
}
int64_t RequireNonNegInt(yyjson_val *v) {
    if (!yyjson_is_int(v) || yyjson_get_sint(v) < 0) {
        Invalid("expected nonnegative integer");
    }
    return yyjson_get_sint(v);
}

struct PipelineBudget {
    size_t nodes = 0;
    void Check(size_t depth) {
        if (depth > MAX_PIPELINE_DEPTH) {
            Invalid("pipeline nesting limit exceeded");
        }
        if (++nodes > MAX_PIPELINE_NODES) {
            Invalid("pipeline node limit exceeded");
        }
    }
};
size_t NormalizationLimit(size_t bytes) {
    // Saturate before multiplying: used for untrusted added-token strings too.
    return bytes >= (MAX_NORMALIZED_RUNES - 1024) / 32 ? MAX_NORMALIZED_RUNES : bytes * 32 + 1024;
}
void CheckGrowth(size_t size, size_t extra, size_t limit) {
    if (size > limit || extra > limit - size) {
        Invalid("normalization growth limit exceeded");
    }
}
size_t Utf8Len(uint32_t cp) {
    return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}
int64_t CheckId(yyjson_val *value) {
    auto id = RequireNonNegInt(value);
    if (id >= TOKEN_ID_LIMIT) {
        Invalid("token id must be less than 2^31");
    }
    return id;
}

bool IsWhitespace(uint32_t c) {
    return (c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) ||
           c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}
#include "anofox_tokenizer_word_ranges.inc"
bool IsWordChar(uint32_t cp) {
    // HF added_vocabulary.rs uses Rust regex Unicode \w, not Unicode's
    // contiguous general-category numbers. In particular No is excluded and
    // Alphabetic symbols are included. Pin the complete property to HF 0.22.1.
    if (cp < 128) {
        return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9') || cp == '_';
    }
    auto found = std::lower_bound(HF_WORD_RANGES.begin(), HF_WORD_RANGES.end(), cp,
                                  [](const auto &range, uint32_t value) { return range.second < value; });
    return found != HF_WORD_RANGES.end() && found->first <= cp;
}

Text Decode(const std::string &s) {
    Text out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        utf8proc_int32_t cp;
        auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(s.data() + i), s.size() - i, &cp);
        if (n <= 0) {
            Invalid("input is not valid UTF-8");
        }
        out.push_back({static_cast<uint32_t>(cp), {i, i + size_t(n)}});
        i += n;
    }
    return out;
}
void AppendUTF8(std::string &s, uint32_t cp) {
    std::array<utf8proc_uint8_t, 4> bytes;
    auto n = utf8proc_encode_char(static_cast<utf8proc_int32_t>(cp), bytes.data());
    s.append(reinterpret_cast<const char *>(bytes.data()), n);
}
std::string EncodeText(const Text &t, size_t begin, size_t end) {
    std::string s;
    s.reserve(end - begin);
    for (size_t i = begin; i < end; ++i) {
        AppendUTF8(s, t[i].cp);
    }
    return s;
}
Text Slice(const Text &t, size_t b, size_t e) {
    return Text(t.begin() + b, t.begin() + e);
}

// SentencePiece's serialized Darts double-array trie: LE byte count, LE units,
// then NUL-terminated UTF-8 replacements. Bounds checks also cover corrupt assets.
struct CharsMap {
    std::vector<uint32_t> units;
    std::string replacements;
    static size_t OffsetOf(uint32_t u) {
        return size_t(u >> 10) << ((u & 512) >> 6);
    }
    explicit CharsMap(const std::string &base64) {
        const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::array<int, 256> table;
        table.fill(-1);
        for (size_t i = 0; i < alphabet.size(); ++i) {
            table[static_cast<unsigned char>(alphabet[i])] = int(i);
        }
        std::vector<unsigned char> bytes;
        uint32_t acc = 0;
        int bits = 0;
        bool padding = false;
        for (unsigned char c : base64) {
            if (c == '=') {
                padding = true;
                continue;
            }
            if (padding || table[c] < 0) {
                Invalid("invalid base64 charsmap");
            }
            acc = (acc << 6) | uint32_t(table[c]);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                bytes.push_back(static_cast<unsigned char>(acc >> bits));
            }
        }
        auto read32 = [&](size_t p) {
            if (p + 4 > bytes.size()) {
                Invalid("truncated charsmap");
            }
            return uint32_t(bytes[p]) | (uint32_t(bytes[p + 1]) << 8) | (uint32_t(bytes[p + 2]) << 16) |
                   (uint32_t(bytes[p + 3]) << 24);
        };
        size_t length = read32(0);
        if (!length || length % 4 || length > bytes.size() - 4) {
            Invalid("invalid charsmap trie length");
        }
        for (size_t p = 4; p < length + 4; p += 4) {
            units.push_back(read32(p));
        }
        replacements.assign(bytes.begin() + length + 4, bytes.end());
        if (replacements.empty() || replacements.back() != 0) {
            Invalid("unterminated charsmap replacements");
        }
        Decode(replacements); // Includes NUL separators; reject invalid UTF-8 once at load.
        Validate();
    }
    void Validate() const {
        // Darts leaf units carry bit 31. Validate even leaves not reached by probes.
        for (auto u : units) {
            if (u & 0x80000000U) {
                size_t start = u & 0x7FFFFFFFU;
                if (start >= replacements.size() || (start && replacements[start - 1] != '\0')) {
                    Invalid("invalid charsmap replacement boundary");
                }
            }
        }
        // Validate the reachable automaton, not just ASCII probes: a bad deep
        // transition must also fail Load. A base addresses a full 256-byte block.
        std::vector<unsigned char> seen(units.size(), 0);
        std::vector<size_t> pending{OffsetOf(units[0])};
        while (!pending.empty()) {
            size_t base = pending.back();
            pending.pop_back();
            if ((base | size_t(255)) >= units.size()) {
                Invalid("charsmap trie index out of bounds");
            }
            if (seen[base]) {
                continue;
            }
            seen[base] = 1;
            for (size_t c = 1; c < 256; ++c) {
                size_t index = base ^ c;
                auto u = units[index];
                if ((u & 0x800000FFU) != c) {
                    continue;
                }
                size_t next = index ^ OffsetOf(u);
                if (next >= units.size()) {
                    Invalid("charsmap trie index out of bounds");
                }
                if (u & 256) {
                    if (!(units[next] & 0x80000000U)) {
                        Invalid("charsmap leaf is not a value");
                    }
                }
                pending.push_back(next);
            }
        }
    }
    std::optional<std::string_view> Transform(const std::string &s) const {
        auto unit = [&](size_t i) {
            if (i >= units.size()) {
                Invalid("charsmap trie index out of bounds");
            }
            return units[i];
        };
        size_t pos = OffsetOf(unit(0));
        for (unsigned char c : s) {
            if (c == 0) {
                break;
            }
            pos ^= c;
            auto u = unit(pos);
            if ((u & 0x800000FFU) != c) {
                break;
            }
            pos ^= OffsetOf(u);
            if (u & 256) {
                size_t start = unit(pos) & 0x7FFFFFFFU;
                auto end = replacements.find('\0', start);
                if (start >= replacements.size() || end == std::string::npos) {
                    Invalid("invalid charsmap replacement index");
                }
                // HF uses the first matching prefix, even for an entire grapheme.
                return std::string_view(replacements).substr(start, end - start);
            }
        }
        return std::nullopt;
    }
};

enum class NormalizerKind { None, Sequence, Precompiled, Strip, Replace, Lowercase };
struct Normalizer {
    NormalizerKind kind = NormalizerKind::None;
    std::vector<Normalizer> children;
    std::unique_ptr<CharsMap> charsmap;
    std::unique_ptr<duckdb_re2::RE2> regex;
    std::string pattern, replacement;
    bool left = true, right = true;
    explicit Normalizer(yyjson_val *v, PipelineBudget &budget, size_t depth = 1) {
        if (!v || yyjson_is_null(v)) {
            return;
        }
        budget.Check(depth);
        const auto type = RequireField(v, "type");
        if (type == "Sequence") {
            kind = NormalizerKind::Sequence;
            auto a = yyjson_obj_get(v, "normalizers");
            if (!yyjson_is_arr(a)) {
                Invalid("normalizers must be an array");
            }
            size_t i, count;
            yyjson_val *child;
            yyjson_arr_foreach(a, i, count, child) {
                children.emplace_back(child, budget, depth + 1);
            }
        } else if (type == "Precompiled") {
            kind = NormalizerKind::Precompiled;
            charsmap = std::make_unique<CharsMap>(RequireField(v, "precompiled_charsmap"));
        } else if (type == "Strip") {
            kind = NormalizerKind::Strip;
            left = Flag(v, "strip_left", true);
            right = Flag(v, "strip_right", true);
        } else if (type == "Replace") {
            kind = NormalizerKind::Replace;
            auto p = yyjson_obj_get(v, "pattern");
            auto r = yyjson_obj_get(p, "Regex");
            pattern = RequireString(r ? r : yyjson_obj_get(p, "String"));
            replacement = RequireField(v, "content");
            if (r) {
                // Only this audited HF/RE2 intersection is currently required by
                // shipped assets. In particular RE2 \w/\s and POSIX classes are
                // ASCII; accepting them would silently change HF Unicode results.
                if (pattern != " {2,}") {
                    Invalid("unsupported Replace regex: " + pattern);
                }
                regex = std::make_unique<duckdb_re2::RE2>(pattern);
                if (!regex->ok()) {
                    Invalid("unsupported Replace regex: " + pattern);
                }
            }
        } else if (type == "Lowercase") {
            kind = NormalizerKind::Lowercase;
        } else {
            Invalid("unsupported normalizer " + type);
        }
    }
    void Apply(Text &t, size_t limit) const {
        if (t.empty()) {
            return;
        }
        switch (kind) {
        case NormalizerKind::None:
            return;
        case NormalizerKind::Sequence: {
            for (auto &child : children) {
                child.Apply(t, limit);
            }
            break;
        }
        case NormalizerKind::Strip: {
            size_t b = 0, e = t.size();
            if (left) {
                while (b < e && IsWhitespace(t[b].cp)) {
                    ++b;
                }
            }
            if (right) {
                while (e > b && IsWhitespace(t[e - 1].cp)) {
                    --e;
                }
            }
            t = Slice(t, b, e);
            break;
        }
        case NormalizerKind::Lowercase: {
            Text out;
            out.reserve(t.size());
            for (auto c : t) {
                CheckGrowth(out.size(), c.cp == 0x130 ? 2 : 1, limit);
                if (c.cp == 0x130) { // Unicode full lowercase expands dotted capital I.
                    out.push_back({'i', c.offset});
                    out.push_back({0x307, c.offset});
                } else {
                    c.cp = utf8proc_tolower(c.cp);
                    out.push_back(c);
                }
            }
            t = std::move(out);
            break;
        }
        case NormalizerKind::Replace: {
            auto s = EncodeText(t, 0, t.size());
            std::vector<size_t> byte_to_char(s.size() + 1);
            size_t byte = 0;
            for (size_t i = 0; i < t.size(); ++i) {
                for (size_t j = 0; j < Utf8Len(t[i].cp); ++j) {
                    byte_to_char[byte++] = i;
                }
            }
            byte_to_char.back() = t.size();
            // Reject before materializing a maliciously large replacement.
            size_t replacement_runes = 0;
            for (unsigned char c : replacement) {
                if ((c & 0xC0) != 0x80) {
                    ++replacement_runes;
                }
            }
            auto repl = replacement_runes <= limit ? Decode(replacement) : Text{};
            Text out;
            size_t cursor = 0, search = 0;
            while (search <= s.size()) {
                size_t b, e;
                if (regex) {
                    duckdb_re2::StringPiece match;
                    if (!regex->Match(s, search, s.size(), duckdb_re2::RE2::UNANCHORED, &match, 1)) {
                        break;
                    }
                    b = size_t(match.data() - s.data());
                    e = b + match.size();
                } else {
                    b = s.find(pattern, search);
                    if (b == std::string::npos) {
                        break;
                    }
                    e = b + pattern.size();
                }
                const size_t cb = byte_to_char[b], ce = byte_to_char[e];
                CheckGrowth(out.size(), cb - cursor, limit);
                CheckGrowth(out.size() + cb - cursor, replacement_runes, limit);
                out.insert(out.end(), t.begin() + cursor, t.begin() + cb);
                // HF Replace aligns ALL replacement characters to the LAST removed
                // character, rather than the union of the removed character ranges.
                Offset align = ce ? t[ce - 1].offset : Offset{0, 0};
                for (auto r : repl) {
                    r.offset = align;
                    out.push_back(r);
                }
                cursor = ce;
                if (e > b) {
                    search = e;
                } else if (ce < t.size()) {
                    search = e + Utf8Len(t[ce].cp);
                } else {
                    break;
                }
            }
            CheckGrowth(out.size(), t.size() - cursor, limit);
            out.insert(out.end(), t.begin() + cursor, t.end());
            t = std::move(out);
            break;
        }
        case NormalizerKind::Precompiled: {
            struct Change {
                uint32_t cp;
                int delta;
            };
            std::vector<Change> changes;
            changes.reserve(t.size());
            auto replace = [&](size_t b, size_t e, std::string_view value) {
                size_t runes = 0;
                for (unsigned char c : value) {
                    if ((c & 0xC0) != 0x80) {
                        ++runes;
                    }
                }
                CheckGrowth(changes.size(), runes, limit);
                auto dest = Decode(std::string(value));
                const int diff = int(dest.size()) - int(e - b);
                for (auto c : dest) {
                    changes.push_back({c.cp, 0});
                }
                if (diff > 0) {
                    for (size_t i = changes.size() - diff; i < changes.size(); ++i) {
                        changes[i].delta = 1;
                    }
                } else if (diff < 0 && !changes.empty()) {
                    // A deletion changes the previous transformation, including when
                    // that transformation was an insertion. Preserve HF's behavior.
                    changes.back().delta += diff;
                }
            };
            auto process = [&](size_t b, size_t e) {
                auto grapheme = EncodeText(t, b, e);
                // HF v0.22.1 normalizers/precompiled.rs::normalize maps
                // graphemes >= 6 bytes per character, even if a longer rule exists.
                if (grapheme.size() < 6) {
                    auto mapped = charsmap->Transform(grapheme);
                    if (mapped) {
                        replace(b, e, *mapped);
                        return;
                    }
                }
                for (size_t i = b; i < e; ++i) {
                    auto mapped = charsmap->Transform(EncodeText(t, i, i + 1));
                    if (mapped) {
                        replace(i, i + 1, *mapped);
                    } else {
                        CheckGrowth(changes.size(), 1, limit);
                        changes.push_back({t[i].cp, 0});
                    }
                }
            };
            size_t begin = 0;
            utf8proc_int32_t state = 0;
            for (size_t i = 1; i < t.size(); ++i) {
                if (utf8proc_grapheme_break_stateful(t[i - 1].cp, t[i].cp, &state)) {
                    process(begin, i);
                    begin = i;
                }
            }
            process(begin, t.size());
            Text out;
            out.reserve(changes.size());
            size_t pos = 0;
            for (auto change : changes) {
                if (change.delta > 0) {
                    out.push_back({change.cp, pos ? t[pos - 1].offset : Offset{0, 0}});
                } else {
                    if (pos >= t.size()) {
                        Invalid("charsmap transformation exceeds input");
                    }
                    out.push_back({change.cp, t[pos].offset});
                    pos += 1 + size_t(-change.delta);
                }
            }
            t = std::move(out);
            break;
        }
        }
    }
};

enum class PreTokenizerKind { None, Sequence, Metaspace, WhitespaceSplit };
struct PreTokenizer {
    PreTokenizerKind kind = PreTokenizerKind::None;
    std::string scheme = "always";
    uint32_t replacement = 0x2581;
    bool split = true;
    std::vector<PreTokenizer> children;
    explicit PreTokenizer(yyjson_val *v, PipelineBudget &budget, size_t depth = 1) {
        if (!v || yyjson_is_null(v)) {
            return;
        }
        budget.Check(depth);
        const auto type = RequireField(v, "type");
        if (type == "Sequence") {
            kind = PreTokenizerKind::Sequence;
            auto a = yyjson_obj_get(v, "pretokenizers");
            if (!yyjson_is_arr(a)) {
                Invalid("pretokenizers must be an array");
            }
            size_t i, count;
            yyjson_val *child;
            yyjson_arr_foreach(a, i, count, child) {
                children.emplace_back(child, budget, depth + 1);
            }
        } else if (type == "Metaspace") {
            kind = PreTokenizerKind::Metaspace;
            auto r = Decode(RequireField(v, "replacement"));
            if (r.size() != 1) {
                Invalid("Metaspace replacement must be one character");
            }
            replacement = r[0].cp;
            auto p = yyjson_obj_get(v, "prepend_scheme");
            if (p) {
                scheme = RequireString(p);
            } else if (!Flag(v, "add_prefix_space", true)) {
                scheme = "never";
            }
            if (scheme != "always" && scheme != "first" && scheme != "never") {
                Invalid("invalid prepend_scheme");
            }
            split = Flag(v, "split", true);
        } else if (type == "WhitespaceSplit") {
            kind = PreTokenizerKind::WhitespaceSplit;
        } else {
            Invalid("unsupported pre_tokenizer " + type);
        }
    }
    void Apply(std::vector<Text> &parts) const {
        switch (kind) {
        case PreTokenizerKind::None:
            return;
        case PreTokenizerKind::Sequence:
            for (auto &child : children) {
                child.Apply(parts);
            }
            return;
        case PreTokenizerKind::WhitespaceSplit:
        case PreTokenizerKind::Metaspace:
            break;
        }
        std::vector<Text> out;
        for (auto &t : parts) {
            if (t.empty()) {
                continue;
            }
            if (kind == PreTokenizerKind::WhitespaceSplit) {
                size_t b = 0;
                for (size_t i = 0; i <= t.size(); ++i) {
                    if (i == t.size() || IsWhitespace(t[i].cp)) {
                        if (i > b) {
                            out.push_back(Slice(t, b, i));
                        }
                        b = i + 1;
                    }
                }
            } else {
                for (auto &c : t) {
                    if (c.cp == ' ') {
                        c.cp = replacement;
                    }
                }
                if (t.front().cp != replacement &&
                    (scheme == "always" || (scheme == "first" && t.front().offset.first == 0))) {
                    t.insert(t.begin(), {replacement, t.front().offset});
                }
                if (!split) {
                    out.push_back(std::move(t));
                    continue;
                }
                size_t b = 0;
                for (size_t i = 1; i < t.size(); ++i) {
                    if (t[i].cp == replacement) {
                        out.push_back(Slice(t, b, i));
                        b = i;
                    }
                }
                out.push_back(Slice(t, b, t.size()));
            }
        }
        parts = std::move(out);
    }
};

// Flattened byte trie. No per-token allocations or vocabulary scans on encode.
struct Trie {
    struct Node {
        uint32_t begin = 0, count = 0;
        int64_t id = -1;
    };
    struct Edge {
        unsigned char byte;
        uint32_t next;
    };
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    void Build(const std::vector<std::string> &vocab) {
        struct BuildNode {
            std::map<unsigned char, uint32_t> edges;
            int64_t id = -1;
        };
        std::vector<BuildNode> build(1);
        for (size_t id = 0; id < vocab.size(); ++id) {
            uint32_t n = 0;
            for (unsigned char c : vocab[id]) {
                auto it = build[n].edges.find(c);
                if (it == build[n].edges.end()) {
                    uint32_t next = uint32_t(build.size());
                    build[n].edges.emplace(c, next);
                    build.emplace_back();
                    n = next;
                } else {
                    n = it->second;
                }
            }
            build[n].id = int64_t(id);
        }
        nodes.reserve(build.size());
        edges.reserve(build.size());
        for (auto &n : build) {
            nodes.push_back({uint32_t(edges.size()), uint32_t(n.edges.size()), n.id});
            for (auto &e : n.edges) {
                edges.push_back({e.first, e.second});
            }
        }
    }
    int64_t Next(size_t node, unsigned char c) const {
        auto &n = nodes[node];
        auto b = edges.begin() + n.begin, e = b + n.count;
        auto it = std::lower_bound(b, e, c, [](const Edge &a, unsigned char b) { return a.byte < b; });
        return it != e && it->byte == c ? int64_t(it->next) : -1;
    }
    int64_t Find(std::string_view s) const {
        int64_t n = 0;
        for (unsigned char c : s) {
            n = Next(n, c);
            if (n < 0) {
                return -1;
            }
        }
        return nodes[n].id;
    }
};
struct Added {
    int64_t id;
    Text content;
    bool normalized, single_word, left, right;
};
struct TemplatePart {
    int sequence = -1;
    int64_t type = 0;
    std::vector<int64_t> ids;
};
void Push(TokenizedInput &out, int64_t id, Offset offset, int64_t type = 0) {
    out.ids.push_back(id);
    out.offsets.push_back(offset);
    out.type_ids.push_back(type);
}
} // namespace

struct UnigramTokenizer::Impl {
    PipelineBudget pipeline_budget;
    Normalizer normalizer;
    PreTokenizer pretokenizer;
    Trie trie;
    std::vector<double> scores;
    std::array<int64_t, 256> byte_ids;
    double unknown_score = 0;
    int64_t unknown = -1, padding = -1, end = -1;
    bool byte_fallback = false;
    std::vector<Added> added;
    std::array<std::unordered_map<uint32_t, std::vector<size_t>>, 2> added_by_first;
    int64_t max_id = -1;
    std::vector<TemplatePart> single_template, pair_template;

    explicit Impl(yyjson_val *root)
        : normalizer(yyjson_obj_get(root, "normalizer"), pipeline_budget),
          pretokenizer(yyjson_obj_get(root, "pre_tokenizer"), pipeline_budget) {
        auto model = yyjson_obj_get(root, "model");
        if (RequireField(model, "type") != "Unigram") {
            Invalid("model must be Unigram");
        }
        auto unk = yyjson_obj_get(model, "unk_id");
        if (unk && !yyjson_is_null(unk)) {
            unknown = CheckId(unk);
        }
        byte_fallback = Flag(model, "byte_fallback");
        auto vocab = yyjson_obj_get(model, "vocab");
        if (!yyjson_is_arr(vocab) || !yyjson_arr_size(vocab)) {
            Invalid("empty or invalid vocabulary");
        }
        if (yyjson_arr_size(vocab) > size_t(TOKEN_ID_LIMIT)) {
            Invalid("vocabulary exceeds token id limit");
        }
        std::vector<std::string> pieces;
        double min_score = std::numeric_limits<double>::infinity();
        size_t vocab_index, vocab_count;
        yyjson_val *item;
        yyjson_arr_foreach(vocab, vocab_index, vocab_count, item) {
            if (yyjson_arr_size(item) != 2) {
                Invalid("invalid vocabulary entry");
            }
            auto piece = RequireString(yyjson_arr_get(item, 0));
            if (piece.size() > MAX_PIECE_BYTES) {
                Invalid("vocabulary piece exceeds 1024 bytes");
            }
            pieces.push_back(std::move(piece));
            auto score = yyjson_arr_get(item, 1);
            if (!yyjson_is_num(score) || !std::isfinite(yyjson_get_num(score))) {
                Invalid("invalid vocabulary score");
            }
            scores.push_back(yyjson_get_num(score));
            min_score = std::min(min_score, scores.back());
        }
        if (unknown >= int64_t(pieces.size())) {
            Invalid("unk_id is outside vocabulary");
        }
        // HF v0.22.1 models/unigram/model.rs: SentencePiece K_UNK_PENALTY.
        unknown_score = min_score - 10.0;
        max_id = int64_t(pieces.size() - 1);
        trie.Build(pieces);
        padding = trie.Find("<pad>");
        if (padding < 0) {
            padding = trie.Find("[PAD]");
        }
        byte_ids.fill(-1);
        const char *hex = "0123456789ABCDEF";
        for (size_t i = 0; i < 256; ++i) {
            std::string p = "<0x00>";
            p[3] = hex[i >> 4];
            p[4] = hex[i & 15];
            byte_ids[i] = trie.Find(p);
        }
        auto tokens = yyjson_obj_get(root, "added_tokens");
        size_t token_index, token_count;
        yyjson_val *v;
        yyjson_arr_foreach(tokens, token_index, token_count, v) {
            auto content = RequireField(v, "content");
            if (content.size() > MAX_PIECE_BYTES) {
                Invalid("added token exceeds 1024 bytes");
            }
            Added a{CheckId(yyjson_obj_get(v, "id")), Decode(content),   Flag(v, "normalized", true),
                    Flag(v, "single_word"),           Flag(v, "lstrip"), Flag(v, "rstrip")};
            max_id = std::max(max_id, a.id);
            if (content == "<pad>" || content == "[PAD]") {
                padding = a.id;
            }
            if (a.normalized) {
                normalizer.Apply(a.content, NormalizationLimit(content.size()));
            }
            if (!a.content.empty()) {
                if (EncodeText(a.content, 0, a.content.size()).size() > MAX_PIECE_BYTES) {
                    Invalid("normalized added token exceeds 1024 bytes");
                }
                added_by_first[a.normalized][a.content[0].cp].push_back(added.size());
                added.push_back(std::move(a));
            }
        }
        auto pad = yyjson_obj_get(root, "padding");
        if (pad && !yyjson_is_null(pad)) {
            padding = CheckId(yyjson_obj_get(pad, "pad_id"));
            max_id = std::max(max_id, padding);
        }
        auto post = yyjson_obj_get(root, "post_processor");
        if (!post || yyjson_is_null(post)) {
            single_template = {{0, 0, {}}};
            pair_template = {{0, 0, {}}, {1, 1, {}}};
        } else {
            if (RequireField(post, "type") != "TemplateProcessing") {
                Invalid("unsupported post_processor " + RequireField(post, "type"));
            }
            auto specials = yyjson_obj_get(post, "special_tokens");
            if (!yyjson_is_obj(specials)) {
                Invalid("template special_tokens must be an object");
            }
            size_t special_index, special_count;
            yyjson_val *special_key, *special;
            yyjson_obj_foreach(specials, special_index, special_count, special_key, special) {
                auto ids = yyjson_obj_get(special, "ids");
                if (!yyjson_is_arr(ids) || !yyjson_arr_size(ids)) {
                    Invalid("invalid template special token ids");
                }
                size_t id_index, id_count;
                yyjson_val *id_value;
                yyjson_arr_foreach(ids, id_index, id_count, id_value) {
                    max_id = std::max(max_id, CheckId(id_value));
                }
            }
            auto parse = [&](const char *key, bool is_single, std::vector<TemplatePart> &dest) {
                auto a = yyjson_obj_get(post, key);
                if (!yyjson_is_arr(a)) {
                    Invalid("template must be a JSON array");
                }
                size_t i, count;
                yyjson_val *v;
                yyjson_arr_foreach(a, i, count, v) {
                    auto seq = yyjson_obj_get(v, "Sequence");
                    auto spec = yyjson_obj_get(v, "SpecialToken");
                    if (bool(seq) == bool(spec)) {
                        Invalid("template item must be Sequence or SpecialToken");
                    }
                    auto item = seq ? seq : spec;
                    TemplatePart p;
                    p.type = RequireNonNegInt(yyjson_obj_get(item, "type_id"));
                    auto id = RequireField(item, "id");
                    if (seq) {
                        if (id != "A" && id != "B") {
                            Invalid("unknown template sequence " + id);
                        }
                        p.sequence = id == "A" ? 0 : 1;
                        if (p.sequence == 1 && is_single) {
                            Invalid("B in single template");
                        }
                    } else {
                        auto ids = yyjson_obj_get(yyjson_obj_get(specials, id.c_str()), "ids");
                        if (!yyjson_is_arr(ids) || !yyjson_arr_size(ids)) {
                            Invalid("missing template special token " + id);
                        }
                        size_t j, ids_count;
                        yyjson_val *value;
                        yyjson_arr_foreach(ids, j, ids_count, value) {
                            auto id = CheckId(value);
                            max_id = std::max(max_id, id);
                            p.ids.push_back(id);
                        }
                    }
                    dest.push_back(std::move(p));
                }
            };
            parse("single", true, single_template);
            parse("pair", false, pair_template);
            if (!single_template.empty() && !single_template.back().ids.empty()) {
                end = single_template.back().ids.back();
            }
        }
    }

    void Segment(const Text &text, TokenizedInput &out) const {
        if (text.empty()) {
            return;
        }
        auto s = EncodeText(text, 0, text.size());
        std::vector<Offset> align;
        align.reserve(s.size());
        std::vector<size_t> boundaries;
        boundaries.reserve(text.size() + 1);
        size_t byte = 0;
        for (auto c : text) {
            boundaries.push_back(byte);
            const size_t len = Utf8Len(c.cp);
            byte += len;
            for (size_t i = 0; i < len; ++i) {
                align.push_back(c.offset);
            }
        }
        boundaries.push_back(s.size());
        struct Best {
            double score = 0;
            size_t start = SIZE_MAX;
            int64_t id = -1;
        };
        std::vector<Best> best(s.size() + 1);
        for (size_t i = 0; i < text.size(); ++i) {
            const auto b = boundaries[i], one = boundaries[i + 1];
            bool has_single = false;
            int64_t node = 0;
            auto update = [&](size_t e, int64_t id, double score) {
                const double candidate = best[b].score + score;
                if (best[e].start == SIZE_MAX || candidate > best[e].score) {
                    best[e] = {candidate, b, id};
                }
            };
            for (size_t e = b; e < s.size(); ++e) {
                node = trie.Next(node, static_cast<unsigned char>(s[e]));
                if (node < 0) {
                    break;
                }
                auto id = trie.nodes[node].id;
                if (id >= 0) {
                    update(e + 1, id, scores[id]);
                    if (e + 1 == one) {
                        has_single = true;
                    }
                }
            }
            if (!has_single) {
                // HF encode_optimized requires unk_id only if this candidate wins.
                if (best[one].start == SIZE_MAX || best[b].score + unknown_score > best[one].score) {
                    if (unknown < 0) {
                        Invalid("unknown character encountered without unk_id");
                    }
                    update(one, unknown, unknown_score);
                }
            }
        }
        struct Piece {
            size_t b, e;
            int64_t id;
        };
        std::vector<Piece> pieces;
        for (size_t e = s.size(); e;) {
            auto n = best[e];
            if (n.id == unknown && !pieces.empty() && pieces.back().id == unknown) {
                pieces.back().b = n.start;
            } else {
                pieces.push_back({n.start, e, n.id});
            }
            e = n.start;
        }
        for (auto it = pieces.rbegin(); it != pieces.rend(); ++it) {
            const auto offset = Offset{align[it->b].first, align[it->e - 1].second};
            int64_t id = it->id;
            if (id == unknown) {
                // HF Unigram::tokenize resolves the fused unknown string back through
                // the vocabulary before attempting byte fallback.
                id = trie.Find(std::string_view(s).substr(it->b, it->e - it->b));
                if (id < 0 && byte_fallback) {
                    bool all = true;
                    for (size_t j = it->b; j < it->e; ++j) {
                        all &= byte_ids[static_cast<unsigned char>(s[j])] >= 0;
                    }
                    if (all) {
                        // HF assigns each fallback byte the entire fused unknown span.
                        for (size_t j = it->b; j < it->e; ++j) {
                            Push(out, byte_ids[static_cast<unsigned char>(s[j])], offset);
                        }
                        continue;
                    }
                }
                if (id < 0) {
                    id = unknown;
                }
            }
            Push(out, id, offset);
        }
    }
    void Plain(Text t, TokenizedInput &out) const {
        std::vector<Text> parts;
        parts.push_back(std::move(t));
        pretokenizer.Apply(parts);
        for (auto &part : parts) {
            Segment(part, out);
        }
    }
    void Extract(Text t, bool already_normalized, TokenizedInput &out, size_t &remaining) const {
        auto remainder = [&](size_t b, size_t e) {
            if (b == e) {
                return;
            }
            auto part = Slice(t, b, e);
            if (already_normalized) {
                Plain(std::move(part), out);
            } else {
                // Raw added tokens split first; normalize the remaining spans before
                // matching the normalized added-token index. Share one call budget.
                normalizer.Apply(part, remaining);
                CheckGrowth(0, part.size(), remaining);
                remaining -= part.size();
                Extract(std::move(part), true, out, remaining);
            }
        };
        size_t consumed = 0;
        for (size_t pos = 0; pos < t.size();) {
            const Added *match = nullptr;
            const auto &index = added_by_first[already_normalized];
            auto candidates = index.find(t[pos].cp);
            if (candidates == index.end()) {
                ++pos;
                continue;
            }
            for (auto added_index : candidates->second) {
                const auto &a = added[added_index];
                if (a.content.size() > t.size() - pos) {
                    continue;
                }
                bool equal = true;
                for (size_t j = 1; j < a.content.size(); ++j) {
                    if (a.content[j].cp != t[pos + j].cp) {
                        equal = false;
                        break;
                    }
                }
                if (equal && (!match || a.content.size() > match->content.size())) {
                    match = &a;
                }
            }
            if (!match) {
                ++pos;
                continue;
            }
            size_t b = pos, e = pos + match->content.size();
            if (match->single_word && ((b && IsWordChar(t[b - 1].cp)) || (e < t.size() && IsWordChar(t[e].cp)))) {
                pos = e;
                continue;
            }
            if (match->left) {
                while (b > consumed && IsWhitespace(t[b - 1].cp)) {
                    --b;
                }
            }
            if (match->right) {
                while (e < t.size() && IsWhitespace(t[e].cp)) {
                    ++e;
                }
            }
            remainder(consumed, b);
            Push(out, match->id, {t[b].offset.first, t[e - 1].offset.second});
            consumed = pos = e;
        }
        remainder(consumed, t.size());
    }
    TokenizedInput Encode(const std::string &a, const std::string *b, size_t max_length) const {
        if (a.size() > MAX_INPUT_BYTES || (b && b->size() > MAX_INPUT_BYTES - a.size())) {
            Invalid("input byte limit exceeded");
        }
        size_t remaining = NormalizationLimit(a.size() + (b ? b->size() : 0));
        TokenizedInput first, second, result;
        Extract(Decode(a), false, first, remaining);
        if (b) {
            Extract(Decode(*b), false, second, remaining);
        }
        const auto &layout = b ? pair_template : single_template;
        size_t specials = 0;
        for (auto &p : layout) {
            specials += p.ids.size();
        }
        if (max_length && max_length < specials) {
            Invalid("max_length is smaller than the template special-token count");
        }
        if (max_length && first.ids.size() + second.ids.size() > max_length - specials) {
            size_t budget = max_length - specials, n1 = first.ids.size(), n2 = second.ids.size();
            if (!b) {
                n1 = budget;
            } else {
                bool swap = n1 > n2;
                if (swap) {
                    std::swap(n1, n2);
                }
                n2 = n1 > budget ? n1 : std::max(n1, budget - n1);
                if (n1 + n2 > budget) {
                    n1 = budget / 2;
                    n2 = n1 + budget % 2;
                }
                if (swap) {
                    std::swap(n1, n2);
                }
            }
            first.Truncate(n1);
            second.Truncate(n2);
            if (AnofoxTraceConfig::Get().ShouldLog(AnofoxLogLevel::Debug)) {
                AnofoxTrace(AnofoxLogLevel::Debug, "unigram_tokenizer: truncated input to " +
                                                       std::to_string(max_length) + " tokens (longest_first)");
            }
        }
        for (auto &p : layout) {
            if (p.sequence >= 0) {
                auto &seq = p.sequence == 0 ? first : second;
                for (size_t i = 0; i < seq.ids.size(); ++i) {
                    Push(result, seq.ids[i], seq.offsets[i], p.type);
                }
            } else {
                for (auto id : p.ids) {
                    Push(result, id, {0, 0}, p.type);
                }
            }
        }
        return result;
    }
};

UnigramTokenizer::UnigramTokenizer() = default;
UnigramTokenizer::~UnigramTokenizer() = default;
bool UnigramTokenizer::Load(const std::string &path) {
    try {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) {
            Invalid("cannot open " + path);
        }
        auto length = file.tellg();
        if (length < 0 || uint64_t(length) > MAX_ASSET_BYTES) {
            Invalid("asset byte limit exceeded");
        }
        file.seekg(0);
        std::string data(size_t(length), '\0');
        if (!file.read(data.data(), data.size())) {
            Invalid("cannot read " + path);
        }
        std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(data.data(), data.size(), 0),
                                                                    yyjson_doc_free);
        if (!doc) {
            Invalid("invalid tokenizer.json: " + path);
        }
        std::shared_ptr<const Impl> next = std::make_shared<Impl>(yyjson_doc_get_root(doc.get()));
        std::atomic_store(&impl_, next);
        AnofoxTrace(AnofoxLogLevel::Info,
                    "unigram_tokenizer: loaded " + std::to_string(next->scores.size()) + " pieces from " + path);
        return true;
    } catch (const std::exception &e) {
        std::atomic_store(&impl_, std::shared_ptr<const Impl>{});
        AnofoxTrace(AnofoxLogLevel::Error, e.what());
        return false;
    }
}
bool UnigramTokenizer::IsLoaded() const {
    return bool(std::atomic_load(&impl_));
}
TokenizedInput UnigramTokenizer::Encode(const std::string &text) const {
    return Encode(text, 0);
}
TokenizedInput UnigramTokenizer::Encode(const std::string &text, size_t max_length) const {
    auto snapshot = std::atomic_load(&impl_);
    if (!snapshot) {
        Invalid("tokenizer is not loaded");
    }
    return snapshot->Encode(text, nullptr, max_length);
}
TokenizedInput UnigramTokenizer::EncodePair(const std::string &a, const std::string &b, size_t max_length) const {
    auto snapshot = std::atomic_load(&impl_);
    if (!snapshot) {
        Invalid("tokenizer is not loaded");
    }
    return snapshot->Encode(a, &b, max_length);
}
int64_t UnigramTokenizer::SequenceEndTokenId() const {
    auto snapshot = std::atomic_load(&impl_);
    return snapshot ? snapshot->end : -1;
}
int64_t UnigramTokenizer::PaddingTokenId() const {
    auto snapshot = std::atomic_load(&impl_);
    return snapshot ? snapshot->padding : -1;
}
int64_t UnigramTokenizer::MaxTokenId() const {
    auto snapshot = std::atomic_load(&impl_);
    return snapshot ? snapshot->max_id : -1;
}
size_t UnigramTokenizer::VocabularySize() const {
    auto snapshot = std::atomic_load(&impl_);
    return snapshot ? snapshot->scores.size() : 0;
}
} // namespace anofox
} // namespace duckdb
