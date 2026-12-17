-- 1100 person/customer entities: 400 duplicate clusters plus 700 singletons.
-- Authored challenge groups are explicit source truth, never inferred from scores.
CREATE TEMP TABLE d3_entities AS
WITH plan AS (
 SELECT id,CASE WHEN id%4<2 THEN 'DE' ELSE 'GB' END country,
 CASE WHEN id<400 THEN id//2 ELSE id END group_key,
 CASE WHEN id<160 THEN 'same_name_different_person' WHEN id<320 THEN 'same_address_different_unit'
 WHEN id<360 THEN 'family_members' WHEN id<400 THEN 'lookalike_company' ELSE 'ordinary' END challenge,
 CASE WHEN id<160 THEN id-id%2 ELSE id END person_key,
 CASE WHEN id>=320 AND id<360 THEN id-id%2 ELSE person_key END family_key,
 CASE WHEN id>=160 AND id<360 THEN id-id%2 ELSE id END address_key
 FROM range(1100) r(id)
), fields AS (
 SELECT *,word(country,'first',person_key+890000,'dev-first') given_name,
 CASE WHEN id<160 AND country='DE' THEN 'Müller' ELSE word(country,'last',family_key+890000,'dev-last') END family_name,
 word(country,'street',address_key+890000,'dev-street') road,
 (1+pick(202612220801,address_key,'house',0,180))::VARCHAR house_no,
 location(country,address_key+890000,'dev-location') addr,
 CASE WHEN challenge='same_address_different_unit' THEN (1+id%2)::VARCHAR
 ELSE (1+pick(202612220801,address_key,'unit',0,80))::VARCHAR END unit,
 CASE WHEN challenge='lookalike_company' THEN
 CASE WHEN country='DE' THEN ['Föhrenbank','Föhrenbahn'][1+id%2]||' Dienstleistungen GmbH'
 ELSE ['Brackenflint Financial','Brackenflint Freight'][1+id%2]||' Services Ltd' END
 WHEN pick(202612220801,id,'b2b',0,100)<30 THEN
 CASE WHEN country='DE' THEN 'Ulmenschanze ' ELSE 'Silverthicket ' END||word(country,'supplier_trade',id+890000,'dev-trade')||' '||word(country,'legal',id+890000,'dev-legal') END company
 FROM plan
)
SELECT *, 'H8C-'||sha256('202612220801/customer/'||id) entity_id,
 given_name||' '||family_name person,road||' '||house_no street,
 addr.postal_code postal_code,addr.city city,
 slug(given_name||'.'||family_name)||'.'||id||'@customer.example' email,
 city_phone(country,addr.city,890000+id) phone,
 CASE WHEN company IS NOT NULL THEN vat(country,890000+id) END vat,
 CASE WHEN pick(202612220801,id,'has-iban',0,100)<35 THEN
 CASE WHEN country='DE' THEN make_iban('DE',digits(202612220801,id,'bban',18))
 ELSE make_iban('GB','TEST'||digits(202612220801,id,'bban',14)) END END iban,
 'H8A-'||sha256(country||'|'||road||'|'||house_no||'|'||unit||'|'||addr.postal_code||'|'||addr.city) address_entity_id,
 country_language(country) language
FROM fields;
CREATE TEMP TABLE d3_observations AS
WITH versions AS (
 SELECT *,variant,CASE WHEN variant=0 THEN 'canonical' ELSE
 ['typo','transliteration','swapped_name','initial','case','abbreviation','unchanged','address_typo'][1+pick(202612220801,id,'noise-kind',variant,8)] END noise,
 'H8R'||lpad(row_number() OVER(ORDER BY hash(202612220801::BIGINT,id,variant,'record'),id,variant)::VARCHAR,4,'0') record_id
 FROM d3_entities,range(CASE WHEN id<400 THEN 2 ELSE 1 END) r(variant)
), noisy AS (
 SELECT * EXCLUDE(person,street,email,phone,unit),
 CASE noise WHEN 'typo' THEN typo(person) WHEN 'transliteration' THEN ascii_de(person)
 WHEN 'swapped_name' THEN family_name||', '||given_name WHEN 'initial' THEN given_name[1]||'. '||family_name
 WHEN 'case' THEN upper(person) ELSE person END person,
 CASE noise WHEN 'abbreviation' THEN replace(replace(replace(replace(street,'straße','str.'),'Straße','Str.'),'Street','St.'),'Road','Rd.')
 WHEN 'address_typo' THEN typo(road)||' '||house_no WHEN 'case' THEN upper(street) ELSE street END street,
 CASE WHEN variant=1 AND id%10=0 THEN 'new.'||email ELSE email END email,
 CASE WHEN variant=1 AND id%10=1 THEN city_phone(country,city,790000+id) ELSE phone END new_phone,
 unit,
 row_number() OVER(ORDER BY hash(202612220801::BIGINT,id,variant,'missing-phone'),id,variant) phone_rank,
 row_number() OVER(ORDER BY hash(202612220801::BIGINT,id,variant,'missing-email'),id,variant) email_rank,
 -- Preserve units on canonical apartment challenge rows, with exact global rate.
 row_number() OVER(ORDER BY (challenge='same_address_different_unit' AND variant=0),hash(202612220801::BIGINT,id,variant,'missing-unit'),id,variant) unit_rank
 FROM versions
)
SELECT * EXCLUDE(email,new_phone,unit),CASE WHEN email_rank>300 THEN email END email,
 CASE WHEN phone_rank>450 THEN CASE WHEN pick(202612220801,id,'phone-format',variant,2)=0 THEN regexp_replace(new_phone,'[^+0-9]','','g')
 WHEN country='DE' THEN '0'||substring(new_phone,5) ELSE '0'||substring(new_phone,5) END END phone,
 CASE WHEN unit_rank>900 THEN unit END unit,
 'heldout8' split
FROM noisy;
COPY (SELECT record_id,person,company,street,unit,postal_code,city,country,email,phone,vat,iban,split,language
 FROM d3_observations ORDER BY record_id) TO 'test/data/text/match_heldout8/customers.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT record_id,entity_id FROM d3_observations ORDER BY record_id)
TO 'test/data/text/match_heldout8/customers_truth.csv' (HEADER);
COPY (SELECT record_id,entity_id,address_entity_id,id source_row,variant,noise,challenge,
 variant=1 AND id%10=0 email_changed,variant=1 AND id%10=1 phone_changed
 FROM d3_observations ORDER BY record_id) TO 'test/data/text/match_heldout8/customer_cases.csv' (HEADER);
COPY (SELECT entity_id,address_entity_id,id source_row,person,company,street,unit,postal_code,city,country,
 '202612220801' generation_seed,'synthetic:erpl-sap-demo-ported-vocabulary' source
 FROM d3_entities ORDER BY entity_id) TO 'test/data/text/match_heldout8/customer_entities.csv' (HEADER);
