"""Read-only practice phone audit against the exact metadata reference version."""
import argparse,csv,json,subprocess,hashlib
from collections import Counter
from pathlib import Path
import phonenumbers as pn

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--data',type=Path,required=True);ap.add_argument('--duckdb',type=Path,required=True)
    ap.add_argument('--extension',type=Path,required=True);ap.add_argument('--output',type=Path,required=True);a=ap.parse_args()
    assert pn.__version__=='9.0.43'
    assert 'heldout' not in str(a.data)
    read=lambda n:list(csv.DictReader((a.data/n).open()))
    customers={r['record_id']:r for r in read('customers.csv')}
    lit=lambda s:"'"+str(s).replace("'","''")+"'"
    query=f"SET threads=8; LOAD {lit(a.extension)}; SET anofox_tab_trace_level='off'; SELECT record_id, phonenumber_parse(phone,country) AS p FROM read_csv({lit(a.data/'customers.csv')},all_varchar=true) WHERE phone IS NOT NULL;"
    proc=subprocess.run([str(a.duckdb),'-unsigned','-json','-c',query],text=True,capture_output=True,check=True)
    sql={r['record_id']:r['p'] for r in json.loads(proc.stdout[proc.stdout.find('[{'):])};audit={}
    for key,v in sql.items():
        r=customers[key];p=pn.parse(r['phone'],r['country']);valid=pn.is_valid_number(p)
        international=pn.format_number(p,pn.PhoneNumberFormat.E164)
        p2=pn.parse(international,None)
        audit[key]=dict(phone=r['phone'],country=r['country'],oracle_valid=valid,possible=pn.is_possible_number(p),
          oracle_e164=international,international_oracle_valid=pn.is_valid_number(p2),sql=v,
          agrees=valid==v['valid'])
    missed=[]
    for pair in read('customer_pairs.csv'):
        l,r=pair['left_id'],pair['right_id']
        if pair['is_match']=='true' and l in audit and r in audit and (not audit[l]['sql']['valid'] or not audit[r]['sql']['valid']):
            missed.append(dict(pair_id=pair['pair_id'],left_id=l,right_id=r,left=audit[l],right=audit[r]))
    result=dict(reference_version=pn.__version__,nonmissing=len(audit),
      validity_counts={f'{c}:{v}':sum(x['country']==c and x['oracle_valid']==v for x in audit.values()) for c in ('GB','DE') for v in (False,True)},
      parity_mismatches={k:v for k,v in audit.items() if not v['agrees']},
      invalid_records={k:v for k,v in audit.items() if not v['oracle_valid']},missed_positive_pairs=missed,
      region_invariant=all(v['oracle_valid']==v['international_oracle_valid'] for v in audit.values()),
      generator_finding='city_phone concatenates area prefix with arbitrary digits; no validity rejection sampler; the negative-contract cases do not designate these invalid phones',
      source_sha256={f:hashlib.sha256((a.data/f).read_bytes()).hexdigest() for f in ('customers.csv','customer_pairs.csv')})
    a.output.parent.mkdir(exist_ok=True,parents=True);a.output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k not in ('invalid_records','missed_positive_pairs','source_sha256')},indent=2));print('missed positive pairs',len(missed))

if __name__=='__main__':main()
