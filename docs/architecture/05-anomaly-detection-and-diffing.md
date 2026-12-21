> **Architecture (Track 2)** · [Previous: Ch. 04 Data Quality & Contract](04-data-quality-and-contract.md) · [Architecture Hub](README.md) · [Next: Ch. 06 Local Text Models & Deduplication](06-local-text-models-and-dedupe.md)

# Chapter 05 — Anomaly Detection, Diffing & Profiling Internals

> **What this chapter covers:** Unsupervised outlier detection, snapshot comparison, and statistical profiling ask fundamentally different things of DuckDB's execution engine. Some algorithms require whole-dataset random-access matrices in C++ memory; others can be lowered completely into native relational plans. This chapter documents the internal algorithms, numerical guards, determinism invariants, and failure modes of **Isolation Forest**, **DBSCAN**, **OutlierTree**, **table/schema diffing**, and **profiling** (including deterministic-first semantic type detection).

---

## 1. Execution Model Boundary: Sibling Materialization vs. `bind_replace`

Before examining individual algorithms, it helps to see the structural fault line that splits these five modules into two execution models (see [Chapter 01 — Extension Architecture](01-extension-architecture.md) for the full comparison):

```mermaid
flowchart LR
    subgraph MAT["Materializing C++ Table Functions (Sibling Connection)"]
        direction TB
        M1["isolation_forest / isolation_forest_mv\ndbscan / dbscan_mv\noutlier_tree"]
        M2["profile_table\nprofile_correlations"]
        M1 & M2 --> SIB["OpenSiblingConnection(context)\nStreamQuery (Submit / SendQuery)\nRejectTempTable + RejectUncommittedChanges"]
    end

    subgraph BR["bind_replace SQL Rewrites (Caller Transaction)"]
        direction TB
        B1["diff_joindiff / diff_hashdiff / diff_schema\nprofile_semantic_types"]
        B2["profile_summary\n(bind-time sibling null count +\nbind_replace subquery)"]
        B1 --> CALLER["ParseSubquery(sql, context)\nRuns in caller's transaction\nSees TEMP tables & uncommitted writes"]
        B2 --> SIB2["Bind-time sibling count\n(RejectTempTable + RejectUncommittedChanges)"]
    end
```

