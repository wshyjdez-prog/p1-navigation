import sys; sys.argv=['x',sys.argv[1]]+[]; 
import csv,collections,random,os,math
from shapely.geometry import LineString,Point
base=sys.argv[1]; D={'f0':'sgthomson sgcbd sgbedok whwuchang whhankou sgorchard sgjurong sgpunggol whguanggu whhanyang'.split()}
C=collections.defaultdict(lambda:[0,0])   # (variant, kind, route) -> wrong,n
for d,As in D.items():
    for a in As:
        tr=collections.defaultdict(list)
        for r in csv.DictReader(open(f'{base}/{d}/{a}.truth.csv')): tr[r['run']].append((float(r['x']),float(r['y'])))
        tr={k:LineString(v) for k,v in tr.items()}
        for f in ('local','b1','b2'):
            for r in csv.DictReader(open(f'{base}/{d}/{a}.{f}.csv')):
                if r['x']=='' : continue
                route='-'.join(r['run'].split('-')[:2]); kind=r['run'].split('-')[2]
                w=Point(float(r['x']),float(r['y'])).distance(tr[r['run']])>5
                for k in (kind,'all'): c=C[r['variant'],k,route]; c[0]+=w; c[1]+=1
R=sorted({k[2] for k in C}); random.seed(1)
def rate(v,k,rs): return 100*sum(C[v,k,r][0] for r in rs)/sum(C[v,k,r][1] for r in rs)
for x,y in (('local','b1'),('local','b2'),('b1','b2')):
    for k in ('follow','deviate','all'):
        b=[]
        for _ in range(2000): s=[random.choice(R) for _ in R]; b.append(rate(y,k,s)-rate(x,k,s))
        b.sort(); better=sum(rate(y,k,[r])<rate(x,k,[r]) for r in R); worse=sum(rate(y,k,[r])>rate(x,k,[r]) for r in R)
        print(f'{x:6} -> {y:13} {k:8} {rate(x,k,R):6.2f} -> {rate(y,k,R):6.2f}  diff {rate(y,k,R)-rate(x,k,R):+.2f} [95% {b[50]:+.2f},{b[1949]:+.2f}]  routes better {better} worse {worse} of {len(R)}')
