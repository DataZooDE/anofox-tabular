PROJ_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

# VCPKG setup: Set the VCPKG_TOOLCHAIN_PATH variable that the included makefile expects.
ifeq ($(VCPKG_ROOT),)
	export VCPKG_TOOLCHAIN_PATH ?= $(PROJ_DIR)/vcpkg_installed/$(VCPKG_TARGET_TRIPLET)/share/vcpkg/scripts/buildsystems/vcpkg.cmake
else
	export VCPKG_TOOLCHAIN_PATH ?= $(VCPKG_ROOT)/scripts/buildsystems/vcpkg.cmake
endif

# Configuration of extension
EXT_NAME=anofox_tabular
EXT_CONFIG=${PROJ_DIR}extension_config.cmake

# DuckDB 2.0 takes its version from scripts/ci/release_version.txt instead of
# git, so a local build of the v2.0.1 tag is stamped as a dev version
# (v2.0.1-devNNNNN) that released DuckDB clients, e.g. the Python package,
# refuse to load. When ./duckdb sits exactly on a release tag, stamp that tag.
# An explicit OVERRIDE_GIT_DESCRIBE (CI) wins.
OVERRIDE_GIT_DESCRIBE ?= $(shell git -C $(PROJ_DIR)duckdb describe --tags --exact-match 2>/dev/null)

# Include the Makefile from extension-ci-tools
include extension-ci-tools/makefiles/duckdb_extension.Makefile

# Force unified "build" directory regardless of generator (ninja or make)
# This simplifies .gitignore and documentation by avoiding build-ninja vs build split
BUILD_ROOT:=build

