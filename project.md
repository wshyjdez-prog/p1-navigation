# P1 Linux 导航应用：总体规划与实现状态

最后更新：2026-12-26（Asia/Shanghai）。组员：1、2、3、4、5。

当前第四次集成增量（2026-12-18，1 号）：版本 1.0.0。新增“收藏历史”“离线数据”页与设置页持久偏好（经 2 号 `UserStore`/`AsyncStorageService`），语音“导航到 + 收藏名”/重新规划/缩放/开关播报接入地图页真实导航，首帧后恢复上次地图、非首屏页面延迟创建，`BUILD_TESTING=OFF` 发布构建修复，安装附带 README/用户手册/API 文档。统一 Ubuntu 全量 CTest 37/37，安装态冒烟通过；启动对标 `NAVIT-20261218-1-startup-user-01`（窗口可见中位 158 ms，修改前 162 ms，Navit 51 ms）。见下方 2026-12-18 记录与 [1 号第 4 次作业说明](docs/assignment-4-member1-final.md)。

当前第四次渲染增量（2026-12-17，5 号）：对照 Navit `a27e0ab` 的 `graphics_methods`、显示列表、`draw_mode(begin/end)` 单帧提交及 Qt 后端，LinuxRenderer 改用轻量索引排序绘制瓦片/路线/标记并对画布外图元裁剪；导航卡适配明暗主题；`RenderStats` 增加帧/底图缓存内存，基准程序按进程输出等效 FPS、图像内存与 Linux 峰值 RSS；新增 Linux 截图/可选录屏脚本与第四次交付说明。Windows Qt 6.12 代码级冒烟编译通过、6 项渲染测试退出码 0；统一 Ubuntu 最终性能采集和 Navit 同场景数据仍待实测，对应 `NAVIT-20261217-5-renderer-final-01` 为受阻（未测），不填写推测数字。

当前存储增量（2026-12-10，2 号，第 4 次作业本人部分）：在 2026-12-01 的 StorageAdapter 基础上新增**G7 离线包下载/存储/更新**与**文件读写异步**能力——`PackageSourceReader` 传输缝 + `LocalMirrorPackageSource`（本地目录 / `file://` 离线仓库，`http(s)://` 明确拒绝，不引入网络依赖）、`OfflineStore::planUpdate()`（版本比对 + `PackageUpdatePlan`，只读不下载）、`OfflineStore::updateFromSource()`（文件级增量：未变化文件从本地复用、只传变化文件、`downloads/<id>/` 断点续传、边传边算 SHA-256、原子发布 + 可选二次校验、失败保留旧版本）、`clearDownloadCache()`，以及 `AsyncStorageService`（后台单线程队列 + Qt 排队信号，安装/更新/校验/删除不阻塞 UI）。契约按第 3 节确认 X07 采用**方案 A**（传输抽象 + 本地/离线仓库，HTTP 预留 seam）；按第 7.1 节组员选择“忽略：仅本次跳过方案对比规则”（`DEC-20261210-2-offline-update-01`）。**本轮宿主终端不可用（`pwsh` 退出 `0xC0000142`）且无统一 Ubuntu 环境，新增源码既未在本机也未在 Ubuntu 构建/CTest**，模块保持进行中。2026-12-01 的基础能力（SQLite 用户数据、离线包格式/安装/校验、bundled 包随 `cmake --install` 分发、本机 Qt 6.11 预检 20/20、真实 `test.osmx` 冒烟）见下方 2026-12-01 记录，本轮不重复。详见 [存储适配说明](docs/storage-adapter.md) 第 4.4/4.5/10.3 节。

当前车辆图标修复（2026-12-03，1 号跨模块，影响 3/4 号）：FMM 单次耗时超过定位间隔时车辆图标永不出现（只发布“属于最新定位点”的结果）；新增仅供显示的 `displayMatch`/`navigationPositionUpdated`，偏航与重算仍只用最新定位点的结果。定位位置改用蓝色导航位置图标（取代起点 A）。详见下方记录。

当前定位按钮增量（2026-12-03，1 号跨模块，主责 4/5 号）：地图右下角新增“定位到我的位置”，先用 GeoClue2，失败或无权限时用 IP 定位（ipapi.co → ipinfo.io，城市级），地图居中；系统定位显示位置与精度圈，IP 定位直接设为起点（不显示范围）。本机 GeoClue2 被拒，IP 定位约 1.1 s 成功。详见下方 2026-12-03 定位按钮记录。

当前真实定位增量（2026-12-03，1 号跨模块，主责 4 号）：地图页导航栏可选“真实定位（GeoClue2）”，接入 4 号 `GeoClue2LocationSource`，走与模拟相同的 FMM 匹配/偏航/引导链路；同时修正该适配器的会话判定缺陷（GetClient 回复总被丢弃、永远 10 s 超时，从未取得过位置）。本机 GNOME 定位服务关闭，实测得到“定位权限被拒绝”，真实位置未取得。详见下方 2026-12-03 真实定位记录。

当前地图匹配增量（2026-12-03，1 号授权跨模块修改；主责 3 号，影响 4、5 号）：新加坡高密度路网连续匹配常错到平行道路，按 AGENTS 第 7 节试验 A/B 后选定 **B**（自适应 gps_error + 48 候选 + reverse_tolerance + 路线先验/航向/滞回稳定层），已清理试验开关与试验程序。新加坡 7 条路线 5752 点错路率：基线 7.17% → 正式 2.64%，耗时不变（约 260 ms/点，受 fmm 每点重载 UBODT 限制）。详见下方 2026-12-03 记录、`DEC-20261203-1-map-matching-01`、`NAVIT-20261203-1-map-matching-01`。

当前第三次作业开源化增量（2026-12-01，1 号授权跨模块修改；主责 2、3、4 号）：涉及对外接口且原为手写的算法改用开源实现，公共契约不变——偏航距离/沿线里程改为 Boost.Geometry R*-tree + `closest_points`（`src/algorithms/progress/`，`DEC-20261201-1-route-progress-01`）；导航五态与偏航去抖改为 Boost.MSM（`src/navigation/fsm/`，`DEC-20261201-1-nav-fsm-01`）；`GeoProjector` 改为 Boost.Geometry srs 横轴墨卡托并新增 `inverse()`（`DEC-20261201-1-geo-projector-01`）。2 号离线包安装暂存改为 libarchive 安全写入（新增 `libarchive-dev` 依赖，`DEC-20261201-1-offline-package-01`），不替代 G7/X07。Navit 对标受阻/不适用（`NAVIT-20261201-1-open-source-swap-01`）。未提交。

当前轨迹点增量（2026-11-27，1 号；匹配算法属 3 号，未改）：地图右键新增“设为轨迹点（第 N 个）”，地图菜单新增“导出轨迹点…”（`latitude,longitude` CSV）、“进行地图匹配”、“清除轨迹点”。匹配复用真实 FMM/HMM；轨迹点超出已加载区域时，自动加载其外框 + 1 km 的道路。湖北真实数据 6/6 成功，偏离真实路线中位 0 m；单次约 47 s，主要是 UBODT 预计算。`map.track` 改回 design.md 的绿色。根 CTest 23/23。详见下方 2026-11-27 记录。

当前路网建模增量（2026-11-26，1 号授权跨模块修改；主责 3 号，影响 2、4 号）：`NavigationWorkflow` 中自写的路网建模（等距圆柱投影、GraphData 转换、网格/线性扫描吸附、每次查询都要重建的 Boost 图）改为开源实现：新模块 `src/algorithms/roadmodel/`，用 **Boost.Graph `compressed_sparse_row_graph`**（每个路网建一次；行车模式用 `filtered_graph`）、**Boost.Geometry R*-tree** 吸附（按模式和方向过滤）、Boost.Geometry srs 横轴墨卡托投影与 haversine 边长，`astar_search` 以地表直线距离为下界。数据导入模块与 `OsmxDataset`/`ImportedDataset` 契约不变。按 `DEC-20261126-1-road-model-01` 实测了 A（Boost 一体）和 B（Boost+GeographicLib），组员 1 选 A，B 已清理，不新增依赖。根 CTest 23/23。湖北 10 km 路网单次查询中位 43.3→1.47 ms，建网 14→65 ms；端到端规划与旧实现持平（−2% 至 +18%）；Navit 对标受阻（`NAVIT-20261126-1-road-model-01`）。需 3、4 号评审，模块保持进行中。详见下方 2026-11-26 记录。

当前导航展示增量（2026-11-25，5 号，第 3 次作业本人部分）：地图页已消费 `NavigationWorkflow` 中的真实 A* 路线，生成来源强制为 `mock` 的 `NavigationSnapshot`，用于第三次作业模拟回放演示。当前位置沿路线移动并显示方向标记；LinuxRenderer 同步展示转向、速度、剩余距离和预计剩余时间；底部控制栏支持开始、暂停/继续、停止及 1×/2×/4× 回放，到达后可重新回放。2026-11-28 将模拟导航中的距离、线路插值和方位角改为开源 **Boost.Geometry 1.83 geographic Vincenty** 策略，删除手写经纬度近似公式；A* 仍使用 3 号接入的 Boost.Graph。新增 `src/ui/map/NavigationSimulation.*` 与导航模拟测试。统一 Ubuntu / Boost 1.83 编译与桌面运行待复验；为缺少语音资源时增加 `P1_BUILD_VOICE=OFF`，默认仍构建完整语音模块。详见 [导航仪表盘说明](docs/assignment-3-navigation-ui.md)。

当前语音增量（2026-11-23，1 号，第 3 次作业本人部分）：新增语音 PAL **LinuxVoiceAdapter**——`libp1_voice.so` 只导出纯 C ABI（`include/contracts/VoiceFfi.h`，10 个 `p1_voice_*` 函数），speak() 调本地 **Piper** 中文 TTS、listen() 调本地 **Vosk** 普通话 ASR，回调只在分发线程串行送达核心层，销毁后零回调；Qt 侧 `VoiceService`/`VoiceNavigationBridge` 把引导播报、偏航/到达打断、语音指令接到 4 号 `NavigationController` 契约；新增“语音助手”页面、麦克风探测与应用内同意、Flatpak 权限声明模板、离线语音资源安装（`share/p1-navigation/voice`）。G10（X09）无接口，按组员 1 要求以开源本地语音代替。后端按 `DEC-20261123-1-voice-backend-01` 对 espeak-ng+Vosk / speech-dispatcher+Vosk / Piper+whisper.cpp 实测后，组员 1 选定 **Piper+Vosk**，其余已清理。根 CTest 22/22。**虚拟机无声卡/麦克风，真人语音与扬声器听感未测；4 号状态机尚未实现，桥接用契约 Fake 验证**；Navit 对标部分完成（`NAVIT-20261123-1-voice-01`）。详见 [语音适配说明](docs/voice-adapter.md) 与下方 2026-11-23 记录。

当前存储增量（2026-12-01，2 号，第 3 次作业本人部分）：新增 **StorageAdapter** 存储 PAL——`p1_storage`（SQLite 用户偏好/收藏/历史 + 本地文件系统离线包）、`p1-storage-cli`（info/packages/prefs/favorites/history/bench）、`p1-storage-tests`，契约 `include/contracts/StorageAdapter.h` 与 `StorageTypes.h`。离线包采用目录 + `manifest.json`（schema `p1-offline-package/1`，逐文件长度/SHA-256），安装走暂存目录 + 原子改名，bundled 包随 `cmake --install` 安装到 `share/p1-navigation/offline`；示例 `demo-basemap` 为合成数据。本机 Windows/Qt 6.11 预检 **20/20 通过、0 warning**，安装分发与 CLI 冒烟通过，真实 `test.osmx`（49,356,479 B）已用 CLI 打包/校验/安装冒烟；**统一 Ubuntu 24.04 / Qt 6.4.2 构建与 CTest 未执行**，大包未提交、未与 `OsmxParser` 做消费联调，G7/X07 下载/增量更新与页面接入未完成，模块保持进行中。Navit 对标受阻（`NAVIT-20261201-2-storage-adapter-01`）。详见 [存储适配说明](docs/storage-adapter.md)。

当前面名称增量（2026-11-11，1 号；影响 5 号渲染）：地图面图层显示名称，随 XYZ 金字塔分级出现。名称在建索引时取面内最远点，严格避让后写入瓦片，跨瓦片无缝。按 `DEC-20261111-1-area-labels-01` 对 A 瓦片内烘焙和 B 帧级叠加做了实测，组员 1 最终选 A，B 已清理。统一基线虚拟机根 CTest 19/19；湖北真实数据下热帧约 2–20 ms，索引因名称增加约 1.6 s。Navit 渲染对标受阻未测（`NAVIT-20261111-1-area-labels-01`），整体保持进行中。同日修正道路名：道路名并入同一套严格避让，相距 < 256 px 的同名标注只显示一个。同日修复拖动/缩放时的边缘空白：按 `DEC-20261111-1-edge-loading-01` 比较了 A 外扩帧+渐进+粗底图与 B 后台预取环，组员 1 选 A，B 已清理（见下方边缘加载记录）。同日新增地图菜单“地图清晰度 高/中/低”（瓦片密度 2×/1.5×/1×，默认低，见下方清晰度记录）。同日新增“路线模式：一般/行车”，行车模式按 Navit 0.5.7 car 配置排除人行道等非机动车道路（`DEC-20261111-1-route-mode-01`，影响 3/4 号）。同日起跨城远距离路线改用仿 Navit 的分级路网（`DEC-20261111-1-long-route-01`，本次忽略对比）。同日新增兴趣点搜索（右上角按钮、最近 20 个、点击看信息、右键“到这去”）与起终点吸附虚线；POI 名称索引按 `DEC-20261111-1-poi-index-01` 比较三种组合后选 B 内存单字倒排（影响 2 号）。同日补充：导入后对同名且相距 ≤ 100 m 的 POI 合并为一点（`DEC-20261111-1-poi-dedup-01`，湖北合并 3,023 个，旧缓存在搜索时套用同一规则），结果改为紫色定位针并显示名称前 5 个字。旧金字塔缓存升级为 `xyz-v4-labels2` / `raster-style5-labels`，会自动重建。详见下方 2026-11-11 面名称记录。

当前导入增量（2026-11-11，1 号授权跨模块修改，主责 2 号）：标准 OSM 导入改为 libosmium 要素导入，导入时直接提取 **POI、道路、面** 写入 schema 2 缓存（`pois` / `roads` / `areas`），面的外环/内洞由 `osmium::area::Assembler` 组装，取代标准 OSM 路径上的手写拼接；**POI 只入库、可按矩形/类别/名称查询，不在地图上显示**。`ImportedDataset` 删除原始节点/路/关系读取，新增 `pois()` / `findPois()`，`roads()` 与 `MapGeometry.h` 接口不变；OSMX 入口不变。旧 schema 1 缓存需重新导入。云端容器（Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0，非统一虚拟机）根 CTest 19/19 通过；**统一虚拟机复验、湖北真实 PBF 与桌面检查未做，Navit 对标受阻未测**，状态保持进行中。详见 [导入说明](docs/osm-import.md)、`DEC-20261111-1-osm-feature-import-01`、`NAVIT-20261111-1-osm-feature-import-01`、AI 日志 18。下文“标准OSM缓存”的面拼接描述以本段为准。

当前面要素增量：`MapGeometry.h` / `MapAreas.cpp` 提供标准OSM缓存与OSMX的闭合面、multipolygon外环/内洞流，供 `TilePyramid` 写入独立面RTree后绘制水域、绿地、土地利用、建筑；沿用既有异步执行、XYZ及LRU方案，派生缓存升级为 `xyz-v2-areas1` / `raster-style3`，不改路由图与源缓存。1号授权装配，2号维护数据契约、5号维护绘制。Windows Qt6.4.2预检已通过面拼接、内洞、道路覆盖、取消及主题像素测试；统一Ubuntu Release构建、根CTest 19/19（13.73 s）及启动检查通过，新版已安装并打开于 install-map-areas1；全省实际面数据视觉复核与同源Navit性能补测尚未完成，整体保持进行中。未支持海岸线开放链构面、嵌套relation成员和任意自交多边形修复；缺失/不闭合引用跳过，派生metadata保存 emitted/skipped 数量。用户要求本次不新增日志记录。

## 1. 组名、任务依据与当前事实

**组名：Linux 端导航应用开发组（Linux PAL 适配）；简称 P1 Linux 组。**

当前依据为用户提供的《P1 Linux组.pdf》（4 页，页眉显示导出时间 2026/10/17 11:29）。正文摘录见 [Linux 任务书](docs/linux-assignment-reference.md)。该 PDF 替代旧鸿蒙任务；[旧任务书摘录](docs/assignment-reference.md) 仅用于历史追溯，不再作为当前 P1 验收要求。本文的五人分工、目录和内部契约是团队实施规划，不代表其他组已确认接口。

目标：使用 C++、Qt Widgets / OpenGL ES 构建完整 Linux 导航应用，集成 A* 路径规划和 HMM 地图匹配，完成 Linux PAL（平台抽象层）的渲染、语音、存储、定位四项适配，形成“导入 → 计算 → 定位导航 → 地图/语音 → 离线使用”的闭环，并与 G6 联调。

PDF 总任务中的“适配四大平台”未列出平台清单；本组明确交付范围为 Linux 可运行应用和四项 PAL 适配，公共接口须支持跨平台复用。是否还要求产出其他平台实现需向教师核实，不把“四项适配”直接等同“四个平台”，也不擅自增加其他平台交付。

已完成：团队规划、五人分工、跨组接口登记、协作规则、UI 设计基准与方案抉择模板。1 号已建立第一次作业 Qt Widgets/CMake 应用框架源码：窗口、页面导航、明暗主题、公共组件演示、文件选择占位与模块页面注册；构建与桌面验收结果见下方进度和 [框架说明](docs/assignment-1-framework.md)。标准 OSM 原始数据解析/缓存已接入；算法、导航及完整四项 PAL 业务仍待集成。原 Ubuntu 虚拟机曾出现根文件系统 emergency_ro；用户已选择保留现状并从基础快照独立克隆验证，不能沿用旧环境成功记录证明本次程序可运行。

## 2. 编程环境与工程启动

| 项目 | 当前任务要求/统一约定 | 实测状态与待办 |
| --- | --- | --- |
| 目标系统 | Linux 桌面虚拟机：Ubuntu Desktop 24.04 LTS（noble），x86_64/amd64 | 1 号已验证 Ubuntu 24.04.4 amd64 / Wayland / 官方 ISO SHA256；4 号已在统一虚拟机复现（Ubuntu 24.04.4 LTS amd64，见 [member-4 记录](docs/environment/member-4-2026-10-28.md)）；2/3/5 号待复现 |
| 语言与界面 | C++17、Qt 6.4.2 / Qt Widgets；地图按 Qt Widget 或 OpenGL ES 适配 | 1 号 Qt 6.4.2 / C++17 / Qt Widgets 窗口通过；业务渲染后端待选择，OpenGL ES 未验证 |
| IDE/构建 | Qt Creator；GCC/G++ 13.3.0；CMake 3.28.3；完整 CMake 工程 | 1 号 GCC/G++ 13.3.0、CMake 3.28.3 与 Qt Creator 专用 Kit 已验证；独立检查工程构建通过；4 号 GCC/G++ 13.3.0、CMake 3.28.3、Ninja 1.11.1 已核对，构建与 ctest 通过 |
| 渲染 PAL | LinuxRenderer；瓦片、路线、标记及异步绘制 | 绘制接口、上下文/线程约束由 5 号落实；OpenGL 路线需验证上下文与驱动 |
| 语音 PAL | LinuxVoiceAdapter；本地 TTS 与本地 ASR、中文环境、FFI 回调 | 2026-11-23 已实现：Piper 2023.11.14-2（zh_CN-huayan-medium）+ Vosk 0.3.45（vosk-model-small-cn-0.22），C ABI `VoiceFfi.h`；依赖由 `tools/fetch-voice-deps.sh` 按 SHA256 准备，系统包只需 `libpulse-dev`。**2027-01-01** 识别由 Vosk 换成 sherpa-onnx 2.0.4（X-ASR 流式 + SenseVoice-Small 整句），安卓相同（`DEC-20261231-1-voice-asr-01`）。本机虚拟机无声卡/麦克风，真实音频设备未验证 |
| 存储 PAL | StorageAdapter；SQLite 与本地文件系统 | 2026-12-01 已实现 `p1_storage`（SQLite 用户数据 + 离线包安装/读取/校验，随 `cmake --install` 分发），本机 Qt 6.11 预检 20/20、0 warning；2026-12-10 新增版本比对/更新计划、文件级增量更新（断点续传、未变化文件复用）与 `AsyncStorageService` 异步层，X07 按方案 A 接入本地/离线仓库，`http(s)://` 明确拒绝；**新增源码本机与统一 Ubuntu 均未构建/CTest**；页面接入与 G7 协议本体待办 |
| 定位 PAL | LocationAdapter；GeoClue2 | 服务与权限/应用标识配置、回调与拒绝访问处理由 4 号验证 |
| 权限与分发 | 声明 LOCATION/MICROPHONE 权限；离线数据包随应用分发 | 1 号汇总分发配置，4 号负责定位、1 号负责麦克风；按目标发行版/打包方式确认具体声明与授权机制，不能把两个名称当作通用 Linux 配置键。2026-11-23：原生安装用应用内同意+运行时探测；Flatpak 模板声明 `--socket=pulseaudio` 与 GeoClue2（未构建验证）；桌面入口 `p1-navigation.desktop`；语音资源随 `cmake --install` 安装。地图离线包（2 号/G7）仍待办 |
| 版本控制 | Git / GitHub；UTF-8 文档 | origin 为 https://github.com/wshyjdez-prog/navigation.git |

完整基线、安装/核对命令、共享镜像/快照和五人验证状态见 [统一开发环境](docs/development-environment.md)。1 号本机安装与运行证据见 [实测记录](docs/environment/member-1-2026-10-26.md)，其他成员尚待复现。

1 号先交付最小 Qt Widgets 工程和 Linux 运行证据，记录精确环境版本、从全新克隆到配置/构建/运行的实测命令、运行依赖及离线资源位置，由另一位组员复现。其他成员可先依据公共契约设计样例/Mock；工程创建前不提供虚构的可用构建命令。虚拟机或其他辅助环境须如实标注，最终证据需满足 Linux 运行要求。

## 3. 五人分工与独立验收

保留原先的数据、算法、导航、地图归属以减少交接；原有分布式协同任务移除后，由 1 号承接语音 PAL，使第 2 次作业的渲染与算法集成能并行，第 3 次作业的语音、存储、定位也能分别推进。各人负责自己模块的代码、业务页面、样例、测试和技术文档，1 号只汇总集成与发布。

| 编号 | 主责与边界 | 独立开发方式 | 验收与交付 |
| --- | --- | --- | --- |
| 1 | Qt 应用框架、窗口/页面/主布局/主题、公共 UI 与 CMake 总入口；LinuxVoiceAdapter；用户功能页面；打包发布 | 使用 Mock 导航事件实现窗口与列表/卡片/对话框/表单/进度条；独立测试 speak()/listen() | Linux 可执行程序；中文本地 TTS/ASR；语音回调经 FFI 返回核心层、生命周期/停止/异常处理；麦克风权限；用户页面通过 2 的接口访问本地数据；安装运行说明和离线包随程序分发 |
| 2 | 文件选择/本地文件管理/解析、导入进度/统计/列表；StorageAdapter、SQLite、本地用户数据与离线包 | 固定路网/POI/轨迹样例与独立临时数据库；模块自己的导入/包管理页面 | 正常/错误/取消导入；存储读写与事务；收藏/历史/偏好本地持久化；离线包下载/存储/更新/恢复；提供随应用分发的数据包和清单 |
| 3 | C++ A*/HMM 集成、统一算法接口、数据转换、后台任务；算法调用页和性能监控 | 用固定图和轨迹验证算法，Mock 供其他成员开发；算法页通过 5 的接口显示结果 | 界面真实调用 C++ A*/HMM；路径/匹配结果正确；耗时/内存/线程状态可观察；算法不阻塞 UI；处理失败、取消、资源释放；维护模块级 CMake 目标 |
| 4 | 导航状态机、LocationAdapter/GeoClue2、定位权限、偏航检测/重算、模拟定位与暂停/加速/回放；G6 联调牵头 | 用事件与固定轨迹驱动状态机，使用 3 的 Mock；不依赖真实位置和地图也能验证转换 | idle/规划中/导航中/偏航/到达；位置回调、拒绝权限/服务不可用处理；模拟与真实源切换；偏航重算和到达；与 G6 联调测试报告（其他成员提供各自接口证据） |
| 5 | LinuxRenderer、Qt Widget/OpenGL ES 地图绘制、瓦片/路线/标记、交互、仪表盘及引导显示 | 独立渲染演示页消费固定 MapScene 和 NavigationSnapshot | drawTile→drawImage、drawRoute→drawLine、present→flush 流程；渲染不阻塞 UI；异步与上下文/线程管理；速度/剩余距离/转向提示；绘制技术文档与性能证据 |

交接边界：2 号只负责数据存取，1 号负责用户页面及语音；3 号计算结果，4 号控制导航/重算时机；5 号消费快照展示，1 号播报 4 号产生的引导并将语音控制事件回传核心层；4 号处理事件。1 号统一顶层 CMake/窗口注册，其他人维护模块目标，避免多人争改入口。

### 四项 PAL 的唯一主责

| PAL 模块 | 主责 | 消费方/配合方 |
| --- | --- | --- |
| LinuxRenderer | 5 | 3 算法结果、4 导航快照、2 瓦片数据、1 应用入口 |
| LinuxVoiceAdapter | 1 | 4 引导/控制事件，G6 核心回调边界；G10 或本地语音后端 |
| StorageAdapter | 2 | 1 用户页面、3 算法数据、5 地图数据 |
| LocationAdapter | 4 | 导航核心/G6，1 汇总分发和权限说明 |

## 4. 并行架构与契约草案

### UI 设计基准

地图加载过渡当前修复：`src/ui/map/MapFrame.h` 按地理范围平移/缩放上一张完整底图，供显示线程之外的过渡合成使用；`MapView.cpp` 已移除首次局部路网的单独绘制，`TilePyramid.cpp` 的部分瓦片帧保留已有底图，并用就绪瓦片逐块替换，避免初始武汉区域固定残留和已加载区域闪空。画布在交互事件内立即变换已显示帧，并完整不透明重绘；父级临时瓦片只补未覆盖部分，不压掉已有细节。路线、标记仍按当前视角重画。Windows Qt 6.4.2 过渡/边框/金字塔测试 6/6 与部件隔离测试 7/7 通过（含后台帧未返回前的缩放/拖动像素回归）；三项修复合并后，统一 Ubuntu 增量构建与根 CTest 19/19（13.73 秒）通过，已部署至 `/home/navigation/p1-pyramid-20261103-174714/install-map-flicker-fix/bin/p1-navigation`，启动检查通过，桌面快捷方式已更新。Navit 场景性能仍未测。本次不新增 AI/决策日志。

路网边框修正：`src/pal/linux/renderer/RoadPainter.h` 统一道路外描边、内部和文字的绘制顺序，用于金字塔瓦片，消除相交/分段道路内部露出的端帽边框。PNG 使用 `raster-style2` 自动隔离旧缓存，几何索引复用。Windows Qt 6.4.2 边框/金字塔回归 5/5、地图部件隔离回归 6/6 通过；本次合并修正在统一 Ubuntu 下完整回归 19/19（13.73 秒）通过，已安装到 `/home/navigation/p1-pyramid-20261103-174714/install-map-flicker-fix/bin/p1-navigation` 并通过启动检查，桌面快捷方式已更新。按用户要求不新增 AI/决策日志。

当前新增地图金字塔能力：`src/ui/map/TilePyramid.*` 提供 256 像素 Web Mercator XYZ 多级底图、后台可见瓦片与受限总览预生成、父级补位、128 MiB 内存 LRU 与每数据/样式命名空间 2 GiB PNG 磁盘缓存。`include/contracts/MapGeometry.h`、`src/data/import/MapGeometry.cpp` 由数据侧流式提供几何，派生只读 RTree 索引不影响原始缓存和路由图；OSMX 使用整个已加载文件，标准 OSM 使用整个已导入缓存。默认显示 0–18 级，道路类别与绘制点密度随层级变化。1 号集成，影响 2 号地图几何供数与 5 号渲染。用户明确仅本次忽略多方案对比，采用 C；本次不新增 AI/决策/性能日志条目。源码与 Windows Qt 6.4.2 编译预检、金字塔测试 4/4 和地图部件隔离测试 6/6 通过，Ubuntu 24.04 / GCC 13.3.0 / Qt 6.4.2 下增量构建与根 CTest 19/19（13.33 秒）通过，新版已安装于 `/home/navigation/p1-pyramid-20261103-174714/install/bin/p1-navigation`，启动检查通过、桌面快捷方式已更新。首次打开已有数据集时后台建立派生索引与瓦片；完整湖北数据首次构建耗时及新场景 Navit 性能仍未测，模块整体验收保持进行中。

所有 UI 设计、实现与评审统一使用根目录 [design.md](design.md) v3.0（2026-12-27；布局来自 2.0 版的演示视频，形状与主题见第 3、5 节）：启动即地图，底部导航栏切换页面，左侧按“浏览、目的地、路线方案、行驶”分阶段显示面板；底图主要道路为黄色系，其他道路为白色。详细表单与监控位于算法页。1 号维护外壳、主题与本次集成；涉及 5 号地图交互/标记和 2 号区域读取，沿用公共只读契约、既有缓存渲染和区域查询方式，不新增外部地图接口。

地图浏览当前源码：`src/ui/map/MapView.cpp`、`TilePyramid.*`；拖动/缩放后后台准备当前区域的瓦片，过滤过时请求，保持视角与端点；空区域有提示，OSMX 限文件覆盖范围。`NavigationWorkflow` 共享右键端点，端点超出当前规划区域时通过原数据契约重建区域路网；沿用既有范围/规模限制，不提供跨省全量路由或在线下载。浏览不取消算法任务，Qt 部件只在主线程操作。Windows/Qt 6.4.2 源码编译预检、合成 SQLite 区域测试 7/7 与地图部件隔离测试 6/6 通过；部件测试未调用路线算法或标准 OSM 解析器，不能替代统一 Ubuntu 桌面、完整路由回归及新场景 Navit 对标，模块保持“进行中”。按用户要求，本次不新增 AI、决策或性能报告记录。

工程结构（应用、公共 UI、测试与根 CMake 已创建；`src/algorithms/` 已有 3 号 P0 私有模型、校验和独立测试；`include/contracts/` 已有 4 号位置源契约与导航状态契约；`src/navigation/` 已有位置源回放、导航契约测试与模块 CMake；`tests/fixtures/location/` 已有固定轨迹与五类模拟样例及逐帧期望值；`docs/navigation-contracts.md` 记录契约字段表与转换表。位置源部分已随 1 号 PR #3 进入 main，导航状态契约部分由 4 号本次以增量形式提交、待评审合并；各自的 Linux 虚拟机验证见第 7 节，合并后的完整版本仍建议统一复验；其他模块目录仍为规划位置）：

```text
CMakeLists.txt               # 1：顶层工程与目标装配
src/app/                    # 1：Qt 窗口、导航、用户页与依赖注入
src/ui/common/              # 1：通用控件
include/contracts/          # 1 维护，各模块负责人共同设计
src/data/                   # 2：导入、仓储、离线包及页面
src/algorithms/             # 3：A*/HMM 集成、工作任务及调用/性能页
src/navigation/             # 4：状态机、偏航、模拟和回放
src/ui/map/                 # 5：地图交互、仪表盘、转向展示
src/pal/linux/voice/        # 1：LinuxVoiceAdapter
src/pal/linux/storage/      # 2：StorageAdapter
src/pal/linux/location/     # 4：LocationAdapter
src/pal/linux/renderer/     # 5：LinuxRenderer
tests/fixtures/             # 各模块确定性样例
resources/offline/          # 2 提供资源，1 负责分发配置
docs/                       # 各模块说明及 G6 联调报告
```

| 公共契约 | 提供者 → 使用者 | 最小约定 |
| --- | --- | --- |
| DataRepository / StorageAdapter | 2 → 1/3/5 | 数据集 ID/版本、导入进度、图/轨迹/瓦片读取；用户本地 CRUD；包清单/下载/更新；禁止其他模块直接操作其数据库内部表 |
| RoutePlanner / MapMatcher | 3 → 4/算法页 | 异步请求 ID、输入/结果、取消/失败；路径几何/路段/距离/时间、匹配点/道路/质量信息 |
| LocationAdapter / LocationSource | 4 → 导航核心 | GeoClue2 和模拟源可替换，位置/时间/速度/方向/精度，启停/错误/权限状态。已落地契约：`include/contracts/LocationTypes.h`、`LocationSource.h`（2026-10-28，4 号分支已记录 Linux 构建通过，本次集成版本待复验）；Mock 实现 `src/navigation/MockLocationSource.*`，真实源替换点 `src/pal/linux/location/` |
| NavigationController / NavigationSnapshot | 4 → 1/5 | 导航命令、状态、路线、位置、剩余距离/时间、引导指令及序号；经 G6 确认事件映射。已落地契约：`include/contracts/NavigationTypes.h`、`NavigationController.h`（2026-10-28，Linux 构建与 ctest 已通过；**状态机实现属第 3 次作业，本次只定契约与转换表**）。Paused 为 Navigating/OffRoute 的子标志而非独立状态；偏航策略已确认为"偏离 > 15 米且持续 ≥ 3 秒，重算最小间隔 10 秒、在途不重复请求"。说明见 `docs/navigation-contracts.md` |
| LinuxRenderer / MapScene | 5 → UI；2/3/4 提供输入 | drawTile→drawImage、drawRoute→drawLine、present→flush；图像/路线/标记、选点/视角事件、异步提交与渲染完成；后端映射及函数签名待实现验证 |
| LinuxVoiceAdapter | 1 ↔ 核心层/4 | speak() 本地中文 TTS、listen() 本地 ASR；语音回调通过 FFI 传回核心层；明确 ABI、回调线程、缓冲区归属、注销与销毁顺序 |

FFI 是 PDF 明确要求，不能因主体为 C++ 就静默省略；1、4 号与核心提供方确认实际语言/ABI 边界和回调协议。OpenGL 路线下必须明确上下文归属和线程切换；采用 Qt Widget 路线时记录其绘制/flush 映射与适用限制，不能伪造 OpenGL 验证。

通用草案：ID 表示与外部接口协商；经纬度带坐标系标记，固定样例默认 WGS84；距离米、时长秒、速度米/秒、角度度、时间戳 Unix 毫秒。带 requestId、数据版本、mock/real 来源；旧任务结果不得覆盖当前导航。统一接口、错误模型、资源归属后各人用相同契约和固定样例独立开发，公共签名变更标注所有受影响模块。

## 5. 跨组接口与待确认事项

目前没有已验证的外部交付。G1/G6/G7/G10 在新 PDF 明确出现；G4/G5、G2/G3、G8 的关系沿用旧课程分组背景，属于待确认的算法来源或条件依赖，不等同新 PDF 新增的硬性接入项。

| ID | 外部组 / 本组负责人 | 接口与验收要求 | 待选择/确认 |
| --- | --- | --- | --- |
| X01 | G1 / 2 | 导入格式、字段、坐标系、版本、样例、异常 | 接 G1 或按 PDF 自行实现简单解析；固定样例仅用于并行开发 |
| X02 | G2（条件依赖）/ 2，3 配合 | 有向路网、ID、单行道、权重/限制与序列化 | 2026-12-22 组员 1 选方案 B：保留本组 Boost 模型，参照 G2 规则范围自行实现转向限制（`DEC-20261222-1-turn-restriction-01`）；未直接依赖 G2 代码 |
| X03 | G3（条件依赖）/ 3，2 配合 | 候选路段查询、空间索引、生命周期 | 2026-12-22 组员 1 选方案 A：保留本组 Boost R*-tree 与 SQLite R-tree，不接入 G3 代码，见 [Comparison.md](Comparison.md) |
| X04 | G4（沿用的算法来源候选）/ 3 | A* C++ 源码/头文件、图输入、路径输出、线程安全与 CMake 集成 | 2026-12-22 组员 1 选方案 C：接入 G4 组 xingdao `dc9bfa2` 的 CH 与双向 A*（MIT），本组 A* 可选并作后备，地图菜单切换（`DEC-20261222-1-route-selector-01`） |
| X05 | G5（沿用的算法来源候选）/ 3 | HMM C++ 输入/参数、输出、依赖、线程安全 | 核实真实库及来源；最近邻/Mock 不替代 HMM 完成证据 |
| X06 | G6 / 4 牵头，全员配合 | 状态/事件、偏航重算、引导、PAL 接口、异常与线程/回调契约 | 第 4 次必须完成真实联调并输出报告；临时本地状态机/Mock 不能替代该报告。记录双方版本、环境、样例、预期/实际、缺陷/复测结论。第 3 次：G6 未提供接口，按**方案 B 本组实现**（`DEC-20261202-4-x06-01`，2026-12-02 补录） |
| X07 | G7 / 2，1 配合 | SQLite schema、离线包清单/版本/校验、下载/更新恢复、随应用分发 | 按 G7 方案实现 Linux 适配；待交付时先做本地样例，替代方案不能自动等价于指定要求。**2026-12-10**：G7 仍无具体协议，2 号按“方案 A”实现——`PackageSourceReader` 传输缝（`contracts/StorageAdapter.h`）+ `LocalMirrorPackageSource`（本地目录 / `file://` 离线仓库）+ 版本比对/增量更新/断点续传；`http(s)://` 明确返回 `InvalidArgument`，不隐式联网、不引入 Qt Network。G7 交付后新增一个 `PackageSourceReader` 实现并按对方协议补字段即可，调用方与契约不变；本记录不代表 G7 协议已验收 |
| X08 | G8（条件依赖）/ 5 | 如复用其数据/渲染协议，确认瓦片/路线/标记、坐标与 PAL 接口 | 新 PDF 要求本组 LinuxRenderer，可选 Qt Widget/OpenGL ES；是否复用 G8 待确认，不能以外部桌面程序代替本组适配 |
| X09 | G10 / 1 | 第 4 次语音完善方案；本地 TTS/ASR、中文、FFI 回调与生命周期 | PDF 允许 G10 方案或本地 TTS；PDF 未提供 G10 详情，需核实联系人/接口，不能断言该组不存在；仅 TTS 不满足第 3 次 listen()/ASR 要求。**2026-11-23**：G10 未提供接口，组员 1 要求“涉及到其他组的接口时就使用开源算法代替”，第 3 次以本组开源本地语音（Piper+Vosk，2027-01-01 起识别改用 sherpa-onnx）实现；G10 交付后是否接入另行确认 |

已确认：Linux 桌面虚拟机及 Ubuntu 24.04 LTS、Qt 6.4.2、GCC/G++ 13.3.0、CMake 3.28.3 的团队基线；1 号本机基础环境已验证，其他成员待复现。待确认清单：Qt Widget 或 OpenGL ES 渲染路线；语音后端和 FFI 边界；权限/打包方案；性能具体阈值；“四大平台”的平台清单。此轮是需求与分工更新，没有替各负责人选定技术方案。

| 日期 | 范围 | 状态/决定 |
| --- | --- | --- |
| 2026-10-18 | X01–X09、Linux 环境与 PAL | 依据新 PDF 更新职责和约束；具体外部接口、实现版本与选型均未确认 |
| 2026-10-26 | 开发环境 | 用户确认 Linux 桌面虚拟机；团队统一 Ubuntu Desktop 24.04 LTS amd64 / Qt 6.4.2 / GCC-G++ 13.3.0 / CMake 3.28.3；外部接口与 PAL 后端仍待确认 |
| 2026-12-22 | X01 / OSMX 格式 | 1 号对比 osm_workbench `668e992` 后选择方案 A：保留 libosmium + SQLite，`OsmxParser` 同时支持 OSMX v1、v2。该仓库是否为 G1 交付待确认，见 [Comparison.md](Comparison.md) |
| 2026-12-22 | X03 / 空间索引 | 1 号对比 G3 组 gis_navigation `26a49da` 后选择方案 A：保留现有索引，代码未改，见 [Comparison.md](Comparison.md) |
| 2026-12-22 | X08 / 渲染 | 对比 G8 组 gis-g8-homework `2c79ab3` 后选择方案 B：保留本组渲染，自行实现道路分级等，不接入 G8 代码，见 [Comparison.md](Comparison.md)（组员编号待确认） |
| 2026-12-22 | X04 / 路径规划 | 1 号对比 G4 组 xingdao `dc9bfa2` 后选择方案 C，试验 CH 与双向 A* 后采用 CH；同日改为三种并存、地图菜单切换，见 [Comparison.md](Comparison.md) |
| 2026-12-24 | X07 / 离线包下载 | 1 号选择方案 B（原文“按推荐开始”）：G7 仍无协议，先用本组协议实现 `PackageSourceReader`，G7 交付后再增加一个实现。取代 2026-12-10“不使用 http(s) 下载”的决定；能否算完成 G7 对接由 1 号向老师确认，目前不记为已完成。见 [服务端方案](docs/server-plan.md) 第 9 节 |
| 2026-11-23 | X09 / 语音 PAL | G10 无接口，组员 1 要求以开源实现代替；语音后端经 DEC-20261123-1-voice-backend-01 选定 Piper+Vosk |
| 2027-01-01 | X09 / 语音识别 | 沿用本组开源本地语音；识别引擎经 `DEC-20261231-1-voice-asr-01` 由 Vosk 换成 sherpa-onnx（X-ASR + SenseVoice），Linux 与安卓相同 |

关键算法方案的候选组合、2–3 种试验、实测指标、最终确认及清理记录仍使用 [decision_log.md](decision_log.md)；该文件当前只有模板。项目当前方案与模块进度需引用正式抉择 ID，不得把本次平台调整当成已测出的算法选型结果。

## 6. 四次作业与验收覆盖

| 作业/时间 | 1 号 | 2 号 | 3 号 | 4 号 | 5 号 | 集体验收与交付 |
| --- | --- | --- | --- | --- | --- | --- |
| 第 1 次 / 第 4 周后 | Linux/Qt/CMake、窗口/页面/布局/主题、公共组件、可执行程序 | 文件选择→本地管理→解析进度→统计→列表 | 图/轨迹契约、算法 Mock 和集成准备 | 状态/位置事件契约、模拟样例 | 地图演示控件/固定场景 | 可编译运行的 C++/Qt 源码与 Linux 程序、基础框架设计、数据导入演示 |
| 第 2 次 / 第 7 周后 | 集成算法页/渲染入口、准备语音适配边界 | 路网/轨迹/瓦片样例和供数 | 真实 A*/HMM 集成、起终点规划与轨迹匹配调用页、耗时/内存/线程监控 | 对接真实计算和导航事件 | LinuxRenderer：瓦片/路线/标记、三段绘制映射、上下文与异步 | 核心算法+LinuxRenderer 源码、更新后的 Linux 程序、渲染适配技术文档及算法/渲染演示；渲染和计算不阻塞 UI |
| 第 3 次 / 第 10 周后 | LinuxVoiceAdapter：本地中文 TTS/ASR、speak/listen、FFI 回调、生命周期和麦克风权限；资源分发装配 | StorageAdapter：SQLite/本地文件、离线资源随应用提供 | 支持连续匹配/重算、后台计算错误恢复 | LocationAdapter/GeoClue2、定位权限；状态机/偏航/到达；暂停/加速/回放；G6 预联调 | Qt/OpenGL 地图、速度/剩余距离/转向和引导展示 | 三个适配器源码、导航引擎源码、更新程序、Linux 设计文档、模拟导航演示；权限拒绝/语音回调/定位失败可验证 |
| 第 4 次 / 第 12 周后 | 最终集成/构建分发、语音完善、用户页面、启动性能、README/手册汇总 | G7 离线包下载/存储/更新，收藏/历史/偏好本地存储 | 算法资源/性能优化与联调支持 | 牵头完成 G6 联调与报告，导航全流程回归 | 渲染性能/内存与 UI 完善，Linux 截图/视频录制配合 | Linux 可执行程序、全部源码+CMakeLists.txt/完整 CMake 工程、用户手册/设计/API/README、G6 联调测试报告、Linux 运行截图、3–5 分钟 Linux 运行视频、完整 AI 日志 |

评分重点（来自 PDF）：第 1 次环境 20%、框架 25%、导入 25%、UI 20%、文档演示 10%；第 2 次渲染 30%、算法集成 20%、不阻塞 UI 20%、算法调用界面 20%、文档演示 10%；第 3 次状态机 20%、语音 15%、存储/定位 15%、UI 20%、偏航重算 15%、文档演示 15%；第 4 次功能 25%、四项 PAL 15%、离线与语音 15%、性能 10%、代码文档 15%、答辩核心函数 20%。

每个人验证自己的模块；全员补齐端到端、权限拒绝、服务不可用、计算失败、离线包缺失/更新失败、回调释放和非阻塞场景。第 4 次 G6 报告须有真实联调证据，尚未发生时状态写“待联调”。性能记录同一 Linux 环境的启动耗时、帧率、内存和计算耗时；新 PDF 未给具体数值阈值，应先确认并建基线，旧版“启动 <2 秒”不再作为当前硬性指标。

### Navit 持续性能对标

自 2026-10-31 起，团队将 **Navit** 作为性能对标项目，后续五位成员新增、完善或优化的功能模块均须比较等价任务并记录。按 [AGENTS.md 第 8 节](AGENTS.md#8-以-navit-为持续性能对标项目) 和 [对标规范、报告模板及索引](docs/navit-benchmark.md) 执行：1 号维护共同 Navit 版本/配置基线，各模块负责人在同一统一 Linux 虚拟机、同源数据与可比场景下实测，保存本组/Navit 数值、单位、差异、质量限制、原始数据及复现步骤。具体报告归档到 `docs/benchmarks/navit/`，模块完成记录引用报告 ID；算法抉择同时关联 `decision_log.md`。

多个模块已有实测和独立对标记录。3 号已在统一 Ubuntu 以 Navit v0.5.7 和同源伦敦路网完成路线与位置发布补证，登记 [NAVIT-20261204-3-routing-snap-01/02](docs/benchmarks/navit/NAVIT-20261204-3-routing-snap-02.md)。现有记录分别标记可比结果、受阻范围和无对应能力的项目。缺少条件时记录受阻/未测、责任人与补测步骤；无对应能力时核查并说明不适用及仍可比的子任务。可比项未测不能把模块整体验收标为已完成，功能实现与对标状态分别记录；已有历史验收不追写虚构指标，后续修改或阶段验收时补齐。一次忽略算法多方案试验不豁免本要求，比较落后也如实留存，不自动设定“必须快于 Navit”的门槛。

新 PDF 不再要求鸿蒙分布式协同、账号同步或 HAP；用户数据明确本地存储。答辩 PPT 可另行准备，但不能把旧任务的页数要求当作新 PDF 已明确的交付项。周次未给起始日期，不换算日历截止日。

## 提示词框架与任务启动

入口：[prompts/README.md](prompts/README.md)。通用开场读取项目事实，按 AGENTS.md 第 1.1 节和已确认编号采用专业角色，组员模板定义本人职责与工程检查重点，工作流程模板覆盖工程初始化、模块开发、算法组合对比、跨组/G6 联调、排错、验收和交接。每次填写目标、范围、验收与已确认事项；提示词中的例子和规划路径不代表已有实现。

## 7. 实现进度与变更记录

| 模块 | 主责 | 状态 | 证据/下一步 |
| --- | --- | --- | --- |
| Linux 任务规划与分工 | 团队公共 | 已完成（文档） | project.md、README、AGENTS.md、任务摘录及 decision_log.md 已更新 |
| 提示词框架 | 团队公共 | 已完成（文档） | prompts/ 的通用开场、五人职责与七类流程；业务状态不变 |
| Navit 性能对标基线与模块比较 | 全员，1 汇总 | 进行中（已有实测） | 各模块结果按 `docs/navit-benchmark.md` 索引。3 号伦敦同源路线和位置补证已登记 `NAVIT-20261204-3-routing-snap-01/02`，路线成本、端到端边界仍须分别解读。 |
| Linux 基础开发环境 | 1 | 进行中 | 历史基础验证通过；原机 emergency_ro 未修复，用户授权克隆的版本/应用自动验证及常规原生桌面补测通过；其他成员复现仍待完成 |
| UI 设计规范 | 1，2/5 协作 | 已完成（文档） | design.md v3.4，布局按演示视频，连续圆角、梯形光底栏、渐变按钮、七套主题，在线与离线地图分为两页；界面已实现并有截图。真实 GPU、200% 字号、真机操作待人工验收 |
| Qt 工程/框架/CMake | 1 | 进行中 | 真实源码与更新 Linux 包已产出；offscreen/Wayland 测试各 8/0，常规桌面与文件选择已补测；高 DPI/200% 字号和完整人工键盘验收仍待进行 |
| 第二次作业应用集成 | 1 汇总，2/3/4/5 协作 | 进行中 | 五人源码已共同装配，Ubuntu CTest 17/17、Wayland UI 13/13、OSMX 页面4/4；真实 A* 桥与 FMM 调用层进入根构建。算法调用页/监控和生产数据转换未贯通；见 docs/assignment-2-team-integration.md |
| 窗口/导航/主题/公共组件基线 | 1 | 已完成（基础子项） | 真实 Wayland 桌面启动、屏幕适配、主题/组件与文件选择回传通过；源码、双平台测试、实际桌面截图与安装入口见框架说明；不包含真实导入和完整缩放验收。**2026-12-22**：修复导航中关闭主窗口时的段错误，`user-system` 新增回归用例 |
| 数据导入/StorageAdapter/离线包 | 2（1 号整合） | 进行中 | 标准 OSM/PBF 与 OSMX 均进入根工程，Ubuntu 导入/缓存/重开测试通过；真实 OSMX 样例本次缺失跳过，完整存储及 G7/X07 离线包仍待办。**2026-11-11**：标准 OSM 改为 libosmium 提取 POI/道路/面（schema 2，POI 不上图），云端容器根 CTest 19/19；统一虚拟机复验、真实 PBF、Navit 对标（NAVIT-20261111-1-osm-feature-import-01）未完成，旧缓存需重新导入，见 docs/osm-import.md。**2026-12-01**：StorageAdapter 存储 PAL 已实现（SQLite 用户数据 + 本地文件系统离线包、随应用安装分发、用户偏好/收藏/历史），本机 Qt 6.11 预检 20/20、0 warning、安装与 CLI 冒烟通过；统一 Ubuntu 复验未执行，见 docs/storage-adapter.md；**2026-12-01**：安装暂存改为 libarchive 安全写入（1 号授权，`DEC-20261201-1-offline-package-01`），`storage-adapter` 19/1 跳过。**2026-12-10**：新增 G7 离线包下载/版本比对/文件级增量更新（断点续传、未变化文件本地复用）与 `AsyncStorageService` 异步层（不阻塞 UI），X07 按方案 A 接入本地/离线仓库；**本轮宿主终端不可用、无 Ubuntu 环境，新增源码未构建/未 CTest**，G7 协议本体与页面接入仍待办 |
| C++ A*/HMM/性能页 | 3（1/4 号整合） | 第三号算法侧候选已验收（整组联调待完成） | 连续 FMM、同一触发帧的匹配起点、有向入边重算及资源恢复已验收。Ubuntu 根 CTest 23/23、独立算法 5/5、连续导航 3/3；实采定位和真实湖北连续导航待验收；**2026-12-01**：偏航距离/沿线里程改为 Boost.Geometry R*-tree（1 号授权，`DEC-20261201-1-route-progress-01`），回归 6/6 含真实 FMM；**2026-12-03**：连续匹配改为方案 B（1 号授权，`DEC-20261203-1-map-matching-01`），新加坡错路率 7.17% → 2.64%，根 CTest 30/30、真实 FMM 35/35；**2026-12-05**，三号第四次作业选定 C，通过发布安装态批量、连续匹配和正常停退。见 [3 号交付实测](docs/verification/member3-fmm-release.md) |
| LocationAdapter/导航/G6 联调 | 4 | 进行中（G6 适配层已交付）| 位置源契约、固定轨迹读取与 Mock 回放已完成；main（`9cc04b1`）Linux 复验通过（ctest 7/7）。**第二次作业对接层已交付（2026-11-01）**：`AsyncPlannerBridge`（QThread+Worker 线程化对接，落实契约"计算不阻塞 UI"）、`StubRoutePlanner`（确定性桩，延迟/失败/取消可注入）、`RecordingController`（验证桩）、`p1-planner-demo` 与 7 例集成测试；虚拟机实测 configure/build 零警告、全量 ctest **9/9**（新增 navigation-integration、navigation-planner-demo）。接口选择见 DEC-20261101-4-planner-bridge-interface-01（契约先行，3 号真实 A*/HMM 实现既定 `RoutePlanner` 接口即插即换）、DEC-20261101-4-async-model-01（本次忽略）。Navit 对标受阻未测（NAVIT-20261101-4-planner-bridge-01）。**第三次作业已交付（2026-11-26）**：`NavigationStateMachine` 五态状态机照契约第⑤节转换表逐条实现（requestId 单调生成、陈旧结果丢弃、stop 静默、引导推进、剩余距离/时长推算），`OffRouteDetector` 落实第⑥节策略（>15 m 且 ≥3 s ≥3 帧判偏航；重算 10 s 最小间隔、在途单请求、按样本时间戳）；补定阈值见 `DEC-20261126-4-state-machine-01`（到达 25 m、定位丢失 30 s 中止、精度 >50 m 不参与判定、回归对称判定）；`GeoClue2LocationSource`（src/pal/linux/location，权限拒绝/服务不可用可验证，Qt6::DBus 缺失自动跳过）。虚拟机全新构建 0 错误、根 CTest 全绿 25/25（新增 navigation-state 30 例 / navigation-state-demo / navigation-geoclue2）；**2026-12-01 已对齐新 main 复验**：rebase 到 3d2b513（新提交 528dee3），全新构建 212 目标 0 错误、全量 CTest 26 项（导航相关 14/14 全过；voice-adapter 冷启动超时为 1 号模块既有 flake，复跑通过）；并完成 1 号 roadmodel 开源化的评审（通过，无阻塞，见 2026-12-01 记录）。**第三次作业补齐（2026-12-02，PR #19–#26）**：GeoClue2 三处解析缺陷修复（`47e5956`）；Flatpak/系统级授权配置样例（`92a7d21`）；`NavigationSession` 会话封装（Mock↔External/倍速/暂停/单步/重新开程）；设计文档导航状态机第 5 节、Navit 对标报告、`RouteTrackBuilder` 路线轨迹构造、会话对接说明；`GuidanceGenerator`+`GuidanceRoutePlanner` 转向引导生成（方案 B：Boost.Geometry haversine 原语 + 自写方位角分档，DEC-20261202-4-guidance-01）；第三方核对四项修复（`usePlanner` 替换语义/短段真并段/引导折线一次性注入/回放轨迹弧长与帧字段）与测试补强；开源路由算法性能基准 `p1_algorithms_route_bench` 入库（2026-11-23 完成但遗漏推送，本日补齐）。虚拟机验证：全新构建 0 错误、4 号零警告，全量 CTest 29 项（导航相关 14/14 全过；voice-adapter 冷启动抖动为 1 号模块既有 flake，复跑通过）。缺口：GeoClue2 真实取位需第 4 次真机联调，G6 正式联调报告属第 4 次；会话接入应用（`src/app`/`src/ui` 零引用，1/5 号）；偏离量来源（3 号 `MapMatchResult` 两字段，契约 6.1）。；**2026-12-01**：五态与偏航去抖改为 Boost.MSM、`GeoProjector` 改为 Boost.Geometry srs（1 号授权，`DEC-20261201-1-nav-fsm-01`、`DEC-20261201-1-geo-projector-01`），转换表与阈值不变，导航回归 Release 16/16、Debug 5/5；**2026-12-13 第四次作业：G6 导航引擎接入已交付**（提交 `0ca8054`，直接推 main）：新增 `G6NavigationClient`（`src/pal/g6/`，实现 `contracts::NavigationController`，Qt6::Network 调 G6 HTTP 的 sessions/snapshot/actions，快照轮询 + 字段映射 + 边沿事件，作为自研 NavigationStateMachine/OffRouteDetector/GuidanceGenerator 的**同契约替代实现**，接口替换就绪、应用装配待 1/5 号）、`G6ClientDemo` 联调演示、根 CMake 开关 `P1_BUILD_G6_CLIENT`（默认 ON）；配套 docs/G6-field-mapping.md（逐字段映射 + 实测枚举全集）、docs/G6-联调测试报告.md（双方版本/环境/样例/预期实际/缺陷复测）。验证：G6Service 9 项官方验收全过 + 融合三场景 `verify --verify-fusion` 全过；统一 Ubuntu VM 编译 0 错误 0 警告；跨网络带令牌端到端联调通过（状态/事件/引导/剩余距离映射正确）。G6 新版（2026-12-11）新增 G5 EKF 融合定位 `fusion/*` 接口，导航接口复验一致，适配层无需改动。缺口：真实定位（mode=live）/真实 GPS 待真机联调；会话接应用替换归 1/5 号装配；融合定位归属待确认（初步判断 3 号）；**2026-12-13~17 审查修复与补测**：第三方审查发现并修复——baseUrl 默认缺尾斜杠（已改带斜杠）、网络错误 errorString 兜底、stop 静默/会话代际核对、引导 index 按 maneuver.id 单调递增、failed 显式中止、immediate 重算 route_id 比较补发 RouteUpdated、超时+防堆积、字段对齐（engine_session/timestamp/精度不伪造）。demo 增加 `--diverge/--confirm`，偏航→确认重算→RouteUpdated 链路端到端实测通过（guidance index 0→1→2→3，两次偏航无 409）。新增模拟服务自动化测试 `p1-g6-mock-tests`（QTcpServer + G6 examples fixtures，4 例全过，无需真实 G6 服务），证据入库 docs/benchmarks/g6-integration/；提交 `d8ca7b9`、`59d5f4b`、`b173381`、`27029dd`、`c052769`、`f54d6a4`；**2026-12-18 二次审查修复 + 边界记录**：接入多候选（`alternativeRoutes()`/`alternativeRoutesChanged`/`switchRoute()`）、补新版复验证据（`--verify-new-g4 --verify-fusion`）；修复快照 404/401 静默卡死（改为报错中止）、连续网络错误 10 次判连接丢失、暂停丢偏航状态（paused+confirmed 保留 OffRoute）、routeCount 越界拒绝、pendingRequests 跨会话负数、补回 baseUrl 斜杠测试且测试名字与内容对齐（8 项全过）；收录 G6 上游文档脚本到 `docs/g6-upstream/`，新增 `docs/G6-替换边界与决策.md`（厘清应用主链路为 1 号 NavigationWorkflow、定位送不进 G6、路网不一致待组长决策）。 |
| LinuxRenderer/地图/仪表盘 | 5（1 号整合复验） | 进行中 | 异步 Qt 渲染与 MapPage 在统一 Ubuntu 测试和真实 Wayland 首帧/截图通过；真实道路、连续 FMM 匹配、车辆与偏航重算已接入。**2026-12-17 第四次作业**：按 Navit `graphics_methods`/显示列表/单帧提交结构，渲染改用索引排序与视口裁剪，补明暗导航卡、帧/缓存字节和等效 FPS 指标，新增 Linux 截图与录屏脚本；Windows Qt 6.12 代码冒烟通过 6 项渲染测试，`NAVIT-20261217-5-renderer-final-01` 因缺统一 Ubuntu 实跑保持受阻（未测）。历史瓦片分级、名称、清晰度与边缘加载能力继续保留 |
| LinuxVoiceAdapter/用户页面 | 1，2/4 配合 | 已完成（功能；真人麦克风/扬声器未测） | 2026-11-23：Piper+Vosk、C ABI/FFI、生命周期、麦克风探测/同意、语音页、导航桥接（DEC-20261123-1-voice-backend-01）；2026-12-02：地图页导航语音引导（`DEC-20261202-1-guidance-maneuver-01`）。**2026-12-18 第 4 次**：收藏历史页、离线数据页（1 号接入 2 号接口）、设置页持久偏好；语音“导航到 + 收藏名”、重新规划、缩放、开关播报，暂停/继续/停止/剩余距离经 `DriveNavigationController` 作用于地图页真实导航；地图页右下增加语音控制按钮（同日追加）；语音地点指令（最近的某类地点设为目的地、语音定位设起点、按名称设起终点、我在哪、收藏这里、模式/主题，同日追加，NAVIT-20261218-1-voice-places-01）；user-system 8 个用例、全量 CTest 37/37。**2027-01-01**：识别引擎换成 sherpa-onnx，公开真人录音字错误率 18.4% → 7.0%（`DEC-20261231-1-voice-asr-01`）；扩充指令规则，能听懂更多自然说法。待：真实麦克风/扬声器实测、Navit espeak-ng 命令行补测（NAVIT-20261123-1-voice-01）、Flatpak 构建 |
| Linux 发布与最终材料 | 全员，1 汇总 | 进行中 | **2026-12-18**：1.0.0 Release（`BUILD_TESTING=OFF`）构建、`cmake --install` 与安装态 `--smoke`/`--startup-report` 通过；README、[用户手册](docs/user-manual.md)、[API 文档](docs/api.md) 汇总并随安装分发；新页面 offscreen 截图见 docs/verification/assignment4-member1/。待：真实桌面全流程截图、3–5 分钟 Linux 视频（5 号录屏脚本配合）、各成员最终证据汇总 |

第一次作业 1 号当前结论（2026-10-26）：核心框架与公共组件开发、Linux 程序及设计/构建材料已完成，可交接其他成员；完整个人验收与团队交付尚未收尾。完整人工键盘、高 DPI/200% 字号属于 design.md 的补验项，其他成员构建复现属于团队环境约定；二者不应混同为任务书新增的独立硬性评分项。真实解析/保存由 2 号实现，1 号在其交付后装配总工程并配合完整导入演示。当前源码尚未提交/推送，不能把核心完成等同为已正式交付。验收依据与剩余事项见日志 `20261026-174106-member1-native-ui-07`（现合并于重要记录对话 4）及对应验收文档。

### 2026-10-18：由原平台任务改为 Linux PAL 适配

- 依据用户的新 PDF 更新正式组名、C++/Qt/CMake 环境、五人职责、四项 PAL 归属、接口表、四次作业与交付清单。
- 1 号接手语音，5 号集中负责渲染；4 号牵头 G6 联调报告。原始 AI 对话保持历史原文，旧任务摘录标记失效，新的正文另存以便查证。
- 验证：提取并视觉核对 PDF 全部 4 页，按任务逐项对应责任人，核查当前文档链接及旧平台术语的残留用途。本次仅修改规划，没有生成或测试业务代码。

### 2026-10-26：项目提示词框架

- 新增 prompts/README.md、start.md、members.md、workflows.md，形成“任务输入 → 上下文核对 → 按职责执行 → 选择与实测 → 验收/交接”的可复用提示词。
- README 和本文增加阅读入口；具体环境、分工、接口和进度仍以项目事实为准，避免模板维护第二套状态。
- 检查模板路径/链接、五人归属、七类流程及当前 Linux 约束；未创建工程或运行业务测试。本次仅文档框架完成。

### 2026-10-26：统一 Linux 桌面虚拟机与工具链

- 按用户选择规定 Linux 桌面虚拟机为共同开发/验收环境，统一 Ubuntu Desktop 24.04 LTS amd64、Qt 6.4.2、GCC/G++ 13.3.0、CMake 3.28.3（C++17）。
- 新增 docs/development-environment.md，记录官方包依据、安装与版本核对、基础镜像/包清单复现、Qt Kit、虚拟机设备验证与升级规则；同步协作规则、README 和提示词。
- 当前仅完成版本约定与文档检查，未安装虚拟机、运行安装命令或构建工程；各成员环境验证状态均未验证。

### 2026-10-26：I 盘基础开发环境完成

- 负责人：1；VirtualBox 7.2.22 / Ubuntu Desktop 24.04.4 amd64；Qt 6.4.2、GCC/G++ 13.3.0、CMake 3.28.3 与 C++17 实测通过。
- 独立检查工程 `~/environment-check/` 通过 CMake 构建、Qt Widgets 桌面运行及 Qt Creator Kit 构建；版本、包修订、截图与本机启动方式见 [环境实测记录](docs/environment/member-1-2026-10-26.md)。
- 为解决安装时多核软锁死，当前使用 1 vCPU / 8 GiB RAM / 100 GiB 动态磁盘，关闭 3D 加速；未关闭 Windows 安全功能。硬件加速、音频/定位/PAL、其他成员复现及导航业务仍未验收。
- 按用户要求本次不记录 ai_log.md；没有替模块负责人选择跨组接口或算法方案。

### 2026-10-26：补充 AI 专业角色设定

- 在 AGENTS.md 第 1.1 节规定按已确认组员编号采用专业角色，分别覆盖应用架构/语音/发布、地理空间数据/存储、Geo 算法/性能、定位/导航/联调、Qt 地图渲染/图形性能，并明确每个角色的工程检查重点。
- prompts/members.md 新增五段“你是一名……”角色提示词；通用开场和框架说明同步角色采用方式。公共规划与规则维护使用项目工程协作助手角色，角色不扩大任务授权或代替接口/算法选择。
- 本次为规则与提示词更新，业务模块状态不变；检查五人角色与既有分工、流程约束一致。按用户要求不修改 ai_log.md。

### 2026-10-26：第一次作业 UI 设计基准

- 负责人：1；能力与入口：[design.md](design.md) v1.0，覆盖主辅背景/文字配色、明暗主题、字体层级、间距留白、按钮/卡片/导航栏样式、地图工作台、数据导入及异常状态。
- 设计来源：用户指定的三份 Dribbble 作品；已读取网页文字与色板，主图未完整载入。文档明确字体、尺寸、阴影和布局为项目设计定义，不声称原稿像素级复刻。
- 协作边界：1 号公共 UI 与框架；2 号导入数据与页面；5 号地图与仪表盘。未修改业务契约，未确认 X01–X09 接入方案或 Qt Widget/OpenGL ES 后端，不触发关键算法试验。
- 修改：新增 design.md；AGENTS.md 增加后续 UI 必读规则；README 和本文补充入口；ai_log.md 追加本轮记录。
- 验证：文档引用、颜色对比度和窗口尺寸算术核对、Git 差异及空白检查；业务 Qt 工程尚未创建，未进行 Linux 界面运行/截图或性能测试。
- 下一步：按规范创建第一次作业 Qt Widgets 外壳与公共组件，再按已确认契约接入 2 号导入流程；地图实现由 5 号负责。业务模块状态保持未开始。
- 关联日志：`20261026-161245-member1-ui-design-04`；本次未提交或推送。

### 2026-10-26：第一次作业应用框架实现与自动验证

- 负责人：1；状态：进行中（源码及 Linux 自动验证通过，原生桌面人工验收待完成）。
- 已实现：根 CMake / C++17 / 精确 Qt 6.4.2；主窗口、QStackedWidget 页面导航、宽/窄侧栏、主题双入口与状态保持；统一卡片/标签/按钮、列表、表单、进度和对话框；系统文件选择入口、元信息与真实空态；模块 QWidget 注册/替换和所有权。入口 `src/app/main.cpp`、`src/app/MainWindow.*`、`src/ui/common/`。
- 边界与数据：导入占位页在 `src/app/ImportLanding.*`，只选择文件，不读取业务内容、不解析或保存；开始导入禁用。`registerPage()` 为 2/3/4/5 号预留整体页面装配接口，不擅自确认 DataRepository、X01–X09 或渲染后端。
- 真实验证：用户授权从 p1-dev-baseline 创建独立链接克隆；Ubuntu 24.04 / Qt 6.4.2 / GCC-G++ 13.3.0 / CMake 3.28.3 / Debug / 1 vCPU / 8 GiB；CMake 构建、Qt Test 7 通过 0 失败、offscreen 启动与 4 张截图、安装后启动及无缺失运行依赖通过。见 [框架说明](docs/assignment-1-framework.md)、[原始报告与截图](docs/verification/assignment1/README.md)。
- 环境异常：原虚拟机根目录 emergency_ro、系统命令 I/O 错误，未修复或回滚；克隆与原机共享基础快照链，不能删除共享基盘，不能未经脱敏分发。见 [环境记录](docs/environment/member-1-assignment1-2026-10-26.md)。
- 交付：来宾安装程序 `~/navigation-assignment1-20261026-1626/out/app/bin/p1-navigation`；宿主 `out/p1-navigation-linux-amd64.tar.gz`（不纳入 Git）；完整构建、测试、安装与交接步骤已写入说明。
- 下一步：用户登录已显示的验证克隆后继续原生桌面/文件对话框/键盘/高 DPI 验收；2 号另行确认真实导入契约并提供页面。算法、地图、定位、语音与离线包均不冒充完成。
- 本轮未新增关键算法，不触发方案试验；未提交/推送，保留原有未提交修改；关联日志 `20261026-162617-member1-framework-05`。

### 2026-10-26：用户登录后的原生桌面补测

- 负责人：1；用户原文“已登录”，中途会话锁定后按要求手动解锁，回复“已解锁”。基础窗口/导航/主题/公共组件子项已完成，框架总体仍为进行中。
- 实际会话：Ubuntu Wayland / navigation，根目录可写；原先统一版本与 VM 资源不变。computer-use 检查真实 VirtualBox 窗口，未操作认证界面或修改安全配置。
- 修正：`MainWindow` 初始尺寸按 `QScreen::availableGeometry()` 限制，较小屏幕下 `main.cpp` 请求 compositor 最大化；截图模式仍显式生成参考尺寸。演示对话框显式采用取消左/确认右，与 design.md 一致。
- 新增回归：`initialClientFitsAvailableScreen()`；最终 offscreen / Wayland Qt Test 均 8 通过 0 失败，重建/安装/安装后启动通过。实际鼠标操作核对浅/深主题、组件页/对话框、Qt 文件选择框、CMakeLists.txt 元信息回传及切换主题保留选择；未将选择文件当成解析成功。
- 证据：[原始日志与桌面截图](docs/verification/assignment1/README.md)，新增 native-*.png、wayland-ui-tests.log，更新 4 张 offscreen 图与程序包；最终校验值见验证记录。实际中文字体匹配为 Noto Sans CJK SC Regular；3D 关闭，Mesa/EGL 警告保留，不作硬件性能结论。
- 限制与下一步：完整人工 Tab 顺序与高 DPI/200% 字号待验收，GNOME portal 选择器未验证；2 号真实解析/保存仍未接入；原机 emergency_ro 仍未修复，其他成员待复现。没有新增跨组方案或关键算法选型。
- 更新 project.md、design.md、框架/环境/验证说明与 AI 日志；未提交或推送；日志 `20261026-174106-member1-native-ui-07`。

### 2026-10-26：统一重要 AI 使用记录格式

- AI 日志按“1. AI使用详情”的九字段格式整理，仅保留推动项目构建的重要成果；工具表逐条对应，并如实标注未知版本。原桌面补测并入框架实现记录，原重要记录 ID 保留，纯补录、登录与重复状态询问不再单列。
- AGENTS.md 第 4 节替换逐轮全文记录规则；具体方案确认仍由 decision_log.md 承载，详细验收依据仍在模块文档。当前业务进度不变，本次整理不新增 AI 日志条目。

### 2026-10-28：位置源契约与可回放模拟位置源

- 日期 / 模块 / 负责人 / 状态：2026-10-28 / LocationSource 契约与 Mock 回放 / 4 / 已完成（Ubuntu 24.04.4 + Qt 6.4.2 + GCC 13.3.0 构建零警告，ctest 3/3 通过）。
- 已实现能力与正式入口：
  - `include/contracts/LocationTypes.h`：CoordinateSystem(WGS84/GCJ02/BD09)、SourceKind(mock/real)、GeoCoordinate、PositionSample，头文件内有字段表（单位、是否可选）。
  - `include/contracts/LocationSource.h`：LocationStatus（Idle/Starting/Active/NoFix/PermissionDenied/Unavailable/Stopped）、LocationErrorCode（权限被拒/服务不可用/位置丢失/精度过低）、LocationError、抽象 `LocationSource`（start/stop/status/kind/sessionId + positionUpdated/statusChanged/errorOccurred）；头注释写明线程归属、所有权/生命周期、stop() 后无回调。
  - `src/navigation/FixedTrackLoader.*`：CSV/JSON 固定轨迹读取，校验坐标范围、时间严格递增、坐标系一致、列名单位；失败返回“来源:行号: 原因”，不抛异常、不跳过坏行。
  - `src/navigation/MockLocationSource.*`：固定步长定时回放；setStepIntervalMs、setSpeed(0.1–32)、pause/resume、seekTo(轨迹帧)、stepOnce 单步、精度阈值、simulateError 故障注入；回放确定性，结束时 replayFinished 后自动 Stopped。
  - `src/navigation/CMakeLists.txt`：目标 `p1_navigation`(STATIC)、演示 `p1-location-demo`、测试 `p1-navigation-tests`；ctest 名 `navigation-location`、`navigation-location-demo`。
  - 样例：`tests/fixtures/location/campus_loop.csv/.json`（合成 12 帧 WGS84 数据，非私人轨迹；内容等价）。
- 接口、数据约定与 PAL 边界：
  - 单位：米、米/秒、度（正北 0 顺时针）、Unix 毫秒 int64。
  - `seq`：会话内发出序号，严格递增，seek 回退也不减。`trackFrame`：仅 Mock 有，表示轨迹帧号，即 seekTo 的参数。
  - `sessionId`：每次 start() 递增，承担 requestId，消费方据此丢弃旧会话样本。`dataVersion` 取自轨迹文件。
  - Mock 时间戳取自轨迹文件，不是墙钟。
  - 含 Q_OBJECT 的契约头由 p1_navigation 负责 moc，使用方链接 p1_navigation。
  - GeoClue2 真实源为替换点（`src/pal/linux/location/`，第 3 次作业），本次目录留空。
- 跨组选择及确认依据：X06/X04/X05/X01/X07 均未接入，按用户要求只用本地 Mock；未触发关键算法选型。
- decision_log.md 记录 ID：不涉及。
- Linux 环境、验证步骤/结果/证据：
  - 环境：VirtualBox 7.2.22 上的 Ubuntu 24.04.4 LTS amd64，Qt 6.4.2、GCC/G++ 13.3.0、CMake 3.28.3、Ninja 1.11.1，2 核虚拟 CPU，`verify-environment.sh` 5 项 PASS。
  - 取码：从仓库分支 `codex/member-4/location-source` 以 `git clone -b ... file:///...` 取得 LF 换行工作副本（`CMakeLists.txt` 中 CR 数为 0），避免 Windows CRLF 混入。
  - 验证命令与结果：
    - `cmake -S . -B build -G Ninja` → 退出码 0。
    - `cmake --build build -j2` → 退出码 0，28/28 目标完成，`-Wall -Wextra -Wpedantic` 下 **0 条 warning**。
    - `ctest --test-dir build --output-on-failure` → 退出码 0，`ui-contracts` 0.47 s、`navigation-location` 0.41 s、`navigation-location-demo` 1.09 s，**3/3 通过，0 失败**。
    - `./build/src/navigation/p1-location-demo` → 退出码 0，24 行输出，末行 `[result] 全部通过`；覆盖 setSpeed(4.0)/25 ms 间隔、stop() 后 400 ms 内回调次数 = 0、stop() 后 stepOnce() 被拒绝且不发信号、seq 严格递增（含 seek 回退）、帧序列 0,1,2,[seek]1,2,3,4,5,6、最终状态 Stopped。
  - 证据：Windows 本机（Qt 6.11 + MSVC 2022）另做的语法冒烟（/W4 无警告、Qt Test 23 通过 0 失败）**不作为验收依据**；验收以上述 Linux 虚拟机结果为准。
- 顶层集成：已在本提交中于根 `CMakeLists.txt` 末尾（`include(CTest)` 的 `endif()` 之后）追加 `add_subdirectory(src/navigation)` 并附注释说明位置约束；该行缺失会导致 `src/navigation` 不参与构建、`navigation-location` 与 `navigation-location-demo` 两项 ctest 不注册。
- 未实现/未验证内容、下一步与涉及组员：
  - 下一步：对本次与 3 号集成后的版本重新进行 Linux 构建与测试；导航状态机（idle/规划中/导航中/偏航/到达）消费 LocationSource；为 5 号提供回放驱动的 NavigationSnapshot。
  - 未实现：GeoClue2、定位权限声明、偏航重算、X06 联调。Mock 不能作为真实定位或 PAL 适配验收证据。
- 关联日志 / 已有提交：`20261028-member4-location-source-01`（ai_log 对话 7，原对话 5）；`412d29d`（位置源契约与 Mock 回放）、`727647f`（根 CMakeLists 引入 `src/navigation`）、`9919b7f`（环境验证记录）已推送至 `pengl337/navigation`，并形成 PR #1（已关闭、未合并）。原先向 origin 推送返回 403 的情况保留为历史；本次由 1 号在主仓库准备保留原提交的集成分支。


### 2026-10-28：第三位组员 P0 私有模型与独立测试入口

- 负责人：3；状态：进行中（原版 P0 审核及用户确认的 Linux 验收通过，收尾补测待 Ubuntu 复验）。用户授权仅实施 P0；分支 `feature/member3-algorithms`，起始提交 `199aa5f`，初轮起始工作区干净；本轮保留初轮未提交的 6 个新增文件及两份记录修改。
- 能力与入口：新增 `src/algorithms/` 下的独立 CMake、`model/Types.h`、`model/Validation.h/.cpp`、`tests/ModelTests.cpp`、README 共 6 文件。目标 `p1_algorithms_model`、`p1_algorithms_model_tests`，CTest `member3-models`；标准库 C++17，不依赖 Qt。
- 内部约定：节点/边 ID 与数组索引分别为强类型；显式数据集/版本/来源与米制坐标框架；有向几何按 from→to。基础校验返回类别、对象和位置，保留合法重复点和相同时间，拒绝逆序、非法数值、零长度边及全退化几何；端点误差容限 `1e-6 m`。发布时深拷贝输入、校验私有副本后转移到只读快照，隔离外部可写别名。
- 初轮 Windows 检查：CMake 4.3.0 / Clang 8.0.1 + MinGW 7.3.0 标准库头文件，两个源文件 C++17 警告及语法检查通过，Debug `-O0 -g`、Release `-O2 -DNDEBUG` 目标文件编译四次均通过。独立 CMake 配置尝试受旧 Make 中文路径编码和 MinGW 工具 DLL 重定位错误阻塞；Windows 链接、测试可执行程序和 CTest 未运行。
- 后续验收：独立审核未发现已确认的阻塞性缺陷；用户确认 Linux 独立构建、模型 CTest、原 Qt 工程回归通过。依据为用户本轮确认及《第三位组员P0独立代码审核报告-2026-10-28.md》第 2.3、7 节；未附原始日志，不补造实际命令、通过数量、构建路径、环境版本、Debug/Release 覆盖或源码指纹对应关系，本轮未重新运行 Linux 验收。
- 最小收尾：仅补 T1 二维容差/终点边界、T2 元数据逐字段空白/opaque 版本原文、T3 剩余坐标轴非有限值、T4 双端点悬空测试。模型及 CMake SHA256 与审核快照一致；修改后的测试在 Windows Clang 下 Debug/Release 目标文件编译均通过，无诊断，未运行链接或用例。详细规则、覆盖和建议复验命令见 [模块说明](src/algorithms/README.md)。
- 下一步：用户在 Ubuntu 共享源码上重跑本轮补测，建议 Debug/Release 独立构建和 CTest，并使用原 Qt 构建目录复验。既往通过记录不表示新增用例已通过；P1 图/几何/样例仍需另行授权。精确长度、邻接、投影、A*、HMM、Qt 服务、页面与性能监控均未实施。
- 接口/方案：模块私有表示不作为公共 contracts；X02–X05 及与 1/2/4/5 号的正式接入约定仍待确认，A＋B 等试验范围未选择。本次不触发关键算法试验，未改 `decision_log.md` 或其他成员模块。
- 关联日志：初轮对话 5，`20261028-member3-p0-models-05`；收尾对话 6，`20261028-member3-p0-closeout-06`。实施记录中的未提交/推送/合并为当时状态；最终提交 `fdd486e` 已于 2026-10-28 18:36（Asia/Shanghai）通过 PR #2 合入 main。

### 2026-10-28：导航状态事件契约、模拟样例与契约测试

- 日期 / 模块 / 负责人 / 状态：2026-10-28 / 导航状态与事件契约（NavigationController / NavigationSnapshot）、五类模拟样例、契约测试 / 4 / **契约已完成**（Ubuntu 24.04.4 + Qt 6.4.2 + GCC 13.3.0 构建零警告，ctest 5/5 通过）；**状态机实现、偏航判定算法、重算去重实现未完成**（属第 3 次作业）。
- 已实现能力与正式入口：
  - `include/contracts/NavigationTypes.h`：NavigationStatus 五态（Idle/Planning/Navigating/OffRoute/Arrived）、NavigationEventKind 16 种 + NavigationEvent、NavigationErrorCode 四类、GuidanceKind 16 种 + GuidanceInstruction、RoutePlanRef、RoutePlanRequest/Result、RerouteRequest、MapMatchRequest/Result、NavigationError、**NavigationSnapshot（13 字段，5 号渲染唯一消费入口）**，各结构带字段表（单位/可选性）、`toString()` 与元类型注册 `registerNavigationMetaTypes()`。
  - `include/contracts/NavigationController.h`：抽象接口（snapshot/status/paused/navigationId/currentRequestId + 10 个命令 start/pause/resume/stop/locationUpdated/requestReroute/routeResultReady/routeFailed/arrived/offRoute + 8 个信号）；3 号 `RoutePlanner` / `MapMatcher` 的调用形状；文件头含线程归属、所有权/生命周期、stop() 后无回调、陈旧 requestId 丢弃四条硬性规则，以及完整状态转换表与已确认的偏航/重算策略。
  - `tests/fixtures/location/`：`normal_straight.csv`(10 帧)、`off_route_recover.csv`(14 帧)、`arrive_destination.csv`(20 帧)、`degraded_signal.csv`(10 帧)、`jump_backward.csv`(10 帧)、`navigation_case.json`(本地 stub 参考路线)、`expected/*.md`(五份逐帧期望值与手算方法)、`README.md`(构造常量、格式约束、三步手算复核法、容差说明)。
  - `src/navigation/tests/NavigationContractTests.cpp`（19 例，ctest 名 `navigation-contracts`）与 `src/navigation/tests/LocationFixtureTests.cpp`（9 例，ctest 名 `navigation-location-fixtures`）。
  - 文档：`docs/navigation-contracts.md`（字段表、转换表、错误码、Mock 替换点、使用示例、验证状态）。
- 接口、数据约定、外部版本和 PAL 边界：
  - 沿用统一约定：距离米、时长秒、速度米/秒、角度度（正北 0 顺时针）、时间戳 Unix 毫秒 int64；经纬度带坐标系标记；全部带 requestId/navigationId/dataVersion/source。
  - **Paused 是 Navigating/OffRoute 的子标志，不是独立状态**（`snapshot.paused` 与 `statusChanged(status, paused)` 第二参数），理由见 `docs/navigation-contracts.md` 第 2 节。
  - `navigationId` 每次 start() 递增；`requestId` 每次 start()/requestReroute() 递增；只有 `requestId == currentRequestId()` 的结果被采纳，其余丢弃并发 Rejected 事件 —— 落实"旧异步结果不得覆盖当前导航"。
  - 偏航/重算策略（已确认）：横向偏离 > 15 米且持续 ≥ 3 秒才判定偏航；重算最小间隔 10 秒；在途 requestId 未回流前不发起新请求；间隔按**定位样本时间戳**计算以保证回放确定性。
  - 路网几何格式属 2/3 号，本契约只透传 `RoutePlanRef::geometryRef` 不透明字符串。**偏离量由 3 号 MapMatcher 提供，本契约只定阈值与持续时间。**
  - `LocationSource`（Mock 与真实 GeoClue2 同接口）的 `positionUpdated` 直接接 `NavigationController::locationUpdated()`；切换真实源时导航侧零改动。GeoClue2 替换点仍为 `src/pal/linux/location/`（第 3 次）。
- 跨组选择及确认依据：本次不新增跨组接入。X06（G6）未确认，**本次未接入、未联调**；X04/X05（3 号 A*/HMM）只定义调用形状并配本地 stub，未替 3 号选算法；X01/X07 属 2 号，未涉及。关键算法策略由组员 4 于 2026-10-28 从三个候选中选定候选 2（原文"选择2。进行下一步"）。
- decision_log.md 记录 ID：`DEC-20261028-4-offroute-reroute-01`（偏航判定与重算去重策略；状态"已确认"，因当前无真实路网与噪声样本、未做 2–3 种试验对比，按 AGENTS.md 7.3 未标"已完成"）。
- Linux 环境、验证步骤/结果/证据：
  - 环境：VirtualBox 7.2.22 上的 Ubuntu 24.04.4 LTS amd64，Qt 6.4.2、GCC/G++ 13.3.0、CMake 3.28.3、Ninja 1.11.1，2 核虚拟 CPU。
  - 独立编译单元检查（两份契约头，`-std=c++17 -Wall -Wextra -Wpedantic -fPIC`）：退出码 0，**warning 0**。
  - `cmake -S . -B build -G Ninja` → 退出码 0；`cmake --build build -j2` → 退出码 0，**warning 计数 0**；`ctest --test-dir build --output-on-failure` → 退出码 0，**5/5 通过**：ui-contracts、navigation-location、navigation-location-demo、**navigation-contracts（19/19）**、**navigation-location-fixtures（9/9）**。
  - AUTOMOC 证据：`build/src/navigation/p1_navigation_autogen/.../moc_NavigationController.cpp` 已生成并编入 `libp1_navigation.a`（含 Q_OBJECT 的契约头已在 `src/navigation/CMakeLists.txt` 显式列出）。
  - 样例实测（一次性检查程序，写在 `/tmp`，不入库）：normal_straight 末帧进度 90.1692 m / 剩余 100.1880 m；off_route_recover 峰值偏离 20.0376 m 且连续 3 帧超 15 m；arrive_destination 末帧进度 190.3572 m / 剩余 0.0000 m；degraded_signal 最大帧间空档 30 s、3 帧零位移、3 帧 35 m 精度；jump_backward 最小帧间位移 −20.0376 m；`navigation_case.json` 被误当轨迹加载时明确报错（不静默解析）。
  - 回放实测：degraded_signal 触发 3 次 `AccuracyTooLow`，末态 Stopped；jump_backward seq 单调、末态 Stopped。
  - 证据位置：`docs/navigation-contracts.md` 第 12 节；测试源码 `src/navigation/tests/`；样例与期望值 `tests/fixtures/location/`。
- 未实现/未验证内容、下一步与涉及组员：
  - 未实现：状态机实现、偏航判定与重算去重代码、真实 GeoClue2 源、定位权限、G6 联调（X06）。到达半径、长时间无定位阈值、精度过低阈值仍未确定（属第 3 次）。
  - 未验证：跨线程排队连接的运行期实测（当前无后台线程场景）；`registerNavigationMetaTypes()` 运行期未调用；真实 3 号规划/匹配未接入；阈值 15 m/3 s/10 s 未经真实噪声数据标定。
  - 涉及组员与下一步：第 2 次作业由 **3 号**用真实 RoutePlanner/MapMatcher 替换本地 stub（控制器侧无需改动），**5 号**消费 `NavigationSnapshot` 做地图与引导展示，均可并行；第 3 次作业由 **4 号**照转换表实现状态机并接真实定位。
  - 关联提交：导航契约部分经 **PR #4** 于 2026-10-28 19:29（UTC+8）**合入 `main`**（提交"4号：导航状态事件契约增量（基于最新main，导航契约记录占对话8）"，合并节点 `c0886c8`；具体哈希见 `main` 提交历史，文档内不固化自身提交哈希）；位置源部分见 `main` 上的 `412d29d` / `727647f` / `9919b7f`。
- 关联日志 / 已有提交：`20261028-member4-navigation-contracts-01`（ai_log **对话 8**；原拟编号 6，因 3 号占用对话 5 / 对话 6；1 号集成时曾以其合并记录占对话 8，该记录已在 main 上删除、编号 8 空出，故本记录占用对话 8）。位置源三提交（`412d29d` / `727647f` / `9919b7f`）已由 1 号于2026-10-28 通过 PR #3 合入 `main`，本分支不再重复提交；导航契约部分本次以增量形式提交到上游 `codex/member-4/location-source` 并开 PR 请 1 号评审合并（Windows 侧 `github.com` https 不通，走 SSH）。
- 与 3 号模块的关系（2026-10-28 核对 `feature/member3-algorithms` 的 `fdd486e` 后记录）：3 号 P0 为模块私有米制模型（`p1::algorithms::model`，`LocalCartesian/ProjectedCartesian`，单位米，明确"不作为公共 contracts"、未接入根 CMake），与 4 号契约无代码冲突；双方坐标单位不同（4 号度 / 3 号米），分工见 `docs/navigation-contracts.md` 第 6.1 节：**4 号不转换，由 3 号适配层负责**。

### 2026-10-31：确立 Navit 持续性能对标规则

- 范围与负责人：团队公共规则维护；发起组员编号待确认。影响 1–5 号后续全部功能模块，1 号维护共同基线，各模块负责人提供比较证据。
- 产出：AGENTS.md 第 8 节规定对应能力核查、固定版本/配置、同一 Linux 虚拟机与同源数据、正确性/质量先验、性能差异与原始证据、受阻/不适用记录和验收衔接；新增 `docs/navit-benchmark.md` 的指标建议、报告模板及索引，同步提示词流程与方案抉择模板。
- 当前事实与限制：本次是文档工作，未安装/构建/运行 Navit，未执行性能比较，没有新增业务实现或改变跨组接口、算法方案。实测工作仍未开始，历史完成记录不改写为已有 Navit 证据。
- 验证：核查相关规则、模板及项目引用的一致性，执行文档链接与 Git 差异/空白检查；不以文档检查代替 Linux 性能实测。
- 下一步：1 号建立并记录共同 Navit 运行基线，各负责人为后续功能登记等价任务、指标、测试数据与报告；缺少条件按规则保留补测事项。
- 关联日志：ai_log 对话 9（`20261031-navit-benchmark-rules-01`）；无本次算法选型，Navit 对标确认原文见 `docs/navit-benchmark.md` 第 1 节。

### 2026-11-01：1 号第二次作业首轮应用集成准备

- 负责人：1；状态：进行中。代码基线 `ca12fe6` / `main`，任务开始已有的规则、日志与项目文档修改全部保留；本轮未提交或推送。
- 已实现：根 CMake 装配 3 号现有基础模型目标/测试；移除主窗口对 MapDemoWidget 的默认注册，使尚未接入的地图入口保持禁用；强化 `MainWindow::registerPage()` 的 GUI 线程、单页单路由、祖先/子控件拒绝、替换销毁与同页元信息更新规则；补齐三个生命周期/集成测试，沿用原视觉令牌并修正紧凑侧栏标签和状态栏换行。入口为 CMakeLists.txt、src/app/MainWindow.h/.cpp、src/app/main.cpp、tests/UiTests.cpp。
- 接口与影响：继续使用已有 QWidget 页面注册 API；3/5 号提供独立目标与工厂，由 1 号在应用装配，窗口不访问其内部数据；2 号导入页面仍待真实契约与装配，未直接启用仓库中未进入根目标的 ImportPage/OsmxParser。语音只整理第三次作业的后端、FFI、生命周期和权限交接清单，未选择 X09/G10 或 X06/G6 协议，未新增公共语音 ABI。
- 跨组/算法选择：未新增外部接入，也未新增或替换关键算法，不触发本轮候选试验或新的 decision_log 记录；X04/X05 算法来源、5 号渲染后端与 X06/X09 决定由对应负责人确认。
- 实测：用户确认虚拟机已启动；SSH 核对 P1-Ubuntu-24.04 当前根目录为 rw,relatime，团队 Ubuntu 24.04.4 / Qt 6.4.2 / GCC-G++ 13.3.0 / CMake 3.28.3 / Ninja 1.11.1，Debug / 1 vCPU / 8192 MiB / -j1。基线 UI 复现 6 通过、2 失败；最终根 CTest 6/6、offscreen 与真实 Wayland UI 各 11 通过/0 失败（含初始化/收尾），源码编译 warning 0；BUILD_TESTING=OFF 完整构建通过、注册 0 项测试；安装后 offscreen/Wayland 启动与 ldd 无缺失通过。最终源码 57 文件 SHA256 与来宾逐项核对一致。
- 证据与产物：[集成/交接说明](docs/assignment-2-integration.md)、[原始日志、脚本与 Wayland 窗口抓图](docs/verification/assignment2/README.md)；宿主忽略目录 `out/p1-navigation-assignment2-linux-amd64.tar.gz`，来宾安装入口 `/home/navigation/p1-assignment2-20261101-member1-01/install/bin/p1-navigation`。包只含已验证外壳，不含尚未接入的业务/离线包，依赖目标 Ubuntu 的 Qt 运行库。
- 限制：Mesa/EGL 运行提示仍在，3D 关闭，不声明硬件加速或 OpenGL ES 验收；此次可读写不代表历史文件系统故障根因已修复。真实 A*/HMM、LinuxRenderer、业务非阻塞/取消/过期结果、性能监控及完整团队演示尚未接入。1 号首轮接入准备通过正确性检查，第二次作业整体验收保持进行中。
- Navit：`NAVIT-20261101-1-integration-shell-01`，受阻（未测）；当前 VM 未安装 Navit，版本/配置及同源业务场景未建立，无耗时/内存/吞吐量差值。报告保存缺口及补测步骤，未把 CTest 时长当成性能数据。
- 下一步：3 号提供真实服务、算法页/监控与模块 CMake；5 号提供真实 LinuxRenderer、地图页/工厂、线程/上下文与绘制证据；2 号提供数据。1 号据公共契约完成装配并建立 Navit 共同基线，各负责人补测等价任务。关联日志：对话 10（`20261101-member1-assignment2-integration-01`）。

### 2026-11-01：4 号第二次作业规划对接层

- 负责人：4；状态：进行中（对接层子项完成，状态机属第 3 次）。代码基线 `main`/`cb056d0`，分支 `codex/member-4/assignment2-integration`。
- 已实现：`src/navigation/AsyncPlannerBridge.{h,cpp}`——规划请求线程化对接桥：控制器线程（GUI）发出 `routePlanRequested`/`routePlanCancelled`，经队列连接投递至内部 QThread 上的 `RoutePlanner`，结果 `routeReady`/`routeFailed` 经 `Qt::QueuedConnection` 回流控制器线程（落实契约文件头 ①线程规则）；析构先退线程再回收，析构后零回调。`StubRoutePlanner.{h,cpp}`——确定性规划桩：延迟/失败/取消语义（`setHonorCancel(false)` 模拟取消不及时）可注入，haversine 距离确定性可复算；`RecordingController.h`——对接验证桩（非第 3 次状态机）；`p1-planner-demo` 演示程序；`tests/PlannerBridgeTests.cpp` 7 例集成测试。
- 接口与影响：未新增契约头——对接缝即第一次契约的 `contracts::RoutePlanner` 抽象接口，3 号真实 A*/HMM 实现该接口后桥/控制器/测试零改动替换（DEC-20261101-4-planner-bridge-interface-01，方案 B 契约先行）。异步模型 QThread+Worker（DEC-20261101-4-async-model-01，本次忽略）。CMake 变更仅 `src/navigation/`：库源 + `p1-planner-demo` + `p1-navigation-integration-tests`（ctest `navigation-integration`、`navigation-planner-demo`），顶层 CMake 未动。
- 实测：统一虚拟机 p1-linux-member4（Ubuntu 24.04.4、Qt 6.4.2、G++ 13.3.0、CMake 3.28.3、Ninja、Debug、-j2）：configure 0 / build 0 / **警告 0**；全量 ctest **9/9**（新增 navigation-integration 7 例全过、navigation-planner-demo 通过）。演示输出：300ms 模拟计算期间主线程心跳 4 次（UI 循环不阻塞）、`stub-route-1` 100.08 m、stop() 后事件数不变。
- 证据与产物：`docs/benchmarks/navit/NAVIT-20261101-4-planner-bridge-01.md`（对标受阻未测及补测步骤）；ai_log 对话 13（`20261101-member4-planner-bridge-01`）。
- 限制：RecordingController 为验证桩，完整状态机属第 3 次；偏航触发/重算去重的端到端场景未建；Navit 对标受阻（VM 未安装 Navit、stub 非真实算法），真实算法接入后补测规划 P50/P95 与取消响应。
- 下一步：3 号确认 X04/X05 并交付 `RoutePlanner` 实现后联调替换；第 3 次作业按契约第 ⑤ 节实现状态机（ReferenceController 脚手架为底稿）。

### 后续完成记录模板

```text
日期 / 模块 / 负责人 / 状态：
已实现能力与正式入口：
接口、数据约定、外部版本和 PAL 边界：
跨组选择及确认依据：
decision_log.md 记录 ID（如涉及）：
Linux 环境、验证步骤/结果/证据：
Navit 对标报告 ID、双方基线、主要差异、限制/未测或不适用依据：
未实现/未验证内容、下一步与涉及组员：
关联日志 / 已有提交：
```

### 2026-11-01：标准 OSM 导入替换（进行中）

负责人：1 号授权装配，影响 2 号导入与 3/5 号数据消费。X01 选 B，本次忽略方案对比并明确采用 libosmium 2.20.0＋SQLite；见 DEC-20261101-1-import-backend-01。真实导入页面替换占位注册，支持 .osm/.pbf/.osm.pbf/.osm.gz/.osm.bz2；后台解析、取消、事务临时缓存、重启目录读取及公共只读 API 已编码。入口 src/data/import/、src/app/ImportPage.*、include/contracts/ImportedDataset.h；约定及复现见 docs/osm-import.md。

恢复前阶段记录：统一 Ubuntu 完整构建成功，运行测试待恢复 VM 后执行（当前黑屏、SSH 无响应）；湖北 PBF、UI 实际显示与 Navit 对标均未验证，不能标已完成。原始 OSM 缓存不生成可路由图，不宣称完整 StorageAdapter、G7 离线包或算法/渲染已集成。旧实现源码暂留，待验证后清理。下一步由 1/2 号恢复环境后执行 CTest、真实数据导入、安装与对标；报告 NAVIT-20261101-1-osm-import-01，AI 日志 11。未提交/推送。

本轮恢复后结果：标准 OSM 导入子项已完成。Debug/Release CTest 各7/7，导入专项17/17、真实Wayland UI12/12；湖北节点9077243、道路593776、关系5262，缓存完整性ok，3类缺失关系引用警告保留。旧 OsmxParser/ImportLanding 四文件已清理，正式路径不再引用；61文件源码指纹一致。新版安装于 /home/navigation/p1-import-libosmium-20261101/install，现有P1快捷方式已更新并启动，重启恢复列表。Navit报告已完成本轮各自预处理测量，P1中位41.28秒/P95 215.78秒，Navit47.35/49.63秒；因snap-store负载干扰和输出语义不同不计算优劣。历史受阻已解除，完整StorageAdapter/G7离线包、路由图/地图消费仍未实现，模块整体保持进行中。证据见同名报告目录，日志11合并本任务结果，未提交/推送。

### 2026-11-01：LinuxRenderer 无头场景与 A/B 模式

日期 / 模块 / 负责人 / 状态：2026-11-01 / LinuxRenderer、MapPage 与异步渲染 / 5 / 进行中。

已实现能力与正式入口：新增 `src/pal/linux/renderer/` 模块内 `MapScene`、Mock 场景、`LinuxRenderer`、最新 requestId 去重、后台 QImage 绘制和 `NavigationSnapshot` 覆盖层；新增 `src/ui/map/MapPage.*` 页面工厂并注册到主窗口 `map` 入口。正式地图页固定使用缓存底图，不显示 A/B 选择。旧 `MapDemoWidget.*` 保留，未删除。正式入口为 CMake 目标 `p1_renderer`、`p1-renderer-tests`；内部基准默认不构建。

接口、数据约定和 PAL 边界：本轮采用 I1，由 `MockMapScene` 提供显式 `mock` 的 1024×640 场景、8 张瓦片、1 条路线和 3 个标记；`NavigationSnapshot` 只消费已有字段。MapScene 暂为模块内契约，真实 StorageAdapter、A*/HMM 结果和 G8/X08 接口未接入，不把 Mock 作为真实联调证据。

跨组选择及确认依据：用户 2026-11-01 选择接口 I1；随后明确不需要 A/B 比较，只保留符合第二次作业需求的正常运行流程。地图页固定使用缓存底图；完整重绘代码保留作开发期正确性对照，但不显示入口。Navit 只作架构参考，未复制 GPL v2 源码。

decision_log.md 记录 ID：`DEC-20261101-5-renderer-01`，用户已取消界面比较；正式路径固定为缓存底图。

Linux 环境、验证步骤/结果/证据：Windows + Qt 6.12.0 + MinGW GCC 13.1.0 独立冒烟工程中，渲染测试通过，MapPage 单一入口异步首帧通过。Windows 数据不作为统一 Ubuntu/Qt 6.4.2 验收；统一 Linux 构建、CTest 和 Wayland 截图待补测。

Navit 对标报告 ID、双方基线、主要差异、限制/未测或不适用依据：`NAVIT-20261101-5-renderer-01`。用户取消本轮 A/B 比较，普通构建不生成基准工具；Navit 仅用于接口和渲染流程参考。

未实现/未验证内容、下一步与涉及组员：真实地图瓦片、路线/轨迹数据、导航快照运行时、G8/X08、平移缩放、OpenGL ES 和 Linux 运行验收待完成；需 1/2/3/4 号提供装配与数据接口。下一步在统一 Ubuntu 构建运行 `p1-renderer-tests` 并检查 Wayland 地图页面，不要求运行性能比较。

关联日志 / 已有提交：ai_log 对话 14，`20261101-member5-linux-renderer-01`；本轮仅在本地分支修改，未提交或推送。

### 2026-11-01：三号算法模块成果与交接

3 号负责 C++ A*/HMM 集成、坐标与数据转换、后台计算及算法调用/性能页。已完成 Boost.Graph A*、Qt RoutePlanner、外部固定 FMM 的有限窗口 Qt MapMatcher，以及取消、过期结果过滤和结果所有权管理；源码在 `src/algorithms/`，算法提交 `1ab1cbe` 已推送个人分支。Ubuntu 24.04／Qt 6.4.2／G++ 13.3.0／CMake 3.28.3／Boost 1.83.0 下，A* Debug/Release 各 3/3，完整独立模块五项 CTest 5/5；三条真实 FMM 新输出与官方合成轨迹预期一致，15 个原始证据文件及 SHA256 保存在仓库外 `../navigation-仓库审查资料/member3-acceptance-evidence-20261101-145035/`。合并前根回归为 4/5，UI 的 map 入口与页面栈数量两断言失败；本次通过合并提交 `ad4073d` 保留组长 `9cc04b1` 的导入/页面更新与算法成果；用户最新确认 Ubuntu 独立算法 CTest 5/5、根工程 CTest 7/7、失败 0，新增依赖 libbz2-dev、libosmium2-dev 已补齐。这是合并后新结果，来源为用户反馈；未补写新耗时、构建模式或用例明细。公共 RoutePlanner/MapMatcher 签名保持，生产 WGS84↔米制投影、可路由图/UBODT 来源和 ID 映射由 2/3 号交接；4 号接请求、会话重置和空匹配处理，既定路线偏离量仍待路线几何；5 号确认几何转换与只读句柄，1 号负责页面和根工程装配。算法页、性能监控、真实导航联调及三号 Navit 对标尚未完成，模块整体为进行中。使用说明见 [A*](src/algorithms/ASTAR_INTEGRATION.md)、[FMM](src/algorithms/FMM_INTEGRATION.md)，选型见 `DEC-20261101-3-open-source-01`；AI 记录：A* 合并后对应对话 15，FMM/HMM 对应对话 16（原记录 ID 保留，避免与 4/5 号编号冲突）。

### 2026-11-03：五人第二次作业源码整合与共同验证

负责人：1；保留 2 号标准 OSM 兼容的 OSMX 交付、3 号 c7ee852 算法分支、4 号桥和真实 A* 对接、5 号渲染源码。主线基线 e3fb6a6，在 codex/member-1/assignment2-team-integration 完成已有合并流程。日志/进度冲突保留双方内容，3号日志顺延15/16并保留原记录ID。入口及数据边界见 docs/assignment-2-team-integration.md；源文件不再依赖交付压缩包解压，历史压缩包保留未删。

装配/共同验证子项已完成：Release完整构建、最终CTest17/17、真实Wayland UI13/13、OSMX页面4/4、BUILD_TESTING=OFF构建/启动、安装及库依赖检查通过；122源码指纹0差异，原始证据见 docs/verification/assignment2-team/。已有MapScene未使用函数warning1条保留；OSMX真实样例缺失跳过1项，真实FMM官方样例未注册。新版路径 /home/navigation/p1-team-final-20261103/install/bin/p1-navigation，既有桌面/菜单快捷方式已更新。

功能、验收和下一步：共同构建与模块回归已通过，完整第二次作业仍进行中。1号算法调用页面与性能面板、2/3号生产路由图/ID/坐标转换、3号真实FMM配置、5号真实MapScene与4号导航快照连通均未完成；不把Mock地图或进程fixture当作完整导航。Navit报告 NAVIT-20261103-1-team-integration-01 如实记录未测与恢复条件，不生成性能倍数。关键算法/外部方案未变更；用户已授权最终提交与上传，日志17记录本轮成果。

### 2026-11-11：标准 OSM 要素导入（POI / 道路 / 面）

- 负责人：1 号授权跨模块修改；模块主责 2 号，消费方 3 号（`roads()`）、5 号（`MapGeometry.h`）。状态：**进行中**（功能已实现并通过自动化测试，目标环境未验收）。
- 能力：libosmium 2.20.0 两遍读取 `.osm`/`.pbf`/`.osm.gz`/`.osm.bz2`，提取 POI、道路、面；面由 libosmium 组装；POI 只入库不上图。
- 代码/入口：`src/data/import/OsmImportParser.cpp`、`FeatureRules.h`、`ImportedDataset.cpp`、`ImportedRoads.cpp`、`MapGeometry.cpp`、`MapAreas.cpp`；契约 `include/contracts/ImportedDataset.h`；页面 `src/app/ImportPage.cpp`；命令行 `p1-import-cli`。
- 接口与数据约定：WGS84 度、有符号 OSM ID；缓存 schema 2 私有；契约删除原始对象读取、新增 `OsmPoi` / `pois()` / `findPois()`；`ImportStats` 新增 `pois`/`roads`/`areas`/`areasSkipped`。跨组接口 X01 沿用方案 B（本组读取标准 OSM），未变更。
- 测试：云端容器 Release、offscreen，根 CTest 19/19；导入专项 19 用例、金字塔 7 用例通过；合成 31 MB 样例导入约 1.5 s（非基准）。
- 未实现/未验证：统一 Ubuntu 虚拟机复验；湖北真实 PBF 的耗时、内存与面质量；POI 搜索界面；按瓦片的 POI 空间索引；Navit 对标。
- 下一步：2 号/1 号在统一虚拟机复验并重新导入真实数据；需要 POI 搜索页面时由 1 号基于 `findPois()` 实现；补 Navit 同源对标。
- 记录：`DEC-20261111-1-osm-feature-import-01`、`NAVIT-20261111-1-osm-feature-import-01`、AI 日志 18。

### 2026-11-11：地图面名称分级显示

- 负责人：1（本对话确认编号）；影响 5 号的瓦片绘制，2 号的数据契约不变。状态：**进行中**。功能、回归和本组性能已完成；Navit 渲染对标受阻。
- 能力：水域/绿地/土地利用/建筑中有名称的面，在地图上按层级显示名称；名称落在面内，相互避让，跨瓦片无缝，明暗主题都适配。
- 代码/入口：`src/ui/map/AreaLabels.{h,cpp}`（标注点、层级、索引表、严格避让、绘制）；`src/ui/map/TilePyramid.cpp`（建索引时写入 `area_labels`/`label_bounds`，`generate()` 中烘焙名称）；`src/ui/common/Theme.{h,cpp}` 新增 `waterLabel`、`labelHalo`；测试在 `tests/TilePyramidTests.cpp`。
- 数据约定：读取 `MapArea::name`（`name:zh` 优先）与 `minZoom`。标注点为 Web Mercator 米，出现层级 = max(种类层级, 标注点到边界 ≥ 10 px 的首级)，建筑 ≥ 16，>18 级的不入库。派生缓存升级为 `xyz-v3-labels1` / `raster-style4-labels`，旧缓存自动重建，源缓存与路由图不受影响。
- 方案：`DEC-20261111-1-area-labels-01`。试验组合 A 瓦片内烘焙、B 帧级叠加；最终选 A，B 及试验开关、基准程序已删除，对比数据留存。
- 测试：统一基线（Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0 / CMake 3.28.3，Release）根 CTest 19/19，金字塔 11 用例（新增面内锚点、层级、严格避让与查询窗口无关、分级与跨瓦片接缝 4 项）；offscreen 启动检查通过。湖北 PBF（SHA256 `da2b0200…0297ab`）实测：冷帧 142–1435 ms（瓦片生成主导），热帧中位 2.3–19.4 ms，峰值 RSS 208–239 MiB；名称标注点提取使索引构建增加约 1.6 s（17,751 个名称）。
- 道路名修正（同日，组员 1 要求“使距离近的相同道路名称合为一个”）：道路名改为建索引时在每段道路一半长度处取标注点（表 `map_labels`，含 `road` 列），与面名称一起严格避让；同名标注点相距 < 256 px 只保留优先级最高者（道路长者优先），删除原先按瓦片逐段绘制、最多 4 个的道路名。缓存升级为 `xyz-v4-labels2` / `raster-style5-labels`。金字塔测试 13/13（新增同名合并单元测试与“三段同名道路只显示一次”集成测试），根 CTest 19/19。湖北数据：索引 + 首帧 6944 → 7416 ms；武汉中心 z15 冷帧中位 370 → 501 ms（候选更多、查询范围扩到 339 px），热帧不变（约 3 ms），显示名称 34 → 52（含道路名）。
- 未实现/限制：每个面只有一个标注点，超大面（如丹江口水库）在高层级视野内可能看不到名称；道路名为水平文字，不沿道路方向排布；几何瓦片接缝处的细线早已存在，本次未处理；真实 Wayland 桌面人工目测未做；Navit 渲染对标未测。
- 下一步：1 号补 Navit 同视野渲染对标；需要时将道路名改为沿线排布；5 号复核样式。
- 记录：`DEC-20261111-1-area-labels-01`、`NAVIT-20261111-1-area-labels-01`、AI 日志 19。

### 2026-11-11：拖动/缩放时的边缘空白修复

- 负责人：1；影响 5 号地图显示。状态：**进行中**。功能、回归和本组性能已完成；真实桌面人工目测与 Navit 对标未完成。
- 原因：请求只覆盖可见范围；未缓存的瓦片要全部生成完才发布；缩小时除 8–10 级外没有粗略底图。
- 方案：`DEC-20261111-1-edge-loading-01`，试验 A 外扩帧+渐进+粗底图、B 后台预取环+渐进；组员 1 选 A，B 的预取分支、策略枚举、环境开关和可变请求延迟已删除。
- 代码：`src/ui/map/TilePyramid.{h,cpp}` 的 `frame()`：四周外扩 256 px；缺失瓦片先生成 z-2 粗略瓦片，再按离中心距离生成；每 100 ms 渐进发布。`PyramidStats` 新增 `blank`（可见区内无图瓦片数）与 `complete`（请求的最终帧）；`frameReady` 的 view 为图像实际覆盖范围（大于请求）。`MapView.cpp` 新增画布属性 `tilesComplete`。请求延迟保持 180 ms。
- 测试：新增 `panEdgesAreCovered`（平移 40% 与缩小 1.25 倍后，首帧可见区无空白瓦片、四角为面图层颜色）；已有金字塔/业务测试改为等待完成帧，并按帧的实际覆盖范围裁取。金字塔 14/14，根 CTest 19/19。
- 湖北实测（武汉中心 1280×800，冷缓存，3 轮 × z13/z15，见 `NAVIT-20261111-1-edge-loading-01`）：平移时首帧空白中位 0%（最大 10%），空白消失中位 21–25 ms；缩小 2 倍时首帧空白 0% / 11%，空白消失 52 / 376 ms；完全绘完的代价：平移 131–251 ms、缩小 1.5–2.3 s，峰值 RSS 253.8 MiB。
- 限制：比原先多生成约一圈瓦片，CPU 与磁盘缓存占用增加；z15 大幅缩小时首帧仍有约 11% 空白，需等粗略瓦片生成；画布在拖动的一瞬间仍只平移上一张视野大小的帧，外扩内容要等约 30 ms 的重绘。
- 下一步：在真实 Wayland 桌面目测拖动/缩放；补 Navit 同场景对比。
- 记录：`DEC-20261111-1-edge-loading-01`、`NAVIT-20261111-1-edge-loading-01`、AI 日志 20。

### 2026-11-11：地图清晰度 高/中/低

- 负责人：1；影响 5 号地图显示。状态：**进行中**。功能、回归和本组性能已完成；真实桌面目测与 Navit 绘制耗时对比未完成。
- 原因：层级按 `floor` 选取，256 px 瓦片在屏幕上放大 1–2 倍，合成时又没开平滑缩放，所以发糊。实测显示器为 2560×1440、缩放 1。
- 实现：`TilePyramid` 新增 `MapClarity{Low,Medium,High}`、`setClarity()`、`clarityDensity()`。瓦片按密度 1/1.5/2 栅格化（256/384/512 px），绘制坐标仍在 256 逻辑空间，文字和线宽在屏幕上的大小不变；缓存键为 `raster-style5-labels-d<像素>`，三档分开存放，几何索引共用。切换时重建后端并立即重请求当前视野。底图合成开启 `SmoothPixmapTransform`，因此“低”档放大时由最近邻改为平滑插值，与之前略有不同。`MapView.cpp` 的地图菜单新增“地图清晰度”子菜单（`mapClarityHigh/Medium/Low`，互斥单选），默认低；设置只在本次运行内保持，没有写入用户偏好，偏好持久化应走 2 号的 StorageAdapter。
- 方案流程：只增加既有金字塔的分辨率参数，算法选择不变；三档由用户指定，未按第 7 节开多方案试验。
- 测试：`clarityRendersDenserTiles`（切到高后 PNG 为 512 px、层级不变、名称在屏幕上的宽度与低档相差 ≤ 25%）；业务测试 `clarityMenu`（三项互斥、默认低、选高后完成重绘并生成 512 px 瓦片）。金字塔 15/15，根 CTest 19/19。
- 湖北实测（`NAVIT-20261111-1-map-clarity-01`）：冷绘完 z13 低/中/高 = 2.0 / 2.7 / 3.3 s，z15 = 1.2 / 1.7 / 2.1 s；热帧均为 10–15 ms；单视野 PNG 体积约 1 : 1.7 : 2.5；峰值 RSS 96 / 129 / 145 MiB。截图中高档文字与边线明显更锐利。
- 限制：设置不跨重启保存；高档首次加载更慢、磁盘缓存更大（2 GiB 上限不变，三档共用）；没有定量清晰度指标；没有处理 HiDPI（devicePixelRatio > 1）的屏幕。
- 下一步：在真实桌面目测三档；需要时由 2 号提供偏好存储接口后保存选择；补 Navit 对比。
- 记录：`NAVIT-20261111-1-map-clarity-01`、AI 日志 21。

### 2026-11-11：路线模式（一般模式 / 行车模式）

- 负责人：1（用户授权的跨模块修改）；路径规划主责 3、导航 4，**需提示 3、4 号评审**。状态：**进行中**。功能与自动化测试完成；组员 1 确认不补做第 7 节方案对比（原文“不用，就这样”）；Navit 规划耗时对比受阻。
- 能力：地图菜单“路线模式”。一般模式为原行为；行车模式参照 Navit 0.5.7 car 车辆配置，只用机动车可通行的道路规划。
- 代码/入口：`src/app/RoutingProfile.{h,cpp}`（`RouteMode`、`carAllowed()`）；`NavigationWorkflow::setRouteMode()/routeMode()` 与 `plan()` 中的行车分支（子图 + 车行道吸附；2026-11-26 起子图与吸附改由路网模型的 `filtered_graph` 与 R*-tree 提供，`drivingGraph()` 已删除，规则 `carAllowed()` 不变）；`MapView.cpp` 菜单 `mapRouteModeMenu` / `routeModeGeneral` / `routeModeDriving`。A* 与 `RoutePlanner` 契约未改，FMM 匹配仍用全网。
- 规则：允许 motorway…tertiary（含 link）、unclassified、residential、living_street、service、track（grade4/5、ground/grass 除外）、ferry；排除 pedestrian、footway、path、cycleway、steps、bridleway、construction 及其他类型；`motorcar/motor_vehicle/vehicle` 取 no/private/agricultural/forestry/delivery/destination 时排除。逐项对照见 `NAVIT-20261111-1-route-mode-01`。
- 测试：`drivingModeExcludesNonCarRoads`、`routeModeMenu`；根 CTest 19/19。
- 湖北实测（武汉中心 3 km，40 对随机起终点）：一般模式 35 条成功路线中 19 条经过非机动车道路（中位 180 m）；行车模式全部避开，距离中位 1.001 倍、最大 1.352 倍；A* 中位 3.49 → 2.43 ms，构建子图约 1.1 ms。
- 限制：没有速度剖面，仍按最短距离；`access=no` 的道路在导入层已不可规划，所以 specific yes 的覆盖不起作用；`highway=road` 不参与规划；模式不跨重启保存。
- 规划区域自动扩大（同日修复，组员 1 要求“修复”）：原先标准 OSM 规划只加载起终点外框 + 1 km 的道路，路线需要绕出该范围时报“无法规划：no directed path”。`NavigationWorkflow::plan()` 在 A* 不可达时按 2 → 4 → 8 km 扩大区域重试，直到超过 `buildNetwork` 的规模上限；成功时状态注明扩大到几 km，仍失败时注明“已扩大到 8 km 仍不连通”。A*、吸附与路线模式规则不变，OSMX 全量数据不受影响。测试 `planningExpandsAreaWhenRouteLeavesIt`；根 CTest 19/19。湖北复测：武汉 40 对随机起终点中原先会报“无法规划”的 6 对全部成功，扩大后的规划中位 116 ms（未扩大 50 ms）；见 `NAVIT-20261111-1-route-mode-01`“规划区域自动扩大”一节。剩余失败为选点 500 m 内无路，以及一般模式下吸附到没有出边的节点（行车模式的吸附会跳过这类节点）。
- 远距离规划（同日，`DEC-20261111-1-long-route-01`，组员 1 选“忽略对比，只做 A”）：跨城路线（如武汉→黄州 53.5 km）原先因全量路网超出 0.3°×0.5° / 25 万节点限制而报“工作区域无效或过大”。现在全量不可用或扩大后仍不连通时，仿 Navit `route_depth` 改用分级路网：两端 3 km 全部道路、15 km 内三级路以上、走廊内主干道（超过 100 km 只留高速/国道级）。新增 `ImportedDataset::roadsLayered()`（影响 2 号接口，新增不改旧接口），分级上限为 100 万节点 / 200 万引用；`buildNetwork` 新增上限参数（默认不变）。测试 `longRouteUsesTieredNetwork`；根 CTest 19/19。湖北实测：武昌到黄州/鄂州/孝感/咸宁/荆州/襄阳/宜昌/十堰（53–406 km）两种模式 16/16 成功，0.33–0.74 s，峰值 RSS 281 MiB；分级与全量路线长度比中位 1.0004，但个别可达 2.33 倍（终点只能经 3 km 外小路到达时）。见 `NAVIT-20261111-1-long-route-01`。
- 下一步：2、3、4 号评审；补 Navit 同起终点规划对比；可考虑让一般模式吸附也跳过没有出边/入边的节点；分级路线偏长时，可考虑把“全部道路”半径随路网密度自适应。
- 记录：`DEC-20261111-1-route-mode-01`、`NAVIT-20261111-1-route-mode-01`、AI 日志 22。

### 2026-11-11：兴趣点搜索、“到这去”与吸附虚线

- 负责人：1（用户授权的跨模块修改）；POI 数据与导入缓存主责 2，**需提示 2 号评审**；路线规划沿用既有接口（3、4 号不受影响）。状态：**进行中**。功能、自动化测试与本组性能完成；真实桌面人工操作与 Navit 搜索耗时未完成。
- 能力：右上角搜索按钮（需先有起点）→ 顶部居中搜索栏 → 回车显示离起点最近的 ≤20 个兴趣点（紫色定位针 + 名称前 5 个字，名称互不遮挡）；单击看信息，右键“到这去”设为终点并自动规划；起终点到吸附道路节点画虚线。只有标准 OSM 导入有 POI，OSMX 数据集会提示没有兴趣点数据。
- 代码：`src/data/import/PoiSearch.{h,cpp}`、`PoiSearchCommon.h`、`PoiSearchMemory.cpp`（`searchNearestPois()`：首次搜索时建内存单字倒排，按缓存文件版本在进程内复用；不修改导入缓存）；`src/ui/map/MapView.cpp`（`poiSearchButton/Bar/Input/Close`、`poiInfo`、`poiMenu`/`poiGoHere`；POI 用渲染器 `MarkerKind::PointOfInterest`；虚线在渲染后叠加，并从 A/B 标记边缘起画）。
- 方案：`DEC-20261111-1-poi-index-01`，试验 A FTS5 / B 内存倒排 / C R 树扩圈，选 B，A/C 已清理。
- 同名临近 POI 合并（同日补充，`DEC-20261111-1-poi-dedup-01`）：`src/data/import/PoiDedup.{h,cpp}`，在导入事务内删除同名且距已保留点 ≤ 100 m 的 POI（每簇保留最小 id），写入 `ImportStats::poisMerged`、摘要、警告和 metadata `poi_dedup_m`；`ImportTypes.h` 新增 `poisMerged` 字段（影响 2 号）。旧缓存不重写，`searchNearestPois` 与扫描参考实现在内存中套用同一规则。湖北：合并 3,023 个（36,875 → 33,852），康魅路停车场由 4 个点合为 1 个；重新导入 5.56–5.69 s（n=3，此前单次 5.54 s），峰值 RSS 313–317 MiB。测试 `poiDuplicatesMerged`（链式规则、无名不合并、统计与警告、旧缓存回退与扫描一致）。
- 图标：`MapView.cpp` 的 `poiPinPath()` / `poiShortName()`；`MapColors` 新增 `poi`、`poiSelected`；点击区域为针头与针尖；POI 不再交给渲染器的圆点 marker。
- 测试：`p1-import-tests` 的 `poiDuplicatesMerged`、`poiIndexMatchesFullScan`（1500 个种子 POI，9 个查询 × 2 个 limit 与全表扫描逐 id 一致；只建一次索引；取消；`findPois` 仍可用）；业务测试 `poiSearchGoHere`（按钮位置、无起点提示、搜索栏居中、20 个且与扫描一致、单击信息框、右键菜单在点旁、“到这去”自动规划、虚线像素有实有空、关闭清空）。根 CTest 19/19。
- 湖北实测（`NAVIT-20261111-1-poi-index-01`）：B 的所有查询中位 0.003–0.31 ms（全表扫描约 5 ms），首次建索引 11–14 ms，峰值 RSS 16.6 MiB。
- 限制：索引不落盘，每次启动后首次搜索重建；“名称包含”不做分词与拼音；面状 POI（路/多边形）的位置是外包框中心，凹形时可能落在面外；起终点吸附仍是最近节点（不是最近道路上的投影点），虚线连到该节点；没在真实桌面人工操作过；offscreen 测试屏宽 800 px，菜单位置只在屏内的点上验证。
- 下一步：2 号评审 POI 接口；真实桌面目测；补 Navit 搜索对比。
- 记录：`DEC-20261111-1-poi-index-01`、`NAVIT-20261111-1-poi-index-01`、AI 日志 23。

### 2026-11-23：LinuxVoiceAdapter（本地中文 TTS/ASR、FFI 与生命周期）

```text
日期 / 模块 / 负责人 / 状态：2026-11-23 / LinuxVoiceAdapter、语音助手页面、导航语音桥接 / 1 号 / 进行中（语音 PAL 已实现并通过测试；真人语音、真实状态机接入与部分 Navit 对标未完成）
已实现能力与正式入口：libp1_voice.so（src/pal/linux/voice/，C ABI include/contracts/VoiceFfi.h）：speak() → Piper 常驻子进程（zh_CN-huayan-medium）+ PulseAudio 播放；listen() → Vosk 流式识别（vosk-model-small-cn-0.22，Kaldi 端点检测、中间结果）；打断/排队/取消、按子系统异步初始化与降级、销毁回收线程/子进程/模型、麦克风探测。Qt：src/app/voice/VoiceService（回调→QueuedConnection→主线程，按需启动，代际号丢弃旧信号）、VoiceNavigationBridge（引导同 index 只播一次、暂停不播、偏航/到达打断、重算重置序号；“暂停/继续/停止导航”直接调契约命令，“开始/重新规划/导航到/缩放”发信号给应用层；“还有多远”读快照）、VoicePage（路由 voice：服务状态、播报、按下说话、识别音频文件、手动文本解析、回调事件日志）。
接口、数据约定、外部版本和 PAL 边界：C ABI 线程/所有权/生命周期规则见 VoiceFfi.h 文件头与 docs/voice-adapter.md；事件带 Unix 毫秒与 CLOCK_MONOTONIC 微秒；只接受 zh* 语言。桥接只依赖 include/contracts/NavigationController.h 公共契约，不读取 4 号内部状态。外部组件：Piper 2023.11.14-2、Vosk 0.3.45，SHA256 见 tools/fetch-voice-deps.sh。
跨组选择及确认依据：X09/G10 无接口，组员 1 原文“目前没有其他组的接口，因此涉及到其他组的接口时就使用开源算法代替”；G6 核心 FFI 边界未定，本次 C ABI 为本组提案，联调时与 4 号/G6 确认。
decision_log.md 记录 ID（如涉及）：DEC-20261123-1-voice-backend-01（三组合全选试验，最终 D Piper+Vosk，已清理并复验）。
Linux 环境、验证步骤/结果/证据：本机 Hyper-V Ubuntu 24.04.5、GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、PipeWire 1.0.5（无声卡，auto_null）。根 CTest 22/22（新增 voice-ffi-c-smoke、voice-adapter 101 项、voice-bridge 31 项）；清理后首轮出现 1 次 voice-adapter 失败，定位为“先发终态事件后清在途标记”导致回调内立即 listen 得到 BUSY 的竞态，已修复并加回归测试（恢复旧顺序时 3/3 失败），修复后连续 3 轮 22/22。cmake --install 到临时前缀：bin/p1-navigation（RUNPATH $ORIGIN/../lib）、lib/libp1_voice.so*、lib/libvosk.so、share/p1-navigation/voice、share/applications/p1-navigation.desktop（desktop-file-validate 通过），ldd 无缺失，总计约 205 MiB；安装版在 Wayland 下 --capture-dir 截图通过，证据 docs/verification/assignment3-voice/（voice-light/voice-dark 等）。
Navit 对标报告 ID、双方基线、主要差异、限制/未测或不适用依据：NAVIT-20261123-1-voice-01（Navit 0.5.7 speech_cmdline）。spd-say 等价路径调用→结束中位 2763 ms，本组 speech-dispatcher 组合 2757 ms（同后端，差异在噪声量级）；最终 Piper 播报中位约 1.7 s、首音约 65–76 ms、打断约 21 ms；Navit 无首音回调、打断与 ASR（不适用）；Navit espeak-ng 命令行配置未测（未安装 espeak-ng 包）。
未实现/未验证内容、下一步与涉及组员：真人语音识别与扬声器听感（需带麦克风的机器，1 号）；4 号 NavigationController 实现后调用 VoiceNavigationBridge::attach() 接入并补端到端测试（1/4 号）；开始导航/重新规划/导航到等指令的应用层处理需 3/4 号规划入口；Flatpak 构建与沙箱授权实测（1 号）；zh_CN-huayan 音色许可核实；G6 联调确认 FFI 形状（4 号牵头）。
关联日志 / 已有提交：ai_log 对话 26；未提交。
```

### 2026-11-26：路网建模改用开源算法（Boost.Graph CSR + Boost.Geometry R*-tree）

- 负责人：1（用户授权的跨模块修改）；路网建模主责 3，数据契约 2（未改），规划调用 4。**需提示 3、4 号评审。** 状态：**进行中**。功能、回归、方案抉择与清理已完成；Navit 对标受阻，3、4 号尚未评审。
- 能力：每个加载的路网建一次不可变的 `RoadModel`，提供投影/反投影、地表距离、按模式和方向的吸附、带下界的 A*，并导出 `GraphData`（供 FMM 与旧 `findRoute`）。
- 代码/入口：`src/algorithms/roadmodel/RoadModel.h`（契约，`build(Input, cancel)`）、`BoostCsrModel.cpp`（Boost.Geometry srs `tmerc` + haversine R=6371008.8 m + CSR 图）、`detail/ModelImpl.h`（`filtered_graph` 行车视图、`astar_search` 直线下界、R*-tree 打包加载）；CMake 目标 `p1_algorithms_roadmodel`（只依赖 Boost 1.83）。`NavigationWorkflow::buildNetwork()` 组装输入，按道路缓存 `carAllowed()`；`RoadNetwork` 改为持有 `model`，`graph()` 改为访问器，删除 `lat0/lon0/metresLat/metresLon` 与 `drivingGraph()`。
- 接口与数据约定：节点索引即 OSMX 节点索引；`NodeId = 索引 + 1`，`EdgeId = OSMX 边索引 + 1`（与旧版相同，FMM shapefile 不变）。坐标系为局部横轴墨卡托（原点为路网中心，单位米），定义写在 `GraphData.metadata.frame.definition`。吸附半径 500 m；起点要求有出边，终点要求有入边，行车模式要求机动车边。模型不可变、查询为 const，可在 worker 并发调用；GUI 线程只调用 project/unproject。
- 行为变化：一般模式吸附不再因为“最近节点不能作为端点”而直接失败，会取最近的可用节点（湖北城区 20 对中多成功 1 对）；路线长度与旧版相同（边长口径一致）。
- 测试：`member3-roadmodel` 7/7（投影往返 < 1e-6 m、单行线、行车过滤、方向吸附、与穷举 A* 代价一致、取消、非法输入）；`BusinessTests` 增加模型路线与导出 GraphData 一致的断言；根 CTest 23/23（统一基线 Ubuntu 24.04.5 虚拟机，全新 Release 构建）。
- 实测（湖北缓存，武昌）：10 km 路网（15.5 万节点）一般模式查询中位/P95 43.3/53.2 → 1.47/6.50 ms，建网 14.3 → 65.2 ms；端到端城区一般 54.8 → 64.5 ms、跨城一般 369.9 → 392.2 ms、跨城行车 387.1 → 379.6 ms；进程峰值 RSS 309 → 265 MiB。
- 方案：`DEC-20261126-1-road-model-01`（A Boost 一体 / B Boost+GeographicLib，组员 1 选 A；B、GeographicLib 探测、试验开关与测试程序已清理）。课程算法说明：A* 仍是 3 号接入的 Boost.Graph `astar_search`（`DEC-20261101-3-open-source-01`），本次只是换成持久图与可采纳启发式；全部开源组件均来自 Boost 1.83.0（BSL-1.0），没有修改其源码。
- 未实现 / 限制：建网成本约为旧实现的 4.5 倍，在每次规划都重建路网（终点超出已加载区域、分级路网）的场景下端到端没有变快；没有速度剖面和转向限制；Navit 同口径耗时未测。
- 下一步：3、4 号评审；可考虑缓存最近一次的路网模型或扩大预加载范围以减少重建；补 Navit 0.5.7 `route_graph_build`/`route_path_new` 计时对比。
- 记录：`DEC-20261126-1-road-model-01`、`NAVIT-20261126-1-road-model-01`、AI 日志 27；未提交。

### 2026-11-27：地图轨迹点、导出与地图匹配

- 负责人：1（地图页面与工作流装配）；匹配算法为 3 号的 FMM 适配（`DEC-20261101-3-open-source-01`，本次未改）。状态：**进行中**。功能、自动化测试与真实 FMM 实测已完成；匹配耗时偏高，Navit 不适用 / 受阻。
- 能力：地图右键“设为轨迹点（第 N 个）”，按顺序追加，最多 256 个，以 `map.track` 绿色连线和带序号的圆点显示，右下角显示图例。地图菜单：“导出轨迹点…”另存为 `latitude,longitude` CSV，可被算法页“选择轨迹并运行 FMM”读回；“进行地图匹配（N 个轨迹点）”少于 2 个点时禁用；“清除轨迹点”。匹配结果为橙色线；“查看路线”会把轨迹点也纳入视野。
- 代码/入口：`NavigationWorkflow::addTrackPoint()/clearTrackPoints()/trackPoints()/exportTrackPoints()/matchTrackPoints()`。CSV 匹配 `match()` 与轨迹点匹配共用 `runMatch()`：区域外的点（标准 OSM）先加载外框 + 1 km 的道路；结果带新路网时，会更新 `state().network/loadedArea`。地图：`MapView.cpp` 中的 `setTrackPoint`（右键）、`exportTrackPoints` / `matchTrackPoints` / `clearTrackPoints`（菜单），以及 `draw()` 的轨迹点与图例。
- 行为变化：CSV 轨迹超出已加载区域时，原先直接报错，现在会先加载其区域（OSMX 仍报错）。`Theme.cpp` 的 `map.track` 由灰色改为 design.md 规定的 `#21684F` / `#90DBB8`，算法页图例改为“绿线：原始轨迹”。修正 `tools/build-fmm-backend.sh`：上游许可证文件名为 `LICENSE.TXT`。
- 测试：`trackPointsExportAndMatch`（右键加点、菜单启用状态、导出往返、后端缺失时如实失败并保留点、区域外先加载道路、清除），已加入根 CTest 的 business-workflow。真实验收 `realTrackMatching` 为可选测试（需 `P1_REAL_MAP_CACHE` 与 `P1_FMM_*`）。根 CTest 23/23；`voice-adapter` 在 `ctest -j4` 下偶发失败，单独运行 3/3 通过，与本次改动无关。
- 实测：湖北，FMM 19ef34e，两种场景各 3 次，全部成功。匹配偏离真实路线中位 / P95 为 0 m，最大 13.5 m；单次请求 46–48 s（fmm 约 9.5 s，其余主要是 ubodt_gen）；峰值 RSS 1.53 GiB（含子进程）。见 `NAVIT-20261127-1-track-matching-01`。
- 限制：匹配慢且占内存，原因是每次都按 2000 m delta 重新生成整个区域的 UBODT；点间道路距离须在 2000 m 内；轨迹点不跨重启保存；没有拖动或删除单个点的功能。
- 下一步：3 号评审，是否按路网版本缓存 UBODT，或缩小匹配范围 / delta；4 号可考虑把轨迹点用于模拟回放。
- 记录：`NAVIT-20261127-1-track-matching-01`、AI 日志 28；design.md v1.3；未提交。

### 2026-12-01：4 号第三次作业分支对齐新 main 复验 + roadmodel 评审

- 负责人：4。状态：**已完成**（复验与评审两项，代码零改动——即评审通过本身）。
- 复验：分支 `codex/member-4/assignment3-state-machine` 由 `d5bbe91`（基于 3091c8b）rebase 到 `3d2b513`（新提交 `528dee3`，含 1 号 roadmodel 开源化、轨迹点两项增量；rebase 时 ai_log 冲突按"保留 main 对话 27/28、4 号改编号对话 29"解决，并修正 4 号工具表行错编号 16→29）。统一虚拟机全新构建：configure 0 / build 212 目标 0 错误，警告仅 3 条且均为既有（2 号 MapAreas ×2、5 号 MapScene ×1），4 号代码零警告；全量 CTest 26 项首跑 25/26，唯一超时为 1 号 voice-adapter（冷启动抖动，复跑 56.17 s Passed，非回归），导航相关 14 项全过。证据：VM `/tmp/rb-cfg.log`、`/tmp/rb-bld.log`、`/tmp/rb-ctest.log`。
- roadmodel 评审（4 号，对接层/状态机作者视角）：**通过，无阻塞问题**。要点：①契约兼容——不改 `contracts::RoutePlanner`/`NavigationController`，4 号的 AsyncPlannerBridge/NavigationStateMachine/OffRouteDetector/GeoClue2LocationSource 零改动兼容（已由复验证实）；②线程安全——构建后全部查询 const，搜索中间状态（distance/rank/color/incoming）均为栈上局部，任意 worker 并发安全；③ID 兼容——NodeId=index+1、EdgeId 沿用调用方，FMM shapefile 与旧 findRoute(GraphData) 不受影响；④取消语义——构建期每 4096 项、搜索期每 256 顶点检查，`RouteStatus::Cancelled` 与桥"取消零回调"衔接正确；⑤失败结果全清空不残留部分几何，与状态机"失败不得污染当前路线"契合。两条非阻塞观察：模型强制 cost=length、行车模式仅子图过滤无限速惩罚（若未来引入惩罚，直线下界启发仍正确但变弱）；snap 返回 0 基索引与 graph() 导出 NodeId=index+1 两套编号并存（头文件已注明，建议保持）。
- 下一步：~~4 号分支待合入 main（PR 待开）~~ → **已于 2026-12-01 经 PR #18 合入 main**（合并节点 `87ad7c5`，保留 `528dee3` 交付与 `8953a63` 复验记录）；G6 预联调/真实定位属第 4 次；1 号语音桥接接入实测待集成。
- 记录：ai_log 对话 29（验证补充节）；决策无新增（评审非决策）。

### 2026-11-23：成员 3 连续导航算法接入

- 工作流通过现有位置契约接入有限窗口 FMM，应用算法工作台支持固定轨迹回放。当前路线、FMM 与重算共用道路快照、米制投影和路线模式，机动车过滤规则及外部固定 FMM 继续沿用。
- 已实现路线偏离及沿线距离、已确认的偏航阈值和重算去重、失败后保留原路线、暂停/断流/停止的后台取消与回流过滤。重算使用同一触发帧的有效 FMM 匹配点和原目的地。继续沿用 `DEC-20261101-3-open-source-01` 与 `DEC-20261028-4-offroute-reroute-01`。
- Ubuntu 24.04.5 / Qt 6.4.2 / G++ 13.3.0 / CMake 3.28.3，Release。新目录根 CTest 22/22、独立算法 5/5、新增用例入口 2/2。合成 OSM/模拟 GPS 走真实后端，独立官方三条轨迹复验成功。真实湖北、实采 GPS 与完整定位服务装配待验证。
- 代码见 `src/app/NavigationWorkflowLive.cpp`、`src/algorithms/qt/FmmMapMatcher.cpp` 和 `tests/LiveNavigationTests.cpp`。第四次作业在真实道路与轨迹上补 Navit 同类场景、持续窗口分位数、资源和取消延迟。AI 日志 30。

### 2026-11-23：成员 3 第三次作业独立审核修复

- 帧身份检查、同帧匹配起点和单候选机制接入现有工作流。按有界有向前缀确认并裁剪慢 A* 路线，持续 1 Hz 的首边内部与跨短边反例均能提交。
- FMM 会话资源增加首次结构校验、独立内容核验和有限重建。6 秒健康组继续用原资源，损坏组退役后切换新目录，均由真实 FMM 动态验收。保持 3/4 号公共接口及既有核心算法。
- 有向入边尾段纳入发布路线和里程。75 m、55 m 两组在超过冷却后均只重算一次，40 m 停车与跨短边回归通过。
- 最终独立审核结论为 **PASS WITH NOTES**。Ubuntu 24.04 干净构建中，根 CTest 23/23、独立算法 5/5、连续导航 3/3（修复回归入口内 21 组业务用例），官方三条 FMM 轨迹均通过。真实 OSMX 可选文件未提供，真实湖北连续导航与实采 GPS 仍待验收。使用和回归入口见 [FMM 接入说明](src/algorithms/FMM_INTEGRATION.md)。AI 日志 31。

### 2026-12-01：StorageAdapter（SQLite + 本地文件系统、离线包随应用分发）

- 日期 / 模块 / 负责人 / 状态：2026-12-01 / StorageAdapter 存储 PAL、离线包、用户本地数据 / 2 号 / **进行中**（本机预检通过；统一 Ubuntu 24.04 / Qt 6.4.2 构建与 CTest 未执行，G7/X07 下载/更新协议待确认）。
- 已实现能力与正式入口：
  - `p1_storage`（STATIC，`src/pal/linux/storage/`）：SQLite 封装（事务、`busy_timeout=5000`、WAL、`user_version` schema 1、完整性检查）+ 离线包仓库（列表、清单读取、`readResource`/`resourcePath`、安装/覆盖/删除/逐文件 SHA-256 校验）+ 用户偏好/收藏/历史 CRUD。
  - 公共契约：`include/contracts/StorageAdapter.h`（`StorageAdapter`/`OfflineStore`/`UserStore`）、`include/contracts/StorageTypes.h`（值类型、错误码、回调、目录布局）。
  - `p1-storage-cli`：`info`、`db integrity`、`packages list/info/read/install/remove/verify/create`、`prefs`、`favorites`、`history`、`bench`。
  - `p1-storage-tests`：CTest `storage-adapter`，18 个测试槽；根 CMake 已加入 `add_subdirectory(src/pal/linux/storage)`。
  - 随应用分发：`resources/offline/demo-basemap/`（**合成数据**，3 文件/1430 B），`cmake --install` 安装到 `<prefix>/share/p1-navigation/offline`；运行期按 `<exe>/../share/p1-navigation/offline` 搜索。
- 接口与数据约定：
  - 包目录 + `manifest.json`（schema `p1-offline-package/1`）；`id` `[A-Za-z0-9_-]{1,64}`；包内路径只允许 POSIX 相对路径；逐文件 `bytes` + SHA-256；`versionCode` 由版本推导或显式给出。
  - 安装：`.staging-*` 暂存 → 逐文件流式复制并校验 → 规范化清单 → 可选二次校验 → 原子改名；覆盖时旧目录先改名为 `.backup-*`，失败回滚；取消/失败清理暂存。bundled 包只读，`removePackage()` 返回 `PermissionDenied`。
  - 用户数据：SQLite `storage.db`，表 `preferences(scope,key,value,updated_at)`、`favorites(id,name,address,lat,lon,note,created_at,updated_at)`、`history(id,kind,label,has_position,lat,lon,payload,occurred_at)`；WGS84 度、Unix 毫秒；文本/坐标有校验，SQL 预编译绑定，多线程调用由内部互斥串行化。
  - 不解析地图、不做坐标转换、不做 UI；消费者用 `resourcePath()` 交给既有 OSMX/标准 OSM 读取路径，符合“禁止直接读其他模块数据库内部表”的边界。
- 跨组方案及版本：X07/G7 未确认，本模块只实现本地包分发与安装/替换，不声称 G7 下载/增量更新/回滚；X01 沿用既有标准 OSM 方案 B；未新增外部依赖（`Qt6::Core` + 系统 `SQLite3`，不引入 Qt SQL 插件）。
- 测试操作与结果：
  - 环境：Windows 11 / Qt 6.11.0 / MinGW GCC 13.1.0 / CMake 3.30 / SQLite 3.35.5 / Debug（**开发机预检，非验收**）。
  - 独立预检工程 `build-storage-precheck/`：configure/build 退出码 0，`-Wall -Wextra -Wpedantic` **0 warning**；CTest **1/1**，`p1-storage-tests` **20 passed / 0 failed / 0 skipped**（含 init/cleanup）。
  - `cmake --install --prefix <temp>`：`bin/p1-storage-cli.exe`、`include/p1-navigation/Storage*.h`、`share/p1-navigation/offline/demo-basemap` 安装成功；安装后 CLI 能列出/校验示例包。
  - CLI 冒烟：`info`、`packages list/verify/read/install`、`prefs set/get`、`favorites add`、`history add`、`bench` 均退出码 0。
  - Navit 对标：`NAVIT-20261201-2-storage-adapter-01`（受阻/未测；无统一 VM、Navit 基线未建立、未用真实 `test.osmx`）。
- 未实现 / 未验证：
  - 统一 Ubuntu 24.04 / Qt 6.4.2 的配置、构建、CTest 与桌面安装未执行；不能标“已完成”。
  - 真实 `test.osmx`（49,356,479 B，SHA-256 `a9c4d90b…6467`）已用 `packages create` 打包、`verify` 校验、`install` 安装（单次 0.77/0.40/0.65 s，Windows 热缓存，非基准；大包未提交）；未与 `OsmxParser` 做包内文件消费联调；峰值 RSS、磁盘体积、加载延迟未测。
  - G7/X07 下载/增量更新/回滚、多进程安装锁、缓存配额/淘汰、应用页面接入（1 号）、导入缓存迁移均未做。
- 下一步：在统一虚拟机按 `docs/storage-adapter.md` 第 10.2 节复验并保存日志；用 `p1-storage-cli packages create` 打包真实数据后验证 `cmake --install` 分发；与 1 号确认用户页接入，与 3/5 号确认 `resourcePath()` 消费方式；待 G7 交付后适配下载/更新协议。
- 关联记录：`NAVIT-20261201-2-storage-adapter-01`、AI 日志 33。不涉及关键算法抉择（未做多方案算法试验，未实现缓存淘汰）。

### 2026-12-01：第三次作业对外接口相关算法开源化（1 号授权跨模块）

- 负责人：1（用户授权的跨模块修改）；偏航几何主责 3，状态机与投影主责 4，离线包主责 2。**需提示 2、3、4 号评审。** 状态：**进行中**——四项均已完成方案对比、组员最终确认、清理与复验；Navit 对标受阻/不适用待补；未在统一 VM 复验；未提交。
- 范围原文：“对第三次作业进行集成，若是涉及对外接口的部分并且其他组员又没有使用其他组或开源算法的情况，就将相应模块换成开源算法实现。”组员 1 选定范围：3 号偏航/沿线距离、4 号导航状态机、4 号 GeoProjector、2 号离线包。1 号语音（Piper+Vosk）、5 号仪表盘（Boost.Geometry）、3 号 FMM/Boost A* 原已开源，不改。
- 偏航距离/沿线里程（X04/X05 相关；`DEC-20261201-1-route-progress-01`，选 A2）：`src/algorithms/progress/RouteProgress.{h,cpp}`、`SegmentProjection.h`，库 `p1_algorithms_progress`。`FmmMapMatcher::setReferenceRoute` 为每条参考路线建一次 R*-tree；`projectOnEdge` 改用 Boost.Geometry 单段投影。`MapMatchResult` 字段与 `measureRouteProgress(route, FmmPoint)` 签名保留。
- 导航状态机（X06 相关；`DEC-20261201-1-nav-fsm-01`，选 B1）：`src/navigation/fsm/NavigationFsm.{h,cpp}`（Boost.MSM 转换表 = 契约第 ⑤/⑥ 节）。`NavigationStateMachine` 用 `transition()` 推进状态（缺行即 `Q_ASSERT`），`OffRouteDetector` 只做偏离量到事件的映射；requestId、事件、重算去重、阈值全部不变。
- 投影（`DEC-20261201-1-geo-projector-01`，选 C1）：`src/navigation/GeoProjector.{h,cpp}`，库 `p1_geo_projector`。接口改为 `GeoProjector(originLat, originLon)` + `inverse()`，定义与 RoadModel 相同（原点处 WGS84 tmerc）；RealPlannerBridge 测试/演示改用 `inverse()` 生成节点坐标，往返阈值 1e-9 → 1e-7 m（实测 ≤4e-9 m，吸附容差 1e-6 m）。
- 离线包（X07 相关；`DEC-20261201-1-offline-package-01`，选 D1）：`src/pal/linux/storage/PackageBackend.{h,cpp}`，`installPackage` 的逐文件复制改为 libarchive `archive_write_disk`（拒绝 `..`、经符号链接写入与覆盖），单遍读取并核对清单长度/SHA-256；暂存目录 + 原子改名发布、清单格式、`StorageAdapter` 契约不变，`createPackage` 未改。新增依赖 `libarchive-dev`（已登记到 `docs/storage-adapter.md` 与存储 README）。安装耗时较原实现 +1–5%。不替代任务书指定的 G7 方案。
- 测试：根 CTest 29 项（最终版本连续 2 次 29/29；此前 A–C 清理后 4 次中 1 次 `voice-bridge` 超时类失败，单独复跑通过，原因未确认）；真实 FMM 构建 `member3*`/`navigation*`/`business-workflow`/`storage-adapter` 23/23；Debug 导航 5/5；存储 CLI 篡改检出探针通过。试验原始数据在 `docs/benchmarks/trials/`。本机 Ubuntu 24.04.5 桌面，非统一 VM。
- 下一步：2、3、4 号评审；统一 VM 安装 `libarchive-dev` 后复验；取得 Navit 0.5.7 源码后补内部计时对标；G7/X07 方案确认后再评估 OSTree 类增量更新。
- 记录：上述四项 DEC（已完成）、`NAVIT-20261201-1-open-source-swap-01`、AI 日志 34。

### 2026-12-10：StorageAdapter 增补——G7 离线包下载、版本比对、增量更新与异步层

- 日期 / 模块 / 负责人 / 状态：2026-12-10 / StorageAdapter 存储 PAL（离线包下载与更新 + 异步文件 IO）/ 2 号 / **进行中（本轮源码未构建、未测试）**。
- 已实现能力与正式入口（全部在 `src/pal/linux/storage/`）：
  - `PackageUpdate.{h,cpp}`：`buildPackageUpdatePlan()` 逐文件比对已安装与候选清单（Added/Modified/Removed/Unchanged，按 path 升序）；`receivePackageFile()` 从来源流式接收单文件，复用已下载前缀后从偏移续传，边传边算 SHA-256，校验通过后移入暂存目录。
  - `PackageSource.{h,cpp}`：`LocalMirrorPackageSource` 实现 `PackageSourceReader`，读取本地目录或 `file://` 离线仓库；`http(s)/ftp` 明确返回 `InvalidArgument`；清单按包 ID 缓存。
  - `OfflinePackageStore`：新增 `planUpdate()`（只读检查，不传数据）、`updateFromSource()`（下载 + 增量安装 + 原子发布 + 可选二次校验）、`clearDownloadCache()`；`listPackages()` 的目录扫描抽到 `OfflinePackage::scanPackageRoot()`，与镜像来源共用同一套规则。
  - `AsyncStorageService.{h,cpp}`：`StorageTaskQueue`（后台单线程 FIFO）+ `AsyncStorageService`（`installPackage/updateFromSource/verifyPackage/removePackage`、`cancel()`、`taskStarted/taskProgress/taskPlanned/taskFinished` 排队信号），析构等待当前任务结束。
  - 契约增量（`include/contracts/`）：`PackageSourceReader`、`OfflineStore::planUpdate/updateFromSource/clearDownloadCache`、`PackageVersionRelation/PackageUpdateAction/PackageFileChangeKind/PackageFileChange/PackageUpdatePlan/PackageUpdateOptions`、`relatePackageVersions()`、`PackageSource::Remote`、`StorageErrorCode::VersionConflict`。既有接口签名与行为不变。
  - `p1-storage-cli` 新增 `packages available/check/update`（含 `--allow-downgrade`）；`p1-storage-tests` 新增 8 个测试槽（版本比对/更新计划、镜像来源读写与网络来源拒绝、增量更新与复用、降级阻止、篡改源拒绝、断点续传、异步不占 GUI 线程、异步取消）。
- 接口与数据约定：
  - 版本比较：两侧 `versionCode` 均 >0 且不等时以其定序，否则按点分数字段比较；`Invalid` 表示版本信息不可用。
  - 更新动作：Install/Update/Reinstall/Downgrade/UpToDate/Blocked；`Blocked` 由 `updateFromSource()` 转成 `VersionConflict`。
  - 增量模型：**文件级**——未变化文件从已安装包复用（复制时校验哈希，失败自动回退为下载），变化文件整文件传输；部分传输保存在 `<cacheRoot>/downloads/<id>/<相对路径>`，续传偏移与长度/哈希不符时丢弃重传；发布成功后才清理该缓存目录。
  - 线程模型：`AsyncStorageService` 在创建线程（GUI）使用，内部单后台线程串行执行；任务持有 `StorageAdapter` 与 `PackageSourceReader` 的裸指针，调用方必须保证二者存活期覆盖任务；信号从工作线程发出，按 Qt 排队投递回 GUI 线程。
- 跨组方案及版本：X07 按 **方案 A** 落地（传输抽象 + 本地/离线仓库，HTTP 预留 seam），已在接口表登记；未新增外部依赖（仍为 `Qt6::Core` + 系统 `SQLite3`，不引入 Qt Network/Qt SQL）。**契约新增方法需 1 号确认**（`include/contracts/` 由 1 号维护），目前无其他模块消费这些新接口。
- 测试操作与结果：**未执行**。本轮宿主终端不可用（`pwsh -Command` 每次以 `0xC0000142` 退出，最小命令同样失败），无法运行 `cmake`/`ctest`；也没有可用的统一 Ubuntu 24.04 / Qt 6.4.2 环境。因此既不能声称编译通过，也不能声称新增测试通过；2026-12-01 的 20 passed 只覆盖既有代码。
- 未实现 / 未验证：
  - 新增源码的本机与 Ubuntu 构建、CTest、CLI 冒烟、`cmake --install` 全部未执行（阻塞条件见上）。
  - G7 的 HTTP/HTTPS 协议本体、二进制 delta patch、压缩/加密、`downloads/` 自动淘汰策略、多进程并发锁、应用页面接入均未实现。
  - Navit 对标：本轮能力无对比数据（Navit 无等价“离线包增量更新”能力时按“不适用”记录，需在统一 VM 恢复后核实并补报告）。
- 下一步：在可用终端/统一虚拟机上按 `docs/storage-adapter.md` 第 10.2 节命令构建并跑 `ctest -R storage-adapter`，把真实结果补写进 10.3 与本节；然后由 1 号评审契约增量并决定用户页接入、由 2 号在真实 `test.osmx` 上跑一次 v1→v2 增量更新冒烟。
- 关联记录：`DEC-20261210-2-offline-update-01`（X07 接口选择 + 第 7.1 节本次忽略）、AI 日志 50；未提交/未推送。Navit 对标沿用 `NAVIT-20261201-2-storage-adapter-01`（受阻/未测）。

### 2026-12-02：地图“导航”按钮、GPS 漂移模拟点与拖动行进（1 号跨模块）

> 本条的“拖动吸附路线”和“车辆位置 = 路线真值”已被下一条记录取代；GPS 漂移模型、导航按钮与 `map.gps` 仍有效。

- 负责人：1（用户授权的跨模块修改）；地图交互/绘制主责 5，模拟定位主责 4。**需提示 4、5 号评审。** 状态：**进行中**——功能与自动化测试完成；GPS 图层绘制开销、拖动延迟与 Navit 对标未测；未在统一 VM 复验；已提交到分支 `codex/member-1/assignment3-open-source`（未推送）。
- 能力：起终点设好后地图左上出现主按钮“导航”（“计算路线”改为次要按钮）：无路线时先规划，成功后自动开始模拟导航。导航中模拟接收机按回放时钟 1 Hz 产生带漂移的定位点，地图以 `map.gps` 半透明模糊圆点显示最近 24 个，最新点带报告精度圈；暂停/到达后仍出点（静止漂移）。按住当前位置图标拖动：吸附到路线最近点、不平移地图、拖动期间暂停自动前进；拖到终点即到达，从终点拖回恢复为暂停中的导航。底部栏按钮改为“开始导航 / 重新导航”。
- 代码/入口：`src/navigation/GpsDriftModel.{h,cpp}`（进入 `p1_navigation`；纯 C++17 + Boost.Geometry `vincenty_direct`，`std::mt19937_64` 固定种子）；`src/ui/map/NavigationSimulation.{h,cpp}` 新增 `nearestTravelledM()`/`seekTo()`，复用 `p1_algorithms_progress`（`DEC-20261201-1-route-progress-01`）与 4 号 `GeoProjector`（`p1_ui` 新增私有链接 `p1_geo_projector`）；`src/ui/map/MapView.cpp`（`MapCanvas::setDragHandle` 与拖动信号、`drawGpsCloud`、`MapPage::navigate/startNavigation/stopNavigation/sampleGps`）；`src/ui/common/Theme.{h,cpp}` 新增 `MapColors::gps`。design.md v1.4。
- 接口与数据约定：未改公共契约（`include/contracts/` 无变化）。GPS 点仅在 UI 内展示，`NavigationSnapshot` 的车辆位置仍是路线真值，二者均为 `SourceKind::Mock` 语义；漂移点不进入 4 号状态机或 3 号 FMM。误差参数默认 σ_b 4 m / τ 60 s / 抖动 1.2 m / 跳点 0.8 次/分（12–35 m，2–6 s），另有 `openSky()`、`urbanCanyon()` 参考档位（经验量级，非设备标定）。每次开始导航用种子 `20261202 + 本页第 N 次`，同一顺序可复现。
- 第 7 节判断：GPS 漂移模型属于模拟/测试数据生成，不是路径规划、地图匹配、偏航判断等关键模块算法，本次未走多方案对比；拖动吸附复用已确认的 `DEC-20261201-1-route-progress-01`，未新选算法。如组员认为需按关键算法处理，请明确后补做。
- 测试：`navigation-simulation` 新增 `nearestRoutePointAndSeek`、`gpsDriftIsDeterministicPerSeed`、`gpsDriftStatisticsAndGeodesicOffset`、`gpsMultipathJumpsAndInvalidInput`（11/11）；`business-workflow` 新增 `mapNavigateGpsAndDrag`（真实 MainWindow：点“导航”→规划→开始、GPS 点出现且距车辆 < 120 m、拖动吸附到 95 m 处、拖过终点到达、拖回恢复暂停、停止后清空）。根 CTest 29/29（`ctest -j4`，offscreen）。本机 Ubuntu 24.04.5 桌面、Qt 6.4.2、GCC 13.3.0，Release，构建 0 警告；截图仅 offscreen，未在真实 Wayland 桌面人工操作。
- Navit：`NAVIT-20261202-1-sim-gps-drift-01`——漂移模型单点中位 326 ns；GPS 图层绘制与拖动延迟未测；Navit 0.5.7 无源码，受阻未测。
- 限制：拖动只沿当前路线，不能拖离路线模拟偏航（偏航需走 4 号连续导航/状态机）；GPS 点未接入算法页的连续 FMM 回放；无隧道失锁/重捕获模型；GPS 点绘制在渲染帧之后，裁剪转向卡时沿用 LinuxRenderer 的卡片几何常量（24, 84, ≤360×116），5 号若改卡片位置需同步。
- 下一步：4、5 号评审；统一 VM 复验与真实桌面人工操作；可选把 `GpsDriftModel` 输出导出为 `FixedTrackLoader` CSV 供 4 号偏航/重算回归；补 GPS 图层绘制计时。
- 记录：`NAVIT-20261202-1-sim-gps-drift-01`、AI 日志 35；不涉及第 7 节关键算法抉择（理由见上）。

### 2026-12-02：模拟导航改为“模拟 GPS → 地图匹配”，拖动可离开道路模拟偏航（1 号跨模块）

- 负责人：1（用户授权的跨模块修改）；地图交互主责 5，模拟定位/导航主责 4，FMM 与重算主责 3。**需提示 3、4、5 号评审。** 状态：**进行中**——功能与自动化测试完成，真实 FMM 全链路通过；交互帧率/拖动延迟与 Navit 对标未测；未在统一 VM 复验；已提交到分支 `codex/member-1/assignment3-open-source`（未推送）。
- 用户要求原文：“我需要的是先根据路线生成模拟GPS点，然后根据这些GPS点进行地图匹配来模拟真实的导航效果。同时，更改鼠标拖动的效果，不要让鼠标只能在路经上拖动，而是可以随处移动来模拟偏航并重新定位的效果。鼠标的拖动重定位也要呈现先模拟GPS点再地图匹配的过程。”
- 能力：模拟车辆的真实位置沿路线行驶（或被鼠标拖到任意处），每个模拟秒生成 1 个漂移 GPS 样本，经 `NavigationWorkflow::startNavigation()` 进入既有连续导航（16 点窗口 FMM/HMM、偏离 > 15 m 且 ≥ 3 s 从匹配点重算、新路线发布）。地图上车辆图标、转向卡、剩余距离均来自匹配位置；匹配轨迹为橙线；真实位置为可拖动的空心圆环。拖动不再吸附路线：拖离道路后 GPS 点随之生成并被匹配，满足偏航规则即重算并显示新路线；松开时拖动期间已重算则沿新路线继续，否则 ≤ 20 m 回到路线、> 20 m 原地等待。暂停 = 车辆停止，GPS 与匹配继续。到达：真值到终点且匹配位置剩余 ≤ 25 m（同 4 号状态机阈值），随后停止连续导航。FMM 不可用时显示真实位置与 GPS 点，状态写明匹配失败原因，不显示车辆图标。
- 代码/入口：新增 `src/navigation/SimulatedGpsLocationSource.{h,cpp}`（`contracts::LocationSource` 实现，`SourceKind::Mock`，由调用方推送真值，内部用 `GpsDriftModel`）；新增 `src/ui/map/SimulatedDrive.{h,cpp}`（真值行驶/拖动、模拟时钟、匹配结果转 `NavigationSnapshot`、重算后换路线）；`NavigationSimulation` 新增 `nearestOnRoute()`/`pointAtTravelled()`/`totalM()`；`MapView.cpp` 改用 `SimulatedDrive`，画布支持多个拖动手柄（车辆图标与真实位置），新增真实位置圆环与图例；design.md v1.5。
- 接口与数据约定：公共契约与 3/4 号连续导航代码（`NavigationWorkflowLive.cpp`、`FmmMapMatcher`）均未修改，只作为调用方使用 `startNavigation(LocationSource*)`、`liveNavigation()`、`navigationMatchUpdated`、`state().route`。样本 `dataVersion = simulated-gps-drift/1`，时间戳为“开始时刻 + 模拟秒”，严格递增；倍速 1/2/4× 同时加快车辆与 GPS 时钟。
- 第 7 节判断：未新选关键算法——地图匹配仍为 3 号 FMM（`DEC-20261101-3-open-source-01`），偏航/重算为既有连续导航规则（`DEC-20261028-4-offroute-reroute-01`），路线最近点为 `DEC-20261201-1-route-progress-01`。“松开 20 m 回到路线”“到达 25 m”是模拟交互参数。第 3 节：不涉及跨组接口。
- 测试：`navigation-simulation` 12/12（新增 `simulatedGpsSourceContract`）；`business-workflow` 的 `mapNavigateGpsAndDrag` 改写（导航按钮→规划→连续导航启动、真值沿路线、暂停后 GPS 继续、拖离道路 55 m 后真值与 GPS 跟随、远离时不回路线、靠近 8 m 松开回到路线、停止清理；无论 FMM 是否安装均可运行，装有 FMM 时另行跑通）；新增 `LiveNavigationTests::simulatedDriveMatchesReroutesAndArrives`（真实 FMM：首个匹配在主路上、拖到平行路 4 模拟秒后重算、松开后沿新路线、4× 到达），CTest 名 `map-simulated-drive-fmm`（仅在配置了 `P1_FMM_EXECUTABLE` 时注册）。根 CTest 29/29（本构建未配置 FMM）；手动设置 FMM 环境变量运行 `p1-live-navigation-tests` 全部 32/32（含 3 号既有回归）。本机 Ubuntu 24.04.5、Qt 6.4.2、GCC 13.3.0，Release，构建 0 警告；截图为 offscreen。
- Navit：`NAVIT-20261202-1-sim-drive-fmm-01`——3 次运行首个匹配约 30 ms/点，拖离后 4 模拟秒发布新路线（计算 131–151 ms），4× 到达约 2.2 s；Navit 无源码，受阻未测。
- 限制：拖动是瞬移，HMM 窗口仍含旧点时，首批新点可能被匹配到最近可达节点（实测偏差约 48 m，单行道逆向一侧约 144 m）；地图视角不跟随车辆；匹配轨迹线按匹配点顺序连线，瞬移时会画出跨越非道路的直线；未实现隧道失锁；用户在算法页停止/回放时地图页模拟导航会随之停止。
- 下一步：3、4、5 号评审；统一 VM 复验（需按 `tools/build-fmm-backend.sh` 准备 FMM）；可选：车辆跟随视角、拖动时按速度上限插值以减轻瞬移对 HMM 的影响、补交互延迟计时。
- 记录：`NAVIT-20261202-1-sim-drive-fmm-01`、AI 日志 36。

### 2026-12-02：导航语音引导——转弯前后、即将到达、行车模式限速（1 号）

- 负责人：1（LinuxVoiceAdapter 与应用框架）；引导文本进入 `NavigationSnapshot::guidance`（4 号契约字段，契约未改）并显示在 5 号转向卡。**需提示 4、5 号评审。** 状态：**进行中**——功能、方案对比与复验完成；真实声卡出声、统一 VM 复验与 Navit 对标未完成；未提交。
- 用户要求原文：“对语音播报进行更改，比如在转弯前提醒怎么转、转弯后提醒前行多少米后怎么转、在终点前播报即将到达终点、在行车模式下若有限速路段，还要播报前方路段限速多少等。”
- 能力：地图页“导航”开始即播“开始导航，全程 X，沿某路行驶 X 后左转”；转弯前 500/200 m 播“前方 X 米左转，进入某路”，50 m 内“前方路口左转”（打断），两次转弯相距 ≤ 120 m 加“随后右转”；转弯后下一转弯尚远时“沿某路行驶 X 米后右转/到达目的地”；剩余 100 m“即将到达目的地”；到达“您已到达目的地，本次导航结束”；偏航“您已偏离路线，正在重新规划”，重算后“已为您重新规划路线……”；行车模式下将进入或已处于 `maxspeed` 路段时“前方路段/当前道路限速 X 公里”。转向卡与播报同源。导航栏新增“播报：开/关”。
- 代码/入口：`src/app/guidance/RouteGuidance.{h,cpp}`（路线标注：RoadModel R*-tree 对回 OSMX 节点 → 有向边 → 道路名/`maxSpeedKmh`；方案 B 机动点；限速区间）、`src/app/guidance/GuidanceAnnouncer.{h,cpp}`（播报调度，纯逻辑）；`SimulatedDrive`（每条路线生成引导计划，匹配位置驱动播报，`announcement` 信号，`navigationRerouteRequested` 播偏航）；`MapView.cpp` 导航栏开关；`MainWindow.cpp` 把播报交给 `VoiceNavigationBridge::announce()`。
- 关键算法抉择：`DEC-20261202-1-guidance-maneuver-01`。组员选 A 纯几何转角、B 路网拓扑+转角试验；合成 7 场景精确率 A 0.18、B 1.00（召回均 5/5）；真实武汉/新加坡各 100 条行车路线，A 有 19.4%/30.4% 的提示落在无岔路弯道，B 为 0.3%/3.0%（均为换路直角）；耗时 A 0.11/0.19 ms、B 0.18/0.49 ms（中位）。组员最终原文“选 B”；A、`P1_GUIDANCE_BACKEND` 开关、试验程序已删除，清理后复验结果与试验一致。试验中对 B 做了三处正确性修正与一处共享提速（节点查找改 R*-tree，每路线 52 → 0.5 ms 以内），详见决策记录。
- 接口与数据约定：公共契约未改；限速只取 OSM `maxspeed`（2 号导入已解析，标准 OSM 与 OSMX 一致），未标注不推测；距离 < 200 m 取整到 10 m，否则 50 m。第 3 节：X06（G6 引导事件）、X09（G10 语音）未交付，本次不接外部组。
- 测试：新增 `navigation-guidance`（`tests/GuidanceTests.cpp` + `tests/GuidanceScenarios.h`：7 场景逐一与期望一致、道路名与限速区间、取整与转角分级、播报完整顺序与紧急标记、近转弯起步；可选 `realRoutesTiming` 需 `P1_GUIDANCE_REAL`）；`mapNavigateGpsAndDrag` 增加开始播报、播报开关、经真实 `VoiceService`（Piper 写 WAV）到达语音桥的断言；`simulatedDriveMatchesReroutesAndArrives`（真实 FMM）断言完整播报序列。根 CTest 30/30；真实 FMM `p1-live-navigation-tests` 32/32。本机 Ubuntu 24.04.5、Qt 6.4.2、GCC 13.3.0，Release，0 警告。
- Navit：`NAVIT-20261202-1-voice-guidance-01`——每路线引导计算武汉中位 0.16 ms、新加坡 0.47 ms；Navit 0.5.7 无源码，受阻未测。
- 限制：本机无声卡，未听实际出声；武汉市区 3 km 内没有 `maxspeed` 标签（湖北全省 278374 条道路中 4454 条有），限速播报主要在新加坡数据上体现；环岛、高速出入口、车道级“靠左/靠右”未单独识别（按转角分级播报）；`NavigationSimulation::updateGuidance()`（5 号既有，折点方位差做法）仍在 5 号自有演示中使用，地图页导航已被方案 B 覆盖；暂停时播报不推进（匹配位置不变）。
- 下一步：4、5 号评审；真机声卡/扬声器试听；统一 VM 复验；取得 Navit 源码后补机动点对标；可考虑环岛与高速出口的专门提示。
- 记录：`DEC-20261202-1-guidance-maneuver-01`（已完成）、`NAVIT-20261202-1-voice-guidance-01`、AI 日志 37；design.md v1.6；`docs/voice-adapter.md` 第 5 节已补充。

### 2026-12-02：修复地图页导航找不到 FMM 导致“偏航后导航失效”（1 号）

- 负责人：1（应用框架与 CMake；重算起点为组员授权修改 3 号实现）。状态：**已完成（本机）**；统一 VM 未复验；未提交。
- 用户反馈原文：“我手动让位置点偏离路线后导航规划就失效了，修复这个问题”（截图状态栏：“地图匹配未成功：FMM 后端失败 · FMM 或 ubodt_gen 不可用 · 自动恢复次数已用完”）。
- 根因：正在运行的 `build/p1-navigation` 环境中没有 `P1_FMM_EXECUTABLE`/`P1_UBODT_EXECUTABLE`，程序旁无 `../libexec`，`PATH` 中也没有 FMM，所以从导航开始就无法地图匹配（截图中没有车辆图标与橙色匹配轨迹）；偏航重算依赖匹配，拖离路线后自然无法重算。拖动本身不是原因。
- 修复：`NavigationWorkflow::matchingBackend()`/`matchingBackendProblem()`（公开）按 环境变量 → `../libexec` → 构建时 `P1_FMM_BACKEND_DIR` → `PATH` 查找；新 CMake 缓存变量 `P1_FMM_BACKEND_DIR`（未设时取 `P1_FMM_EXECUTABLE` 所在目录；只设 `P1_FMM_EXECUTABLE` 会同时要求 3 号官方样例路径，故另设变量）。本机 `build/` 已用 `-DP1_FMM_BACKEND_DIR=/home/abt/fmm-backend/bin` 重新配置。找不到时 `SimulatedDrive` 开始即提示（导航栏“无法地图匹配：未找到 FMM 程序”，地图提示给出构建与配置方法），不再等三次准备失败。同时“您已偏离路线，正在重新规划”每次偏航只播一次（被拒绝的重算尝试不再重复播报）。README 与 `FMM_INTEGRATION.md` 已补配置说明。
- 测试：新增 `matchingBackendLookup`（错误路径时报告缺少 fmm/ubodt_gen 与配置方法、模拟导航立即显示；配置了目录时找得到），已入 `business-workflow`；新增可选真实验收 `realDriveReroute`（`P1_REAL_MAP_CACHE`=湖北缓存，**不设 P1_FMM_* 环境变量**，靠应用自身查找）：徐东一带 2.1 km 行车路线，UBODT 准备 0.3–0.6 s，首批定位匹配在路线上，拖离路线约 150 m 后重算成功，松开后沿新路线 4× 行驶到达，全程播报正常。根 CTest 30/30；真实 FMM `p1-live-navigation-tests` 32/32。
- 同日后续（组员 1 原文“改重算起点”，修改 3 号 `NavigationWorkflowLive.cpp`，**需 3 号评审**）：重算新路线改为“车辆当前匹配的有向边 + 从该边终点出发的 A*”（`forwardPlan()` / `planFromNode()`，失败回退原做法），阈值与拒绝规则不变。真实湖北：拖离路线后 4 个模拟秒重算生效、0 次拒绝（原 54 s、5 次）；新增 `rerouteStartsOnCurrentEdge`（旧规则下失败、新规则通过）；`p1-live-navigation-tests` 33/33，根 CTest 30/30。记录见 `DEC-20261028-4-offroute-reroute-01` 补充。下条为修复前的诊断，保留备查。
- 发现的遗留问题（已于同日修复，见上条）：拖住车辆静止时重算要约 54 个模拟秒才生效（5 次“当前位置无法正向接入重算路线”，每次 10 s 冷却）。临时诊断（未提交）确认原因不是“后退 > 1 m”门槛：5 次被拒时新路线的接入前缀为空——重算起点取匹配点最近的路网节点（`planOnSnapshot` → `snap`），而静止车辆的 GPS 抖动使 HMM 匹配方向在同一路段的正反两条有向边（552/553）间翻转；新路线从车辆身后的节点出发或需要掉头时，`describeEntry()` 找不到“沿当前有向边向前接入”的方式而拒绝。匹配方向恰好与新路线一致时才经入边分支接入。行驶中的车辆方向稳定，不受影响。
- 限制：`cmake --install` 未打包 FMM 程序与 `libFMMLIB.so`（其 RUNPATH 指向构建前缀），分发包仍需按 README 配置或随包放入 `libexec`。
- 记录：AI 日志 38。

### 2026-12-03：默认工作区域改为按道路实际分布取中心（1 号跨模块）

- 负责人：1 号（数据导入契约与实现属 2 号，地图菜单属 5 号；用户明确要求的跨模块修改，需 2、5 号评审）。
- 问题：新加坡 `singapore.osm.pbf` 的文件头范围为纬度 −6.12 ~ 34.97、经度 80.62 ~ 140.67，远处航线/边界把范围拉大并包含武汉演示点。导入后自动加载与地图菜单加载按“武汉点或范围中心”取 1 km 区域，结果区域内 0 条道路，报“区域内没有道路，请调整中心或半径”。道路实际在纬度 1.15 ~ 1.49、经度 103.58 ~ 104.10。
- 能力：自动加载依次尝试候选中心（地图菜单：当前视图中心 → 武汉演示点；导入完成：武汉演示点，均须在文件头范围内），某候选区域内有道路即采用；都没有时改用道路分布中心，状态栏显示“中心取自道路分布 纬度, 经度”。算法实验页“加载真实地图”仍严格使用用户填写的中心与半径。OSMX 加载整个已裁剪路网，不受影响。
- 代码/入口：公共契约 `ImportedDataset::roadCenter()`（`include/contracts/ImportedDataset.h`，实现在 `src/data/import/ImportedRoads.cpp`）：道路外框中心按纬度、经度分别取中位数，再移到最近一条短道路（外框 ≤ 0.01°，没有则任意道路）上离中位点最近的节点，因此 0.2 km 以上的区域一定含这条道路；没有道路时返回空；支持取消。`NavigationWorkflow::loadNearRoads()`；`load()` 与之共用 `loadRoads()`，显式中心行为不变。调用点：`MainWindow.cpp` 导入完成处理、`MapView.cpp` 数据集菜单。
- 测试：`data-import` 新增 `roadCenterFollowsRoads`（文件头范围被拉大到海上、0.2 km 区域含道路、取消、无道路返回空）；`business-workflow` 新增 `defaultAreaFollowsRoads`（候选点无路时回退到道路中心；显式 `load()` 仍报错）。根 CTest 30/30（offscreen）。本机真实缓存只读实测（各 3 次）：新加坡中心 1.34267, 103.82946，1 km 区域 843 条道路；湖北道路中心 30.65527, 113.29120，1 km 区域 46 条（湖北实际仍先用武汉点）；`roadCenter()` 热缓存约 280–290 ms、首次 586/786 ms，在工作线程执行。
- 限制：未在真实桌面上手动导入新加坡并点地图菜单验证；中位数中心对多块分离的数据（如几座城市）只落在其中一块的道路上；中心不持久化，每次自动加载都会重新计算。
- Navit 对标：不适用。Navit 启动时的地图中心来自 navit.xml 的 `center` 配置或上次保存的位置，没有“按已导入数据选默认区域”的对应能力（未在本机 Navit 源码中逐项核查）；`roadCenter()` 本身耗时已如上实测。
- 记录：AI 日志 39；未提交。

### 2026-12-03：稠密路网上偏离后不重算——连续匹配 UBODT 过大（1 号，影响 3 号）

- 负责人：1；FMM 连续匹配主责 3。**需提示 3 号评审。** 状态：**已完成（本机）**；统一 VM 未复验；未提交。
- 用户反馈原文：“当我使当前位置点偏离之后一直没有规划出新的路线”（新加坡 Toa Payoh 截图：只有真实位置圆环与 GPS 点，没有匹配车辆）。
- 根因：连续导航与批量匹配共用 UBODT 阈值 2000 m。新加坡稠密路网上表 975 MB、生成约 70 s，`fmm` 每个定位点重载该表，单次 11 s，超过 1 Hz 定位与 10 s 超时，所有匹配结果超时或作废，因此不会判偏航、不会重算。武汉路网稀疏，之前未暴露。
- 修复：连续导航阈值改为 300 m（`LiveNavigationOptions::ubodtDeltaM`，阈值参数贯穿 `prepareMatchingNetwork`/`generateUbodt`/`sealMatchingAssets`，批量匹配默认仍 2000 m）；`SimulatedDrive` 倍速播放时每真实秒只发 1 个定位点（间隔 ≤ 4 s）；同一限速在不足 300 m 的中断后继续时不重复播报。实测各阈值/格式对比见 `DEC-20261028-4-offroute-reroute-01` 补充 2。
- 测试：`realDriveReroute` 改为武汉 + 新加坡两组数据（`P1_REAL_MAP_CACHE`、`P1_REAL_MAP_CACHE_SINGAPORE`），断言准备 < 30 s、单点匹配 < 1 s、拖离后首次重算即接入并到达：新加坡 UBODT 0.21 s、单点 112 ms、4 个模拟秒重算；武汉 28 ms / 22 ms。新增 `speedLimitNotRepeated`。`p1-live-navigation-tests` 33/33；根 CTest 30/30。
- 限制：拖动瞬移且路网距离超过 300 m 时，包含跳变的匹配窗口可能短暂无匹配；FMM 仍每点重载 UBODT（常驻进程需改 3 号匹配器）；二进制 UBODT 更快但需改写 3 号的资源封存校验，未做。
- 其他：工作区中 `include/contracts/ImportedDataset.h`、`src/data/import/ImportedRoads.cpp`、`src/data/import/tests/ImportTests.cpp` 有他人（非本次）未提交修改，未触碰。
- 记录：AI 日志 38（合并）。

### 2026-12-03：连续地图匹配高密度路网错路（1 号授权，主责 3 号）

- 负责人：1（跨模块：地图匹配 3 号；偏航判定 4 号，阈值未改；车辆显示 5 号/1 号地图页）。状态：**已完成**（功能与回归已验证；Navit 对标受阻）。
- 问题：用户截图（新加坡 Thomson Road/惠德里路）中匹配轨迹落到平行道路后折返。原因：FMM 候选 8 条两点有向边不足；gps_error 50 m 远大于实际漂移，平行路发射概率几乎相同；窗口末点无后续观测且窗口间不连续；不看行驶方向。
- 能力：方案 B——每窗 gps_error 按定位报告精度自适应（5–30 m）、radius = 6σ（60–200 m）、48 候选、`--reverse_tolerance 0.5`；匹配后稳定层 `applyRouteSnap()`（导航路线 2.5σ 门限且 σ ≥ 8 m 内且拟合不差于 HMM 道路 σ 时吸附路线；反向行驶不吸附；沿线不回退；离开路线需连续两次否决或超出门限）。
- 代码：`src/algorithms/progress/RouteSnapPrior.{h,cpp}`（新增）、`progress/RouteProgress.*`（最近点与方向）、`fmm/FmmClient.*`（`reverseTolerance`、`FmmWindowParameters`）、`qt/FmmMapMatcher.*`（精度窗口、`FmmAdaptiveError`、`setRouteSnap`）、`src/app/NavigationWorkflow.h`（`LiveNavigationOptions::matching`）、`NavigationWorkflowLive.cpp`（传精度、开启 B）。公共 `MapMatcher` 契约未改。
- 测试：新增 `adaptiveMatchError`、`routeSnapPrior`，`routeGeometry` 增加断言（进入 `member3-live-geometry`）。根 CTest 30/30；真实 FMM `p1-live-navigation-tests` 35/35；`realDriveReroute` 武汉 + 新加坡 2/2（拖离后 4 个模拟秒重算并到达）。新加坡 7 条路线 × 2 档模拟漂移 × 2 种子：错路率 7.17% → 2.64%，截图区域 thomson-s2n 13.45% → 5.49%，跳变 284 → 120，误重算 14 → 10；每点耗时、峰值内存（约 84 MiB）不变。
- 清理后发现并修正：自适应 σ 为 5 m 时稳定层门限 12.5 m 低于偏航阈值 15 m，武汉用例匹配点漏出到 15.9 m；稳定层改用 σ ≥ 8 m 后复测。
- 未实现/限制：漂移为模拟模型（报告精度由模型给出），未用真实 GNSS 轨迹验证；剩余错误主要是 2–6 s 的多路径跳点（偏离 17–50 m）；未测斜向拐入支路时的偏航最坏延迟；fmm 每点重载 UBODT 的耗时（约 260 ms/点）未改；批量 CSV/轨迹点匹配仍用原参数。
- 下一步：3 号评审稳定层与参数；4 号确认偏航判定时延可接受；有真实 GeoClue2 轨迹后复测；取得 Navit 源码后补对标。
- 记录：`DEC-20261203-1-map-matching-01`、`NAVIT-20261203-1-map-matching-01`、AI 日志 40。

### 2026-12-03：地图页接入真实定位（GeoClue2）（1 号跨模块，主责 4 号）

- 负责人：1（LocationAdapter/GeoClue2 属 4 号；地图页属 1/5 号）。状态：**进行中**（接入与失败路径已验证；真实位置未取得，待开启定位服务或在统一 VM/真机复测）。
- 能力：地图页底部导航栏新增“定位来源”（模拟定位 / 真实定位（GeoClue2））。真实定位时 `SimulatedDrive::startReal(source)` 把 `pal::GeoClue2LocationSource` 交给 `NavigationWorkflow::startNavigation()`，后续 FMM 匹配（方案 B，使用 GeoClue2 报告精度）、偏航重算、引导播报与模拟相同；无模拟真值、不可拖动、无暂停/倍速；到达以匹配位置剩余 ≤ 25 m 判定；快照标 `SourceKind::Real`；状态文字区分启动中/权限拒绝/服务不可用/等待首个定位/无信号/距路线过远/导航中及精度。
- 修正 4 号适配器缺陷：`GeoClue2LocationSource::stillCurrent()` 要求 `clientPath_` 非空，而 GetClient 回调在检查后才赋值，所有回复被丢弃、从不调用 Start，必然 10 s 超时；`stop()` 后回调也未失效。改为各 D-Bus 调用记录发起时会话号，判定“会话一致且未停止”；`stop()` 清空客户端路径并停启动计时器。公共契约未改。
- 代码：`src/ui/map/SimulatedDrive.{h,cpp}`、`src/ui/map/MapView.cpp`、`CMakeLists.txt`（`p1_pal_location` 存在时链接并定义 `P1_GEOCLUE2_AVAILABLE`）、`src/pal/linux/location/GeoClue2LocationSource.{h,cpp}`（4 号）。
- 测试：`LiveNavigationTests::realLocationDrive`（测试定位源走真实 FMM：匹配、Real 来源、暂停/拖动无效、到达、远离路线与权限拒绝提示、之后模拟仍可用；进入 `map-simulated-drive-fmm`）；`BusinessTests::mapRealLocationSelector`（真实 GeoClue2：选择器/来源标签/暂停倍速隐藏，10 s 内给出明确状态且不得是启动超时；进入 `business-workflow`）。根 CTest 30/30，真实 FMM `p1-live-navigation-tests` 36/36；`p1-location-geoclue2-tests` 5/5，耗时 20.7 s → 0.34 s。本机实测：“定位权限被拒绝”（GNOME 定位服务关闭，AccessDenied）。
- 未实现/限制：未取得真实位置，精度与首次定位时间未测；GeoClue2 在无 GPS 的桌面/虚拟机只能用 WiFi/IP 定位，精度可能为几十米到几公里，不足以做车道级匹配；当前位置不在已加载地图内时只提示距离，不自动加载该区域；未安装 `.desktop` 时 GNOME agent 的授权表现未验证。
- Navit：`NAVIT-20261203-1-real-location-01`（0.5.7 无 GeoClue2 插件，不适用；真实定位驱动导航受阻）。
- 下一步：4 号评审适配器修正并在统一 VM 开启定位服务复测；需要时增加“加载当前位置附近地图”。
- 日志：AI 日志 41。

### 2026-12-03：地图右下角“定位到我的位置”（1 号跨模块，主责 4/5 号）

- 负责人：1（定位属 4 号，地图交互/绘制属 5 号）。状态：**已完成**（本机：GeoClue2 被拒 → IP 定位成功；系统定位成功路径仅以测试源验证）。
- 用户需求原文：“在地图界面右下角添加一个图标，点击后定位到当前用户的位置，虚拟机没有GPS权限就使用IP定位”。
- 能力：`app::CurrentLocation`（`src/app/location/`）一次性定位：GeoClue2（被拒/不可用/12 s 无位置即放弃）→ IP 定位（默认 `https://ipapi.co/json/`，失败再 `https://ipinfo.io/json`，各 8 s；`P1_IP_LOCATION_URL` 可替换为自建/本地服务）；解析 `latitude/longitude`、`loc`、`lat/lon` 三种格式。地图页右下 42 px 准星按钮（`locateMeButton`），结果居中（保持缩放）；系统定位显示 `map.position` 圆点 + 精度圈；IP 定位（城市级）按用户要求不显示范围，直接设为路线起点（导航中只居中不改起点）；提示说明方式与系统定位失败原因；新增地图色 `MapColors::position`（design.md `map.position`）。
- 依赖：新增 Qt6::Network（Qt 6.4.2，OpenSSL TLS 后端）；p1_ui 私有链接。
- 隐私：IP 定位把本机公网 IP 发给所选服务；坐标只用于本次显示，不写日志/文件。离线环境下 IP 定位失败并给出原因。
- 测试：`map-current-location`（`currentLocationResponses`、`currentLocationFallback`：三种响应格式与错误、被拒 → 第一个服务失败 → 第二个成功、系统先返回则不查 IP、超时 + 全部失败的合并原因、无系统源、取消；本地 file:// JSON，不联网）；`business-workflow` 新增 `mapLocateMe`（按钮位置、未加载地图提示、居中、IP 结果设为起点且终点保留）。根 CTest 31/31，真实 FMM 38/38，business 21 通过 / 0 失败（5 项需真实数据的用例按设计跳过）。本机真实网络：GeoClue2 被拒后 ipapi.co 约 1.08 s 定位成功；ipinfo.io 格式经 curl 核查。
- 未实现/限制：IP 定位为城市级（误差可达数公里至数十公里），名义精度 5 km 不是实测；第三方服务有免费额度限制、可能变更或被网络屏蔽；当前位置不在已导入地图内时只居中显示，不自动加载该地区；系统定位成功的真实路径未在本机验证（定位服务关闭）。
- Navit：`NAVIT-20261203-1-locate-me-01`（不适用）。
- 日志：AI 日志 42。

### 2026-12-03：修复车辆图标缺失；定位位置改用蓝色位置图标（1 号跨模块，影响 3/4 号）

- 问题（用户截图，新加坡 CBD）：模拟导航中橙色匹配轨迹在增长，但没有车辆图标。
- 根因：`NavigationWorkflowLive::matched()` 只在结果属于“最新定位点”时更新 `state.match` 并发 `navigationMatchUpdated`；而轨迹 `state_.matched` 对每个有效结果都追加。FMM 单次耗时超过定位间隔（1 s）时，每个结果返回时都已有更新的定位点，因此永远不是“最新”，`SimulatedDrive` 收不到匹配位置，快照为空、不画车辆。本机 CBD 实测单次约 235 ms 未触发；在更大加载区域、更慢的机器或倍速下会触发。用 1.3 s 延迟的 FMM 包装脚本稳定复现（轨迹 6 点、无车辆，停在“等待首次地图匹配”）。
- 修复：新增显示专用 `LiveNavigationState::displayMatch` 与信号 `navigationPositionUpdated`（每个有效结果，含已被新定位点取代的）；`SimulatedDrive` 跟随它更新车辆位置（序号只增不减）。`state.match`、偏航判定与重算仍只用最新定位点的结果——3 号 `gapAndStaleRegression`（不得发布过期结果）保持通过。首次尝试直接放宽发布条件导致该用例失败，已撤回。
- 图标：“定位到我的位置”结果改用与车辆相同形状的位置图标（光晕 + 白边圆 + 箭头），颜色 `map.position` 蓝；IP 定位设为起点时起点画该图标而非绿色“A”，右键另选起点恢复“A”；系统定位仍带精度圈。
- 代码：`src/app/NavigationWorkflow.h`、`NavigationWorkflowLive.cpp`（3 号实现，新增显示通道）、`src/ui/map/SimulatedDrive.cpp`、`src/ui/map/MapView.cpp`。
- 测试：新增 `LiveNavigationTests::slowMatchingStillShowsVehicle`（1.3 s 延迟 FMM，实时 1 Hz：车辆出现并跟随；`match` 仍不超前于 `displayMatch`；进入 `map-simulated-drive-fmm`，修复前失败）；`mapLocateMe` 增加起点画为位置图标、另选起点恢复的断言。根 CTest 31/31，真实 FMM 39/39，business 21 通过 / 0 失败（5 项真实数据用例按设计跳过）；真实数据 `realTrackMatching`、`realDriveReroute`（武汉 + 新加坡）5/5 通过。注：`realTrackMatching` 6 次批量匹配每次约 66–68 s（2026-11-27 记录为约 47 s；批量匹配路径本次未改），合计超过 Qt 默认 5 分钟函数超时，需设 `QTEST_FUNCTION_TIMEOUT=1200000` 运行。
- 已知问题（同日已修，见下条“拖动停住”记录）：拖动到离路线约 20–25 m 处松开会一直“等待偏航重算”。仍存在：FMM 慢于定位间隔时偏航重算仍等待最新定位点（3 号设计），会推迟或无法触发。
- 日志：AI 日志 43。

### 2026-12-03：修复模拟导航拖离路线后停住（1 号）

- 问题：拖动真实位置到离路线 20–25 m 处松开，模拟器按“离路线 > 20 m 原地等待偏航重算”停住；但地图匹配稳定层（`DEC-20261203-1-map-matching-01` 方案 B，门限 ≥ 20 m）——或附近只有这一条路时 FMM 本身——仍把匹配点放在路线上，偏航（> 15 m 持续 3 s）永不触发，车辆永久停住。新加坡 CBD 与合成网格均复现（30 s 内不恢复，匹配距离 0 m）。
- 修复（`src/ui/map/SimulatedDrive.{h,cpp}`）：松开后处于等待状态时，若地图匹配连续 `kSettleOnRouteFixes` = 4 次判定在路线上（≤ 15 m 且无重算进行中，长于 3 s 偏航确认窗口），车辆回到路线上离松开点最近处继续行驶；匹配位置偏离 > 15 m 时计数清零，仍按原规则等待重算。拖动开始、开始导航时清零；真实定位模式不适用。未改匹配稳定层与偏航阈值。
- 测试：新增 `LiveNavigationTests::dragJustOffRouteResumes`（合成网格，拖到路线北 22 m：修复前 30 s 不恢复，修复后 4 s 回到路线并到达；进入 `map-simulated-drive-fmm`）。新加坡 CBD 临时程序三种拖动：原停住场景 6 s 恢复、小幅拖动立即回线、约 180 m 拖动照常偏航重算，均到达。根 CTest 31/31，真实 FMM 40/40，business 相关 7/7（含武汉/新加坡 `realDriveReroute`）。
- 日志：AI 日志 43（同一任务合并）。
### 2026-12-01：GeoClue2 三处解析缺陷修复（第三方分析核实项）

- 负责人：4。状态：**已完成（分支待推送）**。来源：用户提供第三方分析长文（8 条），逐条源码核对全部属实后，按其建议的补做顺序先修 4 号可独立完成的三处。
- 修复内容（提交 `47e5956`，分支 `codex/member-4/fix-geoclue2-parsing`，基于 main@84beb02，`GeoClue2LocationSource.{h,cpp}` 与 `tests/GeoClue2Tests.cpp`）：
  - **Timestamp**：GetAll 对 D-Bus 结构体 (tt) 返回 `QDBusArgument`，原 `.toList()` 恒为空表 → 真实路径时间戳永远退化为墙钟（影响偏航计时与到达判定的样本时刻口径）。新增纯函数 `parseGeoClue2Timestamp()`：`QDBusArgument` 手工拆包与 `QVariantList` 兼容形态都支持；缺失/形态不符仍退化墙钟。
  - **Altitude**：GeoClue2 约定未知时为 `-DBL_MAX`，原 `altitude != 0.0` 判断会把"海拔恰 0 m"与"未知"都当有效，且结果误写进 `verticalAccuracyM`（GeoClue2 无垂直精度字段）。改为命中时写 `coordinate.altitudeM`，`verticalAccuracyM` 保持空（契约允许缺省）。
  - **DesktopId**：默认值经 `defaultGeoClue2DesktopId()` 按环境解析——存在 `/.flatpak-info`（Flatpak 沙箱）为 `cn.p1.Navigation`（与 1 号 flatpak 清单 app-id 一致），原生安装仍为 `p1-navigation`（与已装 `p1-navigation.desktop` / geoclue 授权一致）。
- 测试：`GeoClue2Tests` 新增 `timestampParsing`（list/缺失/形态不符/空指针 6 组断言）；QDBusArgument 分支为反序列化只读，无法单测凭空构造，由真机联调覆盖（试错记录见 ai_log 对话 44）。
- 验证：虚拟机全新克隆 main@84beb02 + 修复提交，构建 0 错误 0 警告，全量 CTest **26/26**（含 navigation-geoclue2）。证据：VM `/tmp/m4fix-bld4.log`、`/tmp/m4fix-ct2.log`。
- 未修复（如实，需协作/排期）：状态机接 `NavigationWorkflow` + UI 导航控制（需 1/5 号）；偏航判定接 3 号 FMM；~~转向引导生成~~（→ 2026-12-02 已完成，见下节）；DEC 确认原文补录与 ai_log"我的理解"待填。
- 记录：ai_log 对话 44（含 8 条分析核对结论、PR #18 合入、VM 黑屏修复）；决策无新增。

### 2026-12-02：4 号转向引导生成（开源算法落点，方案 B）

- 负责人：4。状态：**已完成**（`DEC-20261202-4-guidance-01`；组长负责集成与优化，4 号按任务书独立推进份内工作）。
- 能力：路线折线 → 转向引导指令串。`GuidanceGenerator` 纯函数按相邻段方位角变化分档映射契约 `GuidanceKind`（<10° 直行不提示 / 10–20° 继续直行 / 20–45° 微转 / 45–120° 转向 / 120–160° 急转 / ≥160° 掉头，阈值可注入）；段长 Boost.Geometry haversine（R=6371008.8，与 1 号 roadmodel 同库同口径）；短段并段守卫、非法输入拒绝。`GuidanceRoutePlanner` 装饰器可包装任意 `RoutePlanner`（含 3 号未来真实规划器），规划回流时注入真实引导替换 stub"出发/到达"占位（QMutex 保护折线）；`NavigationSession::startSimulated(request, 折线)` 重载一条 WGS84 折线同时驱动回放轨迹与真实引导。
- 测试：新增 `navigation-guidance` 11 例（分档/镜像/沿程距离手算交叉验证 haversine/短段并段/阈值注入/确定性/非法拒绝/会话全链路）。
- 验证：虚拟机统一构建 0 错误、4 号零警告（3 条既有警告为 2 号/5 号模块）；全量 CTest **29/29**（新增 11 例 477 ms，原 28 项无回归）。
- 开源与许可边界：Boost.Geometry BSL-1.0（未改源码）；分档思路参考 OSRM（BSD-2）/Valhalla（MIT）公开口径，未复制代码；GPL-2 的 Navit 仅参考思路不复制代码。偏离量归 3 号给出（契约第 6.1/第 8 节），4 号不自算。
- 已知边界：环岛与靠左/靠右车道提示需路网属性输入，折线输入不适用；路线折线由 1 号集成时喂入（接口已备）。
- 记录：ai_log 对话 45；决策 `DEC-20261202-4-guidance-01`。

### 2026-12-02：4 号第三方核对四项修复 + 记录补录（X06/阈值确认原文）

- 负责人：4。状态：**已完成（分支 `codex/member-4/assignment3-fixes`，待推送）**。来源：用户提供第三方核对长文，逐条在源码核实——四项代码问题全部属实，均已修复并补测试。
- 修复内容（提交 `eac0e54`，基于 main@269d81a）：
  - **`usePlanner()` 二次接入崩溃**（#20 引入）：会话构造即 `attachPlanner` 默认规划器，桥的 `Q_ASSERT(planner_ == nullptr)` 使 `usePlanner()` Debug 必崩（退出码 134）；Release 下旧规划器泄漏且新旧同时收请求。修复：`AsyncPlannerBridge::attachPlanner` 改**替换语义**（控制器接线移至构造时一次；旧规划器断开连接后确定性回收）；`NavigationSession::usePlanner` 替换后置空 `defaultPlanner_`（折线重载如实返回 0）。回归测试 `plannerReplacement`（含替换后仅新规划器收请求、二次替换）。
  - **路口短段转向漏报**：原"短段守卫"是直接跳过顶点（注释与 DEC 写的是并段，实现不符）——拐角带 1.5 m 短段时两个相邻顶点都被跳过，右转整体消失。修复：**真并段**（短段连接的连续顶点归簇；入/出方位取簇边界长段方位；机动点距离取簇入口累计弧长）；无短段时行为与原逐顶点判定一致。测试 `shortSegmentMergedNotSkipped` / `shortSegmentStraightStaysSilent`。
  - **引导折线陈旧注入**：折线设置后永不清除，偏航重算/新开程仍按旧折线注入（与新路线错配、距离从旧起点算）。修复：折线**一次性注入**（首次 routeReady 消费即失效）+ `start()`/`startSimulated(request, track)` 开程前清除残留折线。测试 `decoratorPolylineIsOneShot`。
  - **模拟轨迹三处小问题**：每帧补 `speedMps`/`bearingDeg`（供 5 号仪表盘）；帧时间戳改弧长/速度折算（末帧间隔随剩余距离缩短）；累计弧长改 Boost.Geometry haversine（新增 `SphericalGeometry.{h,cpp}` 统一入口，与引导生成同口径，去掉自写等距圆柱投影，`RouteTrackOptions::metresPerDegLat` 移除）。
- 测试：`navigation-session` 7 场景（+1）、`navigation-guidance` 13 例（+2，原短段用例改写为并段语义）、`navigation-route-track` 6 例（时间戳/速度/方向断言重写）。
- 验证：VM 构建 0 错误、4 号零警告；全量 CTest 首跑 28/29（唯一失败为 1 号 voice-adapter 冷启动抖动，单独复跑 48.11 s 通过，非本次改动），导航相关全部通过。
- 记录补录（本轮一并）：`DEC-20261126-4-state-machine-01` 阈值确认原文"1确认"；新增 `DEC-20261202-4-x06-01`（X06 第 3 次方案 B 本组实现）；`DEC-20261202-4-guidance-01` 补实现确认原文"忽略+做 B"与修订记录；ai_log 对话 29/44/45"我的理解"移出引用块（格式合规，内容仍待用户填写）；本节与 ai_log 对话 46。
- 不是 4 号的（如实）：会话接入应用（`src/app`/`src/ui` 零引用，归 1/5 号）、偏离距离来源（3 号 `MapMatchResult` 两字段）——记录为待联调。

### 2026-12-02：4 号核对三问题修复——进度表、Navit 报告证据、基准入库

- 负责人：4。状态：**已完成**。来源：第三方核对三项（进度表未更新、Navit 报告缺原始数据且基线与结果对不上、第 2 次基准分支未推送），逐项核实属实后修复。
- ①进度表 4 号行补 12-02 交付摘要（PR #19–#26，全量 CTest 29 项，缺口更新为：GeoClue2 真机/G6 联调第 4 次、会话接应用归 1/5 号、偏离量归 3 号）。
- ②`NAVIT-20261202-4-navigation-engine-01` 在 main `d1e4f80` 复测修正（基线/结果统一，附修订说明）：全新构建 0 错误、4 号零警告；全量 CTest 29/29（288.59 s）；demo 3 次墙钟 0.72/0.72/0.73 s、RSS 11,316/11,332/11,348 KB。原始数据落 `docs/benchmarks/navit/NAVIT-20261202-4-navigation-engine-01/`（environment/run×3/ctest/sha256）。受阻报告 `NAVIT-20261101-4-planner-bridge-01` 补复现命令与"日志当时未留存，如实登记不回填"说明。
- ③`assignment2-bench`（`e0c2626`，2026-11-23 完成未推送）经 **PR #26** 合入 main：`p1_algorithms_route_bench`（Boost 同图 5 算法对比，交叉验证）。VM 实测入 `docs/benchmarks/route-algorithm-bench/`（`run-20261202.json`），决策入 `DEC-20261202-4-route-bench-01`，ai_log 对话 47。

### 2026-12-03：4 号方案 B 落地 + GeoClue2 真实取位 + 二次修复/再修（偏航、沿程、引导展示）

- 负责人：4。状态：**已完成**（`DEC-20261203-4-plan-b-deviation-01/02/03`；PR #28–#31 合入 main，`f95f614` 前指向再修分支）。
- ①**方案 B 偏离量/沿程来源落地**（PR #28/#29）：`RouteDeviationCalculator`（Boost.Geometry cross_track，R=6371008.8 与 1 号 roadmodel 同口径）算点到路线折线距离；`NavigationSession` 内置该源自动应答 `mapMatchRequested`；`sphericalBearingDeg` 手写 atan2 换 Boost azimuth 算法、`GeoProjector` 等距圆柱换 tmerc。VM 全量 CTest 30/30。
- ②**GeoClue2 真实取位成功路径**（PR #30）：geoclue 2.7 静态源（`/etc/geolocation`）走通 Active+首个样本（geoclue 手册公开示例坐标，非真实位置）；补门控测试 `staticSourceRealFix`（含真实 `(tt)` Timestamp 报文，补上 `QDBusArgument` 分支无法单测的缺口）。文档 `docs/location-adapter.md` 第 6 节。
- ③**二次修复**（PR #31）：内置源补填 `alongRouteDistanceM`（此前只有横向偏离，真实流程到不了"到达"、剩余距离与转向提示不更新）；重算后合成"偏航点→回连垂足→原路线剩余"回连折线（此前每趟仅检测一次偏航）。
- ④**再修**（本轮，待推送）：重算剩余距离按折线弧长（回连折线合成提前到 `RerouteRequested` 时交给装饰器，中文引导+弧长 totalDistanceM，避免拐弯路线提前判到达）；快照 `guidance` 放下一条未执行 + 距离实时换算（契约第 113 行相对距离口径）。补 L 形偏航后到达测试。
- 验证：VM 构建 0 错误 0 警告；全量 CTest **30/30**（再修后 259.26s）。
- 边界（如实）：判定逻辑（15m/3s 阈值、去重）零改动；偏离量/沿程最终归属仍为 3 号方案 A 接口（3 号确认原文待补）；会话接应用页面归 1/5 号、语音桥接真实状态机未做、端到端录屏未做。

- ⑤**guidanceUpdated 信号与快照一致**（`DEC-20261203-4-guidance-signal-01`）：`guidanceIndex_` 语义改"下一个要执行的动作点"、推进改"达到当前动作点即前进"；信号发"下一条提示 + 相对距离"，与快照一致（此前信号发刚走过的那条、距离从起点算，语音播晚且错）。提前播报时机（200m/50m）待与 1 号对齐。

### 2026-12-17：5 号第四次作业——渲染性能、内存、UI 与 Linux 证据

- 负责人：5。状态：**进行中**（代码与采集工具完成，统一 Ubuntu 性能实测待执行）。
- Navit 源码基线：`a27e0abef3a317d706ddee52779d114beb3cd377`；读取 `graphics.h`、`graphics.c`、`graphics/qt5/graphics_qt5.cpp`、`QNavitWidget.cpp`。仅参考 `graphics_methods`、显示列表、`draw_mode(begin/end)` 和 Qt 绘制映射，不复制 GPL v2 源码。
- 实现：LinuxRenderer 用排序索引生成瓦片/路线/标记显示顺序，避免重复复制载荷容器；跳过完全位于画布外的瓦片、路线和标记；导航卡支持明暗主题；`RenderStats` 增加帧/底图字节；MapView 公开隐藏诊断属性供自动化采集；基准输出 P50/P95、等效 FPS、图像内存与 Linux `VmHWM`；新增 `tools/capture-linux-final.sh` 生成 Qt 页面、地图/导航截图并可选 `ffmpeg` 录屏。
- 本机冒烟：Windows 11 / Qt 6.12.0 / MinGW GCC 13.1.0 Release 临时独立工程编译当前 `p1_renderer` 源码、测试和基准成功；6 个渲染测试函数退出码 0；两种模式分进程基准可输出 JSON。它不包含 Linux `VmHWM`，不作为统一环境或性能结论。
- 文档与对标：`docs/assignment-4-renderer-final.md`、`docs/benchmarks/navit/NAVIT-20261217-5-renderer-final-01.md` 与 Windows 冒烟 JSON 已记录。实际性能/内存必须在统一 Ubuntu 24.04 / Qt 6.4.2 Release 环境运行后补入 Navit 同场景对比，不以 Windows 或推测值替代。

### 2026-12-04：3 号第四次作业 FMM 资源管理与性能优化

- 用户已选 C，Stage 05 技术候选通过独立审核（PASS WITH NOTES）。匹配资产由有界持久缓存管理，真实 CLI 处理批量，真实 Worker 处理连续窗口；退出回收由应用及 Guard 分责。A*、FMM/HMM 核心、导航参数、稳定层和 G6 接口沿用主线。
- 构建和运维入口见 [FMM 接入说明](src/algorithms/FMM_INTEGRATION.md)，决策 `DEC-20261204-3-fmm-stage04c`。定向压力和回归结论见 [3 号交付实测](docs/verification/member3-fmm-release.md)，完整记录留在本地项目归档。Navit 补证登记 `NAVIT-20261204-3-routing-snap-02`，同口径路线耗时和 G6 正式联调继续单列。
- Ubuntu Release 安装和启动通过。根工程 35/36 首轮通过，新增事件测试强制重新生成 Qt 元对象后，原失败组复验通过。独立算法 6/6，真实 FMM 官方三轨与 P0 一致。伦敦 200 m 热批量零建表，1 km 的 330 s 会话保持单 Worker、一次装载，进程树峰值 103.15 MiB。换图、资源腐损恢复、窗口关闭及准入压力通过，证据与边界见本地 Stage 05 报告。AI 使用日志 48。

### 2026-12-05 · 3 号方案 C 安装态交付核验

- 组员 3 已完成 C 的 FMM 资产复用与连续匹配选型、标准 Release 运行验证及正式安装态业务操作。正式源码、文档和精简证据通过 GitHub 个人交付分支提供。安装后在真实伦敦路网上验证批量匹配与模拟定位连续匹配，使用同一安装前缀的 CLI、Guard、Worker 和固定 FMM 共享库，并正常停止、关闭。构建和路径见 [FMM 安装说明](src/algorithms/FMM_INTEGRATION.md#发布版安装与验收)，性能及归档校验见 [3 号交付实测](docs/verification/member3-fmm-release.md)。
- Navit 同源工作负载结果见 [NAVIT-20261204-3-routing-snap-02](docs/benchmarks/navit/NAVIT-20261204-3-routing-snap-02.md)。本次安装配置为 `P1_BUILD_VOICE=OFF`，连续输入为应用的模拟定位。完整语音、真实定位、G6 双方端到端与整组离线包、截图及视频验收由相应负责人继续完成。

### 2026-12-18：1 号第四次作业——最终集成、用户系统、语音完善与启动性能

- 负责人：1。状态：**已完成**（功能与对标已测；真人语音、冷缓存启动、真实桌面视频为已记录缺口，见下）。
- 能力与入口：`src/app/user/UserDataService.*`（经 2 号 `contracts::UserStore` 读写偏好/收藏/历史）、`src/app/user/UserPage.*`（收藏历史页）、`src/app/user/OfflinePage.*`（离线数据页，经 2 号 `AsyncStorageService`/`LocalMirrorPackageSource`）、`src/app/voice/DriveNavigationController.*`（把地图页 `SimulatedDrive` 以 4 号 `NavigationController` 契约交给语音桥）、`src/app/MainWindow.*`（`navigateTo`、`restoreLastMap`、`registerLazyPage`、历史记录、设置页偏好）、`src/app/main.cpp`（版本 1.0.0、`--startup-report`、`--no-restore`、截图含新页面）。
- 接口与数据约定：偏好 scope/key 为 `app/theme.dark`、`app/startup.restoreMap`、`app/startup.lastDataset`、`app/startup.lastCenter`、`navigation/route.mode`、`navigation/voice.guidance`、`navigation/history.limit`；历史 kind=`route`，payload JSON `start/end`（[lat, lon]）、`distanceM`、`mode`、`startName/endName`；坐标 WGS84 度，`QPointF` x=经度。详见 [API 文档](docs/api.md) 第 3 节。
- 跨组/跨模块：无新跨组接口；X07 沿用方案 A（`http(s)` 不支持）、X09 沿用本组开源本地语音。跨模块修改（用户授权“1 号接入”离线页）：2 号代码未改，只用公开接口；5/3 号 `src/ui/map/MapView.cpp` 新增 `navigateNow/rerouteNow/zoomIn/zoomOut/hasMap` 槽与 `favoriteRequested` 信号、右键/兴趣点“收藏…”；`src/ui/map/MapPage.cpp` 算法页延迟创建时读取已有起终点；4 号 `src/navigation/CMakeLists.txt` 把 `p1_geo_projector` 移出 `if(BUILD_TESTING)`，修复发布构建链接失败；UI/业务测试改用临时用户数据目录。请相关负责人知悉，详见 [1 号第 4 次作业说明](docs/assignment-4-member1-final.md) 第 6 节。
- 测试：统一 Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0 Release，全量 CTest **37/37**；新增 `user-system` 7 例（偏好跨重启、收藏/历史、右键收藏→收藏导航→真实 A* →历史→重启恢复、离线包安装→增量更新→校验→删除、语音指令到地图导航）。全新 `BUILD_TESTING=OFF` Release 构建 174 目标，7 条警告均在其他模块既有代码/系统头文件，1 号新增/修改文件 0 警告；`cmake --install` 后安装态 `--version`=1.0.0、`--smoke` PASS、`--startup-report` 恢复湖北地图成功，`share/doc/p1-navigation/` 含 README/用户手册/API 文档。
- Navit 对标：`NAVIT-20261218-1-startup-user-01`（部分）。热缓存 20 次：启动到窗口可见中位 158.8 ms（修改前 fa29d9c 162.2 ms，Navit 0.5.7 51.1 ms）；恢复湖北地图首帧 295.5 ms、完整 485.9 ms；恢复后常驻内存 266 MiB vs Navit 35 MiB（工作量不同）。Navit 地图绘完/书签受阻，冷缓存未测。
- 未实现/限制：真人麦克风与扬声器未测；GeoClue2 真实位置本机不可用；`http(s)` 离线仓库不支持；窄窗口两栏未改上下排列；恢复地图后内存高于 Navit，需 2/3/5 号缩小恢复范围或按需建图；3–5 分钟视频未录。
- 下一步：真实桌面录制演示视频并补全流程截图；冷缓存启动补测；按报告改进计划继续延迟导入页/语音资源初始化。
- 第 7 节：无关键算法抉择（只改页面创建与启动时机）。日志 ID：ai_log 对话编号 52。

### 2026-12-18（追加）：地图页语音控制按钮（1 号，跨模块改 5 号地图页）

- 能力：地图右下“定位”按钮上方增加 42 px 麦克风按钮；点一下开始聆听（首次征得麦克风同意，与语音助手页共用、记在 `VoiceService::microphoneConsent()`），再点结束；识别文字、指令名或“没有听懂”显示在地图提示区；指令经同一 `VoiceNavigationBridge` 执行（开始导航、导航到收藏、重新规划、暂停/继续/停止、缩放、还有多远、开关播报）。
- 代码：`src/ui/map/MapView.cpp`（`voiceControlButton`、信号 `voiceControlRequested`、槽 `setVoiceControlAvailable/setVoiceListening/voiceListening/showVoiceStatus`，地图页不依赖语音模块）；`src/app/MainWindow.*`（`toggleMapVoiceControl` 与状态联动）；`src/app/voice/VoiceService.h`、`VoicePage.*`（授权改为共享 `confirmMicrophoneUse`）；`src/app/main.cpp` 截图增加地图页。对 5 号影响：只增加按钮与公开槽/信号，绘制、交互和布局其余部分不变；右下由单按钮改为竖排两个按钮。
- 测试：`user-system` 新增 `mapVoiceButtonRecognizesCommand`（Piper 合成“开始导航”作为输入，点击地图按钮 → Vosk 识别为“开始导航” → 指令 StartNavigation、按钮恢复空闲、地图提示含指令），全量 CTest 37/37。截图 docs/verification/assignment4-member1/map-voice-button.png（offscreen）。限制：真人麦克风未测；聆听中实底样式未截图人工核对。
- Navit 对标：Navit 0.5.7 无语音识别（见 NAVIT-20261123-1-voice-01），按钮与指令识别为“不适用”；本次未改变语音后端，不新增性能测量。第 7 节：无算法抉择。日志 ID：ai_log 对话编号 53。

### 2026-12-18（追加）：语音地点与起终点指令（1 号，跨模块改 5 号地图页，使用 2 号契约）

- 负责人：1。状态：**已完成**（功能与本组性能已测；真人麦克风、GeoClue2 真实位置、Navit POI 列表耗时为已记录缺口）。
- 能力：“定位最近的停车场 / 附近有没有厕所 / 离我最近的医院在哪里”→ 找离参照位置最近的该类或同名地点，设为目的地并规划路线；“导航到最近的加油站”直接开始导航，导航中则改目的地并重新规划；“定位我的位置 / 从这里出发”→ 定位设为起点；“起点设为 X / 终点设为 X / 导航到 X”→ 收藏优先，其次兴趣点；“我在哪”“把这里收藏为家”“清除路线”“路线总览”“行车/一般模式”“夜间/白天模式”。参照位置：导航中车辆位置 → 最近一次定位 → 起点；“最近的…”无参照位置时拒绝并提示。
- 代码：`src/app/voice/VoicePlaces.*`（43 类口语类别 → OSM 标签；`findNearestPlace` 类别 1/3/10/30/100 km 逐级、名称 完全相同>前缀>包含且站台降级；`nearestNamedPlace`）；`src/app/voice/VoiceNavigationBridge.*`（13 种新指令与 `applicationCommandRequested`，繁体字补充）；`src/app/MainWindowVoice.cpp`（应用层执行，QtConcurrent 查找、新请求取消旧请求）；`src/app/MainWindow.*`（接线，`navigateToRequested` 改为收藏→兴趣点）；`tools/bench/voice_places_bench.cpp`（基准，不进 CTest）。
- 接口与数据：只经 2 号 `contracts::ImportedDataset::pois(bounds, category, ≤10000)` 与地图搜索名称索引 `data::searchNearestPois`（DEC-20261111-1-poi-index-01），不读私有表、不建新索引；`.osmx` 导入无兴趣点时提示。坐标 WGS84，`QPointF` x=经度；距离为大圆距离（R=6371008.8 m）。详见 [API 文档](docs/api.md) 3.2.1。
- 跨模块：5 号 `src/ui/map/MapView.cpp` 新增公开槽 `currentPosition/viewCenter/navigationActive/locateMeNow/planNow/showRoute/applyRouteMode` 与信号 `myLocationFound/myLocationFailed`；`showMyLocation` 在 `locateMeNow(true)` 时把系统定位设为起点（网络定位与导航中不设）。绘制、交互与原有定位按钮行为不变。2 号代码未改。请 5 号、2 号知悉。
- 测试：`voice-bridge` 解析表新增 31 行（含繁体与回归行）全部通过；`user-system` 新增 `voicePlaceCommandsOnMap`（合成地图：无起点时拒绝、最近无名停车场设终点并真实 A* 规划且不自动导航、按名称设终点、附近有没有加油站、我在哪、收藏这里、收藏名设起点、清除、模式、主题、总览、100 km 无动物园）与 `placeCategories`；全量 CTest **37/37**。
- Navit 对标：`NAVIT-20261218-1-voice-places-01`（部分）。湖北缓存 36,875 兴趣点、武汉中心、12 个说法 × 3 进程 × 20 次：热中位 0.16–18.4 ms，冷最长 38 ms（名称索引首次建立），进程峰值约 40 MiB；实测中修正了“黄鹤楼”“机场”误选公交站台。Navit 无语音识别（不适用）；其 internal GUI 有 POI 列表，耗时受阻（发行包无源码计时点）。
- 第 7 节：不触发——复用已有契约查询与名称索引（DEC-20261111-1-poi-index-01），未新增或更换空间索引/检索算法；类别词表与排序规则属于结果呈现。
- 限制与下一步：真人麦克风未测（识别文本注入测试）；GeoClue2 本机不可用，“定位我的位置”实测走网络定位分支；类别词表按湖北数据标签编写，其他地区可能需补充；100 km 档受契约 10000 行上限。日志 ID：ai_log 对话编号 54。

### 2026-12-22：OSMX v2 读取兼容（1 号，跨模块改 2 号导入）

- 负责人：1（主责 2 号，请知悉）。状态：子项**已完成**；数据导入整体进度不变。
- 能力：`OsmxParser` 接受 OSMX v1、v2，跳过 v2 的元素时间戳；Qt 空 `QString`（长度 `0xFFFFFFFF`）读作空串。之前 osm_workbench 当前版本导出的文件会被拒绝。
- 代码：`src/data/osmx/OsmxParser.*`、`OsmxTypes.h`（新增 `kOsmxMinVersion`，`kOsmxVersion` 改为 2）、`src/app/OsmxImportAdapter.cpp`、`OsmxDatasetLoader.cpp`（来源名称显示实际版本）。对 3、5 号：`OsmxDataset` 接口与语义不变。
- 接口：X01 选择方案 A，依据与双方实测见 [Comparison.md](Comparison.md)；格式见 [docs/osmx-format.md](docs/osmx-format.md)。
- 测试：`p1-osmx-tests` 22 通过、1 跳过；全量 CTest 37/37（本机 Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0 Release）。湖北全省 v1、v2 文件读出内容一致；v1 读取耗时修改前后中位数 9.89 / 9.61 s。
- 第 7 节：不触发，属于格式兼容修复，未更换算法。Navit 对标：不适用，OSMX 是课程自有格式，没有等价的 Navit 读取任务。
- 限制与下一步：未取得经确认的 G1 交付文件；导入页未人工检查。需确认 osm_workbench 是否为 G1 交付。日志 ID：ai_log 对话编号 55。

### 2026-12-22：行车路线遵守转向限制（1 号授权，跨模块改 2、3、4 号）

- 负责人：1；请 2 号（导入）、3 号（路网模型）、4 号（重新规划）评审。状态：**进行中**。功能、方案选择（B1N）、清理与复验已完成；尚缺评审、Navit 对标与桌面检查。
- 能力：行车模式遵守数据中标注的转向限制，不穿过明确禁行的节点（别无他路时放行并提示）；导航中重新规划时第一个路口也受约束。`access=no` 但明确允许机动车的道路恢复通行。一般模式不变。
- 代码：`src/app/TurnRestrictions.*`（规则解释）、`src/algorithms/roadmodel/`（`Input::bans/blocked_nodes`、`route(..., arriving)`；`detail/ModelImpl.h` 中按边搜索的 A*，只有别无合法走法时才原地掉头）、`src/data/import/`（新表 `turn_restrictions`、`node_access`，见 [docs/osm-import.md](docs/osm-import.md)）。
- 接口：X02 选择方案 B（保留本组模型，参照 G2 规则范围自行实现），见 [Comparison.md](Comparison.md)。公共契约 `include/contracts/` 未改。
- **已有数据需重新导入后才有转向限制**；旧缓存仍可使用。
- 测试：新增路网模型 5 项、导入 1 项、业务 1 项用例。路网模型测试 12/12，其中随机用例改为与同一规则的穷举结果逐条相等。全量 CTest 跑两次：一次 37/37，一次 36/37，失败项为 `voice-bridge` 的语音识别用例（“暂停导航”被听成“三挺导航”）。该用例不涉及寻路，语音代码未改；合成语音带随机噪声，单独重复 100 次全部通过。改动前的程序 120 次未失败，但也出现过一次听错（“停止到行”）。新加坡违规路线 20/165 → 0。
- 性能：清理后复测（武汉 / 新加坡，3 轮中位数）：行车查询中位 1.49 / 1.80 ms，P95 7.98 / 67.6 ms；建网 70.7 / 141.4 ms；内存 66.7 / 76.7 MiB。354 个查询的结果与试验版逐条相同；G2 规则解析器核对违规为 0。
- 限制：带时段条件和经由道路的限制未采用；桌面界面未人工检查；Navit 对标受阻（`NAVIT-20261222-1-turn-restriction-01`）。
- 下一步：2、3、4 号评审；重新导入数据后做桌面检查；取得 Navit 源码后补测。记录：`DEC-20261222-1-turn-restriction-01`；日志 ID：ai_log 对话编号 56。未提交 Git。

### 2026-12-22：数据导入页删除本地数据集（1 号，跨模块改 2、3/4、5 号）

- 负责人：1；请 2 号（导入页、数据契约）、3/4 号（工作流）、5 号（地图页、瓦片缓存）知悉。状态：子项**已完成**；数据导入整体进度不变。
- 能力：在“本地数据集”列表选中一份数据，确认后从本机删除，标准 OSM 与 OSMX 都支持。同时删除它的瓦片缓存、清掉启动恢复记录；若地图页正在使用它，则卸下地图并清空起终点、路线和轨迹点。原始文件、收藏和路线历史保留。导航中，或地图正在加载、计算时，拒绝删除正在使用的地图并说明原因。列表与确认框显示导入时间，以区分同一文件的多次导入。
- 代码：`src/app/ImportPage.*`（按钮、确认、后台删除）、`src/app/MainWindow.*`（`connectDatasetRemoval`）、`include/contracts/ImportedDataset.h` 与 `src/data/import/ImportedDataset.cpp`（新增 `removeImportedDataset`）、`src/data/osmx/OsmxStore.*`（`remove`）、`src/app/NavigationWorkflow.*`（`usesDataset`、`unloadDataset`）、`src/ui/map/TilePyramid.*`（`clearDataset`、`cacheDirectory`、`discardCache`）、`src/ui/map/MapView.cpp`（两个公开槽；路网被卸下时回到未加载状态）。
- 接口与数据：公共契约只新增一个函数，已有函数不变；只允许删除导入目录中的 `.sqlite`。说明见 [API 文档](docs/api.md) 3.2.0、[用户手册](docs/user-manual.md) 第 3 节、[design.md](design.md) 第 8 节。未涉及跨组接口。
- 测试：`data-import` 新增 `removesOneDataset`（只删指定缓存，拒绝目录外、非缓存和不存在的文件）；`import-page-osmx` 新增 `deletesSelectedDatasetAfterConfirmation`（未选中时禁用、被拒绝、取消、确认删除）；`user-system` 新增 `deleteDatasetInUse`（完整窗口：导航中拒绝、删除在用地图后清空、瓦片缓存与启动记录清除、另一份数据仍可加载），单独重复 15 次全部通过。全量 CTest **37/37**（Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0 Release）。截图：[浅色](docs/verification/assignment4-member1/import-delete-light.png)、[深色紧凑](docs/verification/assignment4-member1/import-delete-dark-compact.png)。
- 第 7 节：不触发，未涉及算法。Navit 对标：不适用。核查 Navit 0.5.7 发行包 `libgui_internal.so` 的符号与界面文字，只有地图下载（`gui_internal_cmd_map_download`）和书签、途经点删除，没有删除本地地图的功能。
- 限制与下一步：真实桌面未人工检查；大数据集的删除耗时未测（在后台线程执行）；FMM 匹配缓存按内容共用并有容量上限，不随数据集删除；无法读取的数据集不会出现在列表中，因此不能在界面删除。日志 ID：ai_log 对话编号 57。未提交 Git。

### 2026-12-22（追加）：行车路线避开需许可的道路——已撤回（1 号授权，跨模块改 3 号）

**当前口径：对 `permit` 放行，与 Navit 一致。**组员 1 原文：“还原到对 permit 放行，以对标Navit”。

- 撤回范围：只撤回 `permit` 规则。带 `permit` 的道路和门禁恢复放行，不再提示；转向限制、明确禁行（`no`/`private`）的门禁规则和禁止原地掉头都保留。
- 核对：武汉、新加坡两种模式共 721 个查询，路线与加入该规则之前逐条相同；转向违规仍为 0。
- 测试：路网模型 12/12，全量 CTest 37/37。业务用例 `drivingAccessFollowsNavit` 固定了“`permit` 放行、私有门禁避开”的行为。
- 已知影响：武汉 7/158、新加坡 3/165 条测试路线会经过需许可的路段或门禁，界面没有提示。

以下为撤回前的实施记录，仅供追溯，所列代码已删除：

- 负责人：1。当时状态：子项已完成；行车转向限制整体仍为进行中（待评审、Navit 对标与桌面检查）。
- 规则：最具体的通行标签（`motorcar` > `motor_vehicle` > `vehicle` > `access`）为 `permit` 时，道路和门禁都按禁行处理；没有其他路时仍放行，结果中提示“路线经过标注为禁行、私有或需许可的道路或门禁”。一般模式不变。
- 路线：武汉 6 条、新加坡 3 条改道，经过需许可路段或禁行门禁的路线从 7 / 4 条降到 1 / 1 条；剩下的两条没有其他路，都已提示，且各只经过一处门禁。成功路线数不变（158 / 165），转向违规仍为 0。
- 代价：武汉 6 条改道多绕 147–2,795 m，新加坡 3 条各多 5 m。
- 性能（3 轮中位数）：行车查询中位 1.59 / 1.79 ms，P95 6.8 / 64.2 ms；建网 72.6 / 142.3 ms，与改动前相当。
- 测试：路网模型 13/13，全量 CTest 37/37。
- **不需要重新导入数据**（以 2026-12-22 已含转向限制的数据为准）。
- 代码：`src/app/RoutingProfile.*`（`carNeedsPermit`）、`src/app/TurnRestrictions.cpp`、`src/algorithms/roadmodel/RoadModel.h`（`InputEdge::restricted`）、`detail/ModelImpl.h`、`src/app/NavigationWorkflow.cpp`。
- 限制：“没有其他路”以当前规划区域为准；分时段禁行仍未识别。Navit 0.5.7 对 `permit` 放行，此处有意不同；性能对标仍受阻（`NAVIT-20261222-1-turn-restriction-01`）。
- 依据：[Comparison.md](Comparison.md) 第二次对比；`DEC-20261222-1-turn-restriction-01` 规则补充。日志 ID：ai_log 对话编号 58。未提交 Git。

### 2026-12-22：行车查询接入 G4 组的 CH 内核（1 号授权，跨模块改 3、4 号）

> 其后已改为三种算法并存（见本文末尾的同日记录）；下文的 `DrivingKernel.*`、`prepareDriving()` 等名称已变更。

- 负责人：1；请 3 号（路网模型）、4 号（重新规划）评审。状态：**进行中**。功能、方案选择、清理与复测已完成；尚缺评审、Navit 对标与桌面检查。
- 能力：行车模式的路线查询改用 G4 组的 CH（收缩层次），路线与原有 A* 完全相同，查询更快。转向限制、门禁和禁止原地掉头仍然有效。一般模式不变。
- 准备方式：切到行车模式或换到新路网后，在后台准备；没准备好、算不出路线或结果异常时都由原有 A* 处理。换路网、切回一般模式或退出时取消准备。
- 代码：`src/algorithms/external/xingdao/`（G4 源码，未修改，来源见其中 `SOURCE.md`）、`src/algorithms/roadmodel/DrivingKernel.cpp` 与 `detail/DrivingKernel.h`（把路口规则写进图）、`RoadModel.h`（新增 `prepareDriving()`、`drivingPrepared()`）、`detail/ModelImpl.h`、`core/BoostAStar.h`（`RoutePath::algorithm`）、`src/app/NavigationWorkflow.*`（`routeKernelReady()`、后台准备）。
- 接口：X04 选择方案 C，见 [Comparison.md](Comparison.md)。公共契约 `include/contracts/` 与数据格式未改，已有数据不用重新导入。G4 的 MIT 许可证随应用安装。
- 测试：路网模型 14/14（新增与 A* 对照、并发 2 项）；业务用例新增 `drivingKernelPreparedInBackground`；线程与内存检查工具无告警；全量 CTest 两次 37/37；真实数据导航（偏航、重算并到达）武汉、新加坡通过。
- 性能（武汉 / 新加坡）：查询中位 1.55 → 0.18 / 1.77 → 0.11 ms；后台准备 4.3 / 0.71 s；长期增加内存 45 / 32 MiB。武汉到十堰：18.8 → 0.30 ms，准备 6.9 s，增加 102 MiB。
- 限制：用户基本感觉不到查询变快；准备期间多用一个 CPU 核心，低内存设备未测；没有合法路线时仍要等 A* 放宽规则（新加坡 P95 约 45 ms）；CH 只支持最短距离，换路线目标需重新准备。Navit 对标受阻（`NAVIT-20261222-1-route-kernel-01`）。
- 下一步：3、4 号评审；桌面检查；取得 Navit 源码后补测。记录：`DEC-20261222-1-route-kernel-01`；日志 ID：ai_log 对话编号 60。未提交 Git。

### 2026-12-22：修复导航中关闭主窗口时的段错误（1 号）

- 负责人：1。状态：子项**已完成**。
- 现象：导航进行中销毁主窗口（例如直接关闭程序）时可能段错误。原有问题，与接入 CH 内核无关。
- 原因：窗口没有先停止导航，要等地图页析构时才由 `SimulatedDrive` 停止，并发出 `NavigationWorkflow::changed`。`MainWindow::wireUserSystem` 中的槽函数随后访问已析构的对象。当前页最后析构：当前页是地图页时，收藏页已经析构；当前页是收藏页时，窗口自建的 `UserDataService` 已经析构。
- 修复：`src/app/MainWindow.*` 新增析构函数，在子对象仍完整时先调用 `stopNavigation()`。
- 接口与数据：公共契约、跨组接口和数据格式均未改。
- 测试：`tests/UserSystemTests.cpp` 新增 `destroyWindowWhileNavigating`，覆盖上述两种析构顺序。修复前，Release 版两种都段错误，AddressSanitizer 都报 heap-use-after-free；修复后都通过，整套 `user-system` 用例在 AddressSanitizer 下无告警（未开启泄漏检查）。全量 CTest **37/37**（Release，仓库外构建）。
- 第 7 节：不触发，未涉及算法选择。Navit 对标：不适用，只修复关闭时的崩溃，没有新增或优化可比较的功能。
- 限制：用例使用模拟定位，真实 GeoClue2 定位下关闭窗口未单独测；真实桌面未人工检查。日志 ID：ai_log 对话编号 61。未提交 Git。

### 2026-12-22：路径规划算法可在地图页切换（1 号授权，跨模块改 3、4、5 号）

- 负责人：1；请 3 号（路网模型）、4 号（重新规划）、5 号（地图页）评审。状态：**进行中**。功能与测试已完成；尚缺评审、Navit 对标与真实桌面检查。
- 能力：地图页“菜单 → 路径规划算法”可选 CH（默认）、双向 A*、A*，对一般模式和行车模式都有效，选择保存到本地偏好 `navigation/route.algorithm`。三种算法的路线相同。
- 切换行为：CH 与双向 A* 在后台准备，完成前由 A* 计算并在状态中说明；已有路线在准备好后自动重新规划；导航中不打断，下次重算起生效。
- **行为变化**：一般模式默认由 A* 变为 CH；长途或区域外的同一对起终点再次规划时，沿用上次加载的路网。
- 代码：`src/algorithms/external/xingdao/`（新增双向 A* 源码，未修改）、`roadmodel/RouteKernel.cpp` 与 `detail/RouteKernel.h`（由 `DrivingKernel.*` 改名）、`RoadModel.h`（`Algorithm`、`prepare()`、`prepared()`，`route()` 增加算法参数）、`src/app/RoutingProfile.*`（名称与偏好键）、`NavigationWorkflow.*`（`setRouteAlgorithm()`、`routeKernelFinished`）、`src/ui/map/MapView.cpp`（菜单）。
- 接口：公共契约 `include/contracts/` 与数据格式未改，不用重新导入数据。规划任务的内部名称由“A* 规划”改为“路线规划”。
- 测试：路网模型 17/17（两种算法各 4,800 个随机查询与 A* 对照、并发、只保留当前算法）；业务用例 `routeAlgorithmsSwitchable`、`routeAlgorithmMenu`；偏好重启保持；线程与内存检查工具无告警；最终代码全量 CTest 37/37；CH 与双向 A* 的真实数据导航在武汉、新加坡均通过。
- 性能：见 [Comparison.md](Comparison.md)。CH 查询最快；双向 A* 准备最快，但行车模式下武汉增加 126 MiB、武汉到十堰增加 398 MiB。
- 限制：双向 A* 的准备不能中途停止，切换或退出最多多等约 3 秒；路网中互相连通的节点少于 8 个时不能用，自动改用 A*。界面只有离屏截图（[菜单](docs/verification/assignment4-member1/route-algorithm-menu.png)）。
- 记录：`DEC-20261222-1-route-selector-01`、`NAVIT-20261222-1-route-selector-01`；日志 ID：ai_log 对话编号 62。未提交 Git。

### 2026-12-22：连续导航改用 G5 的 HMM 匹配（1 号授权，跨模块改 3 号，影响 4、5 号）

- 负责人：1；请 3 号（匹配）、4 号（偏航与重新规划）、5 号（地图页）评审。状态：**进行中**。功能与测试已完成；尚缺评审、Navit 对标、真实桌面与实车检查。
- 能力：连续导航的匹配核心由 FMM 换成 G5 组的 HMM（B2：规划路线参与匹配），已移植为 C++（`src/algorithms/external/g5/`，[来源](src/algorithms/external/g5/SOURCE.md)），在进程内运行，保留原有路线层。
- **行为变化**：连续导航不再需要 `fmm`、`ubodt_gen`，也不生成距离表；批量匹配（“进行地图匹配”）仍用 FMM。界面文字由“FMM 匹配”改为“地图匹配”。
- 入口：`FmmMapMatcher::setHmm()`，由 `NavigationWorkflowLive.cpp` 在准备阶段建立 `g5::HmmModel`。选项中指定了其他 FMM 程序时仍走 FMM。
- 接口与数据：公共契约和数据格式未改。
- 测试：新增 `member3-hmm`；全量 CTest 38/38，连续导航用例 41/41，武汉、新加坡真实地图重新规划通过，内存与线程检查无告警。
- 效果：模拟 GPS 的 200 条轨迹，错路率 4.37% → 2.33%，误判偏航 66 → 27 次；每点耗时中位 1.42 → 0.12 ms。掉头后转为正确方向的中位时间由 1–2 秒变为 3–4 秒，最长由 11 秒变为 8 秒。
- 遗留：FMM 常驻进程正常使用中不再启动，去留待 3 号决定。
- 记录：`DEC-20261222-1-map-matching-core-01`、`NAVIT-20261222-1-map-matching-core-01`；日志 ID：ai_log 对话编号 63。未提交 Git。

### 2026-12-22：修复新加坡批量匹配失败（1 号授权，改 3 号的批量匹配流程）

- 负责人：1；请 3 号评审。状态：**进行中**（功能与测试已完成，待评审与 Navit 对标）。
- 原因：固定 2,000 m 的距离表在新加坡超过 768 MiB 上限；且每点只有 8 条候选，密集处漏掉正确道路。
- 修复：`src/app/BatchMatching.{h,cpp}` 先估算表的大小，放不下时只取轨迹附近的道路并缩小阈值；`NavigationWorkflow::runMatch()` 的候选改为 48 条。算法、公共契约和数据格式未改。
- 测试：`batchMatchingPlan`、`batchMatchingFitsTableLimit`、`realTrackMatchingSingapore`（需真实数据）；全量 CTest 38/38，连续导航与匹配用例 42/42。
- 效果：新加坡 36/36 条轨迹匹配成功；汉口错路率 0.83% → 0.44%，武昌 10.55% → 6.38%。
- 限制：新加坡高楼区误差下错路率仍有 32%；放不下整个路网时，换一条轨迹要重新生成距离表（约 10 到 20 秒）。
- 记录：[Comparison.md](Comparison.md) 第 9 节、`NAVIT-20261222-1-map-matching-core-01`；日志 ID：ai_log 对话编号 63。未提交 Git。

### 2026-12-22：偏航判定加入行驶方向（1 号授权，跨模块改 4 号的偏航规则）

- 负责人：1；请 4 号（偏航）、3 号（重新规划起点）评审。状态：**进行中**。功能与测试已完成；尚缺评审、Navit 对标、真实桌面与实车检查。
- 原因：原规则只看离路线的距离，车辆掉头后沿原路返回时基本发现不了。与 G6 导航引擎对比时发现。
- 能力：离路线 15 m 以内，但匹配道路和 GPS 移动方向都与路线相反（135° 以上），且附近没有同向的计划路段时，也计为偏航。仍需持续 3 秒且至少 3 个点；原有 15 m 规则和 10 秒重算间隔不变。
- 入口：`src/algorithms/progress/RouteDeparture.{h,cpp}`，由 `NavigationWorkflowLive.cpp` 调用；`LiveNavigationState` 新增 `offRoute`、`wrongWay`，`SimulatedDrive` 据此显示“行驶方向与路线相反”。
- 接口与数据：公共接口和数据格式未改，只在 `NavigationController.h` 第 ⑥ 节补充说明。4 号的 `NavigationStateMachine` 没有接入应用，仍只按距离判断。
- 跨组：X06 只借鉴 G6 v3.0.6（`d79dfc6`）“看行驶方向”的思路，代码自行编写；G6 联调状态不变。
- 测试：新增 `route-departure`、`offroute-direction`；全量 CTest 40/40，连续导航用例 44/44，武汉、新加坡真实地图重新规划通过，内存检查无告警。
- 效果：模拟 GPS，发现掉头 6/160 → 160/160；驶离路线后最慢发现时间 77 → 21 秒；误判轨迹 22 → 23 条（共 200 条）。
- 限制：掉头后要先开出约 20 m 再持续 3 秒；相距 15 m 以内的平行道路仍发现不了；没有实车数据。
- 记录：[Comparison.md](Comparison.md)、`DEC-20261222-1-offroute-direction-01`、`NAVIT-20261222-1-offroute-direction-01`；日志 ID：ai_log 对话编号 64。未提交 Git。

### 2026-12-22：底图道路分级、并行生成与 GPU 渲染开关（影响 5 号）

- 负责人：组员编号待确认；主责 5 号，待评审。状态：**进行中**。已选定 B2 并完成清理与复测；尚缺 5 号评审、Navit 对标与真实显卡验证。
- 能力：道路按 7 级灰色和宽度区分；图块最多 4 线程生成；导航中只画前方路线；路名沿道路书写；地图菜单新增“GPU 渲染”开关。路线不画方向箭头。
- 显示变化：导航中的匹配痕迹和观测线不再画出（`AlgorithmState::liveTrail` 标记），影响 3 号、4 号在地图上观察连续匹配；数据仍保留在 `state().matched`。轨迹点和 CSV 的匹配结果照常显示。
- GPU：没有 GPU 时开关关闭并禁用，有则默认开启。GPU 负责底图缩放、路线、标记和文字，图块仍由 CPU 生成。环境变量 `P1_MAP_GPU=off` 完全停用，`software` 接受软件 OpenGL（仅测试）。
- **维护注意**：OpenGL 控件必须在窗口显示前创建，之后只切换显隐。Qt 6.4.2 在 Wayland 下于显示后加入会崩溃（实测 8/10）。
- 入口：`src/ui/map/TilePyramid.cpp`、`RoadStyle.h`、`MapGlLayer.h`、`MapView.cpp`；`src/pal/linux/renderer/GpuSupport.*`、`LinuxRenderer::paintOverlays()`。
- 接口与数据：公共契约和导入数据未改；构建新增 `Qt6::OpenGLWidgets`（统一环境已包含）。
- 跨组：X08 选择自行实现，只借鉴 G8 思路，没有接入其代码。
- 测试：全量 CTest 40/40；GPU 与 CPU 画面平均相差约 0.1/255；武汉、新加坡真实地图导航通过；内存检查无告警。
- 效果：城市全景首次显示完整 1855 → 约 460 ms，试验程序峰值内存 171 → 约 240 MiB。
- 限制：本机没有 GPU，真实显卡未测；未做线程竞争检查；Navit 对标受阻。
- 下一步：5 号评审；在有 GPU 的电脑上验证。
- 记录：[Comparison.md](Comparison.md) 第 8、9 节、`DEC-20261222-render-style-01`、`NAVIT-20261222-render-style-01`；日志 ID：ai_log 对话编号 65。未提交 Git。

### 2026-12-23：道路按级别切换样式，新增铁路显示（影响 2 号、5 号）

- 负责人：组员编号待确认；主责 5 号（渲染）、2 号（导入），均待评审。状态：**进行中**，尚缺评审、Navit 对标与真实显卡验证。
- 能力：14 级及以下道路按深浅分级，16 级及以上统一颜色、只靠宽度区分；国铁和城市轨道用黑白相间线，地下段用虚线；专用线 15 级、站场股道 16 级起用浅色细线显示。
- 入口：`src/ui/map/RoadStyle.h`、`TilePyramid.cpp`；`src/pal/linux/renderer/RailPainter.h`；`src/data/import/OsmImportParser.cpp`、`MapGeometry.cpp`、`FeatureRules.h`。
- 接口与数据：`contracts/MapGeometry.h` 新增 `MapRail`、`visitMapRails()` 和 `MapRoad::link`；导入缓存新增 `railways` 表，版本号不变，旧缓存仍可用但没有铁路。路网、规划和匹配不受影响。
- 注意：地图几何索引升级为 `xyz-v6-rail`，每张地图首次打开重建一次（约 5 到 6 秒）；旧索引目录不会自动删除。
- 测试：全量 CTest 40/40，新增 `railwayBandsAgreeEverywhere`、`railwaysReachTheTiles`；内存检查无告警；武汉、新加坡真实导航通过；显示耗时与之前相当。
- 限制：Navit 对标受阻（原因同 `NAVIT-20261222-render-style-01`）；OSMX 格式的铁路读取没有单独测试。
- 记录：[Comparison.md](Comparison.md) 第 10 节、`DEC-20261222-render-style-01`；日志 ID：ai_log 对话编号 66。未提交 Git。

### 2026-12-23：3D 视图与建筑高度数据（影响 2 号、5 号）

- 负责人：1 号；主责 5 号（渲染）、2 号（导入），均待评审。状态：**进行中**。已选定方案 C 并完成清理与复测；尚缺 2 号、5 号评审、真实显卡验证与 Navit 对标。
- 能力：地图可倾斜 20 到 55 度并任意旋转，16 级起显示有高度的建筑；路线、标记、点击和拖动在 3D 中照常使用。
- 开关：地图右下角“图层”按钮和菜单“图层”，可选平面或 3D 城市，后者需要“GPU 渲染”开启（2026-12-24 取代原“3D”按钮，见下一条记录）。
- 入口：`src/pal/linux/renderer/MapCamera.h`（平面与 3D 共用的坐标换算）、`BuildingMesh.*`、`BuildingLayer.*`；`src/ui/map/BuildingStore.*`、`MapView.cpp`。
- 接口与数据：`contracts/MapGeometry.h` 的 `MapArea` 新增 `height`、`base`、`part`、`osmType`、`osmId`；导入缓存新增 `building_heights` 表，版本号不变，旧缓存仍可用。武汉、新加坡的旧地图不必重新导入，高度从随应用分发的数据文件读取。
- 绘制：每个 16 级瓦片合成一个网格，远处自动换成简化网格；软件 OpenGL 下每帧 6 到 23 ms（1280×800，两城三种视野）。
- 高度来源：地图标签优先，其次 `resources/building-heights/`（两城，估算值），都没有的保持平面。
- 索引：首次打开 3D 时为每张地图建一次，实测约 0.5 秒，武汉所在的湖北 3.5 MiB、新加坡 11.7 MiB。
- 构建：新增 `Qt6::OpenGL`（统一环境已包含）和 `third_party/earcut`。
- 测试：全量 CTest 41/41，新增 `map-buildings-3d`；软件 OpenGL 下 3D 窗口测试、GPU 与 CPU 平面画面对比通过；ASan/UBSan（未开泄漏检查）无告警。
- 限制：本机没有 GPU，真实显卡未测；3D 开关不保存；估算高度有误差。
- 下一步：2 号、5 号评审。3D 导航已完成，见 2026-12-24 记录。
- 记录：`DEC-20261223-1-buildings-3d-01`、`NAVIT-20261223-1-buildings-3d-01`；日志 ID：ai_log 对话编号 67。未提交 Git。

### 2026-12-24：3D 导航（影响 4 号、5 号）

- 负责人：1 号；主责 5 号（地图），导航显示涉及 4 号，均待评审。状态：**进行中**。功能可用；尚缺评审、真实显卡验证与 Navit 对标。
- 开关：GPU 渲染开启时，开始导航自动进入 3D（1 号确认：“自动进入 3D”）；导航中改选平面图层后，本次运行不再自动进入。没有 GPU 时仍为平面导航。
- 图层：按 1 号要求（“加一个图层按钮，支持切换平面图层和3D城市图层，其中3D城市图层只在高分辨率时显示3D建筑，其他时候还是显示出平面图层。”），“图层”按钮取代“3D”按钮；3D 城市图层在 16 级及以上倾斜并显示建筑，更小比例显示平面地图，导航中同样适用。
- 能力：3D 下导航时镜头跟随车辆、行驶方向朝上、按车速调整比例；车辆图标平滑移动；移开地图后可一键回到车辆；车辆附近的高楼半透明；3D 中的名称始终正着读。
- 入口：`src/ui/map/FollowCamera.*`（车辆平滑与镜头）、`SceneLabels.*`（屏幕上的名称）、`MapView.cpp`；半透明在 `src/pal/linux/renderer/BuildingLayer.cpp`。
- 接口与数据：公共契约、导航状态机、匹配和重算都没有改动，只读取现有的匹配位置与路线。3D 使用不带文字的瓦片，缓存目录为 `raster-style10-plain-*`，与原瓦片分开存放。
- 修复：地图移动时会反复取消尚未建完的地图索引，新地图在导航中可能一直没有底图。现在只有更换或关闭地图才会取消。
- 未走第 7 节多方案对比：没有更换路径、匹配或索引算法；镜头是插值与平滑，名称避让沿用 `DEC-20261111-1-area-labels-01` 的规则并改为逐帧稳定。如组员认为应做对比，可补建决策记录。
- 测试：全量 CTest 41/41，新增 4 项（车辆平滑、镜头位置、名称朝向、索引不被取消），3D 窗口测试加入完整导航操作（含自动进入和拖动车辆）；软件 OpenGL 窗口测试通过；ASan/UBSan（未开泄漏检查）无告警。
- 实测：武汉、新加坡真实地图的模拟导航正常。软件 OpenGL、2548×1534 像素下帧间隔中位数为 65 ms（武汉 1×）和 91 ms（新加坡 2×），约 15 和 11 帧/秒，不代表真实显卡。
- 已知：手动设置 `P1_MAP_GPU=software` 跑全部业务测试时，`uiPipeline`、`poiSearchGoHere`、`panZoomKeepsVisibleMapBeforeWorkerReturns` 会失败；它们只适用于 CPU 绘制，默认的 CTest 中都通过。
- 限制：本机没有 GPU；真实定位（GeoClue2）下的 3D 导航未实测；路口不会自动放大；所选图层不保存。
- 待查：导航开始后约半分钟内进程内存从约 600 MiB 涨到 1,250 到 1,530 MiB，平面导航同样上涨，不是 3D 引起。**2026-12-24 已查清并修复**：由预先绘制底图造成，与导航无关，见 `NAVIT-20261224-1-tile-memory-03`。
- 记录：`NAVIT-20261224-1-navigation-3d-01`；日志 ID：ai_log 对话编号 68。未提交 Git。

### 2026-12-24：服务端与客户端改造——阶段 0 方案（影响 2、3、4、5 号）

- 负责人：1 号。状态：方案已确认，阶段 1 见下一条记录。
- 内容：新增服务端 `p1-map-server`、Linux 在线模式、离线地图下载，之后做安卓客户端，共 5 个实施阶段。
- 文档：[服务端方案](docs/server-plan.md)（代码依赖、公共库拆分、HTTP 组件对比、风险、对各组员的影响、待选事项）、[服务端接口](docs/server-api.md)（草案）。
- 基线：全量 CTest 45/45（Ubuntu 24.04 / Qt 6.4.2 / GCC 13.3 Release，仓库外构建，已配置真实 FMM、常驻匹配程序与示例数据）。
- 发现的问题，均未修改：
  - 同一对起终点，已加载区域不同时路线可能不同。随机取点，行车模式下武汉 7/77、新加坡 8/138 对路线长度不同，最大相差 2,848 m。请 3 号知悉。
  - 导入的 SQLite 文件记录了源文件在本机的完整路径，对外提供前必须清除；不同时间导入的文件包含的表不同，但格式版本号相同。请 2 号知悉。
- 跨组接口：X07 待选择，见第 5 节。X06 不受影响，本服务不能代替 G6 联调。
- 第 7 节：不触发，未更换算法。Navit 对标：不适用，本阶段没有可运行的新功能；各实施阶段再按能力比较。
- 确认：1 号于同日回复“按推荐开始”，6 项决定均采用推荐方案。
- 日志 ID：ai_log 对话编号 69。未提交 Git。

### 2026-12-24：服务端与客户端改造——阶段 1 公共库、服务端下载与离线地图（影响 2、3、4、5 号）

- 负责人：1 号。状态：阶段 1 已实现；1 号于同日回复“开始阶段 2”。整个改造仍在进行中。
- 能力：`p1-map-server` 提供城市地图下载；桌面程序“离线地图”页下载、更新、打开、校验和删除。服务端关闭后，已下载的地图仍能看图、搜索、规划和导航。
- 代码：`src/server/`、`src/remote/`、`src/protocol/`、`src/data/import/DatasetRelease.*`、`src/app/user/OfflinePage.*`、`src/app/voice/VoiceCommands.*`、`src/ui/common/MapColors.*`。文档：[方案第 11 节](docs/server-plan.md)、[接口](docs/server-api.md)、[部署](docs/server-deployment.md)、[用户手册第 7 节](docs/user-manual.md)。
- 对其他组员（请评审）：
  - 2 号：离线包清单和存储契约增加可选字段与回调，`AsyncStorageService` 退出时会取消正在执行的任务，见 [存储适配说明](docs/storage-adapter.md) 第 4.4 节。
  - 5 号：`TilePyramid`、`AreaLabels`、`SceneLabels` 归入 `p1_map_tiles`，绘制代码未改。
  - 3、4 号：导航流程归入 `p1_navigation_core`，代码未改。
- 跨组接口：X07 按方案 B，使用本组协议，**不代表完成 G7 对接**。
- 测试：全量 CTest 48/48；真实湖北、新加坡数据“下载 → 关闭服务端 → 搜索 → 规划 → 导航到达”通过（模拟定位、真实匹配）。截图见 `docs/verification/server-stage1/`。
- 第 7 节：不触发，未更换算法。Navit 对标：**未测**。地图下载在 Navit 中没有核查过对应功能，待核查所用版本后补写“不适用”依据或比较；底图、规划、匹配代码未变，沿用原有报告。
- 未实现：在线底图、搜索、规划（阶段 2），在线导航（阶段 3），文字指令接口（阶段 4），安卓（阶段 5）。未测：局域网、公网、HTTPS 代理、真实定位、真实桌面人工操作。
- 下一步：1 号确认后开始阶段 2。
- 日志 ID：ai_log 对话编号 69。未提交 Git。

### 2026-12-24：服务端与客户端改造——阶段 2 在线底图、搜索与规划（影响 2、3、5 号）

- 负责人：1 号。状态：阶段 2 已实现；1 号于同日回复“改3公里开始”，开始阶段 3。
- 能力：服务端提供在线底图、地点搜索和路径规划；桌面程序在“离线地图”页点“在线打开”即可使用，本机不需要地图数据。
- 代码：`src/app/MapDataSource.*`、`src/app/RoutePlanning.*`、`src/ui/map/TileSource.h`、`src/ui/map/LocalTiles.*`、`src/remote/ApiClient.*`、`src/remote/RemoteMap.*`、`src/server/OnlineMaps.*`、`src/protocol/MapProtocol.*`。文档：[方案第 12 节](docs/server-plan.md)、[接口](docs/server-api.md)、[部署](docs/server-deployment.md)、[用户手册第 7.1 节](docs/user-manual.md)。
- 对其他组员（请评审）：
  - 3 号：规划总是按起终点外扩 1 公里（阶段 3 起为 3 公里）取路网，不再使用地图上已加载的范围。算法未改；同一区域内的规划比以前慢几十到一百多毫秒。
  - 5 号：`TilePyramid` 拆成拼接和瓦片来源两部分，绘制代码移到 `LocalTiles.cpp`，内容未改；`MapView` 改用 `MapDataSource`。
  - 2 号：只读使用现有接口，无改动。
- 测试：全量 CTest 49/49。真实数据下，在线与离线的 180 张瓦片逐像素相同，360 对起终点结果全部相同。
- 第 7 节：不触发，未更换算法。Navit 对标：`NAVIT-20261224-1-planning-area-02`，**受阻**，本组改动前后已测，Navit 未测。
- 未实现：在线导航（阶段 3）、文字指令接口（阶段 4）、安卓（阶段 5）；在线地图不支持 3D、轨迹匹配和语音查找地点。未测：局域网、公网、多客户端、真实桌面人工操作。
- 外扩距离：1 号决定由 1 公里改为 3 公里，已在阶段 3 开始时修改，见方案第 12.5 节。
- 日志 ID：ai_log 对话编号 69。未提交 Git。

### 2026-12-24：服务端与客户端改造——阶段 3 在线导航会话（影响 3、4、5 号）

- 负责人：1 号。状态：阶段 3 已实现；1 号于同日回复“开始阶段 4”。
- 能力：在线地图可以导航，包括偏航重算、转弯和限速播报、到达、暂停、断线重连；服务端最多同时 8 个会话，闲置自动结束。
- 代码：`src/app/NavigationRun.*`（一次导航的统一接口与本机实现）、`src/remote/RemoteNavigationRun.*`、`src/server/NavigationSessions.*`、`src/server/PlannedRoutes.*`、`src/protocol/NavigationProtocol.*`。文档：[方案第 13 节](docs/server-plan.md)、[接口第 7 节](docs/server-api.md)、[部署](docs/server-deployment.md)、[用户手册第 7.1 节](docs/user-manual.md)。
- 对其他组员（请评审）：
  - 3 号：规划改为外扩 3 公里取路网；会超出路网上限的较长路线用 1 公里。使用 A* 且没有准备过其他算法时，不再调用 `RoadModel::prepare()`，因为服务端的会话会共用路网。
  - 4 号：匹配、偏航和重算的代码未改；`NavigationWorkflow` 增加“由服务端完成的导航”和“直接使用已规划路线”两个入口。已有测试 `rerouteStartsOnCurrentEdge` 的等待方式有漏洞，已修正。
  - 5 号：`SimulatedDrive` 只保留模拟车辆和拖动，匹配后的处理移到 `LocalNavigationRun`；瓦片缓存前复制一份图片，解决内存上涨。
- 跨组接口：没有新的跨组接口。路径与 G6 组的服务相同但字段不同，本服务不能代替 G6 联调。
- 测试：全量 CTest 50/50。真实湖北、新加坡道路上，在线与离线导航 2,896 步逐步相同（含 8 次重算）；8 个会话并发互不影响。定位均为模拟或人工构造。
- 第 7 节：不触发，未更换算法。Navit 对标：导航会话服务**未测**，尚未核查所用的 Navit 版本是否有对应的服务端功能，核查后补写比较或“不适用”依据；`NAVIT-20261224-1-planning-area-02` 已更新，新增 `NAVIT-20261224-1-tile-memory-03`，两份均**受阻**（Navit 未测）。
- 未实现：文字指令接口与语音查找地点（阶段 4）、安卓（阶段 5）；在线地图不支持 3D 和轨迹匹配。未测：真实 GeoClue2、局域网、公网、HTTPS 代理、多台客户端、长时间运行、真实桌面人工操作。
- 下一步：阶段 4，见下一条记录。
- 日志 ID：ai_log 对话编号 69。未提交 Git。

### 2026-12-24：服务端与客户端改造——阶段 4 文字指令与在线语音（影响 2、4、5 号）

- 负责人：1 号。状态：阶段 4 已实现；1 号于同日回复“准备阶段5”。整个改造仍在进行中。
- 能力：在线地图可以用语音查找地点、设置起终点和导航，24 种指令与离线一致；更换目的地和清除路线先确认（离线也一样）；断网时 13 种固定指令仍可用；录音不离开本机。
- 代码：`src/app/voice/VoiceInterpreter.*`（理解一句话，离线与服务端共用）、`src/app/voice/VoiceCommands.*`（规则表）、`src/protocol/VoiceProtocol.*`、`src/app/MainWindowVoice.cpp`、`resources/voice/`（规则与例句）。文档：[方案第 14 节](docs/server-plan.md)、[接口第 8 节](docs/server-api.md)、[用户手册第 5、7.1 节](docs/user-manual.md)。
- 对其他组员（请评审）：
  - 5 号：地图页增加语音确认条，样式沿用导航栏，见 design.md v1.15。
  - 4 号：导航流程未改。修正了导航中用语音换目的地时从最初起点规划的问题，现在从车辆位置出发。
  - 2 号：只读使用地点数据，无改动。
- 跨组接口：没有新的跨组接口；X09 沿用本组的本地语音，未改动。
- 测试：全量 CTest 51/51。在线与离线 462 次对比、真实数据 384 次对比全部相同；抓包确认没有上传录音。语音为合成语音。
- 第 7 节：不触发，未更换算法；解析规则改为表格后，与原解析在 60 万句随机文字上结果相同。Navit 对标：**未测**，尚未核查所用的 Navit 版本是否有语音指令功能，核查后补写比较或“不适用”依据。
- 未实现：安卓客户端（阶段 5）；在线地图不支持 3D 和轨迹匹配。未测：真人说话、真实麦克风、嘈杂环境、局域网、公网、真实桌面人工操作。
- 下一步：阶段 5，见下一条记录。
- 日志 ID：ai_log 对话编号 69。未提交 Git。

### 2026-12-24：服务端与客户端改造——阶段 5 安卓客户端

- 负责人：1 号。状态：**代码已写完，电脑上的测试已通过，待真手机验证**。1 号于同日回复“同意，按推荐开始”。
- 能力：Kotlin 应用，在线底图、搜索、规划、导航、断线重连、模拟行驶、本机语音识别与播报、收藏、明暗主题。只做在线功能。
- 代码：`android/core/`（接口客户端、导航会话、语音规则、应用状态，与安卓系统无关）、`android/app/`（界面、MapLibre、定位、Vosk、播报、前台服务）。独立的 Gradle 工程，不加入 CMake。语音规则和模型构建时从仓库现有目录复制，没有第二份。
- 文档：[方案与进展](docs/android-plan.md)、[使用与测试](docs/android-client.md)、[design.md 第 10 节](design.md)。
- 对其他组员：没有改动 2、3、4、5 号的代码，没有新的跨组接口。Linux 端修复了在线导航到达瞬间断网时丢失“到达”的问题（`src/remote/RemoteNavigationRun.cpp`，1 号负责）。
- 测试：`android/core` 36 项、界面 7 项通过，服务端为真实的 `p1-map-server`；Linux 全量 CTest 51/51。
- 第 7 节：不触发，没有新增或更换算法。Navit 对标：**未测**，等手机可用后核查 Navit 安卓版能否装在同一台手机上。
- 未测：真手机上的底图显示、GPS、麦克风、播报、熄屏导航、内存与耗电；局域网、公网。
- 下一步：1 号配对手机，在真机上验收。
- 日志 ID：阶段 5 完成时写入 ai_log。未提交 Git。

### 2026-12-24：公开发布 1.0.0

- 负责人：1 号，按其要求新建公开仓库 `wshyjdez-prog/p1-navigation` 并发布两个客户端的下载。原仓库 `wshyjdez-prog/navigation` 不变。
- 安装包：`packaging/linux/build-deb.sh` 生成 Ubuntu 24.04 安装包（桌面程序、地图服务端、FMM、Vosk）；安卓预览版用 `:app:assembleRelease` 构建，以调试密钥签名。
- 许可：zh_CN-huayan 音色的 MODEL_CARD 标注许可证为“Unknown”，所以音色和 Piper 不随安装包提供，由 `p1-navigation-install-voice` 从原始来源下载。其他组件见 `packaging/linux/third-party.txt`。仓库本身没有设置许可证，需要全组商定。
- 验证：安装包在隔离环境（看不到源码目录和本机 FMM）中启动桌面程序，并用其中的服务端走完一次新加坡导航；`apt` 模拟安装的依赖齐全。未测：在另一台干净的 Ubuntu 上实际安装；安卓真机。
- 日志 ID：不单独记录。

### 2026-12-24：桌面客户端界面改版（1 号，跨模块改 5 号地图页与渲染，影响 2 号、4 号）

- 负责人：1 号。状态：**功能已完成，待组员人工验收**；Navit 对标受阻。参考组员提供的《P1 导航界面交互演示》视频，按要求忽略避开拥堵。
- 能力：
  - 启动即地图，底部导航栏切换地图、收藏、历史、离线地图、设置；导航时换成行程栏。数据导入、语音设置、算法实验、组件预览移到“设置 → 数据与工具”。
  - 输入即搜索 → 目的地卡（地址、收藏、拖动地图调整落点）→ 两条路线比较 → 导航（转向卡、限速、车道、当前道路、行程栏）→ 到达。
  - 新的明暗主题、切角面板、线条图标和底图颜色；3D 导航中路线画在地面上。
- 代码：
  - 公共组件：`src/ui/common/` 的 `Panel`、`NavBar`、`Icons`（新增），`Theme`、`Components`、`MapColors`（修改）；图片在 `resources/ui/`。
  - 地图页：`src/ui/map/` 的 `MapOverlays`（面板）、`MapPainting`（绘制，自 `MapView.cpp` 拆出）、`MapView.cpp`（流程）。
  - 窗口与页面：`src/app/MainWindow.*`；`src/app/user/UserPage.*` 由一个页面拆成 `FavoritesPage`、`HistoryPage`。
- 接口：`RouteGuidance` 新增 `roads`（道路名、车道数、行驶方向上的转向箭头）、`laneServes()`、`roadAt()`；`RouteLine` 新增 `casing`、`arrows`。没有改变已有字段，没有新的跨组接口，没有更换算法。
- 数据说明：路线卡都是实际计算结果（改版时为两张，后来增加到四张，见下一条记录）。湖北几乎没有车道标注，车道面板主要在新加坡出现。
- 对其他组员的影响：
  - 5 号：地图页、标记、路线和底图颜色都有改动，请评审。瓦片样式版本改为 11，旧瓦片自动重新生成一次。道路颜色规则由“全灰色、街道级统一颜色”改为“主要道路始终黄色”。轨迹匹配线由橙色改为紫色，以便与黄色道路区分。
  - 2 号：导入页只换外观，入口移到设置；收藏与历史仍经 `UserStore`。
  - 4 号：状态机和偏航未改；定位来源改在路线面板选择，左上角始终显示。
  - 安卓：界面没有改版；服务端升级后，它的底图会变成新颜色。
- 修复：替换地图页后，窗口仍访问已销毁的旧页面（改版中由测试发现）。
- 验证：全量 CTest 47/47（原有用例按新界面更新，新增底部导航、车道方向、车道适用 3 项）；软件 OpenGL 下 GPU 与 CPU 绘制一致、3D 导航用例通过；湖北、新加坡真实数据走完规划、导航、到达；明暗主题和 1024×720 已截图核对，见 [截图](docs/verification/ui-video-redesign/)。
- 性能：从进程开始到首帧中位 283 → 244 ms，见 [NAVIT-20261224-1-ui-redesign-04](docs/benchmarks/navit/NAVIT-20261224-1-ui-redesign-04.md)。
- 未验证：真实 GPU 上的画面与帧率、200% 字号、真人语音、真实定位下的完整操作。在线导航没有车道和当前道路名，服务端尚未提供（同日已补上，见“在线 3D 视图与导航”）。
- 下一步：5 号、2 号评审。
- 日志 ID：`20261224-1-ui-redesign-06`（ai_log 对话 70）。未提交 Git。

### 2026-12-24：“时间最短”“少红绿灯”路线（1 号，跨模块涉及 3 号、2 号、4 号、5 号）

- 负责人：1 号；算法主责 3 号。状态：**功能已完成，待组员人工验收**；Navit 对标受阻。
- 能力：路线面板最多比较四种路线：时间最短、少红绿灯、路程最短（原“行车路线”）、一般路线；走同一条路的合成一张卡。偏航重算、在线地图和安卓同样支持。默认路线模式不变。
- 算法（`DEC-20261224-1-route-options-01`，组员最终选 **A**）：两种目标各用一套代价建 CH。少红绿灯按每个信号路口多花 30 秒计算，总用时不超过最短用时的 1.25 倍。方案 C 和试验代码已删除，源码存入证据目录。
- 代码：
  - 算法：`src/algorithms/roadmodel/`（`Profile::Fastest`、`FewerSignals`，每条边的代价）。
  - 代价：`src/app/DrivingCosts.{h,cpp}`（通行时间、信号路口）。
  - 规划与重算：`src/app/RoutePlanning.*`、`RoutingProfile.*`、`NavigationWorkflow*.cpp`、`guidance/RouteGuidance.*`。
  - 界面：`src/ui/map/MapView.cpp`、`MapOverlays.*`、`MapPainting.*`，`src/ui/common/MapColors.*`。
  - 服务端与客户端：`src/protocol/`、`src/server/`、`src/remote/`、`android/`。
- 数据：导入程序新增 `traffic_signals` 表，由 `ImportedDataset::hasTrafficSignals()` 判断有没有。**2026-12-24 之前导入的地图要重新导入**，才能使用“少红绿灯”；其他路线不受影响。
- 接口：`GET /datasets` 新增 `routeModes`；`POST /routes` 的 `mode` 新增 `fastest`、`fewerSignals`，响应新增 `estimatedSeconds`、`signalJunctions`。旧客户端和 1.0.0 服务端仍可互用，见 [接口文档](docs/server-api.md)。语音协议未变。X04 沿用 G4 内核，源码未修改。
- 对其他组员的影响：
  - 2 号：导入程序和数据表有新增，请评审。
  - 3 号：`RoadModel` 新增两种计算目标和 `driving_costs`；`RoutePath` 新增 `travel_seconds`、`signal_junctions`。请评审。
  - 4 号：偏航重算沿用所选模式，剩余时间改为按限速估算。
  - 5 号：路线卡最多四张，新增 `routeShort`、`routeAny` 两种颜色，见 design.md。
- 验证：
  - 419 对真实起终点与独立参照核对，结果不符 0，违规 0，超过 1.25 倍 0。
  - 全量 CTest 48/48；安卓测试通过，包括连接真实服务端和两份真实地图。
  - 在线与本地对照（湖北 240 对、新加坡 80 对）全部相同；偏航重算新增用例 `rerouteKeepsTheRouteMode`。
  - 湖北、新加坡真实地图的明暗主题和 1024×720 已截图核对，见 [截图](docs/verification/ui-video-redesign/)。
- 性能：同时比较四种路线比只算一条多花 4 ms（武汉）或 13 ms（新加坡）。后台准备两种新路线约 8.5 / 1.5 秒，增加 88 / 63 MiB 内存。Navit：时间最短受阻未测，少红绿灯不适用，见 [NAVIT-20261224-1-route-options-05](docs/benchmarks/navit/NAVIT-20261224-1-route-options-05.md)。
- 限制：
  - 时间是按限速估算的，不含等灯和路况，没有与实际行车对照。湖北大部分道路没有限速标注，用的是同级道路的常见限速。
  - 湖北的红绿灯标注很少（武汉 20 km 见方内 263 个路口），只能避开已标注的。
  - 较长路线只能载入起终点外 1 公里的道路，偶尔会错过更快的绕行道路。
- 未验证：安卓真机（没有重新生成安装包）；已发布的 1.0.0 没有更新。
- 下一步：1 号人工验收；2、3、4、5 号评审。
- 日志 ID：`20261224-1-route-options-07`（ai_log 对话 71）。未提交 Git。

### 2026-12-24：安卓客户端界面改版（1 号）

- 负责人：1 号。状态：**功能已完成，待真机验收**。
- 能力：
  - 与桌面端 2.0 相同的风格：明暗配色、切角面板、深蓝色条、线条图标和应用图标。
  - 底部导航栏切换地图、收藏、设置和语音助手；收藏由设置页移到单独的页面，删除前要确认。
  - 地图页分五个阶段：浏览、选好地点、路线方案、导航、到达。路线卡并排比较，点一张直接换路线，不再重新规划；导航时新增限速牌、接近转弯的进度和“全览”。
  - 新增横屏和平板布局。
- 代码：`android/app/src/main/kotlin/p1/nav/app/` 的 `Theme`、`Components`、`MapScreen`、`SearchScreen`、`SettingsScreen`、`MapStyle`、`MapPane`、`MainActivity`（修改），`RoutePanels`、`DrivePanels`、`FavoritesScreen`、`Marks`（新增）；`android/core/` 的 `Navigator`（修改）、`RouteDetails`（新增）。
- 接口：服务端没有改动。客户端开始读取 `/routes` 已有的 `speedLimits`；规划一次后，会接着请求其他模式的路线用于比较，每次最多多 3 个请求。没有更换算法，第 7 节不触发。
- 对其他组员的影响：无代码影响。桌面端以后改颜色时，要同时改 `Theme.kt`，见 [design.md 第 10 节](design.md)。
- 验证：
  - `:core:test` 39 项、`:app:testDebugUnitTest` 13 项通过，包括连接真实服务端，以及湖北、新加坡真实地图各走完一次；调试安装包可以构建。
  - 新增用例：路线合并、直接换路线、停止后重新比较、限速、横屏、导航栏、收藏删除确认、地图标记和路线颜色。
  - 明暗主题、横屏和 1.5 倍字号已截图核对，见 [截图](docs/verification/android-redesign/)。截图的界面由测试在电脑上渲染，行程数字是测试数据；背景是服务端生成的真实底图，其中的路线和标记由脚本按相同颜色画上，**不是手机地图控件的画面**。
- Navit 对标：**未测**，等手机可用后核查 Navit 安卓版能否装在同一台手机上。
- 未验证：安卓真机，包括地图控件里的路线、箭头、标记和手势。没有发布新安装包，已发布的 1.0.0 仍是旧界面。
- 下一步：1 号连接手机验收。
- 日志 ID：`20261224-1-android-redesign-08`（ai_log 对话 72）。未提交 Git。

### 2026-12-24：在线 3D 视图与导航（1 号，跨模块改 5 号渲染，影响 2 号、3 号、4 号）

- 负责人：1 号。需求原文“开通服务端的3D视图和导航功能”，范围由 1 号确认为服务端、Linux 桌面端和安卓。状态：**服务端与桌面端功能已完成，待 5 号评审和真实显卡验证；安卓待真机验收**。
- 能力：
  - 服务端提供 3D 建筑和地名瓦片（`.mvt`），路线附带道路名、车道数和各车道方向。
  - 桌面端的在线地图可用 3D 城市图层和 3D 导航，显示当前道路名、车道面板和 3D 路面，与离线地图相同。
  - 安卓新增 3D 城市图层、自动进入的 3D 导航、车辆平滑移动、当前道路名和车道。
  - 1.0.0 版服务端没有这些数据：客户端保持平面地图，点 3D 时说明原因。
- 代码：
  - 服务端：`src/server/` 的 `OnlineMaps`、`MapServer`、`PlannedRoutes`；协议在 `src/protocol/` 的 `VectorTile`（新增，瓦片格式的读写）、`MapProtocol`、`Protocol`。
  - 地图库：`src/ui/map/` 的 `BuildingIndex`（自 `BuildingStore` 拆出，服务端可用，不依赖 OpenGL）、`MapVectorTile`（新增）、`BuildingStore`、`LocalTiles`、`AreaLabels`、`MapPainting`、`MapView`。
  - 桌面在线：`src/remote/` 的 `RemoteMap`、`RemoteNavigationRun`；`src/app/` 的 `MapDataSource`、`NavigationWorkflow`。
  - 安卓：`FollowCamera.kt`（新增，镜头与车辆移动）、`MapStyle`、`MapPane`、`MapScreen`、`DrivePanels`、`Marks`、`Components`、`Theme`、`MainActivity`；`android/core/` 的 `Model`、`ApiClient`、`RouteDetails`。
- 接口：只增加字段和地址，旧客户端不受影响。`/datasets` 新增 `vectorTiles`，新增 `/tiles/{dataset}/{z}/{x}/{y}.mvt`，路线新增 `roads`；见 [接口文档](docs/server-api.md) 第 3、4.1、6 节。没有新的跨组接口，不代替 G6 联调。
- 未走第 7 节多方案对比：没有新增或更换算法，建筑索引、绘制和名称避让沿用原有实现，瓦片采用公开的标准格式。
- 对其他组员的影响：
  - 5 号：`BuildingStore` 现在从 `BuildingSource` 取数据，本地和在线各一个实现；倾斜地图的来源文字改由地图自己提供；3D 建筑的重试提示不再盖住导航提示。请评审。
  - 2 号：离线地图和导入格式不变。建筑高度文件的读取移到 `BuildingIndex`，服务端也会用到。
  - 3 号、4 号：算法、匹配、状态机和偏航都没有改动；服务端把已有的 `RouteGuidance::roads` 发给客户端。
- 验证：
  - 全量 CTest 48/48；新增用例包括瓦片格式（含截断和 2 万次随机篡改）、在线与离线 3D 一致、断网恢复、旧服务端、道路名与车道。软件 OpenGL 下另跑 3D 建筑、在线窗口和在线导航窗口用例，均通过。
  - 真实数据：湖北 2,860 栋、新加坡 31,795 栋建筑的 3D 网格与离线逐字节相同；两座城市各 30 条路线的道路名、车道和转弯相同（行车模式的限速也相同）。
  - 桌面真实窗口连接真实服务端进程，在两座城市完成 3D 城市图层和 3D 模拟导航。
  - 安卓：`:core:test` 40 项、`:app:testDebugUnitTest` 18 项通过，两份真实地图各走完一次导航，调试安装包可以构建。
  - 截图：[online-3d](docs/verification/online-3d/README.md)。安卓的地图部分由网页版 MapLibre 加载同一份样式画出，**不是手机画面**。
- 修复：导航中服务器断开时，“3D 建筑暂时无法加载”会盖住“请重新开始”。另外放宽了 3D 窗口测试中比例尺的像素判断，原来在 1 倍屏上会误报失败。
- 性能：首次准备 3D 建筑每座城市约 0.5 秒；16 级瓦片中位 1.2 / 14.9 KiB、1.2 / 3.4 毫秒（湖北 / 新加坡）；软件 OpenGL 下在线 3D 导航约 31 / 28 帧/秒。Navit 对标：在线提供 3D 数据不适用，帧耗时受阻，见 [NAVIT-20261224-1-online-3d-06](docs/benchmarks/navit/NAVIT-20261224-1-online-3d-06.md)。
- 未验证：安卓真机（3D 画面、手势、帧率、耗电）、真实显卡、真实定位、局域网与公网。没有发布新版本，已发布的 1.0.0 不含本功能。
- 未实现：安卓没有 3D 路面和车道线；在线地图仍不支持轨迹匹配；“一般路线”在线导航不显示限速牌（接口原有约定，离线会显示）。
- 下一步：5 号评审；1 号连接手机验收。
- 日志 ID：`20261224-1-online-3d-09`（ai_log 对话 73）。未提交 Git。

### 2026-12-25：公开发布 1.1.0

- 负责人：1 号。内容为 1.0.0 之后的四项更新：桌面界面改版、“时间最短”与“少红绿灯”路线、安卓界面改版、在线 3D 视图与导航，见以上各条记录。1.0.0 的下载保留。
- 安装包制作方法、签名方式和语音资源的处理与 1.0.0 相同。
- 升级说明：旧地图须重新导入，才能使用“少红绿灯”。
- 未测：在另一台干净的 Ubuntu 上实际安装或升级；安卓真机。
- 日志 ID：不单独记录。

### 2026-12-26：离线地图差量更新与中断恢复（1 号，跨模块改 2 号存储）

- 负责人：1 号；模块主责 2 号，待评审。状态：**功能已完成**；Navit 联网取图对标受阻。已随 1.2.0 发布。
- 来历：与 NavStore 对比后不替换，选方案 B；差量算法经试验选 B2（zstd 二进制差量）。确认原文：“方案 B，试验 B1 和 B2”“选 B2”。见 [Comparison.md](Comparison.md)、`DEC-20261226-1-map-delta-01`。
- 能力：
  - 更新地图时只下载与上一版的差量：湖北由 281.2 MB 降到 4.7 MB。差量不可用时自动下载整份。
  - 更新或安装中途被强制结束后，下次启动清理残留目录，已下载的内容直接使用；新旧目录换名之间中断时恢复旧版。
  - “离线地图”页显示实际要下载的大小。
- 代码：`src/pal/linux/storage/FileDelta.*`、`PackageUpdate.*`、`OfflinePackageStore.*`；`src/server/DatasetPublisher.*`、`DatasetCatalog.*`、`MapServer.cpp`；`src/remote/HttpPackageSource.cpp`；`src/protocol/Protocol.*`。
- 契约（只增加可选内容）：`OfflineFileInfo::deltas`、`PackageUpdatePlan::deltaSavedBytes`；服务端接口 `GET /datasets/{id}/deltas/{sha256}`。与 1.1.0 的客户端、服务端互通。
- 新依赖：libzstd（构建需要 `libzstd-dev` 1.4.0 或更高，本机 1.5.5）。其他成员更新代码后要先安装。
- 验证：全量 CTest 48/48；存储测试在 ASan/UBSan 下 41/41；真实湖北数据的互通、限速、强杀、磁盘写满、内存受限和桌面完整流程都通过，见 [数据](docs/benchmarks/trials/DEC-20261226-1-map-delta-01/results-final.txt)。
- 限制：只提供由上一版更新的差量，隔了几版的用户下载整份。未测真实公网下载和重新制作的安装包。
- X07：接口方案不变。NavStore 是否为 G7 的交付、任务书“调用 G7 组方案”如何满足，待向 G7 或老师确认。
- 下一步：2 号评审；发布下一版安装包和服务端。Navit：`NAVIT-20261226-1-map-delta-01`（受阻/不适用）。
- 日志 ID：`20261226-1-offline-storage-compare-01`。

### 2026-12-26：语音识别与地名容错（1 号）

- 负责人：1 号。状态：**功能已完成**，真人语音和安卓手机未测。已随 1.2.0 发布。
- 方案：`DEC-20261226-1-voice-asr-01` 选定 A，确认原文：“现在选 A”。保留 Vosk，增加多候选和限定词表，地名按读音查找；B（sherpa-onnx）已删除。
- 能力：
  - 口述地名听错时，按读音在地图里找到正确的地点，不确定时先问“你是说……吗？”。桌面离线、在线和安卓做法相同。
  - 新增“从武汉大学到黄鹤楼”，共 25 种指令。
  - 修复：听错时退回最近的同类地点；稍远的同名地点找不到；“不要停止导航”会停止导航。
- 结果（合成语音）：新生成的 960 段做对 97.4%，其中约三分之一会先问一句；直接做错 1 段。接入前的程序在另一批 728 段上为 43.5%，接入后同一批为 96.8%。见 [试验结果](docs/benchmarks/trials/DEC-20261226-1-voice-asr-01/results.txt)。
- 代码：`src/pal/linux/voice/`、`src/app/voice/`（新增 `VoiceSound.*`）、`src/app/MainWindowVoice.cpp`、`src/protocol/`、`src/server/MapServer.cpp`；安卓 `VoskEars.kt`、`VoiceRules.kt`、`Navigator.kt`。
- 契约：`p1_voice_set_vocabulary`、事件字段 `candidates`；`/voice/commands` 增加可选的 `alternatives`；新接口 `POST /datasets/{id}/pois/names`；规则文件升为版本 2。见 [接口文档](docs/server-api.md)。
- 新依赖：`third_party/cpp-pinyin`（词典为 CC BY-SA 4.0，说明已写入安装包）、`third_party/rapidfuzz-cpp`，都已放进仓库，不需要下载；构建时需要 Python 3（统一环境自带）。
- 验证：全量 CTest 48/48；三组语音测试在 ASan/UBSan 下通过；安卓 59/59（电脑上运行）；真实湖北、新加坡地图上在线与离线结果相同。
- 影响：2、3、4、5 号的模块没有改动。
- 下一步：1 号用真人录音复测（[清单](docs/benchmarks/trials/DEC-20261226-1-voice-asr-01/recording-list.md)），并在安卓手机上试用。
- Navit：`NAVIT-20261226-1-voice-asr-01`（不适用）。日志 ID：`20261226-1-voice-asr-01`。

### 2026-12-26：项目整体清理（1 号，跨模块涉及 2、3、4、5 号）

- 负责人：1 号，用户授权检查整个项目。状态：**已完成**。界面、接口和算法选择都不变。已随 1.2.0 发布。
- 删除的文件：
  - `src/ui/map/MapDemoWidget.*`、`MapRegionLoader.*`：已被现在的地图页和瓦片取代，程序不再使用。
  - `member-2-ai-log.md`、`member-2-project-status.md`：`ai_log.md` 与本文件的旧副本；`tools/verify-team-desktop.py`：只能用于旧虚拟机。三个都由组员 1 选定删除。
  - 本机 `third_party/voice/corpus/`（201 MB 合成语音，不在 Git 中），由组员 1 选定删除。
- 删除的代码：约 40 个没有任何程序或测试调用的函数和成员，83 处多余的头文件引用。
- 合并的重复实现：存储模块的保留文件名与路径比较、两点距离、瓦片编号、地名搜索范围、FMM 命令行参数、OSMX 导入结果。`src/navigation/CMakeLists.txt` 改用公共函数登记测试，测试项不变。
- 去掉的重复计算：
  - 3D 导航每帧不再为统计标记数量重建整条路线，也不再重复计算已驶过的路段。这部分每帧耗时：2000 点路线由 42.5 µs 降到约 0.2 µs，20000 点由 430 µs 降到约 0.3 µs。这不是整帧耗时。
  - 打开刚导入的 OSMX 地图不再重新解析：4 万节点由约 54 ms 降到 33 ms；连续导入并打开 5 张后，内存增量由约 82 MB 降到 64–71 MB。
  - 打开标准 OSM 地图时，不再把路网另存在内存共享区（原来最多留 4 份）。
  - 生成底图时，每个画面只查询一次道路数量，原来每次刷新都查。
- 测量方法：同一程序分别链接清理前后的代码，Release 构建，合成数据，无界面；每帧部分取 2000 次的中位数，打开地图取 5 张的中位数，各重复 3 轮。
- 验证：全量 CTest 52/52（已配置真实 FMM、常驻匹配程序与示例数据），新增用例 `osmxIsParsedOnce`；`BUILD_TESTING=OFF` 的发布配置可以构建和安装；安卓电脑端测试 59 项，57 通过、2 项因需要真实地图数据而跳过。
- 保留未删，需要对应组员决定：
  - 3 号：FMM 常驻进程代码（`ResidentFmmSession`、`Guard`、`Worker`），正常使用中不启动。
  - 4 号：`NavigationSession`、`NavigationStateMachine`、`G6NavigationClient` 等，主程序没有使用，属于作业交付内容且有测试。
  - 写进接口文档但目前没人调用的函数，如 `OsmxDataset::nodeHasTag`、`roadClassName`。
- 影响：
  - 2 号：`src/pal/linux/storage/`、`src/data/`。删除 `SqliteStatement` 的 BLOB 读写与 `reset()`、`UserDataStore::schemaVersion()`、`pendingTasks()` 等未用接口。
  - 3 号：`FmmClient.cpp`、`Validation.h` 及测试的头文件引用。
  - 4 号：删除 `NavigationStateMachine::setClockForTest()`、`GeoProjector::definition()` 等未用接口，`CMakeLists.txt` 改写。
  - 5 号：删除上面两个地图文件；`MapPainting` 新增 `sceneMarkers()`。
- 未测：真实 GPU 上的整帧耗时；安卓真机。
- Navit：清理的是内部重复计算，没有新做对标；地图帧耗时对标仍受阻，见 `NAVIT-20261224-1-navigation-3d-01`。
- 日志 ID：`20261226-1-project-cleanup-01`。

### 2026-12-26：客户端与服务端通信测试和修复（1 号，影响 5 号）

- 负责人：1 号。状态：**已完成**，安卓真机和公网 HTTPS 代理未测。接口路径和字段不变，新旧版本可以混用。已随 1.2.0 发布。
- 修复的问题，数据为真实湖北、新加坡地图，本机实测：

| 问题 | 修复前 | 修复后 |
| --- | --- | --- |
| 服务端最多 64 个连接，约 7 个客户端就占满，新客户端收到 503 | 70 个连接中 7 个被拒 | 上限 256；16 个客户端共 240 个连接全部正常 |
| 发布地图时，服务端核对新文件，所有请求都停住（文件越大越久） | 每次约 1.4 秒 | 后台核对；取列表最慢 4 ms，搜索最慢 8 ms |
| 换了网络后旧连接不通也不报错，桌面客户端逐个试完才恢复 | HTTP 27 秒；经 HTTP/2 代理 35 秒内没有恢复 | 第 2 次请求即恢复，约 4.6 秒 |
| 同上，安卓客户端 | HTTP/1.1 33 秒；HTTP/2 60 秒内没有恢复 | 8.3 秒；19.7 秒 |
| 同上，桌面端导航中的语音播报 | 25 秒内没有恢复 | 位置 9.2 秒，播报 11.6 秒 |
| 网络慢时底图每 20 秒从头再来，永远取不全 | 400 kbps 时前 6 张全部失败 | 12 张 48 秒取全，没有失败 |
| 安卓的访问令牌含中文或全角字符时，网络线程抛出异常，应用会退出 | 会抛出 | 提示重新填写 |

- 服务端没有请求时也每 2 秒查看一次地图目录，发布后第一个取列表的客户端就能看到新版本。
- 另外修复：瓦片中不认识的几何类型没有检查就转成枚举；安装包没有声明 `libssl3t64` 和 `ca-certificates`，精简系统上可能连不上 HTTPS；把 https:// 用在没有启用 HTTPS 的端口时，错误说明只提证书。
- 代码：`src/remote/ApiClient.*`、`src/server/`（`DatasetCatalog`、`OnlineMaps`、`HttpServer.h`、`MapServer.cpp`）、`src/protocol/VectorTile.cpp`、安卓 `ApiClient.kt`、`NavigationSession.kt`、`packaging/linux/build-deb.sh`。
- 约定变化：瓦片改为连续 20 秒没有进展才放弃，不限总时长；下载刚更新、还没核对完的地图时返回 503 `MAP_PREPARING`。见 [接口文档](docs/server-api.md) 第 1.2–1.4 节。
- 验证：全量 CTest 52/52（真实 FMM 与示例数据）；新增 11 项测试，其中桌面端与服务端的 5 项在旧行为下全部失败；安卓 64 项，62 通过、2 项因需要真实地图数据而跳过；服务端与在线测试在 ASan/UBSan 下通过；默认跳过的真实地图在线测试（窗口流程、路线、导航、语音、底图逐像素比较）通过。新客户端配 1.1.0 服务端、1.1.0 桌面客户端配新服务端都正常。
- 压力与稳定性：约 7200 次随机和损坏的请求没有造成崩溃或 500；连续 4 分钟 674 次导航、550 次长途规划，内存稳定在约 1.3 GB。
- 未测：安卓真机；真实公网 HTTPS 代理（nginx、Caddy）；IPv6（本机没有）；GPU 上的在线 3D 窗口；安卓地图控件在慢网络上的实际表现。
- 已知限制：服务器更新地图后，桌面端要在“离线地图”页重新打开这张地图，安卓端会自动重新载入。
- Navit：不适用。Navit 0.5.7 是单机程序，没有对应的服务端通信。
- 日志 ID：`20261226-1-online-test-01`。

### 2026-12-26：公开发布 1.2.0

- 负责人：1 号。内容为 1.1.0 之后的更新：客户端与服务端通信修复、离线地图差量更新与中断恢复、语音地名容错、项目整体清理，见以上各条记录。1.0.0 和 1.1.0 的下载保留。
- 安装包制作方法、签名方式和语音资源的处理与 1.1.0 相同；Linux 安装包新增依赖 `libssl3t64`、`ca-certificates`。安卓 `versionCode` 为 3。
- 升级说明：服务端也应升级，连接上限和发布地图时的停顿是服务端的问题。新旧版本可以互相连接。
- 验证：全量 CTest 52/52、安卓 62 项通过、2 项因需要真实地图而跳过；安装包在隔离环境（看不到源码目录和本机 FMM）中启动桌面程序，并用其中的程序发布湖北、新加坡地图，走完两地导航，按读音找到地点并生成差量；`apt` 模拟安装的依赖齐全；安卓包签名与 1.1.0 相同，可以覆盖安装。
- 未测：在另一台干净的 Ubuntu 上实际安装或升级；安卓真机。
- 日志 ID：不单独记录。

### 2026-12-27：圆角界面与七套主题（1 号，影响 5 号、2 号）

- 负责人：1 号。状态：**已完成**，真实 GPU 和安卓真机未测。已随 1.3.0 发布。
- 形状按用途分四种，桌面和安卓一致，规定见 [design.md](design.md) 第 5 节：
  - 胶囊：搜索框、按钮、输入框、状态条、提示条、导航栏选中项。
  - 圆：图标按钮、列表图标底、车速环。
  - 圆角：面板、卡片、列表行、菜单。
  - 路牌形（右上、左下斜切）：只用于转向卡和车道面板。
- 主题共七套：浅色为晴空（默认）、青山、晚霞、樱花；深色为夜航（默认）、墨金、星紫。
  - 桌面端在“设置 → 外观与启动”或地图右上角图层按钮的“更多操作 → 界面主题”中更换，安卓端在“设置”中更换，立即生效，重启后保留。
  - 日月按钮和语音“夜间模式”“白天模式”在最近用过的浅色与深色主题之间切换。
  - 底图仍只有浅色和深色两种，瓦片缓存和服务端接口不变。
- 同时修正：导入页在 1024 × 720 窗口中右侧内容被压扁，现在可以滚动；安卓大字号下“从我的位置出发”按钮显示不全；Wayland 下打开“更多操作”等子菜单时终端出现 `setGrabPopup` 提示（改版前就有，子菜单的窗口没有挂在上一级菜单上），改由 `roundMenu()` 在弹出前设置。
- 性能：地图每更新一帧都要重画浮层。圆角阴影起初让这一步慢了约一半，改为保留画好的底和阴影后，中位耗时由改版前的 9.5 ms 降到 2.7 ms（2 倍像素密度、离屏绘制）。
- 代码：
  - 桌面：`src/ui/common/`（`Theme`、`ThemePalettes.cpp`、`ThemePicker`、`Panel`、`Components`、`NavBar`）、`src/ui/map/`（`MapOverlays`、`MapPainting`、`MapView`）、`src/app/`（`MainWindow`、`main.cpp`、`ImportPage`）。
  - 安卓：`android/app/` 的 `Theme.kt`、`Components.kt`、`SettingsScreen.kt` 和各界面文件，`android/core/` 的 `Platform.kt`、`Navigator.kt`。
- 影响：
  - 5 号：`cutPath()`、`Panel::setCuts()`、`setAccent()`、`setOutline()` 和 `CutButton` 已删除，改用 `shapePath()`、`setShape()`、`setFocusRing()` 和 `ActionButton`。新增浮层应继承 `Panel`。
  - 2 号：偏好新增 `theme.lightName`、`theme.darkName` 两个键，存储接口不变。原有的 `theme.dark` 继续使用，1.2.0 保存的明暗设置能正常读取。
- 验证：
  - 全量 CTest 52/52（真实 FMM 与示例数据）；安卓 65 项，63 通过、2 项因需要真实地图而跳过。
  - 新增测试：七套主题的文字对比度不低于 4.5:1、控件边界不低于 3:1；换主题后面板和焦点描边都更新；旧版偏好能读取；子菜单挂在上一级菜单上。
  - 用真实湖北地图走完搜索、选目的地、规划和导航，检查各主题截图，见 [截图说明](docs/verification/themes-3/README.md)。
  - 在 GNOME Shell 46 的 Wayland 会话（无显示器、软件绘制）中打开真实窗口，用模拟鼠标走完各级菜单、右键菜单和换主题：位置正确，上述提示由 2 次变为 0 次。
- 测试不稳定项：`voice-adapter` 在一次全量运行中失败，合成的“开始导航”被识别成“还是导航”。语音代码本次没有改动，之后单独运行 21 次和再次全量运行都通过。
- 未测：真实 GPU；200% 字号；安卓真机；地图整帧耗时。
- Navit：形状与主题不适用，整帧耗时受阻未测，见 [NAVIT-20261227-1-themes-01](docs/benchmarks/navit/NAVIT-20261227-1-themes-01.md)。
- 下一步：在有 GPU 的电脑和安卓手机上人工查看。
- 日志 ID：`20261227-1-ui-themes-01`。

### 2026-12-27：公开发布 1.3.0（1 号）

- 负责人：1 号。内容为 1.2.0 之后的“圆角界面与七套主题”，见上一条记录。1.0.0 至 1.2.0 的下载保留。
- 发布页附 Linux 安装包、安卓安装包和 `SHA256SUMS.txt`。
- 制作方法、签名方式和语音资源的处理与 1.2.0 相同，Linux 依赖没有变化。安卓 `versionCode` 为 4，签名证书与 1.2.0 相同，可以覆盖安装。
- 验证：
  - 版本号改动后全量 CTest 52/52；安卓 65 项，63 通过、2 项因需要真实地图而跳过。
  - `apt` 模拟从 1.2.0 升级到 1.3.0 正常，不需要新增或删除其他软件包。
  - 在看不到源码目录和本机 FMM 的隔离环境中：桌面程序能打开 1.2.0 建立的数据；发布工具发布湖北地图，服务端返回真实路线；FMM 匹配程序用官方示例数据运行正常。
  - 在 GNOME Shell 46 的 Wayland 会话（无显示器、软件绘制）中，用安装包里的桌面程序打开湖北地图，完成设起终点、规划和模拟导航。
- 未测：实际安装或升级；真实 GPU；安卓真机。
- 日志 ID：不单独记录。

### 2026-12-31：参考苹果重新设计圆角（1 号，影响 5 号、2 号）

- 负责人：1 号。状态：**已完成**，真实 GPU 和安卓真机未测。已随 1.4.0 发布。
- 规则见 [design.md](design.md) 第 5 节，依据苹果 WWDC25 “Get to know the new design system”：
  - 圆角分三类：胶囊、固定圆角、同心圆角。嵌在里面的一层用外层半径减去间距，转角处间距处处相等。
  - 自绘控件改用连续圆角：直边到弧顶之间曲率逐渐变化，不像普通圆角那样突变。
- 界面变化：
  - 转向卡和车道面板去掉右上、左下的切角，改为大圆角，靠深色与其他浮层区分。
  - 浮层和卡片的圆角由 22 增至 28（安卓 26）；表单输入框由胶囊改为圆角 14；搜索框和按钮仍是胶囊（按钮随后改为小圆角矩形，见下一条记录）。
  - 下拉列表四角不再露出方形底色，选中行也有圆角。
  - 地图上的终点旗标由切角改为圆角。
- 代码：
  - 桌面：`src/ui/common/`（`Panel`、`Theme.cpp`、`Components`、`ThemePicker.cpp`）、`src/ui/map/`（`MapOverlays`、`MapPage.cpp`）、`src/app/`（`MainWindow.cpp`、`ImportPage.cpp`）、`src/pal/linux/renderer/LinuxRenderer.cpp` 的旗标形状。
  - 安卓：`Theme.kt`、`Components.kt`、`DrivePanels.kt`、`RoutePanels.kt`、`SettingsScreen.kt`、`SearchScreen.kt`、`MapScreen.kt`、`MapPane.kt`、`MainActivity.kt`。
- 影响：
  - 5 号：`Shape` 去掉 `cut`；`kTile`、`kSign`、`kSignTile` 已删除，改用 `inside(外层, 间距)`、`kBlock`、`kField`。`LinuxRenderer.cpp` 改了旗标的一个角，请 5 号知悉。
  - 2 号：导入页只改了日志框的圆角和内边距。
  - 安卓浮层的阴影用 `lifted()`，不用 `shadow()`。
- 过程中发现并避免的问题：
  - 样式表的 `combobox-popup: 0` 会让靠近屏幕底部的下拉列表弹到鼠标下面，松开鼠标就误选一项。没有采用，并加了测试。1.3.0 没有这个问题。
  - 在电脑上渲染安卓界面时，连续圆角的阴影在转角处出现折角，改为按普通圆角画阴影。
- 验证：
  - 全量 CTest 52/52（真实 FMM 与示例数据）；安卓 66 项，64 通过、2 项因需要真实地图而跳过。
  - 新增测试：两端的圆角连续、对称、不超出边界，内层半径按外层计算；下拉列表四角透明，弹出方式不变。
  - 真实湖北地图各阶段、各页面和安卓各界面的截图，见 [截图说明](docs/verification/apple-corners/README.md)。
  - 在 GNOME Shell 46 的 Wayland 会话（无显示器、软件绘制）中打开真实窗口，用模拟鼠标打开图层菜单和设置页的下拉列表，位置和选择正确。
- 性能：导航浮层重画一次的中位耗时由 2.7 ms 升到 2.9 ms（2 倍像素密度、离屏绘制）。
- 未测：真实 GPU；200% 字号；安卓真机；地图整帧耗时。样式表画的列表框、输入框和菜单仍是普通圆弧。
- Navit：形状不适用，整帧耗时受阻未测，见 [NAVIT-20261231-1-corners-01](docs/benchmarks/navit/NAVIT-20261231-1-corners-01.md)。
- 下一步：在有 GPU 的电脑和安卓手机上人工查看；需要发布时更新版本号并重新制作安装包。
- 日志 ID：`20261231-1-ui-corners-01`。

### 2026-12-31：底栏光照、渐变按钮与统一弹窗（1 号，影响 2 号、5 号）

- 负责人：1 号。状态：**已完成**，真实 GPU 和安卓真机未测。已随 1.4.0 发布。
- 界面变化（规则见 [design.md](design.md) 第 5、6 节）：
  - 底栏的地图、收藏、历史、离线地图、设置：选中时底边一条亮线，向上照出下窄上宽的梯形光；悬停时光较弱。
  - 文字按钮由胶囊改为小圆角矩形（桌面圆角 10，安卓 11；最初为 7 和 8，组员 1 看过后要求稍微圆一些），用渐变和投影分主次；危险操作为淡红。搜索框、状态、标签和图标按钮保持原来的形状。
  - 确认框、输入框、关于和导航演示窗口不再是系统样式：圆角浮层、带图标、中文按钮，打开时主窗口变暗。危险操作默认焦点在“取消”。
  - 输入框的右键菜单和提示气泡也套用主题，文字为中文。
- 代码：
  - 桌面：新增 `src/ui/common/Dialogs.h`、`Dialogs.cpp`；修改 `src/ui/common/` 的 `NavBar`、`Components`、`Theme.cpp`、`ThemePicker.cpp`、`Icons.cpp`、`Panel.h`，`src/ui/map/MapOverlays.cpp`，以及 `src/app/` 中原来使用系统弹窗的五个文件。
  - 安卓：`Theme.kt`、`Components.kt`、`SettingsScreen.kt`。安卓没有系统样式的弹窗，不用改。
- 影响：
  - 2 号：`ImportPage.cpp` 的删除确认框改用 `ui::ask()`，删除逻辑没有变化。
  - 5 号：地图浮层中的按钮随公共组件变化，地图绘制没有改。
  - 新弹窗用 `Dialogs.h`，不用 `QMessageBox`、`QInputDialog`。菜单和下拉列表自动套用样式，不再调用 `roundMenu()`、`roundCombo()`。
  - 界面加载 Qt 自带的中文翻译，安装包的推荐依赖增加 `qt6-translations-l10n`。没有装这个包时，右键菜单仍是英文，其他文字不受影响。
- 选择文件和文件夹的窗口仍由系统提供，样式随系统。
- 验证：
  - 全量 CTest 52/52（真实 FMM 与示例数据）；安卓 67 项，65 通过、2 项因需要真实地图而跳过。
  - 新增测试：光下窄上宽、下亮上淡；七套主题的按钮和底栏文字清楚；弹窗四角透明、按钮为中文、危险操作默认焦点在“取消”；右键菜单和提示气泡自动套用样式。
  - 在无显示器的 Wayland 会话中打开真实窗口，用模拟鼠标和键盘操作：清空历史取消后 4 条测试记录仍在，确认后为 0；收藏改名后保存成功；麦克风授权、右键菜单、提示气泡和下拉列表显示正确。
  - 截图见 [截图说明](docs/verification/nav-light/README.md)。
- 性能（与 1.3.0 比，2 倍像素密度、离屏绘制）：底栏重画一次的中位耗时由 1.2 ms 升到 1.8 ms，只在切换页面、悬停和改大小时重画；导航浮层由 2.7 ms 升到 2.9 ms，与上一条记录相同。
- 未测：真实 GPU；200% 字号；安卓真机；地图整帧耗时。
- Navit：外观不适用，整帧耗时受阻未测，见 [NAVIT-20261231-1-nav-light-01](docs/benchmarks/navit/NAVIT-20261231-1-nav-light-01.md)。
- 下一步：在有 GPU 的电脑和安卓手机上人工查看；需要发布时更新版本号并重新制作安装包。
- 日志 ID：`20261231-1-ui-light-dialogs-01`。

### 2026-12-31：精简界面文字，增加帮助弹窗（1 号，影响 2 号、3 号、5 号）

- 负责人：1 号。状态：**已完成**，真实 GPU 和安卓真机未测。已随 1.4.0 发布。
- 删去（规则见 [design.md](design.md) 第 1 节“页面上不写操作说明”）：
  - 所有页面标题下的说明；“时间按限速估算……”“还没有收藏……”“暂无历史……”“还没有下载地图……”等句子。
  - 数据存放位置：设置页的数据库路径、离线地图的保存位置、“保存在本机”标签、导入列表提示里的缓存路径。安卓的“只保存在这台手机上”等也一并删去。
- 帮助：页面右上角的问号按钮或 `F1` 打开弹窗，内容是快捷键、四条用法和版本号，代替原来的“快捷键”卡片和“关于当前版本”。安卓设置页也有问号，内容是手机上的用法。
- 保留：错误、进度、搜索无结果、按钮不可用的原因、麦克风授权、令牌未加密的提醒、安卓“关于”里的隐私说明和开源许可、地图版权。
- 代码：`src/app/MainWindow.cpp`（`showHelp()`）、`ImportPage.cpp`、`user/`、`voice/VoicePage.cpp`、`src/ui/map/`（`MapOverlays`、`MapView`、`MapPage`）、`src/ui/common/`（图标 `help`、按键样式 `keycap`）；安卓 `SettingsScreen.kt`、`Components.kt` 等七个文件和 `ic_help.xml`。
- 影响：
  - `MainWindow::registerPage()` 的参数没有变化，但“说明”不再显示，只供读屏软件使用。
  - 2 号：导入页去掉说明和空列表的提示行；列表项的缓存路径改存在 `Qt::UserRole`。
  - 3 号：算法页去掉说明；轨迹 CSV 的格式和内存指标的含义改为鼠标停留时显示。
  - 5 号：路线面板的说明行只在有情况时出现。
  - 删去不再使用的 `UserDataService::databasePath()`。
- 验证：
  - 全量 CTest 52/52；安卓 67 项，65 通过、2 项因需要真实地图而跳过。
  - 新增测试：六个页面上不出现这些句子和路径；程序注册的每个窗口快捷键都写在帮助里；安卓的用法只在帮助面板里出现。
  - 在无显示器的 Wayland 会话中，用模拟鼠标点问号、在地图页按 `F1`，弹窗都正常打开。截图见 [截图说明](docs/verification/ui-text/README.md)。
- 未测：真实 GPU；200% 字号；安卓真机。
- Navit：只改文字，没有可计时的等价任务，不适用，见 [NAVIT-20261231-1-nav-light-01](docs/benchmarks/navit/NAVIT-20261231-1-nav-light-01.md) 的补充。
- 下一步：各组员确认自己页面的文字；需要发布时更新版本号并重新制作安装包。
- 日志 ID：`20261231-1-ui-text-help-01`。

### 2026-12-31：公开发布 1.4.0（1 号）

- 负责人：1 号。内容为 1.3.0 之后的三次界面修改：连续圆角、底栏光照与渐变按钮及统一弹窗、精简文字与帮助弹窗，见前三条记录。1.0.0 至 1.3.0 的下载保留。
- 发布页附 Linux 安装包、安卓安装包和 `SHA256SUMS.txt`。
- 制作方法、签名方式和语音资源的处理与 1.3.0 相同。Linux 必需的依赖没有变化，推荐依赖增加 `qt6-translations-l10n`（右键菜单的中文）。安卓 `versionCode` 为 5，签名证书与 1.3.0 相同，可以覆盖安装。
- 验证：
  - 版本号改动后全量 CTest 52/52；安卓 67 项，65 通过、2 项因需要真实地图而跳过。
  - `apt` 模拟从 1.3.0 升级到 1.4.0 正常，不需要新增或删除其他软件包。
  - 在看不到源码目录和本机 FMM 的隔离环境中：桌面程序能打开 1.3.0 建立的数据；发布工具发布湖北地图，服务端返回真实路线；FMM 匹配程序用官方示例数据运行正常。
  - 在 GNOME Shell 46 的 Wayland 会话（无显示器、软件绘制）中，用安装包里的桌面程序打开湖北地图，完成设起终点、规划、模拟导航和打开帮助。
- 未测：实际安装或升级；真实 GPU；安卓真机。
- 日志 ID：不单独记录。

### 2026-12-31：在线地图与离线地图分成两页，没有 GPU 也能使用 3D 城市（1 号，跨模块改 5 号地图页与渲染，影响 2 号）

- 负责人：1 号，渲染主责 5 号。状态：**已完成**，真实 GPU 未测；没有连接用户自己的服务器试过（需要令牌）。已随 1.5.0 发布。
- 原因：在线地图打不开 3D 城市，不是服务器的问题。桌面端以前要求有 GPU 才能选 3D，而本机虚拟机没有 GPU；安卓端没有这个限制，所以能用。
- 能力：
  - 底栏增加“在线地图”页：连接服务器，列出可在线使用的地图，写明有没有 3D 城市、可用哪些路线，点“在线打开”。“离线地图”页只管下载、更新、打开、校验和删除。
  - 一页连接成功后，另一页自动填好同一台服务器。地址会保存，令牌只在内存里。
  - 没有打开地图时，地图页的卡片增加“使用在线地图”。底栏左侧的当前地图菜单可进入这两页。
  - 没有 GPU 时也可以选“3D 城市图层”，在线和离线地图都可以，由处理器绘制。GPU 开关仍不可用，平面地图仍按原来的方式绘制，开始导航不会自动进入 3D；导航中可以自己选。
  - 地图没有 3D 数据，或用 `P1_MAP_GPU=off` 关闭 OpenGL 时，3D 为灰色并写明原因。
- 在线地图的分工（1 号确认，要求原文“在线地图中，本地电脑不要参与绘制底图”，范围选择“只要求平面底图”）：
  - 平面底图全部由服务器画成图片，本机只下载、缓存、拼接和缩放。原来就是这样，没有改绘制代码；新增测试 `flatMapIsDrawnByTheServer` 防止以后改变。
  - 路线、车辆、标记、比例尺和来源说明仍由本机画在底图上。3D 城市仍用服务器的建筑数据在本机绘制。
- 代码：
  - 新增 `src/app/user/OnlinePage.{h,cpp}`、`src/pal/linux/renderer/OffscreenGround.{h,cpp}`。
  - `MainWindow`（注册页面、`connectOnlineMaps()`）、`OfflinePage`、`MapView.cpp`（`updateLive()`、`paintLive()`）、`MapOverlays`、`GpuSupport`（新字段 `openGl`）、`NavBar`、`Icons`（`globe`）。
- 实现要点：没有 GPU 时不建立 `QOpenGLWidget`。Qt 6.4 的窗口里只要有它，即使隐藏，整个窗口都会改由软件 OpenGL 合成。试过这种做法，启动慢约 70 毫秒，内存多约 106 MiB，没有采用。现在只在选了 3D 后把地面和建筑画到一张图里（`OffscreenGround`），其余由 QPainter 绘制。3D 的绘制算法（`DEC-20261223-1-buildings-3d-01` 的方案 C）没有换。
- 顺带修复：
  - 3D 用 `QOpenGLWidget` 显示时，打开菜单会让地图变黑或停住。原因是 `roundMenu()` 调用 `winId()`，把地图也变成了原生窗口。1.4.0 的源码也有这个问题，主要影响有 GPU 的电脑（在本机的软件 OpenGL 下复现，没有在真实 GPU 上看过）。
  - 地图右下角的来源说明每帧都重新描边，2 倍像素密度时每帧约 30 毫秒。改为画一次后重复使用（`keptHaloText()`）。
  - 服务器更新地图后的提示改为到“在线地图”页重新打开。
- 影响：
  - 5 号：地图页的“由 OpenGL 图层显示”改为“实时绘制”（`live()`），有 GPU 时走原来的 OpenGL 图层；画布新增属性 `openGlAvailable`。请评审。
  - 2 号：`OfflinePage` 删去 `openOnlineRequested` 信号和在线打开按钮；`setServerAddress()` 改为 `setServer(地址, 令牌)`；`serverConnected` 增加令牌参数。存储接口没有改。
  - 界面规则见 [design.md](design.md) 第 2、7.2、7.3、9 节（v3.4）。安卓和服务端没有改。
- 验证：
  - 全量 CTest 53/53（真实 FMM 与示例数据）。比 1.4.0 多一项：OpenGL 关闭时 3D 不可选。安卓没有改，没有重测。
  - 新增测试：没有 GPU 时选 3D、返回平面、导航中切换、快速反复切换，以及 OpenGL 无法启动时退回平面并说明；打开菜单后地图不会变成原生窗口；底栏在 1024 至 1440 宽度下都放得下；把服务器的瓦片换成纯色后，在线平面地图上只有这个颜色（故意让本机多画一条线时，测试会失败）。
  - 在无显示器的 Wayland 会话中，用模拟鼠标操作真实窗口，服务端为本机的 `p1-map-server` 和真实湖北地图：连接、在线打开、切换 3D 和平面、缩放、打开各菜单、在两页间切换，画面都正确。截图见 [截图说明](docs/verification/online-offline/README.md)。
- 性能（本机没有 GPU，8 线程，在线湖北地图模拟导航）：1 倍像素密度约 38 帧/秒，2 倍约 34 帧/秒（各 3 次，每次 12 秒）；启动首帧中位 165 → 169 ms，内存 167 MiB 不变。
- 未测：真实 GPU；用户自己的服务器；200% 字号。
- 已知：直接运行 `p1-business-tests routeAlgorithmMenu` 会失败，这次修改前的程序也一样；它不在 CTest 的清单里，原因没有查。
- Navit：在线地图和页面划分不适用，帧耗时受阻未测，见 [NAVIT-20261231-1-online-3d-cpu-01](docs/benchmarks/navit/NAVIT-20261231-1-online-3d-cpu-01.md)。
- 下一步：用户用自己的服务器确认 3D；5 号、2 号评审；需要发布时更新版本号并重新制作安装包。
- 日志 ID：`20261231-1-online-offline-split-01`。

### 2027-01-01：更换语音识别引擎，Linux 与安卓相同（1 号）

- 负责人：1 号。状态：**已完成**，真实麦克风和安卓手机未测。已随 1.5.0 发布。
- 任务原文：“本项目的语音模块识别能力很差，寻找成熟的开源中文识别语音模块来修改本项目的客户端语音识别。”
- 方案：`DEC-20261231-1-voice-asr-01` 选定 B，确认原文“两端都用 B（推荐）”。由 sherpa-onnx 2.0.4 在本机离线运行两个模型：说话时 X-ASR 出实时字幕，说完后 SenseVoice-Small 识别整句。Vosk 已删除，播报仍用 Piper。
- 效果（公开的真人录音，10 人 240 句，没有参与调参）：字错误率 18.4% → 7.0%，整句全对 41.7% → 69.6%。93 句导航用语中，37 句指令的指令和地点都对的由 59% 升到 95%。
- 代价：

| 项目 | Vosk | 现在 |
| --- | ---: | ---: |
| 说完到出结果，中位 / P95 | 706 / 1004 ms | 1700 / 2082 ms |
| 载入模型 | 0.2 s | 2.4 s |
| 内存峰值 | 211 MiB | 604 MiB |
| Linux 安装后体积（不含播报） | 109 MiB | 442 MiB |
| 安卓安装包 | 75 MB | 459 MB |

- 适配器：模型改在单独线程载入，`listen()` 立即开始录音，载入后再识别，所以第一次使用时说的话不会丢。C ABI 的函数和结构没有改，只是 `LISTEN_STARTED` 可能早于 `asr=` 的 `SERVICE_READY`。后端名由 `vosk` 改为 `sherpa-onnx`。
- 代码：`src/pal/linux/voice/backends/SherpaAsr.cpp`、`LinuxVoiceAdapter.cpp`；安卓 `SherpaEars.kt`、`SherpaInput.kt`；`tools/fetch-voice-deps.sh`、`packaging/linux/`。说明见 [语音适配器](docs/voice-adapter.md) 第 4 节。
- 其他成员构建前要重新运行 `tools/fetch-voice-deps.sh`（下载约 370 MB，不含已有的播报文件），否则 CMake 会报缺少 sherpa-onnx。
- 验证：
  - 清理后全量 CTest 53/53（真实 FMM 与示例数据）；安卓 68 项（电脑上）。
  - 语音适配器测试 135 项，ASan/UBSan 没有报告；TSan 的报告都来自 onnxruntime 内部的线程池，没有本组代码。
  - 960 段合成指令经过完整的指令理解和湖北地图查找：做对 931 → 943，需要先问“你是说……吗”307 → 31，直接做错都是 0。
  - 用安装包里解出的程序、库和模型启动并识别成功；没有实际安装。
- 未测：真实麦克风；安卓手机上的准确率、速度、内存和耗电；车内噪声；方言。
- 已知：识别准了以后，剩下的失败多半在指令理解。“那个最近的加油站”“你帮我导航到黄鹤楼”听不懂；“去黄鹤楼怎么走”会把“怎么走”当成地名的一部分。同日已改进，见下一条。
- Navit：没有语音识别，不适用，见 [NAVIT-20261231-1-voice-asr-01](docs/benchmarks/navit/NAVIT-20261231-1-voice-asr-01.md)。
- 下一步：在有麦克风的电脑和安卓手机上试用；发布时更新版本号并重新制作安装包。
- 日志 ID：`20261231-1-voice-asr-01`。

### 2027-01-01：能听懂更多自然说法，Linux、服务端与安卓相同（1 号）

- 负责人：1 号。状态：**已完成**，真实麦克风和安卓手机未测。已随 1.5.0 发布。
- 任务原文：“改进指令理解”。
- 能力：
  - 句首的客套话和句尾的语气词可以有多个：“你能不能帮我导航到黄鹤楼吧”。
  - 新的说法：“去…怎么走”“…有多远”（只规划，不出发）；“我要停车”“快没油了”“肚子饿了”（按要做的事找地点）；“导航黄鹤楼”“回家”“不用导航了”“别说话了”“关闭夜间模式”等。
  - 闲聊少误触发：“播放大明宫词”不再放大地图，“最近天气…”不再查地点，“去上班”不再导航。
- 有三处行为与以前不同：“去…怎么走”以前听不懂或带着“怎么走”去找，现在规划路线；“收藏黄鹤楼”以前会把当前位置存成“黄鹤楼”，现在不执行；“放大”“暂停”“继续”等词要占满整句才算。
- 做法：仍是一张按顺序匹配的规则表，没有更换算法，不触发 AGENTS 第 7 节的方案对比。规则导出给安卓，文件升为版本 3。
- 代码：`src/app/voice/VoiceCommands.*`、`VoiceSound.cpp`（同音字）、`VoicePlaces.cpp`（新增奶茶店、酒吧、网吧三类；“家乐福”“酒吧”不再被截掉一个字）；安卓 `VoiceRules.kt`；`resources/voice/`（例句 74 → 949 条）。
- 接口：`POST /voice/commands` 没有改。服务端要升级到这个版本，在线使用时才有新的理解能力；规则文件格式见 [接口文档第 8.2 节](docs/server-api.md)。
- 效果（留出的语料，规则定下后第一次测）：

| 项目 | 以前 | 现在 |
| --- | ---: | ---: |
| 车载语料 MAC-SLU 中程序有的功能，46 句，做对 | 7 | 38 |
| 自己写的指令，353 句，做对 | 34.3% | 99.4% |
| 真人日常说话，5,729 句，被当成指令 | 114 | 69 |

  自己写的例句偏容易，车载语料更接近实际。看过结果后又修正了十多处；完整数字、方法和限制见 [指令理解的检查](docs/verification/voice-commands/README.md)。
- 验证：全量 CTest 53/53（真实 FMM 与示例数据）；安卓 68 项（电脑上）0 失败，其中 2 项需要湖北和新加坡两份地图，跳过；93,421 句话在 Linux、Java、ICU 三种正则引擎上结果相同（“换一条”除外，原因见检查记录）；原有的 960 段合成指令仍做对 943、直接做错 0。
- 未测：真实麦克风；安卓手机；车内噪声；方言。
- 已知：
  - 不支持途经点、避开高速、查路况、“某地附近的…”和一句话做两件事。“导航去公司关闭空调”会把整句当成地名，查不到时说没有找到。
  - 少数像闲聊的地名（“看守所”“玩具反斗城”）要说“导航到…”。
- 影响：3 号、4 号的接口没有改；2 号的数据没有改。
- Navit：没有语音指令，不适用，见 [NAVIT-20270101-1-voice-commands-01](docs/benchmarks/navit/NAVIT-20270101-1-voice-commands-01.md)。
- 下一步：在有麦克风的电脑和安卓手机上试用，把听不懂的说法加进例句；发布时服务端与客户端一起升级。
- 日志 ID：`20270101-1-voice-commands-01`。

### 2027-01-01：公开发布 1.5.0（1 号）

- 负责人：1 号。内容为 1.4.0 之后的三次修改：在线地图与离线地图分成两页及没有 GPU 时的 3D、更换语音识别引擎、扩充指令规则，见前三条记录。1.0.0 至 1.4.0 的下载保留。
- 发布页附 Linux 安装包（292 MB）、安卓安装包（459 MB）和 `SHA256SUMS.txt`。变大是因为语音识别模型。
- 制作方法和签名方式与 1.4.0 相同。Linux 必需的软件包没有增减。安卓 `versionCode` 为 6，签名证书与 1.4.0 相同，可以覆盖安装。
- 修复打包脚本：`cmake --install` 会把本机 `/opt` 中已装版本的语音目录一起拷进安装包，这次因此混入了旧的 Vosk 模型。`build-deb.sh` 现在先清空再放入两个识别模型，也不会带上用户自己下载的音色。检查过已安装的 1.4.0，没有混入音色。
- 验证：
  - 版本号改动后全量 CTest 53/53；安卓 68 项，66 通过、2 项因需要真实地图而跳过。
  - `apt` 模拟从 1.4.0 升级到 1.5.0 正常，不需要新增或删除其他软件包。
  - 在看不到源码目录和本机 FMM 的隔离环境中：桌面程序能打开 1.4.0 建立的数据；包内的模型能识别语音；发布工具发布湖北地图，服务端返回真实路线，并能听懂“你帮我导航到黄鹤楼吧”等新说法；FMM 匹配程序用官方示例数据运行正常。
  - 在 GNOME Shell 46 的 Wayland 会话（无显示器、软件绘制）中，用安装包里的桌面程序连接安装包里的服务端，在线打开湖北地图，完成设起终点、切换 3D、规划和模拟导航。
  - 同一张地图放在 1.4.0 的服务端上，健康检查和路线规划正常；新说法要升级服务端才能听懂。
- 未测：实际安装或升级；真实麦克风；真实 GPU；安卓真机。
- 日志 ID：不单独记录。
