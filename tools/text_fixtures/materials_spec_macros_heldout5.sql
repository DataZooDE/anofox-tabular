-- Nominal designations, NOT measured inch/mm diameters. Restricted finite lookup.
-- Source: https://servicemetal.net/wp-content/uploads/pdfs/NPS-DN-and-Pressure-Class-PN.pdf
CREATE OR REPLACE TEMP TABLE h5_nominal_sizes AS SELECT * FROM (VALUES
 ('DN15','1/2'),('DN20','3/4'),('DN25','1'),('DN32','1 1/4'),('DN40','1 1/2'),
 ('DN50','2'),('DN65','2 1/2'),('DN80','3'),('DN100','4'),('DN125','5'),('DN150','6')) t(dn,nps);
CREATE OR REPLACE MACRO h5_spec_clean(s) AS regexp_replace(
 replace(replace(replace(replace(lower(s),'×','x'),'polig','pole'),'wand','wall'),',','.'),'\s+','','g');
CREATE OR REPLACE MACRO h5_dimension_value(s) AS
 CASE WHEN starts_with(h5_spec_clean(s),'nps') THEN
 (SELECT lower(dn) FROM h5_nominal_sizes WHERE nps=regexp_replace(regexp_replace(lower(trim(s)),'\s+',' ','g'),'^nps | in$','','g'))
 ELSE regexp_replace(h5_spec_clean(s),'^dn-','dn') END;
CREATE OR REPLACE MACRO h5_spec_value(s) AS (
 WITH cleaned AS (SELECT regexp_replace(h5_spec_clean(s),'^([0-9]+)bar','pn\1') v),
 length_part AS (SELECT *,regexp_extract(v,'l=([0-9]+(?:\.[0-9]{1,6})?)m$',1) metres FROM cleaned)
 SELECT CASE WHEN metres<>'' THEN regexp_replace(v,'l=[0-9]+(?:\.[0-9]{1,6})?m$',
 'l='||rtrim(rtrim((metres::DECIMAL(18,6)*1000)::VARCHAR,'0'),'.')||'mm') ELSE v END FROM length_part);
-- Shared renderer only for the amendment. The frozen original renderer is untouched.
-- An omitted spec drops its connector as well; no placeholders leak the kind.
CREATE OR REPLACE MACRO h5_spec_description(lang,p,sub,dim,sp,layout,suffix,extra) AS
 (CASE WHEN lang='DE' THEN CASE layout
 WHEN 0 THEN 'Für den kommenden Einsatz: '||p||CASE WHEN sp='' THEN '' ELSE '; geforderte Norm '||sp END||'; '||dim||'; bestehend aus '||sub
 WHEN 1 THEN 'Anforderung aus Werkstatt: '||dim||' '||p||' ('||sub||')'||CASE WHEN sp='' THEN '' ELSE ', '||sp END
 WHEN 2 THEN p||', angegebener Werkstoff '||sub||', Maßvorgabe '||dim||CASE WHEN sp='' THEN '' ELSE ', Ausführungsnorm '||sp END
 ELSE 'Zum Austausch bitte anfordern: '||sub||' / '||p||' / '||CASE WHEN sp='' THEN '' ELSE sp||' / ' END||dim END
 ELSE CASE layout
 WHEN 0 THEN 'Requested for planned replacement: '||p||CASE WHEN sp='' THEN '' ELSE '; specified requirement '||sp END||'; '||dim||'; manufactured using '||sub
 WHEN 1 THEN 'Maintenance requisition: '||dim||' '||p||' ('||sub||')'||CASE WHEN sp='' THEN '' ELSE ', '||sp END
 WHEN 2 THEN p||', required material '||sub||', quoted dimensions '||dim||CASE WHEN sp='' THEN '' ELSE ', reference specification '||sp END
 ELSE 'Order for scheduled replacement: '||sub||' / '||p||' / '||CASE WHEN sp='' THEN '' ELSE sp||' / ' END||dim END END)
 ||CASE WHEN lang='DE' THEN ['; im Wareneingang zuordnen','; Datenblatt zum Abgleich','; Abholung nach Freigabe',''][1+suffix]
 ELSE ['; note on dispatch paperwork','; confirm catalogue details','; reserve for maintenance team',''][1+suffix] END||extra;
