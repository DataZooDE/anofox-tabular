# Typed text matching and deduplication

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

Pass an explicit provisional threshold; the default is not frozen. Inspect pairs
before accepting clusters. `veto_reason` includes conflicts in either scoring
orientation, even if the displayed score is high. Cluster membership is transitive,
so inspect large components for chains. `best_match_id` is an accepted incident
neighbour, not necessarily every row in the component.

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
