# both.sh <outdir>: B1 and B2 on the 200 tracks
T=/tmp/claude-1000/s/726957001144/scratchpad; cd $T/build; mkdir -p $T/$1
for c in ${CORES:-b1 b2}; do cat $T/trial/areas.txt $T/trial/areas2.txt | while read a d la lo r n s; do echo $a $d $la $lo $r $n $s; done | xargs -P8 -L1 bash -c 'XDG_CACHE_HOME='$T'/xdg/$0 PART=live CORE='$c' WINDOW=16 timeout 115 ./mtrial export '$T'/data/$1.sqlite $0 $2 $3 $4 $5 $6 '$T/$1' > '$T/$1'/$0.'$c'.log 2>&1 || echo FAIL $0'; done
/home/abt/jupyter-env/bin/python -I $T/trial/pool.py $T/$1 ${CORES:-b1,b2}
