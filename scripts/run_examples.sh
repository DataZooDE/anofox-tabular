#!/usr/bin/env bash
# Run and validate the anofox-tabular examples suite.
#
# Usage:
#   scripts/run_examples.sh [OPTIONS] [FILE ...]
#
# Modes:
#   (default)       Run Tier 1 offline core SQL examples (examples/01..08.sql)
#                   with DATAZOO_DISABLE_TELEMETRY=1 and an empty temporary HOME
#                   so zero models are downloaded. On DuckDB 1.5.x, skips 2.0-only
#                   scripts (01..07) and runs 08_portable_duckdb_1_5_surface.sql.
#   --with-models   Also run Tier 2 local CPU ggml model examples (09..10.sql)
#                   using the real HOME so cached models are available.
#   --all           Run Tier 1 + Tier 2 + Tier 3 enterprise cross-extension
#                   compute scripts (examples/11_*/compute.sql .. 16_*/compute.sql).
#   --render        Check and render Tier 3 dashboards via DASHBOARD_BIN
#                   (`dashboard --check --strict`, `dashboard --svg`, `dashboard ... preview.html`),
#                   plus `decide_plot.sql` in 11, 14, 16 when DECIDE_DUCKDB is set.
#                   Can be run standalone or combined with --all.
#   -v, --verbose   Stream SQL/dashboard output instead of showing logs only on failure.
#   -h, --help      Print this help message.
#
# Environment variables:
#   DUCKDB                  DuckDB CLI binary (default: build/${ANOFOX_BUILD:-release}/duckdb, then PATH)
#   ANOFOX_BUILD            Build directory under build/ (default: release)
#   ANOFOX_EXT_PATH         Path to anofox_tabular.duckdb_extension (auto-detected if unset)
#   ANOFOX_DECIDE_EXT_PATH  Optional path to anofox_decide.duckdb_extension (Tier 3)
#   ANOFOX_VIZ_EXT_PATH     Optional path to anofox_visualization.duckdb_extension (Tier 3)
#   DASHBOARD_BIN           Path to anofox-visualization `dashboard` CLI (--render)
#   DECIDE_DUCKDB           Optional DuckDB shell with DECIDE PLOT support (--render)
#   EXAMPLES_DIR            Override examples directory (default: <repo>/examples)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EXAMPLES_DIR="${EXAMPLES_DIR:-$ROOT/examples}"
BUILD="${ANOFOX_BUILD:-release}"
REAL_HOME="${HOME:-}"

RUN_TIER1=0
RUN_TIER2=0
RUN_TIER3=0
RUN_RENDER=0
VERBOSE=0
CUSTOM_FILES=()

usage() {
	sed -n '2,/^[^#]/p' "${BASH_SOURCE[0]}" | sed '$d; s/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
	case "$1" in
		--with-models)
			RUN_TIER1=1
			RUN_TIER2=1
			shift
			;;
		--all)
			RUN_TIER1=1
			RUN_TIER2=1
			RUN_TIER3=1
			shift
			;;
		--render)
			RUN_RENDER=1
			shift
			;;
		-v|--verbose)
			VERBOSE=1
			shift
			;;
		-h|--help)
			usage
			exit 0
			;;
		--)
			shift
			CUSTOM_FILES+=("$@")
			break
			;;
		-*)
			echo "ERROR: unknown option: $1" >&2
			usage >&2
			exit 2
			;;
		*)
			CUSTOM_FILES+=("$1")
			shift
			;;
	esac
done

