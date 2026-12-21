# Typed record deduplication design

1. Scope and authority

Design only, lane G, 2026-12-17, based on main 942982b. This supersedes the
old cross-encoder design. No implementation or quality result is claimed.
Granite proposes candidates; the existing typed record rules score them.
No BGE, reranker, new model, or dedupe-specific scoring weights are introduced.
The separately owned blind heldout9 lane receives only section 10 of this design.

2. SQL contract and validation

Proposed signature (not executable yet):

```text
text_dedupe_clusters(table_name VARCHAR, id_column VARCHAR, columns VARCHAR[],
  kinds MAP(VARCHAR,VARCHAR) := MAP {}, region VARCHAR := NULL,
  truncate BOOLEAN := true, sample_size BIGINT := 200,
  use_decide BOOLEAN := false, decide_model VARCHAR := NULL,
  allow_remote BOOLEAN := false, block_by VARCHAR[] := [],
  block_k BIGINT := 10, max_strict_group BIGINT := 1000, threshold DOUBLE := NULL, output VARCHAR := 'clusters')
```

First three arguments are positional; subsequent arguments are named constants.
Register canonical `anofox_tab_text_dedupe_clusters` and alias through
`RegisterTableFunctionWithAlias`, preserving bind_replace and descriptions.
NULL threshold selects the future frozen typed-record default, not zero. Its
numeric value cannot honestly be chosen in this design phase. Before freeze,
NULL threshold raises `text_dedupe_clusters: threshold default not frozen yet`.
Unlike catalogue min_score=NULL, this never means no rejection. No release until
section 9 freezes it. block_k=10 is the proposed default, subject to that freeze.

Reuse relation resolution, quoting, native serialization, kind validation and
option validation from text_match_records with the caller prefix
`text_dedupe_clusters: `. Mapped lists contain 1–64 distinct resolved columns;
kinds keys name the supplied columns, with the same case rules as records.
Supported kinds are auto, email, phone, vat, iban, number, date, money,
identifier, person_name, company_name, address, material_text, free_text, kind.
Native precedence, numeric identifier warnings and KIND scalar restriction are
unchanged. ID and block columns may also be mapped, but are never implicitly
added to the scoring fields. No input columns are copied to the output.

Shared diagnostic suffixes remain exact: `column lists cannot be NULL`,
`empty column name`, `expected 1 to 64 mapped columns`, `kinds cannot be NULL`,
`NULL flag <name>`, `sample_size <value> must be between 20 and 10000`,
`unused decide options; allow_remote/decide_model require use_decide := true`,
`unused decide options; all mapped kinds are fixed by native types, headers or overrides`,
and `unknown region '<value>'; use a supported phone region code`.
Reuse existing unknown-kind, native-contradiction, duplicate-column and
missing-column diagnostics with this caller prefix. Missing/remote decide
validation also uses the shared caller-aware resolver; remote permission does
not imply deterministic remote results.

New diagnostics, after the same prefix:

- `id column '<name>' has type <T>; expected integer, decimal, date/time, UUID or VARCHAR`: allow integer, decimal, date/time,
  UUID and VARCHAR IDs with ANY declared collation; reject floating, nested and other types.
- `VARCHAR id exceeds maximum 1048576 bytes` *(approved by the owner)*: bound VARCHAR IDs to at most 1 MiB (1,048,576 bytes) so prepared row staging and ID-cache reservations stay within the workspace budget.
- `duplicate id <SQL literal> in column '<name>'` or `NULL id in column '<name>'`: execution check before inference, even
  for rows without text. Compare VARCHAR IDs by binary value.
- `block_by cannot be NULL`; `expected 0 to 64 block columns`; duplicate,
  empty and missing block names use the shared column errors.
- `block column '<name>' has type <T>; expected integer, decimal, date/time, UUID or VARCHAR`: use the ID type allowlist.
- `block_k <value> must be between 1 and 1000`: includes NULL.
- `threshold <value> must be finite and between 0 and 1`: NaN/infinity/out of range;
  NULL is explicitly allowed.
- `output <value> must be 'clusters' or 'pairs'`: includes NULL; exact lowercase values.

