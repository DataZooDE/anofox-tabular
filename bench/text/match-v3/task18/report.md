# Task 18 — probe preparation; awaiting commit freeze

Status: **blocked before tuning**, not an evaluation result. The request requires a
commit freeze and also says not to commit. No commit was made. Owner must commit
the probe files and provide the hash, or explicitly authorize a different freeze.

Probe freeze commit: **pending**. Current workspace base
`5420e6e4a07362bce0b44af9ac5a929c8ce98f90` is not a probe freeze.
Updated fixture commit: `61cf6de895ef1187776124b8196f14aee9affb82`.

## Prepared probes

[probes.tsv](probes.tsv): 60 manually authored pairs, 30 DE and 30 EN.
There are 20 assembly/component negatives, 20 spare/wear/repair-versus-finished
negatives and 20 true duplicates. Translated families share ten clusters;
pairs and language variants must not be bootstrapped independently.
The labels mean explicitly authored same/different product, not a physical
compatibility claim. These are short descriptions, not restricted to 40 characters.

SHA-256: `f6cdc2e7f63780f7befc5d2fa9390f2f4b05a1505558ab4d99d7fb8b41565412`.
[probe-manifest.json](probe-manifest.json) records structural checks and lexical
novelty per pair. All surfaces are new relative to task16 practice and task17
probes. Every pair contains lexical material absent from those texts and the
task17 rules. However, the requested terms Baugruppe/assembly/unit and some
role markers were already present in prior prototypes or the task18 prompt:
**not every role word is unseen**. Novel product vocabulary includes
Dosieraggregat, Hubantriebseinheit, Zellenradschleuse, Spannbacke, airlock and
agitator. Do not copy these product words into rules or abbreviation tables.

The set was authored before task18 rule implementation or tuning. After the
owner freeze, keep these texts and labels unchanged, prohibit their use in CV,
and score them only after a separate development-selection freeze. Record the
commit hash here before tuning. No post-probe adjustment. Self-authored probes
are a reserved generalisation check, not an independently authored blind exam
and not vocabulary known to be unseen by pretrained Granite.

## Safe pre-freeze verification

- Read the updated practice data card; source HEAD matches the owner pin.
- Re-ran the unchanged phone audit with SQL and phonenumbers 9.0.43: **1050/1050
  valid**, 510 GB and 540 DE; **zero parity mismatches**, zero positive pairs
  rejected for invalid phones. Strict-invalid handling remains unchanged.
- New vendor payload has **46 positives / 138 negatives**. With the previous
  14/48 baseline, support is **60/186**. No new vendor scores have been computed.
- Full company/person/address/record score reverification is still pending;
  the support and phone audit are not a substitute for that evaluation.

## Remaining work after freeze

1. Record the owner probe-freeze commit. Verify these exact bytes from that commit.
2. Reverify earlier fixed rules on repaired records and extended vendors, without
   reselecting weights silently.
3. Audit all 100 spare negatives for exact/attribute-only indistinguishability;
   report and exclude textually unresolvable cases from the new rule target.
4. Predeclare part-of, marker, difference-token and conservative combination
   grids. Granite only; eight threads; fixed task16 base and attribute veto.
5. Select on development grouped CV with duplicate-loss guards. Freeze the
   selected configuration before scoring these probes. Report all candidates,
   per-language/per-kind paired intervals, and 20 examples including failures.
6. Score the frozen probes once without tuning; state honestly if no rule generalises.

No product code, tuning, probe scoring, heldout payload access, commits or uploads.
