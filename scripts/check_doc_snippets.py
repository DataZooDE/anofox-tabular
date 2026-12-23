#!/usr/bin/env python3
"""scripts/check_doc_snippets.py

Docs/skills SQL snippet + function-name checker for anofox_tabular (ported from
anofox-forecast's scripts/check_doc_snippets.py).

Usage:
    python3 scripts/check_doc_snippets.py [FILE ...]
    python3 scripts/check_doc_snippets.py --changed-since REF
    python3 scripts/check_doc_snippets.py --out PATH [FILE ...]
    python3 scripts/check_doc_snippets.py --duckdb PATH --extension PATH [FILE ...]
    python3 scripts/check_doc_snippets.py --self-test

Default scan (no FILE args, no --changed-since): README.md, every docs/**/*.md (except
docs/reviews/ and the future contract docs/dev/text-models-design.md) and every
plugins/anofox-tabular/skills/**/*.md -- every ```sql fence in each is executed. Positional FILE args restrict the scan to exactly those files;
`--changed-since REF` selects the files changed relative to REF.

Each ```sql block runs in the shell of the local build (build/<ANOFOX_BUILD or
release>/duckdb) in an in-memory database, with the extension loaded from its file
(`-unsigned`, as scripts/duckdb-dev.sh does: DuckDB 2.0's shell does not link the
extension statically), telemetry off (DATAZOO_DISABLE_TELEMETRY=1), traces at `warn`,
`autoinstall_known_extensions = false`, `anofox_tab_text_auto_download = false` and a fresh
temporary directory as both cwd and HOME, so nothing is downloaded. With
ANOFOX_NER_AVAILABLE=1 or ANOFOX_TEXT_AVAILABLE=1 the real HOME (where the models are
cached) is kept; with ANOFOX_TEXT_AVAILABLE=1 auto-download stays off. A block runs on its own, after scripts/doc_snippets/fixtures.sql and after the
earlier setup blocks (CREATE TABLE/VIEW/MACRO, INSERT) of the same file that it
references (transitively).

--duckdb / --extension (or ANOFOX_DUCKDB_BIN / ANOFOX_EXT_PATH) name another shell and
another extension file, e.g. a stock DuckDB CLI and a released artifact.

A block can state its output in comment lines, checked when the block succeeds:
  -- expect: VALUE               the whole output is VALUE. With several such lines, the
                                 output has exactly these non-empty lines, in this order;
                                 without a VALUE, it is empty
  -- expect-contains: TEXT       the output contains TEXT (any number of these lines)
  -- expect-not-contains: TEXT   the output does not contain TEXT
Only what the block itself prints counts (not its fixtures or setup blocks), as the shell
writes it with `-list -noheader`: one line per row, values separated by `|`.

Status per block:
  PASS / FAIL
  EXPECTED-ERROR  the next fence is a ```text block whose first line is an error
                  (`Binder Error: ...`): the block must raise that error, its first line
                  matching the documented one (either may be cut short). Or the block is
                  keyed in scripts/doc_snippets/expected_errors.txt and must fail. A
                  block that shows an error sets up later blocks with the statements
                  before its last one.
  SYNOPSIS        keyed in scripts/doc_snippets/synopsis.txt -- a signature or
                  placeholder, never executed
  SKIP-NETWORK    INSTALL or an http(s)/s3 URL (never run); email validation in the
                  'dns'/'smtp' mode or a block keyed `network` in requires.txt (run
                  with ANOFOX_DOCS_NETWORK=1)
  NO-RUN          a ```sql no-run fence (install commands, file paths of your machine)
  SKIP-ENV        a block that needs libpostal data (any postal_* call, or keyed
                  `postal` in requires.txt; run with POSTAL_AVAILABLE=1) or the NER
                  model (keyed `ner`; run with ANOFOX_NER_AVAILABLE=1)
  SKIP-VERSION    the shell is older than 2.0 and the block starts with `-- DuckDB 2.0+`,
                  uses the TABULAR grammar (or its settings and catalog functions) or an
                  ANN retrieval backend, or reads a table that only such a block creates.
                  The other CREATE/INSERT statements of a skipped block still set up later
                  blocks

Function names: every `anofox_*` token in a backtick code span, and every token used
in call syntax (`name(`) whose first `_`-segment is the first segment of an
anofox_tabular function or alias (email_, phonenumber_, pii_, diff_, ...), in any
scanned markdown body and in a SKILL.md frontmatter description, must be a registered
function or setting (duckdb_functions(), duckdb_settings()), a macro the same file
creates, or listed in scripts/doc_snippets/allowed_names.txt (postal names are not
checked on a build without libpostal, which registers none). Otherwise it is a FAIL
("unknown function name <name>"). Tokens inside ```python/```text/... fences are not
checked; tokens inside ```sql fences are (the execution checks them too).

On a full scan, keys in expected_errors.txt / synopsis.txt / requires.txt whose block no
longer exists, and allowed_names.txt entries that are registered or no longer mentioned,
are STALE rows.

Writes a TSV (status, file, line, first SQL line, detail) to --out PATH (default
build/doc-snippets.tsv) and prints a summary line. Exit codes: 0 clean; 1 on any FAIL or
STALE; 2 if the shell or extension is missing or the function-name query fails.

Needs a build (`GEN=ninja make release`); `make check-docs` runs it, and the DuckDB 2.0
CI workflow (.github/workflows/Next20Tests.yml) runs it after the SQL tests.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(SCRIPT_DIR)

SUPPORT_DIR = os.path.join(SCRIPT_DIR, "doc_snippets")
FIXTURES_FILE = os.path.join(SUPPORT_DIR, "fixtures.sql")
EXPECTED_ERRORS_FILE = os.path.join(SUPPORT_DIR, "expected_errors.txt")
SYNOPSIS_FILE = os.path.join(SUPPORT_DIR, "synopsis.txt")
REQUIRES_FILE = os.path.join(SUPPORT_DIR, "requires.txt")
ALLOWED_NAMES_FILE = os.path.join(SUPPORT_DIR, "allowed_names.txt")

BUILD = os.environ.get("ANOFOX_BUILD", "release")


def binary_path(override, *default):
    """The absolute path of an override (blocks run in a temporary directory), or the
    file of the local build."""
    return os.path.abspath(override) if override else os.path.join(REPO_ROOT, "build", BUILD, *default)


DUCKDB_BIN = binary_path(os.environ.get("ANOFOX_DUCKDB_BIN"), "duckdb")
EXTENSION_FILE = binary_path(
    os.environ.get("ANOFOX_EXT_PATH"), "extension", "anofox_tabular", "anofox_tabular.duckdb_extension"
)
DEFAULT_OUT = os.path.join(REPO_ROOT, "build", "doc-snippets.tsv")

DEFAULT_SCAN_DIRS = ["docs", os.path.join("plugins", "anofox-tabular", "skills")]
EXCLUDED_DIRS = [os.path.join("docs", "reviews")]
# Approved future contract, not the current release API. Its shipped behavior is
# exercised in docs/api and the skills; keep the design record itself unchanged.
EXCLUDED_FILES = {os.path.join("docs", "dev", "text-models-design.md")}

FENCE_RE = re.compile(r"^```[ \t]*([A-Za-z0-9_+-]*)((?:[ \t]+[A-Za-z0-9_+-]+)*)[ \t]*$")
# the first line of a ```text block that shows the error a ```sql block raises
ERROR_OUTPUT_RE = re.compile(r"^[A-Z][A-Za-z ]* Error: ")
SETUP_RE = re.compile(
    r"\b(CREATE\s+(OR\s+REPLACE\s+)?(TEMP\s+|TEMPORARY\s+)?(TABLE|VIEW|MACRO)|INSERT)\b",
    re.IGNORECASE,
)
CREATE_NAME_RE = re.compile(
    r"\bCREATE\s+(?:OR\s+REPLACE\s+)?(?:TEMP\s+|TEMPORARY\s+)?(?:TABLE|VIEW|MACRO)\s+"
    r"(?:IF\s+NOT\s+EXISTS\s+)?([A-Za-z_][A-Za-z0-9_]*)",
    re.IGNORECASE,
)
INSERT_NAME_RE = re.compile(r"\bINSERT\s+INTO\s+([A-Za-z_][A-Za-z0-9_]*)", re.IGNORECASE)
PLACEHOLDER_ELLIPSIS_RE = re.compile(r"(?<!\d)\.\.\.(?!\d)")
NETWORK_RE = re.compile(r"\bINSTALL\b|https?://|s3://", re.IGNORECASE)
POSTAL_RE = re.compile(r"\b(?:anofox_tab_)?postal_[a-z0-9_]+\s*\(", re.IGNORECASE)
# email validation in the 'dns' or 'smtp' mode (also inside a quoted check expression)
EMAIL_NETWORK_RE = re.compile(r"\bemail_[a-z_]+\s*\(.*?'{1,2}(?:dns|smtp)'{1,2}", re.IGNORECASE | re.DOTALL)
POSTAL_NAME_RE = re.compile(r"^(?:anofox_tab_)?postal_")
POSTAL_SETTING_RE = re.compile(r"\banofox_tab_postal_[a-z0-9_]+\b(?!\s*\()", re.IGNORECASE)
V2_ONLY_RE = re.compile(r"\A\s*--\s*DuckDB 2\.0\+")
# SQL that only DuckDB 2.0 has, matched without comments and string literals: the grammar
# settings, their catalog functions and the TABULAR statements and expressions
V2_DIALECT_RE = re.compile(
    r"\b(?:SET|RESET)\s+(?:(?:SESSION|LOCAL|GLOBAL)\s+)?(?:current_dialect|active_grammar_extensions)\b"
    r"|\bduckdb_(?:dialects|grammar_extensions)\s*\("
    r"|\bSHOW\s+TABULAR\b"
    r"|\bTABULAR\s+(?:CHECK|MASK|SCAN|AUDIT|EXTRACT|MAP|MATCH|DEDUPE|PROFILE|ANOMALIES|DIFF|VALIDATE|PARSE)\b",
    re.IGNORECASE,
)
# the ANN backends of text_dedupe_clusters() are extensions for DuckDB 2.0
V2_RETRIEVAL_RE = re.compile(r"\bretrieval\s*:=\s*'(?:duckir|vss)'", re.IGNORECASE)
SQL_COMMENT_OR_STRING_RE = re.compile(r"--[^\n]*|/\*.*?\*/|'(?:[^']|'')*'", re.DOTALL)
DIRECTIVE_RE = re.compile(r"^[ \t]*--[ \t]*expect((?:-[a-z-]+)?):[ \t]*(.*?)[ \t]*$", re.MULTILINE)
DIRECTIVES = {"": "expect", "-contains": "expect-contains", "-not-contains": "expect-not-contains"}
# printed before a block with directives, so that only its own output is compared
OUTPUT_MARKER = "=== check_doc_snippets: block output ==="
# A block's own LOAD of the extension by name: the extension is already loaded from
# its file, and by name DuckDB would look in the (empty, temporary) extension dir.
LOAD_SELF_RE = re.compile(r"^\s*LOAD\s+'?anofox_tabular'?\s*;\s*$", re.IGNORECASE | re.MULTILINE)

# `anofox_x` or `anofox_x(...)`, not file names (`anofox_email.cpp`) or prefixes (`anofox_tab_*`)
ANOFOX_BACKTICK_RE = re.compile(r"`(anofox_[a-z0-9_]*[a-z0-9])(?=`|\()")
CALL_RE = re.compile(r"(?<![A-Za-z0-9_.])([a-z][a-z0-9]*(?:_[a-z0-9]+)+)\s*\(")

REQUIRE_KINDS = {
    "postal": ("SKIP-ENV", "POSTAL_AVAILABLE"),
    "ner": ("SKIP-ENV", "ANOFOX_NER_AVAILABLE"),
    "text": ("SKIP-ENV", "ANOFOX_TEXT_AVAILABLE"),
    "network": ("SKIP-NETWORK", "ANOFOX_DOCS_NETWORK"),
}
STATUSES = ["PASS", "FAIL", "EXPECTED-ERROR", "SYNOPSIS", "NO-RUN", "SKIP-NETWORK", "SKIP-ENV", "SKIP-VERSION", "STALE"]


def read_text(abs_path):
    with open(abs_path, encoding="utf-8") as f:
        return f.read()


def is_excluded(rel_path):
    return rel_path in EXCLUDED_FILES or any(
        rel_path == d or rel_path.startswith(d + os.sep) for d in EXCLUDED_DIRS
    )


def changed_md_files(ref):
    result = subprocess.run(
        ["git", "diff", "--name-only", ref, "--", "README.md"] + DEFAULT_SCAN_DIRS,
        cwd=REPO_ROOT, capture_output=True, text=True, check=True,
    )
    files = [line.strip() for line in result.stdout.splitlines() if line.strip()]
    return [
        f for f in files
        if f.endswith(".md") and not is_excluded(f) and os.path.exists(os.path.join(REPO_ROOT, f))
    ]


def default_scan_files():
    files = []
    if os.path.exists(os.path.join(REPO_ROOT, "README.md")):
        files.append("README.md")
    for scan_dir in DEFAULT_SCAN_DIRS:
        abs_dir = os.path.join(REPO_ROOT, scan_dir)
        if not os.path.isdir(abs_dir):
            continue
        for root, dirs, fnames in os.walk(abs_dir):
            dirs.sort()
            for fn in sorted(fnames):
                rel = os.path.relpath(os.path.join(root, fn), REPO_ROOT)
                if fn.endswith(".md") and not is_excluded(rel):
                    files.append(rel)
    return files


def iter_fences(text):
    """Yield (language, attributes, body_text, start_line_idx, end_line_idx) for every
    fenced block; attributes are the words after the language (```sql no-run)."""
    lines = text.splitlines()
    i, n = 0, len(lines)
    while i < n:
        m = FENCE_RE.match(lines[i].strip())
        if m:
            lang = m.group(1).lower()
            attrs = set(m.group(2).split())
            start = i
            body = []
            i += 1
            while i < n and lines[i].strip() != "```":
                body.append(lines[i])
                i += 1
            yield lang, attrs, "\n".join(body), start, i
        i += 1


def extract_sql_blocks(text):
    """Return list of (block_text, start_line_idx, attributes, expected_error) for ```sql
    fenced blocks. expected_error is the error line (or tuple of error lines when multiple
    lines match) from the next fence when that fence is a ```text block starting with an error
    (`Binder Error: ...`), else None."""
    fences = list(iter_fences(text or ""))
    blocks = []
    for idx, (lang, attrs, body, start, _) in enumerate(fences):
        if lang != "sql":
            continue
        expected_error = None
        if idx + 1 < len(fences) and fences[idx + 1][0] == "text":
            non_empty = [ln.strip() for ln in fences[idx + 1][2].splitlines() if ln.strip()]
            if non_empty and ERROR_OUTPUT_RE.match(non_empty[0]):
                errs = [ln for ln in non_empty if ERROR_OUTPUT_RE.match(ln)]
                expected_error = errs[0] if len(errs) == 1 else tuple(errs)
        blocks.append((body, start, attrs, expected_error))
    return blocks


def normalize_ws(text):
    return " ".join(text.split())


def error_matches(expected, actual):
    """The documented error line (or any line in a tuple of alternatives) and the raised one
    agree; either may be cut short."""
    if isinstance(expected, (tuple, list)):
        return any(error_matches(item, actual) for item in expected)
    e, a = normalize_ws(expected), normalize_ws(actual)
    return bool(e) and bool(a) and (a.startswith(e) or e.startswith(a))


def first_non_comment_line(block_text):
    for line in block_text.splitlines():
        stripped = line.strip()
        if stripped and not stripped.startswith("--"):
            return stripped
    for line in block_text.splitlines():
        if line.strip():
            return line.strip()
    return ""


def load_key_set(path):
    if not os.path.exists(path):
        return set()
    with open(path, encoding="utf-8") as f:
        return {line.rstrip("\n") for line in f if line.strip() and not line.startswith("#")}


def load_requires(path):
    """file<TAB>first line<TAB>kind -> {key: kind}."""
    requires = {}
    if not os.path.exists(path):
        return requires
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) != 3 or parts[2] not in REQUIRE_KINDS:
                print(f"ERROR: bad requires.txt line (want file<TAB>first line<TAB>postal|ner|text|network): {line}",
                      file=sys.stderr)
                sys.exit(2)
            requires[f"{parts[0]}\t{parts[1]}"] = parts[2]
    return requires