# Patches applied to the DuckDB submodule before building (see duckdb_patches/).
# Currently EMPTY: the previous fmt stdext::checked_array_iterator removal
# (upstream duckdb/duckdb@0c19d698ca) is included upstream since v1.5.4, so
# no patch is needed. The mechanism is kept for future submodule patches.
# Idempotent: already-applied patches are detected and skipped; an empty
# duckdb_patches/ directory is a no-op (the unexpanded glob is skipped).
.PHONY: apply_duckdb_patches
apply_duckdb_patches:
	@for p in $(PROJ_DIR)duckdb_patches/*.patch; do \
		[ -e "$$p" ] || continue; \
		if git -C duckdb apply --reverse --check "$$p" 2>/dev/null; then \
			echo "DuckDB patch already applied: $$p"; \
		elif git -C duckdb apply --check "$$p" 2>/dev/null; then \
			git -C duckdb apply "$$p" && echo "Applied DuckDB patch: $$p"; \
		else \
			echo "ERROR: DuckDB patch does not apply: $$p" && exit 1; \
		fi; \
	done

release: apply_duckdb_patches
debug: apply_duckdb_patches
reldebug: apply_duckdb_patches

# Override configure_ci to build libpostal from source with -fPIC
# System packages (Alpine libpostal-dev) lack -fPIC, which is required
# for linking into shared libraries (DuckDB extensions)
#
# extension-ci-tools runs configure_ci, release and test_release on Linux in three
# containers that share only the workspace: /usr/local is gone after each one. Keep the
# library in build/.ci-deps (gitignored), where CMakeLists.txt finds it in the release
# container instead of compiling libpostal a second time.
CI_LIBPOSTAL_DIR := $(PROJ_DIR)build/.ci-deps/libpostal

configure_ci: apply_duckdb_patches
	bash $(PROJ_DIR)/scripts/install-deps-ci.sh
	@if [ "$${LINUX_CI_IN_DOCKER:-}" = "1" ] && [ -f /usr/local/lib/libpostal.a ] && [ -d /usr/local/include/libpostal ]; then \
		rm -rf "$(CI_LIBPOSTAL_DIR)" && \
		mkdir -p "$(CI_LIBPOSTAL_DIR)/lib" "$(CI_LIBPOSTAL_DIR)/include" && \
		cp /usr/local/lib/libpostal.a "$(CI_LIBPOSTAL_DIR)/lib/" && \
		cp -R /usr/local/include/libpostal "$(CI_LIBPOSTAL_DIR)/include/" && \
		echo "Kept libpostal for the release container in $(CI_LIBPOSTAL_DIR)"; \
	fi

# The postal module is only compiled when libpostal is available (see CMakeLists.txt). On
# macOS/Windows it is absent, so postal functions and the anofox_tab_postal_data_path
# setting are not registered. The postal sqllogictests guard on the POSTAL_AVAILABLE env
# var, set here per build configuration ($(1) = release, debug, reldebug):
#   1. the marker CMake writes into the build directory when it linked libpostal - the only
#      evidence left in the CI test container, whose /usr/local is empty;
#   2. for a build directory without the marker, the system locations CMake searches.
# Evaluated when a recipe runs (`=`, and $(shell) instead of make's cached $(wildcard)),
# so a build made earlier in the same make invocation counts.
POSTAL_AVAILABLE_FOR = $(shell \
	if [ -f "build/$(1)/anofox_postal_enabled.marker" ]; then echo 1; \
	elif [ -f "build/$(1)/CMakeCache.txt" ] || [ "$${ANOFOX_TABULAR_NO_LIBPOSTAL:-}" = "1" ]; then :; \
	elif [ -f /usr/local/lib/libpostal.a ] || [ -f /usr/lib/libpostal.a ] || pkg-config --exists libpostal 2>/dev/null; then echo 1; \
	fi)
POSTAL_TEST_ENV_FOR = $(if $(call POSTAL_AVAILABLE_FOR,$(1)),POSTAL_AVAILABLE=1,)
POSTAL_AVAILABLE = $(call POSTAL_AVAILABLE_FOR,release)
POSTAL_TEST_ENV = $(call POSTAL_TEST_ENV_FOR,release)

# Only the C++ tests; CPP_TEST_CONFIG=debug or reldebug selects another build. The former
# standalone binary anofox_tabular_cpp_tests was merged into unittest, so the full suites
# below (unittest "test/*") cover them on every platform, Windows included.
CPP_TEST_CONFIG ?= release
.PHONY: test_cpp
test_cpp:
	DATAZOO_DISABLE_TELEMETRY=1 ./build/$(CPP_TEST_CONFIG)/test/unittest "test/cpp/*"

# Override test targets to disable telemetry during test runs
# This prevents local tests and CI/CD from polluting PostHog telemetry data
# Tests that need a process in which libpostal was not initialised yet run on their own.
POSTAL_FRESH_TESTS := test/sql/anofox_postal_data_path.test test/sql/anofox_postal_auto_download.test

# unittest exits with 0 when it skips tests, so test_release_internal also reads its output
# (kept in build/release/unittest.log and unittest_postal_fresh.log) and fails on:
#   - "require anofox_tabular" among the skip reasons: the extension did not load (e.g. a
#     version mismatch), so every SQL test was skipped;
#   - no Catch2 summary, or fewer than MIN_RELEASE_TEST_CASES test cases that ran (a full run
#     has several hundred): test sources or the "test/*" filter got lost. In "All tests passed
#     (64 skipped tests, 25421 assertions in 324 test cases)", Catch2 already subtracts skipped
#     tests (passed - skipped), so 324 is the executed count directly; in the table summary
#     "test cases: TOTAL | PASSED passed | ...", PASSED is the executed count;
#   - "require-env POSTAL_AVAILABLE" in a build with libpostal (CMake wrote the marker): the
#     postal tests were skipped although this build ships the module.
MIN_RELEASE_TEST_CASES := 200

test_release_internal:
	@bash -euo pipefail -c '\
		log=build/release/unittest.log; \
		fresh_log=build/release/unittest_postal_fresh.log; \
		fail() { echo "ERROR: $$*" >&2; exit 1; }; \
		run_unittest() { \
			echo "$(call POSTAL_TEST_ENV_FOR,release) ./build/release/test/unittest \"$$1\""; \
			./build/release/test/unittest "$$1" 2>&1; \
		}; \
		check_skips() { \
			if grep -q "require anofox_tabular" "$$1"; then \
				fail "$$1: the extension did not load into unittest, its tests were skipped"; \
			fi; \
			if [ -f build/release/anofox_postal_enabled.marker ] && grep -q "require-env POSTAL_AVAILABLE" "$$1"; then \
				fail "$$1: this build has libpostal, but its postal tests were skipped"; \
			fi; \
		}; \
		export DATAZOO_DISABLE_TELEMETRY=1 $(call POSTAL_TEST_ENV_FOR,release); \
		run_unittest "test/*" | tee "$$log"; \
		check_skips "$$log"; \
		executed="$$(tr "\r" "\n" < "$$log" | sed -nE \
			-e "s/.*All tests passed \(.* in ([0-9]+) test cases?\).*/\1/p" \
			-e "s/.*test cases: *[0-9]+ *\| *([0-9]+) passed.*/\1/p" | tail -n 1)"; \
		if [ -z "$$executed" ]; then fail "$$log has no Catch2 summary"; fi; \
		if [ "$$executed" -lt $(MIN_RELEASE_TEST_CASES) ]; then \
			fail "unittest executed $$executed test cases, expected at least $(MIN_RELEASE_TEST_CASES)"; \
		fi; \
		export ANOFOX_TEST_POSTAL_FRESH_PROCESS=1; \
		for t in $(POSTAL_FRESH_TESTS); do run_unittest "$$t"; done | tee "$$fresh_log"; \
		check_skips "$$fresh_log"'

