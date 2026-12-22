#!/usr/bin/env python3
"""Check that every C++ test linked into DuckDB's unittest is selected by "test/*".

`make test` and the CI jobs run `unittest "test/*"`. Catch2 matches that filter
against the test NAME, so a TEST_CASE whose name does not start with `test/` is
compiled and linked, but never runs, and nothing reports it.

The script reads the sources of `anofox_tabular_unittest_tests` from
CMakeLists.txt and requires the prefix on every TEST_CASE in them. Hidden tests
(a `[.]`, `[.tag]` or `[hide]` tag) are opt-in by tag and may have any name.

Usage:
    python3 scripts/check_cpp_test_names.py
    python3 scripts/check_cpp_test_names.py --self-test

Needs no build and no submodules. Exit codes: 0 clean, 1 on any problem.
"""
from __future__ import annotations

import re
import sys
import tempfile
from pathlib import Path
from typing import NamedTuple

REPO_ROOT = Path(__file__).resolve().parents[1]
TARGET = "anofox_tabular_unittest_tests"
REQUIRED_PREFIX = "test/"

# Comments, literals and the macro name, in the order they must be tried: a
# TEST_CASE inside a comment or a string is consumed with it and never reported.
CPP_TOKEN_RE = re.compile(
    r"""
      (?P<comment>//(?:\\\n|[^\n])*|/\*.*?\*/)
    | (?:u8|[uUL])?R"(?P<delim>[^()\\\s]{0,16})\((?P<raw>.*?)\)(?P=delim)"
    | (?:u8|[uUL])?"(?P<string>(?:\\.|[^"\\\n])*)"
    | (?P<char>(?<![0-9A-Za-z_])(?:u8|[uUL])?'(?:\\.|[^'\\\n])+')
    | (?P<macro>\bTEST_CASE\b)
    | (?P<punct>[(),])
    | (?P<space>\s+)
    | (?P<other>[A-Za-z_0-9]+|.)
    """,
    re.VERBOSE | re.DOTALL,
)
HIDDEN_TAG_RE = re.compile(r"\[(?:\.[^\]]*|!?hide)\]", re.IGNORECASE)
CMAKE_COMMENT_RE = re.compile(r"#\[(=*)\[.*?\]\1\]|#[^\n]*", re.DOTALL)


class TestCase(NamedTuple):
    line: int
    name: str | None  # None: the first argument is not a string literal
    tags: str


def unittest_sources(cmake_text: str) -> list[str]:
    """The .cpp files listed in add_library(anofox_tabular_unittest_tests OBJECT ...)."""
    text = CMAKE_COMMENT_RE.sub("", cmake_text)
    sources = []
    for match in re.finditer(rf"\badd_library\s*\(\s*{TARGET}\s+OBJECT\b([^)]*)\)", text, re.IGNORECASE):
        for word in match.group(1).split():
            path = word.strip('"').removeprefix("${CMAKE_CURRENT_SOURCE_DIR}/")
            if path.endswith(".cpp"):
                sources.append(path)
    return sources


def parse_test_cases(cpp_text: str) -> list[TestCase]:
    """Every TEST_CASE(name, tags) outside comments and strings."""
    tokens = [m for m in CPP_TOKEN_RE.finditer(cpp_text) if not (m["comment"] or m["space"])]
    cases = []
    for i, token in enumerate(tokens):
        if not token["macro"] or i + 1 >= len(tokens) or tokens[i + 1]["punct"] != "(":
            continue
        # Per argument: the concatenated string literals, None once anything else appears
        arguments: list[str | None] = [""]
        has_literal = [False]
        depth = 1
        for part in tokens[i + 2:]:
            if part["punct"] == ")":
                depth -= 1
                if depth == 0:
                    break
            elif part["punct"] == "," and depth == 1:
                arguments.append("")
                has_literal.append(False)
                continue
            elif part["punct"] == "(":
                depth += 1
            literal = part["string"] if part["string"] is not None else part["raw"]
            if literal is None:
                arguments[-1] = None
            elif arguments[-1] is not None:
                arguments[-1] += literal
                has_literal[-1] = True
        values = [value if literal else None for value, literal in zip(arguments, has_literal)]
        line = cpp_text.count("\n", 0, token.start()) + 1
        tags = values[1] if len(values) > 1 and values[1] is not None else ""
        cases.append(TestCase(line, values[0], tags))
    return cases


def check_source(label: str, cpp_text: str) -> tuple[int, list[str]]:
    """(number of test cases, problems) of one file."""
    problems = []
    cases = parse_test_cases(cpp_text)
    for case in cases:
        if HIDDEN_TAG_RE.search(case.tags):
            continue
        if case.name is None:
            problems.append(f'{label}:{case.line}: TEST_CASE needs a string literal name starting with "{REQUIRED_PREFIX}"')
        elif not case.name.startswith(REQUIRED_PREFIX):
            problems.append(
                f'{label}:{case.line}: TEST_CASE("{case.name}") lacks \'{REQUIRED_PREFIX}\' prefix: '
                f'unittest "test/*" never runs it (use "test/cpp/...", or tag it [.] if it is opt-in)'
            )
    if not cases:
        problems.append(f"{label}: no TEST_CASE found")
    return len(cases), problems


