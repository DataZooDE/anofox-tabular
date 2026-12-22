-- examples/13_claims_gdpr_pii_audit/data.sql
-- Deterministic synthetic EN/DE insurance First Notice of Loss (FNOL) & adjuster notes.
-- Domain: Helvetia-Nord P&C Insurance (120 claims across motor, home, travel; DE/AT/NL/GB).
-- Planted GDPR / PII traps:
--   1. Structured identifiers in dedicated columns AND leaked into free-text notes
--      (emails, phones, MOD-97 IBANs + mistyped IBANs, German Steuer-IDs, Luhn credit cards).
--   2. Unstructured person names, witnesses, repair shops, and cities in EN/DE free text
--      that pattern-only masking misses and only local ggml bert-multi NER catches.
--   3. GDPR Article 9 special-category health/injury mentions in EN & DE (whiplash, MRI,
--      Schleudertrauma, Uniklinik, surgery) that survive even NER redaction and require
--      anofox-decide (laya-multilingual) semantic screening to hold export.
--   4. Embedded repair estimates & damaged items for TABULAR EXTRACT SQL audit.

CREATE OR REPLACE MACRO _cl_u(i, k) AS (hash(i * 104729 + k * 7919) % 1000000) / 1000000.0;

CREATE OR REPLACE TABLE _cl_ibans AS
SELECT row_number() OVER () AS idx, iban
FROM (VALUES
    ('DE89370400440532013000'), ('DE18370400440532013017'), ('DE44370400440532013034'),
    ('DE70370400440532013051'), ('DE96370400440532013068'), ('DE25370400440532013085'),
    ('AT611904300234573201'),   ('AT221904300234573224'),   ('AT801904300234573247'),
    ('NL91ABNA0417164300'),     ('NL63ABNA0417164319'),     ('NL35ABNA0417164338')
) t(iban);

CREATE OR REPLACE TABLE _cl_cards AS
SELECT row_number() OVER () AS idx, card_no
FROM (VALUES
    ('4532198765432100'), ('4532198765432233'), ('4532198765432365'),
    ('4532198765432498'), ('4532198765432621'), ('4532198765432753')
) t(card_no);

CREATE OR REPLACE TABLE _cl_tax_ids AS
SELECT row_number() OVER () AS idx, tax_id
FROM (VALUES
    ('65929970489'), ('86095742719'), ('47036892816'),
    ('23841569300'), ('51492837564'), ('73910482757')
) t(tax_id);

CREATE OR REPLACE TABLE _cl_people AS
SELECT row_number() OVER () AS idx, full_name, witness_name, org_name, city, email_local, phone_num
FROM (VALUES
    ('Thomas Weber',    'Sabine Keller',    'Autohaus Müller GmbH',       'Hamburg',   'thomas.weber',    '+49 40 5412890'),
    ('Julia Hoffmann',  'Frank Becker',     'Nordstadt Karosseriebau AG', 'München',   'julia.hoffmann',  '+49 89 3219402'),
    ('Markus Schneider','Petra Schulz',     'Alpenblick Werkstatt GmbH',  'Wien',      'm.schneider',     '+43 1 5880412'),
    ('Hannah Fischer',  'Lukas Meyer',      'Rhein-Main Dachbau GmbH',    'Frankfurt', 'hannah.fischer',  '+49 69 7841205'),
    ('Stefan Richter',  'Claudia Wagner',   'Elbe Gutachterbuero GmbH',   'Berlin',    's.richter',       '+49 30 6129483'),
    ('Katrin Bauer',    'Andreas Koch',     'Isar Sanitaertechnik GmbH',  'München',   'katrin.bauer',    '+49 89 4412908'),
    ('Martin Wolf',     'Birgit Zimmermann','Hanseatic Claims Assessors', 'Bremen',    'martin.wolf',     '+49 421 3901472'),
    ('Claire Martin',   'David Thompson',   'Thames Auto Repair Ltd',     'London',    'claire.martin',   '+44 20 79460821'),
    ('Oliver Wright',   'Sophie Turner',    'Midlands Glass Services',    'Manchester','oliver.wright',   '+44 161 4960312'),
    ('Jan de Vries',    'Sanne Bakker',     'Amstel Schadeherstel BV',    'Amsterdam', 'jan.devries',     '+31 20 7940128')
) t(full_name, witness_name, org_name, city, email_local, phone_num);

