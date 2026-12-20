-- Sample tables for the plugin eval suite (scripts/run_plugin_evals.py runs this file
-- before each answer.sql the agent wrote). The tables match the description in every
-- case's prompt.md. Dates are relative to current_date, so a check of "yesterday's"
-- volume always finds a normal day: five orders on each of the last 60 days.
CREATE TABLE orders AS
SELECT i::INTEGER AS order_id,
       (100 + i % 7)::INTEGER AS customer_id,
       (CASE WHEN i = 42 THEN 9999 ELSE 20 + (i % 13) * 1.5 END)::DECIMAL(10,2) AS amount,
       (['open', 'shipped', 'cancelled'])[1 + i % 3] AS status,
       (current_date - 1 - (i % 60)::INTEGER) + INTERVAL (i % 24) HOUR AS created_at,
       (current_date - 1 - (i % 60)::INTEGER)::DATE AS order_date
FROM range(1, 301) t(i);

CREATE TABLE orders_old AS SELECT * FROM orders WHERE order_id <= 290;

CREATE TABLE orders_new AS
SELECT order_id, customer_id,
       CASE WHEN order_id % 50 = 0 THEN amount + 1 ELSE amount END AS amount,
       CASE WHEN order_id = 7 THEN 'cancelled' ELSE status END AS status,
       created_at, order_date
FROM orders WHERE order_id <> 3;

CREATE TABLE orders_expected AS SELECT * FROM orders LIMIT 0;

CREATE TABLE customers AS SELECT * FROM (VALUES
  (1, 'Anna Schmidt', 'anna@example.de', '030 12345678', 'DE', 'DE123456789', 'call anna@example.de or +49 171 1234567'),
  (2, 'John Doe', 'john@@bad', '(650) 253-0000', 'US', NULL, 'no notes'),
  (3, 'Lea Gruber', 'lea@example.at', '01 5321234', 'AT', 'ATU12345678', 'mobile 0664 1234567')
) t(id, name, email, phone, country, vat_id, notes);

CREATE TABLE materials_catalogue AS SELECT * FROM (VALUES
  ('MAT-01', 'Centrifugal pump DN50 PN16 cast iron | Kreiselpumpe DN50 PN16 Grauguss', 'pump'),
  ('MAT-02', 'Induction motor 2.5 kW 400 V B3 4-pole | Drehstrommotor 2,5 kW 400 V B3 4-polig', 'motor'),
  ('MAT-03', 'Ball valve DN40 PN40 brass | Kugelhahn DN40 PN40 Messing', 'valve'),
  ('MAT-04', 'Shaft seal 110x125x7 mm NBR DIN 3760 | Wellendichtring 110x125x7 mm NBR DIN 3760', 'seal')
) t(material_no, description, material_group);

CREATE TABLE material_requests AS SELECT * FROM (VALUES
  (1, 'Kreiselpumpe DN50 16 bar Grauguss'),
  (2, 'Electric motor 2,50 kW 0,4 kV B3 4-polig'),
  (3, 'Unknown spare part XYZ-999')
) t(request_id, description);

CREATE TABLE materials_unlabelled AS SELECT * FROM (VALUES
  (101, 'Process pump DN50 PN16 grey iron'),
  (102, 'Shutoff ball valve DN40 40 bar brass')
) t(item_id, description);

CREATE TABLE supplier_pairs AS SELECT * FROM (VALUES
  (1, 'SUP-001', 'DE999990002', '+49 30 55501001', 'contact@acme.example.test',
      'SUP-001', 'DE999990002', '030 55501001', 'CONTACT@acme.example.test'),
  (2, 'SUP-002', 'DE999990019', '+49 40 55501002', 'sales@northstar.example.test',
      'SUP-099', 'DE999990027', '+49 89 55501003', 'info@southwind.example.test')
) t(pair_id, supplier_code_a, vat_a, phone_a, email_a, supplier_code_b, vat_b, phone_b, email_b);

CREATE TABLE suppliers AS SELECT * FROM (VALUES
  (1, 'SUP-101', 'Nordwerk Anlagenbau GmbH',             'DE', 'DE999990002',    'info@nordwerk.example.test'),
  (2, 'SUP-101', 'NORDWERK ANLAGENBAU GMBH',             'DE', 'DE 999 990 002', 'info@NORDWERK.EXAMPLE.TEST'),
  (3, 'SUP-102', 'Keller Hydraulik GmbH',                'DE', 'DE999990019',    'sales@keller.example.test'),
  (4, 'SUP-201', 'Atlas Precision Bearings Inc.',        'US', NULL,             'orders@atlas.example.test'),
  (5, 'SUP-201', 'Atlas Precision Bearings, Incorporated', 'US', NULL,           'orders@atlas.example.test')
) t(supplier_id, supplier_code, name, country, vat_id, email);
