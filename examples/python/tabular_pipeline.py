#!/usr/bin/env python3
"""End-to-end Python pipeline example for anofox-tabular on DuckDB 2.0+.

Demonstrates:
1. Connecting with ``anofox.connect()`` (auto-detecting ``ANOFOX_EXT_PATH``, a local
   release build, or DuckDB's community extension repository).
2. DuckDB 2.0 declarative PEG dialect (``SET current_dialect = 'tabular'``):
   - Dataset-level ``TABULAR CHECK`` returning the 11-column integration contract
   - Row-level ``TABULAR CHECK ... ON VIOLATION QUARANTINE`` and ``DROP``
   - Offline pattern-scoped ``TABULAR MASK`` (zero NER model downloads)
   - Strict offline ``TABULAR DEDUPE ... BLOCK BY (...)``
   - ``TABULAR CHECK SQL`` audit mode showing the portable DuckDB 1.5.6 query
3. Portable Python DataFrame helpers (work on DuckDB 1.5.6 and 2.0.1):
   - ``anofox.validate``, ``anofox.vat``, ``anofox.pii``, ``anofox.quality``,
     ``anofox.profile``, ``anofox.diff``, and ``anofox.anomaly``
4. Optional ``anofox_plot_checks`` SVG export when ``anofox_visualization`` is
   installed locally or provided via ``--viz-extension`` / ``ANOFOX_VIZ_EXT_PATH``.

Run from ``examples/python/``:
    DATAZOO_DISABLE_TELEMETRY=1 uv run python tabular_pipeline.py

With a locally built extension and optional SVG export:
    DATAZOO_DISABLE_TELEMETRY=1 \\
      ANOFOX_EXT_PATH=../../build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \\
      uv run python tabular_pipeline.py --svg-out /tmp/supplier_checks.svg
"""

from __future__ import annotations

import argparse
import os
import re
from pathlib import Path
from typing import Optional

import duckdb
import pandas as pd

import anofox
from anofox import anomaly, diff, pii, quality, validate, vat
from anofox.validate import EmailRule, PhoneRule


def resolve_extension_path(cli_path: Optional[str]) -> Optional[str]:
    """Return explicit CLI/env path, else the repo's local release build if present."""
    if cli_path:
        return cli_path
    env_path = os.environ.get("ANOFOX_EXT_PATH")
    if env_path:
        return env_path
    repo_build = (
        Path(__file__).resolve().parents[2]
        / "build"
        / "release"
        / "extension"
        / "anofox_tabular"
        / "anofox_tabular.duckdb_extension"
    )
    if repo_build.is_file():
        return str(repo_build)
    return None


def duckdb_major_version(conn: anofox.AnofoxConnection) -> int:
    """Parse DuckDB major version from SELECT version()."""
    ver = conn.execute("SELECT version()").fetchone()[0]
    conn.complete()
    match = re.search(r"v?(\d+)\.", str(ver))
    return int(match.group(1)) if match else 0


def print_header(title: str) -> None:
    print(f"\n{'=' * 72}\n{title}\n{'=' * 72}")


