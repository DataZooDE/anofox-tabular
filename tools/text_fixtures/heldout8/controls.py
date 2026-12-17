"""A priori heldout8 control inventory, independent of matcher resources.

This inventory is NOT a pair dataset. The generator must distribute these shapes
within the existing material quotas, retaining entity truth and conflict labels.
"""
CONTROLS = [
 ('hyphen_code', 'QX-12', 'QX12'),
 ('underscore_code', 'QX_12', 'QX12'),
 ('dimension_as_code', 'M12x50', 'M12 x 50'),
 ('decimal_thread', 'M20×1,5', 'M20 x 1,5'),
 ('uppercase_umlaut', 'KÜHLGEHÄUSE', 'Kühlgehäuse'),
 ('attached_units', '4kW 230V 16bar 50Hz', '4 kW 230 V 16 bar 50 Hz'),
 ('seal_hardness', 'Viton75', 'FKM75'),
 ('nitrile_trade_name', 'NITRIL', 'PERBUNAN'),
 ('shared_grade_stainless', 'X5CrNi18-10', 'X5CrNi18-10'),
 ('shared_grade_steel', 'S235JR', 'S235JR'),
 ('masked_code', 'C100', 'H200'),
 ('slash_code_conflict', 'AB12/34', 'AB12/56'),
 ('uppercase_lowercase_mm', 'L200mm', '200 mm'),
 ('equal_code', 'QX12', 'QX12'),
 ('missing_code', 'QX12', ''),
 ('multiple_code_shared', 'QX12 AB12/34', 'QX12 AB12/56'),
 ('multiple_code_disjoint', 'QX12 AB12/34', 'RZ13 AB12/56'),
 ('single_length', 'L200mm', 'L 200 mm'),
 ('seal_spelled_out', 'EPDM', 'Ethylene Propylene Diene Rubber'),
 ('seal_spelled_out_hyphen', 'EPDM', 'Ethylene-Propylene-Diene-Rubber'),
]
# Surface equivalence does not itself assign pair truth. In particular shared
# grades and equal codes must occur on negatives with independently changed
# attributes; changing product name AND series is a distinct family negative.
REPORT_ONLY = {'cross_language', 'spelled_out_vs_abbreviation_seal_negative'}
SEEDS = {'customer_generation': '202612220801', 'pair_generation': '202612220802'}
