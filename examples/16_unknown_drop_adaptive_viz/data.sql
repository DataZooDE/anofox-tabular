-- Deterministic synthetic undocumented B2B product & leads drop (col_a..col_i, 200 rows)
-- plus 6-category canonical anchor catalogue for local Granite 278M kNN imputation.
--
-- Planted traps in raw_drop:
--   - Cryptic column names (col_a..col_i) with zero schema documentation
--   - 4 duplicate account IDs in col_a
--   - ~15% NULL / malformed emails in col_b
--   - ~12% NULL / malformed phones in col_c
--   - 18 live EU IBAN leaks + embedded emails/phones inside free-text notes (col_d)
--   - 18% NULL / 'UNKNOWN' missing product categories in col_f (imputable from col_e)
--   - ~13% NULL, negative, and extreme 30x-50x revenue outliers in col_g
--   - Extreme collinearity (r > 0.99) between col_g (annual revenue) and col_h (monthly run-rate)

CREATE OR REPLACE TABLE category_catalog (
    category_name VARCHAR PRIMARY KEY,
    anchor_desc   VARCHAR NOT NULL
);

INSERT INTO category_catalog VALUES
    ('Industrial Automation', 'PLC motion controller servo drive conveyor robotics factory automation 24V Ethernet'),
    ('Hydraulic Systems',     'Hydraulic pressure relief valve piston pump manifold cylinder hose DN25 PN40'),
    ('Precision Fasteners',   'Stainless steel hex bolt M10 M12 DIN 933 locknut washer threaded fastener A4'),
    ('Process Sensors',       'PT100 temperature transmitter pressure transducer ultrasonic flow sensor 4-20mA IO-Link'),
    ('Thermal Control',       'PID furnace temperature controller industrial chiller heat exchanger thermocouple'),
    ('Safety Valves',         'Spring-loaded pressure safety relief valve burst disc emergency shutoff valve PED');

