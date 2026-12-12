-- Shared audit normalization, not a model or a learned matching rule.
CREATE OR REPLACE MACRO match_surface(s) AS
    trim(regexp_replace(lower(nfc_normalize(s)), '[^\p{L}\p{N}]+', ' ', 'g'));
CREATE OR REPLACE MACRO name_tokens(s) AS
    list_sort(list_distinct(regexp_extract_all(lower(nfc_normalize(s)), '[\p{L}\p{N}]+')));
-- Token overlap is set Jaccard, including legal-form tokens; no stopword list.
CREATE OR REPLACE MACRO token_overlap(a,b) AS
    len(list_intersect(name_tokens(a),name_tokens(b)))::DOUBLE /
    nullif(len(list_distinct(list_concat(name_tokens(a),name_tokens(b)))),0);
