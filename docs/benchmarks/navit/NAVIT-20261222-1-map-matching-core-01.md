# NAVIT-20261222-1-map-matching-core-01

日期：2026-12-22（Asia/Shanghai）。负责人：1（跨模块；匹配主责 3）。关联决策：`DEC-20261222-1-map-matching-core-01`（最终采用 B2）。对标状态：**受阻/未测**（Navit）；本组现状与 B1、B2 已实测。

## 环境与数据

- Ubuntu 24.04，i7-13620H 8 线程，9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83；Release。基线 `21cd587` 加本机未提交修改；FMM `19ef34e`。
- 湖北 4 个、新加坡 6 个区域（中心与半径见 `evidence/areas*.txt`），共 50 条随机行车路线。每条分“沿路线”和“中途偏离”，各用普通、高楼区两档模拟 GPS 误差，合计 200 条轨迹、43,158 点，每秒 1 点，随机种子固定。
- 掉头：路线在双向道路中段掉头，每档误差 80 次，见 `evidence/uturn.txt`。

## 方法

- 三种核心都经正式的 `FmmMapMatcher` 运行，使用同一批点、同一路网和同一路线层；窗口 16 点。
- 错路率：匹配点离真实行驶道路超过 5 m 的比例。置信区间按 50 条路线重抽样 2,000 次。
- 每点耗时与内存在新加坡 CBD 单独顺序测得，4,464 点；其余为多区域并行，不影响结果。

## 结果

见 [Comparison.md](../../../Comparison.md) 第 8 节。原始输出：`evidence/` 下的 `accuracy.txt`、`paired.txt`、`uturn.txt`、`timing.txt`、`port-check.txt`、`tests.txt`。试验程序也在其中，路径指向当时的临时目录，重跑前需要修改。

清理后的最终代码已复测：200 条轨迹与试验版逐点相同，见 `evidence/final.txt`。

批量匹配修复的数据见 `evidence/batch.txt`，说明见 Comparison.md 第 9 节。

## Navit

本机只有 Navit 0.5.7 发行包，没有源码，也没有能逐点导出匹配结果的接口，无法在同一批点上比较。恢复条件：取得同版本源码，导出其车辆跟踪（track）结果，再用本批轨迹重测。负责人：1、3。
