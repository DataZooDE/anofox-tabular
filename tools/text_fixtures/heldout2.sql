-- Fresh authored commerce wording, seed 20261219. No model-derived templates.
CREATE OR REPLACE TEMP TABLE h2_fields AS
WITH seeds AS (SELECT i,CASE WHEN pick(20261219,i,'language',0,2)=0 THEN 'DE' ELSE 'EN' END language FROM range(220) r(i)),
places AS (SELECT language,list(struct_pack(country,city,postal_code,street) ORDER BY city) addresses FROM read_csv('tools/text_fixtures/vocab/heldout2_places.csv',all_varchar=true) GROUP BY language)
SELECT i,s.language,'H2E-'||sha256('20261219/entity/'||i) entity_id,'heldout2' split,
 addresses[1+pick(20261219,i,'address',0,len(addresses))] addr,
 s.language||'-'||(addr).country locale,(addr).country country,
 (addr).street||' '||(1+pick(20261219,i,'house',0,90)) street,
 i>=200 is_long,i<200 AND i%10=0 is_empty,
 CASE WHEN i%11=0 THEN 'NFD' ELSE 'NFC' END unicode_form,
 'h2-'||s.language||'-'||(i%4) template_id,
 CASE WHEN s.language='DE' THEN strftime(DATE '2027-06-01'+pick(20261219,i,'date',0,90)::INTEGER,'%d.%m.%Y')
 ELSE strftime(DATE '2027-06-01'+pick(20261219,i,'date',0,90)::INTEGER,'%d %B %Y') END delivery_date
FROM seeds s JOIN places USING(language);
CREATE OR REPLACE TEMP TABLE h2_items AS
WITH vocab AS (SELECT row_number() OVER(ORDER BY product_en)-1 id,* FROM read_csv('tools/text_fixtures/vocab/heldout2_items.csv'))
SELECT f.*,position,(1+pick(20261219,i,'quantity',position,36))::VARCHAR quantity,
 CASE WHEN language='DE' THEN product_de ELSE product_en END product,
 CASE WHEN language='DE' THEN material_de ELSE material_en END substance,
 CASE WHEN language='DE' THEN de_spec(dimension) ELSE replace(dimension,'Körnung','grain size') END dimension,
 CASE WHEN language='DE' THEN unit_de ELSE unit_en END unit
