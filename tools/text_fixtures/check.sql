-- Run from the repository root with DuckDB 2.0.1; no extension under test needed.
.bail on
CREATE OR REPLACE MACRO assert_ok(condition, message) AS
    CASE WHEN coalesce(condition, false) THEN true ELSE error(message) END;
SELECT assert_ok(version() = 'v2.0.1', 'Use pinned DuckDB v2.0.1');
SELECT assert_ok(count(*) BETWEEN 780 AND 830, 'vendor count')
FROM read_csv('test/data/text/vendors.csv', all_varchar=true);
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/macros.sql
SELECT assert_ok(count(DISTINCT (pick(20261211,i,'language',0,2),pick(20261211,i,'noise',0,4)))=8,
    'language and noise choices cover all combinations, not correlated low bits') FROM range(128) r(i);
CREATE TEMP VIEW vendors AS SELECT * FROM read_csv('test/data/text/vendors.csv',all_varchar=true);
CREATE TEMP VIEW truth AS SELECT * FROM read_csv('test/data/text/vendors_truth.csv',all_varchar=true);
CREATE TEMP VIEW catalogue AS SELECT * FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true);
CREATE TEMP VIEW messy AS SELECT * FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true);
CREATE TEMP VIEW notes AS SELECT * FROM read_json('test/data/text/order_notes.jsonl');
CREATE TEMP VIEW customers AS SELECT * FROM read_csv('test/data/text/customers_mixed.csv',all_varchar=true);
CREATE TEMP VIEW customer_truth AS SELECT * FROM read_csv('test/data/text/customers_mixed_truth.csv',all_varchar=true);
CREATE TEMP VIEW gleif AS SELECT * FROM read_csv('test/data/text/gleif_de_sample.csv',all_varchar=true);
CREATE TEMP VIEW gleif_pairs AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs.csv',all_varchar=true);
CREATE TEMP VIEW febrl AS SELECT * FROM read_csv('test/data/text/febrl1.csv',all_varchar=true);

SELECT assert_ok(count(*)=13 AND max(size)<=2000000 AND min(size)>0,'13 nonempty fixtures, each <= 2 MB')
FROM read_blob(['test/data/text/*.csv','test/data/text/*.jsonl']);
SELECT assert_ok(count(*)=count(DISTINCT record_id),'unique vendor record IDs') FROM vendors;
SELECT assert_ok(count(*)=count(DISTINCT record_id) AND count(DISTINCT entity_id)=620
    AND count(*)=(SELECT count(*) FROM vendors),'truth cardinality') FROM truth;
SELECT assert_ok(count(*)=0,'vendor truth has no missing/extra records or NULL labels')
FROM vendors v FULL JOIN truth t USING(record_id) WHERE v.name IS NULL OR t.entity_id IS NULL;
SELECT assert_ok(count(*)=620 AND count(*) FILTER(WHERE n>1)=93 AND min(n)=1 AND max(n)=4,
    'exactly 15% of 620 entities have 1..3 additional variants')
FROM (SELECT entity_id,count(*) n FROM truth GROUP BY entity_id);
SELECT assert_ok(count(DISTINCT country)=8 AND count(*) FILTER(WHERE country='DE')/count(*)::DOUBLE BETWEEN .55 AND .75,
    'DE-heavy distribution with all eight countries') FROM vendors;
SELECT assert_ok(count(*)=0,'reserved email domains and expected IBAN countries') FROM vendors
WHERE (email IS NOT NULL AND NOT ends_with(email,'.example')) OR (country='US' AND iban IS NOT NULL)
    OR (iban IS NOT NULL AND left(iban,2)<>country);
SELECT assert_ok(count(*)=0,'IBAN length and ISO 7064 MOD 97-10 checks') FROM vendors WHERE iban IS NOT NULL
AND (mod97(iban_numeric(substring(iban,5)||left(iban,4)))<>1 OR strlen(iban)<>
    CASE country WHEN 'DE' THEN 22 WHEN 'AT' THEN 20 WHEN 'CH' THEN 21 WHEN 'PL' THEN 28 WHEN 'CZ' THEN 24 WHEN 'IT' THEN 27 WHEN 'GB' THEN 22 END);
SELECT assert_ok(make_iban('DE','370400440532013000')='DE89370400440532013000'
    AND mod97(iban_numeric('370400440532013000DE89'))=1,'published IBAN check vector');
SELECT assert_ok(count(*)=0,'DE VAT syntax/checksum') FROM vendors WHERE country='DE' AND vat IS NOT NULL
AND (NOT regexp_full_match(vat,'DE[1-9][0-9]{8}') OR right(vat,1)::INTEGER<>de_vat_digit(substring(vat,3,8)));
SELECT assert_ok(count(DISTINCT entity_id)=2,'Müller Pumpen / Pumpenbau hard negatives remain separate')
FROM vendors JOIN truth USING(record_id)
WHERE (entity_id='E0000' AND name='Müller Pumpen GmbH') OR (entity_id='E0001' AND name='Müller Pumpenbau AG');
SELECT assert_ok(count(DISTINCT entity_id)=3 AND count(DISTINCT city)=3,'same name in different cities is not a match')
FROM vendors JOIN truth USING(record_id) WHERE entity_id IN ('E0000','E0002','E0003') AND name='Müller Pumpen GmbH';
SELECT assert_ok(count(*) FILTER(WHERE contains(name,'Gesellschaft mit beschränkter Haftung'))>0
    AND count(*) FILTER(WHERE contains(name,'G.m.b.H.'))>0
    AND count(*) FILTER(WHERE contains(name,'Mueller'))>0
    AND count(*) FILTER(WHERE legal_form IS NULL)>0
    AND count(*) FILTER(WHERE street='Industriestraße')>0,'legal form, transliteration, missing and old-address variants') FROM vendors;

