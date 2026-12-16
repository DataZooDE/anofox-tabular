# Text models in anofox-tabular: design

Status: Lane B comparison contract revised 2026-12-16 (task 20, final owner policy and freeze proposal; development only).
The typed Granite comparison proposal below supersedes the BGE design; the owner has fixed the STRUCT, auto default and scalar+records scope;
new release floors are not frozen. Other task sections retain their own lifecycle.

## Goal

Data cleansing and imputation on text columns inside DuckDB, using local models on the ggml engine that
already runs NER. By default nothing leaves the machine except the one-time model download, from DataZoo's pinned
Hugging Face mirror. The only exception is `profile_semantic_types` with `allow_remote := true`. English and German are
first-class, and so is matching across the two languages.

## Scope, non-goals and overlap

| Need | Where |
|---|---|
| Embeddings, match scores, dedupe, mapping onto a catalogue, span extraction | **tabular** (this design). The owner chose self-contained workflows |
| Zero-shot labels and NLI | **anofox_decide**. `profile_semantic_types` calls it |
| MinHash/LSH, WL kernels, score calibration | **anofox_similarity**. Project calibrated record comparisons to the edge schema accepted by `cluster_matches` |
| similarity's `embed_text` (a hash placeholder) and `cluster_matches` | **Overlap noted.** Similarity's `embed_text` cannot be compared with `text_embed`, and the docs say so. An issue in anofox-similarity proposes that its `embed_text` delegate to tabular's embedder |
| Parsing addresses | **libpostal** (`postal_parse_address`). `text_extract` finds addresses inside free text |
| Parsing quantities and units | **anofox_similarity** `parse_quantity`. `text_extract` finds the spans |
| Text generation | **Deferred** |

## Conventions (all new functions)

**Names**
- Each function has a canonical `anofox_tab_text_*` name and an alias.
- The canonical name of `profile_semantic_types` is `anofox_tab_profile_semantic_types`.
- Registration goes through `src/include/anofox_function_alias.hpp` and `duckdb-compat`.
  Scalar option binding must use the existing `text_embed` compatibility pattern, including
  parsed-alias recovery on 1.5.6; parameter-name metadata alone is insufficient.

**Errors**
- Messages start with the alias: `text_embed: ...`.
- A bad argument raises a `BinderException`.
- A missing or corrupt model raises an `InvalidInputException`.

**Model resolution**
- A model is fixed at bind time: an explicit argument, else the setting.
- Model arguments must be constant. A non-constant one is an error at bind time.
- The model name, mirror revision and dimension are stored in the bind data, so one query never mixes models.

**Transactions**
- Table functions run their SQL inside the caller's transaction through `bind_replace`, as `semantic_check` does. TEMP
  tables and uncommitted rows therefore work.
- The table in `00-conventions.md` gets a row for each function.

**Output column names**
- `text_map_to_catalogue` copies every input column. Its own output columns start with `match_` so that they cannot
  collide with input columns.

**Determinism**
- Exact floating-point scores may vary slightly with batch size or backend. Typed match
  uses the proposed Granite/component parity gate below. The historical BGE v2 near-tie
  gate is retired and its results remain immutable.
- Every tie is broken by the documented key.

**Long inputs**
- `text_embed` uses its selected model window. Typed match embeds operands independently
  and exposes truncation flags; no cross-encoder pair budget remains. See task 13 below
  for input byte limits, classic-measure limits and `truncate=false` behavior.
- `text_extract` uses overlapping windows, as NER does, and its spans keep the original UTF-8 byte offsets.

## Scalar functions

### `text_embed(text VARCHAR [, kind := 'passage'|'query', model := VARCHAR, truncate := true]) → FLOAT[n]`

- The vector is L2-normalized, and `n` is fixed by the model, resolved at bind time.
- A NULL input gives NULL. An empty string gives the model's vector for empty input.
- `kind` adds the model's prefix where the model needs one (e5); it is ignored otherwise.
- Guidance:
  - Use the same `kind` on both sides for symmetric tasks such as dedupe.
  - Use `query` for the messy side and `passage` for a catalogue.
  - The table functions below set `kind` themselves.

### `text_match_score(a VARCHAR, b VARCHAR [, kind := 'auto', region := NULL, truncate := true]) → STRUCT`

Proposed replacement of the unreleased BGE DOUBLE API: typed Granite/classic comparison,
returning score, components and evidence. See **Lane B task 13** below for the exact STRUCT,
NULL/errors, rule table, companion record function and the binding STRUCT return decision.
This API is a design proposal, not current implemented behavior.

### `text_extract(text VARCHAR, labels VARCHAR[] [, threshold := 0.5, model := VARCHAR]) → LIST(STRUCT(type, text, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE))`

- Same struct as `pii_detect`, with byte offsets and an exclusive end.
- `type` is the label exactly as given.
- Spans are sorted by `start_pos`.
- Spans of different labels may overlap. For one label, the highest-confidence span among overlapping ones wins.
- Labels:
  - NULL text or NULL labels give NULL.
  - An empty `labels` list, or one with NULL or empty entries, is an error.
  - Duplicate labels are removed, keeping the first.
- Label sets are limited by the model's label budget; going over it is an error that gives the limit.

## Table functions

### Dedupe orchestration (deferred contract)

The earlier cross-encoder `rerank`/`match_model` proposal is withdrawn. Candidate generation
can use the shared Granite embeddings; typed scoring uses `text_match_records` on supplied
pairs, and calibrated edges can go to anofox-similarity's `cluster_matches`. Task 13 does
not implement a second clustering API or decide its thresholds. A future dedupe convenience
function must compose these pieces and receive its own reviewed contract and gate.

