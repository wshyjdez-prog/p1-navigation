import csv,sys,collections,math,re
from shapely.geometry import LineString,Point
d=sys.argv[1];A="sgthomson sgcbd sgbedok whwuchang whhankou sgorchard sgjurong sgpunggol whguanggu whhanyang".split()
R=collections.defaultdict(lambda:collections.defaultdict(list))
for a in A:
    N={r['idx']:(float(r['x']),float(r['y'])) for r in csv.DictReader(open(f'{d}/{a}.nodes.csv'))}
    E={r['id']:(N[r['from']],N[r['to']]) for r in csv.DictReader(open(f'{d}/{a}.edges.csv'))}
    turn={m[1]:int(m[2]) for m in re.finditer(r'UTURNAT (\S+) (\d+)',open(f'{d}/{a}..log').read())}
    T={(r['run'],r['i']):r for r in csv.DictReader(open(f'{d}/{a}.tracks.csv'))}; tr=collections.defaultdict(list)
    for r in csv.DictReader(open(f'{d}/{a}.truth.csv')): tr[r['run']].append((float(r['x']),float(r['y'])))
    tr={k:LineString(v) for k,v in tr.items()}
    for f in ('local','b1','b2'):
        rows=collections.defaultdict(dict)
        for r in csv.DictReader(open(f'{d}/{a}.{f}.csv')): rows[r['variant'],r['run']][int(r['i'])]=r
        for (v,run),x in rows.items():
            last=-1;n=w=wd=0;t0=turn[run]
            for i,r in x.items():
                if i<t0 or r['x']=='' : continue
                n+=1;w+=Point(float(r['x']),float(r['y'])).distance(tr[run])>5
                (p,q),(s,t)=E[r['edge']],E[T[run,str(i)]['edge']]
                bad=(q[0]-p[0])*(t[0]-s[0])+(q[1]-p[1])*(t[1]-s[1])<0;wd+=bad
                if bad and last==i-1-t0 : last=i-t0
            R[v][run.split('-')[-1]].append((last+1,w,wd,n))
for v in R:
    for p in ('default','urban'):
        z=R[v][p];s=sorted(k[0] for k in z);n=sum(k[3] for k in z)
        print(f"{v:6}{p:8} turns {len(z)}  seconds until reversed: median {s[len(s)//2]} p90 {s[int(.9*len(s))]} max {s[-1]} | wrong direction {100*sum(k[2] for k in z)/n:.1f}% | wrong road {100*sum(k[1] for k in z)/n:.2f}%")
