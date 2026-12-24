import json,csv,glob,collections
from dev import q
B='/tmp/claude-1000/s/761283692242/scratchpad/out'
for tag in ('uturn','fin'):
    first={}
    for f in glob.glob(f'{B}/*.{tag}.flow.csv'):
        for r in csv.DictReader(open(f)):
            if r['event']=='request': first.setdefault(r['run'],int(r['i']))
    R=json.load(open(f'{B}/dev-{tag}.json'));same=n=0;diff=[]
    d=collections.defaultdict(list)
    for kind,prof,v,_ in R:
        run,false,delay,has=v['local'];n+=1;d[kind].append((run,false,delay,has))
    # leave index
    from dev import load,leave_road,AREAS
    F='/tmp/claude-1000/s/726957001144/scratchpad/'+('utfin' if tag=='uturn' else 'fin')
    from multiprocessing import Pool
    import functools
    with Pool(7) as p: L=dict(x for a in p.starmap(load,[(F,'b2',[a]) for a in AREAS]) for x in [(t['run'],leave_road(t)) for t in a])
    for kind,rows in d.items():
        rf=sum(1 for r in rows if r[0] in first and (L[r[0]] is None or first[r[0]]<L[r[0]]));mf=sum(r[1]>0 for r in rows)
        dl=[first[r[0]]-L[r[0]] for r in rows if L[r[0]] is not None and r[0] in first and first[r[0]]>=L[r[0]]]
        agree=0
        for r in rows:
            real=first.get(r[0]); 
            if r[1]>0: agree+= real is not None and (L[r[0]] is None or real<L[r[0]])
            else: agree+= (real-L[r[0]] if real is not None and L[r[0]] is not None else None)==r[2]
        print(tag,kind,'tracks',len(rows),'false tracks real/model',rf,mf,'| first detections after leaving',len(dl),'median',q(dl,.5),'p95',q(dl,.95),'max',max(dl) if dl else None,'| identical',agree)
