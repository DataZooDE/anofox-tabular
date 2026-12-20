# Text cleansing workflows

> Five local SQL workflows for messy descriptions, order notes, unknown extracts, missing categories and record deduplication.

Everything below runs inside DuckDB with local models provisioned through
[`text_download_model`](../api/12-text.md#text_download_model). Input text never leaves the machine
unless you explicitly enable remote inference in `profile_semantic_types`. See
[Local text models](../api/12-text.md) for full signatures and [Configuration](../reference/configuration.md#text-models)
for settings.

## 1. Map messy material descriptions to a catalogue

Use [`text_map_to_catalogue`](../api/12-text.md#text_map_to_catalogue) to rank every eligible
catalogue key by embedding cosine similarity plus `0.75 * Tversky` over normalized technical numbers
(DN, PN, dimensions, standards, power/voltage/pressure units, poles and compact codes).

For bilingual EN/DE catalogues, supply **one row per key** joining nonempty `canonical_en` and
`canonical_de` with `' | '`:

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

`min_score := NULL` performs no rejection because no calibrated threshold exists. Review rows with
small `match_score - match_runner_up_score` margins, single-candidate rows (`match_runner_up_id IS NULL`),
and out-of-catalogue samples before choosing a task-specific `min_score`.

## 2. Extract amounts, units and attributes from order notes

Use [`text_extract`](../api/12-text.md#text_extract) to pull structured spans with UTF-8 byte offsets
from free-text EN/DE notes (overlapping 512-token windows, Duden D2 trailing periods attached for listed
written `unit` abbreviations such as `pcs.` and `Stk.`):

```sql
SELECT note,
       text_extract(note, ['quantity', 'unit', 'product', 'material']) AS spans
FROM (VALUES
    ('Please ship 5 pcs. shaft seal FKM 120x135x7 mm.'),
    ('Bestellung: 12 Stk. Edelstahlschrauben M10, Material A4.')
) t(note);
```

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

**`text_extract` vs `postal_parse_address` (libpostal):** use `text_extract` to locate entity spans
inside free-form text (order notes, tickets, emails). Once you have an isolated address string, use
[`postal_parse_address`](../api/02-postal.md) to split it into structured address components
(`road`, `house_number`, `postcode`, `city`, `country`).

## 3. Profile an unknown customer extract

Use [`profile_semantic_types`](../api/10-profiling.md#profile_semantic_types) to classify columns
whose names are unhelpful. Deterministic validators (IBAN, VAT, email, UUID, URL, phone) run first;
remaining VARCHAR columns fall through to local `anofox_decide` classification unless you pass
`use_decide := false`:

```sql
CREATE TEMP TABLE guide_extract(c1 VARCHAR, c2 VARCHAR, c3 VARCHAR);
INSERT INTO guide_extract VALUES
    ('alice@example.com', 'DE136695976', 'DE89370400440532013000'),
    ('bob@example.org',   'DE111111125', 'GB82WEST12345698765432');
SELECT column_name, semantic_type, method, round(share, 2) AS share
FROM profile_semantic_types('guide_extract', use_decide := false)
ORDER BY column_name;
```

Set `use_decide := true` (default) after loading `anofox_decide` with a local model to classify
names, cities, addresses and descriptions. Hosted decide providers are blocked unless you explicitly
pass `allow_remote := true`.

## 4. Impute missing categories with embeddings (kNN vote)

Use [`text_embed`](../api/12-text.md#text_embed) with DuckDB's built-in `array_cosine_similarity`
for simple k-nearest-neighbour label imputation inside SQL:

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

For tabular missing-value imputation over numeric and categorical columns rather than free text, use
`tabfm_impute` from the sibling `anofox-tabfm` extension.

## 5. Deduplicate EN/DE suppliers, vendors and materials

Use [`text_dedupe_clusters`](../api/12-text.md#typed-record-deduplication) to cluster duplicate
records inside a single table with frozen defaults (`block_k = 20`, `threshold = 0.93`,
`retrieval = 'auto'`). Strict fields (`vat`, `iban`, `email`, `identifier`) propose exact
blocking candidates and enforce `strict_conflict` vetoes, while fuzzy fields (`company_name`,
`person_name`, `material_text`, `free_text`) score normalized text and embeddings:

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

For industrial materials and catalog master data, map structured SKU, part-code or equipment
`series` columns as `'identifier'` rather than `'material_text'` so distinct series or model
codes trigger a `strict_conflict` veto even when the surrounding descriptions share boilerplate
specs:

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

On DuckDB `2.0+`, blocks exceeding `2,048` rows under `retrieval := 'auto'` try locally
installed ANN extensions (`duckir`, then `vss`) before falling back to Exact AVX2. To enable
ANN acceleration on large blocks without changing any query, install/load one of them once in
your environment:

```sql no-run
INSTALL duckir FROM community;
LOAD duckir;
-- or, as secondary ANN backend:
INSTALL vss;
LOAD vss;
```

Note that `retrieval := 'auto'` probes `duckdb_extensions()` and never triggers a network
`INSTALL` on its own; blocks `<= 2,048` rows (and all blocks on DuckDB `< 2.0`) always use
deterministic Exact AVX2.

## Related extensions

- **anofox-similarity**: MinHash/LSH, WL kernels, score calibration, `cluster_matches` for clustering
  scored pairs, and `parse_quantity` for structured numeric/unit parsing. Note that its hash-based
  `embed_text` placeholder is unrelated to `text_embed` vectors here; do not compare them.
- **anofox-decide**: local zero-shot classification used by `profile_semantic_types` and
  `semantic_check`.
- **anofox-tabfm**: tabular foundation-model imputation (`tabfm_impute`) for structured columns.

## Typed text matching and deduplication

Use `text_match_score` to compare two values of a known kind, and
`text_match_records` when an existing table already contains candidate pairs.
Use `text_match_types` to inspect inferred kinds. For a single source table,
`text_dedupe_clusters` generates candidates and groups accepted matches into
connected components. It uses typed record formulas and Granite embeddings,
without a cross-encoder. See [the text API](../api/12-text.md#typed-record-deduplication)
for the complete signature, output schemas and an executable join-back example.

Choose a stable unique ID and at least two ordinary mapped fields. Explicit kind
overrides are useful when a header or sample cannot reliably identify the field.
Block only on values that duplicates must share: block strings compare literally
and NULL matches NULL. A blocking mistake can prevent otherwise valid matches.

Use the frozen defaults (`block_k = 20`, `threshold = 0.93`, `retrieval = 'auto'`)
or override `threshold` / `block_k` when your precision/recall trade-off differs.
Inspect `output := 'pairs'` when auditing borderline decisions. `veto_reason`
includes conflicts in either scoring orientation, even if the displayed score is high. Cluster membership is transitive,
so inspect large components for chains. `best_match_id` is an accepted incident
neighbour, not necessarily every row in the component.

Map structured SKU, series or part-code columns as `identifier` when descriptions
share boilerplate technical specs so differing codes enforce a `strict_conflict`
veto. Leave `retrieval := 'auto'` so blocks up to `2,048` rows (and all blocks
on DuckDB `< 2.0`) use bit-exact AVX2 retrieval while larger blocks on DuckDB
`2.0+` try local `duckir` -> `vss` -> Exact AVX2 (skipping `duckir` automatically
on zero-variance blocks where all vectors are identical).

For unexplained singletons, inspect candidate and rejection counters. A zero
candidate count differs from a rejected match. Oversized strict groups are skipped
and reported in `strict_groups_skipped_count`; raising the limit beyond 1000 is
not supported. Empty fuzzy input can still obtain candidates through valid strict
fields. Strict-only workloads do not load an embedding model. Fuzzy workloads
use the shared verified model provisioning policy and local inference; optional
remote decide is confined to type inference and requires explicit permission.

Dedupe orders IDs by their typed value, with VARCHAR IDs ordered by binary bytes,
independently of declared collation. This order defines canonical pairs, component
minima and best-peer ties. For example, NOCASE IDs 'B' and 'a' produce the pair
('B','a') and cluster ID 'B', even though a collated SQL comparison may disagree.
VARCHAR IDs may contain at most 1,048,576 bytes; larger IDs raise
`VARCHAR id exceeds maximum 1048576 bytes`.