- **Why anomaly detectors materialize on a sibling connection:** Isolation Forest, DBSCAN, and OutlierTree need random access to the complete feature matrix across multiple passes (tree subsampling, neighborhood expansion, recursive conditioning). `src/anofox_metric.cpp` and `src/anofox_outlier_tree.cpp` use Model B ([Chapter 01 — Model B: Native C++ Scans via Sibling Connections](01-extension-architecture.md#model-b-native-c-scans-via-sibling-connections)): they stream rows once via `OpenSiblingConnection` / `StreamQuery` using typed `UnifiedVectorFormat` accessors into one compact in-memory matrix, and therefore fail early on `TEMP` tables or uncommitted writes (`RejectTempTable`, `RejectUncommittedChanges`).
- **Why diffing and semantic profiling use `bind_replace`:** `diff_joindiff`, `diff_hashdiff`, `diff_schema`, and `profile_semantic_types` compile to standard DuckDB SQL returned as a `SubqueryRef`. They execute inside the caller's own transaction (supporting `TEMP` tables, views, and uncommitted rows) and inherit DuckDB's parallel hash joins, out-of-core spilling, and optimizer pushdown.
- **Mixed case (`profile_summary`):** `profile_summary` returns a `bind_replace` subquery for row counts and duplicate detection, but runs `ComputeTotalNulls` on a sibling connection at bind time to avoid duplicating per-column null sums in the outer SQL; consequently it also rejects `TEMP` tables and uncommitted changes.

---

## 2. Isolation Forest (`src/anofox_isolation_forest.cpp`, `src/anofox_metric.cpp`)

### The problem & conceptual model

Distance- and density-based outlier detectors struggle as dimensionality grows: Euclidean distances concentrate, and selecting a radius $\varepsilon$ becomes brittle across columns with different scales. Isolation Forest flips the framing. Instead of modeling normal regions, it measures **how easily a point can be separated from the rest of the sample** by recursive random splits. Anomalies are few and lie away from dense modes, so they isolate in shorter paths on average.

For an ensemble of $T$ trees (`n_trees`, default `100`, range `[1, 500]`), each built on a subsample of size $\psi = \min(\text{sample\_size}, n_{\text{finite}})$ (default `256`, range `[1, 10000]`), tree depth is bounded by:

$$\text{max\_depth} = \lceil \log_2(\psi) \rceil + 1$$

When a point $x$ reaches a leaf at depth $d$ containing $m = \text{leaf\_size}$ training points, its path length adds the expected remaining unsuccessful search depth in a random binary search tree:

$$h(x) = d + c(m), \qquad c(n) = \begin{cases} 0 & n \le 1 \\ 2\left(\ln(n - 1) + \gamma\right) - \dfrac{2(n - 1)}{n} & n > 1 \end{cases}$$

where $\gamma = 0.5772156649$ (Euler–Mascheroni constant) gives an $O(1)$ approximation of the harmonic number $H(n - 1)$ (`IsolationForest::AveragePathLength`). The standard anomaly score normalizes the ensemble average path length $E(h(x))$ against $c(\psi)$:

$$s(x, \psi) = 2^{-E(h(x)) / c(\psi)} \in [0, 1]$$

Scores near `1.0` indicate short paths (anomalies); scores around `0.5` or below indicate deep paths (inliers).

### Two C++ execution paths & three splitting variants

`IsolationForestExecute` (`src/anofox_metric.cpp`) chooses between two internal representations:

1. **Numeric-only legacy path (`Fit` / `ScoreBatch` over `std::vector<std::vector<double>>`):** Used when every feature is numeric (`BOOLEAN` cast to `0`/`1`), no `weight_column` is specified, `ndim == 1`, `scoring_metric == Depth`, `ntry == 1`, and `prob_pick_avg_gain == 0.0`.
2. **Mixed-type / extended path (`FitMixed` / `ScoreBatchMixed` over column-oriented `ColumnData` + `ColumnInfo`):** Activated whenever any column is `VARCHAR` or `ENUM` (`FeatureType::CATEGORICAL`), a weight column is provided, `ndim > 1`, `scoring_metric != Depth`, `ntry > 1`, or `prob_pick_avg_gain > 0.0`. A single `TreeBuildScratch` struct per tree pre-computes `numeric_features` once and reuses all candidate value/projection buffers across every node and split candidate so tree construction avoids per-candidate heap churn.

Within `BuildTreeMixedNode`, three splitting strategies are unified:

| Variant | Parameters | Split geometry | Trade-off |
|---|---|---|---|
| **Standard iForest** | `ndim = 1`, `ntry = 1`, `prob_pick_avg_gain = 0.0` | Axis-aligned cut $x_j < v$ for numeric ($v \sim U[\min, \max]$); random non-empty category subset $S \subset C$ (`k ~ U[1, |C|-1]`) for categorical | Fastest ($O(1)$ per split); produces axis-aligned "ghost" low-score regions on diagonal or ring-shaped distributions |
| **Extended Isolation Forest (EIF)** | `ndim > 1` (capped at `min(255, n_cols)`), `coef_type ∈ {'uniform', 'normal'}` | Oblique hyperplane $\sum_{i=1}^{d_{\text{eff}}} w_i x_{j_i} < b$ over $d_{\text{eff}} = \min(\text{ndim}, |\text{numeric}|)$ shuffled numeric features; $w_i \sim N(0, 1)$ (`Normal`) or $U[-1, 1]$ (`Uniform`, or `1.0` if feature range is 0); $b \sim U[\min \text{proj}, \max \text{proj}]$ | Eliminates axis-aligned artifacts on correlated numeric features. **Invariant:** `use_hyperplane` requires at least 2 numeric features and splits **numeric features only** — categorical columns do not participate in hyperplane splits when `ndim > 1` |
| **SCiForest** | `ntry > 1`, `prob_pick_avg_gain ∈ (0, 1]` | Evaluates up to `ntry` valid `SplitCandidate`s per node; with probability `prob_pick_avg_gain` picks the maximum-gain split, otherwise picks uniformly among valid candidates | Better separation of clustered/local anomalies at $O(\text{ntry})$ extra build work per node |

Split gain in SCiForest (`ComputeSplitGain`) is **variance reduction** on the split feature (or hyperplane projection):

$$\text{gain} = \max\!\left(0,\; \text{Var}(P) - \frac{|L|\,\text{Var}(L) + |R|\,\text{Var}(R)}{|L| + |R|}\right)$$

For categorical candidates, `GenerateCategoricalSplitCandidate` scores imbalance instead: $\text{gain} = 1 - 2\min(f_L, 1 - f_L)$ where $f_L = |L| / |P|$, intentionally preferring asymmetric splits that isolate rare categories early.

### Scoring metrics: `depth` vs. `density` vs. `adj_depth`

`IsolationForest::ScoreMixed` supports three `scoring_metric` values (`src/anofox_isolation_forest.cpp`):

- **`depth` (default):** Standard $2^{-E(h(x)) / c(\psi)} \in [0, 1]$.
- **`density`:** Computes $-\frac{1}{T}\sum_{t=1}^{T} \ln(\text{leaf\_size}_t)$ (using `0.0` when `leaf_size <= 1`), negating the mean log leaf count so sparser leaves yield higher anomaly scores. **Implementation note:** although `IsoNode` reserves `node_min_bounds`/`node_max_bounds` fields and `FitMixed` computes `total_volume_`, `ComputeDensityScoreMixedRecursive` currently uses `leaf_size` as a density proxy rather than tracking per-node hyperrectangle volumes; scores under `density` are **unbounded** (can be negative or `0.0`).
- **`adj_depth`:** Currently applies a simplified unit `depth_contribution = 1.0` per internal split (matching `depth` path lengths plus leaf-size adjustment) rather than full per-split volume-ratio weighting.

### Weighted subsampling, determinism, ties, and non-finite values

- **Weighted sampling (`WeightedSample`):** When `weight_column` is provided (numeric, non-negative; negative values throw `std::invalid_argument`), `FitMixed` draws `actual_sample_size_` indices without replacement via binary search over cumulative weights, updating the suffix array after each draw ($O(\psi \cdot n)$ per tree).
- **Deterministic seeding:** Passing an explicit integer `seed` seeds `std::mt19937` and stores `seed_` so refitting reproduces a freshly constructed forest. Omitting `seed` (`NULL`) seeds from `std::chrono::high_resolution_clock::now()`, making runs intentionally non-deterministic.
- **Non-finite isolation (`IsolationRowKind`):** `IsolationForestExecute` classifies every row during scan:
  - `NULL` in any feature or weight column → skipped (not scored, while `source_row` still increments so `row_id` stays aligned to 1-based table scan order).
  - `NaN` in any numeric feature (`SKIPPED_NAN`) → skipped identically to `NULL`.
  - `±Inf` in any numeric feature (`NON_FINITE_ANOMALY`) → **kept out of the trees** (so `min_val`/`max_val` never collapse to `Inf` and corrupt split intervals), then merged back in scan order by `FinishIsolationForestScores` with `anomaly_score = 1.0` and `is_anomaly = true`. If zero finite rows exist, univariate `summary` reports `avg_value = NULL` (not `0.0`) and `threshold = +Inf`.
  - Note that inside the C++ class itself (`BuildTree` / `ComputePathLength*`), any `NaN` passed directly via the C++ API is routed deterministically to the left child (as are unseen/NULL category indices `< 0`).
- **Thresholding and tie invariance (`ComputeThreshold`, `IsAnomaly`):** Two scores count as tied within relative tolerance `SCORE_TIE_TOLERANCE = 1e-9`:
  $$|a - b| \le 10^{-9} \cdot \max(1,\; |a|,\; |b|)$$
  Over the sorted finite scores $s_0 \le \dots \le s_{n-1}$:
  1. If $s_0$ ties with $s_{n-1}$ (constant/uniform data), threshold is $+\infty$ (zero anomalies flagged).
  2. Compute cut position $\text{idx} = \lfloor (1 - \text{contamination}) \cdot (n - 1) \rfloor$ (`contamination ∈ [0.0, 0.5]`); if $k = (n - 1) - \text{idx} = 0$, threshold is $+\infty$.
  3. **Top-tie exception:** If $s_{\text{idx}}$ ties with $s_{n-1}$ (identical outliers filling the top tail), return $s_{n-1}$ so the **entire tied top group** is flagged, even beyond `contamination * n`.
  4. **Strict cut rule:** Otherwise return the lowest $s_j$ ($j > \text{idx}$) that does *not* tie with $s_{\text{idx}}$, preventing ties among ordinary points right on the quantile boundary from being over-flagged.

### Complexity & interruption

- **Time:** Build $O(T \cdot (n + \psi \log \psi \cdot \text{ntry} \cdot d_{\text{eff}}))$; batch scoring $O(n \cdot T \cdot \log \psi)$.
- **Memory:** $O(n \cdot d + T \cdot \psi)$ (max `65,535` features enforced by `uint16_t` node indices).
- **Cancellation:** `SetInterruptCheck` polls `context.IsInterrupted()` before every tree during fitting and every `INTERRUPT_CHECK_ROWS = 1024` rows during scoring.

---

## 3. DBSCAN (`src/anofox_dbscan.cpp`, `src/anofox_metric.cpp`)

### The problem & conceptual model

Isolation Forest ranks every row relative to a fixed `contamination` budget, so it flags rows even when no clear density gap exists (unless all scores tie). Density-based clustering (**DBSCAN**) instead defines outliers structurally: a point belongs to a cluster if it is density-reachable from a **core point** whose closed $\varepsilon$-ball contains at least `min_pts` points; every remaining point is `NOISE` (`cluster_id = -1`, `is_anomaly = true`).

### 1D sorted-window search vs. multivariate neighborhood search

`DBSCAN::Fit` (`src/anofox_dbscan.cpp`) automatically chooses between two exact `RegionQuery` implementations with identical neighbor sets:

1. **Univariate sorted-window fast path (`use_sorted_1d_ == true`):** Activated whenever `n_features == 1` and all points have width 1. `Fit` filters to **finite** points (`std::isfinite`), orders their indices once via `std::stable_sort`, and records inverse positions in `sorted_pos_` (`NOT_SORTED = SIZE_MAX` for `NaN` and `±Inf`).
   - If `sorted_pos_[point_idx] == NOT_SORTED`, `RegionQuery` returns immediately with an empty neighbor list — matching all-pairs semantics because the distance from `NaN` or `±Inf` to any point is `NaN` or `Inf`, never `<= eps`.
   - For finite points, `RegionQuery` walks outward left and right from `pos`, breaking as soon as `ComputeDistance(query, other) > eps_`. Because 1D distance grows monotonically away from `pos`, the resulting neighbor set is mathematically identical to an all-pairs scan (only neighbor visitation order differs, which does not alter core/noise status).
   - Complexity drops from $O(n^2)$ to $O(n \log n + \sum_i |N_\varepsilon(i)|)$.
2. **Multivariate all-pairs search (`n_features >= 2`):** Linear scan over all $n$ points (`i != point_idx`) checking `ComputeDistance <= eps_`. The C++ class implements `EUCLIDEAN` (SQL default), `MANHATTAN`, and `CHEBYSHEV` metrics; SQL bindings (`dbscan`, `dbscan_mv`) always construct `DBSCAN(eps, min_pts)` with Euclidean distance. Complexity is $O(n^2 d)$ time and $O(n d)$ memory.

Both paths reuse a single `neighbors` scratch vector in `Fit` and one `current_neighbors` buffer in `ExpandCluster`, and invoke `interrupt_check_` before every `RegionQuery`.

### Core / border / noise promotion invariants

- **Self-inclusive `min_pts`:** `RegionQuery` returns strictly *other* points (`i != point_idx`), so both the main loop and `ExpandCluster` test:
  ```cpp
  if (neighbors.size() + 1 >= min_pts_) // core point
  ```
  This matches standard Ester et al. semantics where the closed $\varepsilon$-neighborhood includes the query point itself. Setting `min_pts = 1` makes every point (including `NaN`/`±Inf`) a singleton `CORE` cluster.
- **Provisional `NOISE` → `BORDER` promotion:** When the outer loop visits a non-core point $j$ before any adjacent core point has been visited, $j$ is provisionally marked `PointType::NOISE` (`cluster_id = -1`). Later, if BFS expansion from a core point pops $j$ from its queue, `ExpandCluster` checks `visited[j]` and promotes `NOISE` → `BORDER` with the expanding `cluster_id`.
- **Order sensitivity caveat:** Core-point cluster membership is invariant to row order, but a border point lying within $\varepsilon$ of two distinct clusters' core points joins whichever cluster reaches it first in scan order.
- **Density & anomaly scores (`ComputeAnomalyScores`):**
  $$\text{density\_score}(i) = \min\!\left(1.0,\; \frac{|N_\varepsilon(i)|}{\max(1,\; \max_j |N_\varepsilon(j)|)}\right)$$
  - `NOISE` (`cluster_id == -1`): `1.0`
  - `CORE`: $0.1 + (1 - \text{density\_score}) \cdot 0.2 \in [0.1, 0.3]$
  - `BORDER`: $0.3 + (1 - \text{density\_score}) \cdot 0.3 \in [0.3, 0.6]$
- **NULL vs. non-finite values:** Rows containing `NULL` in any feature are skipped during scan (preserving 1-based `row_id`); `NaN` and `±Inf` values enter `data`, find zero neighbors, and become `NOISE` (for `min_pts >= 2`).

---

## 4. Shared `id_column` Alignment (`src/anofox_id_column.cpp`)

All three row-level anomaly modes (`isolation_forest*` `'scores'`, `dbscan*` `'clusters'`, `outlier_tree` `'outliers'`) drop rows that contain `NULL` (or `NaN` in Isolation Forest) in selected feature columns before building compact internal arrays. Joining output back to the source table using the 1-based scan index `row_id` is fragile whenever the source is an un-ordered relation or view.

`src/anofox_id_column.cpp` provides a uniform pass-through mechanism:

1. **Bind-time resolution (`BindIdColumn`):** Rejects empty names and rejects summary output modes (`BinderException`). Queries `SELECT * FROM <table_ref> LIMIT 0` on a sibling connection to resolve the column case-insensitively and capture its exact table spelling and `LogicalType`.
2. **Schema insertion (`InsertIdColumn`):** Inserts `id_column` at output position `1` (immediately after `row_id`), rejecting any case-insensitive collision with the function's own output columns (`anomaly_score`, `cluster_id`, `explanation`, etc.).
3. **Lockstep single-query capture:** `IdColumn::SelectSuffix()` appends `, "<id_column>"` to the **same** `SELECT` statement that fetches feature columns. Whenever a row passes feature validity checks, its `source_row` and `id_column` `Value` are pushed together into parallel arrays (`state.source_row_ids`, `state.id_values`). `id_column` is **never** part of the `NULL` filter: a row with valid features and a `NULL` identifier is still scored, with `NULL` preserved in the output identifier column.

---

## 5. OutlierTree (`src/anofox_outlier_tree.cpp`, `src/include/anofox_outlier_tree.hpp`)

### The problem & conceptual model

A salary of `$180,000` is unremarkable across a whole company table, yet wildly anomalous when `role = 'Intern'`. Global multivariate scores (Isolation Forest, DBSCAN) detect that the row is odd without saying *which column* caused the anomaly or *which conditioning subgroup* makes it extreme.

OutlierTree treats every selected column $c$ in turn as a **target** and builds a shallow decision tree (`max_depth`, default `4`, hard cap `1024`) using all *other* columns as predictors. At the root and at every conditional node meeting the minimum cluster size (`min_size_numeric = 25`, `min_size_categ = 75`), it evaluates the target column's conditional distribution for outliers.

### Conditional tree construction over mixed types

At bind time (`OutlierTreeBind`), each column is classified once: `VARCHAR`/`ENUM` → `FeatureType::CATEGORICAL`, numeric/`BOOLEAN` → `FeatureType::NUMERIC`; unsupported types (`DATE`, `TIMESTAMP`, `LIST`, …) fail at bind time. Rows containing `NULL` in any selected column are excluded during scan (`source_row_ids` preserves 1-based positions).

At each node of the tree for target column $t$:

1. **Cached parent impurity:** Computes the target's parent metric once (`ComputeVariance` over finite values for numeric targets; Shannon entropy $-\sum p_k \log_2 p_k$ for categorical targets).
2. **Numeric predictor splits (`FindBestNumericSplit`):** Sorts finite predictor values and tests three quantile midpoints (`q ∈ {0.25, 0.50, 0.75}`), accepting only splits where both children satisfy `>= min_size_numeric`. Scores by variance reduction (numeric target) or information gain (categorical target).
3. **Categorical predictor splits (`FindBestCategoricalSplit`):** Forms a binary one-vs-rest split placing the most frequent category on the left (`IN ('cat')`) and all other valid categories on the right (`NOT IN ('cat')`), requiring both sides `>= min_size_categ`.
   - **Cross-platform determinism invariant:** Before selecting the mode, `FindBestCategoricalSplit` copies category keys out of `std::unordered_map` and sorts them in ascending index order (`sorted_cats`). Without this sort, tied category frequencies would break differently across `libstdc++`, `libc++`, and MSVC hash tables, flipping `IN ('A')` vs. `NOT IN ('B')` across platforms.
4. **Row partitioning (`PartitionRows`):** Non-finite numeric predictor values (`NaN`, `±Inf`) and invalid categories (`< 0`) are excluded from both child branches so conditional explanations remain truthful for every member of a child cluster.

### Outlier criteria, robust spread fallback, and deduplication

#### Numeric targets (`FindOutliersInNumericCluster`)

Requires at least `3` finite observations (`stats.n_samples >= 3`). Mean and standard deviation are computed over values scaled by $\max_i |x_i|$ (`ComputeNumericStats`) so sums never overflow near the `DOUBLE` ceiling (`1e308`). Because outliers themselves inflate classical mean and SD, z-scores and normal bounds are anchored to the **median** and a three-tier robust **spread** fallback:

1. **Scaled MAD** (primary): $\text{mad\_scaled} = 1.4826 \cdot \text{median}(|x_i - \tilde{x}|)$ when $\ge 10^{-10}$.
2. **Scaled mean absolute deviation from median** (fallback when $> 50\%$ of values are identical so $\text{MAD} = 0$, e.g. order quantities that are mostly `1`):
   $$\text{mean\_abs\_dev\_scaled} = \sqrt{\frac{\pi}{2}} \cdot \frac{1}{n}\sum_i |x_i - \tilde{x}| \quad \left(\sqrt{\pi/2} \approx 1.2533141373155003\right)$$
3. **Standard deviation** `sd` when $\ge 10^{-10}$, else `0.0` (every finite value equals the median, so only values off the median receive $z = \pm\infty$).

Using this spread $s$:

- Robust z-score: $z(x) = (x - \tilde{x}) / s$ (`NaN` rows are skipped).
- Normal interval bounds: $[\tilde{x} - z_{\text{norm}} \cdot s,\; \tilde{x} + z_{\text{norm}} \cdot s]$ (default `z_norm = 2.67`).
- Candidate criterion: $|z(x)| \ge z_{\text{outlier}}$ (default `z_outlier = 8.0`).
- **Tail-proportion cap & repeated-value filter:** A cluster may flag at most `max_outliers = max(1, ceil(n_samples * max_perc_outliers))` rows (default `max_perc_outliers = 0.01`). Before truncating, **any distinct numeric value appearing more than `max_outliers` times among candidates is removed completely** — a value occurring in 6% of rows when `max_perc_outliers = 1%` is a valid secondary mode, and arbitrarily flagging only the first 1% of identical rows would be nondeterministic and misleading.
- Remaining candidates sort by $|z|$ descending and take the Chebyshev rarity bound $\text{outlier\_score} = 1 / z^2$ (lower = rarer). Infinite values or overflowing z-scores stay flagged with `z_score = NULL` (never `inf`), while `outlier_value_num` (`DOUBLE`) preserves full numeric precision alongside string `outlier_value`.

#### Categorical targets (`FindOutliersInCategoricalCluster`)

Requires `n_samples >= 3` and `n_categories >= 2`. Flags categories with empirical proportion $0 < p < 1 / z_{\text{outlier}}^2$ (at default `z_outlier = 8.0`, $p < 1/64 \approx 1.56\%$), ordered rarest first up to `max_outliers`. Reports `outlier_score = p`, z-score analog $1 / \sqrt{p}$, and `NULL` for numeric cluster statistics (`cluster_mean`, `cluster_sd`, `cluster_median`, `cluster_mad`, `lower_bound`, `upper_bound`, `outlier_value_num`).

#### Cross-depth deduplication & explanation synthesis

Because a cell `(row_idx, target_column_idx)` is tested at the root and at every descendant cluster it falls into, `AddOrReplaceOutlier` indexes `outliers` by `(row_idx, target_column_idx)` in `outlier_slots_` and retains only the finding with the **lowest (most extreme) `outlier_score`**.

`GenerateExplanation` formats both a natural-language sentence and an escaped JSON array (`conditions`):
- Direction (`"unusually high"` vs. `"unusually low"`) is determined directly from `value > cluster_median` rather than `z_score > 0`, because infinite values carry `z_score = NaN` (`"n/a"` in text, `NULL` in SQL).
- Condition chains serialize via `SplitCondition::ToString` (`col <= v`, `col > v`, `col IN ('c')`, `col NOT IN ('c')`) and `SplitCondition::ToJSON`.

---

## 6. Table & Schema Diffing (`src/anofox_diff.cpp`)

### The problem & conceptual model

Row-level table diffing looks trivial (`FULL OUTER JOIN` on primary keys) until five production edge cases appear: (1) `NULL` components in composite primary keys break ordinary `=` joins and `pk IS NULL` classification, (2) duplicate primary keys silently create Cartesian false changes, (3) columns retyped between snapshots fail implicit casts or mask leading-zero changes, (4) `TIMESTAMPTZ` values render differently depending on the session `TimeZone`, and (5) floating-point noise creates spurious diffs.

`diff_joindiff`, `diff_hashdiff`, and `diff_schema` address all five purely through `bind_replace` SQL generation — meaning zero extra memory materialization in C++ and full compatibility with `TEMP` tables, views, and uncommitted writes.

### `diff_joindiff` mechanics

1. **Bind-time validation & reserved-name guard (`ResolveCompareColumns`):** Resolves both relations case-insensitively through `LookupRelation`. Rejects columns colliding with internal join markers (`__anofox_diff_s_present`, `__anofox_diff_t_present`) on either side or with output columns (`diff_type`, `changed_columns`) on the target side, suggesting a `CREATE VIEW ... SELECT * RENAME (...)` workaround. When `compare_columns` is omitted, compares all shared non-key columns in target order and logs a `Warn` trace for one-sided columns (schema drift is not treated as a row change).
2. **Deterministic unique-key guard (`BuildUniqueKeyGuard`):** Wraps both sides of the join with:
   ```sql no-run
   WHERE (
     SELECT error(msg) FROM (
       SELECT msg FROM (
         (SELECT 0 AS side, '...' AS msg FROM source GROUP BY keys HAVING COUNT(*) > 1 ORDER BY keys LIMIT 1)
         UNION ALL
         (SELECT 1 AS side, '...' AS msg FROM target GROUP BY keys HAVING COUNT(*) > 1 ORDER BY keys LIMIT 1)
       ) ORDER BY side LIMIT 1
     )
   ) IS NULL
   ```
   Running both checks in one ordered scalar subquery inside the diff query itself guarantees (a) visibility of `TEMP` tables and uncommitted rows, (b) `GROUP BY` NULL-grouping matching the `IS NOT DISTINCT FROM` join, and (c) deterministic error attribution preferring source over target and smallest key (two independent guards raced in parallel execution). The cost is one `GROUP BY` over keys per table.
3. **Presence markers & NULL-safe `FULL OUTER JOIN`:** Each side projects a constant `true` marker (`__anofox_diff_s_present`, `__anofox_diff_t_present`) and joins on `IS NOT DISTINCT FROM` for every primary key column. Row classification checks `s_present IS NULL` (`'added'`), `t_present IS NULL` (`'removed'`), any `ColumnDiffersSQL` true (`'changed'`), else `'unchanged'` (filtered out in an outer wrapper unless `include_all := true`, preventing an unqualified `diff_type` from binding to a source column of the same name).
4. **Type-change comparison forms (`ChooseComparisonForm`):**

| Source vs. target column types | `ComparisonForm` | Generated SQL | Trace level |
|---|---|---|---|
| Identical, or both numeric (`INT -> BIGINT`, `DECIMAL -> DOUBLE`) | `RAW` | Direct numeric comparison (`5000.00 = 5000.0`) | `Debug` for lossless widening (`IsLosslessNumericWidening`), else `Warn` |
| `TIMESTAMPTZ` vs. plain `TIMESTAMP*` | `UTC_TIMESTAMP` | `UtcTimestampSQL`: `make_timestamp(epoch_us(tz_col))` vs. plain `TIMESTAMP` read as UTC | `Warn` |
| All other retypings (`INT -> VARCHAR`, `TIMESTAMPTZ -> VARCHAR`, etc.) | `TEXT` | `UtcTextSQL`: `CAST(col AS VARCHAR)`, with `TIMESTAMPTZ` rendered as `CAST(make_timestamp(epoch_us(col)) AS VARCHAR) || '+00'` | `Warn` |

   Rendering `TIMESTAMPTZ` via `epoch_us` + `make_timestamp` + `'+00'` makes cross-type equality completely independent of the session `TimeZone`. Comparing incompatible types as text prevents `INTEGER -> VARCHAR` diffs from aborting on `'n/a'` and preserves formatting changes like `7` → `'007'`.
5. **`float_tolerance` & `changed_columns`:**
   - When `float_tolerance > 0` on numeric compare columns, `ColumnDiffersSQL` generates:
     `(s IS DISTINCT FROM t AND NOT (s IS NOT NULL AND t IS NOT NULL AND abs(CAST(s AS DOUBLE) - CAST(t AS DOUBLE)) <= tolerance))`
     so `NULL` still equals `NULL` and differs from any number.
   - `changed_columns` emits `list_filter([CASE WHEN <col_i differs> THEN '<col_i>' END, ...]::VARCHAR[], lambda x: x IS NOT NULL)` — returning changed column names in compare order for `'changed'` rows, `[]` for `'unchanged'`, and `NULL` for `'added'`/`'removed'`.

### `diff_hashdiff` vs. `diff_joindiff` vs. `diff_schema`

- **`diff_hashdiff`:** Currently generates the **same `FULL OUTER JOIN` plan** as `diff_joindiff` (with `include_all = false`, all shared non-key columns, and separate telemetry), adding the named `float_precision >= 0` option which wraps `FLOAT`/`DOUBLE` operands compared by value in `round(col, precision)`. The `bisection_threshold` and `bisection_factor` overloads remain registered deliberately so callers get an explicit `BinderException` stating bisection is not yet implemented rather than silent ignoring.
- **`diff_schema`:** Pure bind-time catalog comparison (`ComputeSchemaDrift`). Matches column names case-insensitively, emitting source columns in source order (`'same'`, `'retyped'`, `'removed'`) followed by target-only columns (`'added'`) as a constant `VALUES` subquery. Reads **zero table rows**.

---

## 7. Profiling & Deterministic-First Semantic Types (`src/anofox_profile.cpp`)

### Column bucketing & numerical safety (`profile_summary`, `profile_table`, `profile_correlations`)

`ClassifyColumn` maps every DuckDB type into mutually exclusive buckets (`NUMERIC`, `STRING`, `BOOLEAN`, `TEMPORAL`, `LIST`, `MAP_TYPE`, `STRUCT_TYPE`, `UNION_TYPE`, `OTHER`) so `profile_summary`'s bucket counts always sum to `column_count`. **Ordering invariant:** complex types (`STRUCT`, `MAP(`, `UNION(`, `[]`, `LIST(`) and `INTERVAL` are checked *before* scalar numeric substring checks (`"INT"`), preventing `STRUCT(a INTEGER)` or `INTERVAL` from being misclassified as `NUMERIC`.

`profile_table` emits 29 columns per profiled column by generating one `UNION ALL` query over a shared `__anofox_src` CTE on a sibling connection:

- **Repeatable reservoir sampling:** Counts rows first; if `!exact && row_count > sample_size` (default `1,000,000`), adds `USING SAMPLE reservoir(<sample_size> ROWS) REPEATABLE (42)`.
- **Finite-only moments & ordering:** Wraps numeric inputs in `CASE WHEN isfinite(TRY_CAST(col AS DOUBLE)) THEN ... END` for `AVG`, `MEDIAN`, `STDDEV_SAMP`, `PERCENTILE_CONT`, `SKEWNESS`, `KURTOSIS`, `MIN`, `MAX`, and `top_values`. Otherwise a single `NaN` or `Inf` turns `AVG` to `NaN`, raises out-of-range errors in `SKEWNESS`/`KURTOSIS`, or hijacks `MAX` (DuckDB orders `NaN > +Inf`). Non-finite counts are reported explicitly in `nan_count` and `inf_count`.
- **Exact centering above $2^{53}$ (`ExactCenteringType`, `CenteredDoubleSQL`):** Integer columns (`TINYINT`..`HUGEINT`, unsigned integers) center in `HUGEINT` around `(MIN // 2 + MAX // 2)`; `DECIMAL(w, s)` centers in `DECIMAL(38, s)` around `MIN`. `STDDEV_SAMP`, `SKEWNESS`, and `KURTOSIS` run on the centered `DOUBLE` differences so values like `9007199254740992` and `9007199254740993` do not collapse into zero variance.
- **Overflow guard (`ProfileOverflowBoundSQL`):** For `HUGEINT` and wide `DECIMAL` columns whose exact sum or spread could overflow, guards `AVG` and centered `DECIMAL` moments with `SumOverflowRiskSQL`, returning `NULL` plus a `Warn` trace instead of failing the whole profile.
- **Session-invariant formatting & `BLOB` handling:** `TIMESTAMPTZ` values render in UTC (`+00`); `INTERVAL` carries whole 24-hour blocks into days (`'5 days'` instead of `'120:00:00'`); `BLOB` reports `octet_length` and skips regex patterns; `VARCHAR` columns test `pattern_summary` at `>= 80%` non-null match rate in priority order `email -> phone (via anofox_tab_phonenumber_is_valid(..., 'US')) -> uuid -> url -> ip_address -> iso_date -> numeric_string -> mixed`.
- **Pairwise correlations (`profile_correlations`):** Generates a `UNION ALL` over all $\binom{k}{2}$ numeric pairs computing Pearson `CORR` on centered `DOUBLE` values and Spearman `CORR` on raw-column `RANK() OVER (ORDER BY col)` over finite pairs only. Results pass through `ClampUnitSQL`, which explicitly tests `isnan(x)` **before** `x > 1` (in DuckDB `NaN > 1` evaluates true and would erroneously clamp undefined constant-column correlations to `1.0`).

### `profile_semantic_types`: deterministic-first short-circuiting before `anofox-decide`

Calling an LLM on every column of an unknown table is slow, unnecessary for structured identifiers, and creates a data-exfiltration hazard if a remote model is active. `profile_semantic_types` (`ProfileSemanticBindReplace`) is a pure `bind_replace` rewrite that executes in two strictly ordered stages per column:

1. **Deterministic distinct sampling (`__anofox_sample`):**
   ```sql no-run
   SELECT DISTINCT CAST(col AS VARCHAR) COLLATE "binary" AS __raw
   FROM <table> WHERE col IS NOT NULL
   ORDER BY hash(__raw), __raw
   LIMIT <sample_size> -- default 200
   ```
   The secondary `__raw` key makes hash ties deterministic across runs.
2. **Stage 1 — Deterministic validator cascade (`>= 0.80` short-circuit):**
   Evaluates six validators in fixed precedence:
   `iban` (`anofox_tab_pii_is_valid_iban`) → `vat_id` (`anofox_tab_vat_is_valid`) → `email` (`anofox_tab_email_is_valid(..., 'regex')`) → `uuid` → `url` → `phone` (`anofox_tab_phonenumber_is_valid(..., <default_region>)`).
   - **Phone denominator veto (`text_types::MatchCase` with `Denominator::ELIGIBLE`):** Values matching ISO dates (`^[0-9]{4}-[0-9]{2}-[0-9]{2}$`) or 4–5 digit codes (`^[0-9]{4,5}$`, e.g. German/US postal codes) map to `NULL` inside `avg(...)`, excluding them from the eligible denominator rather than letting permissive phone parsing misclassify postal codes or dates.
   - Lexical patterns `numeric_string` and `iso_date` are recorded in `evidence.patterns` only; they never short-circuit `anofox-decide`.
   - The first validator reaching `>= 0.80` sets `validator` (and `method = 'validator'`).
3. **Stage 2 — Local-by-default `anofox-decide` fallback (`WHERE validator IS NULL`):**
   - Runs **only** on `VARCHAR` columns where Stage 1 found no validator (`validator IS NULL`) and `use_decide := true`.
   - **Fail-closed remote guard (defense in depth):** At bind time, `ResolveSemanticModel` queries `decide_models()` on a sibling connection and rejects any model where `mode = 'remote'` or `provider NOT IN ('local', 'stub')` unless `allow_remote := true`. At execution time, `GuardedSemanticChoiceSQL` wraps every `decide_choice_distribution` call inside a `CASE WHEN (SELECT ... FROM decide_models() WHERE model = ...) THEN decide_choice_distribution(...) ELSE NULL END` dependency so optimizer projection pushdown cannot evaluate inference before the local-only check and a mutable model catalog cannot silently flip to remote between bind and execution. *(Known trade-off documented in source: the SQL re-check is not atomic with `anofox-decide`'s internal lookup until a pinned local-only API exists.)*
   - Aggregates per-value top-ranked label votes (`__anofox_votes`, ties broken by label list ordinal `ord`), reporting winning `label`, `share = vote_share`, `confidence = avg(P(winning_label))`, and `method = 'decide'`.

---

## Source Map

| File | Responsibility |
|---|---|
| `src/anofox_isolation_forest.cpp` · `src/include/anofox_isolation_forest.hpp` | `IsolationTree` & `IsolationForest`: standard iForest, Extended IF (`ndim` hyperplanes), SCiForest (`ntry`, `prob_pick_avg_gain`), `TreeBuildScratch`, weighted sampling, `Depth`/`Density`/`AdjDepth` scoring, `ComputeThreshold` tie rule (`1e-9`) |
| `src/anofox_dbscan.cpp` · `src/include/anofox_dbscan.hpp` | `DBSCAN`: 1D sorted-window fast path (`use_sorted_1d_` with `NOT_SORTED` non-finite isolation), multivariate `RegionQuery`, BFS `ExpandCluster` (`NOISE -> BORDER` promotion), `ComputeAnomalyScores` |
| `src/anofox_metric.cpp` | SQL table functions `isolation_forest`, `isolation_forest_mv`, `dbscan`, `dbscan_mv`; `IsolationRowKind` (`NaN` skip / `±Inf` score `1.0`), `FinishIsolationForestScores`, sibling streaming scans |
| `src/anofox_id_column.cpp` · `src/include/anofox_id_column.hpp` | `BindIdColumn`, `InsertIdColumn`, `IdColumn::SelectSuffix`: bind-time resolution, collision rejection, lockstep single-query ID pass-through |
| `src/anofox_outlier_tree.cpp` · `src/include/anofox_outlier_tree.hpp` | `OutlierTree` + SQL table function: mixed-type conditional splits, sorted categorical mode determinism, 3-tier robust spread (`MAD * 1.4826` → scaled mean abs dev → `sd`), repeated-value filter, Chebyshev scoring, natural-language & JSON explanation synthesis |
| `src/anofox_diff.cpp` · `src/include/anofox_diff.hpp` | `diff_joindiff`, `diff_hashdiff`, `diff_schema`: `bind_replace` SQL rewrites, `BuildUniqueKeyGuard`, presence markers, `ComparisonForm` (`RAW`/`UTC_TIMESTAMP`/`TEXT`), `float_tolerance`, `float_precision`, `changed_columns` |
| `src/anofox_profile.cpp` · `src/include/anofox_profile.hpp` | `profile_summary`, `profile_table`, `profile_correlations`, `profile_semantic_types`: `ClassifyColumn`, reservoir sampling, exact centering (`ExactCenteringType`), overflow guards, `ClampUnitSQL`, deterministic-first semantic cascade + `GuardedSemanticChoiceSQL` |
| `src/anofox_sql_utils.cpp` · `src/include/anofox_text_type_detection.hpp` | Shared `OpenSiblingConnection`, `RejectTempTable`, `RejectUncommittedChanges`, `UtcTimestampSQL`, `UtcTextSQL`, `ExactCenteringType`, `text_types::MatchCase` |

> **See in practice:**
> - **Guides (Track 1):** [Anomaly Detection](../guides/03-anomaly-detection.md) · [Diffing & Migration](../guides/05-diffing-and-migration.md) · [Text Cleansing (`profile_semantic_types`)](../guides/text-cleansing.md)
> - **API Reference:** [08 — Anomaly Detection](../api/08-anomaly-detection.md) · [09 — Diffing](../api/09-diffing.md) · [10 — Profiling](../api/10-profiling.md)
> - **Tests:** [anofox_isolation_forest_ties_nonfinite.test](../../test/sql/anofox_isolation_forest_ties_nonfinite.test) · [anofox_anomaly_row_id.test](../../test/sql/anofox_anomaly_row_id.test) · [anofox_dbscan_1d.test](../../test/sql/anofox_dbscan_1d.test) · [anofox_outlier_tree_robust_spread.test](../../test/sql/anofox_outlier_tree_robust_spread.test) · [anofox_diff_float_tolerance.test](../../test/sql/anofox_diff_float_tolerance.test) · [anofox_diff_timestamptz_utc.test](../../test/sql/anofox_diff_timestamptz_utc.test) · [anofox_diff_schema.test](../../test/sql/anofox_diff_schema.test) · [anofox_profile_semantic_types.test](../../test/sql/anofox_profile_semantic_types.test) · C++ unit tests: [test_anofox_isolation_forest.cpp](../../test/cpp/test_anofox_isolation_forest.cpp) · [test_anofox_dbscan.cpp](../../test/cpp/test_anofox_dbscan.cpp) · [test_anofox_outlier_tree.cpp](../../test/cpp/test_anofox_outlier_tree.cpp)
