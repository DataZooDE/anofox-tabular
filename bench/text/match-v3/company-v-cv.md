# Company-rule nested CV — v2.1 rerun

**Original combined company/vendor acceptance gate is not met; the owner approved implementation with GLEIF aliases report-only and vendor gates retained.** Results apply to this declared candidate family, not a proof that every possible deterministic rule is impossible. No outer-test results were used to select weights or penalties.

## Inspection before design

Lowest-ranked positives included initialisms (AMI/KRCF/GCSA), trading-name changes with little shared text, reordered legal forms, and legacy vendor inputs containing addresses. Highest-ranked negatives included similar business roots and one-sided distinctive words such as Bau/Construction. Some legal entities differ only by generic Holding words; the requested distinctive-token penalty deliberately does not treat those words as distinctive.

## Candidate and protocol

C/core symmetric host-JW Monge-Elkan with exact acronym allowance/position-independent legal-set Jaccard; missing legal forms .5; unmatched distinctive token threshold .9; fixed additive penalty capped .6; C weight >=.10, core >=.10, legal >=.05; weights .05 grid; penalty [.1,.2,.3,.4] selected inside inner CV only

nested 5x3 outer and 5x3 inner cluster folds, outer seed 16214; selection max weakest gate then macro AUC; no outer-fold selection

company_EN/company_other/vendor_EN/vendor_DE; tiny vendor CS/IT/PL rows share the vendor_DE fold-construction stratum only, retain their real language, and contribute only to vendor_all gate. No company language invented.

The frozen legal resource and generic-word resource are reused without additions. Legal conflict is a diagnostic only, never a veto. Exact initialism recognition is a label-free core-similarity allowance. Granite retains a nonzero weight. Weights and penalty strength are jointly selected in inner folds; the table uses outer-fold predictions. Intervals are conditional split intervals (t=2.776445 × SD of five repeat means / sqrt(5)), not population confidence intervals.

| Gate | N | Nested CV AUC | Lower split | Upper split |
|---|---:|---:|---:|---:|
| company_all | 702 | 0.910134 | 0.896080 | 0.924188 |
| company_EN | 310 | 0.781029 | 0.687477 | 0.874580 |
| vendor_all | 1223 | 0.979255 | 0.978113 | 0.980396 |
| vendor_EN | 462 | 0.993395 | 0.992274 | 0.994516 |
| vendor_DE | 741 | 0.975928 | 0.974257 | 0.977599 |

Only 10 eligible spent6 EN company positives remain after the approved exclusions. This limited support is retained and reflected in split variability; no floor is waived.

## Optimistic grid bounds — not nested test estimates

Full-data per-gate maxima are optimistic grid bounds, not evaluated/selected nested-CV rules or proof of impossibility beyond this candidate family.

- company_all: 0.921587.
- company_EN: 0.809333.
- vendor_all: 0.979183.
- vendor_EN: 0.992413.
- vendor_DE: 0.974991.

544 declared candidates were evaluated. No tested candidate reaches the company gates even under optimistic full-data selection. Vendor improvements alone cannot authorize a company_name change. Person/address/material/records remain untouched because no candidate was accepted. No product implementation, release build or full-suite rerun is warranted for this research-only rejection.

## Reproduction

From the repository root:

```bash
uv run --frozen --project tools/export_text/granite python bench/text/match-v3/company_v_prepare.py
uv run --frozen --with scipy --project tools/export_text/granite python bench/text/match-v3/company_v_evaluate.py
```

Uses the combined-development caches and pinned CSV extracts described in combined-dev-v2.json. Input staging is /tmp/v-company-input.json; host JW staging uses TemporaryDirectory. The prepare step applies PREVIOUS_LEGAL_NAME and no-link exclusions before evaluation. Company v3 language without metadata remains unknown. See company-v-cv.json for selected inner-fold settings, repeat means, hashes and support.

## Inspected baseline extremes

