CREATE TEMP VIEW customers_heldout AS SELECT * FROM read_csv('test/data/text/customers_heldout.csv',all_varchar=true);
CREATE TEMP VIEW heldout_truth AS SELECT * FROM read_csv('test/data/text/customers_heldout_truth.csv',all_varchar=true);
CREATE TEMP VIEW windows AS SELECT * FROM read_json('test/data/text/order_notes_windows.jsonl');
CREATE TEMP VIEW locations AS SELECT * FROM read_csv('tools/text_fixtures/vocab/locations.csv',all_varchar=true);
CREATE TEMP VIEW phone_areas AS SELECT * FROM read_csv('tools/text_fixtures/vocab/phone_areas.csv',all_varchar=true);
CREATE TEMP VIEW all_customer_places AS
    SELECT entity_id,split,language,col_f country,col_e city,col_d postal_code,col_h phone FROM customers
    UNION ALL SELECT entity_id,split,language,col_k,col_c,col_e,col_a FROM customers_heldout;
CREATE TEMP VIEW all_business_places AS
    SELECT country,city,postal_code,phone FROM vendors
    UNION ALL SELECT country,city,postal_code,phone FROM all_customer_places;
SELECT assert_ok(count(*)=0,'all business postal-code/city/country triples belong to vocabulary',count(*))
FROM all_business_places b ANTI JOIN locations l USING(country,city,postal_code);
SELECT assert_ok(count(*)=0,'phone prefixes and lengths agree with city and country',count(*))
FROM all_business_places b LEFT JOIN phone_areas a USING(country,city)
WHERE a.city IS NULL OR (b.phone IS NOT NULL AND NOT starts_with(regexp_replace(b.phone,'[^0-9]','','g'),regexp_replace(a.international_prefix,'[^0-9]','','g')))
    OR strlen(regexp_replace(b.phone,'[^0-9]','','g'))<>strlen(regexp_replace(a.international_prefix,'[^0-9]','','g'))+a.subscriber_digits::INTEGER;
SELECT assert_ok(count(*)=0,'note language and locale agree with destination country',count(*)) FROM notes
WHERE (language='DE' AND country NOT IN ('DE','AT','CH')) OR (language='EN' AND country NOT IN ('GB','US'))
    OR locale<>language||'-'||country;
SELECT assert_ok(count(*)=0,'notes retain real city/postcode pairs including NFD city spans',count(*)) FROM (
    SELECT record_id,country,
        nfc_normalize(list_filter(spans,lambda s:s.label='city')[1].text) city,
        list_filter(spans,lambda s:s.label='postal_code')[1].text postal_code FROM notes WHERE len(spans)>0
) n ANTI JOIN locations l USING(country,city,postal_code);

CREATE TEMP VIEW split_entities AS
SELECT 'vendor' domain,t.entity_id,v.split FROM vendors v JOIN truth t USING(record_id)
UNION ALL SELECT 'vendor',entity_id,split FROM customers
UNION ALL SELECT 'vendor',entity_id,split FROM customers_heldout
UNION ALL SELECT 'vendor',entity_id,split FROM notes
UNION ALL SELECT 'material',entity_id,split FROM messy
UNION ALL SELECT 'gleif',lei,split FROM gleif_pairs
UNION ALL SELECT 'febrl',entity_id,split FROM febrl JOIN read_csv('test/data/text/febrl1_truth.csv',all_varchar=true) USING(record_id);
SELECT assert_ok(count(*)=0,'every split is the deterministic hash of its entity key',count(*)) FROM split_entities
WHERE split IS NULL OR split<>entity_split(domain,entity_id) OR entity_id IS NULL;
SELECT assert_ok(count(*)=0,'no duplicate entity crosses splits, including business entities shared across files',count(*))
FROM (SELECT domain,entity_id,count(DISTINCT split) n FROM split_entities GROUP BY domain,entity_id HAVING n<>1);
SELECT assert_ok(count(*)=0,'hash allocation stays approximately 50/50 per entity domain',count(*)) FROM (
    SELECT domain,count(*) FILTER(WHERE split='validation')/count(*)::DOUBLE fraction
    FROM (SELECT DISTINCT domain,entity_id,split FROM split_entities) GROUP BY domain
) WHERE fraction NOT BETWEEN .35 AND .65;
SELECT assert_ok(count(*)=0,'material aliases share the canonical material entity',count(*)) FROM messy
WHERE material_no IS NOT NULL AND entity_id<>material_no;
SELECT assert_ok(count(*)=0,'cross_language means only opposite-language catalogue text is available',count(*))
FROM messy m LEFT JOIN catalogue c USING(material_no)
WHERE m.cross_language::BOOLEAN IS DISTINCT FROM coalesce(
    (m.language='DE' AND c.canonical_de IS NULL AND c.canonical_en IS NOT NULL)
    OR (m.language='EN' AND c.canonical_en IS NULL AND c.canonical_de IS NOT NULL),false);
