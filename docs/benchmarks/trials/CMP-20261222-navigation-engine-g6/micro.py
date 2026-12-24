"""parallel road test, GPS outage and per-fix engine time with the real G6 engine"""
import time,json,statistics as st
from dev import G6,Local,Way,Config,load,RouteGeometry,q
from src.navigation.engine import NavigationEngine
from src.navigation.models import Route,MatchResult
from src.navigation.geometry import distance
from shapely.geometry import LineString
import math
# straight 2 km route due east at 30.5N, vehicle on a same-direction parallel road at a given offset
R=6371008.8;lat=30.5;mx=math.radians(1)*R*math.cos(math.radians(lat));my=math.radians(1)*R
tr=dict(ll=[(114.3+x/mx,lat) for x in (0,1000,2000)],pe=['a','b'],plan=[(0,0),(1000,0),(2000,0)],line=LineString([(0,0),(2000,0)]),t=[dict(ox=i*11,oy=0) for i in range(30)])
for off in (8,12,18,25,40,60):
    fx=[dict(x=i*11.,y=float(off),lon=114.3+i*11/mx,lat=lat+off/my,edge='p',head=90.) for i in range(30)];row=[]
    for n,m in (('local',Local(tr)),('g6 as-is',G6(tr,None,Config())),('g6 conf.9',G6(tr,.9,Config())),('g6 no-edge',G6(tr,None,Config(),False)),('local+way',Way(tr))):
        row.append(f"{n}:{next((i for i,f in enumerate(fx) if m.step(i,f)),None)}")
    print('parallel',off,'m',row)
# outage
g=G6(tr,None,Config());rt=g.route.to_dict();rt['coordinates']=[list(c) for c in rt['coordinates']]
e=NavigationEngine(Config())
def pos(i,**k): return dict(crs='EPSG:4326',longitude=114.3+i*11/mx,latitude=lat,timestamp_s=i+1.,speed_mps=11.,heading_deg=90.,edge_id='a',network_version='net1',**k)
for i in range(5):
    e.tick(1);e.dispatch('POSITION',pos(i));
    if i==0:e.dispatch('LOAD_ROUTE',rt)
print('before outage',e.state)
for i in range(5,13):e.tick(1)
print('after 8 s without fixes',e.state,sorted(e.pause_reasons))
for i in range(13,20):e.tick(1);e.dispatch('POSITION',pos(i))
print('7 s after fixes return',e.state,'|',e.message,'| progress',round(e.progress_m),'true',19*11)
print('RESUME',e.dispatch('RESUME'),e.state)
F='/tmp/claude-1000/s/726957001144/scratchpad/fin';ts=[]
for t in load(F,'b2',['sgcbd'])[:12]:
    g=G6(t,None,Config());rt=g.route.to_dict();rt['coordinates']=[list(c) for c in rt['coordinates']];e=NavigationEngine(Config(reroute_strategy='delayed'));on=False
    for i,f in enumerate(t['fx']):
        if not f:continue
        e.tick(1);s=time.perf_counter();e.dispatch('POSITION',dict(crs='EPSG:4326',longitude=f['lon'],latitude=f['lat'],timestamp_s=i+1.,speed_mps=11.,heading_deg=min(359.9,f['head']),edge_id=f['edge'],network_version='net1'))
        if on:ts.append((time.perf_counter()-s)*1e3)
        else:on=e.dispatch('LOAD_ROUTE',rt)
print('G6 engine per fix ms median',round(q(ts,.5),3),'p95',round(q(ts,.95),3),'n',len(ts))