Also reject fewer than two non-KIND mapped columns at binding with
`text_dedupe_clusters: expected at least 2 non-KIND mapped columns; record scoring needs two usable ordinary fields`.
KIND is resolved by explicit overrides/header at binding. Validate
`max_strict_group <value> must be between 2 and 1000`, including NULL;
1000 is a hard resource ceiling. All string ID and block comparisons use bytes,
regardless of declared collation. block_k means neighbours per row within a block.

DuckDB handles incompatible argument types, unknown named arguments and
nonconstant arguments as binder errors. Model/resource errors propagate;
row data problems keep record statuses. region NULL uses the phone setting;
decide_model NULL uses the shared decide resolution. Other NULL options fail.

3. One source, one type plan, symmetric scoring

Materialize the caller's source once. Infer each mapped kind once over all
source rows, before blocking: the exact text_match_types plan with left=right=
columns. DISTINCT sampling makes duplicating the values on the two sides
irrelevant. Use the existing hash/value ordering, sample limits, headers,
native precedence, overrides and optional decide. Never infer on candidate
pairs, where neighbour frequency would bias sampling.

Extract a shared internal interface for type plans, field preparation and formulas
from records/scalar matching, with an injectable embedding provider. Dedupe owns
a C++ pair kernel; it does not execute the record SQL aggregate or scalar embedding
path. Precompute per-row per-field validator outputs, normalized values, libpostal
attributes and kind-specific embedding texts once in spillable prepared storage.
Use dense int64 ordinals ordered by block tuple/typed ID for pair and union state;
map back to typed IDs only at output. Material embeddings use
material_v3::Measures(ReferenceFold(text)), not raw text
(src/anofox_text_match.cpp:885). Cache keys include this transform and kind.

Aggregate serially in column ord order in the pair kernel. Preserve record status
precedence, weights, counts and evidence. The existing SQL sum at
src/anofox_text_match_records.cpp:331 and bucketed scalar embedding at
src/anofox_text_match.cpp:879–909 cannot promise bit parity. Formula-level parity
with text_match_records requires equal statuses/counts/vetoes and absolute score
difference <=1e-5 on the parity suite; this is a required measured tolerance,
not an assumed result. Identical injected vectors must give identical field formulas;
aggregate tests allow 1e-12 against the SQL reference. Threshold-near decisions
can differ between callers. Freeze threshold against dedupe's OWN scores only.
Establish parity fixtures before extraction, then run them against both callers.

Decision: evaluate both orientations and use max(record_score(a,b),
record_score(b,a)) only when both statuses are ok. This is invariant under
exchange without assuming that all host lexical routines or error precedence
are symmetric. Do not average or independently maximize individual fields.
The winning orientation supplies diagnostics; ties choose a→b. If either
orientation abstains, choose that orientation's result (a→b on a tie), retain
its NULL score and do not form an edge. Expose the chosen orientation.

An edge requires both statuses ok, a finite score >= threshold, no
record_strict_conflicts in either orientation, and no kind_conflict evidence
in either orientation. Missing, insufficient, invalid, ambiguous, unavailable
and too_long never form edges. The veto is an edge predicate, not a rewrite
of record_score: the current record weighted mean can remain positive with
a zero-valued conflicting field. Material code penalties remain penalties;
only conflicts classified by the shared strict-conflict count are vetoes.
Even threshold=0 cannot bypass a veto. Union-find connects eligible edges;
there is no complete-link or cluster-wide veto. Consequently endpoints of a
chain can disagree despite individually valid intermediate edges.

4. Candidates and blocking

Embed only resolved fuzzy fields: person_name, company_name, address,
material_text, free_text, in columns order. Skip NULL and whitespace-only
parts using the record trim rule; join retained original strings with ` | `,
without headers. Before any concatenation, apply InputStatus per part:
invalid UTF-8 is invalid; >65,536 bytes is too_long even with truncate=true
(src/anofox_text_match.cpp:746–750). Skip those parts for retrieval, preserving
their scorer statuses; valid neighbouring parts still contribute. If the joined
valid parts exceed embedding limits, truncate=true uses the shared UTF-8-safe
byte/token truncation; truncate=false omits that retrieval vector. No malformed
cell reaches the tokenizer. This representation only retrieves candidates; fields are
always scored separately. All-empty or unresolved-only rows have no retrieval
vector. Use Granite passage embeddings on both sides, pinned revision and
768 dimensions. Dedupe pins Granite explicitly rather than inheriting an E5
setting. Typed fuzzy scoring uses the same pinned runtime. Reuse existing
provisioning policy; no additional model download is required. With truncate
false, an overlength concatenation has no retrieval vector, logs a count and
can still enter via strict equality; field statuses remain the scorer's.

