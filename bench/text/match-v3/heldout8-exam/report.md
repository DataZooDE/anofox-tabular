# Heldout8 exam

{"sql": {"PASS": 34}, "hf": {"PASS": 34}}

| Gate | SQL value [95% interval] | SQL support | SQL verdict | HF value [95% interval] | HF support | HF verdict |
|---|---|---|---|---|---|---|
| vendor/overall/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 800, 'clusters': 200} | PASS | 1.0 [1.0, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 800, 'clusters': 200} | PASS |
| vendor/EN/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS |
| vendor/DE/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS | 1.0 [1.0, 1.0] | {'positive': 100, 'negative': 300, 'rows': 400, 'templates': 400, 'clusters': 100} | PASS |
| person/EN/AUC >= .95 | 0.99985 [0.9995194052071215, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 785, 'clusters': 399} | PASS | 0.99985 [0.9995194052071215, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 785, 'clusters': 399} | PASS |
| person/DE/AUC >= .95 | 0.9997666666666667 [0.9994094450397979, 0.9999671548077917] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 786, 'clusters': 405} | PASS | 0.9997666666666667 [0.9994094450397979, 0.9999671548077917] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 786, 'clusters': 405} | PASS |
| address/EN/AUC >= .95 | 0.9743083333333333 [0.9636319053100306, 0.9839384642534744] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 739, 'clusters': 381} | PASS | 0.9745208333333333 [0.9640656148208337, 0.9839761193737098] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 739, 'clusters': 381} | PASS |
| address/DE/AUC >= .95 | 0.9910166666666667 [0.9845136756590639, 0.9963724452121802] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 792, 'clusters': 371} | PASS | 0.9908416666666666 [0.9842185401574046, 0.9963103522718919] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 792, 'clusters': 371} | PASS |
| material/EN/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 604, 'clusters': 24} | PASS | 1.0 [1.0, 1.0] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 604, 'clusters': 24} | PASS |
| material/DE/AUC >= .95 | 1.0 [1.0, 1.0] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 601, 'clusters': 24} | PASS | 1.0 [1.0, 1.0] | {'positive': 240, 'negative': 720, 'rows': 960, 'templates': 601, 'clusters': 24} | PASS |
| records/EN/AUC >= .95 | 0.9996666666666667 [0.999133425571869, 0.999954787037163] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 36, 'clusters': 391} | PASS | 0.9996666666666667 [0.999133425571869, 0.999954787037163] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 36, 'clusters': 391} | PASS |
| records/DE/AUC >= .95 | 0.99985 [0.9995594531829267, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 38, 'clusters': 381} | PASS | 0.99985 [0.9995594531829267, 1.0] | {'positive': 200, 'negative': 600, 'rows': 800, 'templates': 38, 'clusters': 381} | PASS |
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

## Report only

