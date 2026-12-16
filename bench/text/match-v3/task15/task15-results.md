# Task 15: practice-data weight selection

**Development only; no heldout6 exam, no frozen weights/floors.** Lane E fixture commit `d07a2d53b600a246aba5439fac5f78c40c884714` was read without modification. No check-partition feature entered selection. [Protocol and next exam specification](../../../../docs/dev/text-match-practice.md).

C = clipped Granite cosine; JW = normalized whole-string DuckDB 2.0.1 Jaro-Winkler; ME = symmetric token Monge-Elkan with DuckDB JW; D = normalized Damerau similarity; A = parsed address-parts agreement. Model is Granite 278M multilingual HF CPU fp32, pinned revision `a9cb5338491faf32b73dd17b714a31821c021bbf`. No ggml parity claim in this formula study.

## Selected constants, pending owner freeze

| Type | Weights | CV AUC | Conditional split 95% interval |
|---|---|---:|---|
| company_name | C=0.50, JW=0.10, ME=0.40, D=0.00 | 0.9851 | [0.9848, 0.9855] |
| person_name | C=0.00, JW=0.00, ME=1.00, D=0.00 | 0.9848 | [0.9844, 0.9852] |
| address | C=1.00, A=0.00, JW=0.00 | 0.8824 | [0.8817, 0.8830] |
| records | person=0.50, company=0.30, address=0.10, strict=0.10 | 0.9998 | [0.9997, 0.9998] |

Person selected a single classic component; address selected C **after the fixed strict-conflict veto**. These degenerate sums need owner acceptance; no unsupported nonzero component was forced. Record strict weight .10 applies separately to each jointly filled email, phone, VAT and IBAN field. Normalize by the sum of weights of available fields, not by four group weights.

**Intervals above are t(4) intervals of five repeat-mean AUCs, conditional on this dataset and selected grid. They are not population uncertainty or independent confirmation.** Population-style cluster bootstrap intervals below are descriptive and not selection-adjusted. Record field weights are cross-fitted inside outer folds; aggregate weights are still selected using those outer CV scores.

## Same-fold baseline comparisons

| Type | Selected | C only | JW only | Mean(C,JW) | Max(C,JW) |
|---|---:|---:|---:|---:|---:|
| company_name | 0.9851 | 0.9763 | 0.9567 | 0.9771 | 0.9831 |
| person_name | 0.9848 | 0.9808 | 0.9014 | 0.9749 | 0.9823 |
| address | 0.8824 | 0.9886 | 0.9790 | 0.9863 | 0.9859 |
| records | 0.9998 | 0.9984 | 0.9982 | 0.9986 | 0.9982 |

Historical BGE vendor-only CV AUC: 0.9998 [0.9994, 1.0000]. No historical BGE exists for these new GLEIF/person/address/customer rows; N/A, not substituted with unrelated scores.

Address baselines above are raw C/JW combinations **without the strict veto**, exposing the veto failure. Record baselines use each indicated fuzzy field score plus unchanged strict equality, uniformly aggregating the same usable fields. Their difference from selected therefore includes both field and aggregation rules.

## Cohort estimates and cluster intervals

10,000 paired cluster replicates, seed 625814. Δ is method minus selected; all methods share draws. Company/person/address estimates are descriptive scores of the selected constants on practice rows. Record selected_crossfit averages the five outer out-of-fold scores; selected_final_fields uses the final full-development field constants.

### company_name / all

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 1390 | 296 | 0.9477 | [0.9255, 0.9613] | -0.0140 | [-0.0250, -0.0074] |
| JW | 1390 | 296 | 0.9201 | [0.8942, 0.9409] | -0.0415 | [-0.0596, -0.0256] |
| mean | 1390 | 296 | 0.9463 | [0.9252, 0.9611] | -0.0153 | [-0.0260, -0.0074] |
| max | 1390 | 296 | 0.9615 | [0.9450, 0.9733] | -0.0001 | [-0.0047, 0.0044] |
| selected | 1390 | 296 | 0.9616 | [0.9452, 0.9735] | 0.0000 | [0.0000, 0.0000] |

