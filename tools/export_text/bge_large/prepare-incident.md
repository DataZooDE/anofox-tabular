The first authorized attempt used stage `exam-v2-3dc9a94`, with preparation
starting at 2026-12-15 05:47:29.675336 UTC. It failed during that preparation,
before candidate generation or any HF/ggml score, with `KeyError: 'kind'`.
The failure occurred while reading `r['kind']` from component case rows in
`attach_groups()`. Source inputs had been read and hashed, but there was no
prepared input snapshot, candidate list, embedding, or score. The failed stage
is retained; its only run marker is the initial preparation attempt.

This was an input-wiring error, not a model or quality failure. Main's fixture
README (13cefe5, lines 81–87 and 596–607) and columns.csv document component
cases as label-only tuples. The separate specification truth file is keyed by
`record_id` and contains the kinds `reformatted`, `equivalent`, `omitted`, and
`extra_number`. A request belongs to `messy_specification` iff its ID occurs
in that audit file; all other requests belong to `original`.

The orchestrator authorized only this repair before any candidate or score
existed: add `--spec-truth`, join by `record_id`, reject unknown/duplicate IDs,
and preserve all model inputs, candidate construction, scoring, frozen floors,
and parity rules. The frozen gate is not edited, including its stale schema
annotation. Synthetic regression tests reproduce the missing-column failure.
No exam is rerun as part of the repair. A fresh stage requires a separate go.

Fix commit: pending the owner's commit at repair preparation time. The exam
provenance and final report append the exact committed repair ID and its diff;
preparation rejects uncommitted changes to the repair files.
