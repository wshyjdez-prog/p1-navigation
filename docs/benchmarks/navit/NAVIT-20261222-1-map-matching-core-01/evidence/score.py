"""python score.py <outdir> [areas...]: common scoring of every variant against the driven route"""
import sys, csv, collections, math, statistics as st, os
from shapely.geometry import LineString, Point
import shapely
out = sys.argv[1]; areas = sys.argv[2:] or ['sgthomson','sgcbd','sgbedok','whwuchang','whhankou']
def q(v, f): v = sorted(v); return v[min(len(v)-1, max(0, math.ceil(f*len(v))-1))] if v else float('nan')
def rd(p): return csv.DictReader(open(p)) if os.path.exists(p) else []
def poly(p):
    d = collections.defaultdict(list)
    for r in rd(p): d[r['run']].append((float(r['x']), float(r['y'])))
    return {k: LineString(v) for k, v in d.items()}
T, truth, plan = {}, {}, {}; res = collections.defaultdict(dict)
for a in areas:
    for r in rd(f'{out}/{a}.tracks.csv'): T.setdefault(r['run'], []).append(r)
    truth.update(poly(f'{out}/{a}.truth.csv')); plan.update(poly(f'{out}/{a}.plan.csv'))
    for n in ('local','g5-lag0','g5-lag3','g5-acc0','g5-raw0','g5-off','g5-offall','g5-rawacc0','g5-prior0','g5-planar-acc0','g5-planar-prior0','core20','core16','b1','b2','local20','batch','snapped'):
        for r in rd(f'{out}/{a}.{n}.csv'): res[r['variant']].setdefault(r['run'], {})[int(r['i'])] = r
def score(v, sel):
    c = dict(n=0, un=0, wrong=0, jumps=0, longest=0); cross, err, ms, shown = [], [], [], []; delays, missed, false = [], 0, 0; seen = set()
    for run, t in T.items():
        if not sel(run) or run not in res[v]: continue
        R = res[v][run]; bad = 0; prev = None; offs = None; t_leave = None; det = None; cnt = 0
        for i, f in enumerate(t):
            if i == 0: continue
            c['n'] += 1; r = R.get(i)
            if r is None or r['x'] == '': c['un'] += 1; bad = 0; cnt = 0; continue
            p = Point(float(r['x']), float(r['y'])); d = p.distance(truth[run]); w = d > 5
            cross.append(d); err.append(math.dist((p.x, p.y), (float(f['tx']), float(f['ty']))))
            late = int(r.get('emitted_at') or i) if v.startswith('g5') and not v.startswith('g5-off') else i
            if late < len(t): shown.append(math.dist((p.x, p.y), (float(t[late]['tx']), float(t[late]['ty']))))
            if v in ('batch','batch-tuned','g5-off','g5-offall'):
                if run not in seen: seen.add(run); ms.append(float(r['ms']))
            else: ms.append(float(r['ms']))
            c['wrong'] += w; bad = bad+1 if w else 0; c['longest'] = max(c['longest'], bad); c['jumps'] += (prev is not None and prev != w); prev = w
            # off-route rule of this project: > 15 m from the plan for >= 3 s (4 fixes)
            off = p.distance(plan[run]) > 15; cnt = cnt+1 if off else 0
            tru = Point(float(f['tx']), float(f['ty'])).distance(plan[run]) > 15
            if tru and t_leave is None: t_leave = i
            if cnt >= 4 and det is None and (t_leave is not None): det = late
            if cnt == 4 and t_leave is None: false += 1
        if t_leave is not None:
            if det is None: missed += 1
            else: delays.append(det - t_leave)
    m = c['n'] - c['un']
    return dict(**c, m=m, pct=100*c['wrong']/m if m else float('nan'), c95=q(cross,.95), e50=q(err,.5), e95=q(err,.95), s50=q(shown,.5), s95=q(shown,.95), ms50=q(ms,.5), ms95=q(ms,.95), false=false, d50=q(delays,.5), dmax=max(delays) if delays else float('nan'), missed=missed, nd=len(delays)+missed)
order = [v for v in ('local','fmm','b1','b2','core-acc20','core-acc16','core-prior20','core-prior16','g5-planar-acc0','g5-planar-prior0','local20','fmm20','g5-rawacc0','g5-lag0','g5-lag3','g5-acc0','g5-raw0','g5-prior0','snap-g5-lag0','snap-g5-acc0','snap-g5-prior0','batch','batch-tuned','g5-off','g5-offall') if v in res]
def show(title, sel, vs):
    print(f'\n## {title}\n{"variant":14}{"n":>6}{"un":>5}{"wrong%":>8}{"jump":>6}{"long":>5}{"c95":>7}{"e50":>6}{"e95":>6}{"shown50":>8}{"shown95":>8}{"ms50":>8}{"ms95":>8}{"falseRR":>8}{"det50":>6}{"detmax":>7}{"miss":>6}')
    for v in vs:
        s = score(v, sel)
        if s['n']: print(f"{v:14}{s['n']:6}{s['un']:5}{s['pct']:8.2f}{s['jumps']:6}{s['longest']:5}{s['c95']:7.2f}{s['e50']:6.2f}{s['e95']:6.1f}{s['s50']:8.1f}{s['s95']:8.1f}{s['ms50']:8.2f}{s['ms95']:8.2f}{s['false']:8}{s['d50']:6.0f}{s['dmax']:7.0f}{s['missed']:3}/{s['nd']}")
live = [v for v in order if v not in ('batch','batch-tuned','g5-off','g5-offall')]; bat = [v for v in order if v in ('batch','batch-tuned','g5-off','g5-offall')]
show('follow route, all', lambda r: '-follow-' in r, live)
show('follow default', lambda r: r.endswith('follow-default'), live); show('follow urban', lambda r: r.endswith('follow-urban'), live)
show('deviate, all', lambda r: '-deviate-' in r, live); show('deviate default', lambda r: r.endswith('deviate-default'), live); show('deviate urban', lambda r: r.endswith('deviate-urban'), live)
for a in areas: show(a, lambda r, a=a: r.startswith(a+'-'), live)
if bat: show('batch', lambda r: '-follow-' in r, bat); show('batch SG', lambda r: '-follow-' in r and r.startswith('sg'), bat); show('batch WH', lambda r: '-follow-' in r and r.startswith('wh'), bat)
