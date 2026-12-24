# rounds x variants x scenes, one process at a time
cd $(dirname $0); B=/home/abt/navigation/build/p1-buildings3d-trial
for r in $1; do for v in $2; do for c in "hb 114.36 30.536" "sg 103.851 1.284"; do set -- $c; for w in 750 1500 3000; do
timeout 60 $B $PWD/$(ls $1/*.sqlite) $PWD/w$1 $v $2 $3 $w 50 shots/$1-$v-$w.png 2>/dev/null | sed "s/^/r$r $1 /"; done; done; done; done
