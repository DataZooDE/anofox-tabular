# Dedupe development clusters (spent data)

Cluster-shaped rebuild of the spent text fixtures for `text_dedupe_clusters`
development, selection and confirmation (design: `docs/dev/text-dedupe-design.md`
section 8). No model, matcher or extension output was consulted while building
these files; no heldout9 input was read or designed for.

## Partitions and permitted use

| Partition | Spent sources | Use |
|---|---|---|
| `dev` | dev v3 `0ee60b3` + heldout6 `44c24e0` | debug transformations and correctness only |
| `select` | heldout7 `123baaa` | threshold 0.50–1.00 × block_k {5,10,20,50} grid; choose the configuration |
| `confirm` | heldout8 `89ac2d3` | one confirmation run of the chosen configuration; no tuning afterwards |

Files are `<partition>_<cohort>.csv` for cohorts `customers`, `vendors`,
`materials`. Each row carries `row_id`, `entity_id` (ground truth), `language`
(EN/DE), `challenge`, `report_only`, `source_split`, `source_entity`,
`transformation`, `seed` and an `output_hash` over the ordered output columns.
`counts.json` holds row/entity/size/language counts per file and
`overlap_audit.json` the cross-partition ledger audit.

## Execution populations

Core rows (`report_only = false`) are clustered per cohort **and language** in
six separate executions per partition: customers EN, customers DE, vendors EN,
vendors DE, materials EN, materials DE. Report-only rows never share an
execution with core rows. `mixed_language` material entities (cross-language
duplicate surfaces, two rows each) and the customer controls `null_fields`,
`invalid_email`, `changed_contact`, `kind_conflict`, `null_block` and
`inconsistent_block` are report-only and run in their own executions.

Suggested mappings (also recorded in `bench/text/gates.json`):

| Cohort | Columns | Kinds | block_by |
|---|---|---|---|
| customers | person, company, street, unit, postal_code, city, email, phone, vat, iban | person_name, company_name, address, address, address, address, email, phone, vat, iban | `['country']` |
| vendors | name, legal_form, street, city, postal_code | company_name, free_text, address, address, address | `['country']` |
| materials | description, family, series | material_text, material_text, material_text | `['language']` |

`language` is a blocking key only for materials, where it is an observable
property of the record (the description language). For customers and vendors
the block key is `country`, which is observable and includes NULL keys
(`null_block`) and deliberately inconsistent keys (`inconsistent_block`) in the
report-only controls.

## How clusters are built

Every selected spent entity keeps its spent records (labelled `spent:<noise>`)
and receives further variants from the spent perturbation vocabulary
(`case`, `typo`, `abbreviate`, `translit`, `address_typo`, `initial`, `swapped`,
`drop_secondary` for customers; `case`, `typo`, `abbreviate`, `reorder` for
vendors; `case`, `unit_spelling`, `reorder`, `seal_alias`, `typo` for
materials). Shapes are singleton/pair/triple/quad/five/eight with weights
3/3/2/1/1/1. Half of the entities of size three or more are **chains**: each
variant applies one more stage to the previous variant, so neighbours stay
close while the endpoints differ. A material typo never touches DN, PN, L or
grade, so it cannot turn a variant into a different product.

Stress groups exist for customers and vendors (one or two 60-row groups per
partition and language); materials have none because 60 distinct surfaces of one
description would repeat the same few spent perturbations.

Hard negatives stay distinct entities inside the same execution:
`same_address_different_unit`, `same_name_different_person`,
`lookalike_company`, `family_members` (customers); `similar_root` and
`shared_sector` neighbours and different legal forms (vendors); product
family/series siblings that differ in one attribute (materials). Each partition
also has one 60-row stress group per cohort and language (`stress60`).

Vendor addresses: the spent vendor records carry only name, legal form and
country. Two fields alone let the record score reach about 0.73 for different
vendors that share a legal form, so each vendor entity receives a street, city
and postal code drawn from the spent `tools/text_fixtures/vocab/locations.csv`
vocabulary, keyed by the entity hash. This is a recorded transformation
(`vendor_address_from_spent_locations`), not a synthetic identifier. dev v3
vendors have no country; it follows the legal form (Ltd→GB, Inc/LLC→US).
dev v3 materials are single-row request/catalogue cases without duplicate
structure and are not used; dev materials come from heldout6 only.

## Cross-partition audit

`overlap_audit.json` lists every customer email and company that occurs in more
than one partition. Entities carrying such a key are removed from every
partition (`removed`). The audit found 81 shared keys: 2–3 customer emails
between dev and the later splits, and 77 lookalike company names that heldout7
and heldout8 share. Street names, surnames, vendor roots, material families and
series do not overlap across partitions. dev v3 and heldout6 share addresses and
person names, which is allowed because both form the development partition.

## Regeneration and checks

```sh
bash tools/text_fixtures/dedupe_dev/regenerate.sh               # rebuild, freeze SHA256SUMS, verify
bash tools/text_fixtures/dedupe_dev/regenerate.sh --damage-tests  # prove the checks can fail
sha256sum -c test/data/text/dedupe_dev/SHA256SUMS
```

Two consecutive regenerations were byte-identical on 2026-12-19 (all CSV, JSON
and checksum files). The damage tests mutate a copy of `select_customers.csv`
and require the row hash, duplicate-ID, cross-partition and checksum checks to
fail. Every file is strictly below 2,000,000 bytes. `provenance.json` pins the
generator and tooling hashes, the spent input hashes and the output hashes.
