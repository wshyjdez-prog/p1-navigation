# 来源说明：G4 组“行道 xingdao”

- 仓库：<https://gitee.com/konrad666/xingdao>，提交 `dc9bfa2`；MIT 许可，见 [LICENSE](LICENSE)。
- 引入日期：2026-12-22；决策：`DEC-20261222-1-route-kernel-01`、`DEC-20261222-1-route-selector-01`。

| 本目录 | 对方路径 |
| --- | --- |
| `ch.cpp` | `.runtime/bench/a3/workspaces/A3_性能/05_CH/cpp/ch.cpp` |
| `algorithms.hpp`、`graph_types.hpp` | `.runtime/bench/a3/workspaces/A2_算法/` |
| `a4_bidirectional_astar_c_api.cpp`、`bidirectional_astar_variants.{cpp,hpp}`、`bidirectional_astar_received.cpp` | `.runtime/bench/a3/workspaces/A3_性能/04_双向Astar/cpp/` |
| `LICENSE` | `LICENSE` |

- 文件未修改。使用其中的 CH（收缩层次）和双向 A*（BAE*，8 个地标）；`__declspec` 由编译参数去掉。头文件中其他算法的声明没有实现，不要调用。
- 适配代码在 `roadmodel/RouteKernel.cpp`：行车模式把转向限制和门禁写进图，再交给这两种算法。
- 更新时替换以上文件，再运行 `member3-roadmodel` 与 `business-workflow` 测试。