def load_allowed_names(path):
    """name<TAB>reason, one per line; blank lines and '#'-comment lines ignored."""
    names = {}
    if not os.path.exists(path):
        return names
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip() or line.strip().startswith("#"):
                continue
            parts = line.split("\t", 1)
            if parts[0].strip():
                names[parts[0].strip()] = parts[1].strip() if len(parts) > 1 else ""
    return names


def strip_sql_comments(text):
    return "\n".join(line.split("--", 1)[0] for line in text.splitlines())


def strip_comments_and_strings(text, keep_strings=False):
    """Comments become a space and string literals '' (unless kept). Unlike
    strip_sql_comments(), a `--` inside a string literal is not a comment."""
    def replace(match):
        if match.group(0).startswith("'"):
            return match.group(0) if keep_strings else "''"
        return " "
    return SQL_COMMENT_OR_STRING_RE.sub(replace, text)


def uses_v2_syntax(sql):
    return bool(V2_DIALECT_RE.search(strip_comments_and_strings(sql))
                or V2_RETRIEVAL_RE.search(strip_comments_and_strings(sql, keep_strings=True)))


def mentions_any(sql, names):
    """Comments do not count, string literals do: functions take table names as strings."""
    code = strip_comments_and_strings(sql, keep_strings=True)
    return any(re.search(r"\b" + re.escape(name) + r"\b", code) for name in names)