SELECT assert_ok(count(*)=300 AND count(DISTINCT material_no)=300
    AND count(DISTINCT canonical_en)=200 AND count(DISTINCT canonical_de)=200,'unique catalogue') FROM catalogue;
SELECT assert_ok(count(*)=6 AND min(n)=50 AND max(n)=50,'six material groups with 50 specifications')
FROM (SELECT material_group,count(*) n FROM catalogue GROUP BY material_group);
SELECT assert_ok(count(*)=600 AND count(DISTINCT record_id)=600 AND count(*) FILTER(WHERE material_no IS NULL)=60
    AND count(DISTINCT language)=2,'600 messy descriptions, exactly 10% NULL gold') FROM messy;
SELECT assert_ok(count(*)=0,'all non-NULL mappings resolve') FROM messy m ANTI JOIN catalogue c USING(material_no)
WHERE m.material_no IS NOT NULL;
SELECT assert_ok(count(*)=0,'all catalogue materials covered by messy descriptions') FROM catalogue ANTI JOIN messy USING(material_no);
SELECT assert_ok(count(*)=0,'identical descriptions cannot carry conflicting gold') FROM
    (SELECT description,count(DISTINCT coalesce(material_no,'<NULL>')) n FROM messy GROUP BY description HAVING n>1);

SELECT assert_ok(count(*)=440 AND count(DISTINCT record_id)=440 AND count(*) FILTER(WHERE len(spans)=0)=40
    AND count(*) FILTER(WHERE language='EN')>150 AND count(*) FILTER(WHERE language='DE')>150,'notes and entity-free negatives') FROM notes;
SELECT assert_ok(count(*)=0,'notes have exactly nine allowed labels, once each') FROM notes
WHERE NOT is_long AND len(spans)>0 AND (list_sort(list_transform(spans,lambda s:s.label))<>
    list_sort(['quantity','unit','product','material','dimension','delivery_date','street','postal_code','city']));
SELECT assert_ok(count(*)=0,'UTF-8 byte spans match annotated text') FROM notes,unnest(spans) u(s)
WHERE s.start<0 OR s."end"<=s.start OR s."end">strlen(text)
    OR blob_slice(encode(text),s.start,s."end")<>encode(s.text);
SELECT assert_ok(count(*)=0,'span ordering and non-overlap') FROM (
    SELECT record_id, s.start,lag(s."end") OVER (PARTITION BY record_id ORDER BY ordinal) previous_end
    FROM notes,unnest(spans) WITH ORDINALITY u(s,ordinal)
) WHERE start<previous_end;
SELECT assert_ok(count(*)>100,'exercise byte offsets after multibyte text') FROM notes
WHERE strlen(text)>length(text) AND len(spans)>0;

SELECT assert_ok(count(*)=150,'customer row count') FROM customers;
.read tools/text_fixtures/check_revised.sql

SELECT assert_ok(count(*)=1000 AND count(DISTINCT lei)=1000,'1000 unique GLEIF entities') FROM gleif;
SELECT assert_ok(list_sort(list(column_name))=list_sort(['lei','legal_name','other_names','legal_address','city','postal_code']),
    'GLEIF output contains only the allowed legal-entity fields') FROM (DESCRIBE gleif);
SELECT assert_ok(count(*)=0,'GLEIF snapshot is German corporations only')
FROM read_json('tools/text_fixtures/sources/gleif_de.jsonl')
WHERE country<>'DE' OR category<>'GENERAL' OR legal_form NOT IN ('2HBR','6QQB');
SELECT assert_ok(count(*)>50 AND count(*)=count(DISTINCT (lei,variant_name,name_type)), 'nonempty unique GLEIF variant pairs') FROM gleif_pairs;
SELECT assert_ok(count(*)=0,'GLEIF pairs exactly cover all other names') FROM (
    SELECT g.lei,g.legal_name,a.name variant_name,a.type name_type FROM gleif g,
        unnest(from_json(g.other_names,'[{"name":"VARCHAR","type":"VARCHAR"}]')) u(a) WHERE a.name<>g.legal_name
) expected FULL JOIN gleif_pairs actual USING(lei,legal_name,variant_name,name_type)
WHERE expected.lei IS NULL OR actual.lei IS NULL;
SELECT assert_ok(count(*)=1000 AND count(DISTINCT rec_id)=1000,'Febrl 1000 unique records') FROM febrl;
SELECT assert_ok(count(*)=500 AND min(n)=2 AND max(n)=2 AND min(originals)=1 AND min(duplicates)=1,'Febrl: 500 complete duplicate pairs')
FROM (SELECT split_part(rec_id,'-',2) entity_id,count(*) n,
    count(*) FILTER(WHERE ends_with(rec_id,'-org')) originals,
    count(*) FILTER(WHERE ends_with(rec_id,'-dup-0')) duplicates FROM febrl GROUP BY entity_id);
SELECT 'All fixture assertions passed' status;