Each block is the tuple of block_by values, with IS NOT DISTINCT FROM semantics:
NULL equals NULL, including a shared all-NULL block. Strings use binary equality;
there is no normalization or wildcard. Empty block_by means one global block.
Candidate retrieval uses a tiered backend controlled by `retrieval VARCHAR := 'auto'`
(`'auto'`, `'exact'`, `'duckir'`, `'vss'`) with `ANN_BLOCK_THRESHOLD = 2048`:

- Under `'exact'` (or under `'auto'` when `block_size <= 2048` or DuckDB `< 2.0`),
  Exact AVX2 (`ForEachExactCandidate`) scans flat contiguous query/candidate tiles
  using `CatalogueDotScore` (8-lane AVX multiply + double widening with finite
  checks, compiled under `-fno-fast-math -ffp-contract=off`), finding top
  `min(block_k, eligible peers)` excluding self with ties broken by ascending
  typed ID.
- Under `'auto'` on DuckDB `2.0+` when `block_size > 2048`, retrieval tries
  local-only `duckir` (`DUCKIR_VSS` index with `metric = 'cosine'`) first, then
  local-only `vss` (`HNSW` index with `metric = 'cosine'`), falling back to
  Exact AVX2 only if neither extension is installed locally or on non-interruption
  failure. Local-only loading probes `duckdb_extensions()` (`installed`, `loaded`)
  on a sibling connection before issuing `LOAD`, guaranteeing zero network `INSTALL`
  and never mutating global settings. Cancellation (`InterruptException`) propagates
  immediately and never triggers fallback across backends. Explicit `'duckir'` or
  `'vss'` requires DuckDB `2.0+` (else `BinderException`) and locally installed
  extensions (else `InvalidInputException`). To guard against upstream `duckir`
  `skmeans` segfaults on zero-variance (`all_identical`) hubs, `RunIndexJoinCandidates`
  detects blocks where all non-empty retrieval vectors are identical before
  invoking `DUCKIR_VSS`: under `'auto'` it falls back to `vss` -> Exact AVX2,
  and under explicit `'duckir'` it raises `InvalidInputException`.
- ANN index-join retrieval inserts only non-empty retrieval vectors into a
  private `temp.main.__anofox_dedupe_vecs (oid UBIGINT, v FLOAT[D])` table on
  the sibling connection (compatible with `READ_ONLY` main databases), builds the
  cosine index, and streams a `LATERAL` kNN query (`LIMIT block_k + 1` with
  `WHERE q.oid != n.oid` outside `LATERAL` to preserve index-join pushdown).
- Both directed lists are unioned and canonicalized `a < b`. Regardless of
  retrieval backend, all candidate pairs are scored deterministically by the C++
  pair kernel and clustered via deterministic union-find (`smallest ID` root).

Also add every within-block pair sharing a valid normalized nonempty value in
the SAME mapped vat, iban, email or identifier column. Reuse scalar validators
and normalizers; no equality on invalid raw values, no cross-column equality.
These candidates are not automatic edges and do not consume k. They rescue
strict-only rows but still need two usable ordinary fields. Do not add phone,
number, date, money or KIND equality candidates. Strict groups of size <=max_strict_group are enumerated lazily. Larger groups
are skipped entirely for that column/value/block (not truncated and not errors).
Embedding or another eligible strict group can still propose those pairs.
Trace the column, block ordinal, group size and configured limit, without raw
values; summarize skipped groups, memberships and omitted pair counts. Increment
strict_groups_skipped_count for every affected row. This loss is explicit.

