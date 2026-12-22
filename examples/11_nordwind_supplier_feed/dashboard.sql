-- @title Nordwind Nightly Supplier Feed — Go / No-Go & Adaptive Remediation
-- @group Data quality
-- @tags  tabular, decide, data quality, monitoring
-- @description Quality-adaptive supplier feed dashboard: anofox-tabular checks/diff/anomalies + anofox-decide actions & DECIDE PLOT.
--
-- Offline-ready: reads precomputed CSVs from getvariable('anofox_data') (default 'data').
-- Validate:  dashboard --check dashboard.sql
-- Render:    dashboard --svg dashboard.sql preview.svg && dashboard dashboard.sql preview.html

SELECT 'anofox-tabular · anofox-decide · anofox-visualization'::BRAND;
SELECT 'Is today''s Nordwind supplier feed safe to load?'::DASHBOARD_TITLE;
SELECT 'light'::THEME;

-- ── Offline Data Loading (portable via anofox_data variable) ─────────────────
CREATE OR REPLACE MACRO nw_path(f) AS
    coalesce(nullif(getvariable('anofox_data'), ''), 'data') || '/' || f;

CREATE OR REPLACE TABLE nw_deliveries    AS FROM read_csv(nw_path('nw_deliveries.csv'));
CREATE OR REPLACE TABLE nw_checks        AS FROM read_csv(nw_path('nw_checks.csv'));
CREATE OR REPLACE TABLE nw_events        AS FROM read_csv(nw_path('nw_events.csv'));
CREATE OR REPLACE TABLE nw_fill          AS FROM read_csv(nw_path('nw_fill.csv'));
CREATE OR REPLACE TABLE nw_schema_diff   AS FROM read_csv(nw_path('nw_schema_diff.csv'));
CREATE OR REPLACE TABLE nw_profile       AS FROM read_csv(nw_path('nw_profile.csv'));
CREATE OR REPLACE TABLE nw_price_moves   AS FROM read_csv(nw_path('nw_price_moves.csv'));
CREATE OR REPLACE TABLE nw_quarantine    AS FROM read_csv(nw_path('nw_quarantine.csv'), types = {'ean': 'VARCHAR'});
CREATE OR REPLACE TABLE nw_decisions     AS FROM read_csv(nw_path('nw_decisions.csv'));
CREATE OR REPLACE TABLE nw_decision_dist AS FROM read_csv(nw_path('nw_decision_dist.csv'));
CREATE OR REPLACE TABLE nw_decide_plot   AS FROM read_csv(nw_path('decide_plot_sql.csv'));

-- ── Interactive Input Macros (tolerate unset variables during --check / --svg)
CREATE OR REPLACE MACRO nw_day() AS
    coalesce(nullif(getvariable('delivery'), '')::DATE, DATE '2026-10-15');
CREATE OR REPLACE MACRO nw_limit() AS
    coalesce(getvariable('max_missing'), 2) / 100.0;
CREATE OR REPLACE MACRO nw_cut() AS
    coalesce(getvariable('min_score'), 65) / 100.0;
CREATE OR REPLACE MACRO nw_days(d) AS
    d BETWEEN coalesce(getvariable('from_day')::DATE, DATE '2026-09-11')
          AND coalesce(getvariable('to_day')::DATE, DATE '2026-10-15');

CREATE OR REPLACE MACRO nw_fmt(kind, v) AS
    CASE WHEN v IS NULL THEN '—'
         WHEN kind IN ('null_rate', 'values_in_set', 'regex_match') THEN printf('%.1f %%', 100.0 * v)
         WHEN kind = 'freshness' AND v < 0 THEN printf('%.1f h late', abs(v) / 3600.0)
         WHEN kind = 'freshness' THEN printf('%.1f h', v / 3600.0)
         WHEN kind = 'agg' THEN printf('%.2f €', v)
         ELSE printf('%,d', v::BIGINT)
    END;

-- Re-evaluate completeness checks against the interactive max_missing (%) control
CREATE OR REPLACE VIEW nw_eval AS
SELECT c.*,
       CASE
           WHEN c.category = 'Completeness' AND c.check_type = 'null_rate'
           THEN CASE WHEN c.value > nw_limit()
                     THEN (CASE c.severity WHEN 'blocking' THEN 'fail' ELSE 'warn' END)
                     ELSE 'pass' END
           ELSE c.status
       END AS verdict
