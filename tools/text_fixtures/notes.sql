-- Addresses are selected from business entities in the note's language region.
CREATE OR REPLACE TEMP TABLE note_fields AS
WITH seeds AS (
    SELECT i, CASE WHEN pick(20261211,i,'note_language',0,2)=0 THEN 'DE' ELSE 'EN' END language,
        CASE WHEN language='DE' THEN ['DE','DE','DE','AT','CH'][1+pick(20261211,i,'note_country',0,5)]
            ELSE ['GB','US'][1+pick(20261211,i,'note_country',0,2)] END country
    FROM range(440) r(i)
), business AS (
    SELECT b.country,entity_split('vendor','E'||lpad(id::VARCHAR,4,'0')) split,list(id ORDER BY id) ids FROM vendor_base b JOIN read_csv('tools/text_fixtures/vocab/locations.csv',all_varchar=true) l ON b.country=l.country AND b.city=l.city WHERE l.location_id::INTEGER%2=CASE split WHEN 'validation' THEN 0 ELSE 1 END GROUP BY b.country,split
), selected AS (
    SELECT s.*, ids[1+pick(20261211,i,'note_vendor',0,len(ids))] vendor_id FROM seeds s JOIN business ON s.country=business.country AND business.split=entity_split('note-selection',i::VARCHAR)
)
SELECT s.i,s.language,s.country,s.language||'-'||s.country locale,
    'E'||lpad(b.id::VARCHAR,4,'0') entity_id,entity_split('vendor',entity_id) split,
    b.street||' '||b.house_no street_address,b.postal_code,b.city,
    s.i>=400 is_long,CASE WHEN s.i%11=0 OR (s.i>=400 AND s.i%2=1) THEN 'NFD' ELSE 'NFC' END unicode_form,
    s.i%17=0 has_emoji,split||'-'||language||'-'||(i%3) template_id,
    CASE WHEN language='DE' THEN strftime(DATE '2027-01-01'+pick(20261211,i,'date',0,120)::INTEGER,'%d.%m.%Y')
        ELSE strftime(DATE '2027-01-01'+pick(20261211,i,'date',0,120)::INTEGER,'%Y-%m-%d') END delivery_date
FROM selected s JOIN vendor_base b ON b.id=s.vendor_id;

CREATE OR REPLACE TEMP TABLE note_items AS
SELECT f.*, p.position,m.material_no,
    (1+pick(20261211,i,'quantity',p.position,48))::VARCHAR quantity,
    CASE WHEN split='heldout' AND language='DE' THEN ['Stck.','Stk','Exemplare'][1+pick(20261211,i,'unit',p.position,3)] WHEN split='heldout' THEN ['ea.','items','pc'][1+pick(20261211,i,'unit',p.position,3)] WHEN language='EN' AND quantity='1' THEN 'piece'
        WHEN language='DE' THEN ['Stk.','Stück','St.'][1+pick(20261211,i,'unit',p.position,3)]
        ELSE ['pcs','pieces','units'][1+pick(20261211,i,'unit',p.position,3)] END unit,
    (CASE WHEN language='DE' THEN m.product_de ELSE m.product_en END)||
        CASE WHEN m.material_group IN ('bearing','motor') THEN ' '||CASE WHEN language='DE' THEN de_spec(m.dimension) ELSE m.dimension END ELSE '' END product,
    CASE WHEN split='heldout' THEN (SELECT CASE WHEN language='DE' THEN heldout_de ELSE heldout_en END FROM read_csv('tools/text_fixtures/vocab/note_substances.csv') v WHERE v.text_en=m.substance_en) WHEN language='DE' THEN m.substance_de ELSE m.substance_en END substance,
    CASE WHEN m.material_group='bearing' THEN
        (SELECT b.dimensions FROM read_csv('tools/text_fixtures/vocab/bearings.csv') b WHERE b.code::VARCHAR=split_part(m.dimension,'-',1))
        WHEN m.material_group='motor' THEN (SELECT frame FROM read_csv('tools/text_fixtures/vocab/motor_frames.csv') v WHERE v.power=m.dimension) ELSE m.dimension END dimension
