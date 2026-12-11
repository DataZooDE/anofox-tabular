CREATE TEMP VIEW h2 AS SELECT * FROM read_json('test/data/text/order_notes_heldout2.jsonl');
CREATE TEMP VIEW h2_windows AS SELECT * FROM read_json('test/data/text/order_notes_heldout2_windows.jsonl');
CREATE TEMP VIEW h2_gold AS SELECT record_id,language,s.label,s.start,s."end",s.text surface FROM h2,unnest(spans) u(s);
SELECT assert_ok(count(*)=220 AND count(DISTINCT record_id)=220 AND count(DISTINCT entity_id)=220 AND bool_and(split='heldout2'),'heldout2 unique fresh IDs and split',count(*)) FROM h2;
SELECT assert_ok(count(*) FILTER(WHERE language='EN') BETWEEN 90 AND 130 AND count(*) FILTER(WHERE language='DE') BETWEEN 90 AND 130,'heldout2 EN/DE balance',list_distinct(list(language))) FROM h2;
SELECT assert_ok(count(*) FILTER(WHERE is_long)=20 AND count(*) FILTER(WHERE len(spans)=0)=20,'heldout2 long and empty proportions',count(*)) FROM h2;
SELECT assert_ok(count(*)=0,'heldout2 entities and IDs disjoint from all earlier businesses',count(*)) FROM h2 n WHERE EXISTS(SELECT 1 FROM notes o WHERE o.entity_id=n.entity_id OR o.record_id=n.record_id) OR EXISTS(SELECT 1 FROM truth t WHERE t.entity_id=n.entity_id);
SELECT assert_ok(count(*)=0,'heldout2 template IDs never used earlier',count(*)) FROM h2 JOIN notes USING(template_id);
SELECT assert_ok(count(*)=0,'heldout2 actual lead-in and negative phrasing never used earlier after NFC',count(*)) FROM h2 n JOIN notes o ON nfc_normalize(trim(replace(replace(split_part(n.text,'. ',1),'📋',''),'📦','')))=nfc_normalize(trim(replace(replace(split_part(o.text,'. ',1),'📋',''),'📦','')));
SELECT assert_ok(count(*)=0,'heldout2 requested surfaces new after NFC against both earlier splits',count(*)) FROM h2_gold h JOIN span_gold g ON h.label=g.label AND nfc_normalize(h.surface)=nfc_normalize(g.surface) WHERE h.label IN ('city','postal_code','street','product','material');
SELECT assert_ok(count(*)=0,'heldout2 street names new even without house numbers',count(*)) FROM h2_gold h JOIN span_gold g ON nfc_normalize(regexp_replace(h.surface,' [0-9]+[a-z]*$',''))=nfc_normalize(regexp_replace(g.surface,' [0-9]+[a-z]*$','')) WHERE h.label='street' AND g.label='street';
SELECT assert_ok(count(*)=0,'heldout2 exact nonempty original-byte spans',count(*)) FROM h2,unnest(spans) u(s) WHERE s.start<0 OR s."end"<=s.start OR s."end">strlen(text) OR blob_slice(encode(text),s.start,s."end")<>encode(s.text);
SELECT assert_ok(count(*)=0,'heldout2 spans ordered without overlap',count(*)) FROM (SELECT record_id,s.start,lag(s."end") OVER(PARTITION BY record_id ORDER BY ordinal) previous_end FROM h2,unnest(spans) WITH ORDINALITY u(s,ordinal)) WHERE start<previous_end;
SELECT assert_ok(count(*)=0,'heldout2 allowed labels and quantities per note',count(*)) FROM h2 WHERE (is_long AND len(spans)<>84) OR (NOT is_long AND len(spans)>0 AND list_sort(list_transform(spans,lambda s:s.label))<>list_sort(['quantity','unit','product','material','dimension','delivery_date','street','postal_code','city']));
SELECT assert_ok(count(*)=2 AND min(n)>=3,'heldout2 varying field and label order in both languages',count(*)) FROM (SELECT language,count(DISTINCT list_transform(spans,lambda s:s.label)) n FROM h2 WHERE NOT is_long AND len(spans)>0 GROUP BY language);
SELECT assert_ok(count(*)=2 AND min(early)>0 AND min(late)>0,'heldout2 early and late long addresses in both languages',count(*)) FROM (SELECT language,count(*) FILTER(WHERE s.start<strlen(text)/4) early,count(*) FILTER(WHERE s.start>strlen(text)*.75) late FROM h2,unnest(spans) u(s) WHERE is_long AND s.label='street' GROUP BY language);
SELECT assert_ok(count(*)=0,'heldout2 destination locale and real postcode-city tuples',count(*)) FROM (SELECT country,language,locale,nfc_normalize(list_filter(spans,lambda s:s.label='city')[1].text) city,list_filter(spans,lambda s:s.label='postal_code')[1].text postal_code FROM h2 WHERE len(spans)>0) n LEFT JOIN read_csv('tools/text_fixtures/vocab/heldout2_places.csv',all_varchar=true) p USING(country,language,city,postal_code) WHERE p.city IS NULL OR locale<>language||'-'||country;
SELECT assert_ok(count(*) FILTER(WHERE unicode_form='NFD' AND nfc_normalize(text)<>text)>5 AND count(*) FILTER(WHERE contains(text,'📋'))>5,'heldout2 original Unicode edge cases',count(*)) FROM h2;
SELECT assert_ok(count(*) FILTER(WHERE surface LIKE '%DN 50%')>0 AND count(*) FILTER(WHERE surface LIKE '%DN50%')>0,'heldout2 spaced and closed DN notation',count(*)) FROM h2_gold WHERE label='dimension';
SELECT assert_ok(count(DISTINCT surface)=3,'heldout2 SI units have no abbreviation period',list(DISTINCT surface)) FROM h2_gold WHERE label='unit' AND surface IN ('kg','mm','m');
SELECT assert_ok(count(*)=0,'heldout2 abbreviations retain written period',count(*)) FROM h2_gold WHERE label='unit' AND surface NOT IN ('Stck.','Pkt.','Ktn.','pcs.','ctns.','packs','kg','mm','m');
SELECT assert_ok(count(DISTINCT g.surface)>=5,'heldout2 sentence-final abbreviation periods belong to unit gold',list(DISTINCT g.surface)) FROM h2_gold g JOIN h2 n USING(record_id) WHERE g.label='unit' AND ends_with(g.surface,'.') AND (g."end"=strlen(n.text) OR starts_with(decode(blob_slice(encode(n.text),g."end",strlen(n.text))),' Bestellzeile') OR starts_with(decode(blob_slice(encode(n.text),g."end",strlen(n.text))),' Für diese') OR starts_with(decode(blob_slice(encode(n.text),g."end",strlen(n.text))),' The specification') OR starts_with(decode(blob_slice(encode(n.text),g."end",strlen(n.text))),' Benötigt') OR starts_with(decode(blob_slice(encode(n.text),g."end",strlen(n.text))),' Required') OR decode(blob_slice(encode(n.text),g."end",strlen(n.text)))=' ');
SELECT assert_ok(count(*)>5,'heldout2 dotted units before capitalised German nouns',count(*)) FROM h2 WHERE language='DE' AND regexp_matches(nfc_normalize(text),'[0-9]+ (Stck|Pkt|Ktn)\. [A-ZÄÖÜ]');
SELECT assert_ok(count(*)>5,'heldout2 pcs. of commerce context',count(*)) FROM h2 WHERE language='EN' AND contains(text,'pcs. of ');
SELECT assert_ok(count(*)>5,'heldout2 quantity and per-pack final contexts',count(*)) FROM h2 WHERE language='DE' AND regexp_matches(text,'(Menge: |je )[0-9]+ (Stck|Pkt|Ktn)\.');
-- New IDs must not revive the negative/long-note shortcut.
WITH targets AS (SELECT record_id[4:]::INTEGER id,len(spans)=0 empty,is_long FROM h2),
scores AS (SELECT k,unnest(['empty','long']) target,unnest([count(*) FILTER(WHERE empty AND id>=k),count(*) FILTER(WHERE is_long AND id>=k)]) tp,
 unnest([count(*) FILTER(WHERE NOT empty AND id>=k),count(*) FILTER(WHERE NOT is_long AND id>=k)]) fp,
 unnest([count(*) FILTER(WHERE empty AND id<k),count(*) FILTER(WHERE is_long AND id<k)]) fn,
 unnest([count(*) FILTER(WHERE NOT empty AND id<k),count(*) FILTER(WHERE NOT is_long AND id<k)]) tn FROM targets,range(221) r(k) GROUP BY k)
