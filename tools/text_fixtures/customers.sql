CREATE OR REPLACE TEMP TABLE customer_rows AS
SELECT b.id,'E'||lpad(b.id::VARCHAR,4,'0') entity_id,
    entity_split('vendor',entity_id) split,CASE WHEN b.country IN ('DE','AT','CH') THEN 'DE' ELSE 'EN' END language,
    b.name company,word(b.country,'first',b.id,'contact_first')||' '||word(b.country,'last',b.id,'contact_last') person,
    b.street||' '||b.house_no street,b.postal_code,b.city,b.country,
    slug(word(b.country,'first',b.id,'contact_first')||'.'||word(b.country,'last',b.id,'contact_last'))||'@'||slug(b.base_name)||'.example' email,
    CASE WHEN b.id%3=0 THEN replace(b.phone,'+','') ELSE b.phone END phone,b.vat,b.iban,
    CASE WHEN language='DE' THEN m.canonical_de ELSE m.canonical_en END product_description,
    CASE WHEN language='DE' THEN 'Bitte Angebot und Liefertermin bestätigen.' ELSE 'Please confirm the quotation and delivery date.' END note,
    lpad((10004711+m.id)::VARCHAR,18,'0') material_number,
    (DATE '2026-01-01'+pick(20261211,b.id,'customer_date',0,300)::INTEGER)::VARCHAR order_date,
    CASE b.country WHEN 'US' THEN 'USD' WHEN 'GB' THEN 'GBP' WHEN 'CH' THEN 'CHF' WHEN 'CZ' THEN 'CZK' WHEN 'PL' THEN 'PLN' ELSE 'EUR' END currency,
    (1+pick(20261211,b.id,'customer_quantity',0,80))::VARCHAR quantity
FROM vendor_base b JOIN materials m ON m.id=pick(20261211,b.id,'customer_product',0,300);
COPY (SELECT company col_a,person col_b,street col_c,postal_code col_d,city col_e,country col_f,
    email col_g,phone col_h,vat col_i,iban col_j,product_description col_k,note col_l,material_number col_m,
    entity_id,split,language FROM customer_rows WHERE id<150 ORDER BY id)
TO 'test/data/text/customers_mixed.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT 'col_'||chr(97+i::INTEGER) column_name,
    ['company','contact_person','street','postal_code','city','country','email','phone','vat','iban','product_description','free_text_note','material_number'][i+1] semantic_type
    FROM range(13) r(i)
    UNION ALL SELECT * FROM (VALUES ('entity_id','entity_id'),('split','split'),('language','language')) ORDER BY column_name)
TO 'test/data/text/customers_mixed_truth.csv' (HEADER,NEW_LINE '\n');
-- A schema-transfer task: heldout entities disjoint from the primary extract;
-- no contact/VAT/IBAN columns, new date/currency/quantity columns, changed order.
COPY (SELECT phone col_a,material_number col_b,city col_c,company col_d,postal_code col_e,
    order_date col_f,email col_g,currency col_h,street col_i,quantity col_j,country col_k,note col_l,
    entity_id,split,language FROM customer_rows WHERE id>=150 AND split='heldout'
    ORDER BY hash(20261211::BIGINT,entity_id,'second-extract'),id LIMIT 80)
TO 'test/data/text/customers_heldout.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT 'col_'||chr(97+i::INTEGER) column_name,
    ['phone','material_number','city','company','postal_code','date','email','currency_code','street','quantity','country','free_text_note'][i+1] semantic_type
    FROM range(12) r(i)
    UNION ALL SELECT * FROM (VALUES ('entity_id','entity_id'),('split','split'),('language','language')) ORDER BY column_name)
TO 'test/data/text/customers_heldout_truth.csv' (HEADER,NEW_LINE '\n');
