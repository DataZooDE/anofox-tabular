-- Grünwerk Garden & Workshop Supply — CRM Deduplication & Bilingual C-Parts Catalogue
-- Deterministic synthetic dataset (~220 CRM records across Webshop / ERP / Loyalty +
-- 25 canonical EN/DE industrial C-parts + 45 messy multilingual spare-part requests).
--
-- Planted MDM & catalogue traps:
--   1. Cross-system formatting drift: ERP ALL-CAPS surnames & "Str." & "030/..." phones &
--      spaced VAT IDs ("DE 123 456 789"); Loyalty umlaut/ß transliteration ("Mueller",
--      "Strasse") & missing emails on ~50% of cards; Webshop duplicate signups.
--   2. Household lookalikes (14 pairs): different first name & email, SAME surname, street,
--      postcode, and landline phone — 5 of them have a Loyalty card with NULL email,
--      creating classic transitive chaining risk if the threshold is set too low.
--   3. Dirty source keys: broken VAT checksums in ERP, comma-typos in Webshop emails
--      ("gmail,com"), and truncated/invalid phones across systems.
--   4. C-parts specification traps: EN/DE synonyms, decimal commas ("2,50 kW"), spacing
--      variants ("M 8 x 25"), "hex blot" typo, missing-length ambiguity ("M8 stainless hex
--      bolt" sitting between M8x25 and M8x30), and 3 out-of-catalogue specialty requests.

CREATE OR REPLACE MACRO gw_unif(a, b, c) AS
    ((hash(md5(concat_ws('|', a, b, c))) >> 11)::DOUBLE + 0.5) / 9007199254740992.0;

CREATE OR REPLACE MACRO gw_pick(xs, u, skew) AS
    xs[1 + floor(len(xs) * pow(u, skew))::INTEGER];

CREATE OR REPLACE MACRO gw_typo(s, u) AS
    CASE WHEN length(s) < 4 THEN s ELSE
        left(s, 1 + floor((length(s) - 2) * u)::INTEGER)
        || substr(s, 3 + floor((length(s) - 2) * u)::INTEGER, 1)
        || substr(s, 2 + floor((length(s) - 2) * u)::INTEGER, 1)
        || substr(s, 4 + floor((length(s) - 2) * u)::INTEGER)
    END;

CREATE OR REPLACE MACRO gw_translit(s) AS
    replace(replace(replace(replace(replace(replace(replace(replace(
        s, 'ä', 'ae'), 'ö', 'oe'), 'ü', 'ue'), 'Ä', 'Ae'), 'Ö', 'Oe'), 'Ü', 'Ue'), 'ß', 'ss'), 'ı', 'i');

-- ── Part A: CRM Customer Entities & 3-System Records (~220 rows) ─────────────
CREATE OR REPLACE TABLE gw_entities AS
WITH cities(c, city, postcode, area, sub_len) AS (VALUES
    (1, 'Berlin',            '10115', '30',  8),
    (2, 'Hamburg',           '20095', '40',  8),
    (3, 'München',           '80331', '89',  8),
    (4, 'Leipzig',           '04109', '341', 7),
    (5, 'Stuttgart',         '70173', '711', 7),
    (6, 'Frankfurt am Main', '60311', '69',  8)
),
base AS (
    SELECT e,
           e % 5 = 0 AS is_business,
           gw_pick(['Thomas', 'Anna', 'Michael', 'Julia', 'Stefan', 'Laura', 'Andreas', 'Sarah',
                    'Markus', 'Katharina', 'Jürgen', 'Sabine', 'Jörg', 'Birgit', 'Matthias',
                    'Claudia', 'Frank', 'Monika', 'Lukas', 'Lena'],
                   gw_unif('e', e, 'fn'), 1.3) AS first_name,
           gw_pick(['Müller', 'Schmidt', 'Schneider', 'Fischer', 'Weber', 'Meyer', 'Wagner',
                    'Becker', 'Schulz', 'Hoffmann', 'Schäfer', 'Koch', 'Bauer', 'Richter',
                    'Schröder', 'Krüger', 'Weiß', 'Köhler', 'Jäger', 'Braun'],
                   gw_unif('e', e, 'ln'), 1.2) AS last_name,
           1 + ((e - 1) % 6) AS c,
           gw_pick(['Hauptstraße', 'Gartenstraße', 'Bahnhofstraße', 'Schillerstraße',
                    'Goethestraße', 'Lindenstraße', 'Bergstraße', 'Kirchstraße',
                    'Waldstraße', 'Rosenweg', 'Birkenweg', 'Mühlenweg'],
                   gw_unif('e', e, 'st'), 1.0) AS street_name,
           1 + floor(90 * gw_unif('e', e, 'no'))::INTEGER AS house_no,
           CASE WHEN e <= 18 THEN false ELSE gw_unif('e', e, 'mob') < 0.42 END AS mobile
    FROM range(1, 121) t(e)
),
-- 14 household partners sharing surname, street, postcode & landline (different first name)
households AS (
    SELECT 120 + row_number() OVER (ORDER BY e) AS e,
           false AS is_business,
           CASE first_name
               WHEN 'Thomas' THEN 'Sabine'
               WHEN 'Anna' THEN 'Markus'
               WHEN 'Michael' THEN 'Claudia'
               WHEN 'Julia' THEN 'Stefan'
               WHEN 'Stefan' THEN 'Petra'
               WHEN 'Laura' THEN 'Frank'
               WHEN 'Andreas' THEN 'Birgit'
               ELSE 'Monika'
           END AS first_name,
           last_name,
           c,
           street_name,
           house_no,
           false AS mobile,
           e AS household_of
    FROM base
    WHERE NOT is_business AND NOT mobile AND e <= 18
    LIMIT 14
),
people AS (
    SELECT *, NULL::BIGINT AS household_of FROM base
    UNION ALL
    SELECT * FROM households
),
-- Valid German VAT IDs for businesses (verified via anofox-tabular vat_is_valid)
vat_valid AS (
    SELECT p.e, min(cand) AS vat_id
    FROM people p,
         LATERAL (
             SELECT 'DE' || lpad((11000000 + floor(85000000 * gw_unif('vat', p.e, 'n')))::BIGINT::VARCHAR, 8, '0')
                    || d::VARCHAR AS cand
             FROM range(0, 10) r(d)
         ) x
    WHERE p.is_business AND vat_is_valid(cand)
    GROUP BY p.e
)
SELECT * REPLACE (
           CASE WHEN row_number() OVER (PARTITION BY email ORDER BY entity_id) = 1 THEN email
                ELSE replace(email, '@', row_number() OVER (PARTITION BY email ORDER BY entity_id)::VARCHAR || '@')
           END AS email
       )
FROM (
    SELECT p.e AS entity_id,
           p.is_business,
           p.household_of,
           p.first_name,
           p.last_name,
           CASE WHEN p.is_business
                THEN gw_pick(['Gartenbau ', 'Landschaftsbau ', 'Baumschule ', 'Forsttechnik '],
                             gw_unif('e', p.e, 'co'), 1.0)
                     || p.last_name
                     || gw_pick([' GmbH', ' GmbH & Co. KG', ' e.K.'], gw_unif('e', p.e, 'lf'), 1.0)
           END AS company,
           ct.city,
           lpad((ct.postcode::INTEGER + 2 * floor(6 * gw_unif('e', coalesce(p.household_of, p.e), 'pc')))::INTEGER::VARCHAR, 5, '0') AS postcode,
           p.street_name,
           p.house_no,
           CASE
               WHEN p.mobile THEN
                   gw_pick(['151', '160', '171', '176'], gw_unif('e', p.e, 'mp'), 1.0)
                   || (20000000 + floor(75000000 * gw_unif('e', p.e, 'mn')))::BIGINT::VARCHAR
               ELSE
                   ct.area || CASE ct.sub_len
                       WHEN 8 THEN (21000000 + floor(74000000 * gw_unif('e', coalesce(p.household_of, p.e), 'ln#')))::BIGINT::VARCHAR
                       ELSE (2100000 + floor(7400000 * gw_unif('e', coalesce(p.household_of, p.e), 'ln#')))::BIGINT::VARCHAR
                   END
           END AS phone_national,
           CASE
               WHEN p.is_business THEN
                   'info@' || lower(gw_translit(p.last_name)) || '-'
                   || gw_pick(['garten', 'gruen', 'pflanzen'], gw_unif('e', p.e, 'dom'), 1.0)
                   || '-' || lower(gw_translit(left(ct.city, 3))) || '.de'
               ELSE
                   lower(gw_translit(p.first_name)) || '.' || lower(gw_translit(p.last_name))
                   || CASE WHEN gw_unif('e', p.e, 'num') < 0.35
                           THEN (1968 + floor(34 * gw_unif('e', p.e, 'yr')))::INTEGER::VARCHAR
                           ELSE '' END
                   || '@' || gw_pick(['gmail.com', 'web.de', 'gmx.de', 't-online.de', 'posteo.de'],
                                     gw_unif('e', p.e, 'prov'), 1.2)
           END AS email,
           v.vat_id
    FROM people p
    JOIN cities ct USING (c)
    LEFT JOIN vat_valid v USING (e)
);

-- Build ~220 CRM records across Webshop, ERP, and Loyalty with realistic source quirks
CREATE OR REPLACE TABLE gw_records_raw AS
WITH presence AS (
    SELECT e.*, s.source, s.k
    FROM gw_entities e,
         (VALUES ('webshop', 1), ('webshop', 2), ('erp', 1), ('loyalty', 1)) s(source, k)
    WHERE CASE s.source || s.k
              -- Webshop holds ~78% of entities (including all household partners so lookalikes collide)
              WHEN 'webshop1' THEN e.household_of IS NOT NULL OR e.entity_id <= 18
                                   OR gw_unif('in', e.entity_id, 'w1') < 0.72
                                   OR (NOT e.is_business AND gw_unif('in', e.entity_id, 'l1') >= 0.45)
              -- 9 duplicate webshop signups
              WHEN 'webshop2' THEN e.entity_id IN (3, 19, 27, 42, 58, 71, 88, 102, 114)
              -- ERP holds all businesses plus ~12% private accounts
              WHEN 'erp1'     THEN e.is_business OR (e.entity_id <= 110 AND e.entity_id % 9 = 0)
              -- Loyalty holds ~52% of private accounts + household partners (chaining risk!)
              ELSE (NOT e.is_business) AND (e.household_of IS NOT NULL OR e.entity_id <= 14 OR gw_unif('in', e.entity_id, 'l1') < 0.48)
          END
),
noisy AS (
    SELECT p.*,
           md5(p.entity_id::VARCHAR || '|' || p.source || '|' || p.k::VARCHAR) AS rk,
           gw_unif('r', p.entity_id, p.source || p.k || 'typo') AS u_typo,
           gw_unif('r', p.entity_id, p.source || p.k || 'mail') AS u_mail
    FROM presence p
)
SELECT CASE source WHEN 'webshop' THEN 'W' WHEN 'erp' THEN 'E' ELSE 'L' END
           || '-' || lpad((1000 + row_number() OVER (PARTITION BY source ORDER BY entity_id, k))::VARCHAR, 4, '0') AS record_id,
       source,
       entity_id,
       CASE source
           WHEN 'loyalty' THEN gw_translit(first_name)
           ELSE first_name
       END AS first_name,
       CASE
           WHEN u_typo < 0.08 AND household_of IS NULL THEN gw_typo(ln_fmt, gw_unif('ty', entity_id, rk))
           ELSE ln_fmt
       END AS last_name,
       company,
       CASE
           WHEN source = 'erp' THEN replace(street_full, 'straße', 'str.')
           WHEN source = 'loyalty' THEN gw_translit(street_full)
           ELSE street_full
       END AS street,
       postcode,
       city,
       -- Phone formatting per system + 5 deliberately malformed phones for hygiene auditing
       CASE
           WHEN source = 'erp' AND entity_id IN (10, 45, 90) THEN '+49 000 123'  -- invalid area code
           WHEN source = 'loyalty' AND entity_id IN (17, 29, 63) THEN '000-INVALID'
           WHEN household_of IS NULL AND entity_id > 18 AND gw_unif('ph', entity_id, rk) < CASE source WHEN 'webshop' THEN 0.16 WHEN 'erp' THEN 0.04 ELSE 0.22 END THEN NULL
           WHEN source = 'webshop' THEN '+49 ' || regexp_replace(phone_national, '^(1[5-7][0-9]|30|40|89|69|341|711)', '\1 ')
           WHEN source = 'erp'     THEN '0' || regexp_replace(phone_national, '^(1[5-7][0-9]|30|40|89|69|341|711)', '\1/')
           ELSE '(0' || regexp_replace(phone_national, '^(1[5-7][0-9]|30|40|89|69|341|711)(\d{4})', '\1) \2 ')
       END AS phone,
       -- Email formatting per system + 5 malformed emails + missing loyalty emails (chaining trap!)
       CASE
           WHEN source = 'loyalty' AND (household_of IS NOT NULL OR u_mail < 0.55) THEN NULL
           WHEN source = 'webshop' AND k = 1 AND entity_id IN (22, 48, 83, 107) THEN regexp_replace(email, '\.([a-z]+)$', ',\1')
           WHEN source = 'erp' AND entity_id = 35 THEN 'broken-erp-email'
           WHEN source = 'webshop' AND k = 2 THEN replace(email, '@', '.shop@')
           WHEN source = 'erp' THEN upper(left(email, 1)) || substr(email, 2)
           ELSE email
       END AS email,
       -- VAT formatting per system + 4 broken checksums in ERP
       CASE
           WHEN vat_id IS NULL THEN NULL
           WHEN source <> 'erp' AND gw_unif('vt', entity_id, rk) < 0.45 THEN NULL
           WHEN source = 'erp' AND entity_id IN (20, 55, 85, 115) THEN 'DE 000 123 456'  -- invalid check digit
           WHEN source = 'erp' THEN 'DE ' || substr(vat_id, 3, 3) || ' ' || substr(vat_id, 6, 3) || ' ' || substr(vat_id, 9, 3)
           ELSE lower(vat_id)
       END AS vat_id
FROM (
    SELECT *,
           CASE source
               WHEN 'erp' THEN upper(last_name)
               WHEN 'loyalty' THEN gw_translit(last_name)
               ELSE last_name
           END AS ln_fmt,
           street_name || ' ' || house_no::VARCHAR AS street_full
    FROM noisy
) t;

-- ── Part B: Bilingual EN/DE Industrial C-Parts Catalogue (25 canonical parts) ─
CREATE OR REPLACE TABLE gw_catalogue (
    part_id VARCHAR,
    category VARCHAR,
    canonical_en VARCHAR,
    canonical_de VARCHAR,
    std_unit_price_eur DOUBLE
);
INSERT INTO gw_catalogue VALUES
    ('CP-001', 'Fasteners',  'Hexagon bolt M8x25 stainless steel A2 DIN 933 ISO 4017',          'Sechskantschraube M8x25 Edelstahl A2 DIN 933 ISO 4017',        0.14),
    ('CP-002', 'Fasteners',  'Hexagon bolt M8x30 stainless steel A2 DIN 933 ISO 4017',          'Sechskantschraube M8x30 Edelstahl A2 DIN 933 ISO 4017',        0.16),
    ('CP-003', 'Fasteners',  'Hexagon bolt M10x40 stainless steel A4 DIN 933 ISO 4017',         'Sechskantschraube M10x40 Edelstahl A4 DIN 933 ISO 4017',       0.29),
    ('CP-004', 'Fasteners',  'Hexagon bolt M12x50 galvanized steel 8.8 DIN 931 ISO 4014',       'Sechskantschraube M12x50 verzinkt 8.8 DIN 931 ISO 4014',       0.38),
    ('CP-005', 'Fasteners',  'Hexagon nut M8 stainless steel A2 DIN 934 ISO 4032',              'Sechskantmutter M8 Edelstahl A2 DIN 934 ISO 4032',             0.05),
    ('CP-006', 'Fasteners',  'Hexagon nut M10 stainless steel A4 DIN 934 ISO 4032',             'Sechskantmutter M10 Edelstahl A4 DIN 934 ISO 4032',            0.09),
    ('CP-007', 'Fasteners',  'Flat washer M8 8.4x16x1.6 mm stainless steel A2 DIN 125',         'Unterlegscheibe M8 8,4x16x1,6 mm Edelstahl A2 DIN 125',        0.03),
    ('CP-008', 'Fasteners',  'Flat washer M10 10.5x20x2.0 mm stainless steel A4 DIN 125',       'Unterlegscheibe M10 10,5x20x2,0 mm Edelstahl A4 DIN 125',      0.05),
    ('CP-009', 'Bearings',   'Deep groove ball bearing 6204-2RS 20x47x14 mm',                   'Rillenkugellager 6204-2RS 20x47x14 mm',                        4.80),
    ('CP-010', 'Bearings',   'Deep groove ball bearing 6205-2RS 25x52x15 mm',                   'Rillenkugellager 6205-2RS 25x52x15 mm',                        5.90),
    ('CP-011', 'Bearings',   'Tapered roller bearing 30205 25x52x16.25 mm',                     'Kegelrollenlager 30205 25x52x16,25 mm',                        9.40),
    ('CP-012', 'Seals',      'Radial shaft seal 35x52x7 mm FKM fluoroelastomer',                'Wellendichtring 35x52x7 mm FKM Fluorkautschuk',                6.20),
    ('CP-013', 'Seals',      'Radial shaft seal 40x62x8 mm NBR nitrile rubber',                 'Wellendichtring 40x62x8 mm NBR Nitrilkautschuk',               4.10),
    ('CP-014', 'Seals',      'O-ring seal 45x3.5 mm EPDM peroxide cured',                       'O-Ring Dichtung 45x3,5 mm EPDM peroxidisch vernetzt',          1.25),
    ('CP-015', 'Pumps',      'Centrifugal irrigation pump DN50 PN16 200 mm 1.4404 EPDM',        'Kreiselpumpe Bewässerung DN50 PN16 200 mm 1.4404 EPDM',      485.00),
    ('CP-016', 'Pumps',      'Centrifugal irrigation pump DN65 PN16 250 mm 1.4404 EPDM',        'Kreiselpumpe Bewässerung DN65 PN16 250 mm 1.4404 EPDM',      640.00),
    ('CP-017', 'Valves',     'Solenoid valve 2/2 way G1/2 brass 24VDC NC',                      'Magnetventil 2/2-Wege G1/2 Messing 24VDC stromlos geschlossen', 54.00),
    ('CP-018', 'Valves',     'Solenoid valve 2/2 way G1/2 brass 230VAC NC',                     'Magnetventil 2/2-Wege G1/2 Messing 230VAC stromlos geschlossen', 58.00),
    ('CP-019', 'Valves',     'Ball valve DN25 PN40 stainless steel 1.4408 full bore',           'Kugelhahn DN25 PN40 Edelstahl 1.4408 voller Durchgang',       36.50),
    ('CP-020', 'Motors',     'Three-phase induction motor 2.5 kW 400V 50Hz IE3 4-pole',         'Drehstrommotor Asynchronmotor 2,5 kW 400V 50Hz IE3 4-polig', 310.00),
    ('CP-021', 'Motors',     'Three-phase induction motor 5.5 kW 400V 50Hz IE3 4-pole',         'Drehstrommotor Asynchronmotor 5,5 kW 400V 50Hz IE3 4-polig', 520.00),
    ('CP-022', 'Hydraulics', 'Hydraulic hose assembly DN12 2SN 1500 mm 275 bar',                'Hydraulikschlauchleitung DN12 2SN 1500 mm 275 bar',           28.90),
    ('CP-023', 'Hydraulics', 'Quick release coupling G3/4 brass irrigation 16 bar',             'Schnellkupplung G3/4 Messing Bewässerung 16 bar',             14.20),
    ('CP-024', 'Belts',      'Classic V-belt SPA 1250 Lw 13x10 mm',                             'Schmalkeilriemen SPA 1250 Lw 13x10 mm',                       11.80),
    ('CP-025', 'Belts',      'Classic V-belt SPB 1600 Lw 16.3x13 mm',                           'Schmalkeilriemen SPB 1600 Lw 16,3x13 mm',                     16.40);

CREATE OR REPLACE VIEW gw_catalogue_bilingual AS
SELECT part_id,
       category,
       std_unit_price_eur,
       concat_ws(' | ', canonical_en, canonical_de) AS canonical_desc
FROM gw_catalogue;

-- 45 realistic bilingual EN/DE spare-part requests (clean, noisy, ambiguous missing-length, out-of-catalogue)
CREATE OR REPLACE TABLE gw_part_requests (
    request_id VARCHAR,
    plant VARCHAR,
    language VARCHAR,
    raw_description VARCHAR,
    expected_part_id VARCHAR,
    trap_type VARCHAR
);
INSERT INTO gw_part_requests VALUES
    ('REQ-01', 'Werk Berlin',    'DE', 'Sechskantschraube M 8 x 25 mm A2 DIN 933',                      'CP-001', 'spacing_variant'),
    ('REQ-02', 'Werk Berlin',    'EN', 'Hex blot M8x25 stainless A2 ISO 4017',                          'CP-001', 'typo_and_iso_synonym'),
    ('REQ-03', 'Werk Hamburg',   'DE', 'Sechskantschraube M8x30 Edelstahl A2 DIN933',                   'CP-002', 'clean_de'),
    ('REQ-04', 'Werk München',   'EN', 'M8 x 30 mm hexagon head bolt A2 ISO 4017',                      'CP-002', 'clean_en'),
    ('REQ-05', 'Werk Stuttgart', 'DE', 'Schraube M10 x 40 A4 säurefest DIN 933',                        'CP-003', 'clean_de'),
    ('REQ-06', 'Werk Leipzig',   'EN', 'Stainless A4 hex bolt M10x40 ISO 4017',                         'CP-003', 'clean_en'),
    ('REQ-07', 'Werk Berlin',    'DE', 'Sechskantschraube M12 x 50 8.8 verzinkt DIN 931',               'CP-004', 'clean_de'),
    ('REQ-08', 'Werk Frankfurt', 'EN', 'Galvanized steel bolt M12x50 grade 8.8 ISO 4014',               'CP-004', 'clean_en'),
    ('REQ-09', 'Werk Hamburg',   'DE', 'Sechskantmutter M8 A2 Edelstahl DIN 934',                       'CP-005', 'clean_de'),
    ('REQ-10', 'Werk München',   'EN', 'Hex nut M8 stainless steel A2 ISO 4032',                        'CP-005', 'clean_en'),
    ('REQ-11', 'Werk Stuttgart', 'DE', 'Mutter M10 A4 DIN 934 Edelstahl',                               'CP-006', 'clean_de'),
    ('REQ-12', 'Werk Berlin',    'EN', 'M10 hexagon nut A4 ISO 4032',                                   'CP-006', 'clean_en'),
    ('REQ-13', 'Werk Leipzig',   'DE', 'Unterlegscheibe M8 8,4 x 16 x 1,6 mm A2 DIN 125',               'CP-007', 'decimal_comma'),
    ('REQ-14', 'Werk Hamburg',   'EN', 'Flat washer M8 8.4x16x1.6 stainless A2 DIN125',                 'CP-007', 'clean_en'),
    ('REQ-15', 'Werk München',   'DE', 'Beilagscheibe M10 10,5x20x2,0 A4 DIN 125',                      'CP-008', 'regional_synonym'),
    ('REQ-16', 'Werk Stuttgart', 'DE', 'Rillenkugellager 6204 2RS 20x47x14',                            'CP-009', 'clean_de'),
    ('REQ-17', 'Werk Berlin',    'EN', 'Deep groove bearing 6204-2RS 20x47x14 mm',                      'CP-009', 'clean_en'),
    ('REQ-18', 'Werk Frankfurt', 'DE', 'Kugellager 6205-2RS 25x52x15 mm abgedichtet',                   'CP-010', 'clean_de'),
    ('REQ-19', 'Werk Hamburg',   'EN', 'Ball bearing 6205-2RS 25 x 52 x 15 mm',                         'CP-010', 'spacing_variant'),
    ('REQ-20', 'Werk Leipzig',   'DE', 'Kegelrollenlager 30205 25x52x16,25 mm',                         'CP-011', 'decimal_comma'),
    ('REQ-21', 'Werk München',   'EN', 'Tapered bearing 30205 25x52x16.25',                             'CP-011', 'clean_en'),
    ('REQ-22', 'Werk Stuttgart', 'DE', 'Simmerring Wellendichtring 35x52x7 FKM Viton',                  'CP-012', 'brand_synonym'),
    ('REQ-23', 'Werk Berlin',    'EN', 'Shaft oil seal 35x52x7 mm FKM elastomer',                       'CP-012', 'clean_en'),
    ('REQ-24', 'Werk Hamburg',   'DE', 'Wellendichtring 40x62x8 mm NBR',                                'CP-013', 'clean_de'),
    ('REQ-25', 'Werk Frankfurt', 'EN', 'Radial seal 40x62x8 nitrile NBR',                               'CP-013', 'clean_en'),
    ('REQ-26', 'Werk Leipzig',   'DE', 'O-Ring 45 x 3,5 mm EPDM Dichtung',                              'CP-014', 'decimal_comma'),
    ('REQ-27', 'Werk München',   'EN', 'EPDM O-ring 45x3.5 mm peroxide',                                'CP-014', 'clean_en'),
    ('REQ-28', 'Werk Stuttgart', 'DE', 'Kreiselpumpe DN50 PN16 200mm 1.4404 EPDM',                      'CP-015', 'clean_de'),
    ('REQ-29', 'Werk Berlin',    'EN', 'Irrigation centrifugal pump DN50 PN16 200 mm 1.4404 EPDM',      'CP-015', 'clean_en'),
    ('REQ-30', 'Werk Hamburg',   'DE', 'Kreiselpumpe DN65 PN16 250 mm Edelstahl 1.4404 EPDM',           'CP-016', 'clean_de'),
    ('REQ-31', 'Werk Frankfurt', 'DE', 'Magnetventil 2/2 G1/2 Messing 24 VDC NC',                       'CP-017', 'voltage_variant'),
    ('REQ-32', 'Werk Leipzig',   'EN', '2/2-way brass solenoid valve G1/2 24VDC normally closed',       'CP-017', 'clean_en'),
    ('REQ-33', 'Werk München',   'DE', 'Magnetventil 2/2-Wege G1/2 Messing 230 VAC stromlos zu',        'CP-018', 'voltage_variant'),
    ('REQ-34', 'Werk Stuttgart', 'DE', 'Kugelhahn DN25 PN40 Edelstahl 1.4408 voller Durchgang',         'CP-019', 'clean_de'),
    ('REQ-35', 'Werk Berlin',    'DE', 'Drehstrommotor 2,50 kW 400 V 50 Hz IE3 4-polig',                'CP-020', 'decimal_comma'),
    ('REQ-36', 'Werk Hamburg',   'EN', 'Induction motor 2.5 kW 400V 50Hz IE3 4 pole',                   'CP-020', 'clean_en'),
    ('REQ-37', 'Werk Frankfurt', 'DE', 'Asynchronmotor 5,5 kW 400V 50Hz IE3 4-polig',                   'CP-021', 'decimal_comma'),
    ('REQ-38', 'Werk Leipzig',   'DE', 'Hydraulikschlauch DN12 2SN 1500 mm 275 bar',                    'CP-022', 'clean_de'),
    ('REQ-39', 'Werk München',   'EN', 'Brass quick coupling G3/4 16 bar irrigation',                   'CP-023', 'clean_en'),
    ('REQ-40', 'Werk Stuttgart', 'DE', 'Keilriemen SPA 1250 Lw 13x10 mm',                               'CP-024', 'clean_de'),
    ('REQ-41', 'Werk Berlin',    'EN', 'V-belt SPB 1600 Lw 16.3x13 mm',                                 'CP-025', 'clean_en'),
    -- Ambiguous / missing-dimension traps (narrow margin between twin catalogue items!)
    ('REQ-42', 'Werk Hamburg',   'DE', 'Sechskantschraube M8 Edelstahl A2 DIN 933 (Länge fehlt)',       NULL,     'missing_length_trap'),
    ('REQ-43', 'Werk München',   'EN', 'Three-phase induction motor 400V 50Hz IE3 4-pole (kW missing)', NULL,     'missing_power_trap'),
    -- Out-of-catalogue specialty items (not in canonical catalogue -> low score)
    ('REQ-44', 'Werk Frankfurt', 'DE', 'Solar-Wetterstation LoRaWAN IP67 mit Regensensor',              NULL,     'out_of_catalogue'),
    ('REQ-45', 'Werk Stuttgart', 'EN', 'Thermal imaging drone battery pack LiPo 6S 5000 mAh',           NULL,     'out_of_catalogue');