Normalizer audit: identifier normalization accepts `0`, `N/A` and `-` unchanged
(src/anofox_text_match.cpp:331–359); it normalizes Unicode/UUID case but has no
placeholder blacklist. VAT requires country splitting, syntax and checksum
(src/anofox_text_match.cpp:382–387; src/anofox_vat_country.cpp:123), so these three
placeholders are rejected. Email validation and IBAN validation also reject them
(src/anofox_text_match.cpp:363–368 and :389–394). Do not invent a dedupe-only
blacklist that changes typed semantics; the group limit bounds this hazard.

Embed unique retrieval texts once (subject to bounded-cache eviction). Retain
per-row candidates; identical text is not an extra all-pairs source. Report groups
larger than block_k, where ID tie-breaking produces hubs and crowds out neighbours.
Measure this recall slice during selection; no equality expansion in this version.

5. Output and chaining

Clusters mode returns exactly `id` (input ID type), `cluster_id` (same type),
`cluster_size BIGINT`, `best_match_id` (same type), `best_score DOUBLE`,
`candidate_count BIGINT`, `abstained_count BIGINT`, `vetoed_count BIGINT`,
`below_threshold_count BIGINT`, `strict_groups_skipped_count BIGINT`,
`retrieval_invalid_parts BIGINT`, `retrieval_too_long_parts BIGINT`,
`score_method VARCHAR` (constant `typed_records`), `threshold DOUBLE`.
Every row appears once. cluster_id is the smallest binary/typed ordered ID
in the component. best_match_id is the highest-scored incident accepted edge,
ties by smallest peer ID, not an unscored transitive neighbour. Singletons,
including wholly NULL records, have size 1, cluster_id=id and NULL best fields.
A row with NULL fuzzy text can still join via valid strict candidates.

Pairs mode returns a and b (original ID type, a<b), followed by every record
output except record_pair_id: record_score DOUBLE, record_status VARCHAR,
record_coverage DOUBLE, record_compared_columns BIGINT,
record_total_columns BIGINT, record_missing_columns BIGINT,
record_invalid_columns BIGINT, record_ambiguous_columns BIGINT,
record_unavailable_columns BIGINT, record_too_long_columns BIGINT,
record_strict_conflicts BIGINT, record_fields (identical STRUCT[] schema).
Then `veto_reason VARCHAR`, `veto_orientation VARCHAR`, `score_orientation VARCHAR` (a_to_b/b_to_a), `candidate_sources VARCHAR[]`
(sorted subset of embedding/strict), `is_edge BOOLEAN`, `threshold DOUBLE`,
`score_method VARCHAR`. Diagnostics use winning orientation, including
truncated_a/b. Return all candidates, rejected and abstaining included; no
self-pairs, no synthetic singleton pairs, no transitive closure rows.
veto_reason is NULL or a fixed-order semicolon-separated set of
strict_conflict/kind_conflict from BOTH orientations. veto_orientation is NULL,
a_to_b, b_to_a or both. These expose vetoes hidden by winning diagnostics.
For a new threshold t, edge = record_status='ok' AND finite(record_score)
AND record_score>=t AND veto_reason IS NULL. No external cluster_matches
compatibility is promised; tabular is self-contained.
Counters count unique incident candidates, not orientations. Classify them in
exclusive order: abstention, veto, below threshold, accepted. Skipped-group and
bad-part counters are separate. candidate_count=0 explains no-candidate singletons.
Pairs can occupy tens of GB with millions of candidates and 64 field structs;
output spills, and consumers should project fields they need. No include_fields
option in v1; projection is not a promise to avoid diagnostic computation.

Join back using typed IDs (proposed syntax, not currently executable):

```text
SELECT v.*, c.cluster_id, c.cluster_size
FROM vendors v JOIN text_dedupe_clusters('vendors','id',['name','street','city'],
  block_by := ['country']) c ON v.id = c.id;
```

Empty input gives no rows in either mode. Explicit ORDER BY is required for
SQL presentation order; content and identifiers are invariant.

Trace one warning per component >50: cluster_id, size, accepted edge count,
threshold and a chaining warning; never log field text. Summaries include
candidate counts by source, status/veto counts, largest block, phase timing
and truncation counts. Trace level/cache settings cannot change results.

