-- Addresses are selected from business entities in the note's language region.
CREATE OR REPLACE TEMP TABLE note_fields AS
WITH seeds AS (
    SELECT i, CASE WHEN pick(20261211,i,'note_language',0,2)=0 THEN 'DE' ELSE 'EN' END language,
        CASE WHEN language='DE' THEN ['DE','DE','DE','AT','CH'][1+pick(20261211,i,'note_country',0,5)]
            ELSE ['GB','US'][1+pick(20261211,i,'note_country',0,2)] END country
    FROM range(440) r(i)
), business AS (
    SELECT country,list(id ORDER BY id) ids FROM vendor_base GROUP BY country
), selected AS (
    SELECT s.*, ids[1+pick(20261211,i,'note_vendor',0,len(ids))] vendor_id FROM seeds s JOIN business USING(country)
)
SELECT s.i,s.language,s.country,s.language||'-'||s.country locale,
    'E'||lpad(b.id::VARCHAR,4,'0') entity_id,entity_split('vendor',entity_id) split,
    b.street||' '||b.house_no street_address,b.postal_code,b.city,
    s.i>=400 is_long,CASE WHEN s.i%11=0 OR (s.i>=400 AND s.i%2=1) THEN 'NFD' ELSE 'NFC' END unicode_form,
    s.i%17=0 has_emoji,
    CASE WHEN language='DE' THEN strftime(DATE '2027-01-01'+pick(20261211,i,'date',0,120)::INTEGER,'%d.%m.%Y')
        ELSE strftime(DATE '2027-01-01'+pick(20261211,i,'date',0,120)::INTEGER,'%Y-%m-%d') END delivery_date
FROM selected s JOIN vendor_base b ON b.id=s.vendor_id;

CREATE OR REPLACE TEMP TABLE note_items AS
SELECT f.*, p.position,m.material_no,
    (1+pick(20261211,i,'quantity',p.position,48))::VARCHAR quantity,
    CASE WHEN language='EN' AND quantity='1' THEN 'piece'
        WHEN language='DE' THEN ['Stk.','Stück','St.'][1+pick(20261211,i,'unit',p.position,3)]
        ELSE ['pcs','pieces','units'][1+pick(20261211,i,'unit',p.position,3)] END unit,
    (CASE WHEN language='DE' THEN m.product_de ELSE m.product_en END)||
        CASE WHEN m.material_group IN ('bearing','motor') THEN ' '||m.dimension ELSE '' END product,
    CASE WHEN language='DE' THEN m.substance_de ELSE m.substance_en END substance,
    CASE WHEN m.material_group='bearing' THEN
        (SELECT b.dimensions FROM read_csv('tools/text_fixtures/vocab/bearings.csv') b WHERE b.code::VARCHAR=split_part(m.dimension,'-',1))
        WHEN m.material_group='motor' THEN '280x180x220 mm' ELSE m.dimension END dimension
FROM note_fields f,range(CASE WHEN f.is_long THEN 16 ELSE 1 END) p(position)
JOIN materials m ON m.id=pick(20261211,i,'note_material',p.position,300);

