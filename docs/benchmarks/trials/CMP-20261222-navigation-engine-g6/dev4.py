"""dev.py <dir> <variant csv suffix> : off-route decisions of both sides on identical matched fixes.
Local rule re-implemented from NavigationWorkflowLive.cpp (matched()/maybeReroute()); G6 rules are the real G6 classes."""
import sys,csv,collections,math,statistics as st,dataclasses,json,glob,os,time
sys.path.insert(0,[p for p in glob.glob('/tmp/claude-1000/s/761283692242/scratchpad/g6/x/*/')][0])
from src.navigation.deviation import DeviationDetector
from src.navigation.engine import Config
from src.navigation.geometry import RouteGeometry
from src.navigation.models import MatchResult,Route
from shapely.geometry import LineString,Point
AREAS="sgthomson sgcbd sgbedok whwuchang whhankou sgorchard sgjurong sgpunggol whguanggu whhanyang".split()
def rd(p): return list(csv.DictReader(open(p)))
def bearing(a,b): return math.degrees(math.atan2(b[0]-a[0],b[1]-a[1]))%360
def hd(a,b): return abs((a-b+180)%360-180)
def load(d,suffix,areas=AREAS):
    out=[]
    for a in areas:
        if not os.path.exists(f'{d}/{a}.tracks.csv'): continue
        N={r['idx']:r for r in rd(f'{d}/{a}.nodes.csv')}; key={(round(float(n['x']),2),round(float(n['y']),2)):(float(n['lon']),float(n['lat'])) for n in N.values()}
        xy={k:(float(n['x']),float(n['y'])) for k,n in N.items()}; ll={k:(float(n['lon']),float(n['lat'])) for k,n in N.items()}
        E={r['id']:(r['from'],r['to']) for r in rd(f'{d}/{a}.edges.csv')}; by={v:k for k,v in E.items()}
        node={(round(p[0],2),round(p[1],2)):k for k,p in xy.items()}
        T=collections.defaultdict(list);P=collections.defaultdict(list);M=collections.defaultdict(dict)
        for r in rd(f'{d}/{a}.tracks.csv'):T[r['run']].append(r)
        for r in rd(f'{d}/{a}.plan.csv'):P[r['run']].append((float(r['x']),float(r['y'])))
        for r in rd(f'{d}/{a}.{suffix}.csv'):M[r['run']][int(r['i'])]=r
        # local affine xy->lonlat from the two ends of each matched edge (points lie on edges)
        for run,t in T.items():
            plan=P[run]; ids=[]
            for p in plan:
                k=node.get((round(p[0],2),round(p[1],2)))
                if k is None: # rounding boundary
                    k=min(xy,key=lambda q:(xy[q][0]-p[0])**2+(xy[q][1]-p[1])**2)
                ids.append(k)
            pe=[by[(x,y)] for x,y in zip(ids,ids[1:])]
            fx=[]
            for i,f in enumerate(t):
                m=M[run].get(i)
                if m is None or m['x']=='': fx.append(None);continue
                u,v=E[m['edge']];x=float(m['x']);y=float(m['y']);A,Bp=xy[u],xy[v];L=(Bp[0]-A[0])**2+(Bp[1]-A[1])**2
                s=((x-A[0])*(Bp[0]-A[0])+(y-A[1])*(Bp[1]-A[1]))/L if L else 0
                la,lb=ll[u],ll[v]; lon=la[0]+s*(lb[0]-la[0]);lat=la[1]+s*(lb[1]-la[1])
                # the route layer may have moved the point off the matched edge: add the offset from its foot point
                lat+=(y-(A[1]+s*(Bp[1]-A[1])))/111195.08;lon+=(x-(A[0]+s*(Bp[0]-A[0])))/(111195.08*math.cos(math.radians(la[1])))
                fx.append(dict(x=x,y=y,lon=lon,lat=lat,edge=m['edge'],head=bearing(A,Bp)))
            out.append(dict(area=a,run=run,kind=t[0]['kind'],prof=t[0]['profile'],t=t,plan=plan,line=LineString(plan),pe=pe,ll=[ll[k] for k in ids],fx=fx,xy=xy,E=E))
    return out
class Local:
    """15 m / >=3 s / >=3 consecutive frames, distance only; 10 s between reroutes"""
    def __init__(s,tr,lim=15): s.tr=tr;s.lim=lim;s.since=None;s.n=0
    def step(s,i,f):
        if f is None or s.tr['line'].distance(Point(f['x'],f['y']))<=s.lim: s.since=None;s.n=0;return False
        if s.since is None:s.since=i
        s.n+=1;return s.n>=3 and i-s.since>=3
def motion(t,i,base=20.):
    """heading of the raw GPS displacement over the last >= base metres (at most 6 fixes); None when too slow"""
    x=(float(t[i]['ox']),float(t[i]['oy']))
    for k in range(i-1,max(-1,i-7),-1):
        y=(float(t[k]['ox']),float(t[k]['oy']));d=math.dist(x,y)
        if d>=base: return bearing(y,x) if d>=2*(i-k) else None