# Default mode: Tier 1 offline core SQL examples when no explicit mode or file was passed.
if [[ $RUN_TIER1 -eq 0 && $RUN_TIER2 -eq 0 && $RUN_TIER3 -eq 0 && $RUN_RENDER -eq 0 && ${#CUSTOM_FILES[@]} -eq 0 ]]; then
	RUN_TIER1=1
fi

export DATAZOO_DISABLE_TELEMETRY=1
export DATAZOO_NO_BANNER=1

to_sql_path() {
	local p="$1"
	if command -v cygpath >/dev/null 2>&1; then
		p="$(cygpath -m "$p")"
	fi
	printf "%s" "${p//\'/\'\'}"
}

# Resolve DuckDB CLI
resolve_duckdb() {
	if [[ -n "${DUCKDB:-}" ]]; then
		if [[ ! -x "$DUCKDB" ]]; then
			echo "ERROR: DUCKDB is not executable: $DUCKDB" >&2
			exit 2
		fi
		printf "%s" "$DUCKDB"
		return
	fi
	if [[ -x "$ROOT/build/$BUILD/duckdb" ]]; then
		printf "%s" "$ROOT/build/$BUILD/duckdb"
		return
	fi
	if command -v duckdb >/dev/null 2>&1; then
		command -v duckdb
		return
	fi
	echo "ERROR: duckdb shell not found (set DUCKDB, build via 'GEN=ninja make release', or install duckdb on PATH)" >&2
	exit 2
}

# Resolve anofox_tabular extension binary
resolve_extension() {
	local duckdb_ver="$1"
	if [[ -n "${ANOFOX_EXT_PATH:-}" ]]; then
		if [[ ! -f "$ANOFOX_EXT_PATH" ]]; then
			echo "ERROR: ANOFOX_EXT_PATH not found: $ANOFOX_EXT_PATH" >&2
			exit 2
		fi
		printf "%s" "$ANOFOX_EXT_PATH"
		return
	fi
	local local_ext="$ROOT/build/$BUILD/extension/anofox_tabular/anofox_tabular.duckdb_extension"
	if [[ -f "$local_ext" ]]; then
		printf "%s" "$local_ext"
		return
	fi
	# Fall back to an already-installed community binary under REAL_HOME so Tier 1
	# can still preload it while running with an isolated empty temporary HOME.
	if [[ -n "$REAL_HOME" && -n "$duckdb_ver" ]]; then
		local candidate
		for candidate in "$REAL_HOME/.duckdb/extensions/${duckdb_ver}"/*/anofox_tabular.duckdb_extension; do
			if [[ -f "$candidate" ]]; then
				printf "%s" "$candidate"
				return
			fi
		done
	fi
	printf ""
}

resolve_dashboard_bin() {
	if [[ -n "${DASHBOARD_BIN:-}" ]]; then
		if [[ ! -x "$DASHBOARD_BIN" ]]; then
			echo "ERROR: DASHBOARD_BIN is not executable: $DASHBOARD_BIN" >&2
			exit 2
		fi
		printf "%s" "$DASHBOARD_BIN"
		return
	fi
	if command -v dashboard >/dev/null 2>&1; then
		command -v dashboard
		return
	fi
	echo "ERROR: dashboard CLI not found (set DASHBOARD_BIN=/path/to/dashboard or put dashboard on PATH)" >&2
	exit 2
}

DUCKDB_BIN=""
DUCKDB_VER_RAW=""
DUCKDB_VER_TAG=""
DUCKDB_MAJOR=0
EXT_PATH=""
DUCKDB_SHELL_ARGS=()

init_duckdb() {
	if [[ -n "$DUCKDB_BIN" ]]; then
		return
	fi
	DUCKDB_BIN="$(resolve_duckdb)"
	DUCKDB_VER_RAW="$("$DUCKDB_BIN" --version 2>/dev/null || true)"
	if [[ "$DUCKDB_VER_RAW" =~ (v[0-9]+\.[0-9]+\.[0-9]+) ]]; then
		DUCKDB_VER_TAG="${BASH_REMATCH[1]}"
	fi
	if [[ "$DUCKDB_VER_RAW" =~ v?([0-9]+)\. ]]; then
		DUCKDB_MAJOR="${BASH_REMATCH[1]}"
	fi
	EXT_PATH="$(resolve_extension "$DUCKDB_VER_TAG")"

	DUCKDB_SHELL_ARGS=(-unsigned -bail)
	if "$DUCKDB_BIN" -no-agent -c "SELECT 1" >/dev/null 2>&1; then
		DUCKDB_SHELL_ARGS+=(-no-agent)
	fi

	echo "run_examples: duckdb=${DUCKDB_BIN} (${DUCKDB_VER_RAW:-unknown}, major=${DUCKDB_MAJOR})"
	if [[ -n "$EXT_PATH" ]]; then
		echo "run_examples: extension=${EXT_PATH}"
	else
		echo "run_examples: extension=installed (LOAD anofox_tabular)"
	fi
}

PASSED=0
SKIPPED=0
FAILED=0
RUN_TMP_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/anofox_examples.XXXXXX")"

cleanup() {
	if [[ -n "${RUN_TMP_ROOT:-}" && -d "$RUN_TMP_ROOT" ]]; then
		rm -rf "$RUN_TMP_ROOT"
	fi
}
trap cleanup EXIT

make_tmp_dir() {
	mktemp -d "$RUN_TMP_ROOT/run.XXXXXX"
}

# Filter out LOAD statements for extensions we already preloaded by absolute path.
filter_sql_stream() {
	local sql_file="$1"
	local strip_tabular="$2"
	local strip_decide="$3"
	local strip_viz="$4"
	local sed_args=()

	if [[ "$strip_tabular" == "1" ]]; then
		sed_args+=(-e "/^[[:space:]]*[Ll][Oo][Aa][Dd][[:space:]]+['\"]?anofox_tabular['\"]?[[:space:]]*;[[:space:]]*(--.*)?$/d")
	fi
	if [[ "$strip_decide" == "1" ]]; then
		sed_args+=(-e "/^[[:space:]]*[Ll][Oo][Aa][Dd][[:space:]]+['\"]?anofox_decide['\"]?[[:space:]]*;[[:space:]]*(--.*)?$/d")
	fi
	if [[ "$strip_viz" == "1" ]]; then
		sed_args+=(-e "/^[[:space:]]*[Ll][Oo][Aa][Dd][[:space:]]+['\"]?anofox_visualization['\"]?[[:space:]]*;[[:space:]]*(--.*)?$/d")
	fi

	if [[ ${#sed_args[@]} -gt 0 ]]; then
		sed -E "${sed_args[@]}" "$sql_file"
	else
		cat "$sql_file"
	fi
}

# Run a single SQL example script.
# Args: label sql_file mode (tier1|tier2|tier3) requires_v2 (1|0) workdir
run_sql_example() {
	local label="$1"
	local sql_file="$2"
	local mode="$3"
	local requires_v2="$4"
	local workdir="$5"

	if [[ ! -f "$sql_file" ]]; then
		echo "[FAIL] $label (missing file: $sql_file)"
		FAILED=$((FAILED + 1))
		return 0
	fi

	if [[ "$requires_v2" == "1" && "$DUCKDB_MAJOR" -lt 2 ]]; then
		echo "[SKIP] $label (requires DuckDB 2.0+, found ${DUCKDB_VER_RAW:-unknown})"
		SKIPPED=$((SKIPPED + 1))
		return 0
	fi

	local run_home="$REAL_HOME"
	local log_file
	log_file="$(make_tmp_dir)/run.log"
	local strip_tabular=0
	local strip_decide=0
	local strip_viz=0
	local prelude=""

	if [[ "$mode" == "tier1" ]]; then
		prelude+="SET autoinstall_known_extensions = false;"$'\n'
		if [[ -n "$EXT_PATH" ]]; then
			run_home="$(make_tmp_dir)"
			prelude+="LOAD '$(to_sql_path "$EXT_PATH")';"$'\n'
			strip_tabular=1
		fi
		prelude+="SET anofox_tab_trace_level = 'warn';"$'\n'
		prelude+="SET anofox_tab_text_auto_download = false;"$'\n'
	elif [[ "$mode" == "tier2" ]]; then
		if [[ -n "$EXT_PATH" ]]; then
			prelude+="LOAD '$(to_sql_path "$EXT_PATH")';"$'\n'
			strip_tabular=1
		fi
		prelude+="SET anofox_tab_trace_level = 'warn';"$'\n'
	else
		# Tier 3: cross-extension compute (tabular + decide + visualization)
		if [[ -n "$EXT_PATH" ]]; then
			prelude+="LOAD '$(to_sql_path "$EXT_PATH")';"$'\n'
			strip_tabular=1
		fi
		if [[ -n "${ANOFOX_DECIDE_EXT_PATH:-}" ]]; then
			if [[ ! -f "$ANOFOX_DECIDE_EXT_PATH" ]]; then
				echo "[FAIL] $label (ANOFOX_DECIDE_EXT_PATH not found: $ANOFOX_DECIDE_EXT_PATH)"
				FAILED=$((FAILED + 1))
				return 0
			fi
			prelude+="LOAD '$(to_sql_path "$ANOFOX_DECIDE_EXT_PATH")';"$'\n'
			strip_decide=1
		fi
		if [[ -n "${ANOFOX_VIZ_EXT_PATH:-}" ]]; then
			if [[ ! -f "$ANOFOX_VIZ_EXT_PATH" ]]; then
				echo "[FAIL] $label (ANOFOX_VIZ_EXT_PATH not found: $ANOFOX_VIZ_EXT_PATH)"
				FAILED=$((FAILED + 1))
				return 0
			fi
			prelude+="LOAD '$(to_sql_path "$ANOFOX_VIZ_EXT_PATH")';"$'\n'
			strip_viz=1
		fi
		prelude+="SET anofox_tab_trace_level = 'warn';"$'\n'
	fi

	local t0 t1 elapsed rc=0
	t0="$(date +%s)"
	if [[ "$VERBOSE" -eq 1 ]]; then
		echo ">>> Running $label (cwd=$workdir, mode=$mode)"
		(
			cd "$workdir"
			{
				printf "%s" "$prelude"
				filter_sql_stream "$sql_file" "$strip_tabular" "$strip_decide" "$strip_viz"
			} | HOME="$run_home" "$DUCKDB_BIN" "${DUCKDB_SHELL_ARGS[@]}" :memory:
		) || rc=$?
	else
		(
			cd "$workdir"
			{
				printf "%s" "$prelude"
				filter_sql_stream "$sql_file" "$strip_tabular" "$strip_decide" "$strip_viz"
			} | HOME="$run_home" "$DUCKDB_BIN" "${DUCKDB_SHELL_ARGS[@]}" :memory:
		) >"$log_file" 2>&1 || rc=$?
	fi
	t1="$(date +%s)"
	elapsed=$((t1 - t0))

	if [[ "$rc" -eq 0 ]]; then
		echo "[PASS] $label (${elapsed}s)"
		PASSED=$((PASSED + 1))
	else
		echo "[FAIL] $label (exit $rc, ${elapsed}s)"
		if [[ "$VERBOSE" -eq 0 && -s "$log_file" ]]; then
			tail -n 40 "$log_file" | sed 's/^/  | /'
		fi
		FAILED=$((FAILED + 1))
	fi
}

TIER1_V2_EXAMPLES=(
	"01_quickstart.sql"
	"02_master_data_hygiene.sql"
	"03_data_quality_gates_and_events.sql"
	"04_pii_audit_and_masking.sql"
	"05_anomaly_triage_and_explanations.sql"
	"06_migration_diff_and_profiling.sql"
	"07_strict_record_matching_and_dedupe.sql"
)
TIER1_PORTABLE_EXAMPLE="08_portable_duckdb_1_5_surface.sql"

TIER2_EXAMPLES=(
	"09_local_text_cleansing_and_dedupe.sql"
	"10_multilingual_ner_pii_pipeline.sql"
)

TIER3_FOLDERS=(
	"11_nordwind_supplier_feed"
	"12_gruenwerk_crm_and_catalogue"
	"13_claims_gdpr_pii_audit"
	"14_erp_cutover_readiness"
	"15_procurement_po_notes_and_drift"
	"16_unknown_drop_adaptive_viz"
)

DECIDE_PLOT_FOLDERS=(
	"11_nordwind_supplier_feed"
	"14_erp_cutover_readiness"
	"16_unknown_drop_adaptive_viz"
)

is_decide_plot_folder() {
	local name="$1"
	local f
	for f in "${DECIDE_PLOT_FOLDERS[@]}"; do
		[[ "$f" == "$name" ]] && return 0
	done
	return 1
}

# Custom explicit file list
if [[ ${#CUSTOM_FILES[@]} -gt 0 ]]; then
	init_duckdb
	for f in "${CUSTOM_FILES[@]}"; do
		abs_f="$f"
		[[ "$abs_f" != /* ]] && abs_f="$ROOT/$f"
		base="$(basename "$abs_f")"
		req_v2=1
		mode="tier1"
		cwd="$ROOT"
		if [[ "$base" == "$TIER1_PORTABLE_EXAMPLE" ]]; then
			req_v2=0
		elif [[ "$base" == 09_* || "$base" == 10_* ]]; then
			mode="tier2"
		elif [[ "$base" == "compute.sql" ]]; then
			mode="tier3"
			cwd="$(dirname "$abs_f")"
		fi
		run_sql_example "$f" "$abs_f" "$mode" "$req_v2" "$cwd"
	done
fi

# Tier 1: offline core SQL examples (01..08)
if [[ $RUN_TIER1 -eq 1 ]]; then
	init_duckdb
	echo "--- Tier 1: Offline Core SQL Examples ---"
	for ex in "${TIER1_V2_EXAMPLES[@]}"; do
		run_sql_example "examples/$ex" "$EXAMPLES_DIR/$ex" "tier1" 1 "$ROOT"
	done
	run_sql_example "examples/$TIER1_PORTABLE_EXAMPLE" "$EXAMPLES_DIR/$TIER1_PORTABLE_EXAMPLE" "tier1" 0 "$ROOT"
fi

# Tier 2: local CPU ggml model examples (09..10)
if [[ $RUN_TIER2 -eq 1 ]]; then
	init_duckdb
	echo "--- Tier 2: Local CPU Model SQL Examples ---"
	for ex in "${TIER2_EXAMPLES[@]}"; do
		run_sql_example "examples/$ex" "$EXAMPLES_DIR/$ex" "tier2" 1 "$ROOT"
	done
fi

# Tier 3: enterprise cross-extension compute scripts (11..16)
if [[ $RUN_TIER3 -eq 1 ]]; then
	init_duckdb
	echo "--- Tier 3: Enterprise Cross-Extension Compute ---"
	for folder in "${TIER3_FOLDERS[@]}"; do
		dir="$EXAMPLES_DIR/$folder"
		script="$dir/compute.sql"
		run_sql_example "examples/$folder/compute.sql" "$script" "tier3" 1 "$dir"
	done
fi

# Render mode: dashboard --check --strict / --svg / preview.html (+ decide_plot.sql when DECIDE_DUCKDB is set)
if [[ $RUN_RENDER -eq 1 ]]; then
	DASH_BIN="$(resolve_dashboard_bin)"
	echo "--- Tier 3: Dashboard Verification & Render ($DASH_BIN) ---"

	DECIDE_SHELL_ARGS=()
	if [[ -n "${DECIDE_DUCKDB:-}" ]]; then
		if [[ ! -x "$DECIDE_DUCKDB" ]]; then
			echo "ERROR: DECIDE_DUCKDB is not executable: $DECIDE_DUCKDB" >&2
			exit 2
		fi
		DECIDE_SHELL_ARGS=(-unsigned -bail)
		if "$DECIDE_DUCKDB" -no-agent -c "SELECT 1" >/dev/null 2>&1; then
			DECIDE_SHELL_ARGS+=(-no-agent)
		fi
		echo "run_examples: decide_plot shell=${DECIDE_DUCKDB}"
	fi

	# Ensure `dashboard` finds the chosen duckdb binary if DUCKDB was overridden.
	RENDER_PATH="$PATH"
	if [[ -n "${DUCKDB:-}" && "$(basename "$DUCKDB")" == "duckdb" ]]; then
		RENDER_PATH="$(dirname "$DUCKDB"):$RENDER_PATH"
	fi

	for folder in "${TIER3_FOLDERS[@]}"; do
		dir="$EXAMPLES_DIR/$folder"
		dash_sql="$dir/dashboard.sql"

		# Optional DECIDE PLOT synthesis step for 11, 14, 16
		if is_decide_plot_folder "$folder" && [[ -f "$dir/decide_plot.sql" ]]; then
			if [[ -n "${DECIDE_DUCKDB:-}" ]]; then
				dp_log="$(make_tmp_dir)/decide_plot.log"
				t0="$(date +%s)"
				dp_rc=0
				if [[ "$VERBOSE" -eq 1 ]]; then
					(cd "$dir" && "$DECIDE_DUCKDB" "${DECIDE_SHELL_ARGS[@]}" :memory: < "$dir/decide_plot.sql") || dp_rc=$?
				else
					(cd "$dir" && "$DECIDE_DUCKDB" "${DECIDE_SHELL_ARGS[@]}" :memory: < "$dir/decide_plot.sql") >"$dp_log" 2>&1 || dp_rc=$?
				fi
				t1="$(date +%s)"
				if [[ "$dp_rc" -eq 0 ]]; then
					echo "[PASS] examples/$folder/decide_plot.sql ($((t1 - t0))s)"
					PASSED=$((PASSED + 1))
				else
					echo "[FAIL] examples/$folder/decide_plot.sql (exit $dp_rc)"
					[[ "$VERBOSE" -eq 0 && -s "$dp_log" ]] && tail -n 40 "$dp_log" | sed 's/^/  | /'
					FAILED=$((FAILED + 1))
				fi
			else
				echo "[SKIP] examples/$folder/decide_plot.sql (set DECIDE_DUCKDB to re-run DECIDE PLOT)"
				SKIPPED=$((SKIPPED + 1))
			fi
		fi

		if [[ ! -f "$dash_sql" ]]; then
			echo "[FAIL] examples/$folder/dashboard.sql (missing file)"
			FAILED=$((FAILED + 1))
			continue
		fi

		r_log="$(make_tmp_dir)/render.log"
		t0="$(date +%s)"
		r_rc=0
		if [[ "$VERBOSE" -eq 1 ]]; then
			(
				cd "$dir"
				PATH="$RENDER_PATH" "$DASH_BIN" --check --strict dashboard.sql
				PATH="$RENDER_PATH" "$DASH_BIN" --svg dashboard.sql preview.svg
				PATH="$RENDER_PATH" "$DASH_BIN" dashboard.sql preview.html
			) || r_rc=$?
		else
			(
				cd "$dir"
				PATH="$RENDER_PATH" "$DASH_BIN" --check --strict dashboard.sql
				PATH="$RENDER_PATH" "$DASH_BIN" --svg dashboard.sql preview.svg
				PATH="$RENDER_PATH" "$DASH_BIN" dashboard.sql preview.html
			) >"$r_log" 2>&1 || r_rc=$?
		fi
		t1="$(date +%s)"
		if [[ "$r_rc" -eq 0 ]]; then
			echo "[PASS] examples/$folder/dashboard.sql (check + svg + html, $((t1 - t0))s)"
			PASSED=$((PASSED + 1))
		else
			echo "[FAIL] examples/$folder/dashboard.sql (exit $r_rc)"
			[[ "$VERBOSE" -eq 0 && -s "$r_log" ]] && tail -n 40 "$r_log" | sed 's/^/  | /'
			FAILED=$((FAILED + 1))
		fi
	done
fi

echo "run_examples: ${PASSED} passed, ${SKIPPED} skipped, ${FAILED} failed"
[[ $FAILED -eq 0 ]]