FROM note_fields f,range(CASE WHEN f.is_long THEN 16 ELSE 1 END) p(position)
JOIN materials m ON m.id=pick(20261211,i,'note_material',p.position,300);

CREATE OR REPLACE TEMP TABLE note_segments AS
WITH chunks AS (
    SELECT i,0 chunk,[struct_pack(label:='',text:=CASE WHEN i<400 AND i%10=0 THEN
        CASE WHEN split='heldout' THEN CASE WHEN language='DE' THEN ['Die Freigabe wurde zurückgezogen.','Rückmeldung der Werkstatt abwarten.','Unterlagen sind noch unvollständig.'][1+i%3]
            ELSE ['The request has been withdrawn.','Awaiting feedback from the workshop.','Supporting documents are incomplete.'][1+i%3] END
        ELSE CASE WHEN language='DE' THEN ['Freigabe steht noch aus.','Bitte Rücksprache halten.','Lieferschein fehlt.'][1+i%3]
            ELSE ['Awaiting approval.','Please call before dispatch.','Delivery note missing.'][1+i%3] END END
        ELSE CASE WHEN has_emoji THEN '📦 ' ELSE '' END||CASE WHEN split='heldout' THEN
            CASE WHEN language='DE' THEN 'Außenmaß prüfen; größere Ausführung beachten. '||['Für die Instandsetzung vorgemerkt. ','Abruf aus dem Rahmenauftrag. ','Bedarf der Montageabteilung. '][1+i%3]
            ELSE 'Check the outer measurements and coating. '||['Reserved for the repair visit. ','Call-off against the framework order. ','Assembly department requisition. '][1+i%3] END
        ELSE CASE WHEN language='DE' THEN 'Größe und Ausführung prüfen. '||['Bitte liefern. ','Nachlieferung erforderlich. ','Auftrag bestätigt. '][1+i%3]
            ELSE 'Confirm the size and finish. '||['Please deliver. ','Back order required. ','Order confirmed. '][1+i%3] END END END)] parts FROM note_fields
    UNION ALL
    SELECT i,CASE i%3 WHEN 0 THEN 2 WHEN 1 THEN 25 ELSE 100 END,
        [struct_pack(label:='',text:=CASE WHEN split='heldout' THEN CASE WHEN language='DE' THEN 'Warenannahme: ' ELSE 'Receiving dock: ' END ELSE CASE WHEN language='DE' THEN 'Lieferadresse: ' ELSE 'Deliver to: ' END END),
         struct_pack(label:='street',text:=CASE WHEN i%4=0 THEN replace(replace(ascii_de(street_address),'strasse','str.'),'Strasse','Str.') ELSE street_address END),
         struct_pack(label:='',text:=', '),struct_pack(label:='postal_code',text:=postal_code),struct_pack(label:='',text:=' '),struct_pack(label:='city',text:=city),struct_pack(label:='',text:='. ')]
    FROM note_fields WHERE is_long OR i%10<>0
    UNION ALL
    SELECT i,CASE WHEN i%2=0 THEN 3 ELSE 101 END,
        [struct_pack(label:='',text:=CASE WHEN split='heldout' THEN CASE WHEN language='DE' THEN 'Zugesagter Eingang am ' ELSE 'Expected arrival on ' END ELSE CASE WHEN language='DE' THEN 'Lieferung bis ' ELSE 'Delivery by ' END END),
         struct_pack(label:='delivery_date',text:=delivery_date),struct_pack(label:='',text:='. ')] FROM note_fields WHERE is_long OR i%10<>0
    UNION ALL
    SELECT i,position*2+10,list_concat(
        [struct_pack(label:='',text:=CASE WHEN is_long THEN CASE WHEN language='DE' THEN 'Position ' ELSE 'Line ' END||(position+1)||': ' ELSE '' END)],
        CASE WHEN (split='heldout' AND i%2=0) OR (split='validation' AND i%3=0) THEN
        [struct_pack(label:='product',text:=CASE WHEN i%7=0 THEN ascii_de(product) ELSE product END),struct_pack(label:='',text:=', '),struct_pack(label:='material',text:=substance),
         struct_pack(label:='',text:=', '),struct_pack(label:='dimension',text:=dimension),struct_pack(label:='',text:='; '),struct_pack(label:='quantity',text:=quantity),struct_pack(label:='',text:=' '),struct_pack(label:='unit',text:=unit)]
        ELSE [struct_pack(label:='quantity',text:=quantity),struct_pack(label:='',text:=' '),struct_pack(label:='unit',text:=unit),struct_pack(label:='',text:=' '),
         struct_pack(label:='product',text:=CASE WHEN i%7=0 THEN ascii_de(product) ELSE product END),struct_pack(label:='',text:=', '),struct_pack(label:='material',text:=substance),struct_pack(label:='',text:=', '),struct_pack(label:='dimension',text:=dimension)] END,
        [struct_pack(label:='',text:=CASE WHEN NOT is_long THEN '. ' WHEN split='heldout' THEN CASE WHEN language='DE' THEN
            '. Die Ware wird für eine geplante Reparatur benötigt. Für jede Position muss ein separates Prüfzeugnis vorliegen. Vor Anlieferung bitte die Warenannahme benachrichtigen. Änderungen an der Ausführung sind mit der Werkstatt abzustimmen. Verpackung und Kennzeichnung müssen eine eindeutige Zuordnung zum Auftrag ermöglichen. '
            ELSE '. These goods are required for a scheduled repair. Each line needs a separate inspection certificate. Notify the receiving team before arrival. Changes to the specification must be agreed with the workshop. Packaging and identification must allow each part to be traced to this requisition. ' END
        ELSE CASE WHEN language='DE' THEN
            '. Diese Position gehört zum vereinbarten Wartungsauftrag. Bitte jede Verpackung mit der Positionsnummer kennzeichnen und die Prüfung vor dem Versand dokumentieren. Eine Teillieferung ist nur nach schriftlicher Abstimmung möglich. Beschädigte Verpackungen werden bei der Warenannahme zurückgewiesen. Das Prüfprotokoll bitte dem Lieferschein beilegen. '
            ELSE '. This line belongs to the agreed maintenance order. Please label each package with its line number and document the inspection before dispatch. Partial delivery requires written approval. Damaged packaging will be rejected at goods receipt. Please attach the inspection report to the delivery note. ' END END)])
    FROM note_items WHERE is_long OR i%10<>0
), numbered AS (
    SELECT c.i,c.chunk,u.seq,u.segment.label label,
        CASE WHEN f.unicode_form='NFD' THEN to_nfd(u.segment.text) ELSE u.segment.text END text
    FROM chunks c JOIN note_fields f USING(i),unnest(parts) WITH ORDINALITY AS u(segment,seq)
)
SELECT *,coalesce(sum(strlen(text)) OVER(PARTITION BY i ORDER BY chunk,seq ROWS BETWEEN UNBOUNDED PRECEDING AND 1 PRECEDING),0)::BIGINT start_byte
FROM numbered;
CREATE OR REPLACE TEMP TABLE notes AS
SELECT 'N'||lpad(row_number() OVER(ORDER BY hash(20261211::BIGINT,f.i,'record-id'),f.i)::VARCHAR,4,'0') record_id,any_value(f.entity_id) entity_id,any_value(f.split) split,
    any_value(f.language) language,any_value(f.locale) locale,any_value(f.country) country,
    any_value(f.template_id) template_id,any_value(f.is_long) is_long,any_value(f.unicode_form) unicode_form,
    string_agg(s.text,'' ORDER BY chunk,seq) text,
    coalesce(list(struct_pack(label:=s.label,start:=start_byte,"end":=start_byte+strlen(s.text),text:=s.text) ORDER BY chunk,seq)
        FILTER(WHERE s.label<>''),[]) spans
FROM note_segments s JOIN note_fields f USING(i) GROUP BY f.i;
COPY (SELECT * FROM notes ORDER BY record_id)
TO 'test/data/text/order_notes.jsonl' (FORMAT JSON,ARRAY false);
