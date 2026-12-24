# planall.sh <outdir> <limitMB> <tracks per area> <parallel> [sg|hb]
T=/tmp/claude-1000/s/726957001144/scratchpad; cd $T/build; mkdir -p $T/$1
cat $T/trial/areas.txt $T/trial/areas2.txt | grep " ${5:-sg} " | while read a d la lo r n s; do echo $a $d $la $lo $r $n $s; done | xargs -P$4 -L1 bash -c 'mkdir -p '$T'/xdg/pl-$0-'$1'; XDG_CACHE_HOME='$T'/xdg/pl-$0-'$1' PART=batch PLAN=1 '${PROF:+PROF=$PROF}' MOST='$3' LIMITMB='$2' timeout 280 ./mtrial export '$T'/data/$1.sqlite $0 $2 $3 $4 5 $6 '$T/$1' > '$T/$1'/$0.log 2>&1'
