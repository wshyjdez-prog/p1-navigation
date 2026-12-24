import sys; sys.argv=['x',sys.argv[1]]+[]; 
import csv,collections,random,os,math
from shapely.geometry import LineString,Point
base=sys.argv[1]; D={'out':['sgthomson','sgcbd','sgbedok','whwuchang','whhankou'],'out2':['sgorchard','sgjurong','sgpunggol','whguanggu','whhanyang']}
C=collections.defaultdict(lambda:[0,0])   # (variant, kind, route) -> wrong,n
for d,As in D.items():
    for a in As:
        tr=collections.defaultdict(list)
        for r in csv.DictReader(open(f'{base}/{d}/{a}.truth.csv')): tr[r['run']].append((float(r['x']),float(r['y'])))
        tr={k:LineString(v) for k,v in tr.items()}
        for f in ('local','g5-lag0','g5-acc0','g5-prior0','snapped'):
            for r in csv.DictReader(open(f'{base}/{d}/{a}.{f}.csv')):
                if r['x']=='' : continue
                route='-'.join(r['run'].split('-')[:2]); kind=r['run'].split('-')[2]
                w=Point(float(r['x']),float(r['y'])).distance(tr[r['run']])>5
                for k in (kind,'all'): c=C[r['variant'],k,route]; c[0]+=w; c[1]+=1
R=sorted({k[2] for k in C}); random.seed(1)
def rate(v,k,rs): return 100*sum(C[v,k,r][0] for r in rs)/sum(C[v,k,r][1] for r in rs)
for x,y in (('local','g5-prior0'),('local','snap-g5-prior0'),('snap-g5-acc0','g5-prior0'),('snap-g5-acc0','snap-g5-prior0'),('local','snap-g5-acc0'),('local','snap-g5-lag0'),('local','g5-acc0'),('local','g5-lag0'),('fmm','g5-acc0'),('fmm','g5-lag0')):
    for k in ('follow','deviate','all'):
        b=[]
        for _ in range(4000): s=[random.choice(R) for _ in R]; b.append(rate(y,k,s)-rate(x,k,s))
        b.sort(); better=sum(rate(y,k,[r])<rate(x,k,[r]) for r in R); worse=sum(rate(y,k,[r])>rate(x,k,[r]) for r in R)
        print(f'{x:6} -> {y:13} {k:8} {rate(x,k,R):6.2f} -> {rate(y,k,R):6.2f}  diff {rate(y,k,R)-rate(x,k,R):+.2f} [95% {b[100]:+.2f},{b[3899]:+.2f}]  routes better {better} worse {worse} of {len(R)}')
