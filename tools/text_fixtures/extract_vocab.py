# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""One-off ABAP vocabulary extraction; never generates test records.

Usage: uv run tools/text_fixtures/extract_vocab.py /path/to/erpl-sap-demo
No Faker runtime: the source's frozen vocabulary was made with Faker 40.6.0,
seed 42. DataZoo authorized reuse for this MIT repository.
"""
import csv
import hashlib
import json
from pathlib import Path
import re
import sys
import unicodedata

ROOT = Path(__file__).resolve().parent


def write(name, columns, rows):
    with (ROOT / 'vocab' / name).open('w', encoding='utf-8', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(columns)
        writer.writerows(rows)


def main():
    source = Path(sys.argv[1])
    (ROOT / 'vocab').mkdir(exist_ok=True)
    vocab = (source / 'abap/zcl_ffd_vocab.clas.abap').read_text()
    rows = []
    for country, kind, body in re.findall(r'WHEN `([A-Z]+)/([^`]+)`\.(.*?)(?=WHEN |ENDCASE)', vocab, re.S):
        if country in ('DE', 'PL', 'CZ', 'IT', 'US') and kind in ('first', 'last', 'street', 'legal', 'supplier_trade'):
            rows.extend((country, kind, i, word) for i, word in enumerate(re.findall(r'\( `([^`]+)` \)', body)))
    # AT/CH share German-language words; GB shares English-language words.
    for country, parent, legal in [('AT', 'DE', ['GmbH', 'AG']), ('CH', 'DE', ['AG', 'GmbH']), ('GB', 'US', ['Ltd.', 'PLC'])]:
        for c, kind, i, word in list(rows):
            if c == parent and kind != 'legal':
                rows.append((country, kind, i, word))
        rows.extend((country, 'legal', i, word) for i, word in enumerate(legal))
    rows = [r for r in rows if not (r[0]=='GB' and r[1]=='street')]
    rows.extend(('GB','street',i,w) for i,w in enumerate(['Mill Road','Victoria Street','Station Road','High Street','Church Lane','Industrial Road','Bridge Street','Park Avenue']))
    write('words.csv', ['country', 'kind', 'word_id', 'word'], sorted(rows))
    # Real city/postcode vocabularies, fictional combinations of street and house.
    locations = {
        'DE': [('72764','Reutlingen'),('70173','Stuttgart'),('89073','Ulm'),('75172','Pforzheim'),('80331','München'),('90402','Nürnberg'),('01067','Dresden'),('04109','Leipzig'),('50667','Köln'),('28195','Bremen'),('20095','Hamburg'),('10115','Berlin')],
        'AT': [('1010','Wien'),('4020','Linz'),('8010','Graz'),('5020','Salzburg')],
        'CH': [('8001','Zürich'),('4051','Basel'),('3001','Bern'),('9000','St. Gallen')],
        'PL': [('00-001','Warszawa'),('31-001','Kraków'),('50-001','Wrocław'),('60-001','Poznań')],
        'CZ': [('110 00','Praha'),('602 00','Brno'),('301 00','Plzeň'),('702 00','Ostrava')],
        'IT': [('20121','Milano'),('10121','Torino'),('40121','Bologna'),('35121','Padova')],
        'US': [('10001','New York'),('60601','Chicago'),('02108','Boston'),('48226','Detroit')],
        'GB': [('B1 1BB','Birmingham'),('M1 1AD','Manchester'),('LS1 1UR','Leeds'),('S1 2HH','Sheffield')],
    }
    write('locations.csv', ['country','location_id','postal_code','city'], [(c,i,p,t) for c, vs in locations.items() for i,(p,t) in enumerate(vs)])
    mat = (source / 'abap/zcl_ffd_gen_mat.clas.abap').read_text()
    pumps = re.findall(r'name_e = `([^`]+)`\. name_d = `([^`]+)`\.', mat)
    products = [(i, 'pump', en, de) for i,(en,de) in enumerate(pumps)]
    # Exact bilingual phrases from part()/classification(); valves/pipes extend the source.
    products += [(4,'bearing','Bearing','Rillenkugellager'),(5,'seal','Shaft seal','Wellendichtring'),(6,'seal','O-ring gasket','O-Ring'),(7,'motor','Electric motor','Elektromotor'),(8,'valve','Ball valve','Kugelhahn'),(9,'valve','Gate valve','Absperrschieber'),(10,'pipe','Seamless pipe','Nahtloses Rohr'),(11,'pipe','Welded pipe','Geschweißtes Rohr')]
    for _, group, en, de in products:
        if group not in ('valve','pipe'):
            assert en in mat and de in mat, (en,de)
    write('products.csv', ['product_id','material_group','text_en','text_de'], products)
    materials = re.findall(r'`0000000106;[^;`]+;([^;`]+);([^;`]+)`', mat)
    materials += [('NBR','NBR'),('FKM','FKM'),('EPDM','EPDM'),('Bearing steel','Wälzlagerstahl'),('Aluminium','Aluminium'),('Carbon steel','Kohlenstoffstahl'),('Brass','Messing')]
    write('substances.csv', ['substance_id','text_en','text_de'], [(i,*v) for i,v in enumerate(materials)])
    # Standard dimensions; includes the seed B-6204 = 20x47x14 (not 35x52).
    bearings = [(6000,10,26,8),(6001,12,28,8),(6002,15,32,9),(6003,17,35,10),(6004,20,42,12),(6005,25,47,12),(6006,30,55,13),
                (6200,10,30,9),(6201,12,32,10),(6202,15,35,11),(6203,17,40,12),(6204,20,47,14),(6205,25,52,15),(6206,30,62,16),
                (6207,35,72,17),(6208,40,80,18),(6209,45,85,19),(6210,50,90,20),(6301,12,37,12),(6302,15,42,13),(6303,17,47,14),
                (6304,20,52,15),(6305,25,62,17),(6306,30,72,19),(6307,35,80,21)]
    write('bearings.csv', ['code','dimensions'], [(c,f'{d}x{o}x{w} mm') for c,d,o,w in bearings])
    characters = set('äöüÄÖÜéÉß')
    for path in (ROOT / 'vocab').glob('*.csv'):
        if path.name != 'unicode_decomposition.csv':
            characters.update(path.read_text(encoding='utf-8'))
    write('unicode_decomposition.csv', ['character','decomposed'],
          [(c,unicodedata.normalize('NFD',c)) for c in sorted(characters)
           if c != unicodedata.normalize('NFD',c)])
    seeds = {p.name: json.loads(p.read_text()) for p in sorted((source / 'seed').glob('*.json'))}
    assert seeds['ZFFD_MARA.json'][3]['MAKTX'] == 'Bearing 6204-2RS'
    inputs = [source / 'tools/faker_vocab.py', source / 'abap/zcl_ffd_faker.clas.abap', source / 'abap/zcl_ffd_gen_mat.clas.abap', source / 'abap/zcl_ffd_vocab.clas.abap', *sorted((source / 'seed').glob('*.json'))]
    provenance = {str(p.relative_to(source)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
    (ROOT / 'vocab/source_sha256.json').write_text(json.dumps(provenance, indent=2) + '\n')
    print(f'Extracted {len(rows)} words, {len(products)} product phrases; read {len(seeds)} seed files')


if __name__ == '__main__':
    main()
