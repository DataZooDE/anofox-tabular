-- Intentional online refresh from immutable recordlinkage v0.16 source.
-- The initial source was extracted from the downloaded recordlinkage==0.16
-- wheel and independently compared byte-for-byte with this URL.
.bail on
LOAD httpfs;
SET VARIABLE febrl_input = coalesce(getvariable('febrl_input'),
    'https://raw.githubusercontent.com/J535D165/recordlinkage/b93d97641952f8c85106be5794ca93b1f1298fbc/recordlinkage/datasets/febrl/dataset1.csv');
COPY (SELECT content FROM read_blob(getvariable('febrl_input')))
TO 'tools/text_fixtures/sources/febrl_dataset1.csv' (FORMAT BLOB);
