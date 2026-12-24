"""livescore.py <dir> <rules...>: first reroute request of the real NavigationWorkflow per track"""
import csv,glob,sys,re,json,random,collections,os
from dev import q,load,leave_road,AREAS
from multiprocessing import Pool
F='/tmp/claude-1000/s/726957001144/scratchpad/';C='/tmp/claude-1000/s/761283692242/scratchpad/out/leave.json'
def L_(d):
    with Pool(7) as p: return {t['run']:leave_road(t) for a in p.starmap(load,[(F+d,'b2',[a]) for a in AREAS]) for t in a}
L=json.load(open(C)) if os.path.exists(C) else {'uturn':L_('utfin'),'fin':L_('fin')};json.dump(L,open(C,'w'))
O=sys.argv[1];T={}
for v in sys.argv[2:]:
    for tag in ('uturn','fin'):
        E=collections.defaultdict(list);end={}
        for f in glob.glob(f'{O}/*.{tag}.{v}.csv'):
            for r in csv.DictReader(open(f)):
                if r['event']=='end': end[r['run']]=dict(re.findall(r'(\w+) (-?[\d.]+)',r['detail']))
                else: E[r['run']].append((int(r['i']),r['event'],r['detail']))
        assert set(end)==set(L[tag]),(v,tag,len(end))
        for kind in (['uturn'] if tag=='uturn' else ['follow','deviate']):
            runs=[r for r in end if f'-{kind}-' in r];req={r:[e for e in E[r] if e[1]=='request'] for r in runs}
            false=[r for r in runs if req[r] and (L[tag][r] is None or req[r][0][0]<L[tag][r])]
            T.setdefault(v,{})[kind]=set(false)
            s=f'{v:4}{kind:8} tracks {len(runs)} false {len(false)}'
            if kind!='follow':
                late={r:[e[0]-L[tag][r] for e in req[r] if e[0]>=L[tag][r]] for r in runs};d=[x[0] for x in late.values() if x]
                ap={r:[e[0]-L[tag][r] for e in E[r] if e[1]=='applied' and e[0]>=L[tag][r]] for r in runs};a=[x[0] for x in ap.values() if x]
                s+=f' | found {len(d)} med {q(d,.5)} p95 {q(d,.95)} max {max(d)} | new route {len(a)} med {q(a,.5)} p95 {q(a,.95)} max {max(a)}'
            on=sum(int(end[r]['after_on']) for r in runs);off=sum(int(end[r]['after_off']) for r in runs)
            s+=f' | requests {sum(map(len,req.values()))} rejected {sum(e[1]=="rejected" for r in runs for e in E[r])} max/track {max(map(len,req.values()))} | after new route: off {100*off/max(1,on+off):.1f}%'
            print(s)
if 'now' in T:
    for v in T:
        if v=='now':continue
        g=collections.defaultdict(int)
        for r in L['fin']:
            k='follow' if '-follow-' in r else 'deviate';g['-'.join(r.split('-')[:2])]+=(r in T[v][k])-(r in T['now'][k])
        k=list(g);random.seed(1);b=sorted(sum(g[random.choice(k)] for _ in k) for _ in range(4000));print(v,'extra tracks with a false reroute',sum(g.values()),'95% CI',b[100],b[3899])