FROM nw_checks c;

CREATE OR REPLACE VIEW nw_verdict AS
SELECT d.delivery_date,
       d.incident_label,
       d.release_action,
       d.release_confidence,
       d.remediation_action,
       d.viz_focus,
       d.focus_confidence,
       count(e.check_name) FILTER (WHERE e.verdict = 'fail') AS blocking,
       count(e.check_name) FILTER (WHERE e.verdict = 'warn') AS warnings,
       CASE
           WHEN count(e.check_name) FILTER (WHERE e.verdict = 'fail') > 0 THEN 'NO-GO'
           WHEN count(e.check_name) FILTER (WHERE e.verdict = 'warn') > 0 THEN 'GO with warnings'
           ELSE 'GO'
       END AS gate_status
FROM nw_decisions d
LEFT JOIN nw_eval e USING (delivery_date)
GROUP BY ALL;

-- ── Header: Persona, Controls, Adaptive Executive Verdict Banner, KPI Strip ──
SELECT 12::COL;
SELECT (
    CASE (SELECT release_action FROM nw_verdict WHERE delivery_date = nw_day())
        WHEN 'ESCALATE_SUPPLIER_EDI' THEN '### [NO-GO · ESCALATE SUPPLIER EDI] Pipeline Blocked — '
        WHEN 'HOLD_USE_YESTERDAY'    THEN '### [NO-GO · HOLD LOAD] Keep Yesterday Snapshot Online — '
        WHEN 'QUARANTINE_AND_LOAD'   THEN '### [GUARDED · QUARANTINE & LOAD] Isolate Defective Rows — '
        ELSE                              '### [GO · AUTO LOAD] Contract Satisfied — '
    END
    || strftime(nw_day(), '%a %d %b %Y') || ' ('
    || (SELECT incident_label FROM nw_verdict WHERE delivery_date = nw_day())
    || ', arrived ' || (SELECT strftime(received_at, '%H:%M') FROM nw_deliveries WHERE delivery_date = nw_day())
    || ' vs 06:00 SLA)' || chr(10) || chr(10)
    || '**anofox-decide (`laya-multilingual`):** `'
    || (SELECT release_action FROM nw_verdict WHERE delivery_date = nw_day())
    || '` (**' || (SELECT round(100.0 * release_confidence, 1) FROM nw_verdict WHERE delivery_date = nw_day())
    || '%** confidence) · **Adaptive Spotlight (`viz_focus`):** `'
    || (SELECT viz_focus FROM nw_verdict WHERE delivery_date = nw_day())
    || '` (**' || (SELECT round(100.0 * focus_confidence, 1) FROM nw_verdict WHERE delivery_date = nw_day())
    || '%**).' || chr(10) || chr(10)
    || '**Recommended engineering step:** '
    || (SELECT remediation_action FROM nw_verdict WHERE delivery_date = nw_day()) || '.'
)::MARKDOWN,
CASE (SELECT release_action FROM nw_verdict WHERE delivery_date = nw_day())
    WHEN 'AUTO_LOAD' THEN 'tip: Executive Release Decision'
    ELSE 'caution: Executive Release Decision'
END ::MARKDOWN_TONE;

SELECT 'Controls'::GROUP;
SELECT strftime(delivery_date, '%Y-%m-%d') AS delivery ::DROPDOWN,
       'Delivery to judge' ::LABEL
FROM nw_deliveries ORDER BY delivery_date DESC;
SELECT 2 AS max_missing ::NUMBER, 'Max missing EANs (%)' ::LABEL;
SELECT 65 AS min_score ::NUMBER, 'Price anomaly cutoff (%)' ::LABEL;
SELECT min(delivery_date) AS from_day, max(delivery_date) AS to_day ::DATERANGE,
       'History window' ::LABEL
FROM nw_deliveries;
SELECT 1::ENDGROUP;

SELECT 'Delivery health & decision KPIs'::GROUP;
SELECT (SELECT blocking FROM nw_verdict WHERE delivery_date = nw_day()) ::METRIC,
       (SELECT blocking FROM nw_verdict WHERE delivery_date = nw_day() - 1) ::DELTA_LOWER_GOOD,
       'abs' ::DELTA_FORMAT, 'vs prior night' ::DELTA_LABEL, '>0:bad; good' ::THRESHOLDS,
       'Blocking checks failing' ::LABEL;
