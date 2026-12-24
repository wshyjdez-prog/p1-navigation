import csv,sys,collections
from shapely.geometry import LineString,Point
N={'v0':'default (8 candidates)','v1':'tuned 48/10 m/rev','v2':'8 + reverse','v3':'48 candidates','v4':'48 + reverse','v5':'24 candidates','new':'new','p':'prod'}
for d in sys.argv[1:]:
    d,areas=d.split(':')
    for a in areas.split(','):
        tr=collections.defaultdict(list)
        for r in csv.DictReader(open(f'{d}/{a}.truth.csv')): tr[r['run']].append((float(r['x']),float(r['y'])))
        tr={k:LineString(v) for k,v in tr.items()};R=collections.defaultdict(lambda:collections.defaultdict(list));M=collections.defaultdict(dict)
        for r in csv.DictReader(open(f'{d}/{a}.batch.csv')):
            M[r['variant']][r['run']]=float(r['ms'])
            R[r['variant']][r['run']].append(None if r['x']=='' else Point(float(r['x']),float(r['y'])).distance(tr[r['run']])>5)
        for v,x in R.items():
            ok={k:z for k,z in x.items() if z[0] is not None};t=sorted(M[v].values())
            print(f"{d.split('/')[-1]:7}{a:10}{N.get(v,v):24} matched {len(ok)}/{len(x)} wrong {100*sum(map(sum,ok.values()))/max(1,sum(map(len,ok.values()))):6.2f}%  per track {' '.join('%.0f'%(100*sum(z)/len(z)) if z[0] is not None else '-' for z in x.values())} | {t[len(t)//2]:.0f} ms")