SELECT assert_ok(count(*)=4 AND min(n)>=10,'both mapping directions in both splits',count(*)) FROM (
    SELECT split,language,count(*) n FROM messy WHERE cross_language::BOOLEAN GROUP BY split,language
);
SELECT assert_ok(count(*)=0,'catalogue always has at least one language and deliberately contains monolingual rows',count(*))
FROM catalogue WHERE canonical_en IS NULL AND canonical_de IS NULL;

SELECT assert_ok(count(*)=40 AND min(len(spans))=84 AND max(len(spans))=84,'40 long notes with 16 positions and an address',count(*)) FROM notes WHERE is_long;
SELECT assert_ok(count(*)=440 AND count(DISTINCT record_id)=440,'window metadata covers every note',count(*)) FROM windows;
SELECT assert_ok(count(*)=40 AND min(token_count)>512 AND count(*) FILTER(WHERE crossing_span_count>0)>=10,
    'long notes exceed 512 reference subwords, including crossing spans',count(*)) FROM windows WHERE is_long;
SELECT assert_ok(count(*)=0,'window identity and split metadata match note',count(*)) FROM notes n FULL JOIN windows w USING(record_id)
WHERE n.record_id IS NULL OR w.record_id IS NULL OR n.entity_id<>w.entity_id OR n.split<>w.split OR n.is_long<>w.is_long OR n.language<>w.language;
SELECT assert_ok(count(DISTINCT record_id)>=10,'long notes include late gold addresses',count(DISTINCT record_id)) FROM notes,unnest(spans) u(s) WHERE is_long AND s.label='street' AND s.start>strlen(text)/2;
SELECT assert_ok(count(*)=0,'recorded crossing spans reference exact original bytes and cross 192-stride boundaries',count(*))
FROM windows w JOIN notes n USING(record_id),unnest(w.crossing_spans) u(s)
WHERE n.spans[s.span_index].label<>s.label OR n.spans[s.span_index].start<>s.start OR n.spans[s.span_index]."end"<>s."end"
    OR blob_slice(encode(n.text),s.start,s."end")<>encode(n.spans[s.span_index].text)
    OR NOT EXISTS(SELECT 1 FROM range(100) r(k) WHERE (256+192*k>s.token_start AND 256+192*k<s.token_end)
        OR (192+192*k>s.token_start AND 192+192*k<s.token_end));
SELECT assert_ok(count(*) FILTER(WHERE unicode_form='NFD' AND nfc_normalize(text)<>text)>20
    AND count(*) FILTER(WHERE contains(text,'📦'))>10,'decomposed marks and emoji are present in original bytes',count(*)) FROM notes;
SELECT assert_ok(count(*)=0,'NFC and NFD metadata are accurate',count(*)) FROM notes
WHERE (unicode_form='NFC' AND nfc_normalize(text)<>text) OR (unicode_form='NFD' AND to_nfd(text)<>text);
SELECT assert_ok(count(*)>100,'gold spans occur after sharp-s and umlauts',count(*)) FROM notes,unnest(spans) u(s)
WHERE contains(decode(blob_slice(encode(text),0,s.start)),'ß') AND regexp_matches(decode(blob_slice(encode(text),0,s.start)),'[äöü]');
SELECT assert_ok(count(*)>20,'gold spans occur after combining marks',count(*)) FROM notes,unnest(spans) u(s)
WHERE contains(decode(blob_slice(encode(text),0,s.start)),chr(776));