6. Execution and invariance

Use bind_replace like semantic_check and records, with internal operators for
retrieval and union-find. Scans execute in the caller transaction, including
TEMP tables, views, attached databases and uncommitted changes. Bind only
resolves schema/settings; prepared executions rebuild rows and types in their
current snapshot. No second connection or inference during binding.

Sort source by block tuple and typed ID; sort candidates by (a,b). Fix field
aggregation order in the C++ kernel. Submit singleton, uncoalesced forwards
concurrently using catalogue EmbedTexts scheduling
(src/anofox_text_catalogue_storage.inc:339–363). Fix intra-op threads to one
per executor; executor count is min(8, caller threads). This is concurrent
inference, not globally serial inference. Do not consume shared embeddings
from coalesced or differently padded execution. Query-local vector cache keys
include revision, role, kind/transform, text, truncation and singleton mode.
Reuse weights, not incompatible cached vectors. Parallel host work retains a
fixed dot-product reduction order (`CatalogueDotScore` over flat contiguous
query/candidate tiles with `-fno-fast-math -ffp-contract=off`) and serial ord
aggregation per pair. Canonical batching is a later separately gated optimization
requiring a new freeze.

Decide runs only during type inference. The shared resolver/wrapper introduces
no timeout (src/anofox_profile.cpp:1202–1211); the installed decide provider's
own timeout and interruption policy applies. No bounded remote latency is promised.

Gate bit-equal vectors, scores and outputs across executor counts 1/2/4/8, row orders, threads and cold/warm/disabled
caches on the same platform/model for `retrieval := 'exact'` and blocks `<= 2048`
under `retrieval := 'auto'`. Blocks `> 2048` under `'duckir'` or `'vss'` use
approximate kNN candidate generation followed by exact deterministic pair scoring
and union-find. Cross-platform floating parity is reported separately.
use_decide=true only has this guarantee with reproducible pinned provider outputs;
remote provider drift is outside it. Default gates use false.

7. Scale and benchmarks

Exact blocked kNN costs O(sum n_block² * 768), with O(n_block*768+n_block*k)
logical storage, never an n² similarity matrix; for blocks `> 2048` rows on
DuckDB `2.0+`, tiered ANN retrieval (`duckir` -> `vss`) replaces the quadratic
scan with an HNSW/DUCKIR_VSS index join over `temp.main.__anofox_dedupe_vecs`
while preserving Exact AVX2 as a fallback. Resident storage is bounded below.
Process one block and bounded query/candidate tiles at a time. 100k vectors alone are about 293 MiB FP32;
a 100k-by-100k matrix would be about 37 GiB and is forbidden. Store source,
candidates and pair outputs in spillable DuckDB collections; external sort/
deduplicate candidates. Keep union-find, counters and best-edge state in buffer-managed arrays; strict equality groups stream pairs. Account strings, model/executor
memory and diagnostics separately from the vector budget.

Target completion for 100k rows in one block on 16 GB RAM, memory_limit 8 GB,
with peak RSS below 14 GB; this is a measured acceptance target, not a claim
of interactive latency. Reuse catalogue workspace/block/interrupt concepts.
One execution reservation under DuckDB memory_limit accounts for retrieval vectors,
prepared fields, ordinal arrays, cache keys/vectors and scratch; no untracked STL
cache. Buffer-managed vector/prepared stores spill to temp_directory. Cache gets
at most 128 MiB (including key/object overhead); eviction recomputes deterministic
singletons or reloads spilled vectors. Scratch is separate, at most 256 MiB.
Use up to 1024 query vectors against streamed 4096-candidate-vector tiles,
with per-query top-k heaps and no full-block similarity tile. Shrink query tiles
when k/heaps exceed the reservation. When a block does not fit, reread spilled
candidate tiles for each query tile; never load the whole block into RAM.
DuckDB temp-space exhaustion fails normally with its actionable resource error.
Bound scratch to 256 MiB or available memory, whichever is smaller; fail with
`text_dedupe_clusters: insufficient memory for dedupe workspace` if even the
minimum tile cannot be allocated. Check interrupts between embeddings, tiles,
strict-group pair batches and scoring/union batches (at most 1024 pairs).
Cancel without partial results or persistent state. A running singleton forward
may need to finish before cancellation; measure worst-case 512-token forwards,
postal preparation and spill I/O. Target p99 cancellation <=5 seconds locally;
report provider-controlled decide latency separately.