```json
[
  {
    "cohort": "company/report_only/EN",
    "sql": {
      "value": 0.7117983229183358,
      "interval": [
        0.6692700822517759,
        0.7541803530417134
      ],
      "support": {
        "positive": 158,
        "negative": 474,
        "rows": 632,
        "templates": 632,
        "clusters": 158
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 632
      },
      "score_summary": {
        "mean": 0.2786967807429577,
        "minimum": 0.0,
        "maximum": 0.995641903740121,
        "median": 0.2285889493379139
      }
    },
    "hf": {
      "value": 0.7117983229183358,
      "interval": [
        0.6692700822517759,
        0.7541803530417134
      ],
      "support": {
        "positive": 158,
        "negative": 474,
        "rows": 632,
        "templates": 632,
        "clusters": 158
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 632
      },
      "score_summary": {
        "mean": 0.27869679285590304,
        "minimum": 0.0,
        "maximum": 0.9956419086814237,
        "median": 0.22858896193674683
      }
    }
  },
  {
    "cohort": "company/report_only/EN-GB",
    "sql": {
      "value": 0.5833333333333334,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 6,
        "rows": 8,
        "templates": 8,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 8
      },
      "score_summary": {
        "mean": 0.18745857878091088,
        "minimum": 0.0,
        "maximum": 0.6471840537403823,
        "median": 0.09146381453909758
      }
    },
    "hf": {
      "value": 0.5833333333333334,
      "interval": null,
      "support": {
        "positive": 2,
        "negative": 6,
        "rows": 8,
        "templates": 8,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 8
      },
      "score_summary": {
        "mean": 0.18745858628936762,
        "minimum": 0.0,
        "maximum": 0.6471840508722586,
        "median": 0.09146382790100793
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
        "negative": 123,
        "rows": 123,
        "templates": 57,
        "clusters": 84
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 123
      },
      "score_summary": {
        "mean": 0.9999999983644368,
        "minimum": 0.9999999946994179,
        "maximum": 1.0,
        "median": 0.9999999984736642
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 123,
        "rows": 123,
        "templates": 57,
        "clusters": 84
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 123
      },
      "score_summary": {
        "mean": 0.9999999785295217,
        "minimum": 0.9999998801848584,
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
        "negative": 83,
        "rows": 83,
        "templates": 70,
        "clusters": 76
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 83
      },
      "score_summary": {
        "mean": 0.9999999991163971,
        "minimum": 0.9999999945532005,
        "maximum": 1.0,
        "median": 1.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 83,
        "rows": 83,
        "templates": 70,
        "clusters": 76
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 83
      },
      "score_summary": {
        "mean": 0.9999999740611896,
        "minimum": 0.9999998773966916,
        "maximum": 1.0,
        "median": 0.9999999885879534
      }
    }
  },
  {
    "cohort": "address/report_only/DE",
    "sql": {
      "value": 0.6666666666666666,
      "interval": [
        0.0,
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
        "mean": 0.8145210216232057,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9865976504398413
      }
    },
    "hf": {
      "value": 0.6666666666666666,
      "interval": [
        0.0,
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
        "mean": 0.8145210462527789,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9865976682708479
      }
    }
  },
  {
    "cohort": "address/report_only/EN",
    "sql": {
      "value": 0.73,
      "interval": [
        0.2,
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
        "mean": 0.8100304013767045,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.963804031861605
      }
    },
    "hf": {
      "value": 0.73,
      "interval": [
        0.2,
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
        "mean": 0.8100304117738701,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9638039896111525
      }
    }
  },
  {
    "cohort": "material/report_only/DE",
    "sql": {
      "value": 0.13389008620689655,
      "interval": [
        0.11494252873563218,
        0.16237717192771908
      ],
      "support": {
        "positive": 232,
        "negative": 48,
        "rows": 280,
        "templates": 204,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 280
      },
      "score_summary": {
        "mean": 0.9174796214443014,
        "minimum": 0.8206830107205918,
        "maximum": 1.0,
        "median": 0.916455744237457
      }
    },
    "hf": {
      "value": 0.13389008620689655,
      "interval": [
        0.11494252873563218,
        0.16237717192771908
      ],
      "support": {
        "positive": 232,
        "negative": 48,
        "rows": 280,
        "templates": 204,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 280
      },
      "score_summary": {
        "mean": 0.9174796571911537,
        "minimum": 0.8206831305115492,
        "maximum": 1.0,
        "median": 0.9164557486870195
      }
    }
  },
  {
    "cohort": "material/report_only/EN",
    "sql": {
      "value": 0.12393162393162394,
      "interval": [
        0.10756972111553785,
        0.14912280701754385
      ],
      "support": {
        "positive": 234,
        "negative": 48,
        "rows": 282,
        "templates": 206,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 282
      },
      "score_summary": {
        "mean": 0.927798946666373,
        "minimum": 0.850198086028525,
        "maximum": 1.0,
        "median": 0.9218194414500364
      }
    },
    "hf": {
      "value": 0.12393162393162394,
      "interval": [
        0.10756972111553785,
        0.14912280701754385
      ],
      "support": {
        "positive": 234,
        "negative": 48,
        "rows": 282,
        "templates": 206,
        "clusters": 33
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 282
      },
      "score_summary": {
        "mean": 0.9277989775224104,
        "minimum": 0.8501981834126792,
        "maximum": 1.0,
        "median": 0.9218195105512687
      }
    }
  },
  {
    "cohort": "records_auto/EN",
    "sql": {
      "value": 0.9996666666666667,
      "interval": [
        0.999133425571869,
        0.999954787037163
      ],
      "support": {
        "positive": 200,
        "negative": 600,
        "rows": 800,
        "templates": 36,
        "clusters": 391
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 800
      },
      "score_summary": {
        "mean": 0.6369942018034626,
        "minimum": 0.31305622902196817,
        "maximum": 1.0,
        "median": 0.5319755743417748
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
      "value": 0.99985,
      "interval": [
        0.9995594531829267,
        1.0
      ],
      "support": {
        "positive": 200,
        "negative": 600,
        "rows": 800,
        "templates": 38,
        "clusters": 381
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 800
      },
      "score_summary": {
        "mean": 0.6525834885326293,
        "minimum": 0.36244592265290326,
        "maximum": 1.0,
        "median": 0.5556848011644392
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
        "mean": 0.667312889868648,
        "minimum": 0.09066132096002871,
        "maximum": 1.0,
        "median": 0.7064949367645639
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
        "mean": 0.667312896859431,
        "minimum": 0.0906613327422866,
        "maximum": 1.0,
        "median": 0.7064949404880352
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
        "mean": 0.6829825731810627,
        "minimum": 0.18066976487438113,
        "maximum": 1.0,
        "median": 0.7599065972815673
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
        "mean": 0.6829825812757068,
        "minimum": 0.18066978925210564,
        "maximum": 1.0,
        "median": 0.7599066082261903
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
        "mean": 0.6747902013767134,
        "minimum": 0.030999147601550203,
        "maximum": 1.0,
        "median": 0.7615011410181366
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
        "mean": 0.6747902087450278,
        "minimum": 0.03099916658628482,
        "maximum": 1.0,
        "median": 0.7615011386230388
      }
    }
  },
  {
    "cohort": "surface/abbreviated_street/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 19,
        "rows": 28,
        "templates": 28,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 28
      },
      "score_summary": {
        "mean": 0.31976683988289917,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 19,
        "rows": 28,
        "templates": 28,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 28
      },
      "score_summary": {
        "mean": 0.3197668310965481,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/abbreviated_street/EN",
    "sql": {
      "value": 0.9851851851851852,
      "interval": null,
      "support": {
        "positive": 12,
        "negative": 45,
        "rows": 57,
        "templates": 53,
        "clusters": 50
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 57
      },
      "score_summary": {
        "mean": 0.24143064256869282,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9814814814814815,
      "interval": null,
      "support": {
        "positive": 12,
        "negative": 45,
        "rows": 57,
        "templates": 53,
        "clusters": 50
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 57
      },
      "score_summary": {
        "mean": 0.24143063669666004,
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8609059833859675,
        "minimum": 0.8319358072620309,
        "maximum": 0.9028754311115157,
        "median": 0.8580211296526152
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8609060292572618,
        "minimum": 0.8319358812096743,
        "maximum": 0.9028754312486703,
        "median": 0.8580212006978737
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.890393149182858,
        "minimum": 0.8674789160285713,
        "maximum": 0.9125816517340302,
        "median": 0.8899059942747888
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8903931794721559,
        "minimum": 0.867478999640704,
        "maximum": 0.9125816164917657,
        "median": 0.8899059715779304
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9577145902163995,
        "minimum": 0.9493012492021383,
        "maximum": 0.9672358943080889,
        "median": 0.9577515640959458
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.957714618213001,
        "minimum": 0.9493012594153745,
        "maximum": 0.9672360064893417,
        "median": 0.9577516017381139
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9651024026117913,
        "minimum": 0.9564928083777635,
        "maximum": 0.9723195477953196,
        "median": 0.964655608235216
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9651024195393093,
        "minimum": 0.9564928776974095,
        "maximum": 0.9723195323832448,
        "median": 0.9646556417652081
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
        "positive": 22,
        "negative": 64,
        "rows": 86,
        "templates": 86,
        "clusters": 76
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 86
      },
      "score_summary": {
        "mean": 0.2480522305688191,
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
        "positive": 22,
        "negative": 64,
        "rows": 86,
        "templates": 86,
        "clusters": 76
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 86
      },
      "score_summary": {
        "mean": 0.24805223710728738,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/apartment/EN",
    "sql": {
      "value": 0.9768115942028985,
      "interval": [
        0.9416424093148231,
        1.0
      ],
      "support": {
        "positive": 23,
        "negative": 60,
        "rows": 83,
        "templates": 81,
        "clusters": 76
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 83
      },
      "score_summary": {
        "mean": 0.3081343411014358,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9768115942028985,
      "interval": [
        0.9416424093148231,
        1.0
      ],
      "support": {
        "positive": 23,
        "negative": 60,
        "rows": 83,
        "templates": 81,
        "clusters": 76
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 83
      },
      "score_summary": {
        "mean": 0.30813433540046287,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/attached_units/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/attached_units/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9162327057500178,
        "minimum": 0.9085204101170431,
        "maximum": 0.9221673019432443,
        "median": 0.917122262469673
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9162328454005966,
        "minimum": 0.9085204696979216,
        "maximum": 0.9221675193117675,
        "median": 0.9171223546428684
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9423509549331758,
        "minimum": 0.9384109461104918,
        "maximum": 0.9452709877178656,
        "median": 0.9433336957214469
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9423510331668412,
        "minimum": 0.9384110385152435,
        "maximum": 0.9452710629159708,
        "median": 0.9433337894060294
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
        "templates": 112,
        "clusters": 100
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.24345910642541127,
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
        "templates": 112,
        "clusters": 100
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 114
      },
      "score_summary": {
        "mean": 0.24345909810312152,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/bare_unit/EN",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 21,
        "negative": 68,
        "rows": 89,
        "templates": 84,
        "clusters": 78
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 89
      },
      "score_summary": {
        "mean": 0.23341481287403265,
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
        "positive": 21,
        "negative": 68,
        "rows": 89,
        "templates": 84,
        "clusters": 78
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 89
      },
      "score_summary": {
        "mean": 0.2334148118709188,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/customer_family_members/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 20,
        "negative": 21,
        "rows": 41,
        "templates": 13,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 41
      },
      "score_summary": {
        "mean": 0.7596650254684163,
        "minimum": 0.39241098624775517,
        "maximum": 0.9999999999556347,
        "median": 0.8333333309460458
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 20,
        "negative": 21,
        "rows": 41,
        "templates": 13,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 41
      },
      "score_summary": {
        "mean": 0.7596650236194054,
        "minimum": 0.3924109794398498,
        "maximum": 1.0,
        "median": 0.8333333333333334
      }
    }
  },
  {
    "cohort": "surface/customer_family_members/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 20,
        "negative": 16,
        "rows": 36,
        "templates": 17,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 36
      },
      "score_summary": {
        "mean": 0.7495841535583707,
        "minimum": 0.4146461673269828,
        "maximum": 0.9999999999999999,
        "median": 0.853449334825314
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 20,
        "negative": 16,
        "rows": 36,
        "templates": 17,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 36
      },
      "score_summary": {
        "mean": 0.7495841548622955,
        "minimum": 0.4146462019553443,
        "maximum": 1.0,
        "median": 0.8534493265874596
      }
    }
  },
  {
    "cohort": "surface/customer_lookalike_company/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 20,
        "negative": 17,
        "rows": 37,
        "templates": 14,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 37
      },
      "score_summary": {
        "mean": 0.7497578892229219,
        "minimum": 0.36244592265290326,
        "maximum": 1.0,
        "median": 0.8947453260570253
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 20,
        "negative": 17,
        "rows": 37,
        "templates": 14,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 37
      },
      "score_summary": {
        "mean": 0.7497578859948011,
        "minimum": 0.3624458423100871,
        "maximum": 1.0,
        "median": 0.8947453287893047
      }
    }
  },
  {
    "cohort": "surface/customer_lookalike_company/EN",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 20,
        "negative": 24,
        "rows": 44,
        "templates": 20,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.7165054105948889,
        "minimum": 0.35257286724998166,
        "maximum": 1.0,
        "median": 0.6325184129805703
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 20,
        "negative": 24,
        "rows": 44,
        "templates": 20,
        "clusters": 20
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.7165054039573827,
        "minimum": 0.3525728597698752,
        "maximum": 0.9999999839469428,
        "median": 0.6325183842560713
      }
    }
  },
  {
    "cohort": "surface/customer_ordinary/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 306,
        "rows": 306,
        "templates": 3,
        "clusters": 181
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 306
      },
      "score_summary": {
        "mean": 0.5240042134506119,
        "minimum": 0.3701338776447921,
        "maximum": 0.8333333333333334,
        "median": 0.5193523138268601
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 306,
        "rows": 306,
        "templates": 3,
        "clusters": 181
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 306
      },
      "score_summary": {
        "mean": 0.524004201045408,
        "minimum": 0.37013383592145177,
        "maximum": 0.8333333162191,
        "median": 0.5193522559945507
      }
    }
  },
  {
    "cohort": "surface/customer_ordinary/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 318,
        "rows": 318,
        "templates": 3,
        "clusters": 191
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 318
      },
      "score_summary": {
        "mean": 0.5131329910686161,
        "minimum": 0.31305622902196817,
        "maximum": 0.8333333333333334,
        "median": 0.4930139799218075
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 318,
        "rows": 318,
        "templates": 3,
        "clusters": 191
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 318
      },
      "score_summary": {
        "mean": 0.5131330001234338,
        "minimum": 0.31305621443563564,
        "maximum": 0.8333333333333334,
        "median": 0.49301400017615915
      }
    }
  },
  {
    "cohort": "surface/customer_same_address_different_unit/DE",
    "sql": {
      "value": 0.9994949494949495,
      "interval": [
        0.9980335230632762,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 99,
        "rows": 179,
        "templates": 32,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 179
      },
      "score_summary": {
        "mean": 0.7265651896514926,
        "minimum": 0.4058975842954716,
        "maximum": 0.9999999999898764,
        "median": 0.6682270059869999
      }
    },
    "hf": {
      "value": 0.9994949494949495,
      "interval": [
        0.9980335230632762,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 99,
        "rows": 179,
        "templates": 32,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 179
      },
      "score_summary": {
        "mean": 0.7265651813206815,
        "minimum": 0.4058975370325395,
        "maximum": 0.9999999973359297,
        "median": 0.6682270018207576
      }
    }
  },
  {
    "cohort": "surface/customer_same_address_different_unit/EN",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 116,
        "rows": 196,
        "templates": 26,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 196
      },
      "score_summary": {
        "mean": 0.6979841682986815,
        "minimum": 0.4026307233081079,
        "maximum": 0.9999999980059304,
        "median": 0.6021224812079562
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 116,
        "rows": 196,
        "templates": 26,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 196
      },
      "score_summary": {
        "mean": 0.6979841760149248,
        "minimum": 0.4026307771108035,
        "maximum": 0.9999999674565968,
        "median": 0.6021225246977502
      }
    }
  },
  {
    "cohort": "surface/customer_same_name_different_person/DE",
    "sql": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 157,
        "rows": 237,
        "templates": 30,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 237
      },
      "score_summary": {
        "mean": 0.72902542032551,
        "minimum": 0.4070270656792614,
        "maximum": 0.9999999999999999,
        "median": 0.7142857118018398
      }
    },
    "hf": {
      "value": 1.0,
      "interval": [
        1.0,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 157,
        "rows": 237,
        "templates": 30,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 237
      },
      "score_summary": {
        "mean": 0.7290254083072368,
        "minimum": 0.4070270851408878,
        "maximum": 1.0,
        "median": 0.714285707539957
      }
    }
  },
  {
    "cohort": "surface/customer_same_name_different_person/EN",
    "sql": {
      "value": 0.9988095238095238,
      "interval": [
        0.9958333333333333,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 126,
        "rows": 206,
        "templates": 28,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 206
      },
      "score_summary": {
        "mean": 0.7335092509812232,
        "minimum": 0.3811565292215686,
        "maximum": 1.0,
        "median": 0.714285714081974
      }
    },
    "hf": {
      "value": 0.9988095238095238,
      "interval": [
        0.9958333333333333,
        1.0
      ],
      "support": {
        "positive": 80,
        "negative": 126,
        "rows": 206,
        "templates": 28,
        "clusters": 80
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 206
      },
      "score_summary": {
        "mean": 0.7335092476882407,
        "minimum": 0.3811565672137553,
        "maximum": 1.0,
        "median": 0.7142857035988172
      }
    }
  },
  {
    "cohort": "surface/decimal_thread/DE",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
    "cohort": "surface/decimal_thread/EN",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9167118900813476,
        "minimum": 0.9112193089501389,
        "maximum": 0.921205030947231,
        "median": 0.916386798091818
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9167118747613835,
        "minimum": 0.9112192859400348,
        "maximum": 0.9212049667757896,
        "median": 0.9163867666705475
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9362234822750977,
        "minimum": 0.9308792591362302,
        "maximum": 0.9437010019758525,
        "median": 0.9355580411627198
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9362234873928964,
        "minimum": 0.930879318167656,
        "maximum": 0.9437010781608319,
        "median": 0.9355580350689987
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
      "status": "BLOCKED",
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
      "status": "BLOCKED",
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
      "status": "BLOCKED",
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
      "status": "BLOCKED",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9970894677585906,
        "minimum": 0.9943079561090221,
        "maximum": 0.9976737791070371,
        "median": 0.9975304395592091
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9970894692320765,
        "minimum": 0.9943078758937746,
        "maximum": 0.9976738380064873,
        "median": 0.9975304748013234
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9796814163114984,
        "minimum": 0.9684667877093581,
        "maximum": 0.9929838682594445,
        "median": 0.9788416047105606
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9796814275172497,
        "minimum": 0.9684667053372416,
        "maximum": 0.9929838751193694,
        "median": 0.9788416338656067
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9817138556248448,
        "minimum": 0.9784614662660188,
        "maximum": 0.984401345601243,
        "median": 0.9818681267208589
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9817138655627184,
        "minimum": 0.9784614759818615,
        "maximum": 0.984401378136072,
        "median": 0.9818681601873265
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9565885562571934,
        "minimum": 0.9532623912275988,
        "maximum": 0.959141276013852,
        "median": 0.9568793581293515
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9565885454943099,
        "minimum": 0.9532623539907303,
        "maximum": 0.9591412738850635,
        "median": 0.9568793330042288
      }
    }
  },
  {
    "cohort": "surface/dimension_as_code/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
    "cohort": "surface/dimension_as_code/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/dimension_as_code__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 44,
        "rows": 44,
        "templates": 22,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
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
        "negative": 44,
        "rows": 44,
        "templates": 22,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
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
    "cohort": "surface/equal_code/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/equal_code/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/floor_prefix/DE",
    "sql": {
      "value": 0.9874213836477987,
      "interval": null,
      "support": {
        "positive": 18,
        "negative": 53,
        "rows": 71,
        "templates": 70,
        "clusters": 68
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 71
      },
      "score_summary": {
        "mean": 0.2633792758152992,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9874213836477987,
      "interval": null,
      "support": {
        "positive": 18,
        "negative": 53,
        "rows": 71,
        "templates": 70,
        "clusters": 68
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 71
      },
      "score_summary": {
        "mean": 0.26337927745861756,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/floor_prefix/EN",
    "sql": {
      "value": 0.9946524064171123,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 55,
        "rows": 72,
        "templates": 70,
        "clusters": 70
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 72
      },
      "score_summary": {
        "mean": 0.24557349787137386,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9946524064171123,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 55,
        "rows": 72,
        "templates": 70,
        "clusters": 70
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 72
      },
      "score_summary": {
        "mean": 0.24557349536150536,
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
        "positive": 20,
        "negative": 52,
        "rows": 72,
        "templates": 70,
        "clusters": 64
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 72
      },
      "score_summary": {
        "mean": 0.2740801219331452,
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
        "positive": 20,
        "negative": 52,
        "rows": 72,
        "templates": 70,
        "clusters": 64
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 72
      },
      "score_summary": {
        "mean": 0.2740801264697707,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/floor_suffix/EN",
    "sql": {
      "value": 0.9757727652464494,
      "interval": null,
      "support": {
        "positive": 19,
        "negative": 63,
        "rows": 82,
        "templates": 78,
        "clusters": 73
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 82
      },
      "score_summary": {
        "mean": 0.2529304701573999,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9757727652464494,
      "interval": null,
      "support": {
        "positive": 19,
        "negative": 63,
        "rows": 82,
        "templates": 78,
        "clusters": 73
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 82
      },
      "score_summary": {
        "mean": 0.2529304680208715,
        "minimum": 0.0,
        "maximum": 0.9999999640409225,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/ground_floor/DE",
    "sql": {
      "value": 0.9085631349782293,
      "interval": [
        0.8345565309457117,
        0.9704918686432923
      ],
      "support": {
        "positive": 26,
        "negative": 53,
        "rows": 79,
        "templates": 78,
        "clusters": 71
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 79
      },
      "score_summary": {
        "mean": 0.3973651038120304,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9085631349782293,
      "interval": [
        0.8345565309457117,
        0.9704918686432923
      ],
      "support": {
        "positive": 26,
        "negative": 53,
        "rows": 79,
        "templates": 78,
        "clusters": 71
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 79
      },
      "score_summary": {
        "mean": 0.39736511383890016,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/ground_floor/EN",
    "sql": {
      "value": 0.9375,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 64,
        "rows": 81,
        "templates": 78,
        "clusters": 74
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 81
      },
      "score_summary": {
        "mean": 0.2934789862376483,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9375,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 64,
        "rows": 81,
        "templates": 78,
        "clusters": 74
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 81
      },
      "score_summary": {
        "mean": 0.2934789747414485,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_0/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9231435376664953,
        "minimum": 0.9197245872590543,
        "maximum": 0.9258214049937229,
        "median": 0.9235593342594691
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9231436016784598,
        "minimum": 0.9197246784065545,
        "maximum": 0.9258214955872202,
        "median": 0.9235594029938365
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_0/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9231435376664953,
        "minimum": 0.9197245872590543,
        "maximum": 0.9258214049937229,
        "median": 0.9235593342594691
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9231436016784598,
        "minimum": 0.9197246784065545,
        "maximum": 0.9258214955872202,
        "median": 0.9235594029938365
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_1/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9060215419738572,
        "minimum": 0.9040826701258843,
        "maximum": 0.9087331801293673,
        "median": 0.9058493104167133
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9060216666874439,
        "minimum": 0.9040828176308331,
        "maximum": 0.9087332485287267,
        "median": 0.9058494728797241
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_1/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9060215419738572,
        "minimum": 0.9040826701258843,
        "maximum": 0.9087331801293673,
        "median": 0.9058493104167133
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9060216666874439,
        "minimum": 0.9040828176308331,
        "maximum": 0.9087332485287267,
        "median": 0.9058494728797241
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_10/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.910088971792282,
        "minimum": 0.9083002116751971,
        "maximum": 0.911796840934258,
        "median": 0.9101294172798364
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9100890474747794,
        "minimum": 0.9083002533091533,
        "maximum": 0.9117969329112201,
        "median": 0.9101295018393721
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_10/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.910088971792282,
        "minimum": 0.9083002116751971,
        "maximum": 0.911796840934258,
        "median": 0.9101294172798364
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9100890474747794,
        "minimum": 0.9083002533091533,
        "maximum": 0.9117969329112201,
        "median": 0.9101295018393721
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_11/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8959042868871661,
        "minimum": 0.8949858988518974,
        "maximum": 0.8982401385902744,
        "median": 0.8951955550532462
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8959043150403803,
        "minimum": 0.8949859580151406,
        "maximum": 0.8982401438379531,
        "median": 0.8951955791542139
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_11/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8959042868871661,
        "minimum": 0.8949858988518974,
        "maximum": 0.8982401385902744,
        "median": 0.8951955550532462
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8959043150403803,
        "minimum": 0.8949859580151406,
        "maximum": 0.8982401438379531,
        "median": 0.8951955791542139
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_12/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9466724519820877,
        "minimum": 0.9446453811027683,
        "maximum": 0.9475498075494367,
        "median": 0.9472473096380727
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9466725007672445,
        "minimum": 0.9446454705990713,
        "maximum": 0.9475498929535646,
        "median": 0.9472473197581711
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_12/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9466724519820877,
        "minimum": 0.9446453811027683,
        "maximum": 0.9475498075494367,
        "median": 0.9472473096380727
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9466725007672445,
        "minimum": 0.9446454705990713,
        "maximum": 0.9475498929535646,
        "median": 0.9472473197581711
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_13/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9558047009259429,
        "minimum": 0.9548226122572625,
        "maximum": 0.9564042554801345,
        "median": 0.9559959679831873
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9558047570418302,
        "minimum": 0.954822656286586,
        "maximum": 0.9564043434126261,
        "median": 0.9559960142340544
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_13/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9558047009259429,
        "minimum": 0.9548226122572625,
        "maximum": 0.9564042554801345,
        "median": 0.9559959679831873
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9558047570418302,
        "minimum": 0.954822656286586,
        "maximum": 0.9564043434126261,
        "median": 0.9559960142340544
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_14/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9425471145235061,
        "minimum": 0.9408542038968408,
        "maximum": 0.9438796729779225,
        "median": 0.9427272906096307
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.942547141380203,
        "minimum": 0.940854227346318,
        "maximum": 0.943879670988916,
        "median": 0.9427273335927892
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_14/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9425471145235061,
        "minimum": 0.9408542038968408,
        "maximum": 0.9438796729779225,
        "median": 0.9427272906096307
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.942547141380203,
        "minimum": 0.940854227346318,
        "maximum": 0.943879670988916,
        "median": 0.9427273335927892
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_15/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9109562814514975,
        "minimum": 0.9094185970426962,
        "maximum": 0.9129160168602187,
        "median": 0.9107452559515377
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9109563723668104,
        "minimum": 0.9094186871955141,
        "maximum": 0.9129161144899849,
        "median": 0.9107453438908713
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_15/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9109562814514975,
        "minimum": 0.9094185970426962,
        "maximum": 0.9129160168602187,
        "median": 0.9107452559515377
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9109563723668104,
        "minimum": 0.9094186871955141,
        "maximum": 0.9129161144899849,
        "median": 0.9107453438908713
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_16/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9453843773062806,
        "minimum": 0.9439564186055338,
        "maximum": 0.9475500309892433,
        "median": 0.9450155298151727
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9453844196783328,
        "minimum": 0.9439564123271975,
        "maximum": 0.9475500796052196,
        "median": 0.945015593390457
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_16/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9453843773062806,
        "minimum": 0.9439564186055338,
        "maximum": 0.9475500309892433,
        "median": 0.9450155298151727
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9453844196783328,
        "minimum": 0.9439564123271975,
        "maximum": 0.9475500796052196,
        "median": 0.945015593390457
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_17/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8983178111213669,
        "minimum": 0.8958458642259415,
        "maximum": 0.9007465180501572,
        "median": 0.8983394311046844
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8983179430094157,
        "minimum": 0.8958459872510309,
        "maximum": 0.900746597213811,
        "median": 0.8983395937864105
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_17/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8983178111213669,
        "minimum": 0.8958458642259415,
        "maximum": 0.9007465180501572,
        "median": 0.8983394311046844
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8983179430094157,
        "minimum": 0.8958459872510309,
        "maximum": 0.900746597213811,
        "median": 0.8983395937864105
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_18/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.930917697225824,
        "minimum": 0.9283123160251403,
        "maximum": 0.9338870055055409,
        "median": 0.9307357336863074
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9309177717954251,
        "minimum": 0.9283123610591304,
        "maximum": 0.9338870841730575,
        "median": 0.9307358209747563
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_18/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.930917697225824,
        "minimum": 0.9283123160251403,
        "maximum": 0.9338870055055409,
        "median": 0.9307357336863074
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9309177717954251,
        "minimum": 0.9283123610591304,
        "maximum": 0.9338870841730575,
        "median": 0.9307358209747563
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_19/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9345161760618796,
        "minimum": 0.933516834732191,
        "maximum": 0.9350711272031589,
        "median": 0.9347383711560842
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9345162193517442,
        "minimum": 0.933516929421675,
        "maximum": 0.9350712033231419,
        "median": 0.93473837233108
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_19/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9345161760618796,
        "minimum": 0.933516834732191,
        "maximum": 0.9350711272031589,
        "median": 0.9347383711560842
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9345162193517442,
        "minimum": 0.933516929421675,
        "maximum": 0.9350712033231419,
        "median": 0.93473837233108
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_2/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9101964976150697,
        "minimum": 0.9074647865372509,
        "maximum": 0.9131469316180311,
        "median": 0.910591075044363
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9101965792781899,
        "minimum": 0.9074648724188419,
        "maximum": 0.9131469644786134,
        "median": 0.9105911739682344
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_2/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9101964976150697,
        "minimum": 0.9074647865372509,
        "maximum": 0.9131469316180311,
        "median": 0.910591075044363
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.9101965792781899,
        "minimum": 0.9074648724188419,
        "maximum": 0.9131469644786134,
        "median": 0.9105911739682344
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_20/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9061245826534052,
        "minimum": 0.9035801623713161,
        "maximum": 0.9081812669063328,
        "median": 0.9063684506679859
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9061246433756773,
        "minimum": 0.9035802357517131,
        "maximum": 0.9081812792185382,
        "median": 0.906368529266229
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_20/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9061245826534052,
        "minimum": 0.9035801623713161,
        "maximum": 0.9081812669063328,
        "median": 0.9063684506679859
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9061246433756773,
        "minimum": 0.9035802357517131,
        "maximum": 0.9081812792185382,
        "median": 0.906368529266229
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_21/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9229334673810696,
        "minimum": 0.9214524602175744,
        "maximum": 0.9243257662139235,
        "median": 0.9229778215463902
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9229335304967048,
        "minimum": 0.921452550621547,
        "maximum": 0.924325803388686,
        "median": 0.922977883988293
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_21/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9229334673810696,
        "minimum": 0.9214524602175744,
        "maximum": 0.9243257662139235,
        "median": 0.9229778215463902
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9229335304967048,
        "minimum": 0.921452550621547,
        "maximum": 0.924325803388686,
        "median": 0.922977883988293
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_22/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9537964029630379,
        "minimum": 0.9529248414637482,
        "maximum": 0.9545662855430754,
        "median": 0.9538472424226643
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9537964537224984,
        "minimum": 0.9529249420373473,
        "maximum": 0.9545662799165311,
        "median": 0.9538472964680578
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_22/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9537964029630379,
        "minimum": 0.9529248414637482,
        "maximum": 0.9545662855430754,
        "median": 0.9538472424226643
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9537964537224984,
        "minimum": 0.9529249420373473,
        "maximum": 0.9545662799165311,
        "median": 0.9538472964680578
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_23/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9166547244103281,
        "minimum": 0.91442097891767,
        "maximum": 0.9184964855037302,
        "median": 0.9168507166099562
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9166547571034813,
        "minimum": 0.9144209866588999,
        "maximum": 0.9184964985997928,
        "median": 0.9168507715776164
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_23/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9166547244103281,
        "minimum": 0.91442097891767,
        "maximum": 0.9184964855037302,
        "median": 0.9168507166099562
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9166547571034813,
        "minimum": 0.9144209866588999,
        "maximum": 0.9184964985997928,
        "median": 0.9168507715776164
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_3/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.8883529915438915,
        "minimum": 0.8848364289099424,
        "maximum": 0.8918013722662111,
        "median": 0.8883914039151467
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.8883531210275665,
        "minimum": 0.8848365072691824,
        "maximum": 0.8918014770986233,
        "median": 0.8883915284525836
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_3/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.8883529915438915,
        "minimum": 0.8848364289099424,
        "maximum": 0.8918013722662111,
        "median": 0.8883914039151467
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 5,
        "negative": 0,
        "rows": 5,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 5
      },
      "score_summary": {
        "mean": 0.8883531210275665,
        "minimum": 0.8848365072691824,
        "maximum": 0.8918014770986233,
        "median": 0.8883915284525836
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_4/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8873192738953674,
        "minimum": 0.8835693447364892,
        "maximum": 0.8906323397945021,
        "median": 0.8875377055252391
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8873193352343076,
        "minimum": 0.88356937982915,
        "maximum": 0.8906324030111796,
        "median": 0.8875377790484503
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_4/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8873192738953674,
        "minimum": 0.8835693447364892,
        "maximum": 0.8906323397945021,
        "median": 0.8875377055252391
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.8873193352343076,
        "minimum": 0.88356937982915,
        "maximum": 0.8906324030111796,
        "median": 0.8875377790484503
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_5/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9183460134811584,
        "minimum": 0.9159764806514505,
        "maximum": 0.9209796878530508,
        "median": 0.918213942710066
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9183460839073927,
        "minimum": 0.9159765555402428,
        "maximum": 0.9209797276276721,
        "median": 0.9182140262308279
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_5/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9183460134811584,
        "minimum": 0.9159764806514505,
        "maximum": 0.9209796878530508,
        "median": 0.918213942710066
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9183460839073927,
        "minimum": 0.9159765555402428,
        "maximum": 0.9209797276276721,
        "median": 0.9182140262308279
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_6/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9207781804138595,
        "minimum": 0.919620403236731,
        "maximum": 0.9218803910073428,
        "median": 0.920805963705682
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9207782514337393,
        "minimum": 0.9196204872605034,
        "maximum": 0.9218804506754263,
        "median": 0.9208060338995137
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_6/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9207781804138595,
        "minimum": 0.919620403236731,
        "maximum": 0.9218803910073428,
        "median": 0.920805963705682
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9207782514337393,
        "minimum": 0.9196204872605034,
        "maximum": 0.9218804506754263,
        "median": 0.9208060338995137
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_7/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9079431192459417,
        "minimum": 0.9058687640986232,
        "maximum": 0.9101559608893599,
        "median": 0.9078738759978918
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9079432006262441,
        "minimum": 0.9058688908103003,
        "maximum": 0.9101560219518979,
        "median": 0.9078739448713891
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_7/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9079431192459417,
        "minimum": 0.9058687640986232,
        "maximum": 0.9101559608893599,
        "median": 0.9078738759978918
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9079432006262441,
        "minimum": 0.9058688908103003,
        "maximum": 0.9101560219518979,
        "median": 0.9078739448713891
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_8/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9128779081553657,
        "minimum": 0.9103767089562957,
        "maximum": 0.914792174748565,
        "median": 0.913171374458301
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9128779540035575,
        "minimum": 0.910376736527994,
        "maximum": 0.914792249494528,
        "median": 0.913171414995854
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_8/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9128779081553657,
        "minimum": 0.9103767089562957,
        "maximum": 0.914792174748565,
        "median": 0.913171374458301
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9128779540035575,
        "minimum": 0.910376736527994,
        "maximum": 0.914792249494528,
        "median": 0.913171414995854
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_9/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9229072557723703,
        "minimum": 0.9207445431559348,
        "maximum": 0.924246271857239,
        "median": 0.9233191040381538
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.922907284490323,
        "minimum": 0.9207445846479494,
        "maximum": 0.9242463165022676,
        "median": 0.9233191184055375
      }
    }
  },
  {
    "cohort": "surface/h8_equipment_9/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.9229072557723703,
        "minimum": 0.9207445431559348,
        "maximum": 0.924246271857239,
        "median": 0.9233191040381538
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 4,
        "negative": 0,
        "rows": 4,
        "templates": 1,
        "clusters": 1
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.922907284490323,
        "minimum": 0.9207445846479494,
        "maximum": 0.9242463165022676,
        "median": 0.9233191184055375
      }
    }
  },
  {
    "cohort": "surface/hyphen_code/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
    "cohort": "surface/hyphen_code/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.8169805240196762,
        "minimum": 0.0,
        "maximum": 0.8922233708244962,
        "median": 0.8911133970461849
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.8169805311887338,
        "minimum": 0.0,
        "maximum": 0.8922233177707918,
        "median": 0.8911133142036921
      }
    }
  },
  {
    "cohort": "surface/hyphen_code__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 36,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9019811837355577,
        "minimum": 0.8520279064223962,
        "maximum": 0.9899863745671152,
        "median": 0.8899990578656675
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 36,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9019811829051931,
        "minimum": 0.852027919306943,
        "maximum": 0.9899863176939622,
        "median": 0.8899990331933014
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8304177863428812,
        "minimum": 0.8206830107205918,
        "maximum": 0.8385000265692097,
        "median": 0.8325904364140337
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8304178415947496,
        "minimum": 0.8206831305115492,
        "maximum": 0.838500039592383,
        "median": 0.8325904656189171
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8634076316485615,
        "minimum": 0.850198086028525,
        "maximum": 0.8824768373502544,
        "median": 0.8620540873805382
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8634076407841659,
        "minimum": 0.8501981834126792,
        "maximum": 0.882476863218824,
        "median": 0.8620540803456569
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
        "positive": 22,
        "negative": 57,
        "rows": 79,
        "templates": 79,
        "clusters": 73
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 79
      },
      "score_summary": {
        "mean": 0.27075586212692676,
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
        "positive": 22,
        "negative": 57,
        "rows": 79,
        "templates": 79,
        "clusters": 73
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 79
      },
      "score_summary": {
        "mean": 0.2707558613442331,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/labelled_unit/EN",
    "sql": {
      "value": 0.981875,
      "interval": [
        0.9561616824233069,
        1.0
      ],
      "support": {
        "positive": 25,
        "negative": 64,
        "rows": 89,
        "templates": 84,
        "clusters": 82
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 89
      },
      "score_summary": {
        "mean": 0.31721506318892145,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.981875,
      "interval": [
        0.9561616824233069,
        1.0
      ],
      "support": {
        "positive": 25,
        "negative": 64,
        "rows": 89,
        "templates": 84,
        "clusters": 82
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 89
      },
      "score_summary": {
        "mean": 0.31721505284025964,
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9999999991235078,
        "minimum": 0.9999999968372562,
        "maximum": 1.0,
        "median": 0.9999999995623892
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9999999823068277,
        "minimum": 0.9999998815053617,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9999999987258222,
        "minimum": 0.9999999956778589,
        "maximum": 1.0,
        "median": 0.9999999988247026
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9999999821917284,
        "minimum": 0.9999999103527897,
        "maximum": 1.0,
        "median": 1.0
      }
    }
  },
  {
    "cohort": "surface/masked_code/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
    "cohort": "surface/masked_code/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/masked_code__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 44,
        "rows": 44,
        "templates": 22,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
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
        "negative": 44,
        "rows": 44,
        "templates": 22,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.999999998375609,
        "minimum": 0.9999999950785686,
        "maximum": 1.0,
        "median": 0.9999999989363177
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9999999785967194,
        "minimum": 0.9999998761510582,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.999999998926883,
        "minimum": 0.9999999912531468,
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9999999878056023,
        "minimum": 0.9999999357421174,
        "maximum": 1.0,
        "median": 1.0
      }
    }
  },
  {
    "cohort": "surface/missing_code/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 3,
        "rows": 3,
        "templates": 3,
        "clusters": 3
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 3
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
        "negative": 3,
        "rows": 3,
        "templates": 3,
        "clusters": 3
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 3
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
    "cohort": "surface/missing_code/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/missing_code__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 45,
        "rows": 45,
        "templates": 23,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 45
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
        "negative": 45,
        "rows": 45,
        "templates": 23,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 45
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.992090102230172,
        "minimum": 0.9887939552784394,
        "maximum": 0.9939324328808691,
        "median": 0.9919161845492159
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9920901187245624,
        "minimum": 0.9887939584056239,
        "maximum": 0.9939325852393548,
        "median": 0.9919161996837761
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9815614818314773,
        "minimum": 0.9749708801794688,
        "maximum": 0.993545416983261,
        "median": 0.9800010461635111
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.981561476659218,
        "minimum": 0.974970824792271,
        "maximum": 0.9935455123414225,
        "median": 0.9800010644667997
      }
    }
  },
  {
    "cohort": "surface/multiple_code_disjoint/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 3,
        "rows": 3,
        "templates": 3,
        "clusters": 3
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 3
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
        "negative": 3,
        "rows": 3,
        "templates": 3,
        "clusters": 3
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 3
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
    "cohort": "surface/multiple_code_disjoint/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 45,
        "negative": 3,
        "rows": 48,
        "templates": 48,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9270768660102883,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9842380873124531
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 45,
        "negative": 3,
        "rows": 48,
        "templates": 48,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9270768557861896,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9842380836073937
      }
    }
  },
  {
    "cohort": "surface/multiple_code_disjoint__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 45,
        "negative": 0,
        "rows": 45,
        "templates": 45,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 45
      },
      "score_summary": {
        "mean": 0.9881001746305853,
        "minimum": 0.9695816758742468,
        "maximum": 1.0,
        "median": 0.9999999955331718
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 45,
        "negative": 0,
        "rows": 45,
        "templates": 45,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 45
      },
      "score_summary": {
        "mean": 0.9881001608084855,
        "minimum": 0.9695816928980094,
        "maximum": 1.0,
        "median": 0.9999998741779914
      }
    }
  },
  {
    "cohort": "surface/multiple_code_shared/DE",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
    "cohort": "surface/multiple_code_shared/EN",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
    "cohort": "surface/nitrile_trade_name/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 9,
        "rows": 9,
        "templates": 2,
        "clusters": 2
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 9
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
        "negative": 9,
        "rows": 9,
        "templates": 2,
        "clusters": 2
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 9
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
    "cohort": "surface/nitrile_trade_name/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 14,
        "rows": 24,
        "templates": 8,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.3957741971538454,
        "minimum": 0.0,
        "maximum": 0.9632687338096654,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 14,
        "rows": 24,
        "templates": 8,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.3957742151278672,
        "minimum": 0.0,
        "maximum": 0.9632687816622258,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/nitrile_trade_name__uppercase_lowercase_mm/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 5,
        "rows": 15,
        "templates": 8,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.6259308620802209,
        "minimum": 0.0,
        "maximum": 0.9596363634150472,
        "median": 0.9230587927235016
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 5,
        "rows": 15,
        "templates": 8,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.6259309135047072,
        "minimum": 0.0,
        "maximum": 0.9596364465190694,
        "median": 0.9230588720777637
      }
    }
  },
  {
    "cohort": "surface/no_visible_link/EN",
    "sql": {
      "value": 0.6190749784544671,
      "interval": [
        0.5355728717801398,
        0.6984594943981614
      ],
      "support": {
        "positive": 59,
        "negative": 177,
        "rows": 236,
        "templates": 236,
        "clusters": 59
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 236
      },
      "score_summary": {
        "mean": 0.12736996894312852,
        "minimum": 0.0,
        "maximum": 0.643543816579426,
        "median": 0.09522288898515885
      }
    },
    "hf": {
      "value": 0.6190749784544671,
      "interval": [
        0.5355728717801398,
        0.6984594943981614
      ],
      "support": {
        "positive": 59,
        "negative": 177,
        "rows": 236,
        "templates": 236,
        "clusters": 59
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 236
      },
      "score_summary": {
        "mean": 0.12736998146510675,
        "minimum": 0.0,
        "maximum": 0.6435438335080412,
        "median": 0.0952229024312572
      }
    }
  },
  {
    "cohort": "surface/no_visible_link/EN-GB",
    "sql": {
      "value": 0.3333333333333333,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 3,
        "rows": 4,
        "templates": 4,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.010037175722822395,
        "minimum": 0.0,
        "maximum": 0.04014870289128958,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.3333333333333333,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 3,
        "rows": 4,
        "templates": 4,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.010037177083452642,
        "minimum": 0.0,
        "maximum": 0.04014870833381057,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/ordinary_address/DE",
    "sql": {
      "value": 0.9961279461279461,
      "interval": [
        0.9894308618794205,
        1.0
      ],
      "support": {
        "positive": 55,
        "negative": 216,
        "rows": 271,
        "templates": 270,
        "clusters": 186
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 271
      },
      "score_summary": {
        "mean": 0.2088367665731581,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.9956228956228956,
      "interval": [
        0.9880634536277205,
        1.0
      ],
      "support": {
        "positive": 55,
        "negative": 216,
        "rows": 271,
        "templates": 270,
        "clusters": 186
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 271
      },
      "score_summary": {
        "mean": 0.20883676166200063,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/ordinary_address/EN",
    "sql": {
      "value": 0.9645069479323622,
      "interval": [
        0.9404577948049414,
        0.9846028992256614
      ],
      "support": {
        "positive": 66,
        "negative": 181,
        "rows": 247,
        "templates": 211,
        "clusters": 169
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 247
      },
      "score_summary": {
        "mean": 0.3094698053548849,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 0.968650594341202,
      "interval": [
        0.9471610911676889,
        0.9866086283831349
      ],
      "support": {
        "positive": 66,
        "negative": 181,
        "rows": 247,
        "templates": 211,
        "clusters": 169
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 247
      },
      "score_summary": {
        "mean": 0.3094697999859256,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/person_abbreviation/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 15,
        "negative": 0,
        "rows": 15,
        "templates": 15,
        "clusters": 15
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.9999999987022196,
        "minimum": 0.9999999946994179,
        "maximum": 1.0,
        "median": 0.9999999993476213
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 15,
        "negative": 0,
        "rows": 15,
        "templates": 15,
        "clusters": 15
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.9999999526584372,
        "minimum": 0.9999998736623168,
        "maximum": 1.0,
        "median": 0.9999999485214361
      }
    }
  },
  {
    "cohort": "surface/person_abbreviation/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 15,
        "negative": 0,
        "rows": 15,
        "templates": 14,
        "clusters": 15
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.9999999994719453,
        "minimum": 0.9999999964050494,
        "maximum": 1.0,
        "median": 1.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 15,
        "negative": 0,
        "rows": 15,
        "templates": 14,
        "clusters": 15
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.999999979243143,
        "minimum": 0.9999999059722444,
        "maximum": 1.0,
        "median": 1.0
      }
    }
  },
  {
    "cohort": "surface/person_address_typo/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 0,
        "rows": 17,
        "templates": 16,
        "clusters": 17
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 17
      },
      "score_summary": {
        "mean": 0.9999999993342634,
        "minimum": 0.9999999971352549,
        "maximum": 1.0,
        "median": 1.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 0,
        "rows": 17,
        "templates": 16,
        "clusters": 17
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 17
      },
      "score_summary": {
        "mean": 0.9999999930529779,
        "minimum": 0.999999963053537,
        "maximum": 1.0,
        "median": 1.0
      }
    }
  },
  {
    "cohort": "surface/person_address_typo/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 18,
        "negative": 0,
        "rows": 18,
        "templates": 18,
        "clusters": 18
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 18
      },
      "score_summary": {
        "mean": 0.9999999991145329,
        "minimum": 0.9999999971374082,
        "maximum": 1.0,
        "median": 0.9999999992334364
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 18,
        "negative": 0,
        "rows": 18,
        "templates": 18,
        "clusters": 18
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 18
      },
      "score_summary": {
        "mean": 0.999999964696687,
        "minimum": 0.9999998857729213,
        "maximum": 1.0,
        "median": 0.999999989832999
      }
    }
  },
  {
    "cohort": "surface/person_canonical/DE",
    "sql": {
      "value": 0.8662708333333333,
      "interval": [
        0.8342288477782481,
        0.8966931691968084
      ],
      "support": {
        "positive": 80,
        "negative": 600,
        "rows": 680,
        "templates": 595,
        "clusters": 329
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 680
      },
      "score_summary": {
        "mean": 0.8199959344420266,
        "minimum": 0.6525957215872353,
        "maximum": 1.0,
        "median": 0.7621128424334945
      }
    },
    "hf": {
      "value": 0.8546770833333334,
      "interval": [
        0.8210729618498404,
        0.8867830928099695
      ],
      "support": {
        "positive": 80,
        "negative": 600,
        "rows": 680,
        "templates": 595,
        "clusters": 329
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 680
      },
      "score_summary": {
        "mean": 0.8199959159721134,
        "minimum": 0.6525955893289415,
        "maximum": 1.0,
        "median": 0.7621128531484922
      }
    }
  },
  {
    "cohort": "surface/person_canonical/EN",
    "sql": {
      "value": 0.8906068840579711,
      "interval": [
        0.8663149361488589,
        0.9133043129109021
      ],
      "support": {
        "positive": 92,
        "negative": 600,
        "rows": 692,
        "templates": 656,
        "clusters": 351
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 692
      },
      "score_summary": {
        "mean": 0.7764893069235602,
        "minimum": 0.6040843297564419,
        "maximum": 1.0,
        "median": 0.7191830661002621
      }
    },
    "hf": {
      "value": 0.8978079710144927,
      "interval": [
        0.8749037557156758,
        0.9189268966231773
      ],
      "support": {
        "positive": 92,
        "negative": 600,
        "rows": 692,
        "templates": 656,
        "clusters": 351
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 692
      },
      "score_summary": {
        "mean": 0.7764893165209426,
        "minimum": 0.6040844766112943,
        "maximum": 1.0,
        "median": 0.7191830204564632
      }
    }
  },
  {
    "cohort": "surface/person_case/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 18,
        "negative": 0,
        "rows": 18,
        "templates": 18,
        "clusters": 18
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 18
      },
      "score_summary": {
        "mean": 0.9349793090899468,
        "minimum": 0.8818364401771008,
        "maximum": 0.9650504975094066,
        "median": 0.9418507544839703
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 18,
        "negative": 0,
        "rows": 18,
        "templates": 18,
        "clusters": 18
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 18
      },
      "score_summary": {
        "mean": 0.9349793760376577,
        "minimum": 0.88183670657709,
        "maximum": 0.9650505720786686,
        "median": 0.941850781482702
      }
    }
  },
  {
    "cohort": "surface/person_case/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 13,
        "negative": 0,
        "rows": 13,
        "templates": 13,
        "clusters": 13
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 13
      },
      "score_summary": {
        "mean": 0.9487502119872923,
        "minimum": 0.9076979731536983,
        "maximum": 0.9772619754088598,
        "median": 0.9501020581078546
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 13,
        "negative": 0,
        "rows": 13,
        "templates": 13,
        "clusters": 13
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 13
      },
      "score_summary": {
        "mean": 0.9487502199317183,
        "minimum": 0.9076980680819864,
        "maximum": 0.9772620409974484,
        "median": 0.9501020451300208
      }
    }
  },
  {
    "cohort": "surface/person_initial/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 16,
        "negative": 0,
        "rows": 16,
        "templates": 16,
        "clusters": 16
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 16
      },
      "score_summary": {
        "mean": 0.9231434219821044,
        "minimum": 0.8891599904522621,
        "maximum": 0.9449923437078545,
        "median": 0.9218828087521094
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 16,
        "negative": 0,
        "rows": 16,
        "templates": 16,
        "clusters": 16
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 16
      },
      "score_summary": {
        "mean": 0.9231434125123479,
        "minimum": 0.8891599576627148,
        "maximum": 0.9449922985418141,
        "median": 0.9218828190180184
      }
    }
  },
  {
    "cohort": "surface/person_initial/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 12,
        "negative": 0,
        "rows": 12,
        "templates": 12,
        "clusters": 12
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 12
      },
      "score_summary": {
        "mean": 0.9159460344540354,
        "minimum": 0.8932687167648092,
        "maximum": 0.9402653155713184,
        "median": 0.9119091323207904
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 12,
        "negative": 0,
        "rows": 12,
        "templates": 12,
        "clusters": 12
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 12
      },
      "score_summary": {
        "mean": 0.9159460204080142,
        "minimum": 0.8932687007201986,
        "maximum": 0.9402653323395755,
        "median": 0.9119091350849495
      }
    }
  },
  {
    "cohort": "surface/person_replenishment/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 123,
        "rows": 123,
        "templates": 123,
        "clusters": 107
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 123
      },
      "score_summary": {
        "mean": 0.7466619977639313,
        "minimum": 0.6884062610120731,
        "maximum": 0.8978252334048625,
        "median": 0.7429296026827067
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 123,
        "rows": 123,
        "templates": 123,
        "clusters": 107
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 123
      },
      "score_summary": {
        "mean": 0.7466619741499398,
        "minimum": 0.6884061579119488,
        "maximum": 0.8978252507873312,
        "median": 0.7429295923553632
      }
    }
  },
  {
    "cohort": "surface/person_replenishment/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 83,
        "rows": 83,
        "templates": 83,
        "clusters": 74
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 83
      },
      "score_summary": {
        "mean": 0.7099616259271734,
        "minimum": 0.6153827327339706,
        "maximum": 0.9041436452338577,
        "median": 0.7056047835517436
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 83,
        "rows": 83,
        "templates": 83,
        "clusters": 74
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 83
      },
      "score_summary": {
        "mean": 0.7099616416834439,
        "minimum": 0.6153828907725187,
        "maximum": 0.9041435757655866,
        "median": 0.7056048146711494
      }
    }
  },
  {
    "cohort": "surface/person_swapped_name/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 14,
        "negative": 0,
        "rows": 14,
        "templates": 13,
        "clusters": 14
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 14
      },
      "score_summary": {
        "mean": 0.9662133043450652,
        "minimum": 0.9568686812700209,
        "maximum": 0.9741020777758074,
        "median": 0.9672540773061127
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 14,
        "negative": 0,
        "rows": 14,
        "templates": 13,
        "clusters": 14
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 14
      },
      "score_summary": {
        "mean": 0.9662133280345844,
        "minimum": 0.9568686796518571,
        "maximum": 0.974102025338814,
        "median": 0.9672541359443937
      }
    }
  },
  {
    "cohort": "surface/person_swapped_name/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 10,
        "clusters": 10
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.954293619335861,
        "minimum": 0.9403684403605583,
        "maximum": 0.9638053908976877,
        "median": 0.9556926399829178
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 0,
        "rows": 10,
        "templates": 10,
        "clusters": 10
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 10
      },
      "score_summary": {
        "mean": 0.9542936831987039,
        "minimum": 0.9403685130943225,
        "maximum": 0.9638054440626329,
        "median": 0.955692719628854
      }
    }
  },
  {
    "cohort": "surface/person_transliteration/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 0,
        "rows": 9,
        "templates": 9,
        "clusters": 9
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 9
      },
      "score_summary": {
        "mean": 0.9655166947882038,
        "minimum": 0.9320272254241716,
        "maximum": 1.0,
        "median": 0.9532086780404583
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 0,
        "rows": 9,
        "templates": 9,
        "clusters": 9
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 9
      },
      "score_summary": {
        "mean": 0.9655166753806346,
        "minimum": 0.9320273268363977,
        "maximum": 0.9999999910640995,
        "median": 0.9532086980163246
      }
    }
  },
  {
    "cohort": "surface/person_transliteration/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 12,
        "negative": 0,
        "rows": 12,
        "templates": 11,
        "clusters": 12
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 12
      },
      "score_summary": {
        "mean": 0.9999999997834053,
        "minimum": 0.9999999979713368,
        "maximum": 1.0,
        "median": 1.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 12,
        "negative": 0,
        "rows": 12,
        "templates": 11,
        "clusters": 12
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 12
      },
      "score_summary": {
        "mean": 0.9999999685723235,
        "minimum": 0.9999999254737615,
        "maximum": 1.0,
        "median": 0.999999971387514
      }
    }
  },
  {
    "cohort": "surface/person_typo/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 0,
        "rows": 17,
        "templates": 15,
        "clusters": 17
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 17
      },
      "score_summary": {
        "mean": 0.9622352665093097,
        "minimum": 0.9165860609830586,
        "maximum": 0.9921471481559017,
        "median": 0.9635421640060579
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 17,
        "negative": 0,
        "rows": 17,
        "templates": 15,
        "clusters": 17
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 17
      },
      "score_summary": {
        "mean": 0.962235279213265,
        "minimum": 0.9165861596431677,
        "maximum": 0.9921470889937709,
        "median": 0.9635422043741764
      }
    }
  },
  {
    "cohort": "surface/person_typo/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 15,
        "negative": 0,
        "rows": 15,
        "templates": 15,
        "clusters": 15
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.9600797264902821,
        "minimum": 0.9213600986547452,
        "maximum": 0.9897118030219386,
        "median": 0.95962188626814
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 15,
        "negative": 0,
        "rows": 15,
        "templates": 15,
        "clusters": 15
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.9600797255727862,
        "minimum": 0.9213601423466041,
        "maximum": 0.989711806028329,
        "median": 0.9596218206018481
      }
    }
  },
  {
    "cohort": "surface/person_unchanged/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 14,
        "negative": 0,
        "rows": 14,
        "templates": 14,
        "clusters": 14
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 14
      },
      "score_summary": {
        "mean": 0.9999999992960962,
        "minimum": 0.9999999965359496,
        "maximum": 1.0,
        "median": 1.0
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 14,
        "negative": 0,
        "rows": 14,
        "templates": 14,
        "clusters": 14
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 14
      },
      "score_summary": {
        "mean": 0.9999999633201825,
        "minimum": 0.9999998912514503,
        "maximum": 1.0,
        "median": 0.9999999709526971
      }
    }
  },
  {
    "cohort": "surface/person_unchanged/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 13,
        "negative": 0,
        "rows": 13,
        "templates": 13,
        "clusters": 13
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 13
      },
      "score_summary": {
        "mean": 0.9999999988155474,
        "minimum": 0.9999999946871277,
        "maximum": 1.0,
        "median": 0.99999999967946
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 13,
        "negative": 0,
        "rows": 13,
        "templates": 13,
        "clusters": 13
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 13
      },
      "score_summary": {
        "mean": 0.9999999754294128,
        "minimum": 0.9999999261864794,
        "maximum": 1.0,
        "median": 0.9999999890539908
      }
    }
  },
  {
    "cohort": "surface/product_and_series_conflict/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 120,
        "rows": 120,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 120
      },
      "score_summary": {
        "mean": 0.8138659618421615,
        "minimum": 0.7727898396859536,
        "maximum": 0.8513370515114002,
        "median": 0.8138842583816912
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 120,
        "rows": 120,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 120
      },
      "score_summary": {
        "mean": 0.8138660280759602,
        "minimum": 0.7727899142980825,
        "maximum": 0.8513371140644707,
        "median": 0.8138842946249436
      }
    }
  },
  {
    "cohort": "surface/product_and_series_conflict/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 120,
        "rows": 120,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 120
      },
      "score_summary": {
        "mean": 0.7841069668819273,
        "minimum": 0.7365024555693623,
        "maximum": 0.828242956326799,
        "median": 0.7785796525689035
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 120,
        "rows": 120,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 120
      },
      "score_summary": {
        "mean": 0.7841070556282165,
        "minimum": 0.7365025624800936,
        "maximum": 0.8282429864378952,
        "median": 0.7785797554332037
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.890661138120471,
        "minimum": 0.8736357752210533,
        "maximum": 0.9076865010198886,
        "median": 0.890661138120471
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.8906612263218026,
        "minimum": 0.8736359109329173,
        "maximum": 0.9076865417106877,
        "median": 0.8906612263218026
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9176626260853291,
        "minimum": 0.9011048877707987,
        "maximum": 0.9342203643998594,
        "median": 0.9176626260853291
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9176626606365534,
        "minimum": 0.9011049644128604,
        "maximum": 0.9342203568602466,
        "median": 0.9176626606365534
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9999999994690669,
        "minimum": 0.9999999994690669,
        "maximum": 0.9999999994690669,
        "median": 0.9999999994690669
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8671134986251311,
        "minimum": 0.8671134986251311,
        "maximum": 0.8671134986251311,
        "median": 0.8671134986251311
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8671135351092405,
        "minimum": 0.8671135351092405,
        "maximum": 0.8671135351092405,
        "median": 0.8671135351092405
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9000857494314984,
        "minimum": 0.9000857494314984,
        "maximum": 0.9000857494314984,
        "median": 0.9000857494314984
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9000857780987048,
        "minimum": 0.9000857780987048,
        "maximum": 0.9000857780987048,
        "median": 0.9000857780987048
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9999999734680951,
        "minimum": 0.9999999734680951,
        "maximum": 0.9999999734680951,
        "median": 0.9999999734680951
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9999999999890264,
        "minimum": 0.9999999999780529,
        "maximum": 1.0,
        "median": 0.9999999999890264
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8571618375957553,
        "minimum": 0.8571618375957553,
        "maximum": 0.8571618375957553,
        "median": 0.8571618375957553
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8571618818360178,
        "minimum": 0.8571618818360178,
        "maximum": 0.8571618818360178,
        "median": 0.8571618818360178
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9999999994215487,
        "minimum": 0.9999999994215487,
        "maximum": 0.9999999994215487,
        "median": 0.9999999994215487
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9999999553505161,
        "minimum": 0.9999999553505161,
        "maximum": 0.9999999553505161,
        "median": 0.9999999553505161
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 1.0,
        "minimum": 1.0,
        "maximum": 1.0,
        "median": 1.0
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9022390640146343,
        "minimum": 0.9022390640146343,
        "maximum": 0.9022390640146343,
        "median": 0.9022390640146343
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.9022390194860166,
        "minimum": 0.9022390194860166,
        "maximum": 0.9022390194860166,
        "median": 0.9022390194860166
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9213199635126936,
        "minimum": 0.8426399293981576,
        "maximum": 0.9999999976272298,
        "median": 0.9213199635126936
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9213199071759886,
        "minimum": 0.8426399807248186,
        "maximum": 0.9999998336271585,
        "median": 0.9213199071759886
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9054756130677495,
        "minimum": 0.8939027808538459,
        "maximum": 0.917048445281653,
        "median": 0.9054756130677495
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9054756179985518,
        "minimum": 0.8939027469343626,
        "maximum": 0.9170484890627411,
        "median": 0.9054756179985518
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8803746145901711,
        "minimum": 0.8803746145901711,
        "maximum": 0.8803746145901711,
        "median": 0.8803746145901711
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 1
      },
      "score_summary": {
        "mean": 0.8803746980105478,
        "minimum": 0.8803746980105478,
        "maximum": 0.8803746980105478,
        "median": 0.8803746980105478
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9246545921030718,
        "minimum": 0.9166258527757648,
        "maximum": 0.9326833314303787,
        "median": 0.9246545921030718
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9246546556388248,
        "minimum": 0.9166258977152303,
        "maximum": 0.9326834135624192,
        "median": 0.9246546556388248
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9999999998989376,
        "minimum": 0.9999999997978752,
        "maximum": 1.0,
        "median": 0.9999999998989376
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9999999752195871,
        "minimum": 0.9999999678130147,
        "maximum": 0.9999999826261594,
        "median": 0.9999999752195871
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9380151245406283,
        "minimum": 0.8760302490812565,
        "maximum": 1.0,
        "median": 0.9380151245406283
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 2
      },
      "score_summary": {
        "mean": 0.9380150761617128,
        "minimum": 0.8760303014385423,
        "maximum": 0.9999998508848833,
        "median": 0.9380150761617128
      }
    }
  },
  {
    "cohort": "surface/seal_hardness/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/seal_hardness__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/seal_spelled_out/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/seal_spelled_out__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/seal_spelled_out_hyphen/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 9,
        "rows": 9,
        "templates": 2,
        "clusters": 2
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 9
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
        "negative": 9,
        "rows": 9,
        "templates": 2,
        "clusters": 2
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 9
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
    "cohort": "surface/seal_spelled_out_hyphen/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 15,
        "rows": 24,
        "templates": 6,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.37276526607231597,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 15,
        "rows": 24,
        "templates": 6,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.37276525756192286,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.0
      }
    }
  },
  {
    "cohort": "surface/seal_spelled_out_hyphen__uppercase_lowercase_mm/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 6,
        "rows": 15,
        "templates": 6,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.595548217967235,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9675661165414353
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 9,
        "negative": 6,
        "rows": 15,
        "templates": 6,
        "clusters": 2
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 15
      },
      "score_summary": {
        "mean": 0.5955482026104303,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9675660714282419
      }
    }
  },
  {
    "cohort": "surface/shared_grade_stainless/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
    "cohort": "surface/shared_grade_stainless/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 22
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9065125154166837,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9818549658748086
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 22
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9065125178785801,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9818549768862905
      }
    }
  },
  {
    "cohort": "surface/shared_grade_stainless__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 44,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9851733218155779,
        "minimum": 0.9628334927415366,
        "maximum": 1.0,
        "median": 0.9775535825400518
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 44,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.985173319140388,
        "minimum": 0.9628335351017916,
        "maximum": 1.0,
        "median": 0.9775536044202978
      }
    }
  },
  {
    "cohort": "surface/shared_grade_steel/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/shared_grade_steel/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/single_length/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/single_length/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/slash_code_conflict/DE",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
    "cohort": "surface/slash_code_conflict/EN",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
        "negative": 24,
        "rows": 24,
        "templates": 24,
        "clusters": 24
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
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
    "cohort": "surface/spelled_out_vs_abbreviation_seal_negative/DE",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9726622209742507,
        "minimum": 0.9693398908744437,
        "maximum": 0.9769543193172953,
        "median": 0.9728756206980507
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9726622318098309,
        "minimum": 0.9693398722668662,
        "maximum": 0.9769543349974619,
        "median": 0.972875577187792
      }
    }
  },
  {
    "cohort": "surface/spelled_out_vs_abbreviation_seal_negative/EN",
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9754191511149299,
        "minimum": 0.9713187441599327,
        "maximum": 0.9809299676022033,
        "median": 0.9755070166665445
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.9754191692582044,
        "minimum": 0.9713187902793756,
        "maximum": 0.9809299622708969,
        "median": 0.9755070341530054
      }
    }
  },
  {
    "cohort": "surface/underscore_code/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/underscore_code/EN",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
        "negative": 48,
        "rows": 48,
        "templates": 26,
        "clusters": 23
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 48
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
    "cohort": "surface/uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
    "cohort": "surface/uppercase_lowercase_mm/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 22
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.907456729828294,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9999999971982965
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 22
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9074567313549912,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.9999999479065126
      }
    }
  },
  {
    "cohort": "surface/uppercase_lowercase_mm__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 43,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9933372116000277,
        "minimum": 0.9658528747254026,
        "maximum": 1.0,
        "median": 0.9999999979744862
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 43,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9933372085714733,
        "minimum": 0.9658529525299511,
        "maximum": 1.0,
        "median": 0.9999999505218047
      }
    }
  },
  {
    "cohort": "surface/uppercase_umlaut/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 0,
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
        "negative": 4,
        "rows": 4,
        "templates": 4,
        "clusters": 4
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 4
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
    "cohort": "surface/uppercase_umlaut/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9079133403000373,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.985152669921473
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 4,
        "rows": 48,
        "templates": 48,
        "clusters": 23
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 48
      },
      "score_summary": {
        "mean": 0.9079133286874687,
        "minimum": 0.0,
        "maximum": 1.0,
        "median": 0.985152625190549
      }
    }
  },
  {
    "cohort": "surface/uppercase_umlaut__uppercase_lowercase_mm/DE",
    "sql": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 44,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9873576851699505,
        "minimum": 0.9689912056221159,
        "maximum": 1.0,
        "median": 0.9901294181098966
      }
    },
    "hf": {
      "value": null,
      "interval": null,
      "support": {
        "positive": 44,
        "negative": 0,
        "rows": 44,
        "templates": 44,
        "clusters": 22
      },
      "status": "BLOCKED",
      "statuses": {
        "ok": 44
      },
      "score_summary": {
        "mean": 0.9873576812777487,
        "minimum": 0.9689912433696588,
        "maximum": 1.0,
        "median": 0.9901293777409873
      }
    }
  },
  {
    "cohort": "surface/vendor_0/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6627724225458336,
        "minimum": 0.1702988410063987,
        "maximum": 1.0,
        "median": 0.7042656295058817
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6627724295208017,
        "minimum": 0.17029885788119126,
        "maximum": 0.9999999888252821,
        "median": 0.7042656424087742
      }
    }
  },
  {
    "cohort": "surface/vendor_0/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.678865753556152,
        "minimum": 0.20490946712225466,
        "maximum": 0.9951298323108043,
        "median": 0.7692390076296998
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6788657624892525,
        "minimum": 0.20490949036197148,
        "maximum": 0.995129835759023,
        "median": 0.7692390102872706
      }
    }
  },
  {
    "cohort": "surface/vendor_1/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6854214307181828,
        "minimum": 0.209181486923957,
        "maximum": 1.0,
        "median": 0.7398328443520042
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6854214328000514,
        "minimum": 0.20918149061517433,
        "maximum": 1.0,
        "median": 0.7398328471411447
      }
    }
  },
  {
    "cohort": "surface/vendor_1/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.7005930505776481,
        "minimum": 0.29901855474296324,
        "maximum": 1.0,
        "median": 0.7614719800598295
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.7005930560126323,
        "minimum": 0.299018563243692,
        "maximum": 1.0,
        "median": 0.7614719779011123
      }
    }
  },
  {
    "cohort": "surface/vendor_2/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.652458335252569,
        "minimum": 0.09066132096002871,
        "maximum": 0.9931184496961756,
        "median": 0.7046334445906147
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6524583477929177,
        "minimum": 0.0906613327422866,
        "maximum": 0.9931184511360402,
        "median": 0.7046334535374953
      }
    }
  },
  {
    "cohort": "surface/vendor_2/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6543551682965407,
        "minimum": 0.030999147601550203,
        "maximum": 0.993419423728944,
        "median": 0.7632469089860932
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6543551757767336,
        "minimum": 0.03099916658628482,
        "maximum": 0.9934194306985984,
        "median": 0.7632469152417161
      }
    }
  },
  {
    "cohort": "surface/vendor_3/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6599389815010405,
        "minimum": 0.12368123794222052,
        "maximum": 1.0,
        "median": 0.7412529376866086
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6599389867631975,
        "minimum": 0.12368123996212477,
        "maximum": 1.0,
        "median": 0.7412529462451138
      }
    }
  },
  {
    "cohort": "surface/vendor_3/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6853410620237452,
        "minimum": 0.231473564245937,
        "maximum": 1.0,
        "median": 0.7657070029425754
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6853410720295698,
        "minimum": 0.23147358314005895,
        "maximum": 1.0,
        "median": 0.7657070027915163
      }
    }
  },
  {
    "cohort": "surface/vendor_4/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6604745789398935,
        "minimum": 0.16415398905093792,
        "maximum": 1.0,
        "median": 0.7042914942425128
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6604745886009868,
        "minimum": 0.16415400323033225,
        "maximum": 0.9999999912913569,
        "median": 0.7042915027130316
      }
    }
  },
  {
    "cohort": "surface/vendor_4/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6748213936415628,
        "minimum": 0.18066976487438113,
        "maximum": 0.9942636198893555,
        "median": 0.7710761054007254
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6748213969170275,
        "minimum": 0.18066978925210564,
        "maximum": 0.9942636235713651,
        "median": 0.7710761125206729
      }
    }
  },
  {
    "cohort": "surface/vendor_5/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6728885750703026,
        "minimum": 0.19873425690509938,
        "maximum": 1.0,
        "median": 0.7065098177236292
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6728885805372534,
        "minimum": 0.19873425523877553,
        "maximum": 1.0,
        "median": 0.7065098202866216
      }
    }
  },
  {
    "cohort": "surface/vendor_5/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6734461366328193,
        "minimum": 0.18985038431061463,
        "maximum": 1.0,
        "median": 0.7591219874561026
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6734461461110455,
        "minimum": 0.18985040679738996,
        "maximum": 1.0,
        "median": 0.7591219993866998
      }
    }
  },
  {
    "cohort": "surface/vendor_6/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6531421044079965,
        "minimum": 0.10584140799410768,
        "maximum": 0.993737168535011,
        "median": 0.7049699490082679
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6531421137322212,
        "minimum": 0.1058414237981502,
        "maximum": 0.9937371677944181,
        "median": 0.7049699571296446
      }
    }
  },
  {
    "cohort": "surface/vendor_6/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6666557956841483,
        "minimum": 0.15270553032195588,
        "maximum": 0.9942485154708436,
        "median": 0.7626284423285583
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6666558027318978,
        "minimum": 0.15270556144652436,
        "maximum": 0.9942485242035619,
        "median": 0.7626284477902878
      }
    }
  },
  {
    "cohort": "surface/vendor_7/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6715279027635482,
        "minimum": 0.1687688389080546,
        "maximum": 1.0,
        "median": 0.7392687323500853
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6715279077761789,
        "minimum": 0.16876884515188717,
        "maximum": 1.0,
        "median": 0.7392687436663885
      }
    }
  },
  {
    "cohort": "surface/vendor_7/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6775567909485163,
        "minimum": 0.1767556798035288,
        "maximum": 1.0,
        "median": 0.7732092252845626
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6775568004588471,
        "minimum": 0.17675569356857368,
        "maximum": 1.0,
        "median": 0.7732092337055025
      }
    }
  },
  {
    "cohort": "surface/vendor_8/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6884412968128458,
        "minimum": 0.26991101714510135,
        "maximum": 1.0,
        "median": 0.7035579664411862
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6884413047217156,
        "minimum": 0.26991103266766103,
        "maximum": 1.0,
        "median": 0.7035579694191332
      }
    }
  },
  {
    "cohort": "surface/vendor_8/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.7047001475622204,
        "minimum": 0.3242769218845405,
        "maximum": 0.9954745777502413,
        "median": 0.758570490223513
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.7047001582109637,
        "minimum": 0.3242769451285311,
        "maximum": 0.9954745827871239,
        "median": 0.7585705084008278
      }
    }
  },
  {
    "cohort": "surface/vendor_9/DE",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6660632706742685,
        "minimum": 0.1690169034695599,
        "maximum": 1.0,
        "median": 0.7076630159897466
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6660632763489854,
        "minimum": 0.16901690293737692,
        "maximum": 1.0,
        "median": 0.7076630307227946
      }
    }
  },
  {
    "cohort": "surface/vendor_9/EN",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6807209456698768,
        "minimum": 0.1975877231759856,
        "maximum": 1.0,
        "median": 0.7735433250010559
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 10,
        "negative": 30,
        "rows": 40,
        "templates": 40,
        "clusters": 10
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 40
      },
      "score_summary": {
        "mean": 0.6807209518963818,
        "minimum": 0.19758773853993672,
        "maximum": 1.0,
        "median": 0.7735433332517929
      }
    }
  },
  {
    "cohort": "surface/visible_link/EN",
    "sql": {
      "value": 0.8417848518858619,
      "interval": [
        0.7926061966466007,
        0.8882095364418596
      ],
      "support": {
        "positive": 99,
        "negative": 297,
        "rows": 396,
        "templates": 396,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 396
      },
      "score_summary": {
        "mean": 0.3688814463610377,
        "minimum": 0.0,
        "maximum": 0.995641903740121,
        "median": 0.35649583833909465
      }
    },
    "hf": {
      "value": 0.8417848518858619,
      "interval": [
        0.7926061966466007,
        0.8882095364418596
      ],
      "support": {
        "positive": 99,
        "negative": 297,
        "rows": 396,
        "templates": 396,
        "clusters": 99
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 396
      },
      "score_summary": {
        "mean": 0.36888145823021606,
        "minimum": 0.0,
        "maximum": 0.9956419086814237,
        "median": 0.356495853777455
      }
    }
  },
  {
    "cohort": "surface/visible_link/EN-GB",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 3,
        "rows": 4,
        "templates": 4,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.3648799818389994,
        "minimum": 0.14277892618690557,
        "maximum": 0.6471840537403823,
        "median": 0.33477847371435476
      }
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "positive": 1,
        "negative": 3,
        "rows": 4,
        "templates": 4,
        "clusters": 1
      },
      "status": "REPORT_ONLY",
      "statuses": {
        "ok": 4
      },
      "score_summary": {
        "mean": 0.3648799954952826,
        "minimum": 0.1427789474682053,
        "maximum": 0.6471840508722586,
        "median": 0.3347784918203333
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8684186055616684,
        "minimum": 0.8610005640177478,
        "maximum": 0.8770391784708461,
        "median": 0.8680468040936703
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.868418627686351,
        "minimum": 0.86100057467833,
        "maximum": 0.8770391779572371,
        "median": 0.8680468326865616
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.892938609477706,
        "minimum": 0.885400944069435,
        "maximum": 0.90551243448953,
        "median": 0.8912908185238984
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
      "status": "BLOCKED",
      "statuses": {
        "ok": 24
      },
      "score_summary": {
        "mean": 0.8929386261513104,
        "minimum": 0.8854009761112184,
        "maximum": 0.905512446607795,
        "median": 0.8912908647043783
      }
    }
  },
  {
    "cohort": "surface/different_kind/EN/kind",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 40
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 40
      }
    }
  },
  {
    "cohort": "surface/different_kind/DE/kind",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 40
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 40
      }
    }
  },
  {
    "cohort": "surface/equal_kind/EN/kind",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999959968455,
        "maximum": 1.0,
        "mean": 0.9999999993598021,
        "median": 1.0
      },
      "statuses": {
        "ok": 40
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999360289099,
        "maximum": 1.0,
        "mean": 0.9999999858148042,
        "median": 0.9999999988493125
      },
      "statuses": {
        "ok": 40
      }
    }
  },
  {
    "cohort": "surface/equal_kind/DE/kind",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.999999998297108,
        "maximum": 1.0,
        "mean": 0.9999999996185072,
        "median": 0.9999999999466875
      },
      "statuses": {
        "ok": 40
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999049421532,
        "maximum": 1.0,
        "mean": 0.9999999900707831,
        "median": 1.0
      },
      "statuses": {
        "ok": 40
      }
    }
  },
  {
    "cohort": "surface/missing_kind/EN/kind",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999959968455,
        "maximum": 1.0,
        "mean": 0.99999999938619,
        "median": 1.0
      },
      "statuses": {
        "ok": 40
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999360289099,
        "maximum": 1.0,
        "mean": 0.9999999836657224,
        "median": 0.999999997698625
      },
      "statuses": {
        "ok": 40
      }
    }
  },
  {
    "cohort": "surface/missing_kind/DE/kind",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.999999998297108,
        "maximum": 1.0,
        "mean": 0.9999999996085128,
        "median": 1.0
      },
      "statuses": {
        "ok": 40
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 40,
      "scored": 40,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999049421532,
        "maximum": 1.0,
        "mean": 0.9999999855561924,
        "median": 1.0
      },
      "statuses": {
        "ok": 40
      }
    }
  },
  {
    "cohort": "surface/a/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999977681442,
        "maximum": 1.0,
        "mean": 0.9999999993611421,
        "median": 1.0
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999360289099,
        "maximum": 1.0,
        "mean": 0.9999999884007561,
        "median": 0.9999999988493125
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/a/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999991717701,
        "maximum": 1.0,
        "mean": 0.9999999997776406,
        "median": 0.9999999999466875
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999049421532,
        "maximum": 1.0,
        "mean": 0.9999999852201504,
        "median": 0.9999999998907692
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/b/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/b/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/c/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/c/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/d/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/d/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/e/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/e/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/f/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999977681442,
        "maximum": 1.0,
        "mean": 0.9999999993611421,
        "median": 1.0
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999360289099,
        "maximum": 1.0,
        "mean": 0.9999999884007561,
        "median": 0.9999999988493125
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/f/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999991717701,
        "maximum": 1.0,
        "mean": 0.9999999997776406,
        "median": 0.9999999999466875
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999049421532,
        "maximum": 1.0,
        "mean": 0.9999999852201504,
        "median": 0.9999999998907692
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/g/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/g/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0,
        "maximum": 0,
        "mean": 0.0,
        "median": 0.0
      },
      "statuses": {
        "insufficient": 10
      }
    }
  },
  {
    "cohort": "surface/h/EN/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999977681442,
        "maximum": 1.0,
        "mean": 0.9999999993611421,
        "median": 1.0
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999360289099,
        "maximum": 1.0,
        "mean": 0.9999999884007561,
        "median": 0.9999999988493125
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "surface/h/DE/edges",
    "sql": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999991717701,
        "maximum": 1.0,
        "mean": 0.9999999997776406,
        "median": 0.9999999999466875
      },
      "statuses": {
        "ok": 10
      }
    },
    "hf": {
      "status": "REPORT_ONLY",
      "support": 10,
      "scored": 10,
      "value": null,
      "interval": null,
      "score_summary": {
        "minimum": 0.9999999049421532,
        "maximum": 1.0,
        "mean": 0.9999999852201504,
        "median": 0.9999999998907692
      },
      "statuses": {
        "ok": 10
      }
    }
  },
  {
    "cohort": "address/EN/positive availability",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "rows": 230,
        "families": 7
      },
      "status": "REPORT_ONLY"
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "rows": 230,
        "families": 7
      },
      "status": "REPORT_ONLY"
    }
  },
  {
    "cohort": "address/DE/positive availability",
    "sql": {
      "value": 1.0,
      "interval": null,
      "support": {
        "rows": 230,
        "families": 7
      },
      "status": "REPORT_ONLY"
    },
    "hf": {
      "value": 1.0,
      "interval": null,
      "support": {
        "rows": 230,
        "families": 7
      },
      "status": "REPORT_ONLY"
    }
  },
  {
    "cohort": "GLEIF/no_visible_link",
    "sql": {
      "value": 0.6146296296296296,
      "interval": [
        0.5335138888888888,
        0.6944467592592592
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
        "mean": 0.12541442238945674,
        "minimum": 0.0,
        "maximum": 0.643543816579426,
        "median": 0.0904905593316519
      }
    },
    "hf": {
      "value": 0.6146296296296296,
      "interval": [
        0.5335138888888888,
        0.6944467592592592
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
        "mean": 0.12541443472541253,
        "minimum": 0.0,
        "maximum": 0.6435438335080412,
        "median": 0.0904905684263616
      }
    }
  },
  {
    "cohort": "GLEIF/visible_link",
    "sql": {
      "value": 0.8437,
      "interval": [
        0.7942325,
        0.8906666666666667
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
        "mean": 0.3688414317158173,
        "minimum": 0.0,
        "maximum": 0.995641903740121,
        "median": 0.35649583833909465
      }
    },
    "hf": {
      "value": 0.8437,
      "interval": [
        0.7942325,
        0.8906666666666667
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
        "mean": 0.3688414436028667,
        "minimum": 0.0,
        "maximum": 0.9956419086814237,
        "median": 0.356495853777455
      }
    }
  }
]
```