CREATE OR REPLACE TEMP TABLE note_segments AS
WITH chunks AS (
    SELECT i,0 chunk,[struct_pack(label:='',text:=CASE WHEN i<400 AND i%10=0 THEN
        CASE WHEN language='DE' THEN ['Freigabe steht noch aus.','Bitte Rücksprache halten.','Lieferschein fehlt.','Termin wird bestätigt.'][1+pick(20261211,i,'empty',0,4)]
        ELSE ['Awaiting approval.','Please call before dispatch.','Delivery note missing.','Schedule to be confirmed.'][1+pick(20261211,i,'empty',0,4)] END
        ELSE CASE WHEN has_emoji THEN '📦 ' ELSE '' END||CASE WHEN language='DE' THEN
            'Größe und Ausführung prüfen. '||['Bitte liefern: ','Für den Service benötigen wir ','Nachlieferung: ','Auftrag bestätigt: '][1+pick(20261211,i,'template',0,4)]
            ELSE 'Confirm the size and finish. '||['Please deliver: ','For the service visit we need ','Back order: ','Order confirmed: '][1+pick(20261211,i,'template',0,4)] END END)] parts
    FROM note_fields
    UNION ALL
    SELECT i,1,[struct_pack(label:='delivery_date',text:=delivery_date),struct_pack(label:='',text:=': ')] parts
    FROM note_fields WHERE NOT is_long AND i%3=0 AND i%10<>0
    UNION ALL
    SELECT i,position+10,
        [struct_pack(label:='',text:=CASE WHEN is_long THEN CASE WHEN language='DE' THEN 'Position ' ELSE 'Line ' END||(position+1)||': ' ELSE '' END),
         struct_pack(label:='quantity',text:=quantity),struct_pack(label:='',text:=' '),
         struct_pack(label:='unit',text:=unit),struct_pack(label:='',text:=' '),
         struct_pack(label:='product',text:=CASE WHEN i%7=0 THEN ascii_de(product) ELSE product END),
         struct_pack(label:='',text:=', '),struct_pack(label:='material',text:=substance),
         struct_pack(label:='',text:=', '),struct_pack(label:='dimension',text:=dimension),
         struct_pack(label:='',text:=CASE WHEN NOT is_long THEN '' WHEN language='DE' THEN
            '. Diese Position gehört zum vereinbarten Wartungsauftrag. Bitte jede Verpackung mit der Positionsnummer kennzeichnen und die Prüfung vor dem Versand dokumentieren. Eine Teillieferung ist nur nach schriftlicher Abstimmung möglich. Beschädigte Verpackungen werden bei der Warenannahme zurückgewiesen. Das Prüfprotokoll bitte dem Lieferschein beilegen. '
            ELSE '. This line belongs to the agreed maintenance order. Please label each package with its line number and document the inspection before dispatch. Partial delivery requires written approval. Damaged packaging will be rejected at goods receipt. Please attach the inspection report to the delivery note. ' END)] parts
    FROM note_items WHERE is_long OR i%10<>0
    UNION ALL
    SELECT i,100,list_concat(
        CASE WHEN NOT is_long AND i%3=0 THEN [] ELSE
        [struct_pack(label:='',text:=CASE WHEN language='DE' THEN ' Lieferung bis ' ELSE ' Delivery by ' END),
         struct_pack(label:='delivery_date',text:=delivery_date)] END,
        [struct_pack(label:='',text:=CASE WHEN language='DE' THEN ' an ' ELSE ' to ' END),
         struct_pack(label:='street',text:=CASE WHEN i%4=0 THEN replace(replace(ascii_de(street_address),'strasse','str.'),'Strasse','Str.') ELSE street_address END),
         struct_pack(label:='',text:=', '),struct_pack(label:='postal_code',text:=postal_code),struct_pack(label:='',text:=' '),
         struct_pack(label:='city',text:=city),struct_pack(label:='',text:=CASE WHEN language='DE' THEN '. Danke!' ELSE '. Thank you!' END)]) parts
    FROM note_fields WHERE is_long OR i%10<>0
), numbered AS (
    SELECT c.i,c.chunk,u.seq,u.segment.label label,
        CASE WHEN f.unicode_form='NFD' THEN to_nfd(u.segment.text) ELSE u.segment.text END text
    FROM chunks c JOIN note_fields f USING(i),unnest(parts) WITH ORDINALITY AS u(segment,seq)
)
SELECT *,coalesce(sum(strlen(text)) OVER(PARTITION BY i ORDER BY chunk,seq ROWS BETWEEN UNBOUNDED PRECEDING AND 1 PRECEDING),0)::BIGINT start_byte
FROM numbered;
CREATE OR REPLACE TEMP TABLE notes AS
SELECT 'N'||lpad(f.i::VARCHAR,4,'0') record_id,any_value(f.entity_id) entity_id,any_value(f.split) split,
    any_value(f.language) language,any_value(f.locale) locale,any_value(f.country) country,
    any_value(f.is_long) is_long,any_value(f.unicode_form) unicode_form,
    string_agg(s.text,'' ORDER BY chunk,seq) text,
    coalesce(list(struct_pack(label:=s.label,start:=start_byte,"end":=start_byte+strlen(s.text),text:=s.text) ORDER BY chunk,seq)
        FILTER(WHERE s.label<>''),[]) spans
FROM note_segments s JOIN note_fields f USING(i) GROUP BY f.i;
COPY (SELECT * FROM notes ORDER BY record_id)
TO 'test/data/text/order_notes.jsonl' (FORMAT JSON,ARRAY false);