SELECT assert_ok(count(*)=80 AND count(*) FILTER(WHERE split='heldout')=80,'second customer extract is 80 held-out rows',count(*)) FROM customers_heldout;
SELECT assert_ok(count(*)=0,'customer extracts have disjoint entities',count(*)) FROM customers JOIN customers_heldout USING(entity_id);
SELECT assert_ok(count(*)=16 AND count(DISTINCT column_name)=16,'primary customer truth covers 13 features and 3 metadata columns',count(*)) FROM customer_truth;
SELECT assert_ok(count(*)=15 AND count(DISTINCT column_name)=15,'heldout customer truth covers 12 features and 3 metadata columns',count(*)) FROM heldout_truth;
SELECT assert_ok(list_sort(list(column_name))=(SELECT list_sort(list(column_name)) FROM customer_truth),'primary customer headers match truth') FROM (DESCRIBE customers);
SELECT assert_ok(list_sort(list(column_name))=(SELECT list_sort(list(column_name)) FROM heldout_truth),'heldout customer headers match truth') FROM (DESCRIBE customers_heldout);
SELECT assert_ok(count(*)=0,'customer truth maps exact semantic types',count(*)) FROM (
    SELECT 'primary' extract,'col_'||chr(97+i::INTEGER) column_name,
        ['company','contact_person','street','postal_code','city','country','email','phone','vat','iban','product_description','free_text_note','material_number'][i+1] semantic_type FROM range(13) r(i)
    UNION ALL SELECT 'heldout','col_'||chr(97+i::INTEGER),
        ['phone','material_number','city','company','postal_code','date','email','currency_code','street','quantity','country','free_text_note'][i+1] FROM range(12) r(i)
    UNION ALL SELECT e.extract,m.v,m.v FROM (VALUES ('primary'),('heldout')) e(extract),(VALUES ('entity_id'),('split'),('language')) m(v)
) expected FULL JOIN (SELECT 'primary' extract,* FROM customer_truth UNION ALL SELECT 'heldout',* FROM heldout_truth) actual
USING(extract,column_name,semantic_type) WHERE expected.column_name IS NULL OR actual.column_name IS NULL;
SELECT assert_ok(count(*)=0,'18-digit SAP material identifiers stay strings',count(*)) FROM (
    SELECT col_m value FROM customers UNION ALL SELECT col_b FROM customers_heldout
) WHERE NOT regexp_full_match(value,'0[0-9]{17}');
SELECT assert_ok(count(*) FILTER(WHERE country='DE' AND regexp_full_match(postal_code,'[0-9]{5}'))>20
    AND count(*) FILTER(WHERE country='DE' AND starts_with(postal_code,'0'))>0
    AND count(*) FILTER(WHERE NOT contains(phone,'+'))>20,'numeric-looking postcodes and unsigned phone-like strings',count(*)) FROM all_customer_places;
SELECT assert_ok(count(*)=0,'heldout date/currency/quantity values',count(*)) FROM customers_heldout
WHERE try_cast(col_f AS DATE) IS NULL OR NOT regexp_full_match(col_h,'[A-Z]{3}') OR try_cast(col_j AS INTEGER)<=0;
SELECT assert_ok(count(*)=0,'customer emails stay synthetic',count(*)) FROM (
    SELECT col_g email FROM customers UNION ALL SELECT col_g FROM customers_heldout
) WHERE NOT ends_with(email,'.example');
-- Recompute tokenization from the original text; do not merely trust metadata.
.read tools/text_fixtures/tokenize_notes.sql
SELECT assert_ok(count(*)=0,'all reference token counts recompute from original note bytes',count(*))
FROM (SELECT record_id,count(*) n FROM note_tokens GROUP BY record_id) t JOIN windows w USING(record_id) WHERE t.n<>w.token_count;
SELECT assert_ok(count(*)=0,'all window crossings recompute with exact token indices',count(*)) FROM note_window_spans expected
FULL JOIN (SELECT record_id,s.* FROM windows,unnest(crossing_spans) u(s)) actual
ON expected.record_id=actual.record_id AND expected.span_index=actual.span_index
WHERE expected.record_id IS NULL OR actual.record_id IS NULL OR expected.token_start<>actual.token_start OR expected.token_end<>actual.token_end;
SELECT assert_ok(count(*)=0,'crossing counts agree with the recorded list',count(*)) FROM windows WHERE crossing_span_count<>len(crossing_spans);
SELECT assert_ok(count(*)>=10,'gold spans straddle actual window END cuts, not only overlap starts',count(*))
FROM note_window_spans s WHERE EXISTS(SELECT 1 FROM range(100) r(k) WHERE 256+192*k>s.token_start AND 256+192*k<s.token_end);
SELECT assert_ok(count(DISTINCT n.record_id)>=10,'long-note addresses beyond first window',count(DISTINCT n.record_id))
FROM notes n,unnest(spans) u(s) JOIN note_tokens t ON t.record_id=n.record_id AND t.start_byte<s."end" AND t.end_byte>s.start
WHERE n.is_long AND s.label='street' AND t.token_index>=256;
