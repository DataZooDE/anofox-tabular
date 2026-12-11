-- Annotation audit only; never edits a fixture. Undotted legacy spellings are
-- reported separately from a written period accidentally omitted from gold.
CREATE OR REPLACE TEMP TABLE unit_audit AS
WITH units AS (
 SELECT record_id,split,s.text unit,s.start,s."end",text,
 decode(blob_slice(encode(text),s."end",least(s."end"+1,strlen(text)))) next_byte
 FROM (SELECT * FROM read_json('test/data/text/order_notes.jsonl') UNION ALL SELECT * FROM read_json('test/data/text/order_notes_heldout2.jsonl')),unnest(spans) u(s) WHERE s.label='unit'
)
SELECT split,count(*) unit_spans,
 count(*) FILTER(WHERE unit IN ('Stk','Stck','St','Pkt','Ktn','pc','pcs','ea','ctns') AND next_byte='.') omitted_written_period,
 count(*) FILTER(WHERE unit IN ('kg.','mm.','m.')) dotted_si_gold,
 count(*) FILTER(WHERE unit IN ('Stk','Stck','St','Pkt','Ktn','pc','pcs','ea','ctns') AND next_byte<>'.') undotted_abbreviation_spellings
FROM units GROUP BY split;
