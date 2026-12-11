CREATE OR REPLACE TEMP TABLE vocab_words AS
    SELECT country, kind, list(word ORDER BY word_id::INTEGER) words
    FROM read_csv('tools/text_fixtures/vocab/words.csv') GROUP BY country, kind;
CREATE OR REPLACE TEMP TABLE vocab_locations AS
    SELECT country, list(struct_pack(postal_code,city) ORDER BY location_id::INTEGER) places
    FROM read_csv('tools/text_fixtures/vocab/locations.csv', all_varchar=true) GROUP BY country;
CREATE OR REPLACE TEMP TABLE unicode_decomposition AS
    SELECT * FROM read_csv('tools/text_fixtures/vocab/unicode_decomposition.csv',all_varchar=true);