bench/text/dedupe/ will hold commands, machine/compiler/DuckDB/model revisions,
input hashes and JSON results for 1k/10k/100k rows, skewed and balanced blocks,
strict hot keys, long/NULL fields, both outputs and cold/warm caches. Measure
RSS, allocator/spill bytes, disk usage, wall/CPU time per phase, embeddings/sec,
dot products/sec, unique candidates, scorer calls, accepted edges, recall of
retrieval versus final membership, cancellation latency and repeatability.
Before freeze run singleton throughput microbenchmarks at 16/64/256 tokens
and executor counts 1/2/4/8, with bit-equality checks. Include distinct 64-field
rows, identical-text hubs and 100k rows sharing a strict placeholder. Hot-key
resource gate: no candidates from an oversized group, exact skip counters,
RSS below 14 GB and cancellation target met. Set elapsed-time and temp-disk
acceptance budgets from measured 100k runs in gates.json before the blind run;
no unmeasured runtime SLA is claimed.

8. Spent development data and selection

Only dev v3 0ee60b3, heldout6 44c24e0, heldout7 123baaa and heldout8 89ac2d3
are development inputs. Preserve originals. Use their entity/case ledgers,
customer records, vendor truth, material keys and generators in tools/text_fixtures/;
do not treat pair labels alone as equivalence classes. Existing generators
mostly build two-variant positives and selected negatives, so simply taking
a transitive closure of those pairs is not a cluster benchmark.

Build derived dedupe_dev datasets with entity provenance and audited identity.
Reuse spent canonical records and spent perturbation rules to make 3–8 variants
per selected entity, plus pairs, singletons and a few 51–100-row stress groups.
Use staged perturbations to create chain challenges without conditioning on
scorer output. Keep shared-address persons, company neighbours and product
family/series siblings distinct. Keep multiple typed fields; do not add a
synthetic perfect identifier as a scoring shortcut. Retain NULLs, changed
contact details and conflicting KIND controls. Include EN/DE separately and
mixed-language entities report-only. Blocking keys are observable country/site
fields, never entity labels; include NULL keys and deliberately inconsistent
keys as report-only blocking-loss controls. Record every source entity,
transformation, seed and output hash. Audit contradictory labels manually.

Train/develop on dev v3 + heldout6; select on rebuilt heldout7; confirm on rebuilt
heldout8. Group all variants and related source families together, remove any
cross-partition overlapping entities/templates found by ledger audit. These
are all spent splits: confirmation is not a new blind claim. No nested tuning.
On train debug transformations and correctness; on validation sweep threshold
0.50 through 1.00 in 0.01 steps and k in {5,10,20,50}. Under Selection v1,
configurations were required to meet section 9 floors globally and in EN/DE,
maximizing minimum language recall, then precision, then smaller k, then higher
threshold. That rule selected (k=50, t=0.89), which passed overall/EN/DE on
heldout7 with thin DE precision (0.9506) and failed heldout8 materials. Under
Selection v2 (using spent `dev v3 + heldout6 + heldout7` only; heldout8 never
used for tuning), configurations must meet `P >= 0.95` and `R >= 0.85` globally,
in EN and DE, AND on every core cohort unit (`customers`/`vendors`/`materials` ×
`EN`/`DE`), and maximize normalized worst-floor margin
`min((P - 0.95)/0.05, (R - 0.85)/0.15)` across all checked slices, with a
`0.001` margin band favoring smaller `block_k`, then higher margin, then higher
`threshold`. Do not relax floors or touch heldout9 to make selection succeed.

9. Freeze and gates

Status 2026-12-19 (Selection v1): section 8 selection on rebuilt heldout7 chose
block_k 50 at threshold 0.89 (24 of 204 configurations passed; DE precision
0.9506 with a bootstrap interval of [0.947, 0.984]). The single confirmation on
rebuilt heldout8 FAILED: overall precision 0.930 (EN 0.924, DE 0.935), recall
0.992. Customers and vendors passed; materials did not (precision 0.70–0.72),
because many heldout8 surfaces omit the series token and different equipment
families with identical attributes merge. heldout8 is spent and remained
untouched for Selection v2.