def run_peg_pipeline(conn: anofox.AnofoxConnection) -> None:
    """Run DuckDB 2.0 TABULAR PEG CHECK, MASK, DEDUPE, and SQL audit mode."""
    print_header("1. DuckDB 2.0 PEG Pipeline (TABULAR CHECK / MASK / DEDUPE)")
    conn.execute("SET current_dialect = 'tabular';")

    conn.execute("""
        CREATE OR REPLACE TABLE raw_suppliers AS
        SELECT * FROM (VALUES
            ('SUP-001', 'Nordwind GmbH',   'orders@nordwind.de', '+49 40 5550101', 'DE136695976', 'DE', 'DACH',  50000.0, 'Wire IBAN DE89370400440532013000'),
            ('SUP-002', 'Alpenwerk AG',    'billing@alpen.at',   '+43 1 5550199',  'ATU99999999', 'AT', 'DACH',  35000.0, 'Call +49 171 1234567 for EDI'),
            ('SUP-003', 'Broken Lead KG',  'not-an-email',       '030 987654',     'DE000',       'DE', 'DACH',  -1200.0, 'Mail ops@broken.de'),
            ('SUP-004', 'Helvetia Parts',  'info@helvetia.ch',   '+41 44 5550122', 'DE136695976', 'CH', 'DACH',  42000.0, 'Standard onboarding'),
            ('SUP-005', 'Nordwind Dup',    'ap@nordwind.de',     '+49 40 5550102', 'DE136695976', 'DE', 'DACH',  50000.0, 'Duplicate master record'),
            ('SUP-006', 'Missing Limit',   'sales@rhein.de',     '+49 221 555018', 'DE111111125', 'DE', 'DACH',     NULL, 'No PII here')
        ) t(supplier_id, company, email, phone, vat_id, country, region, credit_limit_eur, contact_note)
    """)

    # 1a. Dataset-level quality gate -> 11-column integration contract table
    conn.execute("""
        CREATE OR REPLACE TABLE pipeline_check_results AS
        SELECT * FROM (
            TABULAR CHECK ON raw_suppliers (
                volume >= 1,
                null_rate(email) <= 0.05,
                null_rate(credit_limit_eur) <= 0.10,
                unique(supplier_id),
                values(country) IN ('DE', 'AT', 'CH') >= 1.0,
                agg(min(credit_limit_eur)) >= 0
            )
        )
    """)
    checks_df = conn.execute(
        "SELECT check_name, status, value, lower_threshold, upper_threshold "
        "FROM pipeline_check_results ORDER BY check_name"
    ).df()
    print("Dataset check contract (TABULAR CHECK):")
    print(checks_df.to_string(index=False))

    # 1b. Row-level quarantine & drop (NULL fails closed to FALSE)
    quarantined = conn.execute("""
        SELECT supplier_id, company, _failed_checks
        FROM (
            TABULAR CHECK ON raw_suppliers (
                positive_limit: credit_limit_eur > 0,
                valid_email: TABULAR VALIDATE EMAIL email
            ) ON VIOLATION QUARANTINE
        )
        ORDER BY supplier_id
    """).df()
    print("\nQuarantined rows (ON VIOLATION QUARANTINE):")
    print(quarantined.to_string(index=False))

    # 1c. Cleanse + offline pattern-scoped TABULAR MASK (no NER model download)
    cleaned = conn.execute("""
        WITH valid_suppliers AS (
            TABULAR CHECK ON raw_suppliers (
                credit_limit_eur > 0,
                TABULAR VALIDATE EMAIL email
            ) ON VIOLATION DROP
        ),
        masked_suppliers AS (
            TABULAR MASK ON valid_suppliers (
                email (EMAIL) USING partial,
                contact_note (PHONE, IBAN) USING redact
            )
        )
        SELECT supplier_id,
               email,
               contact_note,
               TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS phone_e164,
               TABULAR VALIDATE VAT vat_id AS vat_ok
        FROM masked_suppliers
        ORDER BY supplier_id
    """).df()
    print("\nCleansed & masked rows (ON VIOLATION DROP + TABULAR MASK):")
    print(cleaned.to_string(index=False))

    # 1d. Strict offline deduplication (identifier kinds require zero model weights)
    clusters = conn.execute("""
        SELECT id AS supplier_id, cluster_id, cluster_size
        FROM (
            TABULAR DEDUPE ON raw_suppliers BY supplier_id (
                vat_id AS identifier,
                country AS identifier
            )
            BLOCK BY (region)
            WITH (threshold := 1.0)
        )
        ORDER BY id
    """).df()
    print("\nStrict offline dedupe clusters (TABULAR DEDUPE):")
    print(clusters.to_string(index=False))

    # 1e. SQL audit mode: inspect exact portable DuckDB 1.5.6 SQL without executing
    lowered_sql = conn.execute(
        "TABULAR CHECK SQL ON raw_suppliers (volume >= 1, unique(supplier_id))"
    ).fetchone()[0]
    conn.complete()
    print("\nLowered portable SQL (TABULAR CHECK SQL):")
    print(f"  {lowered_sql}")


