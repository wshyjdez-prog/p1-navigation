#!/bin/bash
# 用法：perf.sh <试验程序> <湖北数据> <新加坡数据> <输出目录>；逐个进程依次运行，每种 3 次
T=$1; H=$2; G=$3; O=$4; W="30.553 114.320"; mkdir -p $O
for n in 1 2 3; do for o in base A C; do
  timeout 170 $T perf $o $H area $W 10 200 3 > $O/wuhan-$o-$n.txt 2>&1
  timeout 170 $T perf $o $G area 1.320 103.850 5 200 3 > $O/singapore-$o-$n.txt 2>&1
  timeout 170 $T perf $o $H tier $W 32.630 110.790 20 15 > $O/shiyan-$o-$n.txt 2>&1
done; done
echo done
