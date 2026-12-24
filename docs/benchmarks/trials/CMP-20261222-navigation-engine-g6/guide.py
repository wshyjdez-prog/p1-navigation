import json,glob,math,time,sys,collections
from dev import RouteGeometry,Route,q
from src.navigation.guidance import GuidancePlan,GuidanceTracker,signed_turn
from src.navigation.models import MatchResult
B='/tmp/claude-1000/s/761283692242/scratchpad/out'
def g6(o,cfg):
    P=[tuple(p) for p in o['points']];E=[];k=0
    for i,w in enumerate(o['way']):
        if i and (w!=o['way'][i-1] or o['junction'][i]):k+=1
        E.append(f'{k}')
    att={}
    for i,e in enumerate(E):
        att[e]={'name':o['names'][i]}
        if cfg=='jn' and o['junction'][i+1]:att[e]['junction_at_end']=True
    keep=[i for i in range(len(E)) if P[i]!=P[i+1]]
    r=Route('r','r',tuple([P[i] for i in keep]+[P[-1]]),tuple(E[i] for i in keep),'n',metadata={'road_attributes':att})
    g=RouteGeometry(r);t=time.perf_counter();pl=GuidancePlan(g);return pl,g,(time.perf_counter()-t)*1e3
side=lambda a:'L' if '左' in a else 'R' if '右' in a else 'U' if '掉头' in a else '?'
S={'left':'L','right':'R','uturn':'U','straight':'S','merge':'S'}
sc=[json.loads(l) for l in open(f'{B}/scen.jsonl')];ok={'local':0,'g6':0,'g6 jn':0}
for o in sc:
    exp=[(m['at'],side(m['action'])) for m in o['expected']]
    def good(v): return len(v)==len(exp) and all(abs(a-b)<=30 and x==y for (a,x),(b,y) in zip(v,exp))
    lo=[(m['at'],side(m['action'])) for m in o['maneuvers']];ga=[(m.progress_m,S[m.kind]) for m in g6(o,'')[0].maneuvers if m.kind!='arrive'];gt=[x for x in ga if x[1]!='S'];gj=[(m.progress_m,S[m.kind]) for m in g6(o,'jn')[0].maneuvers if m.kind!='arrive']
    ok['local']+=good(lo);ok['g6']+=good(gt);ok['g6 jn']+=good(gj)
    print(o['name'],'exp',[(round(a),b) for a,b in exp],'| local',good(lo),'| g6',good(gt),[(round(a),b) for a,b in ga])
print('scenarios',len(sc),ok)
N=collections.Counter();bt=[];lt=[];ann=[];km=0;ex=[]
for f in sorted(glob.glob(f'{B}/*.guide.jsonl')):
    for l in open(f):
        o=json.loads(l);pl,g,ms=g6(o,'');bt.append(ms);lt.append(o['build_ms']);ann.append(o['announce_us']);km+=o['total']/1000
        L=[(m['at'],side(m['action']),m['turn']) for m in o['maneuvers']];G=[(m.progress_m,S[m.kind],m.angle_deg) for m in pl.maneuvers if m.kind!='arrive']
        N['local']+=len(L);GT=[x for x in G if x[1]!='S'];N['g6 turns']+=len(GT);N['g6 straight+name']+=len(G)-len(GT);N['g6 jn all']+=len([m for m in g6(o,'jn')[0].maneuvers if m.kind!='arrive'])
        used=set()
        for a in L:
            h=next((i for i,b in enumerate(GT) if i not in used and abs(a[0]-b[0])<=30 and a[1]==b[1]),None)
            if h is None: N['only local']+=1;N['only local <=25deg']+=abs(a[2])<=25;ex.append(('local',o['name'],round(a[0]),a[1],round(a[2])))
            else: used.add(h);N['both']+=1
        for i,b in enumerate(GT):
            if i not in used:N['only g6']+=1;ex.append(('g6',o['name'],round(b[0]),b[1],b[2]))
        # tracker time per fix
        T=GuidanceTracker();T.install(g);t0=time.perf_counter();n=0;a=0
        while a<g.total_m:
            p,h,_=g.at(a);fx=MatchResult(p[0],p[1],n+1.,11.,min(h,359.9),network_version='n');T.update(fx,g.project_fix(fx,a),5);n+=1;a+=11
        N['g6 us']+=(time.perf_counter()-t0)*1e6/n
print(dict(N),'km',round(km,1),'build ms g6',round(q(bt,.5),2),'local',round(q(lt,.5),2),'per fix us g6',round(N['g6 us']/len(bt),1),'local announce',round(q(ann,.5),2))
for e in ex[:40]:print(e)
print(len(ex))