def split_v2_setup(block_text, v2_names):
    """(setup SQL that also runs before DuckDB 2.0, names that exist only on 2.0) of a block
    skipped for its version. v2_names are the 2.0-only names of the earlier blocks. A block
    skipped only for its `-- DuckDB 2.0+` line may need 2.0 anywhere: nothing is portable."""
    v2_names = set(v2_names)
    if not uses_v2_syntax(block_text) and not mentions_any(block_text, v2_names):
        return "", v2_names | setup_created_names(block_text)
    portable = []
    for statement in STATEMENT_END_RE.split(block_text):
        if not SETUP_RE.search(strip_comments_and_strings(statement)):
            continue
        if uses_v2_syntax(statement) or mentions_any(statement, v2_names - self_created_names(statement)):
            v2_names |= setup_created_names(statement)
        else:
            portable.append(statement.strip() + ";")
            v2_names -= self_created_names(statement)
    return "\n".join(portable), v2_names


def parse_directives(block_text):
    """[(directive, value)] of the `-- expect...:` lines; an unknown one keeps its name."""
    return [(DIRECTIVES.get(m.group(1), "unknown expect" + m.group(1)), m.group(2))
            for m in DIRECTIVE_RE.finditer(block_text)]


def one_line(text, limit=200):
    """For the TSV and the terminal: no line breaks or tabs, cut at `limit`."""
    flat = text.replace("\t", "\\t").replace("\n", "\\n")
    return flat if len(flat) <= limit else flat[:limit] + "..."


