cmake_minimum_required(VERSION 3.28.3)
project(P1Navigation VERSION 1.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets Concurrent Network)
find_package(Boost 1.74 REQUIRED)
include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Test)
endif()
add_subdirectory(src/data/import)
add_subdirectory(src/data/osmx)
add_subdirectory(src/pal/linux/renderer)
# 1 号：LinuxVoiceAdapter（libp1_voice.so，C ABI/FFI）。
option(P1_BUILD_VOICE "Build LinuxVoiceAdapter and the voice-assistant page" ON)
if(P1_BUILD_VOICE)
    add_subdirectory(src/pal/linux/voice)
endif()
# 2 号：StorageAdapter（SQLite + 本地文件系统，离线包随应用分发）。
add_subdirectory(src/pal/linux/storage)
# 4 号：GeoClue2 定位适配器（LocationAdapter，Qt6::DBus 不可用时自动跳过）。
add_subdirectory(src/pal/linux/location)

# ---- 与界面无关的公共库（服务端与客户端共用，不得链接 Qt Widgets，见 docs/server-plan.md 第 4 节） ----
# 路网加载、规划、匹配、偏航重算、转弯提示与行驶过程。源文件留在原目录，只改变归属。
add_library(p1_navigation_core STATIC
    src/app/BatchMatching.cpp
    src/app/BatchMatching.h
    src/app/MapDataSource.cpp
    src/app/MapDataSource.h
    src/app/RoutePlanning.cpp
    src/app/RoutePlanning.h
    src/app/DrivingCosts.cpp
    src/app/DrivingCosts.h
    src/app/NavigationRun.cpp
    src/app/NavigationRun.h
    src/app/NavigationWorkflow.cpp
    src/app/NavigationWorkflowLive.cpp
    src/app/NavigationWorkflow.h
    src/app/RoutingProfile.cpp
    src/app/RoutingProfile.h
    src/app/TurnRestrictions.cpp
    src/app/TurnRestrictions.h
    src/app/guidance/RouteGuidance.cpp
    src/app/guidance/RouteGuidance.h
    src/app/guidance/GuidanceAnnouncer.cpp
    src/app/guidance/GuidanceAnnouncer.h
    src/ui/map/NavigationSimulation.cpp
    src/ui/map/NavigationSimulation.h
    src/ui/map/SimulatedDrive.cpp
    src/ui/map/SimulatedDrive.h)
target_link_libraries(p1_navigation_core
    PUBLIC p1_data_import p1_map_tiles p1_voice_commands p1_algorithms_astar p1_algorithms_roadmodel p1_algorithms_fmm Boost::headers Qt6::Core
    PRIVATE p1_navigation p1_geo_projector Qt6::Concurrent)
# 底图瓦片：绘制、文字标注、配色、3D 建筑索引与磁盘缓存。绘制文字需要 QGuiApplication。
add_library(p1_map_tiles STATIC
    src/ui/common/MapColors.cpp
    src/ui/common/MapColors.h
    src/ui/common/MapFont.cpp
    src/ui/common/MapFont.h
    src/ui/map/AreaLabels.cpp
    src/ui/map/AreaLabels.h
    src/ui/map/BuildingIndex.cpp
    src/ui/map/BuildingIndex.h
    src/ui/map/MapFrame.h
    src/ui/map/MapVectorTile.cpp
    src/ui/map/MapVectorTile.h
    src/ui/map/RoadStyle.h
    src/ui/map/SceneLabels.cpp
    src/ui/map/SceneLabels.h
    src/ui/map/LocalTiles.cpp
    src/ui/map/LocalTiles.h
    src/ui/map/TileSource.h
    src/ui/map/TilePyramid.cpp
    src/ui/map/TilePyramid.h)