SELECT (SELECT warnings FROM nw_verdict WHERE delivery_date = nw_day()) ::METRIC,
       (SELECT warnings FROM nw_verdict WHERE delivery_date = nw_day() - 1) ::DELTA_LOWER_GOOD,
       'abs' ::DELTA_FORMAT, 'vs prior night' ::DELTA_LABEL, '>0:warn; good' ::THRESHOLDS,
       'SLA / format warnings' ::LABEL;
SELECT (SELECT round(100.0 * release_confidence, 1) FROM nw_verdict WHERE delivery_date = nw_day()) ::PERCENT,
       '<55:warn; good' ::THRESHOLDS,
       'Decide action confidence' ::LABEL;
SELECT (SELECT row_count FROM nw_deliveries WHERE delivery_date = nw_day()) ::COMPACT,
       (SELECT round(avg(row_count), 0) FROM nw_deliveries WHERE delivery_date BETWEEN nw_day() - 7 AND nw_day() - 1) ::DELTA,
       'vs 7-day avg' ::DELTA_LABEL,
       'Rows delivered' ::LABEL;
SELECT (SELECT round(100.0 * ean_missing_rate, 1) FROM nw_deliveries WHERE delivery_date = nw_day()) ::PERCENT,
       ('>' || round(100.0 * nw_limit(), 1) || ':bad; good') ::THRESHOLDS,
       'Blank EANs' ::LABEL;
SELECT (SELECT count(*) FROM nw_schema_diff WHERE drift <> 'same' AND nw_day() = DATE '2026-10-15') ::METRIC,
       '>0:bad; good' ::THRESHOLDS,
       'Schema drift columns' ::LABEL;
SELECT 1::ENDGROUP;

-- ── Tab 1: Executive Overview & Quality-Adaptive Lead Spotlight ──────────────
SELECT 'Overview & Adaptive Spotlight'::TAB;

SELECT 12::COL;
SELECT (
    '**Adaptive Lead Diagnostic (`viz_focus = '
    || (SELECT viz_focus FROM nw_verdict WHERE delivery_date = nw_day())
    || '`):** '
    || CASE (SELECT viz_focus FROM nw_verdict WHERE delivery_date = nw_day())
           WHEN 'schema_drift' THEN
               'Today''s EDI export dropped `stock_qty` (100% NULL in staging), added `stock_level` and `promo_flag`, left 8.1% of EANs blank, and introduced 5 decimal-drop price spikes. Verified `DECIDE PLOT SQL` (`bind_ok = '
               || (SELECT bind_ok::VARCHAR FROM nw_decide_plot LIMIT 1)
               || '`, `' || (SELECT chart_type FROM nw_decide_plot LIMIT 1)
               || '`) synthesized the schema-drift diagnostic chart automatically.'
           WHEN 'price_anomalies' THEN
               'Price or currency anomalies dominate this delivery (`metric_anomaly_iqr_events` + `isolation_forest`). Inspect the outlier SKUs below before letting prices publish to the shop.'
           WHEN 'volume_or_freshness' THEN
               'Volume truncation, duplicate SKU retries, or freshness SLA breaches dominate this night (`rel_count_change_events` + `freshness`).'
           ELSE
               'Every contract check passes within threshold — safe for automated catalogue publication.'
       END
)::MARKDOWN;