### `text_map_to_catalogue(table VARCHAR, text_column VARCHAR, catalogue VARCHAR, catalogue_id_column VARCHAR, catalogue_text_column VARCHAR [, min_score := NULL, numbers := true, embed_model := NULL])`

Lane F (#165) owns this API. At surveyed revision `7af1f70`, it scans distinct catalogue
keys using the shared embedder (default Granite), with optional normalized-number Tversky:
`cosine + 0.75*Tversky(request,catalogue)`. It has no BGE reranking step or match-model
setting, and the public parameters do not expose `top_k` or `rerank`. The score can exceed 1;
it is not the typed field-identity score proposed below. Keep its own acceptance gate.

The result preserves every input column and adds `match_` columns for the best key/text,
score/method and runner-up. The key retains its type. Missing text/empty catalogue and
`min_score` handling follow #165's API contract. Share its NUMBER normalization, set
operations and stable dot-product helper with typed matching; do not copy them.

### `profile_semantic_types(table VARCHAR [, columns := VARCHAR[], labels := VARCHAR[], sample_size := 200, use_decide := true, allow_remote := false, model := VARCHAR])`

**Output:** `column_name, semantic_type, confidence, share, sampled_count, method, evidence`.

**Sampling**
- Per column, up to `sample_size` **distinct** non-NULL values, chosen deterministically (ordered by `hash(value)`).
- `share` is the share of distinct sampled values, not of rows.

**Stage 1: semantic validators**
- In fixed precedence: IBAN, VAT, email, uuid, url, phone. Phone uses `anofox_tab_phonenumber_default_region`, which the
  docs point out differs from `profile_table`'s fixed 'US'.
- Phone validation excludes `iso_date` values and postal-like 4–5 digit `numeric_string` values from both its numerator and denominator (share 0 when none remain), preserving their evidence and allowing columns with only these values to reach decide or `none`.
- A validator wins when ≥ 80% of the sample matches, the same threshold as `profile_table`.
  - Then `method = 'validator'` and `confidence = share`.
  - When several validators pass, the first in precedence wins.

**Stage 2: lexical patterns are evidence, not types**
- `numeric_string` and `iso_date` are recorded in `evidence` and do **not** settle the type. A column of '10115' or
  '80331' still goes to decide, where it can become postal_code.

**Stage 3: decide**
- Remaining VARCHAR columns go to decide, when `use_decide` is true:
  `decide_choice_distribution(value, 'What kind of data value is this?', labels, model)`.
- Per value, the argmax label wins; ties go to the label that comes first.
- Refusals (NULL) are left out of the denominator.
- The column type is the majority label: `share` is its share among answered values, and `confidence` is the mean
  probability of the winning label.
- If every value is refused, the result is `method = 'none'` with `semantic_type` NULL.
- Runtime errors propagate.

**Default labels:** person_name, company_name, street_address, postal_code, city, country, product_description,
material_number, free_text_note, other.

**Columns that never reach decide:**
- All-NULL or empty columns, and non-VARCHAR columns that no validator matches.
- With `use_decide := false`, every column that stage 1 did not settle.
- Result: `method = 'none'`, `semantic_type` NULL, `share = 0`, `confidence` NULL, `sampled_count` as sampled.

**decide availability (checked at bind time)**
- If any VARCHAR column could reach decide and `use_decide` is true, anofox_decide must be loaded. Otherwise the error is
  the same one `semantic_check` raises:
  `profile_semantic_types needs the anofox_decide extension: INSTALL anofox_decide FROM community; LOAD anofox_decide;`
  (Pass `use_decide := false` to type with tabular's validators only.)

**Privacy (decided: local by default)**
- At bind time the decide model is resolved and checked against decide's catalog. Hosted or remote providers are
  rejected with:
  `profile_semantic_types: model 'x' runs remotely; pass allow_remote := true to send sampled values to it`.
- Binding does not load model weights.

**`evidence`:** `STRUCT(examples VARCHAR[], patterns VARCHAR[], validator_shares MAP(VARCHAR, DOUBLE))`. `examples`
holds up to 3 values.

### `text_download_model(model VARCHAR)` and `text_model_status()`

- `text_download_model` downloads and verifies one model and returns `model, task, path, size_mb, status`. It works with
  `anofox_tab_text_auto_download = false`; that is its purpose.
- `text_model_status()` returns one row per model, **including the NER models** (task `'ner'`):
  `model, task, status, path, size_mb, languages, backend, active`.
  - `status` is one of `ready`, `not_downloaded` or `not_available`.
  - `not_available` covers platforms without ggml support. Text functions fail there with a message that names the
    platform.

## Settings (decided: unify now, deprecate NER's)

| Setting | Default | Meaning |
|---|---|---|
| `anofox_tab_text_embed_model` | `granite-embedding-278m-multilingual` | Shared model for embeddings, typed comparison, blocking and mapping |
| `anofox_tab_text_extract_model` | chosen span model | Model for `text_extract` |
| `anofox_tab_text_ner_model` | as today | Replaces `anofox_ner_model` |
| `anofox_tab_text_model_base_url` | pinned mirror commit per model family | Download base for all text models, NER included: an `https://` resolve base or a `file://` directory |
| `anofox_tab_text_auto_download` | `true` | When false, a missing model fails and names `text_download_model` |
| `anofox_tab_text_cache_size` | `10000` | LRU entries per task. NER keeps its current default through the alias |

**Deprecating NER's names**
- `anofox_ner_model`, `anofox_ner_model_base_url`, `anofox_ner_auto_download` and `anofox_ner_cache_size` become aliases
  of the new settings. Setting one writes a deprecation warning to the trace and to DuckDB's warning log.
- `anofox_ner_device` and `anofox_ner_required` stay; they control NER only.
- `anofox_ner_status()` stays, reading the same data as `text_model_status()` filtered to NER.
- The aliases are removed no earlier than two releases later; the CHANGELOG and README record this.
- NER predictions, cache paths and defaults do not change.

Threads follow DuckDB's `threads` setting.

## Runtime

**Shared core: `src/anofox_text_runtime.{hpp,cpp}`, extracted from the NER code**
- registry entries: model, task, files, sha256, size, revision;
- download and verification, with an atomic rename;
- cache directories: NER keeps its existing path, and new models go under
  `~/.duckdb/extensions/anofox/text/<model>/<format>/`;
- mmap'd safetensors;
- executor leasing, with forked executors sharing the weights;
- the thread budget and interrupts.

**Task adapters: NER, embed, extract; typed match composes embedding and classic measures**
- Each model adapter owns its tokenization, pooling or decoding. Typed match reuses the
  embed adapter; it has no separate weights or pair tokenizer.
- Each has a typed cache key built from every input that changes the output: model revision, text or ordered pair, kind,
  labels. Extract caches raw span logits and applies the threshold afterwards.

**Tokenizers**
- WordPiece gains pair encoding and lowercasing.
- A new SentencePiece Unigram tokenizer reads HF `tokenizer.json`. It applies XLM-R normalization and maps every token
  back to an original byte offset.

## Models

Filled in from spike 0.1. For each model the section records:
- the license and size;
- the token window and label budget;
- whether every op is supported;
- parity with the reference, for fp32 and q8;
- speed;
- what its score means (relevance vs identity).

**Mirroring**
- Only MIT, Apache-2.0 and BSD models ship.
- They go to `datazoo/anofox-text-models` at a pinned commit, with the card, LICENSE and NOTICE.
- q8_0 ships only if it passes the same gates.

## Use cases (e2e tests and the guide)

The fixtures in `test/data/text/` come from the DuckDB SQL macros in `tools/text_fixtures/` (vocabularies from
erpl-sap-demo), plus a GLEIF CC0 sample and Febrl. They are split into a **validation set**, used to freeze thresholds
and defaults, and a **held-out set**, used for the gates.

1. **Supplier comparison:** caller-blocked vendor pairs passed to proposed `text_match_records`;
   downstream calibrated clustering stays in anofox-similarity.
2. **Material normalization:** `text_map_to_catalogue` from messy EN/DE descriptions to the catalogue key, with
   out-of-catalogue rows.
3. **Order-note extraction:** `text_extract` on EN/DE notes, including spans late in long notes and spans across window
   boundaries.
4. **Unknown extract:** `profile_semantic_types` on a customer table with unhelpful column names, including postal codes,
   numeric material numbers and phone-like values.
5. **Category imputation:** a kNN vote over `text_embed` with `array_cosine_similarity`.

## Gates

Every gate is measured on the held-out set, with EN, DE and cross-language reported separately. A gate needs **both**
parity with the fp32 reference **and** an absolute floor. The floors marked * are frozen from the validation split once
the models are chosen, and recorded in `bench/text/gates.json` before any held-out run.

| Feature | Parity | Absolute floor |
|---|---|---|
| `text_embed` | cosine ≥ 0.999 per vector | recall@10 for duplicate candidates ≥ 0.95* |
| Typed `text_match_score` / records | Granite HF parity and exact host classic components | See proposed task-13 `text_match_v3` gate; not frozen |
| `text_dedupe_clusters` | n/a | pairwise precision ≥ 0.95* and recall ≥ 0.85* over final cluster membership; invariant to row order and to the cache |
| `text_map_to_catalogue` | n/a | top-1 accuracy ≥ 0.85*; out-of-catalogue false-accept rate ≤ 0.05* |
| `text_extract` | span F1 within 0.01 of the reference | span F1 ≥ 0.80*; byte-exact offsets, including after ß, umlauts and combining marks |
| `profile_semantic_types` | stub tests deterministic | column accuracy ≥ 0.9 with a real local decide model |
| category imputation | n/a | accuracy ≥ 0.80* on masked labels |
| NER | byte-identical to v2026.12.10 | throughput no worse |
| Speed and memory | recorded against PyTorch CPU in `bench/text/` | budgets set from the spike |

**Platforms**
- Shipped and gated: linux_amd64, osx_arm64 and windows_amd64, each on DuckDB v2.0.1 and v1.5.6.
- Elsewhere the text functions fail cleanly, and `text_model_status` reports `not_available`.

## Docs

- `docs/api/12-text.md`;
- the guide `docs/guides/text-cleansing.md`, with the five use cases;
- the README: Key Features, Network and Privacy, and the deprecation note;
- `docs/reference/configuration.md` and `docs/api/00-conventions.md`;
- the new skill `anofox-tabular-text`, plus updates to the pii and profiling skills;
- `make check-docs` with a `text` requires-key;
- an eval case;
- an issue in anofox-similarity about `embed_text`.


## Lane B task 13: typed comparison contract

**Task 14 amendment (2026-12-16) is authoritative:** score only jointly filled record
fields, require at least two, and report coverage without gating on it. Replace the
task-13 mean/max recommendations with development-selected **fixed weighted sums**.
See [selection protocol and rehearsal](text-match-selection.md); no weights are frozen yet.

**Task 16 owner amendment:** every fuzzy type has a positive Granite share, even without
measurable incremental benefit. Search C≥.05; prefer the C≥.10 feasible set if its best
mean is within one SE, then simplify within that set. C is exempt from component-benefit
admission; all other extra components must still help. See the [current evidence, floors
and heldout6 proposal](text-match-task16.md). Constants below are selected, not frozen.

| Kind | Development-selected constants | CV AUC [conditional split 95% interval] |
|---|---|---|
| company_name | .50 C + .10 JW + .40 token-Monge-Elkan; Damerau=0 | .985147 [.984754,.985540] |
| person_name | .70 C + .30 token-Monge-Elkan; JW/Damerau=0 | .981388; −.003402 vs unconstrained optimum |
| address | 1.00 C after the repaired explicit-evidence veto; parts/JW=0 | 1.000000 [1,1] |
| material_text | .60 C + .10 JW + .30 token-Monge-Elkan after explicit attribute-conflict veto; soft N=0 | 1.000000 [1,1] per-language macro CV |
| free_text | 1.00 C, unchanged | Not re-evaluated |
| Record field aggregation | person .50, company .30, address .10, **each** strict field .10; renormalize over jointly filled fields | Retain task-15 constants; new descriptive AUC .999863, not new nested CV |

These intervals describe repeat-to-repeat CV split variability, not population uncertainty
or independent confirmation. The report includes paired cluster-bootstrap intervals and
C/JW/mean/max comparisons. The positive-C constraint costs person-name CV AUC .003402
(paired split 95% interval [−.003655,−.003149]); other selected types show zero cost.
Task-15 record field weights were cross-fitted within outer CV; task 16 applies unchanged
aggregate constants with new fuzzy rules descriptively, pending repaired phone data.

Proposed floors remain AUC ≥.95 for visible-link aliases, vendors overall/EN/DE, and
person/address/material/scored-record EN/DE, each requiring ≥20 positives and ≥20 negatives.
The address repair removes all 96 false vetoes and keeps all 25 true apartment conflicts
at zero. Material size/pressure/grade/rubber contradictions all score zero; propose ≥99%
zero per kind/language with ≥40 negatives, alongside exact synthetic contracts. BOM/spare
scores can still be high: ranking AUC is not a calibrated identity probability.
Record scored AUC is high, but 119/1,600 records are invalid and **23 positives are missed**:
the exact phone reference agrees with our parser on all observations, identifying a
fixture validity defect. Historical task16 result, superseded by task20: lane E repaired the phones and supplied
46 positives +138 negatives, reaching EN vendor support 60/186. The strict parser is unchanged.
The proposed additional positive-record comparison availability floor ≥.95 needs owner
approval; EN is .885. No .75 per-pair coverage rule returns. Keep heldout6 closed until
repairs, support, constants and floors are approved and committed.

**Task 20 owner decisions supersede all earlier product-kind proposals.** No text-only
product-kind veto ships. Task19's alignment experiment admitted no useful mechanism.
Closed one-sided role markers produce `role_asymmetry` evidence only: side and matched
span, with no change to score. There is no Granite prototype/residual kind cap.

Record `kinds` overrides additionally accept `kind` for a categorical constraint.
Exact normalized header hints `mtart`, `material_type`, `product_kind` select this
constraint automatically, unless explicitly overridden. Trim/NFC categorical values;
preserve case and leading zeros. Jointly present unequal kinds return record score 0
and `kind_conflict` evidence. Equal kinds have no blend contribution; a missing side
provides no evidence. KIND is record-only, not a scalar fuzzy type. Details record both
normalized values and the column names; invalid column shapes error at bind.

Proposed precedence/count interpretation for owner freeze: explicit KIND conflict takes
precedence over insufficient ordinary fields; otherwise require two jointly filled ordinary
comparison fields. KIND columns are constraints, excluded from comparison counts/coverage
and weighting, so adding an equal KIND cannot improve eligibility or score. Preserve the
existing flat record output, with conflict in per-field evidence and `record_status='ok'`
for the known non-match. This interpretation is explicitly identified for approval in the
[owner-facing freeze proposal](text-match-freeze-proposal.md), which also lists final weights,
current reverification, floors, exam sizes and the C++ red/green plan.

Conservative address evidence and strict-invalid phones remain adopted. Repaired practice
at 0ee60b3 yields 1,600 usable record comparisons; 1,050 phones agree with the reference.
New vendor support is sufficient. Original pair inputs were hash-verified unchanged;
current numerical evidence is in `bench/text/match-v3/task20/reverification.json`.
No gate or heldout verdict is changed by this proposal.

**Design and development spike only (2026-12-16); no product implementation or frozen new
floor.** The owner decisions supersede conflicting crew recommendations. Scalar comparison
and record comparison both land in #162. BGE is retired; existing BGE FAIL verdicts/floors
remain immutable. Supporting material: [reuse survey](text-match-survey.md),
[spike, findings and exam protocol](text-match-development.md).

### One model, one scoring path

Use #161's shared `anofox_tab_text_embed_model`, default
`granite-embedding-278m-multilingual`, upstream revision
`a9cb5338491faf32b73dd17b714a31821c021bbf`, fp32, CLS + L2, 768 dimensions and a 512-token
window. Reuse its download, tokenizer, caches, batching and executor; share #165's stable
dot product and `text_numbers::{Tokens,Jaccard,Tversky}`. No separate matching model,
`embed_model` override or second export: selecting the shared setting selects it for all
comparison workflows. #165's explicit mapping override remains its API, not an implicit
match default. NER/extraction and the optional decide classifier retain their specialized
models; they are not embedding comparators.

Classic measures call the **system DuckDB built-ins**, never a copied implementation.
**DuckDB 2.0.1 is the quality reference.** On 1.5.6 non-ASCII string measures use bytes and
scores can differ; require exact classic-component parity with that host, not equal quality
or identical scores across versions. Raw Granite cosine is retained; `C=min(1,max(0,cosine))` is
used for [0,1] scores. These scores are not probabilities of identity. The project selects
weights once per type on development data and freezes them as documented constants. There
is no runtime/user fitting or weight option. Calibration, thresholds and clustering belong
in anofox-similarity.

### Scalar API and metadata

One STRUCT, no companion details function. Canonical and alias signatures are identical:

```text
anofox_tab_text_match_score(a VARCHAR, b VARCHAR,
    kind := 'auto' VARCHAR, region := NULL VARCHAR, truncate := true BOOLEAN)
text_match_score(a VARCHAR, b VARCHAR,
    kind := 'auto' VARCHAR, region := NULL VARCHAR, truncate := true BOOLEAN)
 -> STRUCT(score DOUBLE, kind VARCHAR, status VARCHAR,
           components MAP(VARCHAR,DOUBLE), evidence VARCHAR[],
           truncated_a BOOLEAN, truncated_b BOOLEAN)

anofox_tab_text_match_status() / text_match_status()
 -> TABLE(rule_version VARCHAR, duckdb_version VARCHAR,
          model VARCHAR, model_revision VARCHAR, precision VARCHAR,
          normalization_sha256 VARCHAR, weights_sha256 VARCHAR, email_grammar_sha256 VARCHAR,
          phone_region VARCHAR, postal_available BOOLEAN)
```

`text_match_status()` is one metadata row, captured with the scores for audit; model
availability/download remains in `text_model_status()`. Status does not load weights or
postal assets. The version, model and normalization metadata are not repeated in each score.
Binding pins these settings/fingerprints for a query; export status in the same explicitly
configured transaction when retaining a result set. `rule_version` identifies the closed
component-key table and formulas below. A recorded model identifies the configured embedder,
not proof that a strict-equality comparison loaded or used it.

`a,b` are VARCHAR, with no silent lossy numeric/date cast. Options are typed constant
expressions. Register `anofox_tab_*` and aliases through the existing helper; reuse
`text_embed`'s 2.0 native/1.5 parsed-alias compatibility for optional named arguments,
including reordering, skipping, duplicate names and type checks. NULL region captures the
existing phone-region setting; unknown explicit regions error at bind. No per-call model
option is intentional: it prevents silent divergence from the shared model setting.

**Missingness, validation and resource rules:**

- Either operand SQL NULL → SQL NULL STRUCT. Non-NULL blank after trimming → `missing`,
  score NULL. Identical blanks are not identity evidence.
- Explicit type with malformed input → `invalid`, score NULL; never switch to text. Usable
  strict equality/inequality → 1/0. Non-NULL results have one of `ok`, `missing`, `invalid`,
  `ambiguous`, `unavailable`, `too_long`. Only `ok` has a non-NULL score.
- Unknown/NULL kind, NULL truncate, wrong/nonconstant/duplicate options → BinderException.
  Invalid UTF-8 or either input over 64 KiB → InvalidInputException. Prefix errors with
  the alias. Resource errors/cancellation propagate, except unavailable address parsing
  is the explicit abstention described below.
- Embed operands independently, with the same Granite kind; expose truncation per side.
  `truncate=false` returns `too_long`, NULL score, on token overflow. Classic and NUMBER evidence uses complete
  accepted text, never an undisclosed token prefix. Name/address lexical inputs above
  512 host units → `too_long`; optional edit diagnostics on longer free/material text
  are NULL. Host units are code points on 2.0.1, bytes on 1.5.6.
- Strict email/phone/VAT/IBAN/number/date/money/identifier paths never load Granite. Missing
  or corrupt embedding assets follow the shared runtime download/error policy. A missing
  postal build or unavailable data yields `unavailable`, NULL score, for explicit **and**
  auto address kinds; no implicit postal download during matching or profiling. Users
  can explicitly load postal data first. Unexpected parser errors still propagate.
- Evidence contains rule/conflict IDs and reasons, not raw values. Caches include kind,
  both values, rule/normalization fingerprints, host version, model revision, region,
  effective parser metadata and truncation policy.

**Auto is the default, and can select a different formula on every row.** It is a
whole-value classification, not a population type inferred from two samples. Obtain the
same supported kind on both sides or abstain when either side has conflicting structured
evidence. Structured evidence includes a valid parser result or an unambiguous schema-shaped
attempt: `@` email, country+check-digit IBAN, known VAT prefix, ISO-shaped date, explicit
currency amount, phone syntax/label, or an address hypothesis. A valid email versus a malformed
email is `ambiguous`, NULL score, and does not trigger an embedding/model download. Two
malformed values of the same structured shape also abstain. A bare integer alone is not a
phone or a monetary amount. Truly unstructured, unresolved text can use `free_text`, with
`unresolved_text` evidence. Address hypotheses cannot be reclassified as free text when
libpostal is unavailable. Pin kind whenever scores must have a consistent interpretation:

```text
SELECT (text_match_score(a,b)).kind, (text_match_score(a,b)).status;
SELECT (text_match_score(a,b,kind := 'company_name')).score AS name_score;
-- Compute once in a CTE when projecting several fields from the same result.
```

### Shared detection and types

Extract the sampling, validators and guarded-decide stages from `SemanticColumnSQL` into
**one shared detection module** used by `profile_semantic_types`, scalar auto and record
comparison. Parameterize label vocabulary, precedence, minimum support and denominator
policy. Preserve the profiler's existing public behavior with its current policy. Matching
passes `all_nonmissing` (vetoed phone values count as nonmatches), restricted labels and its
already evaluated sample/results directly to the decide stage. Never call the public
profiler on an unresolved sample and thereby rerun validators with a different denominator.
Decide is optional, local by default, disabled in scalar auto and by default for records.

**In record comparison, native type is authoritative when either side is typed.** The
scalar's VARCHAR-only signature requires explicit serialization and `kind` for typed data.
DATE/`'not-a-date'` in a mapped column pair selects date
then returns invalid; it does not embed. Incompatible native families error. MONEY means
exact `STRUCT(amount DECIMAL(18,3), currency VARCHAR)` including matching child validity,
not any arbitrary STRUCT. Support VARCHAR, DATE, integral/DECIMAL and that MONEY shape;
reject lossy FLOAT/DOUBLE and unsupported nested/time types with a preprocessing remedy.
Native-to-text serialization is lossless (ISO date, exact decimal, ISO currency + amount).
An explicit contradictory kind errors; an explicit identifier override of numeric storage
is allowed with evidence that lost leading zeros cannot be recovered.

For VARCHAR column pairs, sample the union of both sides: at most 200 distinct nonblank,
non-NULL values, deterministic `(hash(value), binary value)` order. `sample_size` range
20–10,000. Structured rules need share ≥.80 of **all** nonmissing observations; lexical
rules ≥.90 and a ≥.10 lead over competing lexical kinds. Under 20 distinct observations,
require unanimity; empty evidence remains unresolved. Hints are exact normalized header
names from the development resource, never substring/label-derived guesses. An explicit
`kinds` map overrides inference; selected kinds stay fixed for the query. Later malformed
rows abstain rather than changing the column formula.

Precedence: native/override, IBAN, VAT, email, date, phone, money, mutually exclusive
number/identifier, then company, address, material, person. NUMBER-column and identifier
predicates are disjoint: significant leading zeros or identifier headers choose identifier;
numeric headers admit integers and decimal spellings as number, with identifier disabled.
Thus quantity `'1'` and `'1.0'` agree. Unhinted all-digit codes remain identifiers. Material
detection is **per value**: ≥1 typed NUMBER token and ≥2 alphabetic words (or a description
header and ≥2 words). No shared/intersecting token is needed to detect disjoint specifications.

For unresolved VARCHAR pairs only, `use_decide=true` runs the common guarded-decide stage
without re-running validators. Restrict its label vocabulary to these kinds, preserving
known profiler label mappings; require share/confidence each ≥.80. Missing dependency or
unapproved remote provider errors. Model errors are not disguised as NULL. Unresolved
structured/address hypotheses retain abstention, even if decide proposes free text.

| Kind | Validation / normalization | Score candidate (fixed, not fitted) |
|---|---|---|
| email | Reuse the email parser with its **pinned built-in default grammar**, independent of the mutable email regex setting; require one structural `@`, nonempty local/domain. Trim; preserve local part, lowercase domain; no provider folding. | Normalized equality. |
| phone | Existing regional parser, E.164 and extension; veto dates and bare 4–5 digits. Mixed-country national values must be normalized upstream or supplied in separate region-scoped calls. | Normalized equality including extension. |
| VAT / IBAN | `vat_normalize` + syntax validator; existing registered-country/length/MOD-97 IBAN validator. No network checks. | Normalized equality, retaining country. |
| number / date / money | Strict lossless decimal / ISO date / validated ISO currency + exact DECIMAL(18,3). No rounding, FX, ambiguous date or locale guessing. | Value equality; money requires currency equality. |
| identifier | Trimmed NFC exact value, case/punctuation/zeros retained; UUID canonical case exception. | Equality; Hamming diagnostic only on equal nonzero host lengths. |
| company_name | Whole terminal legal-form phrases with a nonempty core, or validated company header/shape. Canonicalize reviewed legal expansions, retain legal tokens and generic business words for whole-string JW; strip frozen terminal legal tokens for ME. | Selected .50 C+.10 JW+.40 ME, pending freeze. No max/plain mean; normalized Damerau earned zero weight. |
| person_name | Person header/override, letter-bearing name tokens/initials, no structured/legal/material evidence. | Selected .70 C+.30 ME under the mandatory-C constraint. |
| address | Shared libpostal helper retains full parts and accepts country hints from input. Strict evidence requires explicit unit/street-number/postcode/sub-building markers, not merely parser labels. | Two known conflicting supported attributes → 0; otherwise C. Missing one-sided units never veto. Repaired evidence grammar is conservative GB/DE; unsupported building labels do not invent a contradiction. |
| material_text | Reuse #165 NUMBER normalization; add explicit DN/PN/mm/grade/elastomer and related attribute evidence from text only. No MATNR/MARA/BOM truth as features. Synonym profile requires approval. | Two distinct singleton values of the same supported attribute → 0; otherwise .60 C+.10 JW+.30 ME. Soft NUMBER/attribute Jaccard is diagnostic (weight 0). This does not change directional catalogue mapping. |
| free_text | Trimmed original for embeddings. Lexical diagnostics use NFC/lowercase/whitespace normalization. | C only. |

Except for owner-mandated C, each nonzero additional component must improve paired development CV by more than one
standard error against its best reduced-component alternative. Search the simplex in .05
steps, five repeats of three cluster-grouped folds, within development only. Prefer fewer
components, then round constants within one SE of the best admissible candidate. Plain mean
and max are diagnostic ablations, not selected rules. Optional token-JW/Monge-Elkan and
normalized edit measures must call host DuckDB primitives; component definitions are fixed
before the final search. Lane E practice data supplied the task-16 choices above.
Publish approved constants, evidence and resource hashes before the heldout6 gate commit;
task-13/task-14/task-15 scores remain historical evidence, not current constants. ME is the mean of
the two directed means of maximum token-pair DuckDB JW; this local token aggregation does
not make the final type score a max or mean blend. Preserve this distinction in docs.

Name JW uses the reviewed legal-form normalization for companies and NFC/lowercase/name
punctuation rules for persons. It calls DuckDB 2.0.1, cutoff 0. The spike's precise
normalization and selected recommendation are recorded in the development note; no exam
examples may expand the dictionary. Exact symmetry is required for field comparisons.
Address parser labels missing on one side are evidence of incomplete coverage, not conflict;
when both explicitly supply distinct unit/sub-building values, the conflict cannot be erased
by cosine. Update the shared parser helper in implementation, retaining the current public
six-field postal API unless separately approved; do not copy a second postal parser.

**Closed component schema, proposed rule version `typed-match-dev-3`:** keys below always exist for
the selected kind; unavailable diagnostics have NULL values. On non-ok results all keys
are NULL except valid diagnostic evidence already computed; evidence explains the status.
`raw_equal` is diagnostic for every kind, never a validation shortcut. Values are DOUBLE;
boolean equality is 0/1, raw cosine [-1,1], similarities [0,1], distances nonnegative.

| Kinds | Required keys beyond raw_equal | Keys affecting score |
|---|---|---|
| email,phone,vat,iban,number,date,money | normalized_equal | normalized_equal |
| identifier | normalized_equal,hamming | normalized_equal |
| company_name,person_name | cosine,jaro_winkler,token_jaro_winkler,jaro,levenshtein_distance,damerau_distance,damerau_similarity | company: cosine,jaro_winkler,token_jaro_winkler; person: cosine,token_jaro_winkler |
| address | cosine,address_parts,address_part_coverage,strict_conflict | cosine,strict_conflict |
| material_text | cosine,jaro_winkler,token_jaro_winkler,numeric_jaccard,numeric_present,attribute_conflict | cosine,jaro_winkler,token_jaro_winkler,attribute_conflict |
| free_text | cosine,jaro_winkler,character_jaccard | cosine |

### Record pairs, detection once and flat output

Both functions below and the scalar belong to #162. The caller supplies an already paired
table/view; no hidden candidates or Cartesian product. Both aliases have `anofox_tab_` names.

```text
text_match_records(table VARCHAR, pair_id_column VARCHAR,
    left_columns VARCHAR[], right_columns VARCHAR[],
    kinds := MAP {} MAP(VARCHAR,VARCHAR), sample_size := 200 BIGINT,
    use_decide := false BOOLEAN, decide_model := NULL VARCHAR,
    allow_remote := false BOOLEAN, region := NULL VARCHAR, truncate := true BOOLEAN)
 -> TABLE(record_pair_id <original id type>, record_score DOUBLE, record_status VARCHAR,
          record_coverage DOUBLE, record_compared_columns BIGINT, record_total_columns BIGINT,
          record_missing_columns BIGINT, record_invalid_columns BIGINT,
          record_ambiguous_columns BIGINT, record_unavailable_columns BIGINT,
          record_too_long_columns BIGINT, record_strict_conflicts BIGINT,
          record_fields STRUCT(column_name VARCHAR, right_column VARCHAR,
                               score DOUBLE, status VARCHAR,
                               components MAP(VARCHAR,DOUBLE), evidence VARCHAR[],
                               truncated_a BOOLEAN, truncated_b BOOLEAN)[])

text_match_types(table VARCHAR, left_columns VARCHAR[], right_columns VARCHAR[],
    kinds := MAP {} MAP(VARCHAR,VARCHAR), sample_size := 200 BIGINT,
    use_decide := false BOOLEAN, decide_model := NULL VARCHAR,
    allow_remote := false BOOLEAN, region := NULL VARCHAR)
 -> TABLE(column_name VARCHAR, right_column VARCHAR, kind VARCHAR, method VARCHAR,
          sampled_count BIGINT, type_share DOUBLE, type_confidence DOUBLE,
          type_evidence VARCHAR[])
```

`text_match_types` reports detection once per mapped column pair, instead of repeating it
on every record. Both wrappers use the same shared detection plan, sample and policy. A
snapshot-scoped materialized detection relation feeds scoring; the score path is the scalar's
shared implementation, never another composition loop. `bind_replace` can select literal-kind
scalar branches with CASE from the materialized plan, keeping the scalar's constant-option
contract and lazy model loading. No per-row SQL connection or ad hoc string execution.
To audit detection alongside records, run both against the same immutable pair view/snapshot
and settings. Do not treat a later profile of changed data as the plan used earlier.

Return only pair ID plus `record_*` output (no collision with mapping's `match_*`). Lists
have equal nonzero length ≤64, no NULL/empty/duplicate column names; preserve list order.
Kinds map keys are exact left-column names and values are valid kinds/auto (including record-only kind); unknown/duplicate
keys error. Pair IDs are unique, non-NULL, scalar/orderable; duplicate IDs error before
scoring. Empty input returns no records. Resolve and quote identifiers with existing PII/map
helpers. All options constant; flags/sample size cannot be NULL. Kinds defaults to an empty
**typed** map. Region/decide_model NULL use their existing defaults; unused decide options
error. There is no `min_field_coverage` option or coverage threshold.

Subject to the task-20 KIND constraint precedence above, only ordinary fields filled on **both** sides enter comparison: SQL NULL or whitespace-only on
either side excludes that field. Typed zero/false is filled. Let f be the jointly filled
count and k the count with usable field scores; report `record_compared_columns=k` and
`record_coverage=k/m` for m requested fields. At f<2 return `record_status='insufficient'`,
`record_score=NULL`. Two usable fields among ten are sufficient: coverage .20 is informational.
Adding empty mapped fields changes coverage/total/missing counts, never score or eligibility.

Filled malformed values are **not empty**: retain their field statuses. If f≥2 but a filled
field is invalid/ambiguous/unavailable/too_long, return NULL with that record status
(precedence in that order), rather than quietly dropping bad evidence. This preserves the
strict-validation contract; an unequal validated field is usable with score 0. Resource
errors still propagate. Otherwise score is the weighted sum of jointly filled field scores
divided by the sum of their fixed per-kind weights. Record aggregation constants, if
different by kind, are selected on development records only; no per-user weights and no
automatic type-specific weight learning. Included kinds must retain positive aggregate
weight so a filled strict conflict cannot disappear. Task 15 selected .50 person, .30 company,
.10 address, .10 **per** email/phone/VAT/IBAN field, pending approval/freeze.
There is no .75 coverage gate or hidden identity veto. Preserve field components on
insufficient/error-status records; report strict identifier/address conflicts separately.
Nullable scalar results become field status `missing` in records.

Errors identify function, pair ID (when available), mapped column, side and remedy, never
raw field values. Binder errors identify schema/options; invalid row values normally yield
field statuses, not thrown exceptions. Resource/cancellation errors still propagate.

```text
-- Future API examples: not claims that the functions are implemented.
CREATE TEMP TABLE compared AS
SELECT * FROM text_match_records('customer_pairs','pair_id',
 ['left_name','left_email','left_phone','left_address'],
 ['right_name','right_email','right_phone','right_address'],
 kinds := MAP {'left_name':'company_name','left_email':'email',
              'left_phone':'phone','left_address':'address'});
SELECT c.record_pair_id, f.column_name, f.score, f.status,
       map_extract_value(f.components,'jaro_winkler') AS jw
FROM compared c, unnest(c.record_fields) AS u(f);
SELECT p.*, c.* EXCLUDE(record_pair_id)
FROM customer_pairs p JOIN compared c ON p.pair_id=c.record_pair_id;
SELECT * FROM text_match_types('customer_pairs',
 ['left_name','left_email','left_phone','left_address'],
 ['right_name','right_email','right_phone','right_address']);
```

### Quality scope, evidence and implementation checkpoints

Only **visible-link GLEIF aliases** count toward an alias floor. Use the existing frozen
`alias_link` rule, unchanged: legal-form equivalence, acronym, distinctive token or the
frozen orthographic criterion. Filter positives only; keep all designated GLEIF negatives.
No-link positives are labelled **“not recognisable from the name”**, reported only. Do not
infer that a mathematical absence of shared words universally proves identity is unknowable;
this is the owner's operational cohort rule, not a claim about all company aliases.

Vendor dedup, visible-link aliases, customer record pairs with strict contact fields, and
material specification pairs remain the development use cases. Record gate is AUC with
jointly-filled support/status reporting; no minimum coverage ratio. Insufficient/invalid
positive pairs must be reported as misses, not removed from the population report;
the aggregate abstention-loss floor remains to be frozen on development. Threshold precision/recall belongs
in downstream anofox-similarity calibration. The [current development note](text-match-task16.md)
defines exact bootstrap ownership, cohort support, proposed floors, evidence limitations
and the separately authorized one-shot heldout6 procedure. Never tune on heldout4/5/6.

Historical task-13 mean/max and .75-coverage evidence remains in its
[development report](text-match-development.md#development-results); task-15 unconstrained
choices remain in the [practice report](text-match-practice.md). They do not define current
rules. No historical exam floor or verdict changes. The expanded heldout6 ledger now
reserves 8,512 entities/keys/families, including every inspected MATNR and authored material
template family. Cross-language material positives and mapping remain report-only here.

Red/green after design approval: (1) shared detector tests including 15 phones+5 dates,
DATE/invalid VARCHAR, quantity 1/1.0 and disjoint NUMBER sets; (2) scalar STRUCT, closed keys,
auto-conflict, pinned email grammar, NULL/no-download and host-core parity tests; (3) shared
postal unit/sub-building conflicts and unavailable-parser abstentions; (4) one-path records,
flat output, insufficient jointly-filled support, empty-field invariance, fixed weights,
detection-once and transaction/alias/named-option tests;
(5) Granite parity/development e2e; (6) BGE live registry/download/model setting and specific
tests removed, shared XLM-R/Unigram kept, historical evidence archived unchanged; (7) docs,
plugin and both-version build/tests; (8) owner freeze, separate exam go. No product code in
this task. Full crew F1–F16 resolution and remaining decisions are in the development note.
