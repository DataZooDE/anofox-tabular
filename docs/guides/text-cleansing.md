# Text cleansing workflows

> Five local SQL workflows for messy material descriptions, free-text order notes, unnamed extracts, missing categories, and EN/DE record deduplication.

Enterprise tables carry semi-structured text where regexes break down and calling an external LLM
API is either too slow, too costly, or blocked by data-residency rules. `anofox-tabular` runs all
five workflows **in-process inside DuckDB on CPU** through its shared `ggml` text runtime.

## Conceptual model and local-first invariants

Before jumping into SQL, four architectural constraints shape how these workflows behave:

1. **Data stays local by default (and air-gapped provisioning is two-phase).** Model weights
   (IBM Granite 278M multilingual embeddings, `1,068 MiB`; GLiNER2 `q8_0` span extractor,
   `368 MiB`) are provisioned once through
   [`text_download_model`](../api/12-text.md#text_download_model) from a pinned mirror (or an
   offline `file://` mirror via `anofox_tab_text_model_base_url`), verified by exact byte size and
   SHA-256 before atomic rename, and shared process-wide. Both explicit and automatic transfers —
   including `file://` mirrors — require `enable_external_access = true`; for air-gapped
   deployments, provision the cache (`~/.duckdb/extensions/anofox/{ner,text}/...`) first with
   `enable_external_access = true` (or pre-populate it directly), then run locked-down jobs with
   `SET anofox_tab_text_auto_download = false;` and `SET enable_external_access = false;`. Row
   values stay local unless you explicitly opt into a hosted `anofox-decide` model with
   `allow_remote := true` (in `profile_semantic_types`, or with `use_decide := true` in
   `text_match_records`, `text_match_types`, and `text_dedupe_clusters`).
2. **Strict fields beat fuzzy guesses.** Where structured identifiers exist (`email`, `vat`,
   `iban`, `identifier`), deterministic validation and normalization run strictly offline without
   loading any neural model and enforce hard vetoes (`strict_conflict`) against fuzzy over-merging.
3. **Similarity scores are ranking signals, not calibrated probabilities.** `text_map_to_catalogue`
   leaves `min_score := NULL` intentionally because no universal cutoff exists across catalogues.
   Always inspect the top-two margin (`match_score - match_runner_up_score`) on labelled samples
   before fixing thresholds.
4. **Determinism vs. floating-point noise.** Within a fixed batch, embeddings are independent of
   row order and thread count; across batch compositions they agree to `cosine >= 0.99999`, but
   last-bit differences occur. Never join or `DISTINCT` on raw vectors — the table functions break
   all ties deterministically by ID.

<picture><source media="(prefers-color-scheme: dark)" srcset="../assets/text-dedupe-and-catalogue-dark.svg"><source media="(prefers-color-scheme: light)" srcset="../assets/text-dedupe-and-catalogue-light.svg"><img alt="Local text ML architecture: shared ggml runtime feeding catalogue mapping, typed matching, zero-shot span extraction, and tiered ANN deduplication" src="../assets/text-dedupe-and-catalogue-light.svg" width="880"></picture>

| Workflow | Problem | Standard SQL (DuckDB 1.5.6+ & 2.0) | DuckDB 2.0+ `TABULAR` dialect |
|---|---|---|---|
| **1. Catalogue mapping** | Map free-text descriptions to canonical keys | `text_map_to_catalogue(...)` | `TABULAR MAP ... TO CATALOGUE` |
| **2. Span extraction** | Pull typed spans & byte offsets from free text | `text_extract(...)` | `TABULAR EXTRACT ...` |
| **3. Unknown extract** | Infer column types on unnamed CSV/table dumps | `profile_semantic_types(...)` | `TABULAR PROFILE SEMANTIC TYPES` |
| **4. Category imputation** | Label unlabelled descriptions via kNN voting | `text_embed(...)` + `array_cosine_similarity` | Standard SQL |
| **5. Record deduplication** | Block, score, and cluster duplicate entities | `text_dedupe_clusters(...)` / `text_match_records(...)` | `TABULAR MATCH` (dedupe: standard SQL) |