-- Adaptive Lead Diagnostic Chart (6 cols): changes metric & title based on viz_focus!
SELECT 6::COL;
SELECT 310::HEIGHT;
WITH cur AS (SELECT viz_focus FROM nw_verdict WHERE delivery_date = nw_day()),
spotlight AS (
    -- schema_drift: column missingness (%) on the selected delivery
    SELECT column_name AS item,
           round(100.0 * null_rate, 1) AS metric_val,
           CASE WHEN null_rate >= 0.95 THEN 'Contract drift (100% null)'
                WHEN null_rate > nw_limit() THEN 'Above missing limit'
                ELSE 'Complete' END AS series_lbl,
           'Spotlight [schema_drift]: Column missingness (%) on ' || strftime(nw_day(), '%d %b') AS chart_title
    FROM nw_fill, cur
    WHERE cur.viz_focus = 'schema_drift'
      AND delivery_date = nw_day()
      AND column_name IN ('stock_qty', 'ean', 'stock_level', 'promo_flag', 'unit_price', 'sku')
    UNION ALL
    -- price_anomalies: top price jumps or currency breakdown on selected delivery
    SELECT sku || ' (' || category || ')' AS item,
           round(abs(change_pct), 1) AS metric_val,
           CASE WHEN anomaly_score >= nw_cut() THEN 'Isolation Forest anomaly' ELSE 'Normal move' END AS series_lbl,
           'Spotlight [price_anomalies]: Top price swings (%) on ' || strftime(nw_day(), '%d %b') AS chart_title
    FROM (
        SELECT * FROM nw_price_moves
        WHERE delivery_date = nw_day()
        ORDER BY anomaly_score DESC, abs(change_pct) DESC LIMIT 8
    ), cur
    WHERE cur.viz_focus = 'price_anomalies'
    UNION ALL
    -- volume_or_freshness: row counts over the 7-day window around selected delivery
    SELECT strftime(delivery_date, '%d %b') AS item,
           row_count::DOUBLE AS metric_val,
           CASE WHEN delivery_date = nw_day() THEN 'Selected night' ELSE 'Neighboring nights' END AS series_lbl,
           'Spotlight [volume_or_freshness]: Row volume around ' || strftime(nw_day(), '%d %b') AS chart_title
    FROM nw_deliveries, cur
    WHERE cur.viz_focus = 'volume_or_freshness'
      AND delivery_date BETWEEN nw_day() - 5 AND nw_day() + 1
    UNION ALL
    -- healthy: passing check counts by category
    SELECT category AS item,
           count(*)::DOUBLE AS metric_val,
           'Passing checks' AS series_lbl,
           'Spotlight [healthy]: Passing checks by category on ' || strftime(nw_day(), '%d %b') AS chart_title
    FROM nw_eval, cur
    WHERE cur.viz_focus = 'healthy'
      AND delivery_date = nw_day()
      AND verdict = 'pass'
    GROUP BY category
)
SELECT item ::XAXIS,
       series_lbl ::CATEGORY,
       metric_val ::BARCHART,
       1 ::FLIP,
       'Contract drift (100% null):bad; Above missing limit:warn; Complete:good; Isolation Forest anomaly:bad; Normal move:good; Selected night:warn; Neighboring nights:#2563eb; Passing checks:good' ::COLORS,
       any_value(chart_title) ::TITLE
FROM spotlight
GROUP BY item, series_lbl, metric_val
ORDER BY metric_val DESC, item;

-- Right Chart (6 cols): Calibrated anofox-decide probability distribution for incident nights
SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT strftime(delivery_date, '%d %b') || ' ' || split_part(id, '· ', 2) ::XAXIS,
       option ::CATEGORY,
       round(100.0 * probability, 1) ::BARCHART_STACKED_PERCENT,
       1 ::FLIP,
       'ESCALATE_SUPPLIER_EDI:bad; HOLD_USE_YESTERDAY:#eb6834; QUARANTINE_AND_LOAD:warn; AUTO_LOAD:good' ::COLORS,
       'Calibrated release action probabilities across incidents (anofox-decide)' ::TITLE
FROM nw_decision_dist
ORDER BY delivery_date DESC,
         CASE option
             WHEN 'ESCALATE_SUPPLIER_EDI' THEN 1
             WHEN 'HOLD_USE_YESTERDAY' THEN 2
             WHEN 'QUARANTINE_AND_LOAD' THEN 3
             ELSE 4
         END;