## SQL versus HF

```json
{
  "company": {
    "compared": 640,
    "max_absolute_delta": 4.741278658570991e-08,
    "above_1e_3": 0,
    "sql_rows": 640,
    "hf_rows": 640,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "vendor": {
    "compared": 800,
    "max_absolute_delta": 3.266560877346336e-08,
    "above_1e_3": 0,
    "sql_rows": 800,
    "hf_rows": 800,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "person": {
    "compared": 1806,
    "max_absolute_delta": 2.663999891794333e-07,
    "above_1e_3": 0,
    "sql_rows": 1806,
    "hf_rows": 1806,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "address": {
    "compared": 1720,
    "max_absolute_delta": 2.6186392687588267e-07,
    "above_1e_3": 0,
    "sql_rows": 1720,
    "hf_rows": 1720,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "material": {
    "compared": 2482,
    "max_absolute_delta": 1.9711945975497969e-07,
    "above_1e_3": 0,
    "sql_rows": 2482,
    "hf_rows": 2482,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "records": {
    "compared": 1600,
    "max_absolute_delta": 1.7262851004229418e-07,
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
    "max_absolute_delta": 9.505784681618223e-08,
    "above_1e_3": 0,
    "sql_rows": 240,
    "hf_rows": 240,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "kind_without_kind": {
    "compared": 240,
    "max_absolute_delta": 9.505784681618223e-08,
    "above_1e_3": 0,
    "sql_rows": 240,
    "hf_rows": 240,
    "unavailable_comparisons": 0,
    "status_disagreements": 0
  },
  "edges": {
    "compared": 80,
    "max_absolute_delta": 9.505784681618223e-08,
    "above_1e_3": 0,
    "sql_rows": 160,
    "hf_rows": 160,
    "unavailable_comparisons": 80,
    "status_disagreements": 0
  },
  "edges_without_kind": {
    "compared": 80,
    "max_absolute_delta": 9.505784681618223e-08,
    "above_1e_3": 0,
    "sql_rows": 160,
    "hf_rows": 160,
    "unavailable_comparisons": 80,
    "status_disagreements": 0
  }
}
```

