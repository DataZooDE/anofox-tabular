.read tools/text_fixtures/tokenize_notes.sql
COPY (SELECT n.record_id,n.entity_id,n.split,n.language,n.is_long,
    count(t.token_index) token_count,
    (SELECT count(*) FROM note_window_spans s WHERE s.record_id=n.record_id) crossing_span_count,
    (SELECT coalesce(list(struct_pack(span_index:=s.span_index,label:=s.label,start:=s.start_byte,"end":=s.end_byte,
        token_start:=s.token_start,token_end:=s.token_end) ORDER BY s.span_index),[]) FROM note_window_spans s WHERE s.record_id=n.record_id) crossing_spans
    FROM notes n JOIN note_tokens t USING(record_id) GROUP BY n.record_id,n.entity_id,n.split,n.language,n.is_long ORDER BY n.record_id)
TO 'test/data/text/order_notes_windows.jsonl' (FORMAT JSON,ARRAY false);