Status 2026-12-20 (Selection v2 & Parameter Freeze): applying the Selection v2
per-cohort floor guard and normalized worst-floor margin rule on the spent
`select` (`heldout7`) grid yields 12 passing configurations out of 204 and
selects **`block_k = 20`, `threshold = 0.93`** (`worst_floor_margin = 0.294336`,
within the `0.001` band of `k = 50, t = 0.93` at `0.294773`). At `(20, 0.93)`,
overall P = 0.9785 / R = 0.9702, EN P = 0.9898 / R = 0.9806, DE P = 0.9699 /
R = 0.9623 (DE entity-bootstrap 95% precision [0.958, 1.0], recall [0.930, 0.992]),
and all six core cohorts pass: customers EN 1.000/0.978, customers DE 0.966/0.989,
vendors EN 0.980/0.976, vendors DE 0.965/0.924, materials EN 1.000/1.000,
materials DE 1.000/1.000. Frozen defaults: `block_k = 20`, `threshold = 0.93`,
`retrieval = 'auto'`, `ann_block_threshold = 2048`, `max_strict_group = 1000`.
Details: `bench/text/dedupe/selection/REPORT.md`.

Before blind generation or scoring, the owner commits `bench/text/gates.json`
containing numeric threshold (`0.93`), chosen default `block_k` (`20`),
`retrieval_default` (`'auto'`), `ann_block_threshold` (`2048`),
candidate/normalization/scoring versions, model hashes, source hashes, selection
grid/results, execution populations/mappings/block arguments,
`max_strict_group`, 100k benchmark budgets (`*_seconds` / `*_bytes`), and
metric implementation hash. This lane never commits to `heldout9`. The freeze
commit SHA is handed to the blind lane.

Freeze six separate core executions, one per cohort, with exact row lists,
column/kind mappings, blocking arguments and settings in gates.json. Filter
report-only rows BEFORE clustering. Report-only cohorts each execute separately
and NEVER share execution with core rows. Project language/challenge slices
from components of their parent execution; do not recluster a slice. Pool TP/FP/FN
across the six core executions for overall gates; no cross-execution pairs enter
the denominator. Record this population rule and metric hash in the freeze.

Compute unordered pair precision TP/(TP+FP) and recall TP/(TP+FN) over FINAL
cluster membership, using contingency counts choose(n,2), not only accepted
edges or retrieved pairs. Truth spans the entire cohort including pairs missed
by blocking. Floors remain precision >=0.95 and recall >=0.85 overall and
separately for EN and DE. Language slices include pairs whose two rows have
that language; mixed pairs are reported separately. Zero denominator is
undefined and fails a required gate, never silently perfect. Publish counts,
entity-bootstrap uncertainty and macro cohort summaries alongside micro gates.
Exact row-order, thread and cache invariance are additional hard gates.

Report-only slices: cross-language, source/cohort, size, chains, >50, NULLs,
strict-only, absent postal assets, changed contact values, KIND conflicts,
blocking loss and each hard-negative family. Benchmark resource targets are
separate from quality gates. heldout9 runs once on frozen artifacts; a failure
is reported, with no retuning or repeat blind claim on that set.

10. Specification for the separate blind heldout9 lane

Generate new records with ground-truth entities first, then variants and
negative neighbourhoods, independently of implementation/scoring. Six core
cohorts: customers, vendors and materials, each EN and DE. Per cohort use
100 singleton entities, 80 pairs, 60 triples, 30 groups of five, 10 groups of
ten: 280 entities and 690 rows; total 4,140 core rows. At least one quarter of
non-singleton entities should have staged chain-shaped variations. Include
at least 30 hard-negative entity neighbourhoods per cohort: shared addresses
and different units/persons; near-duplicate companies and legal suffixes;
product family/series, dimensions and spare-versus-finished distinctions.
Keep enough independently useful typed attributes for record matching.