CREATE OR REPLACE TABLE raw_drop AS
WITH base AS (
    SELECT
        i AS row_seq,
        CASE
            WHEN i = 197 THEN 1005
            WHEN i = 198 THEN 1022
            WHEN i = 199 THEN 1088
            WHEN i = 200 THEN 1140
            ELSE 1000 + i
        END AS col_a,
        (abs(hash('drop-' || i::VARCHAR || '-u1')) % 1000) / 1000.0 AS u1,
        (abs(hash('drop-' || i::VARCHAR || '-u2')) % 1000) / 1000.0 AS u2,
        (abs(hash('drop-' || i::VARCHAR || '-u3')) % 1000) / 1000.0 AS u3,
        CASE i % 6
            WHEN 0 THEN 'Industrial Automation'
            WHEN 1 THEN 'Hydraulic Systems'
            WHEN 2 THEN 'Precision Fasteners'
            WHEN 3 THEN 'Process Sensors'
            WHEN 4 THEN 'Thermal Control'
            ELSE        'Safety Valves'
        END AS true_category
    FROM range(1, 201) t(i)
),
enriched AS (
    SELECT
        row_seq,
        col_a,
        true_category,
        u1,
        u2,
        u3,
        -- col_b: contact email (~15% NULL or malformed)
        CASE
            WHEN row_seq IN (11, 27, 43, 59, 75, 91, 107, 123, 139, 155, 171, 187) THEN NULL
            WHEN row_seq IN (6, 21, 37, 52, 68, 84, 101, 117, 133, 149, 165, 181, 193, 196) THEN
                CASE WHEN row_seq % 2 = 0 THEN 'procurement_at_nordwerk.de' ELSE 'invalid-email@@' END
            ELSE 'buyer' || col_a::VARCHAR || '@' ||
                 CASE row_seq % 5
                     WHEN 0 THEN 'rheinmetall-demo.de'
                     WHEN 1 THEN 'alpenwerk-demo.at'
                     WHEN 2 THEN 'nordstahl-demo.de'
                     WHEN 3 THEN 'beneluxind-demo.nl'
                     ELSE        'suedtechnik-demo.de'
                 END
        END AS col_b,
        -- col_c: contact phone (~12% NULL or malformed)
        CASE
            WHEN row_seq IN (14, 34, 54, 74, 94, 114, 134, 154, 174, 194) THEN NULL
            WHEN row_seq IN (9, 29, 49, 69, 89, 109, 129, 149, 169, 189) THEN '000-not-a-phone'
            ELSE '+49 30 ' || (2000000 + row_seq * 7919)::VARCHAR
        END AS col_c,
        -- col_d: free-text deal note with 18 live valid IBAN leaks & contact snippets
        CASE
            WHEN row_seq IN (3, 15, 28, 41, 55, 67, 79, 92, 104, 116, 128, 140, 152, 164, 176, 188, 191, 195) THEN
                'Wire deposit to ' ||
                CASE row_seq % 3
                    WHEN 0 THEN 'DE89370400440532013000'
                    WHEN 1 THEN 'DE44500105175407324931'
                    ELSE        'AT611904300234573201'
                END || ' — confirm shipment with finance@client-demo.de'
            WHEN row_seq % 17 = 0 THEN
                'Direct callback +49 89 44129870 regarding Q3 framework delivery schedule'
            ELSE
                'Standard B2B renewal opportunity — technical specification approved by engineering'
        END AS col_d,
        -- col_e: rich EN/DE product description (always present for Granite kNN imputation)
        CASE true_category
            WHEN 'Industrial Automation' THEN
                CASE row_seq % 3
                    WHEN 0 THEN 'PLC conveyor motion controller 24V DC with EtherCAT interface'
                    WHEN 1 THEN 'Servo drive robotics automation module for assembly line'
                    ELSE        'SPS Steuerung 24V fuer Foerderband und Fabrikautomation'
                END
            WHEN 'Hydraulic Systems' THEN
                CASE row_seq % 3
                    WHEN 0 THEN 'Proportional hydraulic pressure relief valve DN25 PN40'
                    WHEN 1 THEN 'Axial piston hydraulic pump manifold assembly 250 bar'
                    ELSE        'Hydraulik-Druckbegrenzungsventil DN25 PN40 mit Zylinderanschluss'
                END
            WHEN 'Precision Fasteners' THEN
                CASE row_seq % 3
                    WHEN 0 THEN 'Stainless steel hex bolt assortment M10x40 A4 DIN 933'
                    WHEN 1 THEN 'Galvanized high-tensile M12 locknut and washer fastener kit'
                    ELSE        'Edelstahl-Sechskantschrauben M10 DIN 933 mit Sicherungsmutter A4'
                END
            WHEN 'Process Sensors' THEN
                CASE row_seq % 3
                    WHEN 0 THEN 'PT100 industrial temperature transmitter 4-20mA IO-Link'
                    WHEN 1 THEN 'Ultrasonic inline flow sensor and pressure transducer IP67'
                    ELSE        'Temperaturmessumformer PT100 4-20mA und Drucksensor fuer Prozessanlage'
                END
            WHEN 'Thermal Control' THEN
                CASE row_seq % 3
                    WHEN 0 THEN 'Dual-zone PID furnace temperature controller with thermocouple input'
                    WHEN 1 THEN 'Compact industrial process chiller and plate heat exchanger'
                    ELSE        'PID Ofen-Temperaturregler mit Thermoelement und Waermetauscher'
                END
            ELSE
                CASE row_seq % 3
                    WHEN 0 THEN 'Spring-loaded pressure safety relief valve PED certified PN40'
                    WHEN 1 THEN 'Emergency shutoff safety valve with calibrated rupture burst disc'
                    ELSE        'Federbelastetes Sicherheitsventil PN40 mit Berstscheibe nach PED'
                END
        END AS col_e,
        -- col_f: product category (~18% NULL or 'UNKNOWN' to impute via embeddings)
        CASE
            WHEN row_seq % 11 = 0 OR row_seq IN (4, 17, 31, 46, 62, 78, 95, 112, 127, 143, 159, 173, 185) THEN NULL
            WHEN row_seq IN (8, 38, 63, 98, 138, 168) THEN 'UNKNOWN'
            ELSE true_category
        END AS col_f,
        -- col_i: unit volume (5..85)
        (8 + ((row_seq * 13) % 72))::INTEGER AS col_i,
        -- Baseline clean annual revenue EUR by category + unit volume
        round(
            CASE true_category
                WHEN 'Industrial Automation' THEN 24000.0
                WHEN 'Hydraulic Systems'     THEN 18500.0
                WHEN 'Precision Fasteners'   THEN  7800.0
                WHEN 'Process Sensors'       THEN 13200.0
                WHEN 'Thermal Control'       THEN 21000.0
                ELSE                              15600.0
            END + ((row_seq * 13) % 72) * 260.0 + (u1 - 0.5) * 3200.0,
            2
        ) AS base_revenue
    FROM base
)
SELECT
    col_a,
    col_b,
    col_c,
    col_d,
    col_e,
    col_f,
    -- col_g: annual revenue EUR with NULLs, negative errors, and extreme 35x-50x outliers
    CASE
        WHEN row_seq IN (7, 23, 47, 71, 97, 121, 145, 167, 183, 192) THEN NULL
        WHEN row_seq IN (19, 64, 118, 162) THEN -round(1500.0 + u2 * 3000.0, 2)
        WHEN row_seq IN (12, 42, 82, 108, 136, 158, 178, 190) THEN round(base_revenue * (38.0 + u2 * 14.0), 2)
        ELSE base_revenue
    END AS col_g,
    -- col_h: collinear monthly run-rate (col_g / 12 + tiny noise -> Pearson r > 0.999)
    CASE
        WHEN row_seq IN (7, 23, 47, 71, 97, 121, 145, 167, 183, 192) THEN NULL
        WHEN row_seq IN (19, 64, 118, 162) THEN round((-1500.0 - u2 * 3000.0) / 12.0 + (u3 - 0.5) * 4.0, 2)
        WHEN row_seq IN (12, 42, 82, 108, 136, 158, 178, 190) THEN round((base_revenue * (38.0 + u2 * 14.0)) / 12.0 + (u3 - 0.5) * 25.0, 2)
        ELSE round(base_revenue / 12.0 + (u3 - 0.5) * 18.0, 2)
    END AS col_h,
    col_i
FROM enriched;
