import sys; d,vs=sys.argv[1],sys.argv[2].split(',')
sys.argv=['s',d]+"sgthomson sgcbd sgbedok whwuchang whhankou sgorchard sgjurong sgpunggol whguanggu whhanyang".split()
exec(open('/tmp/claude-1000/s/726957001144/scratchpad/trial/score.py').read().split("live = [v")[0])
S={'all':lambda r:True,'follow':lambda r:'-follow-' in r,'deviate':lambda r:'-deviate-' in r,'default':lambda r:r.endswith('default'),'urban':lambda r:r.endswith('urban')}
for v in vs:
    x={k:score(v,s) for k,s in S.items()}; a=x['all']; D=x['deviate']
    print(f"{v:16} n{a['n']} un{a['un']} wrong "+' '.join(f"{k} {x[k]['pct']:.2f}" for k in S)+f" | long {a['longest']} false {a['false']} jumps {a['jumps']} e50 {a['e50']:.2f} e95 {a['e95']:.1f} | det {D['d50']}/{D['dmax']} miss {D['missed']}/{D['nd']} | ms {a['ms50']:.3f}/{a['ms95']:.3f}")
