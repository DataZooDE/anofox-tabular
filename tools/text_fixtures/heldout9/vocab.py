"""Fresh blind heldout9 vocabulary tables.

Every person name, street name, city/postal code, company root, material family,
and series code is disjoint from all prior splits (dev v1/v3, heldout2-8,
dedupe_dev, vocab/*.csv, gleif_de*).
"""
from __future__ import annotations

# Cities with real postal codes and real phone area codes, completely disjoint from prior splits.
CITIES = {
    "DE": [
        ("Plauen", "08523", "+49 3741"),
        ("Greifswald", "17489", "+49 3834"),
        ("Paderborn", "33098", "+49 5251"),
        ("Quedlinburg", "06484", "+49 3946"),
        ("Naumburg", "06618", "+49 3445"),
        ("Suhl", "98527", "+49 3681"),
        ("Sigmaringen", "72488", "+49 7571"),
    ],
    "AT": [
        ("Innsbruck", "6020", "+43 512"),
        ("Klagenfurt", "9020", "+43 463"),
        ("Bregenz", "6900", "+43 5574"),
        ("St. Pölten", "3100", "+43 2742"),
        ("Villach", "9500", "+43 4242"),
        ("Wels", "4600", "+43 7242"),
    ],
    "CH": [
        ("Winterthur", "8400", "+41 52"),
        ("Luzern", "6003", "+41 41"),
        ("Biel", "2502", "+41 32"),
        ("Schaffhausen", "8200", "+41 52"),
        ("Chur", "7000", "+41 81"),
        ("Aarau", "5000", "+41 62"),
    ],
    "GB": [
        ("Aberystwyth", "SY23 1AS", "+44 1970"),
        ("Llandudno", "LL30 2BG", "+44 1492"),
        ("Hartlepool", "TS24 7EF", "+44 1429"),
    ],
    "US": [
        ("Denver", "80202", "+1 303"),
        ("Austin", "78701", "+1 512"),
        ("Atlanta", "30303", "+1 404"),
        ("Minneapolis", "55401", "+1 612"),
        ("Tucson", "85701", "+1 520"),
        ("Raleigh", "27601", "+1 919"),
    ],
    "CA": [
        ("Toronto", "M5H 2N2", "+1 416"),
        ("Vancouver", "V6B 3K9", "+1 604"),
        ("Ottawa", "K1P 5G4", "+1 613"),
        ("Calgary", "T2P 1J9", "+1 403"),
    ],
}

DE_FIRST_NAMES = [
    "Alois", "Anneliese", "Balthasar", "Beatrix", "Benedikt", "Burkhard",
    "Clemens", "Constanze", "Dagobert", "Dietmar", "Dorothea", "Eckhard",
    "Edeltraud", "Egbert", "Elfriede", "Emanuel", "Erna", "Falko",
    "Felicitas", "Ferdinand", "Florentine", "Fridolin", "Friederike", "Gebhard",
    "Gottfried", "Gudrun", "Gunther", "Hedwig", "Heidemarie", "Henning",
    "Hildegard", "Hubertus", "Irmtraud", "Jannik", "Jolanda", "Justus",
    "Kaspar", "Konrad", "Kunigunde", "Leopold", "Lieselotte", "Lorenz",
    "Malte", "Margarete", "Mechthild", "Meinhard", "Notburga", "Ottilie",
    "Pankraz", "Petronella", "Quirin", "Raimund", "Reinhilde", "Rochus",
    "Roswitha", "Rüdiger", "Severin", "Sieglinde", "Sigismund", "Thaddäus",
    "Thekla", "Tilman", "Valentin", "Walburga", "Wendelin", "Wiebke",
    "Wilfried", "Xaver", "Zacharias",
]