FROM h2_fields f,range(CASE WHEN is_long THEN 16 ELSE 1 END) p(position)
JOIN vocab ON vocab.id=pick(20261219,i,'item',position,8);
CREATE OR REPLACE TEMP TABLE h2_segments AS
WITH chunks AS (
 SELECT i,0 chunk,[struct_pack(label:='',text:=CASE WHEN is_empty THEN
 CASE WHEN language='DE' THEN ['Der Beleg wurde zur Klärung zurückgegeben.','Die Rücksendung ist bereits abgeschlossen.','Der Vorgang bleibt bis zur internen Prüfung gesperrt.','Eine erneute Bestellung ist derzeit nicht vorgesehen.'][1+i%4]
 ELSE ['The paperwork has been returned for clarification.','The return has already been completed.','This request is on hold pending an internal review.','No repeat purchase is currently planned.'][1+i%4] END
 ELSE CASE WHEN i%17=0 THEN '📋 ' ELSE '' END||CASE WHEN language='DE' THEN
 ['Für die nächste Sammelbestellung ist Folgendes aufzunehmen. ','Nach Abgleich mit dem Werkstattbestand fehlt noch Folgendes. ','Die folgende Ergänzung ist dem Abruf zuzuordnen. ','Zur Vorbereitung der Reparatur bitte folgende Waren bereitstellen. '][1+i%4]
 ELSE ['Please include the following in the next consolidated purchase. ','The workshop stock check identified the following shortage. ','Allocate the following additions to the call-off. ','Please set aside the following goods for the repair preparation. '][1+i%4] END END)] parts FROM h2_fields
 UNION ALL
 SELECT i,CASE i%3 WHEN 0 THEN 2 WHEN 1 THEN 25 ELSE 100 END,
 [struct_pack(label:='',text:=CASE WHEN language='DE' THEN 'Entladestelle für diese Sendung: ' ELSE 'Unloading point for this consignment: ' END),
 struct_pack(label:='street',text:=street),struct_pack(label:='',text:=', '),struct_pack(label:='postal_code',text:=addr.postal_code),struct_pack(label:='',text:=' '),struct_pack(label:='city',text:=addr.city),struct_pack(label:='',text:='. ')] FROM h2_fields WHERE NOT is_empty
 UNION ALL
 SELECT i,CASE WHEN i%2=0 THEN 3 ELSE 101 END,
 [struct_pack(label:='',text:=CASE WHEN language='DE' THEN 'Benötigt spätestens am ' ELSE 'Required no later than ' END),struct_pack(label:='delivery_date',text:=delivery_date),struct_pack(label:='',text:='. ')] FROM h2_fields WHERE NOT is_empty
 UNION ALL
 SELECT i,10+position*2,list_concat(
 [struct_pack(label:='',text:=CASE WHEN is_long THEN CASE WHEN language='DE' THEN 'Bestellzeile ' ELSE 'Requisition line ' END||(position+1)||': ' ELSE '' END)],
 CASE WHEN i%4 IN (0,1) THEN
 [struct_pack(label:='quantity',text:=quantity),struct_pack(label:='',text:=' '),struct_pack(label:='unit',text:=unit),
 struct_pack(label:='',text:=CASE WHEN language='EN' AND unit='pcs.' THEN ' of ' ELSE ' ' END),struct_pack(label:='product',text:=product),
 struct_pack(label:='',text:=', '),struct_pack(label:='dimension',text:=dimension),struct_pack(label:='',text:=CASE WHEN language='DE' THEN ', Werkstoff ' ELSE ', made from ' END),struct_pack(label:='material',text:=substance),struct_pack(label:='',text:='. ')]
 ELSE list_concat([struct_pack(label:='product',text:=product),struct_pack(label:='',text:=' ('),struct_pack(label:='material',text:=substance),struct_pack(label:='',text:='), '),struct_pack(label:='dimension',text:=dimension),
 struct_pack(label:='',text:=CASE WHEN i%4=2 THEN CASE WHEN language='DE' THEN '; Menge: ' ELSE '; quantity: ' END ELSE CASE WHEN language='DE' THEN '; je ' ELSE '; each ' END END),
 struct_pack(label:='quantity',text:=quantity),struct_pack(label:='',text:=' '),struct_pack(label:='unit',text:=unit)],
 -- A written abbreviation's period is also the sentence terminator. SI symbols
 -- have no abbreviation dot; sentence punctuation is a separate unlabelled part.
 [struct_pack(label:='',text:=CASE WHEN ends_with(unit,'.') THEN ' ' ELSE '. ' END)]) END,
 [struct_pack(label:='',text:=CASE WHEN NOT is_long THEN '' WHEN language='DE' THEN
 'Für diese Bestellzeile gilt die mit dem Einkauf vereinbarte Ausführung. Abweichende Werkstoffe sind vorab zur Freigabe vorzulegen. Die Verpackung soll eine getrennte Entnahme ermöglichen. Bitte die Begleitunterlagen gut sichtbar anbringen und die Anzahl der Packstücke auf dem Versandbeleg vermerken. Die Wareneingangsprüfung erfolgt nach dem Auspacken. '
 ELSE 'The specification agreed with purchasing applies to this requisition line. Alternative materials require approval before dispatch. Packaging should allow the parts to be removed separately. Attach the supporting paperwork in a visible position and record the number of packages on the shipping document. Incoming inspection will take place after unpacking. ' END)]) parts
 FROM h2_items WHERE NOT is_empty
), segments AS (
 SELECT c.i,chunk,ord,s.label,CASE WHEN unicode_form='NFD' THEN to_nfd(s.text) ELSE s.text END text FROM chunks c JOIN h2_fields USING(i),unnest(parts) WITH ORDINALITY u(s,ord)
)
SELECT *,coalesce(sum(strlen(text)) OVER(PARTITION BY i ORDER BY chunk,ord ROWS BETWEEN UNBOUNDED PRECEDING AND 1 PRECEDING),0)::BIGINT start_byte FROM segments;
CREATE OR REPLACE TEMP TABLE heldout2_notes AS
SELECT 'H2N'||lpad(row_number() OVER(ORDER BY hash(20261219::BIGINT,i,'record-id'),i)::VARCHAR,4,'0') record_id,
 any_value(entity_id) entity_id,any_value(split) split,any_value(language) language,any_value(locale) locale,any_value(country) country,
 any_value(template_id) template_id,any_value(is_long) is_long,any_value(unicode_form) unicode_form,
 string_agg(s.text,'' ORDER BY chunk,ord) text,
 coalesce(list(struct_pack(label:=label,start:=start_byte,"end":=start_byte+strlen(s.text),text:=s.text) ORDER BY chunk,ord) FILTER(WHERE label<>''),[]) spans
FROM h2_segments s JOIN h2_fields USING(i) GROUP BY i;
COPY (SELECT * FROM heldout2_notes ORDER BY record_id) TO 'test/data/text/order_notes_heldout2.jsonl' (FORMAT JSON,ARRAY false);
-- Reuse the exact original SQL tokenizer; restore the original notes relation.
CREATE OR REPLACE TEMP TABLE original_notes AS SELECT * FROM notes;
CREATE OR REPLACE TEMP TABLE notes AS SELECT * FROM heldout2_notes;
.read tools/text_fixtures/tokenize_notes.sql
COPY (SELECT n.record_id,n.entity_id,n.split,n.language,n.is_long,count(t.token_index) token_count,
 (SELECT count(*) FROM note_window_spans s WHERE s.record_id=n.record_id) crossing_span_count,
 (SELECT coalesce(list(struct_pack(span_index:=s.span_index,label:=s.label,start:=s.start_byte,"end":=s.end_byte,token_start:=s.token_start,token_end:=s.token_end) ORDER BY s.span_index),[]) FROM note_window_spans s WHERE s.record_id=n.record_id) crossing_spans
 FROM notes n JOIN note_tokens t USING(record_id) GROUP BY ALL ORDER BY record_id)
TO 'test/data/text/order_notes_heldout2_windows.jsonl' (FORMAT JSON,ARRAY false);
CREATE OR REPLACE TEMP TABLE notes AS SELECT * FROM original_notes;