SELECT assert_ok(max(greatest(f1(tp,fp,fn),f1(fn,tn,tp)))<.5,'heldout2 ID thresholds do not identify labels',max(greatest(f1(tp,fp,fn),f1(fn,tn,tp)))) FROM scores;
.read tools/text_fixtures/unit_convention_audit.sql
SELECT * FROM unit_audit ORDER BY split;
SELECT assert_ok(sum(omitted_written_period)=0 AND sum(dotted_si_gold)=0,'heldout2 unit-span convention',list(struct_pack(split:=split,omitted:=omitted_written_period,si:=dotted_si_gold))) FROM unit_audit WHERE split='heldout2';
SELECT assert_ok(count(*)=2 AND bool_and(omitted_written_period=CASE split WHEN 'validation' THEN 16 ELSE 88 END) AND sum(dotted_si_gold)=0,'frozen earlier annotation inconsistencies reported, not repaired',list(struct_pack(split:=split,omitted:=omitted_written_period))) FROM unit_audit WHERE split IN ('validation','heldout');
CREATE OR REPLACE TEMP VIEW notes AS SELECT * FROM h2;
.read tools/text_fixtures/tokenize_notes.sql
SELECT assert_ok(count(*)=220 AND count(DISTINCT record_id)=220,'heldout2 window truth complete',count(*)) FROM h2_windows;
SELECT assert_ok(count(*)=0,'heldout2 window counts recompute',count(*)) FROM (SELECT record_id,count(*) n FROM note_tokens GROUP BY record_id) t FULL JOIN h2_windows w USING(record_id) WHERE t.record_id IS NULL OR w.record_id IS NULL OR t.n<>w.token_count;
SELECT assert_ok(count(*)=0,'heldout2 window metadata aligns with notes',count(*)) FROM h2 n FULL JOIN h2_windows w USING(record_id) WHERE n.record_id IS NULL OR w.record_id IS NULL OR n.entity_id<>w.entity_id OR n.split<>w.split OR n.language<>w.language OR n.is_long<>w.is_long OR len(w.crossing_spans)<>w.crossing_span_count;
SELECT assert_ok(count(*)=20 AND min(token_count)>512 AND sum(crossing_span_count)>10,'heldout2 long multi-window coverage',struct_pack(notes:=count(*),min_tokens:=min(token_count),crossings:=sum(crossing_span_count))) FROM h2_windows WHERE is_long;
SELECT assert_ok(count(*)=0,'heldout2 crossing spans recompute exactly',count(*)) FROM note_window_spans e FULL JOIN (SELECT record_id,s.* FROM h2_windows,unnest(crossing_spans) u(s)) a ON e.record_id=a.record_id AND e.span_index=a.span_index WHERE e.record_id IS NULL OR a.record_id IS NULL OR e.token_start<>a.token_start OR e.token_end<>a.token_end OR e.start_byte<>a.start OR e.end_byte<>a."end" OR e.label<>a.label;
CREATE OR REPLACE TEMP VIEW notes AS SELECT * FROM read_json('test/data/text/order_notes.jsonl');
-- Compare actual long phrasing, not just template metadata. Ignore short
-- fragments such as dimensions and sentence-final abbreviations.
SELECT assert_ok(count(*)=0,'heldout2 substantial sentence phrasings never reused after NFC',count(*)) FROM
 (SELECT DISTINCT nfc_normalize(trim(part)) phrase FROM h2,unnest(string_split(text,'. ')) u(part) WHERE length(trim(part))>60) h
 JOIN (SELECT DISTINCT nfc_normalize(trim(part)) phrase FROM notes,unnest(string_split(text,'. ')) u(part) WHERE length(trim(part))>60) o USING(phrase);
WITH targets AS (SELECT record_id[4:]::INTEGER id,len(spans)=0 empty,is_long FROM h2),
scores AS (SELECT k,unnest([count(*) FILTER(WHERE empty AND id%10=k),count(*) FILTER(WHERE is_long AND id%10=k)]) tp,
 unnest([count(*) FILTER(WHERE NOT empty AND id%10=k),count(*) FILTER(WHERE NOT is_long AND id%10=k)]) fp,
 unnest([count(*) FILTER(WHERE empty AND id%10<>k),count(*) FILTER(WHERE is_long AND id%10<>k)]) fn,
 unnest([count(*) FILTER(WHERE NOT empty AND id%10<>k),count(*) FILTER(WHERE NOT is_long AND id%10<>k)]) tn FROM targets,range(10) r(k) GROUP BY k)
SELECT assert_ok(max(greatest(f1(tp,fp,fn),f1(fn,tn,tp)))<.5,'heldout2 modulo-ID rules do not recover labels',max(greatest(f1(tp,fp,fn),f1(fn,tn,tp)))) FROM scores;
