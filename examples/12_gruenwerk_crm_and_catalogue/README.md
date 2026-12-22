# Example 12: Grünwerk CRM Deduplication & Bilingual C-Parts Catalogue

> **Business question:** *"Which duplicate customers & C-parts merge safely — and where is chaining risk?"*
>
> **Persona:** Master Data Management (MDM) Lead / Data Steward consolidating customer records from Webshop, ERP, and Loyalty cards into one golden CRM while harmonizing multilingual EN/DE industrial spare-part (C-parts) requests onto a canonical procurement catalogue.

![Dashboard Preview](preview.svg)

Open the interactive offline dashboard in your browser: **[preview.html](preview.html)** (reads precomputed CSVs in `data/` without running native models).

---

## Planted Master-Data & Catalogue Traps

`data.sql` builds two deterministic enterprise datasets in one self-contained script:

1. **CRM Consolidation (~227 records across 134 true entities in Webshop, ERP, and Loyalty):**
   - **Cross-system formatting drift:** ERP stores surnames in `ALL-CAPS`, abbreviates `Str.`, formats phones as `030/23456789`, and spaces VAT IDs (`DE 123 456 789`); Loyalty transliterates umlauts/ß (`Mueller`, `Strasse`), uses `(030) 2345 6789`, and leaves ~55% of emails blank; Webshop holds duplicate signups with `.shop@` aliases.
   - **Household lookalikes & chaining risk (14 household pairs):** Family members share surname, street, postcode, and landline phone while having distinct first names and emails — and Loyalty cards with `NULL` email sit in the 75–88% similarity band, causing transitive multi-person clusters below ~80% threshold.
   - **Malformed source keys (11 defects):** Broken ERP German VAT checksums (`DE 000 123 456`), invalid ERP phone area codes (`+49 000 123`), and malformed Webshop/ERP emails (`gmail,com`, `broken-erp-email`).
2. **Bilingual EN/DE C-Parts Harmonization (45 requests -> 25 canonical industrial parts):**
   - Mixed German/English specs (`Sechskantschraube` ↔ `Hexagon bolt`), DIN 933 ↔ ISO 4017 synonyms, decimal commas (`2,50 kW`), spacing variants (`M 8 x 25`), typos (`hex blot`), plus **2 missing-dimension traps** (bolt without length, motor without kW) and **2 out-of-catalogue specialty requests** (LoRaWAN weather station, LiPo drone battery).

---

## The Closed Adaptive Loop (`tabular -> decide -> visualization`)

1. **Validate, Deduplicate & Map (`anofox-tabular` in `compute.sql`):**
   - Inline `TABULAR VALIDATE` (`EMAIL`, `PHONE ... REGION 'DE'`, `VAT ... VIA checksum`) and `TABULAR PARSE` (`PHONE ... FORMAT E164`, `VAT`) normalize match keys and isolate all 11 malformed source keys.
   - `TABULAR CHECK` produces the source-key hygiene suite (`data/gw_hygiene_checks.csv` -> [`charts/checks.svg`](charts/checks.svg)).
   - `TABULAR DEDUPE ... BLOCK BY (postcode)` scores candidate pairs and clusters using cached local **IBM Granite 278M** embeddings plus strict deterministic email/phone/VAT conflict vetoes; connected components across thresholds 60–95% quantify transitive chaining risk.
   - `TABULAR MATCH` performs explicit field-level verification on the borderline & household steward slice.
   - `TABULAR MAP ... TO CATALOGUE ... WITH (numbers := true)` maps all 45 EN/DE spare-part requests onto the 25-part bilingual catalogue with 100% accuracy on all 41 in-scope requests while using top-2 score margin to isolate both missing-spec traps and both out-of-catalogue items.
2. **Adjudicate & Govern (`anofox-decide` with local `laya-multilingual`):**
   - `decide_probability` estimates calibrated `P(same individual customer)` on borderline/household pairs (`avg 0.155` on households vs `0.998` on true high-confidence duplicates).
   - `decide_choice_distribution` routes each pair into `AUTO_MERGE`, `KEEP_SEPARATE_HOUSEHOLD`, `STEWARD_REVIEW`, or `FIX_SOURCE_KEY` (`data/gw_triage_dist.csv` -> [`charts/triage_dist.svg`](charts/triage_dist.svg)) and sets portfolio `viz_focus` (`household_chaining`, `key_hygiene`, `catalogue_gaps`, `ready_to_merge`).
3. **Visualize (`anofox-visualization`):**
   - Direct contract SVGs: [`charts/checks.svg`](charts/checks.svg) (`anofox_plot_checks`) and [`charts/triage_dist.svg`](charts/triage_dist.svg) (`anofox_plot_distribution`).
   - Quality-adaptive `dashboard.sql` (`preview.svg`, `preview.html`) exposes interactive threshold, auto-merge cutoff, C-part margin, governance slice, and source-system controls — dynamically adapting its verdict banner, KPI alert thresholds, chaining-risk diagnostics, and prioritized steward queue.

---

## Files

| File | Purpose |
|---|---|
| [`data.sql`](data.sql) | Deterministic synthetic Grünwerk CRM (~227 rows) & bilingual C-parts (25 canonical + 45 requests) generator |
| [`compute.sql`](compute.sql) | Runs `anofox-tabular` + `anofox-decide` + `anofox-visualization`, writing `data/*.csv` and `charts/*.svg` |
| [`dashboard.sql`](dashboard.sql) | Offline-capable `::ROLE` adaptive MDM & catalogue dashboard reading `getvariable('anofox_data')` (default `data/`) |
| `data/*.csv` | Compact precomputed results (~132 KB total) for offline dashboard viewing |
| `charts/*.svg` | Direct contract SVGs (`checks.svg`, `triage_dist.svg`) |
| [`preview.svg`](preview.svg) / [`preview.html`](preview.html) | Static SVG preview and interactive browser dashboard |

---

## Run & Regenerate Commands

Run from `examples/12_gruenwerk_crm_and_catalogue/`:

```bash
# 1. Compute CRM validation/dedupe/match, C-parts mapping, anofox-decide triage & SVGs
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  duckdb -unsigned -bail < compute.sql

# 2. Validate and render the quality-adaptive dashboard (works offline from data/*.csv)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  dashboard --check dashboard.sql
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  dashboard --svg dashboard.sql preview.svg
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  dashboard dashboard.sql preview.html
```
