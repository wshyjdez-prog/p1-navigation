#!/bin/bash
# 用法：quality.sh <试验程序> <湖北数据> <新加坡数据> <输出目录>；三批，每批两个进程
T=$1; H=$2; G=$3; O=$4; W="30.553 114.320"; mkdir -p $O
run(){ n=$1; shift; timeout 170 $T quality "$@" $O/$n.csv > $O/$n.txt 2>&1; echo "$n exit $?"; }
( run wuhan $H area $W 10 200; run huangshi $H tier $W 30.200 115.040 20; run jingzhou $H tier $W 30.330 112.240 20 ) &
( run singapore $G area 1.320 103.850 5 200; run yichang $H tier $W 30.690 111.290 20; run xiangyang $H tier $W 32.010 112.120 20 ) &
wait
run shiyan $H tier $W 32.630 110.790 20
