# NAVIT-20261222-1-offroute-direction-01

日期：2026-12-22（Asia/Shanghai）。负责人：1（跨模块；偏航主责 4）。关联决策：`DEC-20261222-1-offroute-direction-01`（最终采用 B1）。对标状态：**受阻/未测**（Navit）；本组现状与 B1、B2 已实测。

## 环境与数据

- Ubuntu 24.04，8 线程；GCC 13、Qt 6.4.2、Release。基线 `21cd587` 加本机未提交修改。
- 沿用 `NAVIT-20261222-1-map-matching-core-01` 的轨迹：湖北 4 个、新加坡 6 个区域。沿路线 100 条、中途驶离 100 条、掉头 160 条，每秒 1 点，模拟 GPS 误差分普通和高楼区两档。

## 方法

- 三种规则都在正式的 `NavigationWorkflow` 中运行，由试验开关切换；逐点送入定位，记录第一次重新规划请求和新路线的应用时间。
- 误判：车还在计划道路上就发出了重新规划请求，按轨迹计。置信区间按 50 条路线重抽样 4,000 次。
- 判断耗时用 `bench.cpp` 单独测量，不含地图匹配。

## 结果

见 [Comparison.md](../../../Comparison.md) 第 8 节。原始输出：`evidence/` 下的 `live-trial.txt`、`decision-cost.txt`、`tests.txt`。清理后的最终代码已复测，结果与试验时的 B1 相同，见 `final.txt`。试验程序在 [CMP-20261222-navigation-engine-g6](../trials/CMP-20261222-navigation-engine-g6/)，路径指向临时目录，重跑前需要修改。

## Navit

本机只有 Navit 0.5.7 发行包，没有源码，也没有能逐点送入定位并导出重新规划时刻的接口，无法用同一批轨迹比较。恢复条件：取得同版本源码，导出车辆跟踪和重新规划时刻，再用本批轨迹重测。负责人：1、4。