### company_name / gleif_visible

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 967 | 193 | 0.9603 | [0.9430, 0.9768] | -0.0091 | [-0.0169, -0.0034] |
| JW | 967 | 193 | 0.9150 | [0.8875, 0.9464] | -0.0544 | [-0.0754, -0.0300] |
| mean | 967 | 193 | 0.9530 | [0.9354, 0.9726] | -0.0163 | [-0.0249, -0.0068] |
| max | 967 | 193 | 0.9663 | [0.9506, 0.9821] | -0.0031 | [-0.0076, 0.0014] |
| selected | 967 | 193 | 0.9694 | [0.9538, 0.9841] | 0.0000 | [0.0000, 0.0000] |

### company_name / vendor

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 423 | 103 | 0.9886 | [0.9743, 0.9983] | -0.0114 | [-0.0256, -0.0017] |
| JW | 423 | 103 | 0.9939 | [0.9855, 0.9991] | -0.0060 | [-0.0144, -0.0009] |
| mean | 423 | 103 | 0.9988 | [0.9969, 0.9999] | -0.0012 | [-0.0030, -0.0001] |
| max | 423 | 103 | 0.9980 | [0.9946, 1.0000] | -0.0020 | [-0.0053, 0.0000] |
| selected | 423 | 103 | 1.0000 | [0.9998, 1.0000] | 0.0000 | [0.0000, 0.0000] |
| historical_bge | 423 | 103 | 0.9998 | [0.9991, 1.0000] | -0.0002 | [-0.0009, 0.0001] |

### person_name / all

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 1600 | 400 | 0.9808 | [0.9737, 0.9872] | -0.0040 | [-0.0058, -0.0023] |
| JW | 1600 | 400 | 0.9015 | [0.8785, 0.9226] | -0.0832 | [-0.1060, -0.0625] |
| mean | 1600 | 400 | 0.9746 | [0.9673, 0.9813] | -0.0102 | [-0.0132, -0.0074] |
| max | 1600 | 400 | 0.9821 | [0.9758, 0.9878] | -0.0027 | [-0.0038, -0.0017] |
| selected | 1600 | 400 | 0.9847 | [0.9791, 0.9899] | 0.0000 | [0.0000, 0.0000] |

### person_name / DE

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 725 | 200 | 0.9777 | [0.9660, 0.9878] | -0.0041 | [-0.0071, -0.0014] |
| JW | 725 | 200 | 0.9254 | [0.8971, 0.9504] | -0.0563 | [-0.0830, -0.0333] |
| mean | 725 | 200 | 0.9712 | [0.9588, 0.9824] | -0.0106 | [-0.0156, -0.0061] |
| max | 725 | 200 | 0.9787 | [0.9680, 0.9882] | -0.0031 | [-0.0049, -0.0016] |
| selected | 725 | 200 | 0.9818 | [0.9721, 0.9902] | 0.0000 | [0.0000, 0.0000] |

### person_name / EN

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 875 | 200 | 0.9831 | [0.9737, 0.9910] | -0.0039 | [-0.0065, -0.0018] |
| JW | 875 | 200 | 0.8753 | [0.8397, 0.9078] | -0.1117 | [-0.1475, -0.0788] |
| mean | 875 | 200 | 0.9776 | [0.9682, 0.9858] | -0.0094 | [-0.0134, -0.0059] |
| max | 875 | 200 | 0.9847 | [0.9766, 0.9916] | -0.0023 | [-0.0036, -0.0012] |
| selected | 875 | 200 | 0.9870 | [0.9798, 0.9931] | 0.0000 | [0.0000, 0.0000] |

### address / all

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 1600 | 425 | 0.9884 | [0.9837, 0.9926] | 0.1039 | [0.0834, 0.1248] |
| JW | 1600 | 425 | 0.9786 | [0.9720, 0.9845] | 0.0940 | [0.0738, 0.1144] |
| mean | 1600 | 425 | 0.9856 | [0.9803, 0.9903] | 0.1011 | [0.0807, 0.1218] |
| max | 1600 | 425 | 0.9842 | [0.9790, 0.9888] | 0.0996 | [0.0793, 0.1201] |
| selected | 1600 | 425 | 0.8845 | [0.8641, 0.9047] | 0.0000 | [0.0000, 0.0000] |

