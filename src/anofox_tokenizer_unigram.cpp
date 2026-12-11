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

[[noreturn]] void Invalid(const std::string &message) {
    throw std::invalid_argument("unigram_tokenizer: " + message);
}
std::string String(yyjson_val *v) {
    if (!yyjson_is_str(v)) {
        Invalid("expected a JSON string");
    }
    return {yyjson_get_str(v), yyjson_get_len(v)};
}
std::string Field(yyjson_val *v, const char *key) {
    return String(yyjson_obj_get(v, key));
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
int64_t Integer(yyjson_val *v) {
    if (!yyjson_is_int(v) || yyjson_get_sint(v) < 0) {
        Invalid("expected nonnegative integer");
    }
    return yyjson_get_sint(v);
}
bool Space(uint32_t c) {
    return (c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) ||
           c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}
bool Word(uint32_t cp) {
    const auto cat = utf8proc_category(static_cast<utf8proc_int32_t>(cp));
    return (cat >= UTF8PROC_CATEGORY_LU && cat <= UTF8PROC_CATEGORY_NO) || cat == UTF8PROC_CATEGORY_PC ||
           cp == 0x200C || cp == 0x200D;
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

struct Normalizer {
    std::string kind;
    std::vector<Normalizer> children;
    std::unique_ptr<CharsMap> charsmap;
    std::unique_ptr<duckdb_re2::RE2> regex;
    std::string pattern, replacement;
    bool left = true, right = true;
    explicit Normalizer(yyjson_val *v) {
        if (!v || yyjson_is_null(v)) {
            return;
        }
        kind = Field(v, "type");
        if (kind == "Sequence") {
            auto a = yyjson_obj_get(v, "normalizers");
            if (!yyjson_is_arr(a)) {
                Invalid("normalizers must be an array");
            }
            for (size_t i = 0; i < yyjson_arr_size(a); ++i) {
                children.emplace_back(yyjson_arr_get(a, i));
            }
        } else if (kind == "Precompiled") {
            charsmap = std::make_unique<CharsMap>(Field(v, "precompiled_charsmap"));
        } else if (kind == "Strip") {
            left = Flag(v, "strip_left", true);
            right = Flag(v, "strip_right", true);
        } else if (kind == "Replace") {
            auto p = yyjson_obj_get(v, "pattern");
            auto r = yyjson_obj_get(p, "Regex");
            pattern = String(r ? r : yyjson_obj_get(p, "String"));
            replacement = Field(v, "content");
            if (r) {
                regex = std::make_unique<duckdb_re2::RE2>(pattern);
                if (!regex->ok()) {
                    Invalid("unsupported Replace regex: " + pattern);
                }
            }
        } else if (kind != "Lowercase") {
            Invalid("unsupported normalizer " + kind);
        }
    }
    void Apply(Text &t) const {
        if (t.empty()) {
            return;
        }
        if (kind == "Sequence") {
            for (auto &child : children) {
                child.Apply(t);
            }
        } else if (kind == "Strip") {
            size_t b = 0, e = t.size();
            if (left) {
                while (b < e && Space(t[b].cp)) {
                    ++b;
                }
            }
            if (right) {
                while (e > b && Space(t[e - 1].cp)) {
                    --e;
                }
            }
            t = Slice(t, b, e);
        } else if (kind == "Lowercase") {
            Text out;
            out.reserve(t.size());
            for (auto c : t) {
                if (c.cp == 0x130) { // Unicode full lowercase expands dotted capital I.
                    out.push_back({'i', c.offset});
                    out.push_back({0x307, c.offset});
                } else {
                    c.cp = utf8proc_tolower(c.cp);
                    out.push_back(c);
                }
            }
            t = std::move(out);
        } else if (kind == "Replace") {
            auto s = EncodeText(t, 0, t.size());
            std::vector<size_t> byte_to_char(s.size() + 1);
            size_t byte = 0;
            for (size_t i = 0; i < t.size(); ++i) {
                std::string c;
                AppendUTF8(c, t[i].cp);
                for (size_t j = 0; j < c.size(); ++j) {
                    byte_to_char[byte++] = i;
                }
            }
            byte_to_char.back() = t.size();
            auto repl = Decode(replacement);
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
                    std::string c;
                    AppendUTF8(c, t[ce].cp);
                    search = e + c.size();
                } else {
                    break;
                }
            }
            out.insert(out.end(), t.begin() + cursor, t.end());
            t = std::move(out);
        } else if (kind == "Precompiled") {
            struct Change {
                uint32_t cp;
                int delta;
            };
            std::vector<Change> changes;
            changes.reserve(t.size());
            auto replace = [&](size_t b, size_t e, std::string_view value) {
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
        }
    }
};

struct PreTokenizer {
    std::string kind, scheme = "always";
    uint32_t replacement = 0x2581;
    bool split = true;
    std::vector<PreTokenizer> children;
    explicit PreTokenizer(yyjson_val *v) {
        if (!v || yyjson_is_null(v)) {
            return;
        }
        kind = Field(v, "type");
        if (kind == "Sequence") {
            auto a = yyjson_obj_get(v, "pretokenizers");
            if (!yyjson_is_arr(a)) {
                Invalid("pretokenizers must be an array");
            }
            for (size_t i = 0; i < yyjson_arr_size(a); ++i) {
                children.emplace_back(yyjson_arr_get(a, i));
            }
        } else if (kind == "Metaspace") {
            auto r = Decode(Field(v, "replacement"));
            if (r.size() != 1) {
                Invalid("Metaspace replacement must be one character");
            }
            replacement = r[0].cp;
            auto p = yyjson_obj_get(v, "prepend_scheme");
            if (p) {
                scheme = String(p);
            } else if (!Flag(v, "add_prefix_space", true)) {
                scheme = "never";
            }
            if (scheme != "always" && scheme != "first" && scheme != "never") {
                Invalid("invalid prepend_scheme");
            }
            split = Flag(v, "split", true);
        } else if (kind != "WhitespaceSplit") {
            Invalid("unsupported pre_tokenizer " + kind);
        }
    }
    void Apply(std::vector<Text> &parts) const {
        if (kind == "Sequence") {
            for (auto &child : children) {
                child.Apply(parts);
            }
            return;
        }
        if (kind.empty()) {
            return;
        }
        std::vector<Text> out;
        for (auto &t : parts) {
            if (t.empty()) {
                continue;
            }
            if (kind == "WhitespaceSplit") {
                size_t b = 0;
                for (size_t i = 0; i <= t.size(); ++i) {
                    if (i == t.size() || Space(t[i].cp)) {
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
    Normalizer normalizer;
    PreTokenizer pretokenizer;
    Trie trie;
    std::vector<double> scores;
    std::array<int64_t, 256> byte_ids;
    double unknown_score = 0;
    int64_t unknown = -1, padding = -1, end = -1;
    bool byte_fallback = false;
    std::vector<Added> added;
    std::vector<TemplatePart> single_template, pair_template;

    explicit Impl(yyjson_val *root)
        : normalizer(yyjson_obj_get(root, "normalizer")), pretokenizer(yyjson_obj_get(root, "pre_tokenizer")) {
        auto model = yyjson_obj_get(root, "model");
        if (Field(model, "type") != "Unigram") {
            Invalid("model must be Unigram");
        }
        auto unk = yyjson_obj_get(model, "unk_id");
        if (unk && !yyjson_is_null(unk)) {
            unknown = Integer(unk);
        }
        byte_fallback = Flag(model, "byte_fallback");
        auto vocab = yyjson_obj_get(model, "vocab");
        if (!yyjson_is_arr(vocab) || !yyjson_arr_size(vocab)) {
            Invalid("empty or invalid vocabulary");
        }
        std::vector<std::string> pieces;
        double min_score = std::numeric_limits<double>::infinity();
        size_t vocab_index, vocab_count;
        yyjson_val *item;
        yyjson_arr_foreach(vocab, vocab_index, vocab_count, item) {
            if (yyjson_arr_size(item) != 2) {
                Invalid("invalid vocabulary entry");
            }
            pieces.push_back(String(yyjson_arr_get(item, 0)));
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
        unknown_score = min_score - 10.0;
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
        for (size_t i = 0; i < yyjson_arr_size(tokens); ++i) {
            auto v = yyjson_arr_get(tokens, i);
            auto content = Field(v, "content");
            Added a{Integer(yyjson_obj_get(v, "id")), Decode(content),   Flag(v, "normalized", true),
                    Flag(v, "single_word"),           Flag(v, "lstrip"), Flag(v, "rstrip")};
            if (content == "<pad>" || content == "[PAD]") {
                padding = a.id;
            }
            if (a.normalized) {
                normalizer.Apply(a.content);
            }
            if (!a.content.empty()) {
                added.push_back(std::move(a));
            }
        }
        auto pad = yyjson_obj_get(root, "padding");
        if (pad && !yyjson_is_null(pad)) {
            padding = Integer(yyjson_obj_get(pad, "pad_id"));
        }
        auto post = yyjson_obj_get(root, "post_processor");
        if (!post || yyjson_is_null(post)) {
            single_template = {{0, 0, {}}};
            pair_template = {{0, 0, {}}, {1, 1, {}}};
        } else {
            if (Field(post, "type") != "TemplateProcessing") {
                Invalid("unsupported post_processor " + Field(post, "type"));
            }
            auto specials = yyjson_obj_get(post, "special_tokens");
            auto parse = [&](const char *key, std::vector<TemplatePart> &dest) {
                auto a = yyjson_obj_get(post, key);
                if (!yyjson_is_arr(a)) {
                    Invalid("template must be a JSON array");
                }
                for (size_t i = 0; i < yyjson_arr_size(a); ++i) {
                    auto v = yyjson_arr_get(a, i);
                    auto seq = yyjson_obj_get(v, "Sequence");
                    auto spec = yyjson_obj_get(v, "SpecialToken");
                    auto item = seq ? seq : spec;
                    TemplatePart p;
                    p.type = Integer(yyjson_obj_get(item, "type_id"));
                    auto id = Field(item, "id");
                    if (seq) {
                        if (id != "A" && id != "B") {
                            Invalid("unknown template sequence " + id);
                        }
                        p.sequence = id == "A" ? 0 : 1;
                        if (p.sequence == 1 && std::string(key) == "single") {
                            Invalid("B in single template");
                        }
                    } else {
                        auto ids = yyjson_obj_get(yyjson_obj_get(specials, id.c_str()), "ids");
                        if (!yyjson_is_arr(ids) || !yyjson_arr_size(ids)) {
                            Invalid("missing template special token " + id);
                        }
                        for (size_t j = 0; j < yyjson_arr_size(ids); ++j) {
                            p.ids.push_back(Integer(yyjson_arr_get(ids, j)));
                        }
                    }
                    dest.push_back(std::move(p));
                }
            };
            parse("single", single_template);
            parse("pair", pair_template);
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
            const size_t len = c.cp < 0x80 ? 1 : c.cp < 0x800 ? 2 : c.cp < 0x10000 ? 3 : 4;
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
                if (unknown < 0) {
                    Invalid("unknown character encountered without unk_id");
                }
                update(one, unknown, unknown_score);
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
    void Extract(Text t, bool normalized, TokenizedInput &out) const {
        auto remainder = [&](size_t b, size_t e) {
            if (b == e) {
                return;
            }
            auto part = Slice(t, b, e);
            if (normalized) {
                Plain(std::move(part), out);
            } else {
                normalizer.Apply(part);
                Extract(std::move(part), true, out);
            }
        };
        size_t consumed = 0;
        for (size_t pos = 0; pos < t.size();) {
            const Added *match = nullptr;
            for (auto &a : added) {
                if (a.normalized != normalized || a.content[0].cp != t[pos].cp || pos + a.content.size() > t.size()) {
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
            if (match->single_word && ((b && Word(t[b - 1].cp)) || (e < t.size() && Word(t[e].cp)))) {
                pos = e;
                continue;
            }
            if (match->left) {
                while (b > consumed && Space(t[b - 1].cp)) {
                    --b;
                }
            }
            if (match->right) {
                while (e < t.size() && Space(t[e].cp)) {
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
        TokenizedInput first, second, result;
        Extract(Decode(a), false, first);
        if (b) {
            Extract(Decode(*b), false, second);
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
            first.ids.resize(n1);
            second.ids.resize(n2);
            AnofoxTrace(AnofoxLogLevel::Debug, "unigram_tokenizer: truncated input to " + std::to_string(max_length) +
                                                   " tokens (longest_first)");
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
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            Invalid("cannot open " + path);
        }
        std::string data((std::istreambuf_iterator<char>(file)), {});
        std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(data.data(), data.size(), 0),
                                                                    yyjson_doc_free);
        if (!doc) {
            Invalid("invalid tokenizer.json: " + path);
        }
        auto next = std::make_unique<Impl>(yyjson_doc_get_root(doc.get()));
        impl_ = std::move(next);
        AnofoxTrace(AnofoxLogLevel::Info,
                    "unigram_tokenizer: loaded " + std::to_string(impl_->scores.size()) + " pieces from " + path);
        return true;
    } catch (const std::exception &e) {
        impl_.reset();
        AnofoxTrace(AnofoxLogLevel::Error, e.what());
        return false;
    }
}
bool UnigramTokenizer::IsLoaded() const {
    return bool(impl_);
}
TokenizedInput UnigramTokenizer::Encode(const std::string &text) const {
    return Encode(text, 0);
}
TokenizedInput UnigramTokenizer::Encode(const std::string &text, size_t max_length) const {
    if (!impl_) {
        Invalid("tokenizer is not loaded");
    }
    return impl_->Encode(text, nullptr, max_length);
}
TokenizedInput UnigramTokenizer::EncodePair(const std::string &a, const std::string &b, size_t max_length) const {
    if (!impl_) {
        Invalid("tokenizer is not loaded");
    }
    return impl_->Encode(a, &b, max_length);
}
int64_t UnigramTokenizer::SequenceEndTokenId() const {
    return impl_ ? impl_->end : -1;
}
int64_t UnigramTokenizer::PaddingTokenId() const {
    return impl_ ? impl_->padding : -1;
}
} // namespace anofox
} // namespace duckdb
