# Blind heldout8 matching fixtures

Adapted from the restored heldout7 generator (123baaa). Specification: the authorized
heldout7 sections at f430c1b476f928bf223a5e9ee03290a953703875 and heldout8 sections at
623af044651bd52da36b25f37c7e0f323f04adb5. Selection is independent of model scores.
No matcher implementation, product alias resource, benchmark grid or exam report
was read. The fixture-only frozen GLEIF eligibility classifier is inherited.

Per EN/DE gated support: vendors 100/300, persons 200/600, addresses 200/600,
customer records 200/600, materials 240/720 (positive/negative). KIND retains
40 equal, 40 different and 40 missing cases; contracts a–h have 10 each.
GLEIF visible-link 100/300 and no-link 60/180 remain report-only with actual source
language tags. Cross-language materials have 100 positive-only pairs per direction.
Same-name persons, inherited material/address controls and spelled-out-versus-
abbreviation seal negatives are report-only. No AUC is defined for positive-only
populations. Floors remain .95; these artifacts contain no evaluation results.

Fresh equipment families, vendor roots, customer compound surnames, street forms,
series and seeds distinguish the population. Seeds are 202612220801/202612220802.
Exclusions include dev v3 (0ee60b3), heldout6 (44c24e0), and heldout7 (123baaa),
with historical source-byte hashes in exclusion_provenance.json. The GLEIF CC0
snapshot contains pages 41–50, filtered for excluded LEIs and all prior source
names; URLs, response hashes and snapshot hashes are in gleif_acquisition.json.
Page 51 returned HTTP 400; it is not part of the frozen source population.

Material controls are assigned deterministically without score guidance. Their
snippets are fixture vocabulary, not matcher rules. DN/PN/length/grade/seal
conflicts retain independent truth; family negatives change both product and
series. DE casing includes uppercase words and lowercase mm. Seal spellings come
from public manufacturer terminology (see both seal provenance files), including
ISO 1629/ASTM D1418 designations. Trade names are contextual fixture references,
not universal claims about engineering compatibility. Spelled-out positives stay
gated; spelled-out seal negatives are excluded from strict-zero evaluation.

pair_cases.csv defines eligibility, language, family and template. pair_slices.csv
labels every pair including KIND and edge contracts. surface_cases.csv and
surface_audit.csv provide material/address detail. Truth, slice labels, IDs and
provenance must never become compared input: columns.csv is the input allowlist.
Use entity/family clusters for uncertainty estimates; numeric substitutions are
not independent semantic families. Report support and positive availability,
including report-only slices and explicit/headerless record modes. Address
parser-unavailable cases require separate availability reporting; no parser or
model is invoked by this generator.

Regenerate offline: bash tools/text_fixtures/heldout8/regenerate.sh
Validate two full regenerations and red tests:
uv run --no-project tools/text_fixtures/heldout8/validate_regeneration.py
Phones are independently checked using phonenumbers==9.0.43 and country hints.
validation.json records full regeneration hashes and damaged-file checks.
SHA256SUMS freezes source, generator and output bytes; each file is under 2 MB.

## Surface-presence correction

Every entry in surface_cases.csv now has an independent text predicate in
surface_shapes.py, checked for every pair (including compound casing slices).
The pre-fix data failed with 806 absent shapes, including all four reported seal
slices and address styles whose optional unit/abbreviation was absent. The latter
are labelled ordinary_address, requiring visibly populated address text.

Seal variants replace the original seal on both sides of non-seal conflicts,
retaining the differing DN/PN/length/grade. A deterministic schedule swap places
seal-shape controls off elastomer-conflict rows without changing seeds, gated
support or the planned base control counts. Elastomer conflicts retain their
original incompatible seals. Different-seal spelled-out/abbreviation negatives
remain report-only. No score guidance was used. A damaged hardness pair is
specifically tested for rejection by the shape predicate.
