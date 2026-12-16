# Typed text comparison: overlap survey

Surveyed 2026-12-16 for #162. This is supporting research, not a released API.
The binding contract is [text-models-design.md](text-models-design.md#lane-b-task-13-typed-comparison-contract).

### Overlap survey and reuse boundary

Surveyed local DuckDB tags without changing the checkout:
`v2.0.1` = `8d78114e90a53823803660bf821f6073ac87da8c`,
`v1.5.6` = `069cc9f9b5be802405797faecc284961b07c70ef`.
The implementations and SQL tests live under
`duckdb/extension/core_functions/scalar/string/` and `duckdb/test/sql/function/string/`.
All seven requested names exist in **both** tags; all are case-sensitive and propagate NULL.

| Measure | Core return/signature in both versions | Reuse decision and caveat |
|---|---|---|
| `levenshtein(a,b)` | BIGINT distance | Call the host built-in; never port the dynamic program. Use for person-name detail and normalized edit similarity. Empty operands are supported by core. |
| `damerau_levenshtein(a,b)` | BIGINT distance | Call the host built-in for transposition-aware name detail. No second implementation. |
| `jaro_similarity(a,b[,score_cutoff])` | DOUBLE | Call core, cutoff 0, as name diagnostics. No locally copied Jaro library. |
| `jaro_winkler_similarity(a,b[,score_cutoff])` | DOUBLE | Call core, cutoff 0; fixed core prefix scale 0.1. Used in the rules below. |
| `jaccard(a,b)` | DOUBLE character-set overlap | Call core only for a labelled character-Jaccard diagnostic on short free text. It is **not** token-set or number-token Jaccard. Core rejects an empty operand; the wrapper's missing-value policy prevents that call. |
| `hamming(a,b)` | BIGINT | Call core only for nonempty identifiers of equal core length; otherwise leave this component NULL. Unequal length and empty strings raise in core. |
| `mismatches(a,b)` | BIGINT | Alias of `hamming`, not another metric or implementation; expose one `hamming` component only. |

In 2.0.1 these implementations use Unicode code points for non-ASCII strings; in 1.5.6
these paths operate on UTF-8 bytes. `GetStringCharacters` is not grapheme segmentation.
Normalize inputs explicitly, then preserve the host built-in's exact result. Use code-point
length in 2.0.1 and byte length in 1.5.6 when dividing edit distance by length. Record
`duckdb_version` in the rule metadata. Do not promise bitwise equality **between** versions.
Raw classic components must equal direct SQL on the same normalized operands on that version,
including constant/dictionary/flat vectors, non-ASCII and NULL cases.

Implementation route: bind catalog-resolved core scalar expressions once and execute them
vectorwise in the current query, using DuckDB's expression executor. The table wrapper can
project the same expressions through `bind_replace`. Do not issue SQL per row, open a second
connection, call private static symbols from those `.cpp` files, or link a second copy of
core functions into tabular. Catalog lookup must resolve the system built-in, not a
user-defined function shadowing its name. Sharing binding/execution wrappers is appropriate;
sharing copied algorithms is not. Red tests must prove this route on both DuckDB versions.

Also reuse core `nfc_normalize`, `lower`, trimming/regex primitives, `TRY_CAST`, strict date
parsing and array cosine where appropriate. For the production Granite cosine, share #165's
`CatalogueDotScore` accumulator so the reduction order is the same across text workflows;
its parity target is HF, not bitwise equality with a differently reduced SQL array dot.

**anofox-similarity public API.** Read on GitHub on 2026-12-16; the
[API index](https://github.com/DataZooDE/anofox-similarity/blob/main/docs/API_REFERENCE.md)
lists 93 public functions. Relevant overlap, not a proposal to duplicate them:

| Existing public functions | Boundary for tabular |
|---|---|
| `jaccard_similarity(ANY[],ANY[])`, `tversky_similarity(query,candidate[,alpha,beta])`, `containment`, `weighted_jaccard`, `weighted_containment`, `weighted_tversky` | General set/multiset comparison belongs there. Its Jaccard consumes lists, unlike DuckDB's string `jaccard`. Do not register another generic family in tabular. |
| `wl_kernel_similarity`, `wl_fingerprint`, BOM traversal and material-search functions | Graph/BOM matching is outside this comparator. |
| `parse_quantity`, `normalize_quantity`, `quantity_units`, `value_satisfies`, `compat_score`; `tree_coverage`, `tree_coverage_trace` | General units, tolerances, directional requirements and gap explanations stay there. NUMBER tokens below are a limited existing material-text normalizer, not a competing quantity engine. |
| `classify_to_catalogue`, `maxsim`, `bhattacharyya`, `calibrated_cosine`, `cosine_floor`; review-queue functions | Existing classification/calibration/review workflows. Supply Granite vectors or component scores rather than reimplement these APIs. |
| `eval_ranking`, `eval_calibration`, `threshold_at_precision`, `bootstrap_ci`, `fit_coverage_weights` | Reuse for supported evaluation/calibration tasks and point users to their documented input schemas. `fit_coverage_weights` fits coverage-kernel parameters, not arbitrary field weights; do not misrepresent it as a general entity classifier. |
| `weighted_minhash`, `minhash_similarity`, `lsh_bands`, `minhash_index`, `minhash_bands`, `find_covering_entities_lsh`, `connected_components`, `cluster_matches` | Candidate generation and clustering remain separate. The proposed record function accepts pairs, never creates a Cartesian product or a new clustering API. |
| `embed_text`, `compute_textual_embeddings`, `embedding_backend`, vector-fusion functions | The published textual embedder is documented as a placeholder. Use tabular's actual Granite vectors; do not compare the placeholder's coordinates with Granite. |

Sources: [set scalars](https://github.com/DataZooDE/anofox-similarity/blob/main/docs/api/01-similarity-scalars.md),
[evaluation and tuning](https://github.com/DataZooDE/anofox-similarity/blob/main/docs/api/15-evaluation.md),
[embeddings](https://github.com/DataZooDE/anofox-similarity/blob/main/docs/api/04-embeddings.md).
The core tabular comparator must work without installing similarity. Optional downstream
calibration can require it explicitly. Its list Tversky defaults to alpha=beta=1; two empty
sets score 0, duplicates collapse and NULL elements are ignored. These are not interchangeable
with directional NUMBER defaults by merely changing a function name.

**Existing tabular parsing.** Reuse the registered scalar expressions or their shared parser
helpers, never their patterns copied into a separate matching implementation:

| Data | Existing implementation | Reuse / limit |
|---|---|---|
| Email | `email_is_valid(value,'regex')`, `src/anofox_email*` | Explicit regex mode, no DNS/SMTP. No provider-specific dot/plus folding. |
| Phone | `phonenumber_parse`, `phonenumber_format`, `phonenumber_match`, `src/include/anofox_phonenumber.hpp` | Reuse metadata and regional parsing, including extension and reason. Do not use fuzzy digit matching as identity. |
| VAT | `vat_normalize`, `vat_is_valid_syntax`, `src/anofox_vat*` | Country-aware normalization and syntax only; no VIES/network lookup. Syntax does not establish a registered business. |
| IBAN | `pii_is_valid_iban`, `IBANRecognizer::IsValidIban` in `src/include/anofox_pii.hpp` | Present: registered country, length and MOD-97. Reuse accepted formatting normalization; no new checksum code. |
| Address | `postal_parse_address`, `postal_expand_address` | Reuse libpostal components; parsing is not address verification. Availability and the existing explicit data-download policy apply. |
| Number/date | DuckDB strict `TRY_CAST` and date functions; lexical evidence in `src/anofox_profile.cpp` | Profile has numeric/date patterns but deliberately does not settle those semantic types. Do not invent a permissive locale parser. |
| Money | `money`, `money_amount`, `money_currency`, `is_valid_currency` | MONEY is a struct with DECIMAL(18,3) amount and currency. There is no general `money_parse(text)` API: validate a narrow text envelope then use existing constructors/parsers. Do not silently round text into equality. |
| Semantic profiling | `profile_semantic_types`, `SemanticColumnSQL` in `src/anofox_profile.cpp` | Reuse deterministic distinct sampling, validators, country setting, decide dependency/privacy checks. Its default `use_decide=true` differs from this proposal's false. Call only for unresolved columns, explicitly opted in. |

**#165 NUMBER and Tversky.** Inspected Lane F at `7af1f70`; repository-relative files are
`src/anofox_text_numbers.cpp`, `src/include/anofox_text_numbers.hpp`,
`src/include/anofox_text_catalogue_score.hpp`, `src/include/anofox_text_catalogue_blocks.hpp`,
and `tools/export_text/granite/scoring_rules.py`. Share `text_numbers::Tokens`, `Tversky`
and `Jaccard` by moving/reusing their module, not by cloning it into match. The existing
rules normalize decimal comma/dot, DN/NPS nominal designations, PN/pressure, supported
length/power/voltage units, ordered dimension tuples, standards, poles and certain codes.
Duplicates collapse; unsupported quantities are not inferred. NPS/DN is a nominal lookup,
not physical inch-to-mm conversion. This is not a general NUMBER-column parser.

`Tversky(Q,D)=|Q∩D|/(|Q|+0.25|D\Q|)`, empty Q → 0. Numeric `Jaccard` uses token sets,
empty union → 0. DuckDB string `jaccard` cannot substitute for either. #165 currently ranks
with **cosine + 0.75*Tversky(request,catalogue)**, possibly above 1; it is directional and
uses all catalogue keys, not a BGE top-50 rerank. Reuse its primitive implementations, not
its ranking formula as an identity score. For symmetric material field comparison below,
use the shared Jaccard; retain Tversky for mapping. Generic public set functions remain
owned by similarity. Cross-check NUMBER helpers against similarity on pre-tokenized,
nonempty sets with alpha=1,beta=.25, while retaining the documented empty-set rules.

Lane F also has development-only Python legal-name normalization in `scoring_rules.py`.
Reuse its legal-form expansion vocabulary as a reviewed source for a single shared rule
resource; do not automatically adopt its removal of generic business words or its study
score/threshold. There is no equivalent production company/person-name classifier in the
surveyed tabular source. Any new lexical rules below are explicitly new, finite rules,
not claimed existing validators.

