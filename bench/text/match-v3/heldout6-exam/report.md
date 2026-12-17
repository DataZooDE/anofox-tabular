# Heldout6 exam

{"sql": {"FAIL": 14, "PASS": 23, "BLOCKED": 1}, "hf": {"FAIL": 13, "PASS": 24, "BLOCKED": 1}}

| Approved floor | SQL value [95% interval] | SQL support | SQL verdict | HF value [95% interval] | HF support | HF verdict |
|---|---|---|---|---|---|---|
| company/visible/AUC >= .95 | 0.8657666666666667 [0.8193991666666667, 0.9081358333333334] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 397, 'clusters': 100} | FAIL | 0.8657666666666667 [0.8193991666666667, 0.9081358333333334] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 397, 'clusters': 100} | FAIL |
| vendor/overall/AUC >= .95 | 0.923325 [0.9059664583333333, 0.9396672916666666] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 800, 'clusters': 200} | FAIL | 0.923325 [0.9059664583333333, 0.9396672916666666] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 800, 'clusters': 200} | FAIL |
| vendor/EN/AUC >= .95 | 0.9102666666666667 [0.8813666666666666, 0.9373341666666667] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | FAIL | 0.9102666666666667 [0.8813666666666666, 0.9373341666666667] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | FAIL |
| vendor/DE/AUC >= .95 | 0.9326666666666666 [0.9107666666666666, 0.9526333333333333] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | FAIL | 0.9326666666666666 [0.9107666666666666, 0.9526333333333333] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | FAIL |
| person/EN/AUC >= .95 | 0.8858416666666666 [0.8616139341279854, 0.9087955016228788] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 727, 'clusters': 387} | FAIL | 0.8859416666666666 [0.8618753083343581, 0.9088260452936511] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 727, 'clusters': 387} | FAIL |
| person/DE/AUC >= .95 | 0.8021416666666666 [0.7593298380080706, 0.8421608987474581] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 659, 'clusters': 379} | FAIL | 0.8024125 [0.7621763683319523, 0.8413379913482326] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 659, 'clusters': 379} | FAIL |
| address/EN/AUC >= .95 | 0.9497458333333333 [0.9362295700852218, 0.9624153379801174] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 609, 'clusters': 387} | FAIL | 0.9492 [0.9351750263251639, 0.9621662610361732] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 609, 'clusters': 387} | FAIL |
| address/DE/AUC >= .95 | 0.9699541666666667 [0.9601835174610291, 0.9790437187186074] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 759, 'clusters': 379} | PASS | 0.9699541666666667 [0.9601835174610291, 0.9790437187186074] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 759, 'clusters': 379} | PASS |
| material/EN/AUC >= .95 | 0.9792766203703703 [0.9666372974537036, 0.9908680555555556] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 168, 'clusters': 24} | PASS | 0.9792766203703703 [0.9666372974537036, 0.9908680555555556] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 168, 'clusters': 24} | PASS |
| material/DE/AUC >= .95 | 0.9606597222222222 [0.9421235532407408, 0.976400462962963] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 166, 'clusters': 24} | PASS | 0.9606597222222222 [0.9421235532407408, 0.976400462962963] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 166, 'clusters': 24} | PASS |
| records/EN/AUC >= .95 | 0.99925 [0.9983910021586403, 0.9998470596761859] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 35, 'clusters': 387} | PASS | 0.9994 [0.9987055555054102, 0.9998444893123317] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 35, 'clusters': 387} | PASS |
| records/DE/AUC >= .95 | 0.9991416666666667 [0.9980020649113628, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 34, 'clusters': 379} | PASS | 0.9995666666666667 [0.9989300773712854, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 34, 'clusters': 379} | PASS |
| records/EN/positive availability >= .95 | 1.0 None | {'rows': 200, 'families': 4} | PASS | 1.0 None | {'rows': 200, 'families': 4} | PASS |
| material/EN/DN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/PN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/elastomer/zero >= .99 | 0.0 None | {'rows': 120, 'families': 24} | FAIL | 0.0 None | {'rows': 120, 'families': 24} | FAIL |
| material/EN/family/zero >= .99 | 0.0 None | {'rows': 120, 'families': 24} | FAIL | 0.0 None | {'rows': 120, 'families': 24} | FAIL |
| material/EN/grade/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/size/zero >= .99 | 0.0 None | {'rows': 120, 'families': 24} | FAIL | 0.0 None | {'rows': 120, 'families': 24} | FAIL |
| records/DE/positive availability >= .95 | 1.0 None | {'rows': 200, 'families': 4} | PASS | 1.0 None | {'rows': 200, 'families': 4} | PASS |
| material/DE/DN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/PN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/elastomer/zero >= .99 | 0.0 None | {'rows': 120, 'families': 24} | FAIL | 0.0 None | {'rows': 120, 'families': 24} | FAIL |
| material/DE/family/zero >= .99 | 0.0 None | {'rows': 120, 'families': 24} | FAIL | 0.0 None | {'rows': 120, 'families': 24} | FAIL |
| material/DE/grade/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/size/zero >= .99 | 0.0 None | {'rows': 120, 'families': 24} | FAIL | 0.0 None | {'rows': 120, 'families': 24} | FAIL |
| kind/different_kind/exact contract | 1.0 None | {'rows': 80, 'families': 24} | PASS | 1.0 None | {'rows': 80, 'families': 24} | PASS |
| kind/equal_kind/exact contract | 1.0 None | {'rows': 80, 'families': 24} | PASS | 1.0 None | {'rows': 80, 'families': 24} | PASS |
| kind/missing_kind/exact contract | 1.0 None | {'rows': 80, 'families': 24} | PASS | 1.0 None | {'rows': 80, 'families': 24} | PASS |
| edges/a/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/b/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/c/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/d/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/e/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/f/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/g/exact contract | 0.0 None | {'rows': 20, 'families': 10} | FAIL | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/h/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| role evidence zero score effect where testable | None None | 0 | BLOCKED | None None | 0 | BLOCKED |

