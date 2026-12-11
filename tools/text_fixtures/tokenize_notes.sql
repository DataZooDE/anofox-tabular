-- Cased BERT WordPiece reference for this Latin-script fixture corpus.
-- No accent stripping / NFC conversion: offsets refer to ORIGINAL input bytes.
-- [CLS]/[SEP] are excluded: windows refer to 256 content tokens, stride 192.
CREATE OR REPLACE TEMP TABLE wp_vocab AS
SELECT token FROM read_csv('tools/text_fixtures/sources/bert_multilingual_cased_vocab.txt',
    header=false,columns={'token':'VARCHAR'},delim='\t',quote='',escape='');
CREATE OR REPLACE TEMP TABLE note_lexemes AS
WITH parts AS (
    SELECT record_id,part,ordinal FROM notes,
        unnest(regexp_extract_all(text,'\s+|[\p{L}\p{N}\p{M}]+|[^\s]')) WITH ORDINALITY u(part,ordinal)
), offsets AS (
    SELECT *,coalesce(sum(strlen(part)) OVER(PARTITION BY record_id ORDER BY ordinal ROWS BETWEEN UNBOUNDED PRECEDING AND 1 PRECEDING),0)::BIGINT byte_start
    FROM parts
)
SELECT * FROM offsets WHERE NOT regexp_full_match(part,'\s+');
-- Segment each distinct word once, then reuse it for all occurrences.
CREATE OR REPLACE TEMP TABLE wp_words AS
WITH RECURSIVE words AS (SELECT DISTINCT part word FROM note_lexemes),
steps(word,pos,token,from_pos) AS (
    SELECT word,0::BIGINT,NULL::VARCHAR,0::BIGINT FROM words
    UNION ALL
    SELECT s.word,coalesce(best.stop,length(s.word)),coalesce(best.token,'[UNK]'),s.pos
    FROM steps s LEFT JOIN LATERAL (
        SELECT n.stop,v.token FROM range(s.pos+1,length(s.word)+1) n(stop)
        JOIN wp_vocab v ON v.token=CASE WHEN s.pos=0 THEN '' ELSE '##' END||substring(s.word,s.pos+1,n.stop-s.pos)
        WHERE length(s.word)<=100 ORDER BY n.stop DESC LIMIT 1
    ) best ON true WHERE s.pos<length(s.word)
)
SELECT word,CASE WHEN bool_or(token='[UNK]') THEN [{'start_char':0::BIGINT,'stop_char':length(word),'token':'[UNK]'}]
    ELSE list(struct_pack(start_char:=from_pos,stop_char:=pos,token:=token) ORDER BY from_pos) END pieces
FROM steps WHERE token IS NOT NULL GROUP BY word;
CREATE OR REPLACE TEMP TABLE note_tokens AS
SELECT l.record_id,row_number() OVER(PARTITION BY record_id ORDER BY ordinal,p.start_char)-1 token_index,
    l.byte_start+strlen(substring(l.part,1,p.start_char)) start_byte,
    l.byte_start+strlen(substring(l.part,1,p.stop_char)) end_byte,p.token
FROM note_lexemes l JOIN wp_words w ON w.word=l.part,unnest(w.pieces) u(p);
CREATE OR REPLACE TEMP TABLE note_window_spans AS
WITH mapped AS (
    SELECT n.record_id,u.span_index,s.label,s.start start_byte,s."end" end_byte,
        min(t.token_index) token_start,max(t.token_index)+1 token_end
    FROM notes n,unnest(spans) WITH ORDINALITY u(s,span_index)
    JOIN note_tokens t ON t.record_id=n.record_id AND t.start_byte<s."end" AND t.end_byte>s.start
    GROUP BY n.record_id,u.span_index,s.label,s.start,s."end"
)
SELECT * FROM mapped WHERE EXISTS (
    SELECT 1 FROM range(0,100) r(k)
    WHERE (256+192*k>token_start AND 256+192*k<token_end)
       OR (192+192*k>token_start AND 192+192*k<token_end)
);