-- Regular committed table (required by second-connection table functions like TABULAR SCAN PII)
CREATE OR REPLACE TABLE claims_fnol AS
WITH base AS (
    SELECT
        i AS n,
        'CLM-' || (26000 + i)::VARCHAR AS claim_id,
        DATE '2026-11-01' + ((i - 1) % 28)::INTEGER AS reported_date,
        CASE
            WHEN _cl_u(i, 1) < 0.48 THEN 'motor'
            WHEN _cl_u(i, 1) < 0.80 THEN 'home'
            ELSE 'travel'
        END AS lob,
        CASE
            WHEN _cl_u(i, 2) < 0.45 THEN 'DE'
            WHEN _cl_u(i, 2) < 0.65 THEN 'AT'
            WHEN _cl_u(i, 2) < 0.82 THEN 'NL'
            ELSE 'GB'
        END AS country,
        CASE WHEN _cl_u(i, 2) < 0.65 THEN 'de' ELSE 'en' END AS language,
        -- Match person/city pool cleanly to language (1..7 = DACH, 8..10 = EN/NL)
        CASE
            WHEN _cl_u(i, 2) < 0.65 THEN 1 + ((i * 3) % 7)
            ELSE 8 + ((i * 3) % 3)
        END AS p_idx,
        1 + ((i * 5) % 12) AS iban_idx,
        1 + ((i * 7) % 6)  AS card_idx,
        1 + ((i * 11) % 6) AS tax_idx,
        -- Deterministic content tier for realistic exposure profile:
        --   art9_health (~21%): GDPR Art. 9 medical/injury details + names/hospitals
        --   ner_free_text (~36%): person/witness/org/city names in free text (missed by pattern-only!)
        --   structured_leak (~21%): IBAN / card / email / phone embedded in free text
        --   clean_damage (~22%): purely factual property/baggage damage with repair amount
        CASE
            WHEN (i % 5 = 0) THEN 'art9_health'
            WHEN (i % 5 IN (1, 2) AND _cl_u(i, 4) < 0.90) THEN 'ner_free_text'
            WHEN (i % 5 = 3) THEN 'structured_leak'
            ELSE 'clean_damage'
        END AS _tier
    FROM range(1, 121) r(i)
),
enriched AS (
    SELECT
        b.*,
        p.full_name, p.witness_name, p.org_name, p.city, p.email_local, p.phone_num,
        ib.iban AS valid_iban,
        cd.card_no AS valid_card,
        tx.tax_id AS valid_tax_id,
        round((CASE b.lob
            WHEN 'motor' THEN 1400 + _cl_u(b.n, 6) * 5200
            WHEN 'home'  THEN 1100 + _cl_u(b.n, 6) * 4800
            ELSE 320 + _cl_u(b.n, 6) * 1450
        END) * CASE WHEN b._tier = 'art9_health' THEN 1.65 ELSE 1.0 END, 2)::DECIMAL(10, 2) AS claim_amount_eur
    FROM base b
    JOIN _cl_people p ON p.idx = b.p_idx
    JOIN _cl_ibans ib ON ib.idx = b.iban_idx
    JOIN _cl_cards cd ON cd.idx = b.card_idx
    JOIN _cl_tax_ids tx ON tx.idx = b.tax_idx
)
SELECT
    claim_id,
    reported_date,
    lob,
    country,
    language,
    claim_amount_eur,
    -- Structured columns with realistic PII + minor planted hygiene defects
    CASE
        WHEN n % 29 = 0 THEN email_local || '@invalid-domain'
        ELSE email_local || '.' || n::VARCHAR || '@helvetia-mail.' || lower(country)
    END AS claimant_email,
    CASE
        WHEN n % 23 = 0 THEN NULL
        ELSE phone_num
    END AS claimant_phone,
    CASE
        WHEN n % 11 = 0 THEN NULL
        WHEN n % 19 = 0 THEN 'DE89370400440532013001' -- planted invalid MOD-97 checksum
        ELSE valid_iban
    END AS payout_iban,
    CASE
        WHEN country = 'DE' AND claim_amount_eur >= 2200 THEN valid_tax_id
        ELSE NULL
    END AS tax_id,
    CASE
        WHEN (lob = 'travel' OR n % 14 = 0) AND n % 2 = 0 THEN valid_card
        ELSE NULL
    END AS card_reference,
    -- Free-text First Notice of Loss (FNOL)
    CASE _tier
        WHEN 'art9_health' THEN
            CASE language
                WHEN 'de' THEN
                    CASE (n % 3)
                        WHEN 0 THEN 'Versicherungsnehmer ' || full_name || ' erlitt beim Auffahrunfall in ' || city || ' ein schweres Schleudertrauma mit Gehirnerschuetterung und wurde in der Uniklinik ' || city || ' stationaer behandelt. Arztbericht und MRT-Befund liegen bei; Schaden ca. ' || claim_amount_eur::VARCHAR || ' EUR.'
                        WHEN 1 THEN 'Nach Sturz im Treppenhaus diagnostizierte Dr. ' || witness_name || ' einen Bandscheibenvorfall und Handgelenksbruch bei ' || full_name || '. Stationaere Aufnahme im Klinikum ' || city || ' mit Physiotherapie; Kostenschaetzung ' || claim_amount_eur::VARCHAR || ' EUR.'
                        ELSE 'Skiunfall auf der Reise: ' || full_name || ' zog sich eine Kreuzbandruptur zu und wurde in der Notaufnahme operiert. Krankenhausrechnung ueber ' || claim_amount_eur::VARCHAR || ' EUR beigefuegt.'
                    END
                ELSE
                    CASE (n % 3)
                        WHEN 0 THEN 'Driver ' || full_name || ' suffered cervical whiplash and concussion after a rear-end collision in ' || city || '; admitted to St. Marien Hospital for an MRI scan and specialist physiotherapy. Estimated medical & vehicle claim ' || claim_amount_eur::VARCHAR || ' EUR.'
                        WHEN 1 THEN 'Passenger ' || witness_name || ' fractured her right wrist and sustained chest bruising; treated in emergency A&E with orthopedic follow-up at ' || city || ' General Hospital. Claim total ' || claim_amount_eur::VARCHAR || ' EUR.'
                        ELSE 'Travel medical injury: ' || full_name || ' suffered fractured ribs and head concussion after a fall abroad; admitted to hospital emergency room for X-ray and surgery. Clinic invoice of ' || claim_amount_eur::VARCHAR || ' EUR attached.'
                    END
            END
        WHEN 'ner_free_text' THEN
            CASE language
                WHEN 'de' THEN
                    CASE (n % 3)
                        WHEN 0 THEN 'Kunde ' || full_name || ' meldete Parkschaden am Fahrzeug in ' || city || '. Zeugin ' || witness_name || ' bestaetigte den Hergang; Kostenvoranschlag von ' || org_name || ' betraegt ' || claim_amount_eur::VARCHAR || ' EUR.'
                        WHEN 1 THEN 'Rohrbruch in der Kueche von ' || full_name || ' in ' || city || '. Gutachter ' || witness_name || ' von ' || org_name || ' hat 2 beschaedigte Schraenke dokumentiert; Schaden ' || claim_amount_eur::VARCHAR || ' EUR.'
                        ELSE 'Sturmschaden am Carport gemeldet durch ' || full_name || ' (' || city || '). Reparaturangebot der ' || org_name || ' ueber ' || claim_amount_eur::VARCHAR || ' EUR liegt vor.'
                    END
                ELSE
                    CASE (n % 3)
                        WHEN 0 THEN 'Policyholder ' || full_name || ' reported bumper and tailgate damage in ' || city || '. Witness ' || witness_name || ' provided a statement; repair quote from ' || org_name || ' is ' || claim_amount_eur::VARCHAR || ' EUR.'
                        WHEN 1 THEN 'Storm blew roof tiles off garage reported by ' || full_name || ' in ' || city || '. Contractor ' || org_name || ' inspected 3 rafters; repair estimate ' || claim_amount_eur::VARCHAR || ' EUR.'
                        ELSE 'Baggage delayed on connecting flight for ' || full_name || ' arriving in ' || city || '. Receipts verified by agent ' || witness_name || ' totaling ' || claim_amount_eur::VARCHAR || ' EUR.'
                    END
            END
        WHEN 'structured_leak' THEN
            CASE language
                WHEN 'de' THEN
                    'Hagel verbeulte Motorhaube und Windschutzscheibe; Schaden ' || claim_amount_eur::VARCHAR || ' EUR. Bitte Erstattung auf IBAN ' || valid_iban || ' ueberweisen oder Rueckruf unter ' || phone_num || ' bzw. ' || email_local || '@privat-mail.de.'
                ELSE
                    'Windscreen cracked by motorway gravel; invoice total ' || claim_amount_eur::VARCHAR || ' EUR. Please reimburse rental deposit card ' || valid_card || ' or wire ' || valid_iban || ' and confirm via ' || email_local || '@mail-box.eu.'
            END
        ELSE
            CASE language
                WHEN 'de' THEN
                    'Sturmschaden an 4 Dachziegeln der Garage nach Gewitter; Kostenvoranschlag ueber ' || claim_amount_eur::VARCHAR || ' EUR und Fotos beigefuegt.'
                ELSE
                    'Burst pipe under kitchen sink damaged 2 floor panels; plumber invoice for ' || claim_amount_eur::VARCHAR || ' EUR and damage photos uploaded.'
            END
    END AS fnol_notes,
    -- Internal adjuster memo (mix of clean updates, NER mentions, and accidental ID pastes)
    CASE
        WHEN n % 7 = 0 THEN 'Urgent payout check: verified IBAN ' || valid_iban || ' and callback ' || phone_num || ' with billing desk.'
        WHEN n % 3 = 0 THEN 'Reviewed file with assessor ' || witness_name || ' at ' || org_name || ' in ' || city || '; reserve approved.'
        WHEN _tier = 'art9_health' THEN 'Escalated medical records for ' || full_name || ' to bodily-injury specialist; awaiting hospital discharge summary.'
        ELSE 'Standard reserve booked; awaiting final workshop invoice and photo verification.'
    END AS adjuster_memo
FROM enriched
ORDER BY claim_id;

DROP TABLE _cl_ibans;
DROP TABLE _cl_cards;
DROP TABLE _cl_tax_ids;
DROP TABLE _cl_people;