Separate report-only cohorts: 30 mixed-language entities of size 4 (120 rows),
10 groups of 60 (600 rows), and 120 NULL/invalid/changed-contact/blocking-loss
controls with explicit truth. Total 4,980 rows. No scoring-driven filtering.
Block on observable fields; include all-NULL blocks and common-key skew.
Blind lane chooses fresh seeds, vocabulary, source entities and transformations;
this lane neither authors examples nor inspects any generated heldout9 file.

Deliver test/data/text/dedupe_heldout9/ with cohort records CSVs, truth.csv
(row_id, entity_id), metadata.csv (language, cohort, challenge, report_only),
blocks.csv, exclusions.csv, manifest.json, data-card.md and checksums.
Keep ground truth inaccessible to the development lane until the single run.
Generator, environment lock and regeneration instructions live in the blind
lane's tools/text_fixtures/heldout9/. Manifest pins freeze commit, generator
commit, seeds, licenses, source hashes, row counts and schema.

Audit disjointness against ALL earlier split ledgers, not just the four spent
inputs: entity/source IDs, customer/address identities, company roots/LEIs,
material IDs/families, normalized surfaces, template fingerprints and seeds.
Avoid mere suffix changes to earlier authored entities. Document unavoidable
common generic vocabulary separately. Fail generation on identity leakage or
contradictory truth; blind generator checks use no extension scores. Validate
cluster distribution, multilingual counts and negative neighbourhoods before
the one evaluation, without sending records to this lane.

11. Later implementation and documentation phases

First add failing SQL tests for signature/errors, aliases, ID types, duplicates,
empty/NULL rows, block NULLs, strict candidates, both outputs, transactions,
prepared execution and quoted names. Add scorer parity fixtures with explicit
kinds, auto inference and stub decide; cover all statuses, strict/KIND vetoes,
threshold equality, direction selection and chains. C++ tests use injected
vectors/scorer results for exact kNN ties, bidirectional candidate union,
strict-group enumeration, union-find minima, best incident edges, spills,
interrupts and deterministic scheduling. Do not require downloaded models for
these logic tests. Real pinned Granite integration tests cover cache/batch
invariance and typed fuzzy parity on both supported DuckDB versions.

Write an independent Python reference with uv: enumerate all unordered pairs
for small labelled partitions and cross-check contingency metrics; test false
merges, splits, singleton-only undefined denominators and language slicing. Add the bridge-row reference case: core A and B have
different truth entities, report-only X has edges A–X and X–B. Filtering X before
separate execution leaves A/B unmerged; projecting X away AFTER joint clustering
retains a false merge. Assert the frozen prefilter execution policy.

Add red/green coverage for fewer than two non-KIND fields, actionable errors,
collated IDs compared by bytes, pre-freeze NULL threshold, strict groups at and
above the limit, placeholders, skipped counters, losing-orientation-only veto,
and non-associating 64-field sums across threads. Retrieval guard tests include
valid+invalid UTF-8 fields, >65,536-byte field with truncate=true, and an oversized
concatenation of individually valid fields. Test maximum-width distinct inputs
under spill/cache eviction, and identical-text hubs.
Then implement to green, run targeted suites and ninja release, and measure
spent-data selection and scale. Never add heldout9 tests during development.

Before shipping update README feature/privacy/examples, docs/api/12-text.md,
00-conventions named parameters/transaction table, configuration references
where affected, text-cleansing guide and the text skill. Document typed-record
scoring, no cross-encoder, defaults, exact schemas, NULL blocking and chaining.
Run GEN=ninja make release, make check-docs and make check-plugin; record their
results. This design contains no runnable future SQL fences and makes no
current API change, so build/model evaluation is deferred to implementation.

12. Open owner questions

No unresolved owner decisions. Cohort isolation, self-contained pairs, concurrent
singletons and strict-group skipping are settled above. Remaining measurement
questions: threshold/final k; 100k elapsed-time and temp-disk budgets; measured
1e-5 formula parity and executor bit equality on linux_amd64, osx_arm64 and
windows_amd64. Singleton versus padded-batch equality is not established by code
and is not required for this initial design. Any later batching proposal must
measure it on all platforms and pass invariance gates under a new freeze.