-- Full-Width 35-Night Incident History (12 cols)
SELECT 12::COL;
SELECT 270::HEIGHT;
WITH markers(day, tag) AS (VALUES
    (DATE '2026-09-18', 'Cut-off'),
    (DATE '2026-09-23', 'Dupes'),
    (DATE '2026-09-27', 'USD'),
    (DATE '2026-10-05', 'Cents x100'),
    (DATE '2026-10-10', 'Stale'),
    (DATE '2026-10-15', 'EDI drift')
)
SELECT d.delivery_date ::XAXIS,
       k.category ::CATEGORY,
       count(e.check_name) ::BARCHART_STACKED,
       any_value(m.day) ::XLINE,
       any_value(m.tag) ::XLINE_LABEL,
       'Schema:bad; Distribution:#eb6834; Completeness:warn; Validity:#2563eb; Volume:#7c3aed; Freshness:#64748b' ::COLORS,
       '35-night failing & warning checks by category — 7 planted incidents stand out' ::TITLE
FROM nw_deliveries d
CROSS JOIN (SELECT DISTINCT category FROM nw_checks) k
LEFT JOIN nw_eval e ON e.delivery_date = d.delivery_date AND e.category = k.category AND e.verdict <> 'pass'
LEFT JOIN markers m ON m.day = d.delivery_date
WHERE nw_days(d.delivery_date)
GROUP BY d.delivery_date, k.category
ORDER BY d.delivery_date, k.category;

-- Prioritized Improvement Action Queue (12 cols) — dynamically adapts to selected delivery!
SELECT 12::COL;
SELECT 'Priority = P1, Status = fail'::FLAG;
SELECT 'none'::TOTALS;
WITH actions AS (
    SELECT CASE
               WHEN e.verdict = 'fail' AND e.category = 'Schema' THEN 'P1'
               WHEN e.verdict = 'fail' THEN 'P1'
               WHEN e.verdict = 'warn' THEN 'P2'
               ELSE 'P3'
           END AS priority,
           e.category,
           e.check_name,
           e.verdict AS status,
           nw_fmt(e.check_type, e.value) AS measured,
           CASE
               WHEN e.category = 'Schema' THEN 'Patch EDI schema mapping (stock_level -> stock_qty) & notify Nordwind EDI team'
               WHEN e.check_type = 'agg' THEN 'Block ×100 decimal-drop SKUs via Isolation Forest & hold catalogue publish'
               WHEN e.check_type = 'null_rate' AND e.check_name LIKE 'EAN%' THEN 'Route blank-EAN rows to ON VIOLATION QUARANTINE & request barcode backfill'
               WHEN e.check_type = 'values_in_set' THEN 'Quarantine non-EUR rows & enforce EUR contract conversion at ingest'
               WHEN e.check_type = 'duplicate_count' THEN 'Deduplicate EDI retry rows by SKU & add idempotency key'
               WHEN e.check_type = 'volume' THEN 'Hold truncated file, retain yesterday snapshot, trigger supplier re-upload'
               WHEN e.check_type = 'freshness' AND e.severity = 'blocking' THEN 'Reject stale re-sent snapshot & verify upstream price_valid_from clock'
               ELSE 'Log SLA / regex warning for weekly supplier scorecard'
           END AS improvement_action
    FROM nw_eval e
    WHERE e.delivery_date = nw_day() AND e.verdict <> 'pass'
)
SELECT 'Prioritized improvement queue for ' || strftime(nw_day(), '%d %b %Y') || ' (driven by checks + anofox-decide)' ::TITLE,
       priority AS "Priority" ::TABLE,
       status AS "Status" ::BADGE,
       category AS "Dimension",
       check_name AS "Failing Check",
       measured AS "Measured",
       improvement_action AS "Concrete Engineering Action"
FROM (
    SELECT * FROM actions
    UNION ALL
    SELECT 'OK', 'All Checks', 'Full contract satisfied', 'pass', '0 failures',
           'No remediation required — proceed with automated catalogue load'
    WHERE NOT EXISTS (SELECT 1 FROM actions)
)
ORDER BY CASE priority WHEN 'P1' THEN 1 WHEN 'P2' THEN 2 WHEN 'P3' THEN 3 ELSE 4 END, category, check_name;

-- ── Tab 2: Schema Drift & Completeness ───────────────────────────────────────
SELECT 'Schema & Completeness'::TAB;

SELECT 12::COL;
SELECT (
    '**Why `viz_focus = schema_drift` fired on 15 Oct:** `TABULAR DIFF SCHEMA nw_yesterday TO nw_today` caught `stock_qty` removed and `stock_level` + `promo_flag` added. '
    || '`DECIDE PLOT SQL` automatically synthesized `' || (SELECT chart_type FROM nw_decide_plot LIMIT 1)
    || '` with `bind_ok = ' || (SELECT bind_ok::VARCHAR FROM nw_decide_plot LIMIT 1)
    || '` targeting the drifting columns.'
)::MARKDOWN;

