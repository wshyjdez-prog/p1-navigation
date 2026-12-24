"""python -I g5run.py <src-dir> <area> <outdir> <variant>  -- runs G5's own matcher (unmodified) on the exported network and fixes
variants: lag0 lag3 acc0 raw0 off   (raw = two-point edges; others = edges merged between junctions, as in G5's OSMnx graph)"""
import sys, csv, time, math, collections
src, area, out, var = sys.argv[1:5]; sys.path.insert(0, src)
import numpy as np
from pyproj import Transformer
import mapmatch.geometry as mg, mapmatch.graph as gg, mapmatch.candidate as gc
rows = lambda n: csv.DictReader(open(f"{out}/{area}.{n}.csv"))
nodes = {int(r['idx']): (float(r['lon']), float(r['lat']), float(r['x']), float(r['y'])) for r in rows('nodes')}
# Projection is hard-coded to UTM 50N in G5; use a transverse Mercator centred on the area for every city instead.
clon = np.mean([n[0] for n in nodes.values()]); clat = np.mean([n[1] for n in nodes.values()])
crs = f"+proj=tmerc +lat_0={clat} +lon_0={clon} +k=1 +ellps=WGS84 +units=m"
fwd = Transformer.from_crs("EPSG:4326", crs, always_xy=True); inv = Transformer.from_crs(crs, "EPSG:4326", always_xy=True)
mg.transformer_to_utm = fwd; mg.transformer_to_wgs = inv; gg.transformer_to_utm = fwd
E = [(int(r['id']), int(r['from']), int(r['to'])) for r in rows('alledges' if var == 'offall' else 'edges')]
g = gg.RoadGraph(); succ = collections.defaultdict(set); pred = collections.defaultdict(set)
for i, a, b in E: succ[a].add(b); pred[b].add(a)
def through(v):
    n = succ[v] | pred[v]
    if len(n) != 2: return False
    a, b = n
    return (a in pred[v]) == (b in succ[v]) and (b in pred[v]) == (a in succ[v])
chains = []
if var.startswith('raw'): chains = [[a, b] for _, a, b in E]
else:
    thr = {v for v in set(succ) | set(pred) if through(v)}; used = set()
    def walk(a, b):
        c = [a, b]; used.add((a, b))
        while c[-1] in thr:
            nx = [n for n in succ[c[-1]] if n != c[-2]]
            if len(nx) != 1 or (c[-1], nx[0]) in used: break
            used.add((c[-1], nx[0])); c.append(nx[0])
        return c
    for _, a, b in E:
        if a not in thr and (a, b) not in used: chains.append(walk(a, b))
    for _, a, b in E:
        if (a, b) not in used: chains.append(walk(a, b))   # rings
for v in set(succ) | set(pred): g.add_node(gg.Node(id=v, lon=nodes[v][0], lat=nodes[v][1]))
for k, c in enumerate(chains):
    g.add_edge(gg.Edge(id=k, u=c[0], v=c[-1], length_m=0.0, geometry=tuple(nodes[v][:2] for v in c), speed_kph=0, highway='', name='', toll=False, osmid='', length_source='missing'))
t0 = time.perf_counter(); g.prepare(); g.largest_scc = set(g.nodes)
from hmm.matcher import match_offline
from hmm.routing import RoadRouter
from g5.backends import ABDecoder, make_config
from g5.realtime import RealtimeConfig, RealtimeMatcher
from g5.anomaly import AnomalyConfig
if 'planar' in var:   # same planar metres as the C++ port, for the port check only
    import hmm.matcher as hm
    hm.haversine = lambda a, b, c, d: math.dist(fwd.transform(a, b), fwd.transform(c, d))
    def pb(a, b, c, d): p, q = fwd.transform(a, b), fwd.transform(c, d); return math.degrees(math.atan2(q[0]-p[0], q[1]-p[1])) % 360
    hm.initial_bearing = pb
    hm._local_xy = lambda lon, lat, lon0, lat0: tuple(np.subtract(fwd.transform(lon, lat), fwd.transform(lon0, lat0)))