DE_LAST_NAMES = [
    "Albersmann", "Bauerfeind", "Bergmüller", "Biermann", "Birkholz", "Böttcher",
    "Breitbach", "Brückner", "Buchholz", "Dornbusch", "Eichhorn", "Eisenhauer",
    "Eschenbach", "Fehrenbach", "Finkbeiner", "Fleischhauer", "Freudenberg", "Geißler",
    "Glockner", "Grabenstein", "Grieshaber", "Habermann", "Hackenbroch", "Hasenpusch",
    "Heckenberger", "Heidemann", "Heiligenstein", "Helfrich", "Himmelsbach", "Hochstein",
    "Kaltenbach", "Kämmerer", "Kastner", "Kirchhoff", "Klingbeil", "Kohlhaas",
    "Kornmesser", "Krähenbühl", "Kronenberg", "Kupferschmidt", "Langenbach", "Lauterbach",
    "Leimbach", "Lindenmaier", "Mühlbacher", "Nachtigall", "Neugebauer", "Niederberger",
    "Obermeier", "Osterkorn", "Pfaffenberger", "Pfeffermann", "Rabenstein", "Reichenbach",
    "Rittershaus", "Rosenkranz", "Rothenberger", "Sauerbrey", "Schaffner", "Schellenberg",
    "Scherer", "Schönfeld", "Schumacher", "Schwarzenberg", "Seidensticker", "Silbermann",
    "Spiegelberg", "Steinbrecher", "Stolzenberg", "Tannenbaum", "Trautmann", "Unterberger",
    "Vogelgesang", "Wagenknecht", "Waldmann", "Wasserfuhr", "Weidenbach", "Westerfeld",
    "Ziegenbalg",
]

EN_FIRST_NAMES = [
    "Alistair", "Arabella", "Barnaby", "Beatrice", "Callum", "Camilla",
    "Cedric", "Clarissa", "Cyrus", "Daphne", "Declan", "Delilah",
    "Desmond", "Dorcas", "Duncan", "Eleanor", "Elias", "Evangeline",
    "Fabian", "Felicity", "Fergus", "Fiona", "Gideon", "Gwendolyn",
    "Hamish", "Harriet", "Hector", "Helena", "Hugh", "Imogen",
    "Jasper", "Jemima", "Julian", "Kieran", "Lavinia", "Lachlan",
    "Leander", "Leonora", "Lionel", "Lucinda", "Malcolm", "Marigold",
    "Meredith", "Miles", "Millicent", "Nathaniel", "Nerissa", "Nigel",
    "Octavia", "Oswald", "Penelope", "Percival", "Phoebe", "Quentin",
    "Rosalind", "Rupert", "Rowena", "Simeon", "Tabitha", "Thaddeus",
    "Theodora", "Tobias", "Tristan", "Una", "Valentine", "Verity",
    "Wallace", "Wilfred", "Winifred", "Xavier", "Yolanda", "Zachary",
]

EN_LAST_NAMES = [
    "Abernathy", "Aldridge", "Ashworth", "Atherton", "Bainbridge", "Bannister",
    "Beaumont", "Beresford", "Blackburn", "Bradshaw", "Bramwell", "Broadbent",
    "Buckley", "Carrington", "Cartwright", "Chadwick", "Chamberlain", "Cholmondeley",
    "Clifford", "Collingwood", "Cornwallis", "Cromwell", "Davenport", "Delaney",
    "Donovan", "Drummond", "Edgeworth", "Ellsworth", "Fairfax", "Fanshawe",
    "Farquhar", "Featherstone", "Fitzwilliam", "Fothergill", "Gainsborough",
    "Gladstone", "Goodwin", "Granville", "Greenwood", "Grosvenor", "Halstead",
    "Harrington", "Hartwell", "Hathaway", "Hawthorne", "Hemsworth", "Hollingsworth",
    "Huntington", "Ironside", "Kensington", "Kingsley", "Lancaster", "Langley",
    "Latham", "Leighton", "Livingstone", "Lockwood", "Lovelace", "MacAllister",
    "Maitland", "Marlowe", "Middleton", "Millington", "Montague", "Moreland",
    "Mortimer", "Needham", "Nightingale", "Northcott", "Norwood", "Oakhurst",
    "Osborne", "Pemberton", "Pendleton", "Pennington", "Prescott", "Radcliffe",
    "Ramsay", "Ravenscroft", "Redgrave", "Remington", "Rutherford", "Sanderson",
    "Sedgewick", "Sinclair", "Somerville", "Southgate", "Stanhope", "Stanfield",
    "Sutherland", "Talbot", "Templeton", "Thornton", "Trelawney", "Underwood",
    "Vaughan", "Wadsworth", "Wakefield", "Walpole", "Warburton", "Waverly",
    "Weatherby", "Wellington", "Wentworth", "Westbrook", "Whitaker", "Whittaker",
    "Willington", "Willoughby", "Winchester", "Winterbottom", "Witherspoon",
    "Wolverton", "Woodhouse", "Worthington", "Wycliffe", "Yarborough",
]