SELECT 12::COL;
SELECT 340::HEIGHT;
SELECT strftime(delivery_date, '%d %b') ::XAXIS,
       column_name ::YAXIS,
       round(100.0 * null_rate, 1) ::HEATMAP,
       'percent'::YFORMAT,
       'Column missingness (%) over the last 14 deliveries — 15 Oct breaks the schema' ::TITLE
FROM nw_fill
ORDER BY CASE column_name WHEN 'stock_qty' THEN 1 WHEN 'stock_level' THEN 2 WHEN 'promo_flag' THEN 3 WHEN 'ean' THEN 4 ELSE 5 END,
         column_name, delivery_date;

SELECT 5::COL;
SELECT 'Drift = removed, Drift = added'::FLAG;
SELECT 'none'::TOTALS;
SELECT 'TABULAR DIFF SCHEMA (yesterday -> today)' ::TITLE,
       column_name AS "Column" ::TABLE,
       yesterday_type AS "Yesterday",
       today_type AS "Today",
       drift AS "Drift" ::BADGE
FROM nw_schema_diff
ORDER BY CASE drift WHEN 'removed' THEN 1 WHEN 'added' THEN 2 ELSE 3 END, column_name;

SELECT 7::COL;
SELECT 'Empty Today > 2'::FLAG;
SELECT 'none'::TOTALS;
SELECT 'TABULAR PROFILE — Today vs. Yesterday' ::TITLE,
       column_name AS "Column" ::TABLE,
       round(100.0 * max(null_rate) FILTER (WHERE delivery = 'yesterday'), 1) AS "Empty Yesterday" ::PERCENT,
       round(100.0 * max(null_rate) FILTER (WHERE delivery = 'today'), 1) AS "Empty Today" ::PERCENT,
       max(distinct_count) FILTER (WHERE delivery = 'today') AS "Distinct Today" ::PLAIN,
       max(column_type) AS "Type"
FROM nw_profile
GROUP BY column_name
ORDER BY max(null_rate) FILTER (WHERE delivery = 'today') DESC NULLS FIRST, column_name;

SELECT 12::COL;
SELECT 'none'::TOTALS;
SELECT 'Verified DECIDE PLOT SQL synthesis (decide_plot.sql)' ::TITLE,
       diagnosed_focus AS "Focus" ::TABLE,
       chart_type AS "Chart",
       status AS "Status" ::BADGE,
       bind_ok::VARCHAR AS "Bind OK" ::BADGE,
       round(100.0 * confidence, 1) AS "Conf %" ::PLAIN,
       plot_sql AS "Synthesized ::ROLE SQL"
FROM nw_decide_plot;

-- ── Tab 3: Volume, Price Anomalies & Row Quarantine ──────────────────────────
SELECT 'Volume, Prices & Quarantine'::TAB;

SELECT 12::COL;
SELECT '**Time-aware events + Isolation Forest + ON VIOLATION QUARANTINE:** `rel_count_change_events` flags the 18 Sep cut-off (-57.7%), `metric_anomaly_iqr_events` flags the 5–6 Oct cents bug and 15 Oct decimal drops, and `ON VIOLATION QUARANTINE` isolates the 17 defective rows on today''s delivery without corrupting clean SKUs.'::MARKDOWN;

SELECT 6::COL;
SELECT 300::HEIGHT;
SELECT d.delivery_date ::XAXIS,
       CASE WHEN ev.ds IS NOT NULL THEN 'rel_count_change alarm' ELSE 'Normal volume' END ::CATEGORY,
       d.row_count ::BARCHART_STACKED,
       100 ::REFLINE,
       'rel_count_change alarm:bad; Normal volume:#2563eb' ::COLORS,
       'Rows per delivery (contract floor = 100)' ::TITLE
FROM nw_deliveries d
LEFT JOIN nw_events ev ON ev.ds = d.delivery_date AND ev.kind = 'rel_count_change'
WHERE nw_days(d.delivery_date)
ORDER BY d.delivery_date;