def check_repo(root: Path) -> tuple[int, int, list[str]]:
    """(files, test cases, problems) of the repository at *root*."""
    sources = unittest_sources((root / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not sources:
        return 0, 0, [f"CMakeLists.txt: no .cpp files found in add_library({TARGET} OBJECT ...)"]
    total, problems = 0, []
    for source in sources:
        path = root / source
        if not path.is_file():
            problems.append(f"CMakeLists.txt: {TARGET} lists {source}, which does not exist")
            continue
        count, found = check_source(source, path.read_text(encoding="utf-8"))
        total += count
        problems += found
    return len(sources), total, problems


def self_test() -> int:
    def problems_of(text: str) -> list[str]:
        return check_source("t.cpp", text)[1]

    # accepted names
    assert problems_of('TEST_CASE("test/cpp/a", "[anofox]") {\n}\n') == []
    assert problems_of('TEST_CASE("test/cpp/no_tags") {}') == []
    assert problems_of('TEST_CASE("test/" "cpp/a", "[x]") {}') == []
    assert problems_of('TEST_CASE(R"(test/cpp/raw)", "[x]") {}') == []
    # hidden tests may have any name
    for tags in ("[.]", "[.][ner]", "[ner][.]", "[hide]", "[.integration]", "[!hide]"):
        assert problems_of(f'TEST_CASE("Opt-in test", "{tags}") {{}}') == [], tags
    # a missing prefix fails and names the line
    (problem,) = problems_of('\n\nTEST_CASE("LRUCache basics", "[ner][lru]") {}')
    assert problem.startswith("""t.cpp:3: TEST_CASE("LRUCache basics") lacks 'test/' prefix"""), problem
    assert len(problems_of('TEST_CASE("cpp/test/a", "[x]") {}')) == 1
    # a dot that is not at the start of a tag does not hide a test
    assert len(problems_of('TEST_CASE("v1", "[v1.5]") {}')) == 1
    # multi-line invocations, with comments between the arguments
    multi = 'TEST_CASE(\n    "{}", // name, (first)\n    /* tags */ "[x]"\n    "[y]") {{}}\n'
    assert problems_of(multi.format("test/cpp/multi")) == []
    (problem,) = problems_of(multi.format("Multi line"))
    assert problem.startswith("""t.cpp:1: TEST_CASE("Multi line") lacks 'test/' prefix"""), problem
    assert parse_test_cases(multi.format("test/cpp/multi")) == [TestCase(1, "test/cpp/multi", "[x][y]")]
    # comments and strings are not code
    commented = (
        '// TEST_CASE("Old one", "[x]")\n'
        '/* TEST_CASE("Old two", "[x]")\n */\n'
        'const char *s = "TEST_CASE(\\"Old three\\")"; char q = \'"\'; int n = 1\'000;\n'
        'TEST_CASE("test/cpp/live", "[x]") {}\n'
    )
    assert parse_test_cases(commented) == [TestCase(5, "test/cpp/live", "[x]")]
    # a name the script cannot read, and a file without tests, are problems
    assert "string literal" in problems_of('TEST_CASE(NAME, "[x]") {}')[0]
    assert "string literal" in problems_of('TEST_CASE(PREFIX "a", "[x]") {}')[0]
    assert "string literal" in problems_of("TEST_CASE() {}")[0]
    assert problems_of("int main() {}") == ["t.cpp: no TEST_CASE found"]

    cmake = (
        "# add_library(anofox_tabular_unittest_tests OBJECT test/cpp/commented.cpp)\n"
        "add_library(other OBJECT test/cpp/other.cpp)\n"
        "    add_library(anofox_tabular_unittest_tests OBJECT\n"
        "        test/cpp/a.cpp  # why (this) one\n"
        "        # test/cpp/off.cpp\n"
        '        "${CMAKE_CURRENT_SOURCE_DIR}/test/cpp/b.cpp"\n'
        "    )\n"
        "target_link_libraries(anofox_tabular_unittest_tests PRIVATE duckdb_static)\n"
    )
    assert unittest_sources(cmake) == ["test/cpp/a.cpp", "test/cpp/b.cpp"]
    assert unittest_sources("add_library(other OBJECT a.cpp)") == []

    with tempfile.TemporaryDirectory(prefix="cpp_test_names_") as tmp:
        root = Path(tmp)
        (root / "test/cpp").mkdir(parents=True)
        (root / "CMakeLists.txt").write_text(cmake, encoding="utf-8")
        (root / "test/cpp/a.cpp").write_text('TEST_CASE("test/cpp/a", "[x]") {}\n', encoding="utf-8")
        files, count, problems = check_repo(root)
        assert (files, count, len(problems)) == (2, 1, 1) and "does not exist" in problems[0], problems
        (root / "test/cpp/b.cpp").write_text('TEST_CASE("test/cpp/b", "[x]") {}\n', encoding="utf-8")
        assert check_repo(root) == (2, 2, [])
        (root / "CMakeLists.txt").write_text("project(x)\n", encoding="utf-8")
        assert "no .cpp files" in check_repo(root)[2][0]

    print("check_cpp_test_names: self-test passed")
    return 0


def main() -> int:
    args = sys.argv[1:]
    if args == ["--self-test"]:
        return self_test()
    if args:
        print(f"Usage: {sys.argv[0]} [--self-test]", file=sys.stderr)
        return 1
    files, count, problems = check_repo(REPO_ROOT)
    for problem in problems:
        print(f"ERROR: {problem}", file=sys.stderr)
    print(f"check_cpp_test_names: {count} test cases in {files} files, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
