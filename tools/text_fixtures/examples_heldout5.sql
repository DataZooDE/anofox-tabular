-- Review only source fixtures, using independent seed 20270103.
.bail on
SET threads=1;
.mode markdown
.print 
.print ### materials_messy_heldout5.csv (original)
SELECT * FROM read_csv('test/data/text/materials_messy_heldout5.csv') WHERE record_id[4:]::INTEGER<=1260 ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### materials_messy_heldout5.csv (messy_specification)
SELECT * FROM read_csv('test/data/text/materials_messy_heldout5.csv') WHERE record_id[4:]::INTEGER>1260 ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### materials_cases_heldout5.csv (original)
SELECT * FROM read_csv('test/data/text/materials_cases_heldout5.csv') WHERE record_id[4:]::INTEGER<=1260 ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### materials_cases_heldout5.csv (messy_specification)
SELECT * FROM read_csv('test/data/text/materials_cases_heldout5.csv') WHERE record_id[4:]::INTEGER>1260 ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### materials_spec_heldout5_truth.csv (all)
SELECT * FROM read_csv('test/data/text/materials_spec_heldout5_truth.csv') ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### vendors_heldout5.csv (all)
SELECT * FROM read_csv('test/data/text/vendors_heldout5.csv') ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### vendors_heldout5_truth.csv (all)
SELECT * FROM read_csv('test/data/text/vendors_heldout5_truth.csv') ORDER BY hash(20270103::BIGINT,record_id),record_id LIMIT 20;
.print 
.print ### vendors_heldout5_hard_negatives.csv (all)
SELECT * FROM read_csv('test/data/text/vendors_heldout5_hard_negatives.csv') ORDER BY hash(20270103::BIGINT,entity_id),entity_id LIMIT 20;
.print 
.print ### gleif_de_sample_heldout5.csv (all)
SELECT * FROM read_csv('test/data/text/gleif_de_sample_heldout5.csv') ORDER BY hash(20270103::BIGINT,lei),lei LIMIT 20;
.print 
.print ### gleif_de_pairs_heldout5.csv (all)
SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout5.csv') ORDER BY hash(20270103::BIGINT,pair_id),pair_id LIMIT 20;
