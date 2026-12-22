-- Deterministic synthetic procurement dataset (6 suppliers x 30 PO lines = 180 lines)
-- covering 6 months (Jan-Jun 2026) with planted enterprise traps:
--   1. Lead-time drift: SUP-02 (RheinGuss Metallbau GmbH) drifts from ~13d to 20-22d after Apr furnace relining
--   2. Unit-price spikes: SUP-05 (AlpenHydraulik AG) bills +230-300% alloy surcharges on 6 May-Jun lines
--   3. Isolated data-entry typos: SUP-01 has 2 decimal-shift ERP import errors (142.00 vs 14.20 EUR)
--   4. Invalid supplier VAT IDs: SUP-04 (DE123456789) and SUP-06 (FR00999999999) fail checksum validation
--   5. Status contract drift: backorder_hold / disputed lines break rolling_values_in_set in May-Jun
--   6. Bilingual EN/DE PO notes & metric size traps (M10 vs M12 vs M16, DN25 vs DN40) for catalogue mapping

CREATE OR REPLACE TABLE suppliers (
    supplier_id      VARCHAR PRIMARY KEY,
    supplier_name    VARCHAR NOT NULL,
    country          VARCHAR NOT NULL,
    vat_id           VARCHAR NOT NULL,
    category_name    VARCHAR NOT NULL,
    promised_days    INTEGER NOT NULL,
    contract_price   DOUBLE  NOT NULL,
    expected_cat_id  VARCHAR NOT NULL
);

INSERT INTO suppliers VALUES
    ('SUP-01', 'NordStahl Precision GmbH',   'DE', 'DE136695976',    'Fasteners',  12,  14.20, 'CAT-M10'),
    ('SUP-02', 'RheinGuss Metallbau GmbH',   'DE', 'DE129274202',    'Castings',   14,  86.00, 'CAT-GJS'),
    ('SUP-03', 'Benelux Fasteners BV',       'NL', 'NL004495445B01', 'Fasteners',  10,  18.50, 'CAT-M12'),
    ('SUP-04', 'SuedAlu Komponenten GmbH',   'DE', 'DE123456789',    'Housings',   11,  64.00, 'CAT-ALU'),
    ('SUP-05', 'AlpenHydraulik AG',          'AT', 'ATU13585627',    'Hydraulics', 10,  48.00, 'CAT-HYD25'),
    ('SUP-06', 'Atelier Mecanique Lyon SAS', 'FR', 'FR00999999999',  'Valves',     15, 112.00, 'CAT-VLV16');

CREATE OR REPLACE TABLE po_catalogue (
    catalogue_id   VARCHAR PRIMARY KEY,
    category_name  VARCHAR NOT NULL,
    canonical_desc VARCHAR NOT NULL
);

INSERT INTO po_catalogue VALUES
    ('CAT-M10',   'Fasteners',  'Stainless steel hex bolt M10x40 A4 DIN 933'),
    ('CAT-M12',   'Fasteners',  'Galvanized steel hex bolt M12x50 grade 8.8'),
    ('CAT-GJS',   'Castings',   'Ductile iron pump casing EN-GJS-400 38 kg'),
    ('CAT-FLG',   'Castings',   'Cast iron flange housing DN80 PN16'),
    ('CAT-HYD25', 'Hydraulics', 'Hydraulic pressure relief valve DN25 PN40'),
    ('CAT-HYD40', 'Hydraulics', 'Hydraulic proportional check valve DN40 PN40'),
    ('CAT-ALU',   'Housings',   'Die-cast aluminum actuator housing 180 mm IP67'),
    ('CAT-BRK',   'Housings',   'CNC machined aluminum mounting bracket 120 mm'),
    ('CAT-VLV16', 'Valves',     'Industrial bronze ball valve DN32 PN16'),
    ('CAT-SEAL',  'Valves',     'EPDM high-pressure flange seal kit DN50');