SELECT 6::COL;
SELECT 300::HEIGHT;
SELECT d.delivery_date ::XAXIS,
       CASE WHEN ev.ds IS NOT NULL THEN 'metric_anomaly_iqr alarm' ELSE 'Within IQR band' END ::CATEGORY,
       d.mean_price ::BARCHART_STACKED,
       '€'::YFORMAT,
       'log10'::YSCALE,
       'metric_anomaly_iqr alarm:bad; Within IQR band:#1baf7a' ::COLORS,
       'Mean price per delivery (log EUR) — cents bug & decimal drops' ::TITLE
FROM nw_deliveries d
LEFT JOIN nw_events ev ON ev.ds = d.delivery_date AND ev.kind = 'metric_anomaly_iqr'
WHERE nw_days(d.delivery_date)
ORDER BY d.delivery_date;

SELECT 6::COL;
SELECT 290::HEIGHT;
SELECT delivery_date ::XAXIS,
       price_changes ::BARCHART,
       'Day-over-day price changes — drops to 0 on 10 Oct stale re-send' ::TITLE
FROM nw_deliveries
WHERE nw_days(delivery_date) AND delivery_date > DATE '2026-09-11'
ORDER BY delivery_date;

SELECT 6::COL;
SELECT 290::HEIGHT;
SELECT failed_checks ::XAXIS,
       count(*) ::BARCHART,
       1 ::FLIP,
       'Today''s ON VIOLATION QUARANTINE breakdown (17 isolated rows)' ::TITLE
FROM nw_quarantine
GROUP BY failed_checks
ORDER BY count(*) DESC;

SELECT 12::COL;
SELECT 'none'::TOTALS;
SELECT 'Quarantined rows on 2026-10-15 (TABULAR CHECK ... ON VIOLATION QUARANTINE)' ::TITLE,
       sku AS "SKU" ::TABLE,
       category AS "Category",
       coalesce(ean::VARCHAR, '—') AS "EAN",
       unit_price AS "Price (€)" ::PLAIN,
       currency AS "Currency",
       failed_checks AS "Failed Rules" ::BADGE
FROM nw_quarantine
ORDER BY failed_checks, unit_price DESC, sku;

-- ── Tab 4: Full Contract Audit & Incident History ────────────────────────────
SELECT 'Contract Audit & History'::TAB;

SELECT 12::COL;
SELECT 'Status = fail, Status = warn'::FLAG;
SELECT 'none'::TOTALS;
SELECT 'Full data contract for ' || strftime(nw_day(), '%a %d %b %Y') ::TITLE,
       category AS "Category" ::TABLE,
       check_name AS "Check",
       severity AS "Severity",
       verdict AS "Status" ::BADGE,
       nw_fmt(check_type, value) AS "Measured",
       nw_fmt(check_type, lower_threshold) AS "Min",
       nw_fmt(check_type, CASE WHEN category = 'Completeness' AND check_type = 'null_rate' THEN nw_limit() ELSE upper_threshold END) AS "Max",
       check_type AS "Check Type"
FROM nw_eval
WHERE delivery_date = nw_day()
ORDER BY CASE verdict WHEN 'fail' THEN 0 WHEN 'warn' THEN 1 ELSE 2 END, severity, category, check_name;

SELECT 12::COL;
SELECT 'Blocking > 0'::FLAG;
SELECT 'none'::TOTALS;
SELECT 'All incident nights — click Judge to adapt the dashboard to that delivery' ::TITLE,
       strftime(v.delivery_date, '%a %d %b') AS "Delivery" ::TABLE,
       v.incident_label AS "Incident",
       v.gate_status AS "Gate" ::BADGE,
       v.release_action AS "Decide Action" ::BADGE,
       round(100.0 * v.release_confidence, 1) AS "Conf %" ::PLAIN,
       v.viz_focus AS "Viz Focus",
       v.blocking AS "Blocking" ::PLAIN,
       v.warnings AS "Warnings" ::PLAIN,
       '#Overview & Adaptive Spotlight?v.delivery=' || strftime(v.delivery_date, '%Y-%m-%d') AS "Judge" ::LINK
FROM nw_verdict v
WHERE v.incident_label <> 'Normal delivery'
ORDER BY v.delivery_date DESC;