## Interpretations

```json
[
  "AUC gates use point estimates; abstentions receive score zero.",
  "Bootstrap: 10000 resamples, seed 625814; material semantic families, otherwise left entity clusters.",
  "Auto records were processed in batches of 500; inferred types can vary between batches.",
  "Independent strict HF reference uses frozen SQL validation primitives as in practice.py; phones use phonenumbers==9.0.43 with customer country hints as in reverify20.py. No neural score is borrowed.",
  "Fresh HF fp32 embeddings; frozen v2.1 company_score and v3 material normalization/rule; host DuckDB 2.0.1 JW. Finished score rows are never overwritten.",
  "DATA_CARD.md substitutes for the absent README.md. Only allowlisted input columns were compared.",
  "Strict material slices exclude report-only pairs, including spelled-out seal negatives. Family is not a strict attribute slice.",
  "The HF header-less auto detector has no independent frozen Python reference; its results are unavailable, not inferred from explicit scores."
]
```

## Provenance

```json
{
  "code_commit": "623af044651bd52da36b25f37c7e0f323f04adb5",
  "data_commit": "89ac2d30765ac7ffbcd70df25704f1ff69e5c479",
  "extension_sha256": "8eb8303db4c1d9bc0834f2e9d7ec6ef854d5aa9c61d52c2c65ebb5d174fb7067",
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
    "material_v3_features.py": "301588376949694816667d41ae117563504050a7700e742344294db34924e2b9",
    "selection.py": "2b2e37114a2b5474539dd868b26a6e0ec7d21bb226189e292cdcdb42e7699515",
    "check_spent6_records_parity.py": "ced7c3334d0add49b0d69269eb820b10be945a39bb90d7387a6550d7872af838",
    "test_company_w.py": "f55ed7d767ccb743b6a6ade4c49290fdb912f907996e67dd178691757073f9fe",
    "build_material_z_fixture.py": "0e0d0ca70de67eea93590b59b01543e75bcabed7eecd9d36e964745ff211fa69",
    "audit_material_v3_folds.py": "3715248e8f70892159614e02afd2b38ab98c2ba6a6c27576e423081cd9ae4489",
    "kind17.py": "87e0b79dcaa644fb2ac9ef2e9e027eb215d5446ecb358aef1a7da1a4ba92d595",
    "rules16.py": "c48d3e966d3c5d72d2ee09c72884c433b2461a046f40704ac11648538fa67ea3",
    "material_z_evidence.py": "44319db3176c811ce5ed4a1f8e4af68b6f97f219a8ed7200a497cf197a1dbd37",
    "reverify20.py": "e74ef7f67e30f4c705584fed015b082d6c6e08603baa2c77e9fe2c51eb41aa87",
    "check_material_v3_parity.py": "8a90bf05c2f32bd28b5b6089c7f89ef2edf1fbef779a91306d7f6057bd6071c4",
    "test_phase_x_reference.py": "8623644d77ae8ae737a7f6a1df9fa00582c20be2024ce13c735a3d3cd2709063",
    "material_v3_candidates.py": "56c3d9f6692539326d8a5cc0f503f11c5c4413a5348c3b2f2440b27c5b6e8097",
    "render.py": "e19c1aa3c27c6f475e32ddf58fd2ecd17218e89358fc396eaa33007d48c0ab75",
    "check_dev_parity.py": "bd8bf59b6dd6137628391388fb111ca5ff958c75149b74502eb6ad5125e8d530",
    "material_v3_select.py": "554195390c5b3e13146a3a6204ae2ff0cd4707226aee6f2b7d7dec4b7e1d4d64",
    "test_selection.py": "f1cf3e59cb604f76f3b9b0e6da5152827b0211217d569565892b45152d4c8c8b",
    "check_spent6_parity.py": "c325132c492e15b7178584b607c3f314e3b137c9eb290107c59b28e74733c500",
    "test_kind19.py": "f87e88000591bab94f83718a2c19662a2f36fedca55e3c920d7138fb8d2e240d",
    "spike.py": "97e62a69b54bb9c63eed07c17f0319a0cdb759daf929a8a265a8f4effa9505ea",
    "material_v3_reference.py": "06ad486e60319315f0ea8c231dafc877cba5f543f62ed2693e4f0d53f3a91f51",
    "company_v_evaluate.py": "d478d5c5eacc330fd04a76b822167698dee605945c137ff2de40cf9a29e3e08d",
    "kind19.py": "aa1efe5f0798207471dd6eba72a79e40ead503b8c932b7d96515f87a75c1f25b",
    "rejected17.py": "e5825d451d70feb55eb565faf1ce9ba3e5b3d8be783d8fb0ccdbc315c799b8fd",
    "test_address_v2.py": "06bb8c5f8cee86ecfe1b61f1c165eedb5201c83a564b55d512ca9bcb3a3cd68f",
    "check_company_w_records.py": "48f3b5eacd3bc2ace6eab418b089083e753f8c070d506eb818a87812134b82d7",
    "company_w_select.py": "486acb4817b2438796b951f6a7f731ee9e715e8bdd3333d51d11fa9f0732828c",
    "run17.py": "1b8ef6773b9e4c49df1227ea8bd497d79c012a042deb7725d7dcc656767e5851",
    "report17.py": "9cb734fab3b4b824956f7d6ba161c1c782268f2d86e66687ed0363af9f7209d2",
    "report_material_v3_ablation.py": "629384bbcc5576caa89984e2d4ef8535a786c5127e3e41934821fa71f872d876",
    "check_material_v3_unchanged.py": "94b5ce7113127e6ff517117f27e403b465b2bbbcf11e32989a0fd290622811b8",
    "host_classics.py": "7b0ec9604c6ed8be7179eb00d0c8bad438a1781fcaf023b1d478edf8cf217694",
    "numeric_reference.py": "f1c0d874b33963aaa0e267b77ac1b63c1435b7a20b07866103e2a3bf8d7712bd",
    "granite_reference.py": "9abc829ce882b6c184b1ba22ceb06d85374534d221ef619dc91e9f1283578f9d",
    "report_practice.py": "026bf89062f2295e5c9298e96a8e055676f3f4368f969edac9e66be46da74514",
    "check_auto_records.py": "dc1bdafc0aa3f4ac24e964d2f2ac271567e5883c62ecedb022d9626c5c11a461",
    "test_kind17.py": "16c2b2d8f2eef2348936c1d2b2534e25c73457a2b72f05e02d6b674eb3ff8510",
    "test_rules16.py": "1318c51d626f19b5254a550c952529b9e7253447d919fb92cc6ef272d67dbda7",
    "check_phase_x_changes.py": "b828668d47634a66fbe2f9a742172483576f43a39778ca8ed2214773e97ec3ba",
    "prepare_selection.py": "d5ad9b61c7684fd048153fa156a0b920230b87d0a86d84dd0b0f3b6150b3e54e",
    "practice.py": "0b306df1c3ec3624dd73235f4719a55a2f12ed2fd31deafb25a3c3f437e0d21d",
    "review_material_z_reports.py": "cc4ddddda92d742a6d34f262bdbacda56db5692b8322c6d476ab17aac9b7f9bf",
    "audit_phones.py": "ff66678b1be09d0550401e8fa5185f5e5e1dc4b82d00398b844b296bf98bf89b",
    "scoring_rules.py": "7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511",
    "compare_host_scores.py": "f0859648598e0dc0d84862d3501fecfbec7de8d53031a3ad47d31551261224c5",
    "company_v_prepare.py": "d6cf7777dfe645da5e183d9dcec15010969b30a08e0044b066609335f685684e",
    "check_scalar_parity.py": "48ed57971b9daca4d2000cb2a7cf549661b5d1b72dc4c188c7f8f3c776552e0f",
    "test_material_v3_candidates.py": "736b4689c0f66369f9d079a81c4c25004304b970694240183e76922332d9f82c",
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
  "data_manifest_sha256": "9d2597afecbd4ca67629e28dd4db13f9f112f68511712bf99f95c712b5bca0d6",
  "extension_verification_before": "PASS: verified before STARTED and any scoring",
  "data_manifest_verification_before": "PASS: all entries",
  "extension_verification_after": "anofox_tabular.duckdb_extension: OK\nduckdb: OK\n",
  "data_manifest_verification": "test/data/text/match_heldout8/DATA_CARD.md: OK\ntest/data/text/match_heldout8/address_pairs.csv: OK\ntest/data/text/match_heldout8/audit.csv: OK\ntest/data/text/match_heldout8/columns.csv: OK\ntest/data/text/match_heldout8/company_cases.csv: OK\ntest/data/text/match_heldout8/company_pairs.csv: OK\ntest/data/text/match_heldout8/customer_cases.csv: OK\ntest/data/text/match_heldout8/customer_entities.csv: OK\ntest/data/text/match_heldout8/customer_pairs.csv: OK\ntest/data/text/match_heldout8/customers.csv: OK\ntest/data/text/match_heldout8/customers_truth.csv: OK\ntest/data/text/match_heldout8/exclusions.csv: OK\ntest/data/text/match_heldout8/kind_pairs.csv: OK\ntest/data/text/match_heldout8/material_families.csv: OK\ntest/data/text/match_heldout8/material_pairs.csv: OK\ntest/data/text/match_heldout8/materials.csv: OK\ntest/data/text/match_heldout8/pair_cases.csv: OK\ntest/data/text/match_heldout8/pair_slices.csv: OK\ntest/data/text/match_heldout8/person_pairs.csv: OK\ntest/data/text/match_heldout8/record_edge_contracts.csv: OK\ntest/data/text/match_heldout8/record_report_explicit.csv: OK\ntest/data/text/match_heldout8/record_report_headerless.csv: OK\ntest/data/text/match_heldout8/record_report_schema.csv: OK\ntest/data/text/match_heldout8/seeds.csv: OK\ntest/data/text/match_heldout8/surface_audit.csv: OK\ntest/data/text/match_heldout8/surface_cases.csv: OK\ntest/data/text/match_heldout8/surface_validation.json: OK\ntest/data/text/match_heldout8/validation.json: OK\ntest/data/text/match_heldout8/vendor_country_counts.csv: OK\ntest/data/text/match_heldout8/vendor_pairs.csv: OK\ntest/data/text/match_heldout8/vendors.csv: OK\ntest/data/text/match_heldout8/vendors_truth.csv: OK\ntools/text_fixtures/heldout8/check.py: OK\ntools/text_fixtures/heldout8/check_exclusions.py: OK\ntools/text_fixtures/heldout8/controls.py: OK\ntools/text_fixtures/heldout8/customers.sql: OK\ntools/text_fixtures/heldout8/customers_heldout8.sql: OK\ntools/text_fixtures/heldout8/enrich.py: OK\ntools/text_fixtures/heldout8/filter_source_names.py: OK\ntools/text_fixtures/heldout8/freeze_manifest.py: OK\ntools/text_fixtures/heldout8/generate.py: OK\ntools/text_fixtures/heldout8/heldout8_macros.sql: OK\ntools/text_fixtures/heldout8/material_controls.py: OK\ntools/text_fixtures/heldout8/pin_exclusions.py: OK\ntools/text_fixtures/heldout8/regenerate.sh: OK\ntools/text_fixtures/heldout8/surface_shapes.py: OK\ntools/text_fixtures/heldout8/validate_regeneration.py: OK\ntools/text_fixtures/sources/match_heldout8/alias_rule_provenance.json: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_all_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_all_template_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_customer_entities.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_exclusions.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_material_mara.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_material_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_material_text_families.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_product_kind_cases.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_product_kind_families.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_dev3_seeds.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_customer_entities.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_exclusions.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_material_families.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_materials.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_seeds.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout6_template_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_customer_entities.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_exclusions.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_material_families.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_materials.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_seeds.csv: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_surface_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_heldout7_template_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/excluded_prior_gleif_name_hashes.txt: OK\ntools/text_fixtures/sources/match_heldout8/exclusion_provenance.json: OK\ntools/text_fixtures/sources/match_heldout8/fetch_candidates.py: OK\ntools/text_fixtures/sources/match_heldout8/frozen_alias_rule.py: OK\ntools/text_fixtures/sources/match_heldout8/generation_manifest.json: OK\ntools/text_fixtures/sources/match_heldout8/gleif_acquisition.json: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_41.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_42.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_43.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_44.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_45.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_46.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_47.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_48.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_49.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/gleif_candidates_50.jsonl: OK\ntools/text_fixtures/sources/match_heldout8/seal_aliases.csv: OK\ntools/text_fixtures/sources/match_heldout8/seal_aliases_provenance.json: OK\ntools/text_fixtures/sources/match_heldout8/seal_spelling_provenance.json: OK\ntools/text_fixtures/vocab/bearings.csv: OK\ntools/text_fixtures/vocab/heldout2_items.csv: OK\ntools/text_fixtures/vocab/heldout2_places.csv: OK\ntools/text_fixtures/vocab/heldout3_vendor_roots.csv: OK\ntools/text_fixtures/vocab/heldout4_vendor_roots.csv: OK\ntools/text_fixtures/vocab/heldout5_vendor_roots.csv: OK\ntools/text_fixtures/vocab/locations.csv: OK\ntools/text_fixtures/vocab/motor_frames.csv: OK\ntools/text_fixtures/vocab/note_substances.csv: OK\ntools/text_fixtures/vocab/phone_areas.csv: OK\ntools/text_fixtures/vocab/products.csv: OK\ntools/text_fixtures/vocab/substances.csv: OK\ntools/text_fixtures/vocab/unicode_decomposition.csv: OK\ntools/text_fixtures/vocab/words.csv: OK\ntools/text_fixtures/vocabulary.sql: OK\n",
  "data_manifest_ok": true,
  "started": "2026-12-17T11:12:56.189435+00:00",
  "finished": "2026-12-17T11:36:05.196562+00:00",
  "elapsed_seconds": 1389.007148,
  "hf_timing": {
    "seconds": 125.25013041496277
  },
  "runner_sha256": {
    "run_hf.py": "7d5c02d433663dd3448a4c285a55ed3ee623143e9129776616b3d06735799b30",
    "run_sql.py": "5ea09bb9ec83fe83d0d4af707099889286677a6719a43f1c31018aa497b2b425",
    "report_exam.py": "61fbf9120b76130dbdf03b4f69feb3fc0c352e9e320ba9083f2ad3700b56246d",
    "complete.py": "1c0540f515be459a3cbf25677b2700b72b1e07b0c7c0b7bd4163a787791ad6fa",
    "finish.py": "b288e3e817741b5165c0b705393e5d7f6305a47695bb771d1bca7058ade07148",
    "run_records.py": "8721a4d92802d4226e0ea0387fb17adb63457238db88318cd0f9f3679a0f9774"
  },
  "frozen_note": "code_sha=623af044651bd52da36b25f37c7e0f323f04adb5\nheldout8_data_sha=89ac2d30765ac7ffbcd70df25704f1ff69e5c479\nfrozen_at=2026-12-17T12:10:54+01:00\nduckdb_line=v2.0.1 (gated); v1.5.6 not scored\nnote=v3 frozen at 623af04 BEFORE heldout8 was generated (heldout8 generated 11:59-12:10 by a blind generator lane that read only the spec sections). Implementation lane has never read heldout8.\n"
}
```