def directive_mismatch(directives, stdout):
    """What is wrong with the output of a successful block, or None."""
    output = "\n".join(line.strip() for line in stdout.splitlines() if line.strip())
    problems = []
    for directive, value in directives:
        if directive.startswith("unknown "):
            problems.append(f"{directive}: is not a directive (expect, expect-contains, expect-not-contains)")
        elif directive != "expect" and not value:
            problems.append(f"{directive}: needs a text")
        elif directive == "expect-contains" and value not in output:
            problems.append(f"expected stdout to contain '{one_line(value)}', got '{one_line(output)}'")
        elif directive == "expect-not-contains" and value in output:
            problems.append(f"expected stdout not to contain '{one_line(value)}', got '{one_line(output)}'")
    exact = [value for directive, value in directives if directive == "expect"]
    if exact:
        expected = "\n".join(value for value in exact if value)
        if output != expected:
            problems.append(f"expected stdout '{one_line(expected)}', got '{one_line(output)}'")
    return "; ".join(problems) or None


def evaluate_result(rc, stdout, stderr, listed_error=False, shown_error=None, directives=()):
    """(status, detail) of an executed block. An error the docs announce takes precedence:
    the directives describe the output of a block that succeeds."""
    if rc == 0:
        if listed_error or shown_error:
            return "FAIL", "expected an error but the block passed"
        mismatch = directive_mismatch(directives, stdout.rpartition(OUTPUT_MARKER)[2])
        return ("FAIL", mismatch) if mismatch else ("PASS", "")
    actual = first_error_line(stderr, stdout)
    if shown_error is not None:
        if error_matches(shown_error, actual):
            return "EXPECTED-ERROR", ""
        shown_label = " | ".join(shown_error)[:90] if isinstance(shown_error, (tuple, list)) else shown_error[:90]
        return "FAIL", f"the docs show '{shown_label}' but the block raised '{actual}'"
    return ("EXPECTED-ERROR", "") if listed_error else ("FAIL", actual)


TRANSACTION_RE = re.compile(r"^(?:BEGIN|START\s+TRANSACTION)\b", re.IGNORECASE)
STATEMENT_END_RE = re.compile(r";[ \t]*(?:--[^\n]*)?(?:\n|\Z)")


def setup_part_of_error_block(block_text):
    """The statements before the last one: in a block that shows an error, the last
    statement raises it and the ones before set up its data. A block that opens a
    transaction (BEGIN ... error ... ROLLBACK) keeps only the statements before BEGIN."""
    statements = [st for st in STATEMENT_END_RE.split(block_text) if strip_sql_comments(st).strip()]
    for i, st in enumerate(statements):
        if TRANSACTION_RE.match(strip_sql_comments(st).strip()):
            statements = statements[:i] + ["-"]  # the placeholder stands for the failing part
            break
    return ";\n".join(statements[:-1]) + ";" if len(statements) > 1 else ""


def setup_created_names(block_text):
    text = strip_sql_comments(block_text)
    return set(CREATE_NAME_RE.findall(text)) | set(INSERT_NAME_RE.findall(text))


def self_created_names(text):
    return {n for n in CREATE_NAME_RE.findall(text) if n}


def select_required_setup(target_text, setup_accum, fixture_names=()):
    """Transitive closure of setup blocks (in doc order) referenced by target_text,
    excluding names the target creates itself and names fixtures.sql provides."""
    shadowed = self_created_names(strip_sql_comments(target_text)) | set(fixture_names)
    needed_text = [strip_sql_comments(target_text)]
    included = []
    included_names = set()
    changed = True
    while changed:
        changed = False
        combined = "\n".join(needed_text)
        for names, block_text in setup_accum:
            if id(block_text) in included_names or not (names - shadowed):
                continue
            if any(re.search(r"\b" + re.escape(name) + r"\b", combined) for name in names - shadowed):
                included.append(block_text)
                included_names.add(id(block_text))
                needed_text.append(strip_sql_comments(block_text))
                changed = True
    order = {id(bt): i for i, (_, bt) in enumerate(setup_accum)}
    included.sort(key=lambda bt: order.get(id(bt), 0))
    return included


def first_error_line(stderr, stdout):
    for stream in (stderr, stdout):
        for line in stream.splitlines():
            stripped = line.strip()
            # skip the extension's trace lines, the error is what follows them
            if stripped and not stripped.startswith("[anofox]") and not stripped.startswith("["):
                return stripped[:200]
    return ""


_SHELL_ARGS = None


def shell_args():
    """-no-agent on 2.0 (terse agent output when stdout is not a terminal), not on 1.5."""
    global _SHELL_ARGS
    if _SHELL_ARGS is None:
        args = [DUCKDB_BIN, "-unsigned"]
        probe = subprocess.run([DUCKDB_BIN, "-no-agent", "-c", "SELECT 1"], capture_output=True, text=True)
        if probe.returncode == 0:
            args.append("-no-agent")
        _SHELL_ARGS = args + ["-bail", "-list", ":memory:"]
    return _SHELL_ARGS


