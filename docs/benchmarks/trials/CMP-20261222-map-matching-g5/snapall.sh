# snapall.sh <outdir> <areas.txt> : local route layer on G5 output
cd $1; while read a d la lo r n s; do (python3 -I - $a <<'P'
import csv,sys
a=sys.argv[1];T=list(csv.DictReader(open(f'{a}.tracks.csv')))
for v in ('lag0','acc0','prior0'):
    R={(r['run'],r['i']):r for r in csv.DictReader(open(f'{a}.g5-{v}.csv'))}
    with open(f'{a}.in-{v}.csv','w') as f:
        f.write('run,i,ox,oy,acc,hx,hy\n')
        for t in T:
            r=R.get((t['run'],t['i']),{'x':'','y':''});f.write(f"{t['run']},{t['i']},{t['ox']},{t['oy']},{t['acc']},{r['x']},{r['y']}\n")
P
for v in lag0 acc0 prior0; do ../build/mtrial snap ../data/$d.sqlite $a $la $lo $r . $a.in-$v.csv $a.sn-$v.csv 2>/dev/null; done; (echo variant,run,i,x,y,edge,ms; for v in lag0 acc0 prior0; do tail -n +2 $a.sn-$v.csv | awk -F, -v v=$v '{print "snap-g5-"v","$1","$2","$3","$4",0,"$5}'; done) > $a.snapped.csv) & done < $2; wait