target_link_libraries(p1_map_tiles PUBLIC p1_data_import Qt6::Gui PRIVATE p1_protocol SQLite::SQLite3 Qt6::Concurrent)
# 3D 建筑高度（武汉、新加坡），由 tools/building-heights 生成，随应用分发；桌面程序和服务端都会用到。
target_compile_definitions(p1_map_tiles PRIVATE "P1_BUILDING_HEIGHTS_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/resources/building-heights\"")
# 文字指令解析、播报文字与地点查找；不依赖语音引擎。拼音词典编译进程序。
add_subdirectory(third_party/cpp-pinyin EXCLUDE_FROM_ALL)
add_library(p1_voice_commands STATIC
    src/app/voice/VoiceCommands.cpp
    src/app/voice/VoiceCommands.h
    src/app/voice/VoiceInterpreter.cpp
    src/app/voice/VoiceInterpreter.h
    src/app/voice/VoicePlaces.cpp
    src/app/voice/VoicePlaces.h
    src/app/voice/VoiceSound.cpp
    src/app/voice/VoiceSound.h)
target_link_libraries(p1_voice_commands PUBLIC p1_data_import p1_protocol Qt6::Core PRIVATE cpp-pinyin2 SQLite::SQLite3)
target_include_directories(p1_voice_commands SYSTEM PRIVATE third_party/rapidfuzz-cpp)
# 接口 /api/v1 的字段与错误码，服务端和客户端共用。
add_library(p1_protocol STATIC src/protocol/Protocol.cpp src/protocol/Protocol.h
    src/protocol/JsonFields.h src/protocol/MapProtocol.cpp src/protocol/MapProtocol.h
    src/protocol/NavigationProtocol.cpp src/protocol/NavigationProtocol.h
    src/protocol/VectorTile.cpp src/protocol/VectorTile.h
    src/protocol/VoiceProtocol.cpp src/protocol/VoiceProtocol.h)
target_link_libraries(p1_protocol PUBLIC Qt6::Core)
# 客户端访问服务端：离线地图下载与在线地图。
add_library(p1_remote STATIC src/remote/ApiClient.cpp src/remote/ApiClient.h
    src/remote/HttpPackageSource.cpp src/remote/HttpPackageSource.h src/remote/RemoteMap.cpp src/remote/RemoteMap.h
    src/remote/RemoteNavigationRun.cpp src/remote/RemoteNavigationRun.h)