CREATE OR REPLACE TABLE po_lines AS
WITH grid AS (
    SELECT
        s.*,
        g.seq,
        (abs(hash(s.supplier_id || '-' || g.seq::VARCHAR || '-seed42')) % 1000) / 1000.0 AS u1,
        (abs(hash(s.supplier_id || '-' || g.seq::VARCHAR || '-seed99')) % 1000) / 1000.0 AS u2,
        DATE '2026-01-05' + (g.seq * 5 + (abs(hash(s.supplier_id || g.seq::VARCHAR)) % 4))::INTEGER AS order_date
    FROM suppliers s
    CROSS JOIN range(0, 30) g(seq)
),
shaped AS (
    SELECT
        'PO-2026-' || lpad(((row_number() OVER (ORDER BY order_date, supplier_id, seq)))::VARCHAR, 4, '0') AS po_id,
        supplier_id,
        supplier_name,
        country,
        vat_id,
        category_name,
        promised_days,
        contract_price,
        expected_cat_id,
        seq,
        order_date,
        -- Deterministic scenario labels for planted traps
        CASE
            WHEN supplier_id = 'SUP-02' AND seq >= 16 THEN 'furnace_drift'
            WHEN supplier_id = 'SUP-05' AND seq IN (20, 22, 24, 26, 27, 29) THEN 'price_spike'
            WHEN supplier_id = 'SUP-01' AND seq IN (14, 25) THEN 'decimal_typo'
            WHEN supplier_id = 'SUP-03' AND seq IN (17, 23) THEN 'storm_delay'
            WHEN supplier_id = 'SUP-06' AND seq IN (19, 26) THEN 'rail_strike'
            WHEN supplier_id = 'SUP-04' AND seq IN (12, 18, 24, 28) THEN 'spec_mismatch'
            ELSE 'normal'
        END AS planted_scenario,
        u1,
        u2
    FROM grid
),
metrics AS (
    SELECT
        po_id,
        supplier_id,
        supplier_name,
        country,
        vat_id,
        category_name,
        promised_days,
        contract_price,
        expected_cat_id,
        seq,
        order_date,
        planted_scenario,
        -- Lead times in days (realistic jitter + SUP-02 structural furnace drift from ~13d to ~21d)
        CASE
            WHEN planted_scenario = 'furnace_drift' THEN
                round(17.5 + least(4.5, (seq - 16) * 0.35) + (u1 - 0.5) * 2.2, 1)
            WHEN supplier_id = 'SUP-02' THEN
                round(13.0 + (u1 - 0.5) * 1.8, 1)
            WHEN planted_scenario = 'storm_delay' THEN
                round(16.5 + u1 * 1.8, 1)
            WHEN planted_scenario = 'rail_strike' THEN
                round(20.0 + u1 * 1.5, 1)
            ELSE
                round(promised_days - 0.4 + (u1 - 0.45) * 2.4, 1)
        END AS lead_time_days,
        -- Order quantities by category
        CASE category_name
            WHEN 'Fasteners'  THEN 200 + (seq % 4) * 50
            WHEN 'Castings'   THEN 30  + (seq % 3) * 10
            WHEN 'Hydraulics' THEN 15  + (seq % 4) * 5
            WHEN 'Housings'   THEN 40  + (seq % 3) * 15
            ELSE                   12  + (seq % 4) * 4
        END AS qty,
        -- Unit prices (EUR) with SUP-05 surcharges & SUP-01 10x decimal typos
        CASE
            WHEN planted_scenario = 'price_spike' THEN
                round(contract_price * (3.15 + u2 * 0.85), 2)
            WHEN planted_scenario = 'decimal_typo' THEN
                round(contract_price * 10.0, 2)
            ELSE
                round(contract_price * (0.97 + u2 * 0.06), 2)
        END AS unit_price_eur,
        'EUR' AS currency
    FROM shaped
)
SELECT
    po_id,
    supplier_id,
    supplier_name,
    country,
    vat_id,
    category_name,
    order_date,
    (order_date + cast(round(lead_time_days) AS INTEGER)) AS receipt_date,
    promised_days,
    lead_time_days,
    round(lead_time_days - promised_days, 1) AS days_late,
    qty,
    unit_price_eur,
    contract_price AS contract_price_eur,
    currency,
    -- Line status: May-Jun backorder_hold & disputed trigger rolling_values_in_set_events
    CASE
        WHEN planted_scenario = 'price_spike' THEN 'disputed'
        WHEN planted_scenario = 'furnace_drift' AND seq >= 21 THEN 'backorder_hold'
        WHEN planted_scenario = 'spec_mismatch' AND seq >= 24 THEN 'spec_hold'
        WHEN seq % 3 = 0 THEN 'closed'
        ELSE 'received'
    END AS line_status,
    -- Item description fed to TABULAR MAP ... TO CATALOGUE (with numeric size traps)
    CASE
        WHEN planted_scenario = 'spec_mismatch' AND seq % 2 = 0 THEN
            'Unlisted custom titanium flange 940 mm PN100 oversize spec'
        WHEN planted_scenario = 'spec_mismatch' THEN
            'Wrong metric hex bolt M24x160 brass custom drawing rev-9'
        WHEN supplier_id = 'SUP-01' THEN
            CASE WHEN seq % 2 = 0 THEN 'Edelstahl-Schrauben M10x40 A4 DIN 933'
                 ELSE 'Stainless hex bolts M10x40 A4' END
        WHEN supplier_id = 'SUP-02' THEN
            CASE WHEN seq % 2 = 0 THEN 'Pumpengehaeuse Gusseisen EN-GJS-400 38 kg'
                 ELSE 'Ductile iron pump casing EN-GJS-400 38 kg' END
        WHEN supplier_id = 'SUP-03' THEN
            'Galvanized steel hex bolts M12x50 8.8'
        WHEN supplier_id = 'SUP-04' THEN
            CASE WHEN seq % 2 = 0 THEN 'Aluminium-Stellantriebsgehaeuse 180 mm IP67'
                 ELSE 'Die-cast aluminum actuator housing 180 mm IP67' END
        WHEN supplier_id = 'SUP-05' THEN
            CASE WHEN seq % 2 = 0 THEN 'Druckbegrenzungsventil DN25 PN40 Hydraulik'
                 ELSE 'Hydraulic pressure relief valve DN25 PN40' END
        ELSE
            'Industrial bronze ball valve DN32 PN16'
    END AS item_text,
    -- Bilingual EN/DE free-text PO remarks hiding root causes & structured spans
    CASE planted_scenario
        WHEN 'furnace_drift' THEN
            CASE WHEN seq % 2 = 0 THEN
                qty::VARCHAR || ' Stk. Pumpengehaeuse EN-GJS-400, Lieferzeit ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
                ' Tage, ' || replace(printf('%.2f', unit_price_eur), '.', ',') ||
                ' EUR — Ofenzustellung Werk 2 (Linie B ausgefallen), nachhaltiger Kapazitaetsengpass in der Giesserei'
            ELSE
                qty::VARCHAR || ' pcs ductile iron pump casing EN-GJS-400, lead time ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
                ' days, ' || printf('%.2f', unit_price_eur) ||
                ' EUR — Foundry furnace relining cut plant capacity by 45%, structural production bottleneck through Q3'
            END
        WHEN 'price_spike' THEN
            CASE WHEN seq % 2 = 0 THEN
                qty::VARCHAR || ' Stk. Druckbegrenzungsventil DN25 PN40, ' || replace(printf('%.2f', unit_price_eur), '.', ',') ||
                ' EUR — Unangekuendigter Legierungszuschlag +250% auf Rechnung, Einkauf widerspricht Preiserhoehung'
            ELSE
                qty::VARCHAR || ' pcs hydraulic pressure relief valve DN25 PN40, ' || printf('%.2f', unit_price_eur) ||
                ' EUR — Unapproved alloy surcharge billed above frame contract rate, commercial invoice dispute opened'
            END
        WHEN 'decimal_typo' THEN
            qty::VARCHAR || ' Stk. Edelstahl-Schrauben M10x40 A4, Lieferzeit ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
            ' Tage, ' || replace(printf('%.2f', unit_price_eur), '.', ',') ||
            ' EUR — Honest clerical ERP data-entry typo (Kommastelle beim Tippen verrutscht); no dispute, supplier already issued credit note to clear automatically'
        WHEN 'storm_delay' THEN
            qty::VARCHAR || ' pcs hex bolts M12x50 grade 8.8, lead time ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
            ' days, ' || printf('%.2f', unit_price_eur) ||
            ' EUR — Severe North Sea storm closed Rotterdam ferry terminal for 5 days, external force majeure notice filed'
        WHEN 'rail_strike' THEN
            qty::VARCHAR || ' pcs bronze ball valve DN32 PN16, lead time ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
            ' days, ' || printf('%.2f', unit_price_eur) ||
            ' EUR — National French rail freight strike halted transit corridor, external force majeure carrier certificate attached'
        WHEN 'spec_mismatch' THEN
            qty::VARCHAR || ' Stk. falsche Artikelnummer im ERP erfasst (Abmessung M24 statt M10 — Eingabefehler bei Bestellung), Lieferzeit ' ||
            cast(round(lead_time_days) AS INTEGER)::VARCHAR || ' Tage, ' || replace(printf('%.2f', unit_price_eur), '.', ',') ||
            ' EUR — Clerical data-entry typo on SKU dimension code; warehouse logged spec mismatch and re-mapped line'
        ELSE
            CASE WHEN seq % 2 = 0 THEN
                qty::VARCHAR || ' Stk. ' || category_name || ', Lieferzeit ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
                ' Tage, ' || replace(printf('%.2f', unit_price_eur), '.', ',') || ' EUR — Standardlieferung ohne Beanstandung'
            ELSE
                qty::VARCHAR || ' pcs ' || category_name || ', lead time ' || cast(round(lead_time_days) AS INTEGER)::VARCHAR ||
                ' days, ' || printf('%.2f', unit_price_eur) || ' EUR — Standard receipt within contract terms'
            END
    END AS po_note,
    expected_cat_id,
    planted_scenario
FROM metrics
ORDER BY order_date, po_id;
