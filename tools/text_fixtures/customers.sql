CREATE OR REPLACE TEMP TABLE customer_rows AS
SELECT b.id,'E'||lpad(b.id::VARCHAR,4,'0') entity_id,
    entity_split('vendor',entity_id) split,country_language(b.country) language,
    b.name company,word(b.country,'first',b.id,'contact_first')||' '||word(b.country,'last',b.id,'contact_last') person,
    b.street||' '||b.house_no street,b.postal_code,b.city,b.country,
    slug(word(b.country,'first',b.id,'contact_first')||'.'||word(b.country,'last',b.id,'contact_last'))||'@'||slug(b.base_name)||'.example' email,
    CASE WHEN b.id%3=0 THEN replace(b.phone,'+','') ELSE b.phone END phone,b.vat,b.iban,
    CASE WHEN language='DE' THEN m.product_de||' / '||de_spec(m.dimension)||' / '||m.substance_de ELSE m.product_en||' / '||m.dimension||' / '||m.substance_en END product_description,

    lpad((10004711+m.id)::VARCHAR,18,'0') material_number,
    (DATE '2027-01-01'+pick(20261211,b.id,'customer_date',0,300)::INTEGER)::VARCHAR order_date,
    CASE b.country WHEN 'US' THEN 'USD' WHEN 'GB' THEN 'GBP' WHEN 'CH' THEN 'CHF' WHEN 'CZ' THEN 'CZK' WHEN 'PL' THEN 'PLN' ELSE 'EUR' END currency,
    (1+pick(20261211,b.id,'customer_quantity',0,80))::VARCHAR quantity,
    CASE language WHEN 'DE' THEN ['Bitte Liefertermin bestätigen: ','Angebot benötigt bis ','Wartungsbedarf zum '][1+b.id%3] WHEN 'PL' THEN 'Prosimy o dostawę do ' WHEN 'CS' THEN 'Prosíme o dodání do ' WHEN 'IT' THEN 'Consegna richiesta entro ' ELSE ['Please confirm delivery by ','Quotation required by ','Maintenance request for '][1+b.id%3] END||order_date||'; '||quantity||CASE WHEN language='DE' THEN ' Stück. Verpackung einzeln kennzeichnen.' ELSE ' pcs. Reference: '||material_number||'.' END note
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

-- Additional disjoint schema-transfer batches: 60 rows each, renamed/permuted headers.
CREATE OR REPLACE TEMP TABLE customer_transfer AS SELECT *,row_number() OVER(ORDER BY hash(20261211::BIGINT,entity_id,'second-extract'),id) batch_row FROM customer_rows WHERE id>=150 AND split='heldout';
COPY (SELECT note field_q,country field_b,company field_x,phone field_r,currency field_k,postal_code field_z,product_description field_d,order_date field_t,email field_j,material_number field_n,city field_w,street field_c,entity_id,split,language FROM customer_transfer WHERE batch_row BETWEEN 81 AND 140 ORDER BY batch_row)
TO 'test/data/text/customers_heldout_b.csv' (HEADER);
COPY (SELECT * FROM (VALUES ('field_q','free_text_note'),('field_b','country'),('field_x','company'),('field_r','phone'),('field_k','currency_code'),('field_z','postal_code'),('field_d','product_description'),('field_t','date'),('field_j','email'),('field_n','material_number'),('field_w','city'),('field_c','street'),('entity_id','entity_id'),('split','split'),('language','language')) t(column_name,semantic_type) ORDER BY column_name)
TO 'test/data/text/customers_heldout_b_truth.csv' (HEADER);
COPY (SELECT vat attr_07,person attr_12,quantity attr_03,iban attr_09,note attr_02,city attr_11,material_number attr_04,company attr_08,street attr_01,email attr_06,postal_code attr_05,country attr_10,entity_id,split,language FROM customer_transfer WHERE batch_row BETWEEN 141 AND 200 ORDER BY batch_row)
TO 'test/data/text/customers_heldout_c.csv' (HEADER);
COPY (SELECT * FROM (VALUES ('attr_07','vat'),('attr_12','contact_person'),('attr_03','quantity'),('attr_09','iban'),('attr_02','free_text_note'),('attr_11','city'),('attr_04','material_number'),('attr_08','company'),('attr_01','street'),('attr_06','email'),('attr_05','postal_code'),('attr_10','country'),('entity_id','entity_id'),('split','split'),('language','language')) t(column_name,semantic_type) ORDER BY column_name)
TO 'test/data/text/customers_heldout_c_truth.csv' (HEADER);
