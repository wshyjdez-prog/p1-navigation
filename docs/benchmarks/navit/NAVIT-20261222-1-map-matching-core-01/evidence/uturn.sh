T=/tmp/claude-1000/s/726957001144/scratchpad; cd $T/build; mkdir -p $T/${UT:-ut}
for c in "${@:-}"; do cat $T/trial/areas.txt $T/trial/areas2.txt | while read a d la lo r n s; do echo "$a $d $la $lo $r $s"; done | xargs -P5 -L1 bash -c 'XDG_CACHE_HOME='$T'/xdg/$0 UTURN=1 PART=live CORE='$c' timeout 100 ./mtrial export '$T'/data/$1.sqlite $0 $2 $3 $4 8 $5 '$T/${UT:-ut}' > '$T/${UT:-ut}'/$0.'$c'.log 2>&1 || echo FAIL $0'; done
/home/abt/jupyter-env/bin/python -I $T/trial/uturn.py $T/${UT:-ut}
