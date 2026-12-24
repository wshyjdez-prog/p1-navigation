"""arrive.py <dir> : when does each side declare arrival? true metres left along the road at that moment"""
import sys,json,math,re,collections
from multiprocessing import Pool
from dev import load,AREAS,q,G6,Config
from src.navigation.engine import NavigationEngine
from shapely.geometry import Point
def left(d,a):
    L=collections.defaultdict(dict)
    for m in re.finditer(r'LEFT (\S+) (\d+) (-?[\d.]+)',open(f'{d}/{a}.log').read()):L[m[1]][int(m[2])]=float(m[3])
    return L
def job(x):
    d,a=x;L=left(d,a);out=[]
    for t in load(d,'b2',[a]):
        lf=L[t['run']]; tot=t['line'].length
        loc=next((i for i,f in enumerate(t['fx']) if f and tot-t['line'].project(Point(f['x'],f['y']))<=25.05),None)
        r={}
        for name,conf in (('g6',None),):
            g=G6(t,conf,Config());e=NavigationEngine(Config(reroute_strategy='delayed'));st=None;route=g.route.to_dict();route['coordinates']=[list(c) for c in route['coordinates']];began=False;states=collections.Counter()
            for i,f in enumerate(t['fx']):
                e.tick(1.0)
                if f is None: continue
                e.dispatch('POSITION',dict(crs='EPSG:4326',longitude=f['lon'],latitude=f['lat'],timestamp_s=i+1.,speed_mps=11. if (t['kind']=='pass' or lf[i]>0) else 0.,heading_deg=min(f['head'],359.9),edge_id=f['edge'],confidence=conf,network_version='net1'))
                if not began: began=e.dispatch('LOAD_ROUTE',route);assert began,e.message;continue
                if e.state=='paused': e.dispatch('RESUME')
                states[e.state]+=1
                if e.state=='arrived': st=i;break
            r[name]=st
        out.append((t['run'],t['kind'],t['prof'],None if loc is None else lf[loc],None if r['g6'] is None else lf[r['g6']]))
    return out
if __name__=='__main__':
    with Pool(7) as p:R=[r for x in p.map(job,[(sys.argv[1],a) for a in AREAS],1) for r in x]
    json.dump(R,open(sys.argv[2],'w'))
    for k in ('stop','pass'):
        for p in ('default','urban'):
            for n,c in (('local',3),('g6',4)):
                v=[r[c] for r in R if r[1]==k and r[2]==p];w=[x for x in v if x is not None]
                print(f'{k:5}{p:8}{n:6} arrived {len(w)}/{len(v)}  metres left: median {q(w,.5):.0f} max {max(w):.0f} min {min(w):.0f} | >50 m early {sum(x>50 for x in w)} | after passing by >15 m {sum(x<-15 for x in w)}')