def run_block_safe(sql_text, timeout=120):
    """Execute sql_text in :memory: with the extension loaded, a fresh temp dir as cwd
    and HOME (removed afterward), autoinstall disabled, telemetry off."""
    tmp_dir = tempfile.mkdtemp(prefix="doc_snippets_")
    try:
        env = dict(os.environ)
        env["DATAZOO_DISABLE_TELEMETRY"] = "1"
        extension_literal = EXTENSION_FILE.replace("'", "''")
        prelude = (
            "SET autoinstall_known_extensions = false;\n"
            f"LOAD '{extension_literal}';\n"
            "SET anofox_tab_trace_level = 'warn';\n"
        )
        if env_enabled("ANOFOX_NER_AVAILABLE"):
            pass  # keep HOME: the NER model is cached there
        elif env_enabled("ANOFOX_TEXT_AVAILABLE"):
            # keep HOME so cached text models load locally without network downloads
            prelude += "SET anofox_tab_text_auto_download = false;\n"
        else:
            # offline: never download text/NER models (e.g. bert-multi, 161 MiB) into the temporary HOME
            env["HOME"] = tmp_dir
            prelude += "SET anofox_tab_text_auto_download = false;\n"
        try:
            result = subprocess.run(
                shell_args(), input=prelude + LOAD_SELF_RE.sub("", sql_text), cwd=tmp_dir,
                capture_output=True, text=True, timeout=timeout, env=env,
            )
            return result.returncode, result.stdout, result.stderr
        except subprocess.TimeoutExpired:
            return 124, "", f"TIMEOUT after {timeout}s"
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


def query_registered_names():
    """All function and setting names, and the anofox_tabular name prefixes."""
    rc, out, err = run_block_safe(
        "SELECT DISTINCT function_name FROM duckdb_functions()\n"
        "UNION SELECT name FROM duckdb_settings();\n"
    )
    if rc != 0:
        print(f"ERROR: failed to query the registered names: {(err.strip() or out.strip())[:500]}", file=sys.stderr)
        sys.exit(2)
    names = {line.strip() for line in out.splitlines() if line.strip()}
    return names, tabular_prefixes(names)


def tabular_prefixes(names):
    """First `_`-segment of every anofox_tab_* function and of its short alias."""
    prefixes = {"anofox"}
    for name in names:
        if name.startswith("anofox_tab_"):
            alias = name[len("anofox_tab_"):]
            if alias in names and "_" in alias:
                prefixes.add(alias.split("_", 1)[0])
    return prefixes


def collect_name_mentions(text, prefixes):
    """(name, line_no) mentions to resolve: `anofox_*` code spans and anofox_tabular-
    prefixed call syntax, outside non-SQL fences."""
    lines = text.splitlines()
    skip = set()
    for lang, _, _, start, end in iter_fences(text):
        if lang != "sql":
            skip.update(range(start, end + 1))
    mentions = []
    for i, line in enumerate(lines):
        if i in skip:
            continue
        for m in ANOFOX_BACKTICK_RE.finditer(line):
            mentions.append((m.group(1), i + 1))
        for m in CALL_RE.finditer(line):
            name = m.group(1)
            if name.split("_", 1)[0] in prefixes and not name.startswith("anofox_"):
                mentions.append((name, i + 1))
            elif name.startswith("anofox_"):
                mentions.append((name, i + 1))
    return mentions


def env_enabled(var):
    return os.environ.get(var, "") not in ("", "0")


def classify_skip(key, block_text, requires, synopsis_keys, duckdb_major, attrs=frozenset()):
    """Return (status, detail) if the block is not executed, else None."""
    if "no-run" in attrs:
        return "NO-RUN", "```sql no-run block, not executed"
    if NETWORK_RE.search(block_text):
        return "SKIP-NETWORK", "INSTALL or URL in the block, never executed"
    if duckdb_major < 2 and (V2_ONLY_RE.search(block_text) or uses_v2_syntax(block_text)):
        return "SKIP-VERSION", "DuckDB 2.0+ block, the shell is older"
    if key in synopsis_keys:
        return "SYNOPSIS", "signature or placeholder, not executed"
    kind = requires.get(key)
    code = strip_sql_comments(block_text)
    if kind is None and POSTAL_RE.search(code):
        kind = "postal"
    if kind is None and EMAIL_NETWORK_RE.search(code):
        kind = "network"
    if kind is not None:
        status, var = REQUIRE_KINDS[kind]
        if not env_enabled(var):
            return status, f"needs {kind} (set {var}=1 to run)"
    return None


