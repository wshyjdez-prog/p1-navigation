# 4 号：导航模块。本阶段内容：位置源契约 + 固定轨迹读取 + 可回放的模拟位置源
#       + 规划对接层（AsyncPlannerBridge 线程化对接 + StubRoutePlanner 确定性桩，第 2 次作业）。
# 由顶层 CMakeLists.txt 在 include(CTest) 之后 add_subdirectory(src/navigation) 引入，
# 依赖顶层的 C++17 与 CMAKE_AUTOMOC 设置。
find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Core)
find_package(Boost 1.74 REQUIRED)

# 导航五态与偏航去抖由 Boost.MSM 驱动（DEC-20261201-1-nav-fsm-01）。
add_library(p1_navigation STATIC
    fsm/NavigationFsm.cpp
    fsm/NavigationFsm.h
    MockLocationSource.cpp
    FixedTrackLoader.cpp
    # 1 号：模拟 GPS 漂移（Gauss-Markov + 抖动 + 多路径跳点，Boost.Geometry Vincenty 偏移）。
    GpsDriftModel.cpp
    GpsDriftModel.h
    # 1 号：由真值推送、带漂移的模拟 GPS 位置源（contracts::LocationSource，SourceKind::Mock）。
    SimulatedGpsLocationSource.cpp
    SimulatedGpsLocationSource.h
    AsyncPlannerBridge.cpp
    StubRoutePlanner.cpp
    NavigationStateMachine.cpp
    # 含 Q_OBJECT 的公共契约头不在本目录，须显式列出才会被 AUTOMOC 处理并链接进本库。
    "${CMAKE_SOURCE_DIR}/include/contracts/LocationSource.h"
    # 对接层验证用最小控制器桩（Q_OBJECT，非第 3 次状态机，仅供演示与集成测试）。
    RecordingController.h
    # 第 3 次作业：正式状态机与偏航去抖器（均含 Q_OBJECT）。
    NavigationStateMachine.h
    OffRouteDetector.h
    # 第 3 次作业：导航会话封装（路线→模拟定位→状态机→快照的应用侧装配层）
    # 与路线折线→回放轨迹构造器（对接 5 号界面/真实 A* 路线）。
    NavigationSession.h
    NavigationSession.cpp
    RouteTrackBuilder.h
    RouteTrackBuilder.cpp
    # 第 3 次作业：转向引导生成（纯函数）+ 引导注入规划装饰器（含 Q_OBJECT）。
    GuidanceGenerator.h
    GuidanceGenerator.cpp
    GuidanceRoutePlanner.h
    GuidanceRoutePlanner.cpp
    # 修复轮：球面几何原语统一入口（haversine/方位角，Boost.Geometry）。
    SphericalGeometry.h
    SphericalGeometry.cpp
    # 方案 B 过渡（2026-12-03）：内置偏离量计算（点到路线折线，Boost.Geometry
    # cross_track；偏离量最终归属仍为 3 号方案 A 接口，见
    # docs/navigation-session-integration.md 第 4 节）。
    RouteDeviationCalculator.h
    RouteDeviationCalculator.cpp)
