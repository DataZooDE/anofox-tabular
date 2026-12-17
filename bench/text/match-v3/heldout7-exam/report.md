# Heldout7 exam

{"sql": {"PASS": 33, "FAIL": 1}, "hf": {"PASS": 33, "FAIL": 1}}

| Gate | SQL value [95% interval] | SQL support | SQL verdict | HF value [95% interval] | HF support | HF verdict |
|---|---|---|---|---|---|---|
| vendor/overall/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 800, 'clusters': 200} | PASS | 1.0 [1.0, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 800, 'clusters': 200} | PASS |
| vendor/EN/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS |
| vendor/DE/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS |
| person/EN/AUC >= .95 | 0.999975 [0.9998912540873168, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 785, 'clusters': 407} | PASS | 0.999975 [0.9998912540873168, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 785, 'clusters': 407} | PASS |
| person/DE/AUC >= .95 | 0.999925 [0.9997314013598683, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 783, 'clusters': 393} | PASS | 0.999925 [0.9997314013598683, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 783, 'clusters': 393} | PASS |
| address/EN/AUC >= .95 | 0.9771666666666666 [0.9659923603280713, 0.9868192476625394] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 746, 'clusters': 386} | PASS | 0.9768125 [0.9654555637933568, 0.9866122515404112] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 746, 'clusters': 386} | PASS |
| address/DE/AUC >= .95 | 0.9933083333333333 [0.9876862461552057, 0.9979891362018112] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 787, 'clusters': 370} | PASS | 0.9933083333333333 [0.9876862461552057, 0.9979891362018112] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 787, 'clusters': 370} | PASS |
| material/EN/AUC >= .95 | 0.977019675925926 [0.9636397569444445, 0.988130787037037] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 168, 'clusters': 24} | PASS | 0.977019675925926 [0.9636397569444445, 0.988130787037037] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 168, 'clusters': 24} | PASS |
| material/DE/AUC >= .95 | 0.9273206018518518 [0.9140797164351852, 0.9399363425925926] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 167, 'clusters': 24} | FAIL | 0.9273206018518518 [0.9140797164351852, 0.9399363425925926] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 167, 'clusters': 24} | FAIL |
| records/EN/AUC >= .95 | 0.9998333333333334 [0.9994902114412887, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 35, 'clusters': 397} | PASS | 0.9998333333333334 [0.9994902114412887, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 35, 'clusters': 397} | PASS |
| records/DE/AUC >= .95 | 0.9995416666666667 [0.9988364386535663, 0.9999279318314728] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 36, 'clusters': 380} | PASS | 0.9995416666666667 [0.9988364386535663, 0.9999279318314728] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 36, 'clusters': 380} | PASS |
| records/EN/positive availability >= .95 | 1.0 None | {'rows': 200, 'families': 4} | PASS | 1.0 None | {'rows': 200, 'families': 4} | PASS |
| material/EN/DN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/PN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/elastomer/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/grade/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/EN/size/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| records/DE/positive availability >= .95 | 1.0 None | {'rows': 200, 'families': 4} | PASS | 1.0 None | {'rows': 200, 'families': 4} | PASS |
| material/DE/DN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/PN/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/elastomer/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/grade/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| material/DE/size/zero >= .99 | 1.0 None | {'rows': 120, 'families': 24} | PASS | 1.0 None | {'rows': 120, 'families': 24} | PASS |
| kind/different_kind/exact contract | 1.0 None | {'rows': 80, 'families': 24} | PASS | 1.0 None | {'rows': 80, 'families': 24} | PASS |
| kind/equal_kind/exact contract | 1.0 None | {'rows': 80, 'families': 24} | PASS | 1.0 None | {'rows': 80, 'families': 24} | PASS |
| kind/missing_kind/exact contract | 1.0 None | {'rows': 80, 'families': 24} | PASS | 1.0 None | {'rows': 80, 'families': 24} | PASS |
| edges/a/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/b/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/c/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/d/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/e/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/f/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/g/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |
| edges/h/exact contract | 1.0 None | {'rows': 20, 'families': 10} | PASS | 1.0 None | {'rows': 20, 'families': 10} | PASS |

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
      "value": 0.709503988900451,
      "interval": [
        0.669370794311481,
        0.7519743322927506
      ],
      "support": {
        "positive": 155,
        "negative": 465,
        "rows": 620,
        "templates": 620,
        "clusters": 155
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 620
      },
      "score_summary": {
        "mean": 0.29527383527892326,
        "minimum": 0.0,
        "maximum": 0.9950153975803693,
        "median": 0.2592217688324385
      }
    },
    "hf": {
      "value": 0.709503988900451,
      "interval": [
        0.669370794311481,
        0.7519743322927506
      ],
      "support": {
        "positive": 155,
        "negative": 465,
        "rows": 620,
        "templates": 620,
        "clusters": 155
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 620
      },
      "score_summary": {
        "mean": 0.29527384488346187,
        "minimum": 0.0,
        "maximum": 0.9950154086792687,
        "median": 0.2592217758825061
      }
    }
  },
  {
    "cohort": "company/report_only/UND",
    "sql": {
      "value": 0.7733333333333333,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 15,
        "rows": 20,
        "templates": 20,
        "clusters": 5
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 20
      },
      "score_summary": {
        "mean": 0.1740928262384334,
        "minimum": 0.0,
        "maximum": 0.7248471327470272,
        "median": 0.11417980977602957
      }
    },
    "hf": {
      "value": 0.7733333333333333,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 15,
        "rows": 20,
        "templates": 20,
        "clusters": 5
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 20
      },
      "score_summary": {
        "mean": 0.17409283379111024,
        "minimum": 0.0,
        "maximum": 0.7248471287568188,
        "median": 0.11417981550863787
      }
    }
  },
  {
    "cohort": "person/report_only/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 136,
        "rows": 136,
        "templates": 57,
        "clusters": 86
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 136
      },
      "score_summary": {
        "mean": 0.9999999987969275,
        "minimum": 0.9999999936359947,
        "maximum": 1.0,
        "median": 0.9999999998923224
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 136,
        "rows": 136,
        "templates": 57,
        "clusters": 86
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 136
      },
      "score_summary": {
        "mean": 0.9999999838911722,
        "minimum": 0.999999898213277,
        "maximum": 1.0,
        "median": 1.0
      }
    }
  },
  {
    "cohort": "person/report_only/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 79,
        "rows": 79,
        "templates": 67,
        "clusters": 73
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 79
      },
      "score_summary": {
        "mean": 0.9999999991356558,
        "minimum": 0.9999999961099366,
        "maximum": 1.0,
        "median": 0.9999999995952493
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 79,
        "rows": 79,
        "templates": 67,
        "clusters": 73
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 79
      },
      "score_summary": {
        "mean": 0.9999999724281,
        "minimum": 0.9999998793338885,
        "maximum": 1.0,
        "median": 0.9999999900074983
      }
    }
  },
  {
    "cohort": "address/report_only/DE",
    "sql": {
      "value": 0.6688888888888889,
      "interval": [
        0.016,
        1.0
      ],
      "support": {
        "positive": 30,
        "negative": 30,
        "rows": 60,
        "templates": 4,
        "clusters": 6
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 60
      },
      "score_summary": {
        "mean": 0.8107885938404455,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9728299502049611
      }
    },
    "hf": {
      "value": 0.6688888888888889,
      "interval": [
        0.016,
        1.0
      ],
      "support": {
        "positive": 30,
        "negative": 30,
        "rows": 60,
        "templates": 4,
        "clusters": 6
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 60
      },
      "score_summary": {
        "mean": 0.8107886123941713,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9728299705035603
      }
    }
  },
  {
    "cohort": "address/report_only/EN",
    "sql": {
      "value": 0.8388888888888889,
      "interval": [
        0.3875,
        1.0
      ],
      "support": {
        "positive": 30,
        "negative": 30,
        "rows": 60,
        "templates": 5,
        "clusters": 6
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 60
      },
      "score_summary": {
        "mean": 0.803161493933639,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9562373381123321
      }
    },
    "hf": {
      "value": 0.8388888888888889,
      "interval": [
        0.3875,
        1.0
      ],
      "support": {
        "positive": 30,
        "negative": 30,
        "rows": 60,
        "templates": 5,
        "clusters": 6
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 60
      },
      "score_summary": {
        "mean": 0.8031614848015042,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.956237345482629
      }
    }
  },
  {
    "cohort": "material/report_only/DE",
    "sql": {
      "value": 0.09680316091954023,
      "interval": [
        0.03738259564018109,
        0.16400312273057369
      ],
      "support": {
        "positive": 232,
        "negative": 24,
        "rows": 256,
        "templates": 180,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 256
      },
      "score_summary": {
        "mean": 0.9087536088318294,
        "minimum": 0.8245858031222748,
        "maximum": 0.9851220258666793,
        "median": 0.9189931518329273
      }
    },
    "hf": {
      "value": 0.09680316091954023,
      "interval": [
        0.03738259564018109,
        0.16400312273057369
      ],
      "support": {
        "positive": 232,
        "negative": 24,
        "rows": 256,
        "templates": 180,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 256
      },
      "score_summary": {
        "mean": 0.9087536269042146,
        "minimum": 0.8245858267778194,
        "maximum": 0.9851220030276934,
        "median": 0.918993163946833
      }
    }
  },
  {
    "cohort": "material/report_only/EN",
    "sql": {
      "value": 0.05502136752136752,
      "interval": [
        0.008615035757892901,
        0.1094074175936112
      ],
      "support": {
        "positive": 234,
        "negative": 24,
        "rows": 258,
        "templates": 182,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 258
      },
      "score_summary": {
        "mean": 0.9197751419316027,
        "minimum": 0.8423005613118627,
        "maximum": 0.9851220258666793,
        "median": 0.9242473252953334
      }
    },
    "hf": {
      "value": 0.05502136752136752,
      "interval": [
        0.008615035757892901,
        0.1094074175936112
      ],
      "support": {
        "positive": 234,
        "negative": 24,
        "rows": 258,
        "templates": 182,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 258
      },
      "score_summary": {
        "mean": 0.919775154064536,
        "minimum": 0.8423005373799,
        "maximum": 0.9851220030276934,
        "median": 0.924247313240389
      }
    }
  },
  {
    "cohort": "records_auto/EN",
    "sql": {
      "value": 0.9544333333333334,
      "interval": [
        0.9255001396693943,
        0.9794661119555452
      ],
      "support": {
        "positive": 200,
        "negative": 600,
        "rows": 800,
        "templates": 35,
        "clusters": 397
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 793,
        "insufficient": 7
      },
      "score_summary": {
        "mean": 0.6251512935765452,
        "minimum": 0.0,
        "maximum": 1.0000000000000002,
        "median": 0.5314083907186697
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "reason": "Frozen Python scorer defines explicit kinds only."
    }
  },
  {
    "cohort": "records_auto/DE",
    "sql": {
      "value": 0.9550833333333333,
      "interval": [
        0.9266302419804242,
        0.9796087451870934
      ],
      "support": {
        "positive": 200,
        "negative": 600,
        "rows": 800,
        "templates": 36,
        "clusters": 380
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 794,
        "insufficient": 6
      },
      "score_summary": {
        "mean": 0.6478191233441941,
        "minimum": 0.0,
        "maximum": 1.0000000000000002,
        "median": 0.5649047113018832
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "reason": "Frozen Python scorer defines explicit kinds only."
    }
  },
  {
    "cohort": "vendor_country/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 100,
        "negative": 300,
        "rows": 400,
        "templates": 400,
        "clusters": 100
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 400
      },
      "score_summary": {
        "mean": 0.6374881854638429,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.704785822678164
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 100,
        "negative": 300,
        "rows": 400,
        "templates": 400,
        "clusters": 100
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 400
      },
      "score_summary": {
        "mean": 0.6374882008350744,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.7047858376354998
      }
    }
  },
  {
    "cohort": "vendor_country/GB",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.652010745015393,
        "minimum": 0.11720245704998611,
        "maximum": 1.0,
        "median": 0.7331269376661227
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.652010755012398,
        "minimum": 0.11720247550563101,
        "maximum": 1.0,
        "median": 0.7331269415398943
      }
    }
  },
  {
    "cohort": "vendor_country/US",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 40,
        "negative": 120,
        "rows": 160,
        "templates": 160,
        "clusters": 40
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 160
      },
      "score_summary": {
        "mean": 0.6422466157818147,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.7348692038212796
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 40,
        "negative": 120,
        "rows": 160,
        "templates": 160,
        "clusters": 40
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 160
      },
      "score_summary": {
        "mean": 0.6422466230982072,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.7348692057772679
      }
    }
  },
  {
    "cohort": "surface/abbreviated_street/DE",
    "sql": {
      "value": 0.9962624584717608,
      "interval": [
        0.9864251997095135,
        1.0
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 112,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2521511092213296,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9962624584717608,
      "interval": [
        0.9864251997095135,
        1.0
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 112,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.25215110398091395,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/abbreviated_street/EN",
    "sql": {
      "value": 0.9927826784282278,
      "interval": [
        0.9791100775193798,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 108,
        "clusters": 97
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.2745798382284487,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9927826784282278,
      "interval": [
        0.9791100775193798,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 108,
        "clusters": 97
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.2745798324491268,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/absent_one_side/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8648411785075544,
        "minimum": 0.8245858031222748,
        "maximum": 0.9084215489739015,
        "median": 0.8652385876372506
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8648411822134935,
        "minimum": 0.8245858267778194,
        "maximum": 0.9084215596568987,
        "median": 0.8652385952599377
      }
    }
  },
  {
    "cohort": "surface/absent_one_side/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8885039249207177,
        "minimum": 0.857698757245224,
        "maximum": 0.9167260162900258,
        "median": 0.8880528142555333
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8885039153167362,
        "minimum": 0.8576987628618452,
        "maximum": 0.9167260671920178,
        "median": 0.8880528119518273
      }
    }
  },
  {
    "cohort": "surface/ambiguous_multiple/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.962117997030612,
        "minimum": 0.9570418905135243,
        "maximum": 0.9713072368737311,
        "median": 0.9615362842092428
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9621180280393787,
        "minimum": 0.9570419502331281,
        "maximum": 0.9713072197919679,
        "median": 0.9615363541360097
      }
    }
  },
  {
    "cohort": "surface/ambiguous_multiple/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9680655211696902,
        "minimum": 0.9612316730001728,
        "maximum": 0.9761695824794865,
        "median": 0.9678755332192928
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9680655413478886,
        "minimum": 0.9612317167775801,
        "maximum": 0.9761696194151537,
        "median": 0.9678755595927836
      }
    }
  },
  {
    "cohort": "surface/apartment/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 114,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.24514741696883355,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 114,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.24514742204408876,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/apartment/EN",
    "sql": {
      "value": 0.9882352941176471,
      "interval": [
        0.9654347605519481,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 107,
        "clusters": 104
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2773449036087665,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9864097363083164,
      "interval": [
        0.9603324334119613,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 107,
        "clusters": 104
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2773448991302397,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/bare_postcode/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9265054673488325,
        "minimum": 0.9179146889580911,
        "maximum": 0.9335567341685534,
        "median": 0.9262124318857778
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.926505564327854,
        "minimum": 0.917914661930137,
        "maximum": 0.9335568282740117,
        "median": 0.926212585038598
      }
    }
  },
  {
    "cohort": "surface/bare_postcode/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9427531513347818,
        "minimum": 0.9368712374603472,
        "maximum": 0.9454674939606702,
        "median": 0.9437480168417557
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.94275321123771,
        "minimum": 0.9368713196559109,
        "maximum": 0.9454675202712994,
        "median": 0.9437481306954593
      }
    }
  },
  {
    "cohort": "surface/bare_unit/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 113,
        "clusters": 102
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.243837360667205,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 113,
        "clusters": 102
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.24383735567448508,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/bare_unit/EN",
    "sql": {
      "value": 0.9915797914995991,
      "interval": [
        0.9766522256269011,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 111,
        "clusters": 97
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.2669123059830682,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9915797914995991,
      "interval": [
        0.9766522256269011,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 111,
        "clusters": 97
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.2669123005169122,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/diameter/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9018252873218651,
        "minimum": 0.8988193713409943,
        "maximum": 0.9058129076468239,
        "median": 0.9013550387458243
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9018252936611616,
        "minimum": 0.8988193959030941,
        "maximum": 0.9058128745410032,
        "median": 0.9013550547968775
      }
    }
  },
  {
    "cohort": "surface/diameter/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9134354055577448,
        "minimum": 0.896103262772644,
        "maximum": 0.9289663408611416,
        "median": 0.9144622542880083
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9134354070691456,
        "minimum": 0.8961032886049759,
        "maximum": 0.9289663488315587,
        "median": 0.9144622361978325
      }
    }
  },
  {
    "cohort": "surface/different_house/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.0,
        "minimum": 0.0,
        "maximum": 0.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.0,
        "minimum": 0.0,
        "maximum": 0.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/different_house/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.0,
        "minimum": 0.0,
        "maximum": 0.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.0,
        "minimum": 0.0,
        "maximum": 0.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/different_postcode/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9959958552427504,
        "minimum": 0.9920172005679627,
        "maximum": 0.9968369847300711,
        "median": 0.9965530810156582
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9959958591488561,
        "minimum": 0.99201721894976,
        "maximum": 0.9968370367266756,
        "median": 0.9965530971944507
      }
    }
  },
  {
    "cohort": "surface/different_postcode/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.979373427507513,
        "minimum": 0.967007182263994,
        "maximum": 0.9935773189316496,
        "median": 0.9788883552512384
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9793734276282647,
        "minimum": 0.9670071706939585,
        "maximum": 0.993577267063136,
        "median": 0.9788883282002405
      }
    }
  },
  {
    "cohort": "surface/different_street/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9519455887922555,
        "minimum": 0.9456763095782601,
        "maximum": 0.9589986423374474,
        "median": 0.9515885169611937
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9519456273804959,
        "minimum": 0.9456763870012641,
        "maximum": 0.9589986848702816,
        "median": 0.9515885167054092
      }
    }
  },
  {
    "cohort": "surface/different_street/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9158752339118074,
        "minimum": 0.9102753382080404,
        "maximum": 0.9204144847123064,
        "median": 0.9164964795748927
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 10,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9158751921343946,
        "minimum": 0.9102752598110653,
        "maximum": 0.9204143655637594,
        "median": 0.9164964211543909
      }
    }
  },
  {
    "cohort": "surface/floor_prefix/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 113,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.25270017114102333,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 113,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2527001675231794,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/floor_prefix/EN",
    "sql": {
      "value": 0.9638704318936877,
      "interval": [
        0.9224679881622129,
        0.9939123756627268
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 107,
        "clusters": 104
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2763444351392138,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9638704318936877,
      "interval": [
        0.9222629045101429,
        0.9939123756627268
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 107,
        "clusters": 104
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.27634443165643907,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/floor_suffix/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 113,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.25117656939623606,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 113,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2511765651007444,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/floor_suffix/EN",
    "sql": {
      "value": 0.9692691029900332,
      "interval": [
        0.9376272052689578,
        0.9916910165420062
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 107,
        "clusters": 104
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2945699743207852,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9692691029900332,
      "interval": [
        0.9376272052689578,
        0.9916910165420062
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 107,
        "clusters": 104
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2945699709935059,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/ground_floor/DE",
    "sql": {
      "value": 0.9601328903654485,
      "interval": [
        0.9236357323232323,
        0.98716611819553
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 112,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2954004682908916,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9601328903654485,
      "interval": [
        0.9236357323232323,
        0.98716611819553
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 112,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2954004619852297,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/ground_floor/EN",
    "sql": {
      "value": 0.9460132890365448,
      "interval": [
        0.9028605076451988,
        0.9807954585204641
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 108,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.3127587016217136,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9460132890365448,
      "interval": [
        0.9028605076451988,
        0.9807954585204641
      ],
      "support": {
        "positive": 28,
        "negative": 86,
        "rows": 114,
        "templates": 108,
        "clusters": 98
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.3127586941274431,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/inch_fraction/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8367259149068712,
        "minimum": 0.8298288463358361,
        "maximum": 0.8468750052349833,
        "median": 0.8360281775346324
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8367259020054242,
        "minimum": 0.8298288636919977,
        "maximum": 0.8468750051746741,
        "median": 0.8360281373350866
      }
    }
  },
  {
    "cohort": "surface/inch_fraction/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8636674257412117,
        "minimum": 0.8423005613118627,
        "maximum": 0.8866932274433914,
        "median": 0.8654097495552634
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8636674177091646,
        "minimum": 0.8423005373799,
        "maximum": 0.8866932032533178,
        "median": 0.865409760756251
      }
    }
  },
  {
    "cohort": "surface/labelled_unit/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 115,
        "clusters": 101
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.2464763007521211,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 86,
        "rows": 115,
        "templates": 115,
        "clusters": 101
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 115
      },
      "score_summary": {
        "mean": 0.2464762998461727,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/labelled_unit/EN",
    "sql": {
      "value": 0.9870182555780933,
      "interval": [
        0.9626072214076247,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 108,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.26712353536989786,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9870182555780933,
      "interval": [
        0.9626072214076247,
        1.0
      ],
      "support": {
        "positive": 29,
        "negative": 85,
        "rows": 114,
        "templates": 108,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.2671235258625697,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/length/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9234962839221422,
        "minimum": 0.9161217617972237,
        "maximum": 0.9492331907359188,
        "median": 0.9208561408441231
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9234962876512839,
        "minimum": 0.9161217519591435,
        "maximum": 0.9492332221421513,
        "median": 0.9208561319326731
      }
    }
  },
  {
    "cohort": "surface/length/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9381921094815459,
        "minimum": 0.922472265297289,
        "maximum": 0.95934622291399,
        "median": 0.9356127407212902
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9381921037128361,
        "minimum": 0.922472263028582,
        "maximum": 0.9593462187827687,
        "median": 0.9356127393448077
      }
    }
  },
  {
    "cohort": "surface/matching_unit/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9999999972041234,
        "minimum": 0.9999999924980385,
        "maximum": 1.0,
        "median": 0.9999999981930523
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9999999800437509,
        "minimum": 0.9999999259228307,
        "maximum": 1.0,
        "median": 0.9999999948239313
      }
    }
  },
  {
    "cohort": "surface/matching_unit/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9999999994457592,
        "minimum": 0.9999999955441715,
        "maximum": 1.0,
        "median": 1.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9999999342175505,
        "minimum": 0.9999998479315437,
        "maximum": 1.0,
        "median": 0.9999999444341405
      }
    }
  },
  {
    "cohort": "surface/missing_unit/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9902846544547105,
        "minimum": 0.9866612580724748,
        "maximum": 0.9922043021761744,
        "median": 0.9906958227870262
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9902846434640713,
        "minimum": 0.9866612561368391,
        "maximum": 0.9922043477860799,
        "median": 0.9906957983400695
      }
    }
  },
  {
    "cohort": "surface/missing_unit/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9809671514019733,
        "minimum": 0.971294750962329,
        "maximum": 0.9931006620466407,
        "median": 0.9803674508960833
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9809671435911044,
        "minimum": 0.9712947216207788,
        "maximum": 0.993100628644881,
        "median": 0.9803674373454616
      }
    }
  },
  {
    "cohort": "surface/seal_CR/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9023526721468689,
        "minimum": 0.8845256072356739,
        "maximum": 0.9201797370580638,
        "median": 0.9023526721468689
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9023526611152698,
        "minimum": 0.8845255992368322,
        "maximum": 0.9201797229937074,
        "median": 0.9023526611152698
      }
    }
  },
  {
    "cohort": "surface/seal_CR/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9065648920654141,
        "minimum": 0.8874915739884314,
        "maximum": 0.925638210142397,
        "median": 0.9065648920654141
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9065649223203351,
        "minimum": 0.8874916438039866,
        "maximum": 0.9256382008366838,
        "median": 0.9065649223203351
      }
    }
  },
  {
    "cohort": "surface/seal_EPDM/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.862486372135779,
        "minimum": 0.862486372135779,
        "maximum": 0.862486372135779,
        "median": 0.862486372135779
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8624863651329765,
        "minimum": 0.8624863651329765,
        "maximum": 0.8624863651329765,
        "median": 0.8624863651329765
      }
    }
  },
  {
    "cohort": "surface/seal_EPDM/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8967686074523029,
        "minimum": 0.8967686074523029,
        "maximum": 0.8967686074523029,
        "median": 0.8967686074523029
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8967686207104836,
        "minimum": 0.8967686207104836,
        "maximum": 0.8967686207104836,
        "median": 0.8967686207104836
      }
    }
  },
  {
    "cohort": "surface/seal_FFKM/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.902490704961302,
        "minimum": 0.902490704961302,
        "maximum": 0.902490704961302,
        "median": 0.902490704961302
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9024906863660417,
        "minimum": 0.9024906863660417,
        "maximum": 0.9024906863660417,
        "median": 0.9024906863660417
      }
    }
  },
  {
    "cohort": "surface/seal_FFKM/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9101744049338291,
        "minimum": 0.9101744049338291,
        "maximum": 0.9101744049338291,
        "median": 0.9101744049338291
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9101744281347481,
        "minimum": 0.9101744281347481,
        "maximum": 0.9101744281347481,
        "median": 0.9101744281347481
      }
    }
  },
  {
    "cohort": "surface/seal_FKM/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9141083496077645,
        "minimum": 0.9141083496077645,
        "maximum": 0.9141083496077645,
        "median": 0.9141083496077645
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9141083946109787,
        "minimum": 0.9141083946109787,
        "maximum": 0.9141083946109787,
        "median": 0.9141083946109787
      }
    }
  },
  {
    "cohort": "surface/seal_FKM/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8984341317232376,
        "minimum": 0.8982700073660207,
        "maximum": 0.8985982560804545,
        "median": 0.8984341317232376
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.898434138544902,
        "minimum": 0.8982700424371579,
        "maximum": 0.8985982346526459,
        "median": 0.898434138544902
      }
    }
  },
  {
    "cohort": "surface/seal_FVMQ/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8622301096115216,
        "minimum": 0.8622301096115216,
        "maximum": 0.8622301096115216,
        "median": 0.8622301096115216
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8622301186358584,
        "minimum": 0.8622301186358584,
        "maximum": 0.8622301186358584,
        "median": 0.8622301186358584
      }
    }
  },
  {
    "cohort": "surface/seal_FVMQ/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8803107970470295,
        "minimum": 0.8803107970470295,
        "maximum": 0.8803107970470295,
        "median": 0.8803107970470295
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8803107872462783,
        "minimum": 0.8803107872462783,
        "maximum": 0.8803107872462783,
        "median": 0.8803107872462783
      }
    }
  },
  {
    "cohort": "surface/seal_HNBR/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.882252343626915,
        "minimum": 0.882252343626915,
        "maximum": 0.882252343626915,
        "median": 0.882252343626915
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8822523302561809,
        "minimum": 0.8822523302561809,
        "maximum": 0.8822523302561809,
        "median": 0.8822523302561809
      }
    }
  },
  {
    "cohort": "surface/seal_HNBR/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.89176058402446,
        "minimum": 0.89176058402446,
        "maximum": 0.89176058402446,
        "median": 0.89176058402446
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8917605597714793,
        "minimum": 0.8917605597714793,
        "maximum": 0.8917605597714793,
        "median": 0.8917605597714793
      }
    }
  },
  {
    "cohort": "surface/seal_NBR/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8811147415736849,
        "minimum": 0.8601187068782531,
        "maximum": 0.9021107762691167,
        "median": 0.8811147415736849
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8811147297441284,
        "minimum": 0.860118668237221,
        "maximum": 0.9021107912510359,
        "median": 0.8811147297441284
      }
    }
  },
  {
    "cohort": "surface/seal_NBR/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9110773820390786,
        "minimum": 0.9039197742733682,
        "maximum": 0.918234989804789,
        "median": 0.9110773820390786
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9110773801542175,
        "minimum": 0.9039197581878944,
        "maximum": 0.9182350021205405,
        "median": 0.9110773801542175
      }
    }
  },
  {
    "cohort": "surface/seal_PTFE/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9056768600511587,
        "minimum": 0.9056768600511587,
        "maximum": 0.9056768600511587,
        "median": 0.9056768600511587
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 0,
        "rows": 1,
        "templates": 1,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9056767918023223,
        "minimum": 0.9056767918023223,
        "maximum": 0.9056767918023223,
        "median": 0.9056767918023223
      }
    }
  },
  {
    "cohort": "surface/seal_PTFE/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9358362007813504,
        "minimum": 0.9314690707176921,
        "maximum": 0.9402033308450087,
        "median": 0.9358362007813504
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9358361633318752,
        "minimum": 0.9314690531484104,
        "maximum": 0.9402032735153402,
        "median": 0.9358361633318752
      }
    }
  },
  {
    "cohort": "surface/seal_VMQ/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.865062392948286,
        "minimum": 0.8600793545004619,
        "maximum": 0.8700454313961101,
        "median": 0.865062392948286
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8650623603665205,
        "minimum": 0.8600793356160967,
        "maximum": 0.8700453851169443,
        "median": 0.8650623603665205
      }
    }
  },
  {
    "cohort": "surface/seal_VMQ/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8642827250883173,
        "minimum": 0.8540691177154449,
        "maximum": 0.8744963324611896,
        "median": 0.8642827250883173
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 0,
        "rows": 2,
        "templates": 2,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8642826945382192,
        "minimum": 0.8540691139515569,
        "maximum": 0.8744962751248815,
        "median": 0.8642826945382192
      }
    }
  },
  {
    "cohort": "surface/width_height/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8435995207173473,
        "minimum": 0.8318225142420205,
        "maximum": 0.8606032434837684,
        "median": 0.8422229622723538
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8435995519304421,
        "minimum": 0.8318225540817529,
        "maximum": 0.8606031644771021,
        "median": 0.8422230131077055
      }
    }
  },
  {
    "cohort": "surface/width_height/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8722402144473511,
        "minimum": 0.8580985934135651,
        "maximum": 0.8901454015088218,
        "median": 0.8733000102090452
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 24,
        "negative": 0,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8722402127114742,
        "minimum": 0.8580986122507438,
        "maximum": 0.890145356734521,
        "median": 0.8732999682625731
      }
    }
  },
  {
    "cohort": "GLEIF/no_visible_link",
    "sql": {
      "value": 0.5997222222222223,
      "interval": [
        0.5225925925925926,
        0.6752800925925926
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.12361303630401123,
        "minimum": 0.0,
        "maximum": 0.959309630042576,
        "median": 0.0681910059610849
      }
    },
    "hf": {
      "value": 0.5997222222222223,
      "interval": [
        0.5225925925925926,
        0.6752800925925926
      ],
      "support": {
        "positive": 60,
        "negative": 180,
        "rows": 240,
        "templates": 240,
        "clusters": 60
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 240
      },
      "score_summary": {
        "mean": 0.1236130461913092,
        "minimum": 0.0,
        "maximum": 0.9593096384331111,
        "median": 0.06819102382280215
      }
    }
  },
  {
    "cohort": "GLEIF/visible_link",
    "sql": {
      "value": 0.8435,
      "interval": [
        0.7963991666666667,
        0.888435
      ],
      "support": {
        "positive": 100,
        "negative": 300,
        "rows": 400,
        "templates": 400,
        "clusters": 100
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 400
      },
      "score_summary": {
        "mean": 0.39221126421184593,
        "minimum": 0.0,
        "maximum": 0.9950153975803693,
        "median": 0.3980475978805499
      }
    },
    "hf": {
      "value": 0.8435,
      "interval": [
        0.7963991666666667,
        0.888435
      ],
      "support": {
        "positive": 100,
        "negative": 300,
        "rows": 400,
        "templates": 400,
        "clusters": 100
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 400
      },
      "score_summary": {
        "mean": 0.392211273544136,
        "minimum": 0.0,
        "maximum": 0.9950154086792687,
        "median": 0.39804760986342225
      }
    }
  }
]
```

## SQL versus HF

```json
{
  "summary": {
    "max_absolute_delta": 2.3530835346896595e-07,
    "above_1e_3": 0,
    "note": "Null comparisons are reported separately, alongside all status disagreements."
  },
  "cohorts": {
    "company": {
      "compared": 640,
      "max_absolute_delta": 4.302872735895136e-08,
      "above_1e_3": 0,
      "sql_rows": 640,
      "hf_rows": 640,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "vendor": {
      "compared": 800,
      "max_absolute_delta": 5.313459316980129e-08,
      "above_1e_3": 0,
      "sql_rows": 800,
      "hf_rows": 800,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "person": {
      "compared": 1815,
      "max_absolute_delta": 2.2968673396572825e-07,
      "above_1e_3": 0,
      "sql_rows": 1815,
      "hf_rows": 1815,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "address": {
      "compared": 1720,
      "max_absolute_delta": 2.3530835346896595e-07,
      "above_1e_3": 0,
      "sql_rows": 1720,
      "hf_rows": 1720,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "material": {
      "compared": 2434,
      "max_absolute_delta": 1.9964015207651897e-07,
      "above_1e_3": 0,
      "sql_rows": 2434,
      "hf_rows": 2434,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "records": {
      "compared": 1600,
      "max_absolute_delta": 1.5213527748692002e-07,
      "above_1e_3": 0,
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
      "max_absolute_delta": 1.1143282108161401e-07,
      "above_1e_3": 0,
      "sql_rows": 240,
      "hf_rows": 240,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "kind_without_kind": {
      "compared": 240,
      "max_absolute_delta": 1.1143282108161401e-07,
      "above_1e_3": 0,
      "sql_rows": 240,
      "hf_rows": 240,
      "unavailable_comparisons": 0,
      "status_disagreements": 0
    },
    "edges": {
      "compared": 80,
      "max_absolute_delta": 9.694084457390062e-08,
      "above_1e_3": 0,
      "sql_rows": 160,
      "hf_rows": 160,
      "unavailable_comparisons": 80,
      "status_disagreements": 0
    },
    "edges_without_kind": {
      "compared": 80,
      "max_absolute_delta": 9.694084457390062e-08,
      "above_1e_3": 0,
      "sql_rows": 160,
      "hf_rows": 160,
      "unavailable_comparisons": 80,
      "status_disagreements": 0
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
  "Fresh HF fp32 embeddings; frozen v2.1 company_score; host DuckDB 2.0.1 JW. Finished score rows are never overwritten.",
  "Dimension zero gate uses eligible size negatives; enriched length/diameter/inch controls are report-only as designated by the frozen fixture sidecar. Family is not an attribute gate.",
  "Bootstrap units: left vendor entity, left customer identity for person/records, left address identity for addresses, material family, and left LEI for GLEIF. 10000 replicates, seed 625814. Point AUC is gated; intervals are descriptive.",
  "HF header-less auto has no frozen independent Python detection reference; explicit-reference records are reported separately. No auto equivalence is inferred.",
  "SQL scalar scoring was paused after saved company batches while records ran; only unfinished pairs were resumed. HF embedding work resumed from saved vectors before any HF pair scores were written."
]
```

## Provenance

```json
{
  "code_commit": "f0c5e495d2108d76f3d0eb2b381fa0def16025cd",
  "data_commit": "123baaaab1e76b151f71045a96d4e3fee0e8c7d4",
  "extension_sha256": "d456c41cee90fd2e211e7ff2962f68e8378d8f8d65578cf3b6411009f29eff2b",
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
    "selection.py": "2b2e37114a2b5474539dd868b26a6e0ec7d21bb226189e292cdcdb42e7699515",
    "check_spent6_records_parity.py": "ced7c3334d0add49b0d69269eb820b10be945a39bb90d7387a6550d7872af838",
    "test_company_w.py": "f55ed7d767ccb743b6a6ade4c49290fdb912f907996e67dd178691757073f9fe",
    "kind17.py": "87e0b79dcaa644fb2ac9ef2e9e027eb215d5446ecb358aef1a7da1a4ba92d595",
    "rules16.py": "706b2e8aeb1a76c44073c887a460bc94f99af52a9aef17907b180601cde2b620",
    "reverify20.py": "e74ef7f67e30f4c705584fed015b082d6c6e08603baa2c77e9fe2c51eb41aa87",
    "test_phase_x_reference.py": "8623644d77ae8ae737a7f6a1df9fa00582c20be2024ce13c735a3d3cd2709063",
    "render.py": "e19c1aa3c27c6f475e32ddf58fd2ecd17218e89358fc396eaa33007d48c0ab75",
    "check_dev_parity.py": "4cd7c27f669b6ae20d5793e81527a182d6ea601a12b8bba2e41234fb3d5448a8",
    "test_selection.py": "f1cf3e59cb604f76f3b9b0e6da5152827b0211217d569565892b45152d4c8c8b",
    "check_spent6_parity.py": "ebab805456589b1b445625403db9821e233d5c0cbe9613c9c39186db98b38cbc",
    "test_kind19.py": "f87e88000591bab94f83718a2c19662a2f36fedca55e3c920d7138fb8d2e240d",
    "spike.py": "97e62a69b54bb9c63eed07c17f0319a0cdb759daf929a8a265a8f4effa9505ea",
    "company_v_evaluate.py": "d478d5c5eacc330fd04a76b822167698dee605945c137ff2de40cf9a29e3e08d",
    "kind19.py": "aa1efe5f0798207471dd6eba72a79e40ead503b8c932b7d96515f87a75c1f25b",
    "rejected17.py": "e5825d451d70feb55eb565faf1ce9ba3e5b3d8be783d8fb0ccdbc315c799b8fd",
    "test_address_v2.py": "06bb8c5f8cee86ecfe1b61f1c165eedb5201c83a564b55d512ca9bcb3a3cd68f",
    "check_company_w_records.py": "2185c17e2504b42bbd5e03efbcafce8e816b9e71fbe38f44fac19b10206feaef",
    "company_w_select.py": "486acb4817b2438796b951f6a7f731ee9e715e8bdd3333d51d11fa9f0732828c",
    "run17.py": "1b8ef6773b9e4c49df1227ea8bd497d79c012a042deb7725d7dcc656767e5851",
    "report17.py": "9cb734fab3b4b824956f7d6ba161c1c782268f2d86e66687ed0363af9f7209d2",
    "host_classics.py": "7b0ec9604c6ed8be7179eb00d0c8bad438a1781fcaf023b1d478edf8cf217694",
    "granite_reference.py": "9abc829ce882b6c184b1ba22ceb06d85374534d221ef619dc91e9f1283578f9d",
    "report_practice.py": "026bf89062f2295e5c9298e96a8e055676f3f4368f969edac9e66be46da74514",
    "check_auto_records.py": "dc1bdafc0aa3f4ac24e964d2f2ac271567e5883c62ecedb022d9626c5c11a461",
    "test_kind17.py": "16c2b2d8f2eef2348936c1d2b2534e25c73457a2b72f05e02d6b674eb3ff8510",
    "test_rules16.py": "1318c51d626f19b5254a550c952529b9e7253447d919fb92cc6ef272d67dbda7",
    "check_phase_x_changes.py": "b828668d47634a66fbe2f9a742172483576f43a39778ca8ed2214773e97ec3ba",
    "prepare_selection.py": "d5ad9b61c7684fd048153fa156a0b920230b87d0a86d84dd0b0f3b6150b3e54e",
    "practice.py": "0b306df1c3ec3624dd73235f4719a55a2f12ed2fd31deafb25a3c3f437e0d21d",
    "audit_phones.py": "ff66678b1be09d0550401e8fa5185f5e5e1dc4b82d00398b844b296bf98bf89b",
    "scoring_rules.py": "7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511",
    "compare_host_scores.py": "f0859648598e0dc0d84862d3501fecfbec7de8d53031a3ad47d31551261224c5",
    "company_v_prepare.py": "d6cf7777dfe645da5e183d9dcec15010969b30a08e0044b066609335f685684e",
    "check_scalar_parity.py": "48ed57971b9daca4d2000cb2a7cf549661b5d1b72dc4c188c7f8f3c776552e0f",
    "analyze16.py": "d367e657f1b2bcfeedf80ca82d1c922ee79a3551f35d55c1ca50dd119531fea7",
    "test_check_dev_parity_cli.py": "936570b3aa53239cee347bf096188aa387d448e24f336103e087bd63750c0bdd",
    "evaluate19.py": "18775402dcce4c24fc8157ac12efbdb48d47c2f425afe97903985a1febb9fad3",
    "test_rules_v2.py": "4e9c2d402f12e03a7a104af83114c6a0752b0e51c502d5971ded052c2220fa06",
    "combined_dev_v2.py": "36f146e3fdd683345a280caf6d2503f5a7072efe14dc1efe84a871d88a27b88d",
    "test_spike.py": "01a319861259c5feb6f79357b0b004b2c8465630cab412f9cbcc0eab95d73459",
    "analyze_practice.py": "92b8652cdc1d4d96e87db6b62ced9c04e8edec281a80b29360f833c99e0945ef",
    "report16.py": "b6071835cc44ff3f24d679230dd4d1d0a740ab8832614ef6acc632adf215237c",
    "test_practice.py": "7c312d85c4a7fdb779b1f4e28dd162d66e22e8e0ad32e2ad1e9451741b6e5d1e",
    "company_reference_batch.py": "45b8fbb76bd5b052b5771ee857e1a69a1001c2d353f8c13d676029686fea17e5",
    "select16.py": "53830c27cb8ee069392507190cc0c72db23ac92a4d3c4a993356341386b87d17"
  },
  "data_manifest_sha256": "937220f1c347a361bc2e4ab40cdb542ecce6fd8e4239d8685b8152a626cc1c8e",
  "extension_verification_before": "PASS: verified before STARTED and any scoring",
  "data_manifest_verification_before": "PASS: all entries",
  "extension_verification_after": "anofox_tabular.duckdb_extension: OK\nduckdb: OK\n",
  "data_manifest_verification": "test/data/text/match_heldout7/README.md: OK\ntest/data/text/match_heldout7/address_pairs.csv: OK\ntest/data/text/match_heldout7/audit.csv: OK\ntest/data/text/match_heldout7/columns.csv: OK\ntest/data/text/match_heldout7/company_cases.csv: OK\ntest/data/text/match_heldout7/company_pairs.csv: OK\ntest/data/text/match_heldout7/customer_cases.csv: OK\ntest/data/text/match_heldout7/customer_entities.csv: OK\ntest/data/text/match_heldout7/customer_pairs.csv: OK\ntest/data/text/match_heldout7/customers.csv: OK\ntest/data/text/match_heldout7/customers_truth.csv: OK\ntest/data/text/match_heldout7/exclusions.csv: OK\ntest/data/text/match_heldout7/kind_pairs.csv: OK\ntest/data/text/match_heldout7/material_families.csv: OK\ntest/data/text/match_heldout7/material_pairs.csv: OK\ntest/data/text/match_heldout7/materials.csv: OK\ntest/data/text/match_heldout7/pair_cases.csv: OK\ntest/data/text/match_heldout7/person_pairs.csv: OK\ntest/data/text/match_heldout7/record_edge_contracts.csv: OK\ntest/data/text/match_heldout7/record_report_explicit.csv: OK\ntest/data/text/match_heldout7/record_report_headerless.csv: OK\ntest/data/text/match_heldout7/record_report_schema.csv: OK\ntest/data/text/match_heldout7/seeds.csv: OK\ntest/data/text/match_heldout7/surface_audit.csv: OK\ntest/data/text/match_heldout7/surface_cases.csv: OK\ntest/data/text/match_heldout7/validation.json: OK\ntest/data/text/match_heldout7/vendor_country_counts.csv: OK\ntest/data/text/match_heldout7/vendor_pairs.csv: OK\ntest/data/text/match_heldout7/vendors.csv: OK\ntest/data/text/match_heldout7/vendors_truth.csv: OK\ntools/text_fixtures/heldout7/check.py: OK\ntools/text_fixtures/heldout7/customers.sql: OK\ntools/text_fixtures/heldout7/customers_heldout7.sql: OK\ntools/text_fixtures/heldout7/enrich.py: OK\ntools/text_fixtures/heldout7/filter_source_names.py: OK\ntools/text_fixtures/heldout7/freeze_manifest.py: OK\ntools/text_fixtures/heldout7/generate.py: OK\ntools/text_fixtures/heldout7/heldout7_macros.sql: OK\ntools/text_fixtures/heldout7/pin_exclusions.py: OK\ntools/text_fixtures/heldout7/regenerate.sh: OK\ntools/text_fixtures/sources/match_heldout7/alias_rule_provenance.json: OK\ntools/text_fixtures/sources/match_heldout7/dev3_surface_provenance.json: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_all_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_all_template_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_customer_entities.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_exclusions.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_material_mara.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_material_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_material_text_families.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_product_kind_cases.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_product_kind_families.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_dev3_seeds.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_customer_entities.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_exclusions.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_material_families.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_materials.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_seeds.csv: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout7/excluded_heldout6_template_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout7/excluded_prior_gleif_name_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout7/exclusion_provenance.json: OK\ntools/text_fixtures/sources/match_heldout7/fetch_candidates.py: OK\ntools/text_fixtures/sources/match_heldout7/frozen_alias_rule.py: OK\ntools/text_fixtures/sources/match_heldout7/generation_manifest.json: OK\ntools/text_fixtures/sources/match_heldout7/gleif_acquisition.json: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_29.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_30.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_31.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_32.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_33.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_34.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_35.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_36.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_37.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_38.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_39.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/gleif_candidates_40.jsonl: OK\ntools/text_fixtures/sources/match_heldout7/seal_aliases.csv: OK\ntools/text_fixtures/sources/match_heldout7/seal_aliases_provenance.json: OK\ntools/text_fixtures/vocab/bearings.csv: OK\ntools/text_fixtures/vocab/heldout2_items.csv: OK\ntools/text_fixtures/vocab/heldout2_places.csv: OK\ntools/text_fixtures/vocab/heldout3_vendor_roots.csv: OK\ntools/text_fixtures/vocab/heldout4_vendor_roots.csv: OK\ntools/text_fixtures/vocab/heldout5_vendor_roots.csv: OK\ntools/text_fixtures/vocab/locations.csv: OK\ntools/text_fixtures/vocab/motor_frames.csv: OK\ntools/text_fixtures/vocab/note_substances.csv: OK\ntools/text_fixtures/vocab/phone_areas.csv: OK\ntools/text_fixtures/vocab/products.csv: OK\ntools/text_fixtures/vocab/substances.csv: OK\ntools/text_fixtures/vocab/unicode_decomposition.csv: OK\ntools/text_fixtures/vocab/words.csv: OK\ntools/text_fixtures/vocabulary.sql: OK\n",
  "data_manifest_ok": true,
  "started": "2026-12-17T08:06:44.164849+00:00",
  "finished": "2026-12-17T08:41:37.852057+00:00",
  "elapsed_seconds": 2093.68723,
  "hf_timing": {
    "seconds": 56.480517625808716
  },
  "runner_sha256": {
    "continue_sql.py": "8570ea3c7c6feff3707c5f713d84e6e16b3c2f4db70e8509cba7a6721885649a",
    "run_hf.py": "2b8430e94ee39ffe49c6ddf6ea19d0ab93fa03a3ca52c8b742eadad57c76970d",
    "run_sql.py": "d92ead9ca1b196b8bbc0f254b5cd78a7f405ab64fe53bae4418428ee1e47d7b1",
    "report_exam.py": "1af74caad317648a8cf830fced1f57369678d48094af7fb4f45c0bce7a2f8327",
    "finalize.py": "2eb28053f0388964677e7f1d21666f8233e23e6fe97bd5bc5a82ed491fbf268a",
    "complete.py": "de7ed7f51896fc4b59fb36b8d60436eb42bd9dbf8ad6eb0e691aa7b336f1acb9",
    "run_records.py": "5f91026e3e04eecbdb555e42df014ebcb40f3152e81d4249a07168ba5871086a"
  },
  "frozen_note": "code_sha=f0c5e495d2108d76f3d0eb2b381fa0def16025cd\nheldout7_data_sha=123baaaab1e76b151f71045a96d4e3fee0e8c7d4\nfrozen_at=2026-12-17T09:05:13+01:00\nduckdb_line=v2.0.1 (gated); v1.5.6 not scored\nnote=heldout7 generated 07:39 from the f430c1b spec before the v2.1 freeze; implementation lane verified to have read no heldout7 file (only dev_v3 0ee60b3 and spent heldout6 44c24e0 by commit).\n"
}
```