test_debug_internal:
	DATAZOO_DISABLE_TELEMETRY=1 $(call POSTAL_TEST_ENV_FOR,debug) ./build/debug/test/unittest "test/*"

test_reldebug_internal:
	DATAZOO_DISABLE_TELEMETRY=1 $(call POSTAL_TEST_ENV_FOR,reldebug) ./build/reldebug/test/unittest "test/*"

# extension-ci-tools v1.5-variegata runs test_release through test_release_internal,
# v2.0-cyanoptera has its own recipe (run_tests.py over test/*) that skips the targets
# above: no telemetry opt-out, no POSTAL_AVAILABLE, no fresh-process postal tests. Route
# both lines through the targets above; SKIP_TESTS (set by CI outside Docker) still wins.
ifeq ($(SKIP_TESTS),1)
test_release test_debug test_reldebug:
	@echo "Tests are skipped in this run..."
else
test_release: test_release_internal
	@:
test_debug: test_debug_internal
	@:
test_reldebug: test_reldebug_internal
	@:
endif

# NER tests use a fresh process for each immutable model. OPENVINO_AVAILABLE
# stays unset: the old OpenVINO device-retry test is retained but skipped.
# ANOFOX_TEST_NER_MODEL_BASE_URL may point at an offline file:// model mirror.
NER_MODEL_TESTS := test/sql/anofox_ner_model_distilbert_en.test test/sql/anofox_ner_model_distilbert_multi.test
NER_TESTS := $(filter-out $(NER_MODEL_TESTS) test/sql/anofox_text_download.test test/sql/anofox_text_implicit_offline.test,$(shell command grep -l 'require-env NER_AVAILABLE' test/sql/*.test))
NER_CHECK_GGML := $(PROJ_DIR)scripts/duckdb-dev.sh -noheader -list -c "SELECT backend = 'ggml' AND onnx_available FROM anofox_ner_status()" 2>/dev/null | tr -d '\r' | grep -qx true \
        || { echo "the extension was built without ggml NER"; exit 1; }
test_ner: release
	@$(NER_CHECK_GGML)
	@for t in $(NER_TESTS); do \
		env -u OPENVINO_AVAILABLE DATAZOO_DISABLE_TELEMETRY=1 NER_AVAILABLE=1 ANOFOX_TEST_NER_FRESH_PROCESS=1 uv run --no-project python scripts/run_ner_sql_test.py "$$t" || exit 1; \
	done
	env -u OPENVINO_AVAILABLE DATAZOO_DISABLE_TELEMETRY=1 NER_AVAILABLE=1 uv run --no-project python scripts/run_ner_sql_test.py --offline test/sql/anofox_text_download.test
	env -u OPENVINO_AVAILABLE DATAZOO_DISABLE_TELEMETRY=1 NER_AVAILABLE=1 uv run --no-project python scripts/run_ner_sql_test.py --offline test/sql/anofox_text_implicit_offline.test

test_ner_models: release
	@$(NER_CHECK_GGML)
	@for t in $(NER_MODEL_TESTS); do \
		env -u OPENVINO_AVAILABLE DATAZOO_DISABLE_TELEMETRY=1 NER_AVAILABLE=1 ANOFOX_TEST_NER_MODELS=1 uv run --no-project python scripts/run_ner_sql_test.py "$$t" || exit 1; \
	done
	@for m in distilbert-en distilbert-multi bert-multi; do \
		env -u OPENVINO_AVAILABLE DATAZOO_DISABLE_TELEMETRY=1 NER_AVAILABLE=1 ANOFOX_TEST_NER_MODEL=$$m uv run --no-project python scripts/run_ner_sql_test.py test/sql/anofox_ner_ggml_parity.test || exit 1; \
	done

.PHONY: test_ner test_ner_models

# Text model tests (embeddings, catalogue mapping, typed matching) require cached
# Granite and E5 weights under ~/.duckdb/extensions/anofox/text/.
# The four address-parsing match tests require libpostal data, so they run only
# when POSTAL_AVAILABLE is set (macOS, Windows, and ANOFOX_TABULAR_NO_LIBPOSTAL=1 skip them).
# E2E workflows (test/sql/text_e2e_*.test) additionally require local anofox_decide
# with laya-multilingual for semantic profiling.
TEXT_POSTAL_MATCH_TESTS := \
	test/sql/anofox_text_match_address_v2.test \
	test/sql/anofox_text_match_models.test \
	test/sql/anofox_text_match_parity_regression.test \
	test/sql/anofox_text_match_phase_x.test
# The records golden hashes raw IEEE-754 JSON doubles pinned to a single local
# CPU/build and calls libpostal in Case 2; run it as a local release gate
# (docs/dev/testing.md) rather than in cross-CPU CI.
TEXT_LOCAL_GOLDEN_TESTS := test/sql/anofox_text_match_records_golden.test
TEXT_ALL_MODEL_TESTS := $(filter-out $(TEXT_LOCAL_GOLDEN_TESTS),$(shell command grep -l 'require-env ANOFOX_TEXT_EMBED_MODELS_READY' test/sql/*.test))
# Recursive (=): POSTAL_AVAILABLE is only known once the `release` prerequisite is built.
TEXT_MODEL_TESTS = $(if $(and $(POSTAL_AVAILABLE),$(if $(filter 1,$(ANOFOX_TABULAR_NO_LIBPOSTAL)),,1)),$(TEXT_ALL_MODEL_TESTS),$(filter-out $(TEXT_POSTAL_MATCH_TESTS),$(TEXT_ALL_MODEL_TESTS)))
TEXT_E2E_TESTS := $(wildcard test/sql/text_e2e_*.test)
TEXT_CHECK_MODELS := $(PROJ_DIR)scripts/duckdb-dev.sh -noheader -list -c "SELECT count(*) = 2 FROM text_model_status() WHERE task = 'embed' AND model IN ('granite-embedding-278m-multilingual', 'multilingual-e5-small') AND status = 'ready'" 2>/dev/null | tr -d '\r' | grep -qx true \
        || { echo "embedding models not ready; provision granite-embedding-278m-multilingual and multilingual-e5-small"; exit 1; }

test_text: release
	@$(TEXT_CHECK_MODELS)
	@for t in $(TEXT_MODEL_TESTS); do \
		$(POSTAL_TEST_ENV) DATAZOO_DISABLE_TELEMETRY=1 uv run --no-project python scripts/run_text_sql_test.py --build release "$$t" || exit 1; \
	done

test_text_debug: debug
	@ANOFOX_BUILD=debug $(TEXT_CHECK_MODELS)
	@for t in $(TEXT_MODEL_TESTS); do \
		$(POSTAL_TEST_ENV) DATAZOO_DISABLE_TELEMETRY=1 uv run --no-project python scripts/run_text_sql_test.py --build debug "$$t" || exit 1; \
	done

test_text_e2e: release
	@$(TEXT_CHECK_MODELS)
	@test -n "$(TEXT_E2E_TESTS)" || { echo "no test/sql/text_e2e_*.test files found"; exit 1; }
	@for t in $(TEXT_E2E_TESTS); do \
		$(POSTAL_TEST_ENV) DATAZOO_DISABLE_TELEMETRY=1 uv run --no-project python scripts/run_text_sql_test.py --build release --e2e "$$t" || exit 1; \
	done

.PHONY: test_text test_text_debug test_text_e2e

# Docs and Claude Code skills: every ```sql fence of README.md, docs/ and
# plugins/anofox-tabular/skills/ runs against the release build, and every
# function name they mention must be registered (scripts/check_doc_snippets.py).
# Needs `make release` first. Offline: postal, NER and email dns/smtp blocks are
# skipped unless POSTAL_AVAILABLE / ANOFOX_NER_AVAILABLE / ANOFOX_DOCS_NETWORK is
# set. check-plugin needs no build (manifests, skill frontmatter, versions).
check-docs:
	python3 scripts/check_doc_snippets.py --self-test
	python3 scripts/check_doc_snippets.py

check-plugin:
	python3 scripts/check_plugin.py

.PHONY: check-docs check-plugin

# Runnable examples suite: runs Tier 1 offline SQL examples (examples/01..08.sql)
# with telemetry disabled and an isolated temporary HOME. For Tier 2 local models,
# Tier 3 cross-extension compute, or dashboard rendering, invoke
# scripts/run_examples.sh directly with --with-models, --all, or --render.
check-examples:
	DATAZOO_DISABLE_TELEMETRY=1 scripts/run_examples.sh

.PHONY: check-examples

# Claude Code plugin eval suite (plugins/anofox-tabular/evals/): does Claude load the
# right skill, and does the SQL it writes run against the eval fixture? Needs the
# `claude` CLI with credentials and `make release`; costs tokens (about 2 USD per
# full run). Options: PLUGIN_EVAL_ARGS="--case 'boundary-*' --runs 3".
eval-plugin:
	python3 scripts/run_plugin_evals.py $(PLUGIN_EVAL_ARGS)

.PHONY: eval-plugin