provider = gc.SpatialIndex(g, verbose=False); router = RoadRouter(g); prep = 1000 * (time.perf_counter() - t0)
print(f"{area} {var} edges {len(E)} -> {len(g.edges)} prepare {prep:.0f} ms", file=sys.stderr)
tracks = collections.OrderedDict()
for r in rows('tracks'): tracks.setdefault(r['run'], []).append(r)
f = open(f"{out}/{area}.g5-{var}.csv", 'w'); f.write("variant,run,i,x,y,edge,ms,emitted_at\n")
def pts(rs, acc): 
    P = []
    for r in rs:
        p = dict(seq=int(r['i']), ts=float(r['i']), lon=float(r['olon']), lat=float(r['olat']), accuracy=float(r['acc']))
        if acc: p['accuracy_m'] = min(30.0, max(5.0, float(r['acc'])))
        P.append(p)
    return P
lons = [n[0] for n in nodes.values()]; lats = [n[1] for n in nodes.values()]; bbox = (min(lons)-.05, min(lats)-.05, max(lons)+.05, max(lats)+.05)
# local network metres: G5 answers in lon/lat; map back with an affine fit on the nodes (residual printed)
A = np.array([[*fwd.transform(n[0], n[1]), 1] for n in nodes.values()]); XY = np.array([[n[2], n[3]] for n in nodes.values()]); M, *_ = np.linalg.lstsq(A, XY, rcond=None)
print(f"{area} projection fit residual max {np.abs(A @ M - XY).max():.4f} m", file=sys.stderr)
def loc(lon, lat): x, y = fwd.transform(lon, lat); return (np.array([x, y, 1]) @ M)
plan = {}
if 'prior' in var:   # planned route -> merged edge ids (follow run of the same route is the plan)
    eid = {(a, b): i for i, a, b in E}; back = {i: (a, b) for i, a, b in E}; chain = {}
    for k, c in enumerate(chains):
        for a, b in zip(c, c[1:]): chain[(a, b)] = k
    for r in rows('truth'):
        if '-follow-' in r['run'] and int(r['edge']): plan.setdefault('-'.join(r['run'].split('-')[:2]), []).append(chain[back[int(r['edge'])]])
from hmm.prior import PathPrior
class PriorDecoder(ABDecoder):
    prior = None
    def decode(self, points):
        o = self._match_offline; self._match_offline = lambda *a, **k: o(*a, prior=self.prior, **k)
        try: return super().decode(points)
        finally: self._match_offline = o
for run, rs in tracks.items():
    if var in ('off','offall'):
        if '-follow-' not in run: continue
        cfg = make_config(sigma_m=5.0, radius_m=50.0, smooth_confidence=True); t = time.perf_counter(); m = match_offline(pts(rs, False), provider, router, cfg); e = 1000 * (time.perf_counter() - t)
        for p in m.points:
            if p.edge_id is None: f.write(f"g5-{var},{run},{p.seq},,,,{e:.3f},\n")
            else: x, y = loc(p.proj_lon, p.proj_lat); f.write(f"g5-{var},{run},{p.seq},{x:.3f},{y:.3f},{p.edge_id},{e:.3f},\n")
        continue
    lag = 3 if var.endswith('3') else 0; acc = 'acc' in var or 'prior' in var
    dec = PriorDecoder(provider, router, make_config(sigma_m=5.0, radius_m=50.0))
    if 'prior' in var: dec.prior = PathPrior(edge_ids=plan['-'.join(run.split('-')[:2])], weight=2.0, order_weight=0.5)
    m = RealtimeMatcher(dec, RealtimeConfig(window=20, lag=lag, anomaly=AnomalyConfig(bbox=bbox, max_speed_mps=1e9 if 'planar' in var else 55.6)))
    got = {}; n = len(rs)
    for p in pts(rs, acc):
        t = time.perf_counter(); o = m.push(p); e = 1000 * (time.perf_counter() - t)
        for r in o: got[r.seq] = (r, e, p['seq'])
    for r in m.flush(): got.setdefault(r.seq, (r, 0.0, n - 1 + 0))
    for i in range(n):
        r = got.get(i)
        if r is None or r[0].edge_id is None: f.write(f"g5-{var},{run},{i},,,,{r[1] if r else 0:.3f},{r[2] if r else ''}\n")
        else: x, y = loc(r[0].lon, r[0].lat); f.write(f"g5-{var},{run},{i},{x:.3f},{y:.3f},{r[0].edge_id},{r[1]:.3f},{r[2]}\n")
f.close()