See [Local text models](../api/12-text.md) for full signatures, [Configuration](../reference/configuration.md#text-models)
for settings, and [TABULAR SQL dialect](tabular-sql-dialect.md) for DuckDB 2.0+ syntax.

> [!NOTE]
> **Under the hood:** For the shared `ggml` runtime and SHA-256 model store, SentencePiece
> Unigram Viterbi tokenization, Granite/E5 batch determinism, hybrid Tversky number
> extraction, GLiNER2 windowing, and the tiered AVX2/ANN deduplication architecture (including the
> blind `heldout9` evaluation), see
> [Architecture: Local Text Models & Deduplication](../architecture/06-local-text-models-and-dedupe.md).

---

## 1. Map messy material descriptions to a catalogue

Pure dense embeddings struggle on technical specifications: `'Induction motor 2.5 kW 400 V'` and
`'Induction motor 5.5 kW 400 V'` sit very close in cosine space despite being different parts.
[`text_map_to_catalogue`](../api/12-text.md#text_map_to_catalogue) closes that gap by ranking
every eligible catalogue key with Granite cosine similarity plus `0.75 * Tversky` over normalized
technical numbers (DN, PN, ordered dimensions, DIN/ISO/EN standards, power/voltage/pressure units,
poles, and compact codes) — with no approximate shortlist and no `top_k` cutoff.

For bilingual EN/DE catalogues, supply **one row per key** joining nonempty `canonical_en` and
`canonical_de` with `' | '` so the joined description produces one embedding and one unified set
of numeric tokens:

```sql
CREATE TEMP TABLE guide_materials(id INTEGER, canonical_en VARCHAR, canonical_de VARCHAR);
INSERT INTO guide_materials VALUES
    (10, 'Induction motor 2.5 kW 400 V', 'Drehstrommotor 2,5 kW 400 V'),
    (20, 'Stainless steel screw M10', 'Edelstahlschraube M10');
CREATE TEMP VIEW guide_catalogue AS
SELECT id, concat_ws(' | ', nullif(canonical_en, ''), nullif(canonical_de, '')) AS description
FROM guide_materials;
CREATE TEMP TABLE guide_requests(request_id INTEGER, description VARCHAR);
INSERT INTO guide_requests VALUES (1, 'Drehstrommotor 2,50 kW 400 V');
SELECT request_id, match_id, match_score, match_runner_up_id,
       match_score - match_runner_up_score AS margin
FROM text_map_to_catalogue('guide_requests', 'description',
                           'guide_catalogue', 'id', 'description');
```

**Trade-off — no built-in rejection cutoff:** `min_score := NULL` performs no rejection because
scores span `[-1, 1.75]` with `numbers := true` (`[-1, 1]` without) and are not comparable across
settings or catalogues. Sort by ascending `match_score - match_runner_up_score` to review close
calls first, audit single-candidate rows (`match_runner_up_id IS NULL`) and out-of-catalogue
samples separately, and validate any `min_score` on labelled data from your own catalogue.

**Memory & scale:** `anofox_tab_text_catalogue_memory` defaults to 25% of DuckDB's `memory_limit`
and spills larger catalogues to DuckDB's temporary storage; Granite weights (`1,068 MiB`) and
inference workspaces sit outside DuckDB's `memory_limit`. Catalogue descriptions are re-embedded on
each execution, so tune thresholds on a representative subset first.

---

## 2. Extract amounts, units and attributes from order notes

[`text_extract`](../api/12-text.md#text_extract) runs zero-shot EN/DE span extraction with local
`gliner2-multi-v1` (`q8_0`, 368 MiB) and returns the same `LIST(STRUCT(type, text, start_pos,
end_pos, confidence))` schema as `pii_detect`, with UTF-8 byte offsets. Long notes are split into
overlapping 512-token whole-word windows and merged globally per label; written EN/DE unit
abbreviations such as `pcs.` and `Stk.` keep their trailing period (Duden D2 rule):

```sql
SELECT note,
       text_extract(note, ['quantity', 'unit', 'product', 'material']) AS spans
FROM (VALUES
    ('Please ship 5 pcs. shaft seal FKM 120x135x7 mm.'),
    ('Bestellung: 12 Stk. Edelstahlschrauben M10, Material A4.')
) t(note);
```

**Known tokenization caveat:** upstream GLiNER2's whitespace splitter tokenizes decimal commas
(`2,50`) into three tokens, which can emit separate `'2'` and `'50'` `quantity` spans in German
text whereas dot decimals (`2.50`) extract as one span.

To normalize extracted quantity + unit strings into numeric quantities and canonical units, pair
`text_extract` with `parse_quantity` from the community `anofox-similarity` extension (verified on
DuckDB v2.0.1 for scalar quantities such as `'5 pcs.'` and `'12 Stk.'`; compound dimensions such as
`'120x135x7 mm'` return NULL fields):

```sql no-run
INSTALL anofox_similarity FROM community;
LOAD anofox_similarity;
WITH notes(id, txt) AS (
    VALUES (1, 'Please ship 5 pcs. shaft seal FKM 120x135x7 mm.')
), extracted AS (
    SELECT id, unnest(text_extract(txt, ['quantity', 'unit', 'product'])) AS s FROM notes
), qty AS (
    SELECT id,
           max(s.text) FILTER (WHERE s.type = 'quantity') AS q,
           max(s.text) FILTER (WHERE s.type = 'unit') AS u
    FROM extracted GROUP BY id
)
SELECT id, q, u, parse_quantity(q || ' ' || u) AS parsed FROM qty;
```

**Boundary — `text_extract` vs. `postal_parse_address` (libpostal):** use `text_extract` to locate
entity spans inside free-form prose (order notes, tickets, emails). Once you have an isolated
address string, pass it to [`postal_parse_address`](../api/02-postal.md) to split it into
structured fields (`road`, `house_number`, `postcode`, `city`, `country`). Note that libpostal
loads roughly `~3 GB` process RSS on first call (outside DuckDB's `memory_limit`) and is not built
on Windows (where `address` matching abstains).

---

## 3. Profile an unknown customer extract

When a CSV or ERP dump arrives with opaque headers (`c1`, `c2`, `c3`),
[`profile_semantic_types`](../api/10-profiling.md#profile_semantic_types) avoids running a model on
columns that deterministic rules can settle instantly. Six built-in validators run first in fixed
precedence order (**IBAN, VAT, email, UUID, URL, phone**; first to match ≥ 80% of distinct
bytewise samples wins). Only unresolved `VARCHAR` columns fall through to local `anofox-decide`
classification unless you disable it with `use_decide := false`:

```sql
CREATE TEMP TABLE guide_extract(c1 VARCHAR, c2 VARCHAR, c3 VARCHAR);
INSERT INTO guide_extract VALUES
    ('alice@example.com', 'DE136695976', 'DE89370400440532013000'),
    ('bob@example.org',   'DE111111125', 'GB82WEST12345698765432');
SELECT column_name, semantic_type, method, round(share, 2) AS share
FROM profile_semantic_types('guide_extract', use_decide := false)
ORDER BY column_name;
```

Set `use_decide := true` (the default) after loading `anofox_decide` with a local model to
classify names, cities, street addresses, and free-text descriptions. Hosted `anofox-decide`
providers are rejected at bind time unless you explicitly pass `allow_remote := true`.

---

## 4. Impute missing categories with embeddings (kNN vote)

For lightweight label imputation directly in SQL, pair [`text_embed`](../api/12-text.md#text_embed)
(L2-normalized `FLOAT[768]` Granite vectors by default) with DuckDB's built-in
`array_cosine_similarity` and a majority vote over the top-*k* labelled neighbours:

```sql
CREATE TEMP TABLE guide_labeled(id INTEGER, description VARCHAR, category VARCHAR);
INSERT INTO guide_labeled VALUES
    (1, 'Induction motor 2.5 kW', 'motor'),
    (2, 'Electric motor 4 kW',    'motor'),
    (3, 'Stainless screw M10',    'fastener'),
    (4, 'Hex bolt M8 steel',      'fastener');
CREATE TEMP TABLE guide_unlabeled(id INTEGER, description VARCHAR);
INSERT INTO guide_unlabeled VALUES (10, 'Drehstrommotor 3 kW');
WITH known AS (
    SELECT id, category, text_embed(description, kind := 'passage') AS emb FROM guide_labeled
), queries AS (
    SELECT id, text_embed(description, kind := 'query') AS emb FROM guide_unlabeled
), topk AS (
    SELECT q.id, k.category,
           row_number() OVER (
               PARTITION BY q.id
               ORDER BY array_cosine_similarity(q.emb, k.emb) DESC, k.id
           ) AS rk
    FROM queries q CROSS JOIN known k
)
SELECT id, category AS predicted_category, count(*) AS votes
FROM topk WHERE rk <= 3
GROUP BY id, category
ORDER BY id, votes DESC, category;
```

**Watch out for blank strings:** empty or whitespace-only text still embeds to a non-zero vector
(cosine ≈ `0.63` on Granite against arbitrary text). Filter blanks with `nullif(trim(x), '')`
before ranking. For missing-value imputation over numeric and categorical columns rather than free
text, use `tabfm_impute` from the sibling `anofox-tabfm` extension.

---

## 5. Deduplicate EN/DE suppliers, vendors and materials

Record deduplication separates into three composable levels depending on what you already have:

- **`text_match_score`** compares two scalar values of a known (or inferred) kind.
- **`text_match_types`** previews column-level kind inference without scoring; **`text_match_records`**
  scores an existing table of pre-built candidate pairs.
- **`text_dedupe_clusters`** runs end-to-end single-table deduplication: candidate generation
  (within-block Granite nearest neighbours unioned with exact normalized `email`/`vat`/`iban`/`identifier`
  equality), bidirectional typed record scoring, strict/KIND conflict vetoes, and deterministic
  Union-Find clustering (`smallest ID` root). It uses typed record formulas and Granite embeddings
  without a cross-encoder.

Frozen defaults are `block_k = 20`, `threshold = 0.93`, and `retrieval = 'auto'`. Strict fields
propose exact blocking candidates and enforce `strict_conflict` vetoes; fuzzy fields
(`company_name`, `person_name`, `material_text`, `free_text`) combine normalized text measures
and Granite embeddings:

```sql
CREATE TEMP TABLE guide_suppliers(
    id INTEGER, name VARCHAR, street VARCHAR, city VARCHAR, country VARCHAR, vat VARCHAR, email VARCHAR
);
INSERT INTO guide_suppliers VALUES
    (1, 'Nordwerk Anlagenbau GmbH',             'Industriestraße 14', 'Nürnberg',  'DE', 'DE999990002',    'info@nordwerk.example.test'),
    (2, 'NORDWERK ANLAGENBAU GMBH',             'Industriestr. 14',   'Nuernberg', 'DE', 'DE 999 990 002', 'info@NORDWERK.EXAMPLE.TEST'),
    (3, 'Keller Hydraulik GmbH',                'Industriestraße 14', 'Nürnberg',  'DE', 'DE999990019',    'sales@keller.example.test'),
    (4, 'Atlas Precision Bearings Inc.',        '420 Harbour Way',    'Richmond',  'US', NULL,             'orders@atlas.example.test'),
    (5, 'Atlas Precision Bearings, Incorporated', '420 Harbour Way',    'Richmond',  'US', NULL,             'orders@atlas.example.test');
SELECT s.id, s.name, c.cluster_id, c.cluster_size, round(c.best_score, 4) AS best_score
FROM guide_suppliers s
JOIN text_dedupe_clusters('guide_suppliers', 'id',
    ['name', 'street', 'city', 'vat', 'email'],
    kinds := MAP {'name': 'company_name', 'street': 'free_text', 'city': 'free_text', 'vat': 'vat', 'email': 'email'},
    block_by := ['country']) c
  ON s.id = c.id
ORDER BY s.id;
```

### Industrial materials: protect distinct series and part codes

For industrial catalogs, map structured SKU, part-code, or equipment `series` columns as
`'identifier'` rather than `'material_text'`. Distinct series codes then trigger a hard
`strict_conflict` veto even when the surrounding descriptions share boilerplate specs:

```sql
CREATE TEMP TABLE guide_dedupe_materials(id INTEGER, description VARCHAR, series VARCHAR, language VARCHAR);
INSERT INTO guide_dedupe_materials VALUES
    (1, 'Kreiselpumpe DN50 PN16 200 mm 1.4404 Ethylen-Propylen-Dien-Kautschuk', 'QUERNA', 'DE'),
    (2, 'KREISELPUMPE DN50 PN16 200mm 1.4404 EPDM', 'QUERNA', 'DE'),
    (3, 'Kreiselpumpe DN50 PN16 200 mm 1.4404 EPDM', 'ZEFYRA', 'DE');
SELECT m.id, m.series, c.cluster_id, c.cluster_size, c.vetoed_count
FROM guide_dedupe_materials m
JOIN text_dedupe_clusters('guide_dedupe_materials', 'id',
    ['description', 'series'],
    kinds := MAP {'description': 'material_text', 'series': 'identifier'},
    block_by := ['language']) c
  ON m.id = c.id
ORDER BY m.id;
```

### Tiered ANN retrieval for large blocks (DuckDB 2.0+)

Leave `retrieval := 'auto'` unless benchmarking a specific backend:

- Blocks up to `2,048` rows (and all blocks on DuckDB `< 2.0`) use bit-exact AVX2 scanning
  (`CatalogueDotScore`).
- Blocks exceeding `2,048` rows on DuckDB `2.0+` probe `duckdb_extensions()` and try locally
  installed `duckir`, then locally installed `vss`, before falling back to Exact AVX2
  (automatically skipping `duckir` on zero-variance blocks where all vectors are identical).

To enable ANN acceleration on large blocks without changing your dedupe queries, install one of
the backends once in your environment:

```sql no-run
INSTALL duckir FROM community;
LOAD duckir;
-- or, as secondary ANN backend:
INSTALL vss;
LOAD vss;
```

`retrieval := 'auto'` never triggers a network `INSTALL` on its own. Regardless of retrieval
backend, every candidate pair is scored deterministically by the C++ pair kernel.

### Operational invariants, auditing, and known limits

- **Schema and blocking discipline:** choose a stable unique non-NULL ID and at least two ordinary
  mapped fields (pass explicit `kinds := MAP {...}` when headers or samples cannot identify fields
  reliably). Block only on values duplicates *must* share: block keys compare literally as binary
  bytes (`NULL` matches `NULL`), so an over-tight block silently drops recall. Oversized strict
  groups (> `max_strict_group`, maximum `1000`) are skipped and counted in
  `strict_groups_skipped_count`.
- **Audit borderline edges and transitive chains with `output := 'pairs'`:** connected components
  are transitive, so endpoints of a chain can disagree even though every edge passed; `best_match_id`
  is an accepted incident neighbour, not necessarily representative of the whole component.
  `veto_reason` reports conflicts from *either* scoring orientation even when the displayed score
  exceeds `threshold`. For unexplained singletons, compare `candidate_count` (zero candidates =
  blocking/recall gap) against `abstained_count`, `vetoed_count`, and `below_threshold_count`.
- **Where the frozen defaults excel — and where blind `heldout9` failed:** on the blind `heldout9`
  confirmation suite (`block_k = 20`, `threshold = 0.93`), the frozen defaults **failed the
  overall gate** (`P = 0.6965`, `R = 0.9193`). EN/DE vendors (`P = 1.00`, `R = 0.95–0.97`) and EN
  customers (`P = 1.00`, `R = 0.91`) pass all floors, while two regimes fail and require explicit
  mitigation:
  1. `materials_EN` (`P = 0.4353`, `R = 1.00`) and `materials_DE` (`P = 0.4748`, `R = 1.00`)
     over-merged distinct items sharing a `family` and `series` but differing in dimensions,
     grades, or seals into components up to 35 rows → map distinguishing spec/series codes as
     `'identifier'` and audit borderline merges via `output := 'pairs'`.
  2. `customers_DE` (`P = 1.00`, `R = 0.6891`) lost recall due to `2,634` strict-field abstentions
     across `AT`/`CH`/`DE` (splitting even identical-IBAN/email pairs, vs. `0` abstentions in the
     other five cohorts) → inspect `abstained_count` and `output := 'pairs'` when auditing German
     customer singletons.
- **Strict-only vs. fuzzy provisioning:** strict-only workloads never load an embedding model;
  empty fuzzy cells can still generate candidates through valid strict fields. Optional remote
  `anofox-decide` inference is confined to type inference (`use_decide := true, allow_remote := true`).
- **Binary ID ordering and size cap:** `VARCHAR` IDs order by raw binary bytes regardless of
  declared collation — for example, `NOCASE` IDs `'B'` and `'a'` yield canonical pair `('B', 'a')`
  and cluster ID `'B'` even if a collated SQL comparison disagrees. `VARCHAR` IDs are capped at
  1,048,576 bytes (`VARCHAR id exceeds maximum 1048576 bytes`).

See [Local text models: Typed record deduplication](../api/12-text.md#typed-record-deduplication)
for the complete signature, output schemas, and an offline strict-only example.

---

## Related extensions

- **anofox-similarity:** MinHash/LSH, Weisfeiler–Lehman kernels, score calibration, `cluster_matches`
  for clustering externally scored pairs, and `parse_quantity` for structured numeric/unit parsing.
  Its hash-based `embed_text` placeholder is unrelated to `text_embed` vectors here; do not compare
  them.
- **anofox-decide:** local zero-shot classification used by `profile_semantic_types` and
  `semantic_check`.
- **anofox-tabfm:** tabular foundation-model imputation (`tabfm_impute`) for structured numeric and
  categorical columns.