## Record statuses

```json
{
  "sql": {
    "records/EN/AUC >= .95": {
      "ok": 800
    },
    "records/DE/AUC >= .95": {
      "ok": 800
    }
  },
  "hf": {
    "records/EN/AUC >= .95": {
      "ok": 800
    },
    "records/DE/AUC >= .95": {
      "ok": 800
    }
  }
}
```

## Report only

```json
[
  {
    "cohort": "company/report_only/EN",
    "sql": {
      "value": 0.6130555555555556,
      "interval": [
        0.5197222222222222,
        0.7032430555555556
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "FAIL",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.5996912653058291,
        "minimum": 0.34461522177810683,
        "maximum": 0.9114657879980489,
        "median": 0.6013950455458772
      }
    },
    "hf": {
      "value": 0.6130555555555556,
      "interval": [
        0.5197222222222222,
        0.7032430555555556
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "FAIL",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.5996913393854935,
        "minimum": 0.3446152614405606,
        "maximum": 0.9114658414278048,
        "median": 0.6013950884551444
      }
    }
  },
  {
    "cohort": "material/report_only/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 100,
        "negative": 0,
        "rows": 100,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 100
      },
      "score_summary": {
        "mean": 0.9512090986918952,
        "minimum": 0.9075151228922603,
        "maximum": 0.9917227177631074,
        "median": 0.9571673749596938
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 100,
        "negative": 0,
        "rows": 100,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 100
      },
      "score_summary": {
        "mean": 0.9512091166146108,
        "minimum": 0.9075151131141216,
        "maximum": 0.9917227488224216,
        "median": 0.9571673958763691
      }
    }
  },
  {
    "cohort": "material/report_only/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 100,
        "negative": 0,
        "rows": 100,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 100
      },
      "score_summary": {
        "mean": 0.9512090986918952,
        "minimum": 0.9075151228922603,
        "maximum": 0.9917227177631074,
        "median": 0.9571673749596938
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 100,
        "negative": 0,
        "rows": 100,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 100
      },
      "score_summary": {
        "mean": 0.9512091166146108,
        "minimum": 0.9075151131141216,
        "maximum": 0.9917227488224216,
        "median": 0.9571673958763691
      }
    }
  },
  {
    "cohort": "records_auto/EN",
    "sql": {
      "value": 0.9147166666666666,
      "interval": [
        0.8756125420625257,
        0.9498173793666899
      ],
      "support": {
        "positive": 200,
        "negative": 600,
        "rows": 800,
        "templates": 35,
        "clusters": 387
      },
      "status": "FAIL",
      "statuses": {
        "ok": 784,
        "insufficient": 16
      },
      "score_summary": {
        "mean": 0.5672396366684506,
        "minimum": 0.0,
        "maximum": 1.0000000000000002,
        "median": 0.46303080966613697
      }
    },
    "hf": {
      "status": "BLOCKED",
      "reason": "Frozen Python scorer defines explicit kinds only."
    }
  },
  {
    "cohort": "records_auto/DE",
    "sql": {
      "value": 0.8934166666666666,
      "interval": [
        0.852008531893667,
        0.9320431176764452
      ],
      "support": {
        "positive": 200,
        "negative": 600,
        "rows": 800,
        "templates": 34,
        "clusters": 379
      },
      "status": "FAIL",
      "statuses": {
        "ok": 782,
        "insufficient": 18
      },
      "score_summary": {
        "mean": 0.6074748097423436,
        "minimum": 0.0,
        "maximum": 1.0000000000000002,
        "median": 0.5233472574317966
      }
    },
    "hf": {
      "status": "BLOCKED",
      "reason": "Frozen Python scorer defines explicit kinds only."
    }
  },
  {
    "cohort": "vendor_country/DE",
    "sql": {
      "value": 0.9326666666666666,
      "interval": [
        0.9107666666666666,
        0.9526333333333333
      ],
      "support": {
        "positive": 100,
        "negative": 300,
        "rows": 400,
        "templates": 400,
        "clusters": 100
      },
      "status": "FAIL",
      "statuses": {
        "ok": 400
      },
      "score_summary": {
        "mean": 0.8200997715077767,
        "minimum": 0.5448825365778415,
        "maximum": 1.0,
        "median": 0.8739338996025345
      }
    },
    "hf": {
      "value": 0.9326666666666666,
      "interval": [
        0.9107666666666666,
        0.9526333333333333
      ],
      "support": {
        "positive": 100,
        "negative": 300,
        "rows": 400,
        "templates": 400,
        "clusters": 100
      },
      "status": "FAIL",
      "statuses": {
        "ok": 400
      },
      "score_summary": {
        "mean": 0.8200998453433965,
        "minimum": 0.5448827555464931,
        "maximum": 1.0,
        "median": 0.8739339651818786
      }
    }
  },
  {
    "cohort": "vendor_country/GB",
    "sql": {
      "value": 0.9075,
      "interval": [
        0.870462962962963,
        0.9425
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "FAIL",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.824210721677591,
        "minimum": 0.5524181460438076,
        "maximum": 1.0,
        "median": 0.8698463399588605
      }
    },
    "hf": {
      "value": 0.9075,
      "interval": [
        0.870462962962963,
        0.9425
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "FAIL",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.824210780006199,
        "minimum": 0.5524182707587388,
        "maximum": 1.0,
        "median": 0.8698464139973349
      }
    }
  },
  {
    "cohort": "vendor_country/US",
    "sql": {
      "value": 0.9202083333333333,
      "interval": [
        0.8754166666666666,
        0.960421875
      ],
      "support": {
        "positive": 40,
        "negative": 120,
        "rows": 160,
        "templates": 160,
        "clusters": 40
      },
      "status": "FAIL",
      "statuses": {
        "ok": 160
      },
      "score_summary": {
        "mean": 0.8174212038622108,
        "minimum": 0.5187014625081771,
        "maximum": 1.0,
        "median": 0.8593862789285223
      }
    },
    "hf": {
      "value": 0.9202083333333333,
      "interval": [
        0.8754166666666666,
        0.960421875
      ],
      "support": {
        "positive": 40,
        "negative": 120,
        "rows": 160,
        "templates": 160,
        "clusters": 40
      },
      "status": "FAIL",
      "statuses": {
        "ok": 160
      },
      "score_summary": {
        "mean": 0.8174212486539879,
        "minimum": 0.518701572185053,
        "maximum": 1.0,
        "median": 0.8593863122380209
      }
    }
  },
  {
    "sql": {
      "value": 0.2542372881355932,
      "interval": null,
      "support": {
        "rows": 59,
        "families": 4
      },
      "status": "FAIL"
    },
    "hf": {
      "value": 0.2542372881355932,
      "interval": null,
      "support": {
        "rows": 59,
        "families": 4
      },
      "status": "FAIL"
    },
    "cohort": "address/EN/explicit unit conflicts exact zero",
    "scope": "Additional descriptive diagnostic; the approved heldout6 gate list does not require every gold different-unit label to constitute supported, corroborated parser evidence."
  },
  {
    "sql": {
      "value": 0.024390243902439025,
      "interval": null,
      "support": {
        "rows": 41,
        "families": 2
      },
      "status": "FAIL"
    },
    "hf": {
      "value": 0.024390243902439025,
      "interval": null,
      "support": {
        "rows": 41,
        "families": 2
      },
      "status": "FAIL"
    },
    "cohort": "address/DE/explicit unit conflicts exact zero",
    "scope": "Additional descriptive diagnostic; the approved heldout6 gate list does not require every gold different-unit label to constitute supported, corroborated parser evidence."
  }
]
```

