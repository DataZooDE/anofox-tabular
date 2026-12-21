# Example 13 — Claims GDPR & PII Audit (`anofox-tabular` + `anofox-decide` + `anofox-visualization`)

![Dashboard Preview](preview.svg)

Open the interactive offline report: [`preview.html`](preview.html)

---

## Business Question & Persona

- **Persona:** GDPR / Data Privacy Officer (DPO) at *Helvetia-Nord P&C Insurance* (DACH / EU motor, home & travel insurer)
- **Question:** *"Can we release insurance claims & support notes to BI — and how must we mask them?"*

A deterministic synthetic dataset of **120 English & German First Notices of Loss (FNOL) and adjuster memos** (`claims_fnol`) spanning 4 weeks across DE, AT, NL, and GB, designed to demonstrate why structured regex masking alone fails GDPR compliance — and why combining `anofox-tabular` (`bert-multi` NER) with `anofox-decide` (`laya-multilingual`) closes the gap.

---

## Planted GDPR & PII Traps

| # | Trap | Caught By | Finding |
|---|------|-----------|---------|
| 1 | **Structured identifiers** in dedicated columns AND leaked inside free-text notes (emails, phones, MOD-97 IBANs + 5% invalid checksums, German 11-digit Steuer-IDs, Luhn credit cards) | `TABULAR VALIDATE`, `TABULAR SCAN PII`, `TABULAR AUDIT PII` | 493 structured matches (`EMAIL`, `PHONE`, `IBAN`, `DE_TAX_ID`, `CREDIT_CARD`) across 7 columns |
| 2 | **Unstructured EN/DE person, witness, repair-shop & city names** in `fnol_notes` and `adjuster_memo` | Local ggml `bert-multi` NER via `TABULAR SCAN PII` & `TABULAR MASK` | Pattern-only masking leaves **339 residual NER entities** exposed; full `bert-multi` NER reduces residual PII to **2** (99.4% reduction; 100% on `adjuster_memo`, 99.3% on `fnol_notes`) |
| 3 | **GDPR Article 9 special-category health & injury mentions** (`Schleudertrauma`, `Kreuzbandruptur`, `Bandscheibenvorfall`, `whiplash`, `fractured wrist`, `MRI scan`, hospital admissions) | `anofox-decide` (`laya-multilingual` `decide_probability`, `decide_choice_distribution`) | **23 Art. 9 medical claims** flagged across EN & DE — medical phrases remain visible even after `[NAME]` / `[LOCATION]` NER redaction, triggering `HOLD_ARTICLE_9_HEALTH` |
| 4 | **Embedded repair amounts & damage items** in free text | `TABULAR EXTRACT SQL` (offline lowering audit; switch to `TABULAR EXTRACT` when `gliner2-multi-v1` is provisioned) | Exact portable DuckDB SQL exported to `data/extract_sql_audit.csv` |

> **Privacy-by-design note:** Consistent with GDPR Art. 5(1)(c), `compute.sql` never writes raw unmasked PII (`sample_values`, raw notes, or `original_value`) into `data/*.csv`. All exported audit previews use NER-redacted text (`[NAME]`, `[LOCATION]`, `[ORGANIZATION]`), and residual re-scans exclude literal redaction sentinel tags so `[ORGANIZATION]` placeholders are not double-counted by NER.

---

## The Adaptive Loop: `tabular` → `decide` → `visualization`

1. **Discover & Mask (`anofox-tabular`, DuckDB 2.0 PEG dialect):**
   - `TABULAR PROFILE SEMANTIC TYPES` (with `use_decide := true, model := 'laya-multilingual'`) infers column semantic types across validators and local semantic classification.
   - `TABULAR SCAN PII` and `TABULAR AUDIT PII BY claim_id` quantify exposure across all 13 columns using structured validators + cached local ggml `bert-multi`.
   - `TABULAR MASK` compares **pattern-only** masking (`(EMAIL, PHONE, IBAN, CREDIT_CARD, DE_TAX_ID)`) vs. **full `bert-multi` NER** redaction vs. **joinable `hash` pseudonymization** (`claimant_email`, `claimant_phone`, `payout_iban`).
   - `TABULAR CHECK` validates 7 release gates (volume, key uniqueness, email/IBAN checksums, pattern-only vs. NER clean rates, and zero Art. 9 health content).
2. **Score & Govern (`anofox-decide`, local `laya-multilingual`):**
   - Screens all 120 EN/DE `fnol_notes` for GDPR Art. 9 health/injury mentions (`decide_probability`), computes per-LOB calibrated release probabilities (`decide_choice_distribution` → `SAFE_FOR_BI_EXPORT`, `PATTERN_MASK_SUFFICIENT`, `REQUIRE_NER_REDACTION`, `HOLD_ARTICLE_9_HEALTH`), scores per-column exposure (`decide_score`), recommends per-column masking policies (`drop_column`, `redact`, `partial`, `hash`, `keep_clean`), and sets `viz_focus = 'high_risk_free_text'`.
3. **Adapt & Visualize (`anofox-visualization`):**
   - Direct contract SVGs written natively in SQL: [`charts/decision_dist.svg`](charts/decision_dist.svg) (`anofox_plot_distribution`) and [`charts/pii_checks.svg`](charts/pii_checks.svg) (`anofox_plot_checks`).
   - Quality-adaptive `::ROLE` dashboard (`dashboard.sql` → `preview.svg`, `preview.html`) reads offline anonymized CSVs via `coalesce(nullif(getvariable('anofox_data'), ''), 'data') || '/<file>.csv'`, adapting its warning callout banner, KPI thresholds, Column × PII-Type `::HEATMAP`, pattern-vs-NER residual risk `::DUMBBELL`, and prioritized per-column policy `::TABLE` to `recommended_action` and `viz_focus`.

---

## Direct Contract Charts

| Artifact | Producer | Purpose |
|----------|----------|---------|
| [`charts/decision_dist.svg`](charts/decision_dist.svg) | `anofox_plot_distribution` | Calibrated GDPR release probability distribution across `home`, `motor`, and `travel` |
| [`charts/pii_checks.svg`](charts/pii_checks.svg) | `anofox_plot_checks` | Acceptance-band view of GDPR & masking compliance checks |

---

## Files in This Example

- [`data.sql`](data.sql) — Deterministic synthetic 120-row EN/DE claims & adjuster notes generator
- [`compute.sql`](compute.sql) — End-to-end `anofox-tabular` + `anofox-decide` + `anofox-visualization` audit exporting anonymized `data/*.csv` and `charts/*.svg`
- [`dashboard.sql`](dashboard.sql) — Offline quality-adaptive `::ROLE` DPO dashboard
- [`data/`](data/) — Compact committed anonymized CSVs (56 KB total; zero raw PII)
- [`charts/`](charts/) — Direct contract SVGs
- [`preview.svg`](preview.svg), [`preview.html`](preview.html) — Static SVG preview and standalone interactive HTML dashboard

---

## Run & Regenerate

Run from `examples/13_claims_gdpr_pii_audit/`:

```bash
mkdir -p data charts

# 1. Run tabular PII/NER + decide Art. 9 + contract SVG generation (DuckDB 2.0.1)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  duckdb -unsigned -bail -c ".read compute.sql"

# 2. Validate and render the offline adaptive dashboard (zero model runtime needed)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 dashboard --check dashboard.sql
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 dashboard --svg dashboard.sql preview.svg
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 dashboard dashboard.sql preview.html
```

To point the dashboard at an alternate CSV directory without editing SQL, pass `--data <dir>` (which populates `getvariable('anofox_data')`).
