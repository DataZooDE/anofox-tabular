# Blind heldout9 Deduplication Dataset (`dedupe_heldout9`)

Blind confirmation dataset for `text_dedupe_clusters` specified in Section 10
of `docs/dev/text-dedupe-design.md`, pinned to freeze commit
`61d4ed1fbb9a142b43bae491de8b78b9a5127379`.

Generated strictly offline from fresh seeds (`202612250901`, `202612250902`,
`202612250903`) and fresh authored vocabulary without inspecting extension
scores or tuning parameters.

## Files and Schemas

- `customers.csv` (`row_id, person, company, street, unit, postal_code, city, country, email, phone, vat, iban`)
- `vendors.csv` (`row_id, name, legal_form, street, city, postal_code, country`)
- `materials.csv` (`row_id, description, family, series, language`)
- `truth.csv` (`row_id, entity_id`) — explicit ground-truth entity identifiers for all 4,980 rows
- `metadata.csv` (`row_id, language, cohort, challenge, report_only`) — population and challenge labels
- `blocks.csv` (`row_id, cohort, language, report_only, execution_unit, block_by, block_key, is_null_block, block_size_in_execution`)
- `exclusions.csv` — prior-split ledger audited for disjointness (`dev`, `dev_v3`, `heldout2`–`heldout8`, `dedupe_dev`)
- `manifest.json` — freeze commit, generator SHA-256 hashes, seeds, licenses, source hashes, row counts, and schemas
- `SHA256SUMS` — SHA-256 checksums for all dataset files

## Population Breakdown (4,980 rows)

### Core Cohorts (`report_only = false`, 4,140 rows)

Six independent executions: `customers_EN`, `customers_DE`, `vendors_EN`,
`vendors_DE`, `materials_EN`, `materials_DE`.

Each core cohort contains exactly **280 entities / 690 rows**:
- 100 singletons (size 1) = 100 rows
- 80 pairs (size 2) = 160 rows
- 60 triples (size 3) = 180 rows
- 30 groups of 5 (size 5) = 150 rows
- 10 groups of 10 (size 10) = 100 rows

Within each core cohort:
- **55 / 180 non-singleton entities (30.6% >= 25%)** use staged chain-shaped
  variations (30 triples, 18 size-5 groups, 7 size-10 groups).
- **36 hard-negative entity neighbourhoods (72 distinct entities >= 30 neighbourhoods)**:
  - Customers: `hardneg_same_address_different_unit` (12), `hardneg_same_name_or_family` (12), `hardneg_lookalike_company` (12)
  - Vendors: `hardneg_near_dup_company` (12), `hardneg_legal_suffix` (12), `hardneg_shared_address` (12)
  - Materials: `hardneg_dimension_diff` (12), `hardneg_series_sibling` (12), `hardneg_spare_vs_finished` (12)

### Report-Only Cohorts (`report_only = true`, 840 rows)

Prefiltered out of all core clustering executions and evaluated separately:
1. **Mixed-language (`mixed_language`)**: 30 entities of size 4 (2 EN + 2 DE rows each) = **120 rows** (10 customers, 10 vendors, 10 materials).
2. **Large groups (`stress60`)**: 10 groups of 60 rows = **600 rows** (2 customers EN, 2 customers DE, 2 vendors EN, 2 vendors DE, 1 materials EN, 1 materials DE).
3. **Controls (`ctl_*`)**: 60 pairs = **120 rows** with explicit truth covering:
   - `ctl_null_fields`: missing secondary attributes / missing material family & series
   - `ctl_invalid_contact`: malformed email, phone, VAT, IBAN
   - `ctl_changed_contact`: updated valid email & phone on same customer
   - `ctl_kind_conflict`: swapped `person` and `company` fields
   - `ctl_all_null_block`: empty/NULL observable block key (`country` or `language`)
   - `ctl_blocking_loss`: mismatched observable block key (`country`) across rows of the same entity

## Unavoidable Common Generic Vocabulary

All entity IDs, person names, street names, cities, postal codes, company roots,
material families, series codes (`VORTA-01`..`VORTA-24`), phone numbers, emails,
VATs, IBANs, normalized surfaces, template fingerprints, and seeds are disjoint
from all prior splits (`dev v1/v3`, `heldout2`–`heldout8`, `dedupe_dev`).

The only tokens shared with prior splits are unavoidable generic structural,
legal, geographic, and engineering vocabulary:
- Legal forms & connectors: `GmbH`, `AG`, `KG`, `OHG`, `Ltd`, `LLC`, `Inc`, `PLC`, `LLP`, `Corp`, `und`, `and`, `for`, `für`
- Street & unit type suffixes: `weg`, `gasse`, `str.`, `Street`, `Road`, `Avenue`, `Lane`, `Drive`, `Apt`, `Whg.`, `Unit`
- Country codes: `DE`, `AT`, `CH`, `GB`, `US`, `CA`
- Engineering standards & unit abbreviations: `DN`, `PN`, `mm`, `kW`, `V`, `VAC`, `VDC`, `1.4404`, `1.4571`, `FKM`, `EPDM`, `PTFE`, `NBR`, `Spare`, `Ersatz`

## Regeneration and Audit

```sh
bash tools/text_fixtures/heldout9/regenerate.sh
```
