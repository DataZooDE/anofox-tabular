# E5 phase 2 — validation only

Runtime delta: `d24f029..521fd6a` (PR #159) applied onto `45bc608`, without commits.
No heldout or heldout2 rows were opened or scored. Small floors are unchanged; base floors
are frozen in the working tree and require a commit before future held-out access.

| Model / backend | Materials R@1 | R@10 | R@50 | Cross-language R@10 | Vendor R@1 | GLEIF AUC | Minimum cosine vs ST | Floors |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| small / f32 | 0.4301 | 0.7133 | 1.0000 | 0.2375 | 1.0000 | 0.7088 | 1.000000000000 | pass |
| small / q8 | 0.4301 | 0.7133 | 1.0000 | 0.2375 | 1.0000 | 0.7092 | 0.999997135912 | pass |
| small / st | 0.4301 | 0.7133 | 1.0000 | 0.2375 | 1.0000 | 0.7088 | 1.000000000000 | pass |
| base / f32 | 0.5090 | 0.8244 | 1.0000 | 0.3875 | 1.0000 | 0.7136 | 0.999999999993 | pass |
| base / q8 | 0.5090 | 0.8244 | 1.0000 | 0.3875 | 1.0000 | 0.7138 | 0.999995043852 | pass |
| base / st | 0.5090 | 0.8244 | 1.0000 | 0.3875 | 1.0000 | 0.7136 | 1.000000000000 | pass |

All cohort metrics are retained in the two validation JSON reports; the table shows aggregate
and cross-language results. No held-out table is produced in this phase.

Q8 meets the validation floors, per-cohort recall@10 degradation limit (0.005), and cosine
threshold (0.995). It is not registered or approved for shipping before the remaining gates.

## Artifact sizes

| Model | fp32 weights (bytes) | q8 vocab candidate (bytes) |
|---|---:|---:|
| small | 470069288 | 188027552 |
| base | 1109857880 | 545853320 |

The base export was repeated: all 11 manifest artifact hashes matched. Combined committed
small/base token/vector goldens occupy 843060 bytes (<1 MB).

## Throughput and RSS

Status: **skipped**. Host not quiet: another unittest process consumes about 15 CPU cores; concurrent builds were also observed during validation.
Host load (1/5/15 minutes): [34.40771484375, 31.44189453125, 23.06591796875].
No throughput or benchmark RSS claim is made for a contended host. The runnable harness compares
singleton/bucketed execution at 4/16 requested threads and records peak RSS per process.

## Remaining work

- Commit the reviewed frozen floors before authorizing any held-out evaluation.
- Run the quiet-host benchmark; requesting 16 threads currently uses at most eight pool threads.
- Publish a verified model mirror only after separate authorization. Until then use an explicit local mirror.
- Embedding expressions own separate pools; process-wide sharing and output caching remain future runtime work.
- Repeat numerical gates on other supported platforms before release.