DE_STREETS = [
    "Amethystweg", "Bernsteinring", "Burggraben", "Dachsweg", "Diamantweg",
    "Edelweißweg", "Falkenhorst", "Fasanengasse", "Feuersteinweg", "Fliederpfad",
    "Forellenbach", "Ginsterhang", "Granitring", "Habichtweg", "Heideblüte",
    "Hirschsprung", "Holundergasse", "Hopfenpfad", "Jasminring", "Kastanienhain",
    "Kiebitzweg", "Kleeacker", "Kornblumenweg", "Kranichpfad", "Krokusweg",
    "Lavendelgasse", "Libellenweg", "Lupinenpfad", "Marmorring", "Meisenweg",
    "Mohnblumenweg", "Moosgrund", "Narzissenpfad", "Nelkenweg", "Otterbach",
    "Pappelhang", "Pfauenweg", "Quarzring", "Rebhuhnweg", "Reiherpfad",
    "Ritterspornweg", "Rotkehlchenweg", "Rubinweg", "Safranpfad", "Salbeigasse",
    "Schilfweg", "Schwalbenhorst", "Silberdistelweg", "Smaragdring",
    "Sonnenblumenweg", "Sperberweg", "Stieglitzpfad", "Storchenweg", "Thymianweg",
    "Tulpenpfad", "Veilchengasse", "Wachtelweg", "Zaunkönigpfad", "Zypressenweg",
]

EN_STREETS = [
    "Amberley Drive", "Beaconfield Lane", "Blackthorn Way", "Bluebell Road",
    "Briarwood Street", "Brimstone Avenue", "Camberwell Road", "Chalkhill Lane",
    "Cinderford Street", "Clearwater Way", "Cobblestone Drive", "Coriander Lane",
    "Cranberry Road", "Cresswell Avenue", "Dandelion Way", "Dewberry Street",
    "Eglantine Road", "Evergreen Drive", "Falconbridge Lane", "Fallowfield Road",
    "Fenchurch Street", "Fernhill Avenue", "Flintlock Way", "Foxglove Lane",
    "Gallowhill Road", "Goldfinch Street", "Granitevale Drive", "Greystone Avenue",
    "Honeysuckle Lane", "Hopewell Road", "Ivybridge Street", "Juniper Way",
    "Kestrel Drive", "Kingfisher Avenue", "Larkspur Lane", "Lavender Road",
    "Limekiln Street", "Meadowsweet Way", "Millstone Drive", "Moonstone Lane",
    "Mossbank Road", "Nightjar Avenue", "Oatlands Street", "Osprey Way",
    "Pebblebrook Lane", "Pennyroyal Road", "Peppercorn Drive", "Periwinkle Street",
    "Quicksilver Way", "Redwood Avenue", "Rosemary Lane", "Saffron Road",
    "Sandpiper Street", "Shearwater Drive", "Silverdale Avenue", "Skylark Way",
    "Snowdrop Lane", "Sparrowhawk Road", "Starling Street", "Stonebridge Avenue",
    "Sunbeam Drive", "Swallowtail Lane", "Sycamore Road", "Thistledown Way",
    "Timberlake Street", "Turnstone Avenue", "Verbena Lane", "Watercress Road",
    "Whinchat Way", "Whitehall Drive", "Wildflower Lane", "Willowbank Road",
    "Windmill Street", "Wisteria Avenue", "Woodlark Way", "Wrenfield Lane",
]