def self_test():
    md = (
        "---\nname: x\ndescription: >\n  Uses `anofox_tab_email_is_valid` and email_validate(...).\n---\n"
        "Call `email_is_valid('a@b.de')` or email_bogus(1).\n"
        "```python\nemail_ignored(1)\n```\n"
        "```sql\nCREATE TABLE t AS SELECT 1 AS a;\n```\n"
        "```sql\nSELECT * FROM t;\n```\n"
        "```sql\nSELECT postal_parse_address('x');\n```\n"
    )
    names = {"anofox_tab_email_is_valid", "email_is_valid", "anofox_tab_email_validate", "email_validate",
             "anofox_tab_postal_parse_address", "postal_parse_address"}
    prefixes = tabular_prefixes(names)
    assert prefixes == {"anofox", "email", "postal"}, prefixes
    mentioned = [n for n, _ in collect_name_mentions(md, prefixes)]
    assert "anofox_tab_email_is_valid" in mentioned and "email_validate" in mentioned, mentioned
    assert "email_bogus" in mentioned and "email_is_valid" in mentioned, mentioned
    assert "email_ignored" not in mentioned, mentioned
    blocks = extract_sql_blocks(md)
    assert len(blocks) == 3, blocks
    setup = [(setup_created_names(blocks[0][0]), blocks[0][0])]
    assert select_required_setup(blocks[1][0], setup) == [blocks[0][0]]
    assert select_required_setup(blocks[0][0], setup) == []
    key = f"SKILL.md\t{first_non_comment_line(blocks[2][0])}"
    def status_of(*a):
        return (classify_skip(*a) or (None,))[0]

    saved = os.environ.pop("POSTAL_AVAILABLE", None)
    try:
        assert status_of(key, blocks[2][0], {}, set(), 2) == "SKIP-ENV"
        assert status_of(key, blocks[2][0], {}, {key}, 2) == "SYNOPSIS"
        assert status_of("k", "INSTALL x;", {}, set(), 2) == "SKIP-NETWORK"
        assert status_of("k", "SELECT 1;", {"k": "ner"}, set(), 2) == "SKIP-ENV"
        assert classify_skip("k", "SELECT 1;", {}, set(), 2) is None
        assert status_of("k", "-- DuckDB 2.0+\nSELECT 1;", {}, set(), 1) == "SKIP-VERSION"
    finally:
        if saved is not None:
            os.environ["POSTAL_AVAILABLE"] = saved
    err_md = "```sql no-run\nINSTALL x;\n```\n```sql\nSELECT 1/0;\n```\n\n```text\nBinder Error: boom\n```\n"
    err_blocks = extract_sql_blocks(err_md)
    assert err_blocks[0][2] == {"no-run"} and err_blocks[0][3] is None, err_blocks
    assert err_blocks[1][3] == "Binder Error: boom", err_blocks
    assert status_of("k", "SELECT 1;", {}, set(), 2, {"no-run"}) == "NO-RUN"
    assert error_matches("Binder Error: boom", "Binder Error:  boom at line 1")
    assert not error_matches("Binder Error: boom", "Catalog Error: boom")
    multi_err_md = (
        "```sql\nSELECT 1/0;\n```\n\n```text\n"
        "Invalid Input Error: bad cast\n"
        "Binder Error: no match\n```\n"
    )
    multi_err_blocks = extract_sql_blocks(multi_err_md)
    multi_expected = ("Invalid Input Error: bad cast", "Binder Error: no match")
    assert multi_err_blocks[0][3] == multi_expected, multi_err_blocks
    assert error_matches(multi_expected, "Invalid Input Error: bad cast here")
    assert error_matches(multi_expected, "Binder Error: no match here")
    assert not error_matches(multi_expected, "Catalog Error: unrelated")
    assert evaluate_result(1, "", "Invalid Input Error: bad cast", shown_error=multi_expected) == ("EXPECTED-ERROR", "")
    assert evaluate_result(1, "", "Binder Error: no match", shown_error=multi_expected) == ("EXPECTED-ERROR", "")
    assert evaluate_result(1, "", "Catalog Error: unrelated", shown_error=multi_expected)[0] == "FAIL"
    assert evaluate_result(0, "", "", shown_error=multi_expected) == ("FAIL", "expected an error but the block passed")
    assert setup_created_names("CREATE TABLE a AS SELECT 1;\nCREATE VIEW b AS SELECT 2;") == {"a", "b"}
    assert setup_part_of_error_block("CREATE TABLE a (x INT);\nINSERT INTO a VALUES (1);\n\nSELECT boom(x) FROM a;") \
        == "CREATE TABLE a (x INT);\nINSERT INTO a VALUES (1);"
    assert setup_part_of_error_block("SELECT boom();") == ""
    assert setup_part_of_error_block("CREATE TABLE a (x INT);\nBEGIN;\nINSERT INTO a VALUES (1);\nSELECT boom();\nROLLBACK;") \
        == "CREATE TABLE a (x INT);"
    assert setup_part_of_error_block("BEGIN;\nINSERT INTO a VALUES (1);\nSELECT boom();") == ""
    assert status_of("k", "SELECT email_validate('a@b.de', 'dns');", {}, set(), 2) == "SKIP-NETWORK"
    assert status_of("k", "FROM compliance('c', 'email_is_valid(email, ''smtp'')');", {}, set(), 2) == "SKIP-NETWORK"
    assert status_of("k", "SELECT email_validate('a@b.de', 'regex');", {}, set(), 2) is None
    assert LOAD_SELF_RE.sub("", "LOAD anofox_tabular;\nSELECT 1;") == "\nSELECT 1;"
    self_test_directives()
    self_test_versions(status_of)
    print("check_doc_snippets: self-test passed")
    return 0


