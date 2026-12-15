-- Small development-only material fixture. Mirrors the pump/motor/fastener vocabulary.
CREATE TEMP TABLE catalogue_materials(id INTEGER, description VARCHAR);
INSERT INTO catalogue_materials VALUES
 (10,'Edelstahlschraube M10 DIN 933'),
 (20,'Induction motor 2.5 kW 400 V 4 poles B3'),
 (30,'Kreiselpumpe DN25 PN16 Grauguss'),
 (40,'Brass pipe connector DN50 PN40'),
 (20,'Induction motor 2.5 kW 400 V 4 poles B3'),
 (99,NULL);
CREATE TEMP TABLE catalogue_requests(row_id INTEGER, description VARCHAR, source VARCHAR);
INSERT INTO catalogue_requests VALUES
 (1,'Stainless steel screw M10 DIN933','EN'),
 (2,'Drehstrommotor 2,50 kW 0,4 kV 4-polig B3','DE'),
 (3,'Cast iron centrifugal pump NPS 1 16 bar','EN'),
 (4,NULL,'NULL');