## SQL versus HF

```json
{
  "summary": {
    "max_absolute_delta": 0.1360198186964665,
    "above_1e_3": 513,
    "note": "Numeric agreement excludes null comparisons; status discrepancies and unavailable comparisons are reported per cohort."
  },
  "cohorts": {
    "company": {
      "compared": 640,
      "max_absolute_delta": 2.5366456224418243e-07,
      "above_1e_3": 0,
      "sql_rows": 640,
      "hf_rows": 640,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "vendor": {
      "compared": 800,
      "max_absolute_delta": 2.385226134382634e-07,
      "above_1e_3": 0,
      "sql_rows": 800,
      "hf_rows": 800,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "person": {
      "compared": 1600,
      "max_absolute_delta": 3.7429815069600636e-07,
      "above_1e_3": 0,
      "sql_rows": 1600,
      "hf_rows": 1600,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "address": {
      "compared": 1600,
      "max_absolute_delta": 2.969183077183857e-07,
      "above_1e_3": 0,
      "sql_rows": 1600,
      "hf_rows": 1600,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "material": {
      "compared": 2120,
      "max_absolute_delta": 1.474126684053445e-07,
      "above_1e_3": 0,
      "sql_rows": 2120,
      "hf_rows": 2120,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "records": {
      "compared": 1600,
      "max_absolute_delta": 0.1360198186964665,
      "above_1e_3": 513,
      "sql_rows": 1600,
      "hf_rows": 1600,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "records_auto": {
      "compared": 0,
      "max_absolute_delta": null,
      "above_1e_3": 0,
      "sql_rows": 1600,
      "hf_rows": 0,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "kind": {
      "compared": 240,
      "max_absolute_delta": 9.723215677048813e-08,
      "above_1e_3": 0,
      "sql_rows": 240,
      "hf_rows": 240,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "kind_without_kind": {
      "compared": 240,
      "max_absolute_delta": 9.723215677048813e-08,
      "above_1e_3": 0,
      "sql_rows": 240,
      "hf_rows": 240,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "edges": {
      "compared": 80,
      "max_absolute_delta": 6.091801540986097e-08,
      "above_1e_3": 0,
      "sql_rows": 160,
      "hf_rows": 160,
      "unavailable_comparisons": 80,
      "status_disagreements": 20
    },
    "edges_without_kind": {
      "compared": 80,
      "max_absolute_delta": 6.091801540986097e-08,
      "above_1e_3": 0,
      "sql_rows": 160,
      "hf_rows": 160,
      "unavailable_comparisons": 80,
      "status_disagreements": 20
    }
  }
}
```

