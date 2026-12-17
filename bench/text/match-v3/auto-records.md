# Header-less customer record inference

default sample_size=200; use_decide=false; no kinds map; neutral c1..c7/d1..d7.

Frozen reference AUCs use explicit kinds. Auto AUC below is over non-abstained scores only; coverage and status counts are reported alongside it.

| Language | Pairs | Scored | Auto AUC | Frozen explicit AUC | Statuses |
|---|---:|---:|---:|---:|---|
| EN | 875 | 875 | 0.9998296296296296 | 0.9999185185185185 | {'ok': 875} |
| DE | 725 | 725 | 0.9995714285714286 | 0.9998380952380952 | {'ok': 725} |

Columns differing from explicit kinds: []. All other columns agree.

Unresolved columns abstain per field and are excluded from record eligibility; at least two other fields must remain. Compare status coverage before interpreting AUC differences; field-level abstentions also change the contributing fields.

## Inferred columns

```json
[
  {
    "column_name": "c1",
    "right_column": "d1",
    "kind": "person_name",
    "type_method": "validator",
    "sampled_count": 200,
    "type_share": 0.945,
    "type_confidence": 0.945,
    "type_evidence": []
  },
  {
    "column_name": "c2",
    "right_column": "d2",
    "kind": "company_name",
    "type_method": "validator",
    "sampled_count": 74,
    "type_share": 1.0,
    "type_confidence": 1.0,
    "type_evidence": []
  },
  {
    "column_name": "c3",
    "right_column": "d3",
    "kind": "address",
    "type_method": "validator",
    "sampled_count": 200,
    "type_share": 1.0,
    "type_confidence": 1.0,
    "type_evidence": []
  },
  {
    "column_name": "c4",
    "right_column": "d4",
    "kind": "email",
    "type_method": "validator",
    "sampled_count": 200,
    "type_share": 1.0,
    "type_confidence": 1.0,
    "type_evidence": []
  },
  {
    "column_name": "c5",
    "right_column": "d5",
    "kind": "phone",
    "type_method": "validator",
    "sampled_count": 200,
    "type_share": 1.0,
    "type_confidence": 1.0,
    "type_evidence": []
  },
  {
    "column_name": "c6",
    "right_column": "d6",
    "kind": "vat",
    "type_method": "validator",
    "sampled_count": 200,
    "type_share": 1.0,
    "type_confidence": 1.0,
    "type_evidence": []
  },
  {
    "column_name": "c7",
    "right_column": "d7",
    "kind": "iban",
    "type_method": "validator",
    "sampled_count": 200,
    "type_share": 1.0,
    "type_confidence": 1.0,
    "type_evidence": []
  }
]
```

Expected explicit kinds: {"c1": "person_name", "c2": "company_name", "c3": "address", "c4": "email", "c5": "phone", "c6": "vat", "c7": "iban"}.

Scoring: 60.90 seconds, 26.27 pairs/s.