### address / DE

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 725 | 213 | 0.9865 | [0.9786, 0.9933] | -0.0111 | [-0.0200, -0.0027] |
| JW | 725 | 213 | 0.9873 | [0.9800, 0.9937] | -0.0103 | [-0.0186, -0.0023] |
| mean | 725 | 213 | 0.9867 | [0.9789, 0.9934] | -0.0110 | [-0.0196, -0.0027] |
| max | 725 | 213 | 0.9877 | [0.9805, 0.9939] | -0.0100 | [-0.0181, -0.0020] |
| selected | 725 | 213 | 0.9976 | [0.9926, 1.0000] | 0.0000 | [0.0000, 0.0000] |

### address / EN

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| C | 875 | 212 | 0.9908 | [0.9855, 0.9954] | 0.2233 | [0.1903, 0.2574] |
| JW | 875 | 212 | 0.9709 | [0.9600, 0.9805] | 0.2034 | [0.1712, 0.2366] |
| mean | 875 | 212 | 0.9861 | [0.9788, 0.9923] | 0.2186 | [0.1857, 0.2521] |
| max | 875 | 212 | 0.9842 | [0.9775, 0.9902] | 0.2167 | [0.1844, 0.2498] |
| selected | 875 | 212 | 0.7675 | [0.7333, 0.8010] | 0.0000 | [0.0000, 0.0000] |

### records / all

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| selected_crossfit | 1481 | 377 | 0.9996 | [0.9992, 0.9999] | 0.0000 | [0.0000, 0.0000] |
| selected_final_fields | 1481 | 377 | 0.9996 | [0.9992, 0.9999] | 0.0000 | [0.0000, 0.0000] |
| C | 1481 | 377 | 0.9983 | [0.9973, 0.9992] | -0.0012 | [-0.0021, -0.0005] |
| JW | 1481 | 377 | 0.9981 | [0.9969, 0.9991] | -0.0014 | [-0.0026, -0.0006] |
| mean | 1481 | 377 | 0.9985 | [0.9976, 0.9993] | -0.0011 | [-0.0019, -0.0004] |
| max | 1481 | 377 | 0.9981 | [0.9970, 0.9990] | -0.0015 | [-0.0025, -0.0007] |

### records / EN

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| selected_crossfit | 769 | 177 | 0.9996 | [0.9990, 0.9999] | 0.0000 | [0.0000, 0.0000] |
| selected_final_fields | 769 | 177 | 0.9996 | [0.9990, 0.9999] | 0.0000 | [0.0000, 0.0000] |
| C | 769 | 177 | 0.9987 | [0.9974, 0.9997] | -0.0008 | [-0.0019, -0.0000] |
| JW | 769 | 177 | 0.9977 | [0.9954, 0.9993] | -0.0019 | [-0.0040, -0.0004] |
| mean | 769 | 177 | 0.9984 | [0.9968, 0.9995] | -0.0012 | [-0.0025, -0.0002] |
| max | 769 | 177 | 0.9984 | [0.9969, 0.9995] | -0.0011 | [-0.0024, -0.0002] |

### records / DE

| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |
|---|---:|---:|---:|---|---:|---|
| selected_crossfit | 712 | 200 | 0.9999 | [0.9997, 1.0000] | 0.0000 | [0.0000, 0.0000] |
| selected_final_fields | 712 | 200 | 0.9999 | [0.9997, 1.0000] | 0.0000 | [0.0000, 0.0000] |
| C | 712 | 200 | 0.9980 | [0.9963, 0.9992] | -0.0019 | [-0.0036, -0.0007] |
| JW | 712 | 200 | 0.9987 | [0.9972, 0.9996] | -0.0012 | [-0.0026, -0.0003] |
| mean | 712 | 200 | 0.9987 | [0.9974, 0.9996] | -0.0012 | [-0.0025, -0.0004] |
| max | 712 | 200 | 0.9979 | [0.9961, 0.9992] | -0.0020 | [-0.0038, -0.0008] |