def run_portable_dataframe_pipeline(conn: anofox.AnofoxConnection) -> None:
    """Run portable Python DataFrame helpers (compatible with DuckDB 1.5.6 and 2.0.1)."""
    print_header("2. Portable Python DataFrame Helpers (DuckDB 1.5.6 & 2.0.1)")

    contacts = pd.DataFrame(
        {
            "supplier_id": ["SUP-001", "SUP-002", "SUP-003", "SUP-004"],
            "email": [
                "orders@nordwind.de",
                "billing@alpen.at",
                "bad-email",
                "info@helvetia.ch",
            ],
            "phone": ["040 5550101", "01 5550199", "12", "044 5550122"],
            "country": ["DE", "AT", "DE", "CH"],
            "vat_id": ["DE136695976", "ATU99999999", "DE000", "DE136695976"],
            "contact_note": [
                "Wire IBAN DE89370400440532013000",
                "Call +49 171 1234567",
                "Mail ops@broken.de",
                "No PII here",
            ],
        }
    )

    # Row-wise validation & formatting
    validation = conn.validate(
        contacts,
        schema={
            "email": EmailRule(mode="regex"),
            "phone": PhoneRule(region_column="country"),
        },
        id_column="supplier_id",
    )
    print(f"Schema validation passed: {validation.passed}")
    print(validation.failures.to_string(index=False))

    formatted_phones = validate.phone_format(
        conn, contacts, format="E164", column="phone", region_column="country"
    )
    checked_vat = vat.vat_is_valid(conn, contacts, column="vat_id")
    masked = pii.pii_mask(
        conn,
        contacts,
        column="contact_note",
        strategy="redact",
        types=["EMAIL", "PHONE", "IBAN"],
        replace=True,
    )
    summary_df = pd.DataFrame(
        {
            "supplier_id": contacts["supplier_id"],
            "phone_e164": formatted_phones["phone_format"],
            "vat_ok": checked_vat["vat_is_valid"],
            "masked_note": masked["contact_note"],
        }
    )
    print("\nFormatted phones, VAT checksums, and pattern-masked notes:")
    print(summary_df.to_string(index=False))

    # DataFrame quality check & profile
    dq = conn.quality_check(
        contacts,
        {
            "volume": {"min_rows": 1},
            "null_rate": {"column": "email", "max_null_rate": 0.05},
            "distinct_count": {"column": "country", "min_distinct": 2},
        },
    )
    print(f"\nDataFrame quality_check status: {dq.status}")
    print("Quick profile (conn.profile):")
    print(conn.profile(contacts)[["column", "type", "null_count", "distinct_count"]].to_string(index=False))

    # Table diff between yesterday and today snapshots
    yesterday = pd.DataFrame(
        {"supplier_id": ["SUP-001", "SUP-002", "SUP-003"], "credit_limit": [50000.0, 35000.0, 10000.0]}
    )
    today = pd.DataFrame(
        {"supplier_id": ["SUP-001", "SUP-002", "SUP-004"], "credit_limit": [50000.0, 40000.0, 42000.0]}
    )
    changes = diff.joindiff(conn, yesterday, today, primary_keys="supplier_id")
    print("\nSnapshot diff (diff.joindiff):")
    print(changes.sort_values("supplier_id").to_string(index=False))

    # Anomaly detection with >= 10 rows so Isolation Forest scores reliably
    invoices = pd.DataFrame(
        {
            "order_id": [f"PO-{1001 + i}" for i in range(14)],
            "amount_eur": [
                410.0, 395.0, 425.0, 405.0, 430.0, 390.0, 415.0,
                402.0, 418.0, 408.0, 422.0, 399.0, 412.0, 9850.0,
            ],
        }
    )
    scores = anomaly.isolation_forest(
        conn,
        invoices,
        "amount_eur",
        output_mode="scores",
        sample_size=14,
        contamination=0.07,
        id_column="order_id",
        seed=42,
    )
    flagged = scores[scores["is_anomaly"]][["order_id", "value", "anomaly_score"]]
    print("\nFlagged invoice anomalies (anomaly.isolation_forest):")
    print(flagged.to_string(index=False))

    # Ensure pipeline_check_results exists on DuckDB 1.5.6 too for optional plotting
    existing = conn.execute(
        "SELECT count(*) FROM duckdb_tables() WHERE table_name = 'pipeline_check_results'"
    ).fetchone()[0]
    conn.complete()
    if existing == 0:
        conn.execute("CREATE OR REPLACE TABLE portable_contacts AS SELECT * FROM contacts")
        conn.execute("""
            CREATE OR REPLACE TABLE pipeline_check_results AS
            SELECT * FROM run_checks_spec('[
                {"check_name": "volume", "check_type": "volume", "table_name": "portable_contacts", "lower_threshold": 1.0},
                {"check_name": "null_rate_email", "check_type": "null_rate", "table_name": "portable_contacts", "column_name": "email", "upper_threshold": 0.05}
            ]')
        """)


