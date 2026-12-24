import sys
from dev import load,AREAS
F='/tmp/claude-1000/s/726957001144/scratchpad';B='/tmp/claude-1000/s/761283692242/scratchpad'
import os;os.makedirs(B+'/in',exist_ok=True)
for a in AREAS:
    for tag,d in (('uturn',F+'/utfin'),('fin',F+'/fin')):
        with open(f'{B}/in/{a}.{tag}.plan.csv','w') as p, open(f'{B}/in/{a}.{tag}.fix.csv','w') as f:
            for t in load(d,'b2',[a]):
                if tag=='fin' and t['kind']!='follow' and t['kind']!='deviate': continue
                for l in t['ll']: p.write(f"{t['run']},{l[0]:.9f},{l[1]:.9f}\n")
                for x in t['t']: f.write(f"{t['run']},{x['i']},{x['olon']},{x['olat']},{x['acc']}\n")