### No-link aliases: report only

**Not recognisable from the name** under the unchanged frozen split: n=839, positives=65, AUC=0.5252, 95% CI [0.4554, 0.6081]. As for visible aliases, all 774 designated negatives are retained; only positive membership differs.

Data-card link-class breakdown (diagnostic only; unlike the frozen gate, filters **both** classes):

| Link class | Positive | Negative | Selected AUC [95% CI] |
|---|---:|---:|---|
| visible_link | 193 | 199 | 0.9353 [0.9049, 0.9659] |
| no_visible_link | 65 | 575 | 0.6329 [0.5360, 0.7097] |

### Vendor support by language

| Cohort | n | Positive | Negative | Selected AUC [95% CI] | Minimum 20/20 |
|---|---:|---:|---:|---|---|
| DE | 341 | 88 | 253 | 1.0000 [1.0000, 1.0000] | met |
| EN | 62 | 14 | 48 | 1.0000 [1.0000, 1.0000] | NOT MET |
| other | 20 | 1 | 19 | 1.0000 [1.0000, 1.0000] | NOT MET |

## Status shares

Explicit kinds/known column schema, not automatic type detection. No ambiguity rate claim about the future auto classifier. Every practice customer has person and address values, so the insufficient path is covered by synthetic tests, not this population.

| Type/cohort | n | ok | insufficient | ambiguous | invalid |
|---|---:|---:|---:|---:|---:|
| company_name/all | 1390 | 100.00% (1390) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| company_name/gleif_visible | 967 | 100.00% (967) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| company_name/vendor | 423 | 100.00% (423) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| person_name/all | 1600 | 100.00% (1600) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| person_name/DE | 725 | 100.00% (725) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| person_name/EN | 875 | 100.00% (875) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| address/all | 1600 | 100.00% (1600) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| address/DE | 725 | 100.00% (725) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| address/EN | 875 | 100.00% (875) | 0.00% (0) | 0.00% (0) | 0.00% (0) |
| records/all | 1600 | 92.56% (1481) | 0.00% (0) | 0.00% (0) | 7.44% (119) |
| records/EN | 875 | 87.89% (769) | 0.00% (0) | 0.00% (0) | 12.11% (106) |
| records/DE | 725 | 98.21% (712) | 0.00% (0) | 0.00% (0) | 1.79% (13) |

Record invalidity is 119 pairs with a filled invalid phone. **23 positive pairs are missed**, all in EN: positive ok share EN=177/200=.885, DE=200/200=1.0; overall=377/400=.9425. Invalids are not removed from this population report. Scored AUC uses 1,481 pairs (377 positives). Do not advertise it without these misses.

Positive availability Wilson 95% intervals (one positive per duplicate entity): all: [0.9152, 0.9614], n=400; EN: [0.8334, 0.9221], n=200; DE: [0.9812, 1.0000], n=200.

Existing parser examples: `0114 9943060` with GB and `+441219601647` return `invalid_pattern`; `0731 5792531` with DE is valid. These are fictitious fixture strings. No parser or fixture was changed.

## Hard examples and address failure