# 子目录中相对路径 src 会解析为 src/navigation/src，故使用绝对路径。
target_include_directories(p1_navigation PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/include")
# 转向引导生成（方案 B，DEC-20261202-4-guidance-01）用 Boost.Geometry haversine；
# 状态机（Boost.MSM，DEC-20261201-1-nav-fsm-01）同为 BSL-1.0 头文件库。
target_link_libraries(p1_navigation PUBLIC Qt6::Core PRIVATE Boost::headers)
if(TARGET p1_algorithms_contracts)
    target_link_libraries(p1_navigation PUBLIC p1_algorithms_contracts)
else()
    target_sources(p1_navigation PRIVATE "${CMAKE_SOURCE_DIR}/include/contracts/NavigationController.h")
endif()
target_compile_options(p1_navigation PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

set(P1_LOCATION_FIXTURE_DIR "${CMAKE_SOURCE_DIR}/tests/fixtures/location")

# 本目录的演示和测试程序：p1_navigation 之外的库写在 source 后面。
function(p1_navigation_executable name source)
    qt_add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE p1_navigation ${ARGN})
    target_compile_definitions(${name} PRIVATE P1_LOCATION_FIXTURE_DIR="${P1_LOCATION_FIXTURE_DIR}")
    target_compile_options(${name} PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
endfunction()
# 登记测试；一律使用 offscreen，不需要显示器。
function(p1_navigation_test name command)
    add_test(NAME ${name} COMMAND ${command} ${ARGN})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

# 命令行演示：加载固定轨迹 → start → 逐帧输出 → pause/seek/resume/倍速 → stop 后确认无回调。
p1_navigation_executable(p1-location-demo demo/LocationReplayDemo.cpp)

# GeoProjector：WGS84 ⇄ 米 横轴墨卡托，Boost.Geometry srs（DEC-20261201-1-geo-projector-01）。
# 1 号（第 4 次作业，发布构建修复）：应用 p1_ui 链接本库，必须在 BUILD_TESTING 之外定义，
# 否则 -DBUILD_TESTING=OFF 的发布构建在链接 p1-navigation 时找不到 -lp1_geo_projector。
if(P1_NAVIGATION_REAL_PLANNER AND NOT TARGET p1_geo_projector)
    add_library(p1_geo_projector STATIC GeoProjector.cpp GeoProjector.h)
    target_link_libraries(p1_geo_projector PRIVATE Boost::headers)
    target_link_libraries(p1_geo_projector PUBLIC p1_navigation p1_algorithms_model)
endif()

if(NOT BUILD_TESTING)
    return()
endif()
find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Test)

p1_navigation_executable(p1-navigation-tests tests/LocationReplayTests.cpp Qt6::Test)
p1_navigation_test(navigation-location p1-navigation-tests)
p1_navigation_test(navigation-location-demo p1-location-demo)

# 规划对接层演示：start → 后台线程规划（可注入延迟）→ 队列回流 → 事件采纳；
# 含 stop() 取消在途后无回调的验证。退出码 0 即成功。
p1_navigation_executable(p1-planner-demo demo/PlannerBridgeDemo.cpp)
# Allow for timer overruns on the VM while keeping the three-heartbeat check.
p1_navigation_test(navigation-planner-demo p1-planner-demo 600)

# 规划对接层测试：端到端链路、回流线程归属、不阻塞（心跳）、stop 取消、
# 陈旧结果拒绝（故障注入 honorCancel=false）、析构静默、stub 输出确定性。
p1_navigation_executable(p1-navigation-integration-tests tests/PlannerBridgeTests.cpp Qt6::Test)
p1_navigation_test(navigation-integration p1-navigation-integration-tests)

# ── 4 号第 3 次作业：导航状态机（正式 NavigationController 实现）────────────────
# 偏航判定/重算去重/到达/定位丢失/权限拒绝——转换表与策略逐条实现，测试逐条覆盖。
p1_navigation_executable(p1-nav-state-demo demo/NavigationStateDemo.cpp)
p1_navigation_test(navigation-state-demo p1-nav-state-demo)
p1_navigation_executable(p1-navigation-state-tests tests/NavigationStateMachineTests.cpp Qt6::Test)
p1_navigation_test(navigation-state p1-navigation-state-tests)

# 导航会话封装测试：全链路（路线→回放→状态机→快照经会话转发）、暂停/恢复
# 两层语义、倍速/跳转/单步、stop 后零回调、定位来源切换（Mock↔External）。
p1_navigation_executable(p1-navigation-session-tests tests/NavigationSessionTests.cpp Qt6::Test)
p1_navigation_test(navigation-session p1-navigation-session-tests)

# 路线折线→回放轨迹构造器测试：等距采样/跨段插值/末点守卫/非法输入拒绝/
# 与会话联通（路线轨迹驱动模拟导航）。
p1_navigation_executable(p1-route-track-tests tests/RouteTrackBuilderTests.cpp Qt6::Test)
p1_navigation_test(navigation-route-track p1-route-track-tests)

# 转向引导生成测试：分类分档/沿程距离/短段并段/非法输入拒绝/会话全链路
# （折线 → 规划回流注入真实引导 → 状态机推进 guidanceUpdated）。
p1_navigation_executable(p1-navigation-guidance-tests tests/GuidanceGeneratorTests.cpp Qt6::Test)
p1_navigation_test(navigation-guidance p1-navigation-guidance-tests)

# 偏离量计算（方案 B 过渡）单元测试：无证据路径/沿线零距离/横向 20 m/
# 段外端点距离/多段最小值/确定性。
p1_navigation_executable(p1-route-deviation-tests tests/RouteDeviationCalculatorTests.cpp Qt6::Test)
p1_navigation_test(navigation-route-deviation p1-route-deviation-tests)

# ── 4 号：3 号真实 A* 规划器对接（P1_NAVIGATION_REAL_PLANNER=ON 时参与构建）──
# 契约既定策略（DEC-20261101-4-planner-bridge-interface-01）：AsyncPlannerBridge 与控制器零改动，
# 仅把 StubRoutePlanner 换成 3 号 BoostRoutePlanner（contracts::RoutePlanner 即插即换）。
# 依赖根 CMakeLists：本开关开启时同步启用 P1_ALGORITHMS_BUILD_ASTAR / P1_ALGORITHMS_BUILD_QT_ADAPTER。
if(P1_NAVIGATION_REAL_PLANNER)
    if(NOT TARGET p1_algorithms_route_planner)
        message(FATAL_ERROR "P1_NAVIGATION_REAL_PLANNER=ON 需要 src/algorithms 的 Qt 适配层（检查根 CMakeLists 的选项传递）")
    endif()
    set(P1_REAL_PLANNER_LIBRARIES p1_geo_projector p1_algorithms_route_planner)

    # 真实规划器对接演示：样例路网 + BoostRoutePlanner + GeoProjector，
    # 成功 / stop 取消静默 / 不可达 / 非节点端点四条链路全部经桥正确回流。退出码 0 即成功。
    p1_navigation_executable(p1-real-planner-demo demo/RealPlannerBridgeDemo.cpp ${P1_REAL_PLANNER_LIBRARIES})
    p1_navigation_test(navigation-real-planner-demo p1-real-planner-demo)

    # 真实规划器对接测试：投影器往返、端到端采纳、"最新请求生效"、dataVersion 拒收、
    # 不可达 / 非节点端点失败路径、桥析构静默（覆盖条款见文件头注释）。
    p1_navigation_executable(p1-real-planner-tests tests/RealPlannerBridgeTests.cpp ${P1_REAL_PLANNER_LIBRARIES} Qt6::Test)
    p1_navigation_test(navigation-real-planner p1-real-planner-tests)
endif()

# 契约测试：导航状态事件契约（转换表、非法事件、陈旧 requestId、快照字段）。
p1_navigation_executable(p1-navigation-contract-tests tests/NavigationContractTests.cpp Qt6::Test)
p1_navigation_test(navigation-contracts p1-navigation-contract-tests)

# 五类模拟样例的加载与回放一致性（期望值见 tests/fixtures/location/expected/）。
p1_navigation_executable(p1-location-fixture-tests tests/LocationFixtureTests.cpp Qt6::Test)
p1_navigation_test(navigation-location-fixtures p1-location-fixture-tests)
