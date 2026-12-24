#!/usr/bin/env bash
# 用法：measure.sh <改动前的 p1-navigation> <改动后的 p1-navigation> <输出目录>
# 两个版本交替启动，各预热 2 次、记录 15 次；使用独立的空数据目录，不恢复上次地图。
set -euo pipefail
old=$1 new=$2 out=$3
run() {
    P1_STORAGE_DATA_DIR="$out/$1" XDG_DATA_HOME="$out/$1/data" XDG_CACHE_HOME="$out/$1/cache" \
        timeout 10 "$2" --startup-report --no-restore 2>/dev/null | grep -a '^{'
}
mkdir -p "$out/before" "$out/after"
for _ in 1 2; do run before "$old" >/dev/null; run after "$new" >/dev/null; done
: > "$out/startup-before.jsonl"; : > "$out/startup-after.jsonl"
for _ in $(seq 15); do
    run before "$old" >> "$out/startup-before.jsonl"
    run after "$new" >> "$out/startup-after.jsonl"
done