def self_test_directives():
    assert parse_directives("SELECT 1;\n-- expected day: Monday\n-- we expect: nothing") == []
    assert parse_directives("-- expect: 1|a \n  --expect-contains: x: y\n-- expect-not-contains: z\nSELECT 1;") == [
        ("expect", "1|a"), ("expect-contains", "x: y"), ("expect-not-contains", "z")]
    assert parse_directives("-- expect:\nSELECT 1;") == [("expect", "")]

    def result(stdout, sql, rc=0, stderr="", **kwargs):
        return evaluate_result(rc, stdout, stderr, directives=parse_directives(sql), **kwargs)

    passed = ("PASS", "")
    assert result("anything\n", "SELECT 1;") == passed
    assert result("  42\n\n", "-- expect: 42") == passed
    assert result("42\n", "-- expect: 4") == ("FAIL", "expected stdout '4', got '42'")
    # several exact lines are the lines of the output, in order
    assert result("1|a\n2|b\n", "-- expect: 1|a\n-- expect: 2|b") == passed
    assert result("2|b\n1|a\n", "-- expect: 1|a\n-- expect: 2|b") == (
        "FAIL", "expected stdout '1|a\\n2|b', got '2|b\\n1|a'")
    assert result("1|a\n2|b\n3|c\n", "-- expect: 1|a\n-- expect: 2|b")[0] == "FAIL"
    assert result("\n", "-- expect:") == passed
    assert result("1\n", "-- expect:")[0] == "FAIL"
    # contains: every line is checked and every mismatch reported
    assert result("alpha beta\n", "-- expect-contains: alpha\n-- expect-contains: beta") == passed
    status, detail = result("alpha\n", "-- expect-contains: beta\n-- expect-contains: alpha\n-- expect-contains: gamma")
    assert status == "FAIL" and "expected stdout to contain 'beta', got 'alpha'" in detail, detail
    assert "to contain 'gamma'" in detail and "to contain 'alpha'" not in detail, detail
    assert result("alpha\n", "-- expect-contains: alpha\n-- expect: beta") == (
        "FAIL", "expected stdout 'beta', got 'alpha'")
    assert result("alpha\n", "-- expect-not-contains: beta") == passed
    assert result("alpha\n", "-- expect-not-contains: alp") == (
        "FAIL", "expected stdout not to contain 'alp', got 'alpha'")
    # a mistyped directive must not pass unnoticed
    assert "is not a directive" in result("a\n", "-- expect-contain: a")[1]
    assert result("a\n", "-- expect-contains:") == ("FAIL", "expect-contains: needs a text")
    # only the output after the marker is the block's own
    assert result(f"setup\n{OUTPUT_MARKER}\n7\n", "-- expect: 7") == passed
    assert result(f"setup\n{OUTPUT_MARKER}\n7\n", "-- expect-contains: setup")[0] == "FAIL"
    # an announced error takes precedence over the directives
    boom = "Binder Error: boom"
    assert result("", "-- expect: 1", rc=1, stderr=boom) == ("FAIL", boom)
    assert result("", "-- expect: 1", rc=1, stderr=boom, shown_error=boom) == ("EXPECTED-ERROR", "")
    assert result("", "-- expect: 1", rc=1, stderr=boom, listed_error=True) == ("EXPECTED-ERROR", "")
    assert result("", "", rc=1, stderr="Catalog Error: x", shown_error=boom)[0] == "FAIL"
    for announced in ({"shown_error": boom}, {"listed_error": True}):
        assert result("1\n", "-- expect: 1", **announced) == ("FAIL", "expected an error but the block passed")
    assert one_line("a\nb\tc") == "a\\nb\\tc"
    assert one_line("x" * 300) == "x" * 200 + "..."


def self_test_versions(status_of):
    dialect_blocks = (
        "SET active_grammar_extensions = ['tabular'];",
        "set current_dialect = 'tabular';",
        "RESET current_dialect;",
        "SHOW TABULAR STATUS;",
        "SELECT * FROM (TABULAR CHECK ON t (n: ROWS > 0));",
        "SELECT TABULAR\n  VALIDATE EMAIL 'a@b.de';",
        "SELECT name FROM duckdb_grammar_extensions();",
        "FROM text_dedupe_clusters('t', 'id', ['a', 'b'], retrieval := 'vss');",
    )
    standard_blocks = (
        "SELECT email_is_valid('a@b.de');",
        "SELECT 1; -- on 2.0: TABULAR CHECK ON t (...)",
        "/* SET current_dialect = 'tabular' */ SELECT 1;",
        "SELECT 'use TABULAR MASK -- it''s 2.0 only';",
        "SELECT tabular FROM checks;",
        "FROM text_dedupe_clusters('t', 'id', ['a', 'b'], retrieval := 'exact');",
    )
    for sql in dialect_blocks:
        assert status_of("k", sql, {}, set(), 1) == "SKIP-VERSION", sql
        assert status_of("k", sql, {}, set(), 2) is None, sql
    for sql in standard_blocks:
        assert status_of("k", sql, {}, set(), 1) is None, sql
        assert status_of("k", sql, {}, set(), 2) is None, sql

    # the portable statements of a skipped block still set up later blocks
    block = ("SET current_dialect = 'tabular';\n"
             "CREATE TABLE base (x INT);\nINSERT INTO base VALUES (1);\n"
             "CREATE TABLE masked AS FROM (TABULAR MASK ON base (x));\n"
             "CREATE TABLE derived AS FROM masked;\n")
    portable, v2_names = split_v2_setup(block, set())
    assert portable == "CREATE TABLE base (x INT);\nINSERT INTO base VALUES (1);", portable
    assert v2_names == {"masked", "derived"}, v2_names
    assert mentions_any("FROM volume('derived', 1);", v2_names)
    assert not mentions_any("SELECT 1; -- derived", v2_names)
    assert split_v2_setup("-- DuckDB 2.0+\nCREATE TABLE only_v2 AS SELECT 1;", set()) == ("", {"only_v2"})
    assert split_v2_setup("CREATE TABLE z AS FROM masked;\nCREATE TABLE y (a INT);", {"masked"}) == (
        "CREATE TABLE y (a INT);", {"masked", "z"})

    assert binary_path("some/duckdb") == os.path.join(os.getcwd(), "some", "duckdb")
    assert binary_path(None, "duckdb") == binary_path("", "duckdb") == os.path.join(REPO_ROOT, "build", BUILD, "duckdb")


