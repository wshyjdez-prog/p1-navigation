# NAVIT-20261223-1-buildings-3d-01

日期：2026-12-23（Asia/Shanghai）。负责人：1（模块主责 5、2）。关联决策：`DEC-20261223-1-buildings-3d-01`。对标状态：**受阻/未测**（倾斜视图耗时），**不适用**（3D 建筑）。

## 范围

| 项目 | 本组 | Navit 0.5.7 | 结论 |
| --- | --- | --- | --- |
| 倾斜的地图 | 有，20 到 55 度 | 有，`navit.xml` 第 106 行的 3D 按钮设置 `navit.pitch` | 能力对应，耗时受阻 |
| 有高度的建筑 | 有 | 所装版本的 `navit.xml` 中没有建筑高度配置 | 不适用；只核查了配置，没有源码 |

- 受阻原因：本机只有发行包，没有单帧计时，与 `NAVIT-20261111-1-area-labels-01` 相同。
- 恢复条件：从源码构建 Navit 并加入绘制计时，用同一视野比较倾斜地图。负责人：1、5。

## 本组实测

- 环境：Ubuntu 24.04 虚拟机，8 线程，9.7 GiB 内存，**没有 GPU**，软件 OpenGL（llvmpipe，LLVM 20.1.2）；Qt 6.4.2，GCC 13，Release。基线 `21cd587` 加本机未提交修改。
- 数据：`hubei-261201.osm.pbf`、`singapore.osm.pbf`。1280×800，倾斜 50 度，4 倍抗锯齿，每次 60 帧，3 轮交替。
- 结果见决策记录，原始数据见 [results-trial.txt](../trials/DEC-20261223-1-buildings-3d-01/results-trial.txt)；最终采用 C，清理后复测见 [results-final.txt](../trials/DEC-20261223-1-buildings-3d-01/results-final.txt)。
- 不可外推到真实显卡。