def try_export_checks_svg(
    conn: anofox.AnofoxConnection,
    viz_extension: Optional[str],
    svg_out: Optional[Path],
) -> None:
    """Optionally render pipeline_check_results with anofox-visualization."""
    print_header("3. Optional SVG Export via anofox_plot_checks (anofox-visualization)")

    viz_path = viz_extension or os.environ.get("ANOFOX_VIZ_EXT_PATH")
    loaded_from: Optional[str] = None

    try:
        conn.execute("SET autoinstall_known_extensions = false;")
        if viz_path:
            escaped = str(Path(viz_path).resolve()).replace("'", "''")
            conn.execute(f"LOAD '{escaped}';")
            loaded_from = str(Path(viz_path).resolve())
        else:
            conn.execute("LOAD anofox_visualization;")
            loaded_from = "installed anofox_visualization"
    except duckdb.Error as exc:
        print(
            "Skipping SVG export: anofox_visualization is not loaded locally.\n"
            f"  Detail: {exc}\n"
            "  Tip: install anofox_visualization or pass --viz-extension /path/to/anofox_visualization.duckdb_extension"
        )
        return

    svg = conn.execute(
        "SELECT anofox_plot_checks(pipeline_check_results, title := 'Supplier Onboarding Gate') AS svg "
        "FROM pipeline_check_results"
    ).fetchone()[0]
    conn.complete()

    print(f"Loaded: {loaded_from}")
    print(f"Rendered SVG via anofox_plot_checks: {len(svg):,} bytes")
    if svg_out is not None:
        svg_out.parent.mkdir(parents=True, exist_ok=True)
        svg_out.write_text(svg, encoding="utf-8")
        print(f"Wrote SVG chart to: {svg_out}")
    else:
        print("Pass --svg-out path/to/checks.svg to write the rendered SVG to disk.")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run the anofox-tabular Python pipeline example (DuckDB 2.0 PEG + portable DataFrame helpers)."
    )
    parser.add_argument(
        "--extension",
        help="Path to anofox_tabular.duckdb_extension (defaults to ANOFOX_EXT_PATH or local build/release).",
    )
    parser.add_argument(
        "--viz-extension",
        help="Optional path to anofox_visualization.duckdb_extension (defaults to ANOFOX_VIZ_EXT_PATH or installed).",
    )
    parser.add_argument(
        "--svg-out",
        type=Path,
        help="Optional output path to save the anofox_plot_checks SVG chart.",
    )
    args = parser.parse_args()

    ext_path = resolve_extension_path(args.extension)
    with anofox.connect(extension_path=ext_path) as conn:
        conn.execute("SET anofox_tab_trace_level = 'warn';")
        conn.execute("SET anofox_tab_text_auto_download = false;")

        major = duckdb_major_version(conn)
        version = conn.execute("SELECT version()").fetchone()[0]
        conn.complete()
        contract_ver = conn.execute("SELECT anofox_contract_version()").fetchone()[0]
        conn.complete()

        print(f"DuckDB: {version} | anofox Python: {anofox.__version__} | contract: {contract_ver}")
        print(f"Extension source: {conn._extension_source}" + (f" ({ext_path})" if ext_path else ""))

        if major >= 2:
            run_peg_pipeline(conn)
        else:
            print(
                f"\nSkipping Section 1 (TABULAR PEG dialect requires DuckDB 2.0+, found {version})."
            )

        run_portable_dataframe_pipeline(conn)
        try_export_checks_svg(conn, args.viz_extension, args.svg_out)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