def main():
    global DUCKDB_BIN, EXTENSION_FILE
    args = sys.argv[1:]
    if args == ["--self-test"]:
        return self_test()
    files_arg, changed_since, out_path = [], None, DEFAULT_OUT
    i = 0
    while i < len(args):
        a = args[i]
        if a in ("--changed-since", "--out", "--duckdb", "--extension"):
            i += 1
            if i >= len(args):
                print(f"ERROR: {a} requires an argument", file=sys.stderr)
                return 1
            if a == "--changed-since":
                changed_since = args[i]
            elif a == "--duckdb":
                DUCKDB_BIN = binary_path(args[i])
            elif a == "--extension":
                EXTENSION_FILE = binary_path(args[i])
            else:
                out_path = args[i]
        else:
            files_arg.append(a)
        i += 1

    for path, what in ((DUCKDB_BIN, "duckdb shell"), (EXTENSION_FILE, "extension")):
        if not os.path.exists(path):
            print(f"ERROR: {what} not found at {path} -- build it first (GEN=ninja make release) or set "
                  "ANOFOX_DUCKDB_BIN and ANOFOX_EXT_PATH", file=sys.stderr)
            return 2

    is_full_scan = not files_arg and not changed_since
    if files_arg:
        files = files_arg
    elif changed_since:
        files = changed_md_files(changed_since)
    else:
        files = default_scan_files()

    fixtures = read_text(FIXTURES_FILE) if os.path.exists(FIXTURES_FILE) else ""
    fixture_names = set(CREATE_NAME_RE.findall(strip_sql_comments(fixtures)))
    expected_errors = load_key_set(EXPECTED_ERRORS_FILE)
    synopsis_keys = load_key_set(SYNOPSIS_FILE)
    requires = load_requires(REQUIRES_FILE)
    allowed_names = load_allowed_names(ALLOWED_NAMES_FILE)
    registered_names, prefixes = query_registered_names()
    # a build without libpostal (macOS, Windows, ANOFOX_TABULAR_NO_LIBPOSTAL=1) registers no
    # postal function or setting: their names cannot be checked there
    postal_built = any(n.startswith("anofox_tab_postal") for n in registered_names)
    rc, out, _ = run_block_safe("SELECT version();\n")
    m = re.search(r"v(\d+)\.", out or "")
    duckdb_major = int(m.group(1)) if rc == 0 and m else 0
    if "active_grammar_extensions" in registered_names:
        # a 2.0 build without a version tag reports v0.0.1
        duckdb_major = max(duckdb_major, 2)

    rows = []  # [status, file, line, first SQL line, detail]; status filled in by run_job
    jobs = []
    counts = {s: 0 for s in STATUSES}
    all_block_keys, all_mentioned_names, seen_unknown = set(), set(), set()

    for rel_path in files:
        abs_path = os.path.join(REPO_ROOT, rel_path)
        if not os.path.exists(abs_path):
            continue
        text = read_text(abs_path)
        own_macros = self_created_names(text)

        for name, line_no in collect_name_mentions(text, prefixes):
            all_mentioned_names.add(name)
            if name in registered_names or name in allowed_names or name in own_macros:
                continue
            if not postal_built and POSTAL_NAME_RE.match(name):
                continue
            if (rel_path, name) in seen_unknown:
                continue
            seen_unknown.add((rel_path, name))
            rows.append(["FAIL", rel_path, str(line_no), "", f"unknown function name {name}"])

        setup_accum = []
        v2_names = set()  # created only by blocks that are skipped before DuckDB 2.0
        for block_text, start_line, attrs, shown_error in extract_sql_blocks(text):
            first_line = first_non_comment_line(block_text)
            key = f"{rel_path}\t{first_line}"
            all_block_keys.add(key)
            is_placeholder = bool(PLACEHOLDER_ELLIPSIS_RE.search(block_text))
            skip = classify_skip(key, block_text, requires, synopsis_keys, duckdb_major, attrs)
            if not skip and not postal_built and POSTAL_SETTING_RE.search(strip_sql_comments(block_text)):
                # e.g. SET anofox_tab_postal_auto_download: the setting exists only in builds
                # with the postal module (not Windows, not ANOFOX_TABULAR_NO_LIBPOSTAL=1)
                skip = ("SKIP-ENV", "postal setting, this build has no postal module")
            if not skip and mentions_any(block_text, v2_names - self_created_names(block_text)):
                skip = ("SKIP-VERSION", "reads a table that only a DuckDB 2.0+ block creates")
            row = [None, rel_path, str(start_line + 1), first_line[:100], ""]
            rows.append(row)
            if skip:
                row[0], row[4] = skip
            else:
                full_sql = fixtures
                for setup_sql in select_required_setup(block_text, setup_accum, fixture_names):
                    full_sql += "\n" + setup_sql
                directives = parse_directives(block_text)
                if directives:
                    full_sql += f"\n.headers off\n.print {OUTPUT_MARKER}"
                full_sql += "\n" + block_text
                jobs.append((row, full_sql, key in expected_errors, shown_error, directives))
            # a block that is meant to fail sets up later blocks with the statements
            # before the failing (last) one
            setup_text = block_text
            if key in expected_errors or shown_error is not None:
                setup_text = setup_part_of_error_block(block_text)
            skipped_for_version = bool(skip) and skip[0] == "SKIP-VERSION"
            if skipped_for_version:
                setup_text, v2_names = split_v2_setup(setup_text, v2_names)
                v2_names -= fixture_names
            if SETUP_RE.search(setup_text) and not is_placeholder and (not skip or skipped_for_version):
                names = setup_created_names(setup_text)
                if names:
                    setup_accum.append((names, setup_text))
                    if not skip:
                        v2_names -= self_created_names(setup_text)

    def run_job(job):
        row, full_sql, listed_error, shown_error, directives = job
        rc, stdout, stderr = run_block_safe(full_sql)
        row[0], row[4] = evaluate_result(rc, stdout, stderr, listed_error, shown_error, directives)

    workers = max(1, min(int(os.environ.get("CHECK_DOCS_JOBS", os.cpu_count() or 1)), 16))
    with ThreadPoolExecutor(max_workers=workers) as pool:
        list(pool.map(run_job, jobs))
    for row in rows:
        counts[row[0]] += 1

    if is_full_scan:
        for label, keys in (("expected_errors.txt", expected_errors), ("synopsis.txt", synopsis_keys),
                            ("requires.txt", set(requires))):
            for key in sorted(keys):
                if key not in all_block_keys:
                    rows.append(("STALE", key.split("\t", 1)[0], "", "", f"stale {label} entry: {key}"))
                    counts["STALE"] += 1
        for name in sorted(allowed_names):
            if name in registered_names:
                detail = f"{name} is a registered function now, drop it from the list"
            elif name not in all_mentioned_names:
                detail = f"{name} is no longer mentioned anywhere"
            else:
                continue
            rows.append(("STALE", "scripts/doc_snippets/allowed_names.txt", "", "", detail))
            counts["STALE"] += 1

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        for row in rows:
            f.write("\t".join(row) + "\n")

    for row in rows:
        if row[0] in ("FAIL", "STALE"):
            print("\t".join(row))
    print("check_doc_snippets: " + ", ".join(f"{counts[s]} {s}" for s in STATUSES) + f" (details: {out_path})")
    return 1 if (counts["FAIL"] or counts["STALE"]) else 0


if __name__ == "__main__":
    sys.exit(main())