## Interpretations

```json
[
  "AUC gates use point estimates; abstentions receive score zero.",
  "Bootstrap: 10000 resamples, seed 625814; material semantic families, otherwise left entity clusters.",
  "Auto records were processed in batches of 100; inferred types can vary between batches.",
  "Independent strict HF reference uses frozen SQL validation primitives as in practice.py; phones use phonenumbers==9.0.43 with customer country hints as in reverify20.py. No neural score is borrowed.",
  "HF unfinished later cohorts were checkpointed using batched host lexical/validation calls before the sequential wrapper reached them; no finished pairs were rescored.",
  "Different-unit negative zero fractions are additional report-only diagnostics, not extra approved gates. Exact edge contracts remain gated as supplied."
]
```

## Provenance

```json
{
  "code_commit": "169f5c5a6078b94ac3f3b4ac39b304271c25871f",
  "data_commit": "44c24e09773036c50d3f3c54d07072d40c09a2b0",
  "extension_sha256": "11f1b349bd71043f1e362dcae3779bb02d6edbd5d9d792abedc73932b4beae1c",
  "cli_sha256": "63768456b06068a93a94ee96b8a29e27e988fcbbf7928fe3539de930f158c7e1",
  "hf_source_pins": {
    "repository": "ibm-granite/granite-embedding-278m-multilingual",
    "revision": "a9cb5338491faf32b73dd17b714a31821c021bbf",
    "files": {
      "1_Pooling/config.json": "d81961da36b56f4a1abfbf59a2469e1c49efa04b94a876908c48780894b0b307",
      "README.md": "5f899714f04d612484d6daeb2c9f9ab93680382ccaa95090643cc691f11c6633",
      "config.json": "1a0e6b783e85be5265ab4fa3a92b79c0d5fd733617fe3d3264411cf3e5d13c8e",
      "model.safetensors": "b522423ae15d1a6fd48c55ef4f599c0c2c0737603da94e4b4815760c2c06ebac",
      "modules.json": "21ddb3037a55ebf4549eb5c1dc44c3f28f10b56ec7f1335c92fd90e5b30d88ac",
      "sentence_bert_config.json": "ed20daeb5b882c3e1f116ce7b3d53e6643d11063aa9baaa31f5ae91770cfad8f",
      "sentencepiece.bpe.model": "cfc8146abe2a0488e9e2a0c56de7952f7c11ab059eca145a0a727afce0db2865",
      "special_tokens_map.json": "378eb3bf733eb16e65792d7e3fda5b8a4631387ca04d2015199c4d4f22ae554d",
      "tokenizer.json": "2a0d7366dd7780ea36cc42431dd74cd79289b783ab01acd33013fcc96865a8e9",
      "tokenizer_config.json": "0b3223bec744a0e449daf1ece51510681d25c935aaf16373039e836c3d94559e"
    },
    "implementation": "transformers==4.57.6; XLMRobertaModel; trust_remote_code=False"
  },
  "reference_file_sha256": {
    "practice16.py": "9792f8a06b49624e678a17bfcb773c002a2daafdd700b4db1c0d6c21c0997a91",
    "rules16.py": "97c9326e72fdc84fd6a4d78679c5fd7b828f62d4b1126b748ac56e87a8c7b4da",
    "reverify20.py": "e74ef7f67e30f4c705584fed015b082d6c6e08603baa2c77e9fe2c51eb41aa87",
    "check_dev_parity.py": "ba4adf7bdb46ac4b40906c73a34401f93cc2eac5f59e82bbc20dfbfd81449063",
    "spike.py": "97e62a69b54bb9c63eed07c17f0319a0cdb759daf929a8a265a8f4effa9505ea",
    "run17.py": "1b8ef6773b9e4c49df1227ea8bd497d79c012a042deb7725d7dcc656767e5851",
    "granite_reference.py": "9abc829ce882b6c184b1ba22ceb06d85374534d221ef619dc91e9f1283578f9d",
    "practice.py": "0b306df1c3ec3624dd73235f4719a55a2f12ed2fd31deafb25a3c3f437e0d21d",
    "scoring_rules.py": "7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511",
    "evaluate19.py": "18775402dcce4c24fc8157ac12efbdb48d47c2f425afe97903985a1febb9fad3"
  },
  "data_manifest_sha256": "929b0c3a6520f294473a075ff814ab7c85b760a9cc2c1457c2054659549c28c2",
  "extension_verification_before": "PASS: verified before STARTED and any scoring",
  "data_manifest_verification_before": "PASS: all entries",
  "extension_verification_after": "/home/jr/.cache/anofox-text-orch/exam6/anofox_tabular.duckdb_extension: OK\n",
  "data_manifest_verification": "test/data/text/match_heldout6/README.md: OK\ntest/data/text/match_heldout6/address_pairs.csv: OK\ntest/data/text/match_heldout6/audit.csv: OK\ntest/data/text/match_heldout6/columns.csv: OK\ntest/data/text/match_heldout6/company_cases.csv: OK\ntest/data/text/match_heldout6/company_pairs.csv: OK\ntest/data/text/match_heldout6/customer_cases.csv: OK\ntest/data/text/match_heldout6/customer_entities.csv: OK\ntest/data/text/match_heldout6/customer_pairs.csv: OK\ntest/data/text/match_heldout6/customers.csv: OK\ntest/data/text/match_heldout6/customers_truth.csv: OK\ntest/data/text/match_heldout6/exclusions.csv: OK\ntest/data/text/match_heldout6/kind_pairs.csv: OK\ntest/data/text/match_heldout6/material_families.csv: OK\ntest/data/text/match_heldout6/material_pairs.csv: OK\ntest/data/text/match_heldout6/materials.csv: OK\ntest/data/text/match_heldout6/pair_cases.csv: OK\ntest/data/text/match_heldout6/person_pairs.csv: OK\ntest/data/text/match_heldout6/record_edge_contracts.csv: OK\ntest/data/text/match_heldout6/seeds.csv: OK\ntest/data/text/match_heldout6/vendor_country_counts.csv: OK\ntest/data/text/match_heldout6/vendor_pairs.csv: OK\ntest/data/text/match_heldout6/vendors.csv: OK\ntest/data/text/match_heldout6/vendors_truth.csv: OK\ntools/text_fixtures/heldout6/check.py: OK\ntools/text_fixtures/heldout6/customers.sql: OK\ntools/text_fixtures/heldout6/customers_heldout6.sql: OK\ntools/text_fixtures/heldout6/generate.py: OK\ntools/text_fixtures/heldout6/heldout6_macros.sql: OK\ntools/text_fixtures/heldout6/regenerate.sh: OK\ntools/text_fixtures/sources/match_heldout6/alias_rule_provenance.json: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_customer_entities.csv: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_exclusions.csv: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_material_mara.csv: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_material_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_material_text_families.csv: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_product_kind_cases.csv: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_product_kind_families.csv: OK\ntools/text_fixtures/sources/match_heldout6/excluded_dev3_seeds.csv: OK\ntools/text_fixtures/sources/match_heldout6/exclusion_source_provenance.json: OK\ntools/text_fixtures/sources/match_heldout6/fetch_candidates.py: OK\ntools/text_fixtures/sources/match_heldout6/frozen_alias_rule.py: OK\ntools/text_fixtures/sources/match_heldout6/gleif_acquisition.json: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_21.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_22.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_23.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_24.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_25.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_26.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_27.jsonl: OK\ntools/text_fixtures/sources/match_heldout6/gleif_candidates_28.jsonl: OK\ntools/text_fixtures/vocab/bearings.csv: OK\ntools/text_fixtures/vocab/heldout2_items.csv: OK\ntools/text_fixtures/vocab/heldout2_places.csv: OK\ntools/text_fixtures/vocab/heldout3_vendor_roots.csv: OK\ntools/text_fixtures/vocab/heldout4_vendor_roots.csv: OK\ntools/text_fixtures/vocab/heldout5_vendor_roots.csv: OK\ntools/text_fixtures/vocab/locations.csv: OK\ntools/text_fixtures/vocab/motor_frames.csv: OK\ntools/text_fixtures/vocab/note_substances.csv: OK\ntools/text_fixtures/vocab/phone_areas.csv: OK\ntools/text_fixtures/vocab/products.csv: OK\ntools/text_fixtures/vocab/substances.csv: OK\ntools/text_fixtures/vocab/unicode_decomposition.csv: OK\ntools/text_fixtures/vocab/words.csv: OK\ntools/text_fixtures/vocabulary.sql: OK\n",
  "data_manifest_ok": true,
  "started": "2026-12-16T22:20:18.761827+00:00",
  "finished": "2026-12-16T22:31:06.044515+00:00",
  "elapsed_seconds": 647.282702,
  "hf_timing": {
    "seconds": 446.0095601081848
  }
}
```
