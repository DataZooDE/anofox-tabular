# Material v3 fold feasibility audit

Preregistration commit: 3edc7c7. No candidate evaluation or selection has run.

Reproduce:

```sh
uv run --frozen --project tools/export_text/granite python bench/text/match-v3/audit_material_v3_folds.py
```

The audit unions each pair's endpoint entities, each entity's declared material
family, and shared entity/family identities across sources. Both endpoints must
belong to the same fold to honor the preregistered prohibition on entity/family
leakage. V3 family membership comes from material_attributes.csv, not a guessed
product noun. Spent-family membership includes pair_cases.csv for supplementary
surface cases absent from materials.csv. Spent7 is read only via authorized
`git show 123baaa:...` calls. JSON records input hashes.

| Population | Rows | Connected components |
|---|---:|---|
| v3 | 4608 | one component containing all 4608 |
| spent6 | 2120 | one component containing all 2120 |
| spent7 | 2434 | one containing 2408, nine supplementary seal components containing 26 |

With these groups, selection.folds cannot construct the preregistered
class-supported 5x3 nested folds: `cannot construct class-supported grouped
folds; no row-level fallback`. No scores or labels were used to design features;
labels were used only to check fold support as required by the protocol.

A decision is required about cross-family negative pairs. Assigning pairs only
to the left family reproduces the older anchoring convention but permits right
families/entities to appear across folds, violating this preregistration.
Alternatively, split families first and exclude cross-fold pairs from each
training/test evaluation, reporting that changed evaluation population and its
coverage. Either change needs owner authorization; neither is applied here.
