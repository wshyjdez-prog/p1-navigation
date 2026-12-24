# NAVIT-20261222-render-style-01

日期：2026-12-22（Asia/Shanghai）。负责人：组员编号待确认（主责 5）。关联决策：`DEC-20261222-render-style-01`。对标状态：**受阻/未测**（Navit）；本组现状、B1、B2 与最终版本（B2，去箭头和已走路段，灰色分级）已实测。

## 环境与方法

- Ubuntu 24.04 虚拟机，8 线程，没有 GPU；GCC 13、Qt 6.4.2、Release，无窗口运行。基线 `21cd587` 加本机未提交修改。
- 湖北 OSM 数据，武汉 3 个地点，窗口 1280×800，三档缩放，各 3 轮。每轮先删除图块，从请求计时到画面完整；几何索引已提前建好，不计入。

## 结果

见 [Comparison.md](../../../Comparison.md) 第 8 节，原始数据见 [results-trial.txt](../trials/CMP-20261222-renderer-g8/results-trial.txt)；最终版本见第 9 节与 [results-final.txt](../trials/CMP-20261222-renderer-g8/results-final.txt)。

## Navit

- 本机只有 Navit 0.5.7 发行包，没有可用的同视野单帧计时，耗时无法比较，与 `NAVIT-20261111-1-area-labels-01` 的受阻原因相同。
- 恢复条件：从源码构建 Navit 并加入绘制计时，再用同一视野重测。负责人：5、1。