```text
company_name
1 0.5481 unknown ASSOCIATION OF MOUNTAINEERING INSTRUCTORS  VS  AMI
1 0.5913 unknown GROWTH CAPITAL & STRATEGY ADVISORS LTD  VS  GCSA LIMITED
1 0.6025 unknown KENT RELIANCE COMMUNITY FOUNDATION  VS  KRCF
1 0.6116 unknown EXCELLENCE, ACHIEVEMENT & LEARNING LIMITED  VS  EAL LTD
1 0.6179 unknown THE PHILIP LEIGH-BRAMWELL WILL TRUST J  VS  SAVETOWN LIMITED A/C J TRUST
1 0.6374 unknown THE PHILIP LEIGH-BRAMWELL WILL TRUST B  VS  SAVECASTLE LIMITED A/C B TRUST
1 0.673 unknown JLA LIMITED  VS  JOHN LAITHWAITE ASSOCIATES LIMITED
1 0.6732 EN ARGENTIS WEALTH MANAGEMENT LTD  VS  HARWOOD WEALTH PLATFORM
1 0.6801 unknown MIROVA UK LIMITED  VS  MIROVA ALTHELIA
1 0.6815 unknown AXI FINANCIAL SERVICES (UK) LIMITED  VS  ONE FINANCIAL MARKETS
1 0.6835 unknown CENTURION SAFETY PRODUCTS LTD  VS  THETFORD MOULDED PRODUCTS LIMITED
1 0.6875 unknown NATIONAL FARMERS UNION MUTUAL INSURANCE SOCIETY LIMITED(THE)  VS  NFU MUTUAL
0 0.9484 EN MATTHEW CLARK BIBENDUM (HOLDINGS) LIMITED  VS  MATTHEW CLARK BIBENDUM LIMITED
0 0.9175 EN PRYDIS WEALTH LIMITED  VS  PARDUS WEALTH LIMITED
0 0.9156 EN SUPERNOVA POWER PEAKER HOLDINGS LIMITED  VS  SUPERNOVA POWER (HOLDCO) LIMITED
0 0.9056 EN W1M ASSET MANAGEMENT LIMITED  VS  W1M INVESTMENT MANAGEMENT LIMITED
0 0.8616 EN TILNEY FUND MANAGERS LIMITED  VS  ABRDN FUND MANAGERS LIMITED
0 0.8602 EN BILSTHORPE WIND FARM LIMITED  VS  LETHANS WIND FARM LIMITED
0 0.851 EN AMTRUST UNDERWRITING LIMITED  VS  AMTRUST INTERNATIONAL LIMITED
0 0.8507 EN ENI ENERGY GROUP HOLDINGS LIMITED  VS  ETHOS ENERGY GROUP LIMITED
0 0.8503 EN LLOYDS BANK GENERAL LEASING (NO. 1) LIMITED  VS  GENERAL LEASING (NO. 12) LIMITED
0 0.8492 EN LLOYDS BANK GENERAL LEASING (NO. 1) LIMITED  VS  LLOYDS BANK MARITIME LEASING LIMITED
0 0.8459 EN NEWRIVER RETAIL (BEXLEYHEATH) HOLDINGS LIMITED  VS  NEWRIVER RETAIL (WAKEFIELD) LIMITED
0 0.8441 EN GREASLEY FAMILY INVESTMENT COMPANY  VS  GB FAMILY INVESTMENT COMPANY LIMITED
vendor
1 0.875 EN Reeves Packaging Corp. Industrial Road 21b 10001 New York  VS  REEVES PACKAGING CORP. Dickson Summit 21 10001 New York
1 0.8795 EN Shalewater Operations Inc  VS  Inc Shalewater Operations
1 0.8814 EN Slatewillow Operations Inc  VS  Inc Slatewillow Operations
1 0.8829 DE RÖHRICHT GIEẞEREI GMBH Wilmsallee 64 9000 St. Gallen  VS  Röhricht Gießerei Gesellschaft mit beschränkter Haftung Wilmsallee 64 9000 St. Gallen
1 0.8866 EN Reeves Packaging Corp. Industrial Road 21b 10001 New York  VS  Reeves Packaging Dickson Summit 21 10001 New York
1 0.89 DE Roehricht Antriebstechnik GmbH & Co. KG Neureuthergasse 18 72764 Reutlingen  VS  RÖHRICHT ANTRIEBSTECHNIK GMBH & CO. KG Neureuthergasse 18 72764 Reutlingen
1 0.8918 EN Reedcliff Manufacturing LLP  VS  LLP Reedcliff Manufacturing
1 0.8982 DE Klippenrain Werkstoffe OHG  VS  OHG Klippenrain Werkstoffe
1 0.899 DE Auenwacht Betrieb OHG  VS  OHG Auenwacht Betrieb
1 0.9021 DE Tannenkliff Betrieb OHG  VS  OHG Tannenkliff Betrieb
1 0.9022 DE Felsenwinkel Werkstoffe OHG  VS  OHG Felsenwinkel Werkstoffe
1 0.9027 DE Kieselwarte Werkstoffe OHG  VS  OHG Kieselwarte Werkstoffe
0 0.9577 DE Buchensteg Fertigung AG  VS  Buchensteg Fertigung Bau AG
0 0.9577 DE Buchensteg Werkstoffe AG  VS  Buchensteg Werkstoffe Bau AG
0 0.9566 DE Buchensteg Logistik GmbH  VS  Buchensteg Logistik Bau GmbH
0 0.9564 DE Auenwacht Werkstoffe AG  VS  Auenwacht Werkstoffe Bau AG
0 0.9553 DE Auenwacht Fertigung AG  VS  Auenwacht Fertigung Bau AG
0 0.9553 DE Auenwacht Logistik GmbH  VS  Auenwacht Logistik Bau GmbH
0 0.9551 DE Buchensteg Technik GmbH  VS  Buchensteg Technik Bau GmbH
0 0.9549 EN Reedcliff Engineering Ltd  VS  Reedcliff Engineering Construction Ltd
0 0.9549 EN Bramblehaven Engineering Ltd  VS  Bramblehaven Engineering Construction Ltd
0 0.9545 EN Thistleharbour Engineering Ltd  VS  Thistleharbour Engineering Construction Ltd
0 0.9543 EN Copperfen Engineering Ltd  VS  Copperfen Engineering Construction Ltd
0 0.9538 EN Flintmeadow Engineering Ltd  VS  Flintmeadow Engineering Construction Ltd
```

## Phase W final selection

Owner approved implementation with GLEIF report-only; vendor gates remain. Nested estimates above remain the reported performance. One full-development inner selection (5×3, seed 16214), unchanged grid and objective:

```json
{
  "weights": {
    "cosine": 0.1,
    "core_monge_elkan": 0.85,
    "legal_jaccard": 0.05
  },
  "penalty": 0.1,
  "penalty_cap": 0.6,
  "unmatched_threshold": 0.9,
  "seed": 16214,
  "repeats": 5,
  "folds": 3,
  "candidate_index": 60,
  "objective": "max weakest gate AUC; then macro AUC; then original grid order",
  "training_cv_gate_auc": {
    "company_all": 0.8597150941610175,
    "company_EN": 0.832486969135319,
    "vendor_all": 0.9724162376206783,
    "vendor_EN": 0.9909941917257786,
    "vendor_DE": 0.9696225798035569
  },
  "performance": "Use gates nested estimates above; these full-development selection statistics are not test performance.",
  "input_sha256": "e3fd5dc91587b4f599e30d0d0965904232c423d35e4f55b7e4d6ec0d699c1672",
  "fold_sha256": "1211811d5d17a7243fb0eaca3861d2560a0cc33cec24f43095bd788213b73267"
}
```