target_link_libraries(p1_remote PUBLIC p1_protocol p1_navigation_core p1_map_tiles Qt6::Network)
foreach(core_target p1_navigation_core p1_map_tiles p1_voice_commands p1_protocol p1_remote)
    target_include_directories(${core_target} PUBLIC src include)
    target_compile_options(${core_target} PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
endforeach()

qt_add_resources(P1_UI_RESOURCES resources/ui/ui.qrc)
add_library(p1_ui_common STATIC ${P1_UI_RESOURCES}
    src/ui/common/Theme.cpp
    src/ui/common/ThemePalettes.cpp
    src/ui/common/ThemePicker.cpp
    src/ui/common/ThemePicker.h
    src/ui/common/Icons.cpp
    src/ui/common/Icons.h
    src/ui/common/NavBar.cpp
    src/ui/common/NavBar.h
    src/ui/common/Panel.cpp
    src/ui/common/Panel.h
    src/ui/common/Components.cpp
    src/ui/common/Components.h
    src/ui/common/Dialogs.cpp
    src/ui/common/Dialogs.h)
target_include_directories(p1_ui_common PUBLIC src include)
target_link_libraries(p1_ui_common PUBLIC p1_map_tiles Qt6::Widgets)
add_subdirectory(src/app)

set(P1_UI_VOICE_SOURCES)
if(P1_BUILD_VOICE)
    list(APPEND P1_UI_VOICE_SOURCES
        src/app/voice/VoiceService.cpp
        src/app/voice/VoiceService.h
        src/app/voice/VoiceNavigationBridge.cpp
        src/app/voice/VoiceNavigationBridge.h
        src/app/voice/VoicePage.cpp
        src/app/voice/VoicePage.h
        src/app/voice/DriveNavigationController.cpp
        src/app/voice/DriveNavigationController.h
        src/app/MainWindowVoice.cpp)
endif()
add_library(p1_ui STATIC
    src/ui/map/MapPage.cpp
    src/ui/map/MapView.cpp
    src/ui/map/MapOverlays.cpp
    src/ui/map/MapOverlays.h
    src/ui/map/MapPainting.cpp
    src/ui/map/MapPainting.h
    src/ui/map/RouteSplit.cpp
    src/ui/map/RouteSplit.h
    src/ui/map/MapGlLayer.h
    src/ui/map/FollowCamera.cpp
    src/ui/map/FollowCamera.h
    src/ui/map/BuildingStore.cpp
    src/ui/map/BuildingStore.h
    src/ui/map/MapPage.h
    src/app/location/CurrentLocation.cpp
    src/app/location/CurrentLocation.h
    # 1 号（第 4 次作业）：用户系统（收藏/历史/偏好）与离线数据页，经 2 号 StorageAdapter。
    src/app/user/UserDataService.cpp
    src/app/user/UserDataService.h
    src/app/user/UserPage.cpp
    src/app/user/UserPage.h
    src/app/user/OfflinePage.cpp
    src/app/user/OfflinePage.h
    src/app/user/OnlinePage.cpp
    src/app/user/OnlinePage.h
    ${P1_UI_VOICE_SOURCES}
    src/app/MainWindow.cpp)
target_include_directories(p1_ui PUBLIC src)
set(P1_UI_VOICE_LIBRARIES)
if(P1_BUILD_VOICE)
    set(P1_UI_VOICE_LIBRARIES p1_voice)
    target_compile_definitions(p1_ui PUBLIC P1_VOICE_AVAILABLE=1)
endif()
target_link_libraries(p1_ui PUBLIC p1_ui_common p1_navigation_core p1_map_tiles p1_voice_commands p1_import_page Qt6::Widgets p1_renderer p1_storage p1_remote ${P1_UI_VOICE_LIBRARIES} PRIVATE Qt6::OpenGLWidgets Qt6::Concurrent Qt6::Network)
# 1 号：地图页真实定位（4 号 GeoClue2 LocationAdapter）；Qt6::DBus 缺失时只保留模拟定位。
if(TARGET p1_pal_location)
    target_link_libraries(p1_ui PUBLIC p1_pal_location)
    target_compile_definitions(p1_ui PUBLIC P1_GEOCLUE2_AVAILABLE=1)
endif()
target_compile_options(p1_ui PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

qt_add_executable(p1-navigation src/app/main.cpp)
target_link_libraries(p1-navigation PRIVATE p1_ui)
set_target_properties(p1-navigation PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
install(TARGETS p1-navigation RUNTIME DESTINATION bin)
# 1 号：桌面入口（应用 ID p1-navigation，GeoClue2 按 desktop id 授权定位）。
install(FILES packaging/linux/p1-navigation.desktop DESTINATION share/applications)
# 1 号（第 4 次作业）：用户手册、API 文档与 README 随应用分发（帮助对话框指向此处）。
install(DIRECTORY resources/building-heights/ DESTINATION share/p1-navigation/building-heights)
install(FILES README.md docs/user-manual.md docs/api.md DESTINATION share/doc/p1-navigation)

if(BUILD_TESTING)
    qt_add_executable(p1-ui-tests tests/UiTests.cpp)
    target_link_libraries(p1-ui-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME ui-contracts COMMAND p1-ui-tests)
    set_tests_properties(ui-contracts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # 1 号（第 4 次作业）：收藏/历史/偏好、离线数据页、语音控制接入地图导航（临时 SQLite，真实 A*）。
    qt_add_executable(p1-user-system-tests tests/UserSystemTests.cpp)
    target_link_libraries(p1-user-system-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME user-system COMMAND p1-user-system-tests)
    set_tests_properties(user-system PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
    if(P1_BUILD_VOICE)
        # 1 号：语音服务与导航桥接（真实 LinuxVoiceAdapter，WAV 输入输出，无需声卡）。
        qt_add_executable(p1-voice-bridge-tests tests/VoiceBridgeTests.cpp)
        target_link_libraries(p1-voice-bridge-tests PRIVATE p1_ui Qt6::Test)
        target_compile_definitions(p1-voice-bridge-tests PRIVATE "P1_VOICE_RESOURCES=\"${CMAKE_CURRENT_SOURCE_DIR}/resources/voice\"")
        add_test(NAME voice-bridge COMMAND p1-voice-bridge-tests)
        # 1 号：语音地点查找基准（手动运行，不进 CTest；需要真实导入缓存）。
        qt_add_executable(p1-voice-places-bench tools/bench/voice_places_bench.cpp)
        target_link_libraries(p1-voice-places-bench PRIVATE p1_ui)
        qt_add_executable(p1-voice-commands-bench tools/bench/voice_commands_bench.cpp)
        target_link_libraries(p1-voice-commands-bench PRIVATE p1_ui)
        set_tests_properties(voice-bridge PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)
    endif()
endif()

# 地图服务端（无界面）与数据发布工具，见 docs/server-deployment.md。
option(P1_BUILD_SERVER "Build p1-map-server and p1-map-publish" ON)
if(P1_BUILD_SERVER)
    add_subdirectory(src/server)
    if(BUILD_TESTING)
        qt_add_executable(p1-map-server-tests tests/MapServerTests.cpp)
        target_link_libraries(p1-map-server-tests PRIVATE p1_server p1_remote SQLite::SQLite3 Qt6::Network Qt6::Concurrent Qt6::Test)
        add_test(NAME map-server COMMAND p1-map-server-tests)
        set_tests_properties(map-server PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        # 服务端必须能在没有桌面的机器上运行：不得引入 Qt Widgets。
        add_test(NAME server-without-widgets COMMAND ldd $<TARGET_FILE:p1-map-server>)
        set_tests_properties(server-without-widgets PROPERTIES PASS_REGULAR_EXPRESSION "libQt6Core" FAIL_REGULAR_EXPRESSION "libQt6Widgets")
    endif()
endif()

# 模块装配必须位于 include(CTest) 之后，统一注册各模块已有测试。
# 3 号模型、Boost A*、Qt 适配与 FMM 调用层统一装配；真实 FMM 仍需外部程序和数据。
# 4 号：真实规划器对接联调开关——开启后同时启用 3 号 A* 与 Qt 适配层（见 src/algorithms/CMakeLists.txt）。
# 缺少交付源码时在配置阶段明确报错。
option(P1_NAVIGATION_REAL_PLANNER "Build member-4 real planner integration (enables member-3 A* core and Qt adapter)" ON)
option(P1_ALGORITHMS_BUILD_FMM_ADAPTER "Build the asynchronous FMM CLI MapMatcher" ON)
if(P1_NAVIGATION_REAL_PLANNER)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/algorithms/qt/BoostRoutePlanner.h")
        message(FATAL_ERROR
            "P1_NAVIGATION_REAL_PLANNER=ON 需要 3 号算法源码（src/algorithms/qt/BoostRoutePlanner.h 等），\n"
            "请核对 3 号算法源码是否完整，或显式关闭 P1_NAVIGATION_REAL_PLANNER。")
    endif()
    set(P1_ALGORITHMS_BUILD_ASTAR ON CACHE BOOL "" FORCE)
    set(P1_ALGORITHMS_BUILD_QT_ADAPTER ON CACHE BOOL "" FORCE)
endif()
add_subdirectory(src/algorithms)
if(TARGET p1-fmm-worker)
    add_dependencies(p1-navigation p1-fmm-worker p1-fmm-guard)
endif()
target_compile_definitions(p1_navigation_core PRIVATE "P1_FMM_CACHE_BACKEND_ID=\"${P1_FMM_CACHE_BACKEND_ID}\"")
# 4 号：位置源契约、固定轨迹读取与 Mock 回放。
add_subdirectory(src/navigation)
# G6 导航引擎 HTTP 客户端适配层（4 号·第 4 次作业）。仅依赖 Qt6::Network，模拟服务测试
# 无需真实 G6 在线即可跑（QTcpServer + 随仓 examples），故默认 ON 纳入统一构建与 CTest。
option(P1_BUILD_G6_CLIENT "Build the G6 navigation HTTP client adapter (member 4, assignment 4)" ON)
if(P1_BUILD_G6_CLIENT)
    add_subdirectory(src/pal/g6)
endif()
if(NOT P1_NAVIGATION_REAL_PLANNER OR NOT P1_ALGORITHMS_BUILD_FMM_ADAPTER)
    message(FATAL_ERROR "The business workflow requires the selected A* and FMM adapters")
endif()
# 1 号：地图匹配后端（FMM fmm/ubodt_gen，tools/build-fmm-backend.sh 构建）的默认位置。
# 应用按 环境变量 → ../libexec → 本目录 → PATH 查找；未找到时地图页导航会提示并无法地图匹配。
set(P1_FMM_BACKEND_DIR "" CACHE PATH "Directory holding the FMM fmm and ubodt_gen programs used by the app")
if(NOT P1_FMM_BACKEND_DIR AND P1_FMM_EXECUTABLE AND NOT TARGET p1-fmm-worker)
    get_filename_component(p1_fmm_default_dir "${P1_FMM_EXECUTABLE}" DIRECTORY)
    set(P1_FMM_BACKEND_DIR "${p1_fmm_default_dir}" CACHE PATH "Directory holding the FMM fmm and ubodt_gen programs used by the app" FORCE)
endif()
if(P1_FMM_BACKEND_DIR)
    if(NOT EXISTS "${P1_FMM_BACKEND_DIR}/fmm" OR NOT EXISTS "${P1_FMM_BACKEND_DIR}/ubodt_gen")
        message(WARNING "P1_FMM_BACKEND_DIR=${P1_FMM_BACKEND_DIR} 下缺少 fmm 或 ubodt_gen")
    endif()
    target_compile_definitions(p1_navigation_core PRIVATE "P1_FMM_BACKEND_DIR=\"${P1_FMM_BACKEND_DIR}\"")
    message(STATUS "FMM back end for the app: ${P1_FMM_BACKEND_DIR}")
else()
    message(STATUS "FMM back end not configured (P1_FMM_BACKEND_DIR): map-page navigation needs P1_FMM_EXECUTABLE/P1_UBODT_EXECUTABLE, ../libexec or PATH")
endif()
target_link_libraries(p1_ui PRIVATE p1_navigation p1_geo_projector)
if(BUILD_TESTING)
    qt_add_executable(p1-pyramid-tests tests/TilePyramidTests.cpp)
    target_link_libraries(p1-pyramid-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME tile-pyramid COMMAND p1-pyramid-tests)
    set_tests_properties(tile-pyramid PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # 1 号：3D 建筑索引（标签高度、高度文件、building:part）与 3D 视图开关。
    qt_add_executable(p1-buildings3d-tests tests/Buildings3DTests.cpp)
    target_link_libraries(p1-buildings3d-tests PRIVATE p1_ui Qt6::OpenGLWidgets Qt6::Test)
    add_test(NAME map-buildings-3d COMMAND p1-buildings3d-tests)
    set_tests_properties(map-buildings-3d PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # OpenGL 完全关闭时 3D 城市不可选，并说明原因。
    add_test(NAME map-buildings-3d-off COMMAND p1-buildings3d-tests switchNeedsGpu)
    set_tests_properties(map-buildings-3d-off PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;P1_MAP_GPU=off")
    # 1 号：离线地图全流程（真实启动服务端程序，下载后关闭服务端再导航）。
    if(P1_BUILD_SERVER)
        qt_add_executable(p1-offline-map-tests tests/OfflineMapTests.cpp)
        target_link_libraries(p1-offline-map-tests PRIVATE p1_ui Qt6::Network Qt6::Test)
        target_compile_definitions(p1-offline-map-tests PRIVATE
            P1_MAP_SERVER="$<TARGET_FILE:p1-map-server>" P1_MAP_PUBLISH="$<TARGET_FILE:p1-map-publish>")
        add_dependencies(p1-offline-map-tests p1-map-server p1-map-publish)
        add_test(NAME offline-maps COMMAND p1-offline-map-tests)
        set_tests_properties(offline-maps PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
        # 1 号：在线地图（底图与路线同本地逐项比较、断线恢复、接口错误、界面全流程）。
        qt_add_executable(p1-online-map-tests tests/OnlineMapTests.cpp)
        target_link_libraries(p1-online-map-tests PRIVATE p1_ui p1_server Qt6::Network Qt6::Test)
        target_compile_definitions(p1-online-map-tests PRIVATE P1_MAP_SERVER="$<TARGET_FILE:p1-map-server>")
        add_dependencies(p1-online-map-tests p1-map-server)
        add_test(NAME online-maps COMMAND p1-online-map-tests)
        set_tests_properties(online-maps PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
        # 1 号：在线导航会话：偏航、重算、到达、断线重连、多会话隔离、停止与清理。
        qt_add_executable(p1-online-navigation-tests tests/OnlineNavigationTests.cpp)
        target_link_libraries(p1-online-navigation-tests PRIVATE p1_ui p1_server Qt6::Network Qt6::OpenGLWidgets Qt6::Test)
        target_compile_definitions(p1-online-navigation-tests PRIVATE P1_MAP_SERVER="$<TARGET_FILE:p1-map-server>")
        add_dependencies(p1-online-navigation-tests p1-map-server)
        add_test(NAME online-navigation COMMAND p1-online-navigation-tests)
        set_tests_properties(online-navigation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
        # 1 号：文字指令：在线与离线逐条对比、确认、断网，以及没有上传录音。
        qt_add_executable(p1-online-voice-tests tests/OnlineVoiceTests.cpp)
        target_link_libraries(p1-online-voice-tests PRIVATE p1_ui p1_server Qt6::Network Qt6::Test)
        target_compile_definitions(p1-online-voice-tests PRIVATE P1_MAP_SERVER="$<TARGET_FILE:p1-map-server>"
            "P1_VOICE_RESOURCES=\"${CMAKE_CURRENT_SOURCE_DIR}/resources/voice\"")
        add_dependencies(p1-online-voice-tests p1-map-server)
        add_test(NAME online-voice COMMAND p1-online-voice-tests)
        set_tests_properties(online-voice PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
    endif()
    qt_add_executable(p1-business-tests tests/BusinessTests.cpp)
    target_link_libraries(p1-business-tests PRIVATE p1_ui Qt6::OpenGLWidgets Qt6::Test)
    if(P1_FMM_BACKEND_DIR)
        target_compile_definitions(p1-business-tests PRIVATE P1_FMM_BACKEND_DIR_CONFIGURED=1)
    endif()
    add_test(NAME business-workflow COMMAND p1-business-tests regionalRoads routeAndCancel uiPipeline automaticMapRegions clarityMenu gpuSwitchWithoutGpu gpuMatchesCpu drivenRouteIsNotShown drivingObeysTurnRestrictions drivingAccessFollowsNavit drivingModeExcludesNonCarRoads routeModeMenu poiSearchGoHere mapNavigateGpsAndDrag mapRealLocationSelector mapLocateMe batchMatchingPlan matchingBackendLookup planningExpandsAreaWhenRouteLeavesIt planningKeepsFullDetailNearTheSizeLimit longRouteUsesTieredNetwork panZoomKeepsVisibleMapBeforeWorkerReturns osmxIsParsedOnce trackPointsExportAndMatch malformedTrajectory)
    set_tests_properties(business-workflow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    qt_add_executable(p1-live-navigation-tests tests/LiveNavigationTests.cpp)
    target_link_libraries(p1-live-navigation-tests PRIVATE p1_ui p1_navigation Qt6::Test)
    if(TARGET p1-fmm-worker)
        add_dependencies(p1-live-navigation-tests p1-fmm-worker p1-fmm-guard)
    endif()
    add_test(NAME member3-live-geometry COMMAND p1-live-navigation-tests routeGeometry invalidStart
        adaptiveMatchError routeSnapPrior)
    # 1 号：定位到我的位置（GeoClue2 优先，IP 定位兜底；测试源 + 本地 JSON，不联网）。
    add_test(NAME map-current-location COMMAND p1-live-navigation-tests currentLocationResponses currentLocationFallback)
    # 掉头后沿原路线返回：距离始终接近 0，靠行驶方向判定偏航（DEC-20261222-1-offroute-direction-01）。
    add_test(NAME offroute-direction COMMAND p1-live-navigation-tests turningRoundReroutes turningRoundInTheDrive)
    set_tests_properties(offroute-direction PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(UNIX AND P1_FMM_EXECUTABLE)
        get_filename_component(p1_fmm_bin "${P1_FMM_EXECUTABLE}" DIRECTORY)
        set(P1_UBODT_EXECUTABLE "${p1_fmm_bin}/ubodt_gen" CACHE FILEPATH "FMM UBODT generator for live navigation tests")
    endif()
    if(UNIX AND P1_FMM_EXECUTABLE AND EXISTS "${P1_UBODT_EXECUTABLE}")
        add_test(NAME member3-live-fmm COMMAND p1-live-navigation-tests replayWindowAndGap
            deviationAndReroute rerouteStartsOnCurrentEdge rerouteKeepsTheRouteMode reroutePublishesCurrentMatchBeforeRequest unreachableCooldown recoverBackends stopWithWorkInFlight missingBackendRecovers)
        add_test(NAME member3-live-fix-regressions COMMAND p1-live-navigation-tests
            gapAndStaleRegression missingDbfRegression movingCandidate incomingEdgeRemainsOnRoute
            cancelledRerouteRetainsPhysicalSlot
            candidateWaitsForLatest incompatibleCandidate sixSecondIntegrity initialPreparationRejected
            legalEmptyTableAndManualMatching batchMatchingFitsTableLimit preparationBudgetRecovers integrityBudgetStops)
        # 1 号：地图页模拟导航全链路（真值 → 模拟 GPS → 真实 FMM → 拖离路线偏航 → 重算 → 到达）。
        add_test(NAME map-simulated-drive-fmm COMMAND p1-live-navigation-tests simulatedDriveMatchesReroutesAndArrives realLocationDrive slowMatchingStillShowsVehicle dragJustOffRouteResumes)
        set_tests_properties(map-simulated-drive-fmm PROPERTIES TIMEOUT 180 ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;P1_FMM_EXECUTABLE=${P1_FMM_EXECUTABLE};P1_UBODT_EXECUTABLE=${P1_UBODT_EXECUTABLE}")
        set_tests_properties(member3-live-fmm member3-live-fix-regressions PROPERTIES TIMEOUT 180 ENVIRONMENT
            "P1_FMM_EXECUTABLE=${P1_FMM_EXECUTABLE};P1_UBODT_EXECUTABLE=${P1_UBODT_EXECUTABLE}")
    else()
        message(STATUS "Real live FMM tests require Linux, P1_FMM_EXECUTABLE and P1_UBODT_EXECUTABLE")
    endif()
    # 1 号：导航语音引导（转弯识别方案 B、道路名/限速、播报调度），DEC-20261202-1-guidance-maneuver-01。
    qt_add_executable(p1-guidance-tests tests/GuidanceTests.cpp tests/GuidanceScenarios.h)
    target_link_libraries(p1-guidance-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME navigation-guidance COMMAND p1-guidance-tests)
    qt_add_executable(p1-driving-costs-tests tests/DrivingCostsTests.cpp)
    target_link_libraries(p1-driving-costs-tests PRIVATE p1_navigation_core Qt6::Test)
    add_test(NAME driving-costs COMMAND p1-driving-costs-tests)
    qt_add_executable(p1-navigation-sim-tests tests/NavigationSimulationTests.cpp)
    target_link_libraries(p1-navigation-sim-tests PRIVATE p1_ui p1_navigation Qt6::Test)
    add_test(NAME navigation-simulation COMMAND p1-navigation-sim-tests)
endif()