class G6:
    def __init__(s,tr,conf,cfg,identity=True,gps=False):
        s.tr=tr;s.gps=gps
        r=tr['ll'];e=tr['pe'];keep=[0]+[k for k in range(1,len(r)) if r[k]!=r[k-1]]
        s.route=Route('r','r',tuple(r[k] for k in keep),tuple(e[k-1] for k in keep[1:]),'net1');s.g=RouteGeometry(s.route);s.d=DeviationDetector();s.conf=conf;s.cfg=cfg;s.prog=0.;s.id=identity
    def step(s,i,f):
        if f is None: s.d.reset();return False
        h=motion(s.tr['t'],i) if s.gps else f['head'];fix=MatchResult(f['lon'],f['lat'],i+1.,11.,h or 0.,f['edge'] if s.id else None,0,s.conf,network_version='net1',heading_valid=h is not None)
        p=s.g.project_fix(fix,s.prog);s.prog=p.progress_m
        s.last=s.d.assess(fix,s.route,p,s.cfg);return s.last['status']=='confirmed'
class Way:
    """distance rule plus travel against the nearest planned segment (G6's 135 degree wrong-way evidence)"""
    def __init__(s,tr,far=15,secs=3,shared=True,near=None,gps=0,legs=False,cont=True):
        s.cont=cont;s.gps=gps;s.legs=legs
        s.tr=tr;s.far=far;s.secs=secs;s.shared=shared;s.near=near;s.a=s.b=None;s.na=s.nb=0
        r=tr['ll'];keep=[0]+[k for k in range(1,len(r)) if r[k]!=r[k-1]];e=tr['pe'];s.g=RouteGeometry(Route('r','r',tuple(r[k] for k in keep),tuple(e[k-1] for k in keep[1:]),'n'));s.p=0.
    def step(s,i,f):
        if f is None: s.a=s.b=None;s.na=s.nb=0;return False
        p=s.g.project((f['lon'],f['lat']),s.p if s.cont else None);s.p=p.progress_m;mv=max(0,i-3);t=s.tr['t']
        moving=math.dist((float(t[i]['ox']),float(t[i]['oy'])),(float(t[mv]['ox']),float(t[mv]['oy'])))>=2*(i-mv) and i>mv
        off=p.distance_m>s.far;wrong=moving and hd(f['head'],p.heading_deg)>=135 and (s.near is None or p.distance_m<=s.near)
        if s.legs and wrong:
            q0=Point(f['x'],f['y']);wrong=not any(hd(f['head'],bearing(a,b))<90 and LineString((a,b)).distance(q0)<=s.far for a,b in zip(s.tr['plan'],s.tr['plan'][1:]) if a!=b)
        if s.gps:
            h=motion(t,i,s.gps);w2=h is not None and hd(h,p.heading_deg)>=135;wrong=wrong and w2 if s.gps else wrong
        if s.shared: off=off or wrong
        if off:
            if s.a is None:s.a=i
            s.na+=1
        else: s.a=None;s.na=0
        if wrong and not s.shared:
            if s.b is None:s.b=i
            s.nb+=1
        else: s.b=None;s.nb=0
        return (s.na>=3 and i-s.a>=3) or (s.nb>=3 and i-s.b>=s.secs)
VAR={'local':lambda t:Local(t),'both20':lambda t:Way(t,gps=20.),'+legs':lambda t:Way(t,gps=20.,legs=True),'no cont':lambda t:Way(t,gps=20.,cont=False),'no cont+legs':lambda t:Way(t,gps=20.,legs=True,cont=False)}
def q(v,f):
    v=sorted(v);return v[min(len(v)-1,max(0,math.ceil(f*len(v))-1))] if v else float('nan')
def evaluate(tracks,leave):
    res={}
    for name,mk in VAR.items():
        rows=[]
        for t in tracks:
            det=mk(t);L=leave(t);false=0;first=None;prev=False
            for i,f in enumerate(t['fx']):
                c=det.step(i,f)
                if c and not prev and (L is None or i<L): false+=1
                if c and L is not None and i>=L and first is None: first=i
                prev=c
            rows.append((t['run'],false,None if L is None else (None if first is None else first-L),L is not None))
        res[name]=rows
    return res
def show(title,res,n):
    print(f'\n## {title} ({n} tracks)\n{"variant":14}{"false":>7}{"trk":>5}{"found":>10}{"med s":>7}{"p95 s":>7}{"max s":>7}')
    for k,rows in res.items():
        d=[r[2] for r in rows if r[3] and r[2] is not None];nd=sum(r[3] for r in rows)
        print(f'{k:14}{sum(r[1] for r in rows):7}{sum(r[1]>0 for r in rows):5}{len(d):6}/{nd:<3}{q(d,.5):7.0f}{q(d,.95):7.0f}{max(d) if d else float("nan"):7.0f}')
def leave_road(t): # first fix whose true edge is not part of the plan
    s=set(t['pe'])
    for i,f in enumerate(t['t']):
        if f['edge'] not in s: return i
def job(x):
    d,suffix,a=x;tr=load(d,suffix,[a]);return [(t['kind'],t['prof'],{k:v[0] for k,v in evaluate([t],leave_road).items()},len(t['t'])) for t in tr]
if __name__=='__main__':
    from multiprocessing import Pool
    d,suffix,o=sys.argv[1:4]
    with Pool(7) as p: R=[r for x in p.map(job,[(d,suffix,a) for a in AREAS],1) for r in x]
    print('tracks',len(R),'fixes',sum(r[3] for r in R));json.dump(R,open(o,'w'))
    for n,g in (('first five',AREAS[:5]),('last five',AREAS[5:])):
        print(n,{v:sum(r[2][v][1] for r in R if r[2][v][0].split('-')[0] in g) for v in VAR})
    for k in sorted({r[0] for r in R}):
        for p in ('default','urban',None):
            s=[r for r in R if r[0]==k and (p is None or r[1]==p)];show(f'{k} {p or "all"}',{v:[r[2][v] for r in s] for v in VAR},len(s))