# Completely distinct vendor roots and B2B customer company roots
DE_VENDOR_ROOTS = [
    "Alpenkamm", "Baltikum", "Donaukraft", "Edelguss", "Elbkontor", "Frankenbau",
    "Hanseatik", "Harzmetall", "Hochland", "Isarwerk", "Juraform", "Kronoplan",
    "Mainkraft", "Moselwerk", "Neckarform", "Nordkamm", "Oberland", "Rheintal",
    "Saarwerk", "Schwarzwald", "Spreewerk", "Taunuskraft", "Vogtland", "Weserform",
]

EN_VENDOR_ROOTS = [
    "Albion", "Beaconhurst", "Borealis", "Bridgwater", "Caledonia", "Carlisle",
    "Cheviot", "Cotswold", "Cumbria", "Dartmoor", "Exmoor", "Galloway",
    "Grampian", "Humber", "Kendal", "Malvern", "Mendip", "Northumbria",
    "Pennine", "Severn", "Snowdonia", "Solway", "Teesdale", "Tyneside",
]

DE_VENDOR_SECTORS = [
    "Apparatebau", "Armaturen", "Automation", "Elektrotechnik",
    "Fluidtechnik", "Getriebebau", "Hydraulik", "Industrietechnik",
    "Messtechnik", "Pneumatik", "Regeltechnik", "Steuerungstechnik",
]

EN_VENDOR_SECTORS = [
    "Actuation", "Automation", "Controls", "Drives",
    "Fluidics", "Hydraulics", "Instrumentation", "Sensors",
    "Mechatronics", "Pneumatics", "Precision", "Valves",
]

DE_CUSTOMER_COMPANIES = [
    "Aarhorst", "Bergfried", "Dornberg", "Eisengrund", "Falkenstein", "Glashütten",
    "Hafenblick", "Igelstein", "Kammwerk", "Landkrone", "Klingental", "Nordenfels",
    "Ostmark", "Quellstein", "Rittergut", "Salzberg", "Torstein", "Uferwerk",
    "Vorland", "Waldberg",
]

EN_CUSTOMER_COMPANIES = [
    "Arrowhead", "Barrowcliff", "Crestmore", "Deepwater", "Eastgate", "Fairoaks",
    "Goldcrest", "Highmoor", "Ironwood", "Kestrelrock", "Longridge", "Moorland",
    "Northstar", "Oakbridge", "Pinecrest", "Redstone", "Riverbend", "Saltmarsh",
    "Stormhaven", "Westridge",
]

DE_CUSTOMER_SECTORS = [
    "Kontorhaus", "Spedition", "Baustoffe", "Großhandel", "Fachmarkt", "Vertrieb",
]

EN_CUSTOMER_SECTORS = [
    "Merchants", "Forwarding", "Provisioners", "Wholesale", "Distributors", "Commerce",
]

DE_LEGAL_FORMS = ["GmbH", "AG", "KG", "OHG"]
EN_LEGAL_FORMS = ["Ltd", "LLC", "Inc", "PLC", "LLP"]