- **company_name / sector_verwaltungs** (D3G00285): `GH Verwaltungs GmbH` ↔ `Herzog Verwaltungs GmbH`, selected=0.832431; JW=0.889397, D=0.782609, C=0.857689, ME=0.786616.
- **person_name / family_members** (D3P1326): `Ingo Tintzmann` ↔ `Vito Tintzmann`, selected=0.833333; JW=0.849206, D=0.785714, C=0.868809, ME=0.833333.
- **person_name / same_address_different_unit** (D3P1269): `Clarence Ramos` ↔ `Marco Hernandez`, selected=0.630093; JW=0.599471, D=0.200000, C=0.609268, ME=0.630093.
- **person_name / same_name_different_person** (D3P0148): `Mona Müller` ↔ `Mona Müller`, selected=1.000000; JW=1.000000, D=1.000000, C=1.000000, ME=1.000000.
- **address / same_address_different_unit** (D3P1121): `Victoria Street 73, Flat 2, LS1 1UR, Leeds, GB` ↔ `Victoria Street 73, Flat 1, LS1 1UR, Leeds, GB`, selected=0.000000; JW=0.975842, D=0.976190, C=0.975714, A=0.800000, conflict=1.000000.
- **address / same_name_different_person** (D3P0148): `Uli-Junken-Ring 2, 80331, München, DE` ↔ `Aumannallee 61, Wohnung 73, 90402, Nürnberg, DE`, selected=0.000000; JW=0.625563, D=0.325581, C=0.716767, A=0.342184, conflict=1.000000.
- **company_name / synthetic diagnostic, excluded from selection** (synthetic:bank-bahn): `Deutsche Bank AG` ↔ `Deutsche Bahn AG`, selected=0.882917; JW=0.975000, D=0.875000, C=0.824168, ME=0.933333.
- **records / family_members** (D3P1547): selected=0.849863. Full synthetic field evidence is in the JSON.
- **records / same_address_different_unit** (D3P1458): selected=0.465608. Full synthetic field evidence is in the JSON.
- **records / lookalike_company** (D3P1382): selected=0.558648. Full synthetic field evidence is in the JSON.

The Bank/Bahn pair is a synthetic diagnostic excluded from CV, not an asserted real-world entity label. The person pair with identical visible names remains a negative: no lexical rule can identify the hidden person. Unit conflicts correctly make the apartment negative zero, but false parsed units cause positive failures:

- D3P1102: `High Street 159, S1 2HH, Sheffield, GB` ↔ `High Street 159, Flat 59, S1 2HH, Sheffield, GB`; parser conflicts `{'unit': ['159', 'flat 59']}`.
- D3P1103: `Industrial Road 96, M1 1AD, Manchester, GB` ↔ `Industrial Road 96, Flat 47, M1 1AD, Manchester, GB`; parser conflicts `{'unit': ['96', 'flat 47']}`.
- D3P1109: `Church Lane 23, B1 1BB, Birmingham, GB` ↔ `Church Lane 23, Flat 46, B1 1BB, Birmingham, GB`; parser conflicts `{'unit': ['23', 'flat 46']}`.
- D3P1112: `Industrial Road 71, B1 1BB, Birmingham, GB` ↔ `Industrial Road 71, Flat 54, B1 1BB, Birmingham, GB`; parser conflicts `{'unit': ['71', 'flat 54']}`.

Positive conflict counts: `{'EN:unit': 95, 'DE:house': 1}`. EN address AUC is .7675 versus the proposed .95; raw C-only has much better discrimination. **Do not lower the floor to accommodate this parser problem.**

## Proposed floors and freeze readiness

| Mandatory cohort | Proposed floor | Development finding |
|---|---|---|
| Visible-link company aliases | AUC ≥.95 | .9694; minimum support met |
| Vendors overall and EN/DE | AUC ≥.95 | Overall/DE pass; EN has only 14 positives, freeze blocked |
| Person names EN/DE | AUC ≥.95 | .9870/.9818; support met; ME-only requires owner acceptance |
| Address EN/DE | AUC ≥.95 | EN .7675 fails; DE .9976 passes; parser conflict policy blocks freeze |
| Records scored EN/DE | AUC ≥.95 | .9996/.9999 cross-fit descriptive AUC; report all invalids |
| Records positive ok share EN/DE | ≥.95, **proposal requiring owner approval** | EN .885 fails; DE 1.0; availability, not calibrated recall |
| Every mandatory AUC cohort | ≥20 positives and ≥20 negatives | Insufficient support blocks freeze/verdict |
| Parity/strict contracts | Granite HF errors ≤1e-3; classic exact host parity; synthetic contracts 100% | Product/ggml tests remain future work |

No-link aliases and one-class hard-negative slices are report-only. No old gate or verdict changes. The owner must resolve address parse evidence, phone invalidity/record abstention policy, degenerate sums, and vendor EN support before freezing. See the linked dev note for the heldout6 size/cohort/exclusion proposal.