# 24 fresh material families (DE, EN, series, paired spare part DE/EN, unit kind)
MATERIAL_FAMILIES = [
    ("Magnetventil", "Solenoid Valve", "VORTA-01", "Ersatz-Magnetspule", "Spare Solenoid Coil"),
    ("Rückschlagventil", "Check Valve", "VORTA-02", "Ersatz-Ventilkegel", "Spare Valve Disc"),
    ("Sicherheitsventil", "Safety Relief Valve", "VORTA-03", "Ersatz-Druckfeder", "Spare Relief Spring"),
    ("Absperrklappe", "Butterfly Valve", "VORTA-04", "Ersatz-Manschette", "Spare Liner Sleeve"),
    ("Nadelventil", "Needle Valve", "VORTA-05", "Ersatz-Spindel", "Spare Valve Spindle"),
    ("Druckminderer", "Pressure Regulator", "VORTA-06", "Ersatz-Membransatz", "Spare Diaphragm Kit"),
    ("Durchflussmesser", "Flow Meter", "VORTA-07", "Ersatz-Messrotor", "Spare Measuring Rotor"),
    ("Füllstandssensor", "Level Sensor", "VORTA-08", "Ersatz-Sondenstab", "Spare Probe Rod"),
    ("Drucktransmitter", "Pressure Transmitter", "VORTA-09", "Ersatz-Messzelle", "Spare Sensor Cell"),
    ("Thermoelement", "Thermocouple Probe", "VORTA-10", "Ersatz-Schutzhülse", "Spare Thermowell"),
    ("Frequenzumrichter", "Frequency Inverter", "VORTA-11", "Ersatz-Lüftermodul", "Spare Cooling Fan Module"),
    ("Planetengetriebe", "Planetary Gearbox", "VORTA-12", "Ersatz-Dichtsatz", "Spare Seal Kit"),
    ("Schneckengetriebe", "Worm Gearbox", "VORTA-13", "Ersatz-Lagersatz", "Spare Bearing Set"),
    ("Kupplungsnabe", "Shaft Coupling", "VORTA-14", "Ersatz-Zahnkranz", "Spare Elastomer Spider"),
    ("Linearschlitten", "Linear Actuator", "VORTA-15", "Ersatz-Führungswagen", "Spare Guide Carriage"),
    ("Pneumatikzylinder", "Pneumatic Cylinder", "VORTA-16", "Ersatz-Kolbendichtung", "Spare Piston Seal Kit"),
    ("Hydraulikaggregat", "Hydraulic Power Unit", "VORTA-17", "Ersatz-Filterelement", "Spare Filter Cartridge"),
    ("Kolbenkompressor", "Piston Compressor", "VORTA-18", "Ersatz-Kolbenring", "Spare Piston Ring Set"),
    ("Kältemittelkühler", "Refrigerant Chiller", "VORTA-19", "Ersatz-Verdampferkern", "Spare Evaporator Core"),
    ("Drosselklappe", "Throttle Valve", "VORTA-20", "Ersatz-Klappenscheibe", "Spare Throttle Disc"),
    ("Schalldämpfer", "Exhaust Silencer", "VORTA-21", "Ersatz-Dämmkartusche", "Spare Acoustic Cartridge"),
    ("Kompensator", "Expansion Joint", "VORTA-22", "Ersatz-Faltenbalg", "Spare Bellows Insert"),
    ("Dosierventil", "Dosing Valve", "VORTA-23", "Ersatz-Dosierdüse", "Spare Dosing Nozzle"),
    ("Schauglas", "Sight Glass", "VORTA-24", "Ersatz-Glasscheibe", "Spare Borosilicate Disc"),
]

GRADES = ["1.4404", "1.4571", "CuZn39Pb3", "EN-GJS-400", "AlMgSi1"]
SEALS = ["FKM", "EPDM", "PTFE", "NBR"]
VOLTAGES = ["24VDC", "110VAC", "230VAC", "400VAC"]
DNS = [15, 20, 25, 32, 40, 50, 65, 80, 100]
PNS = [10, 16, 25, 40, 63]
LENGTHS = [120, 150, 180, 220, 260, 300, 350]
