# 1 号：地图服务端。不得链接 Qt Widgets；server-without-widgets 测试检查这一点。
find_package(Threads REQUIRED)
add_library(p1_server STATIC
    DatasetCatalog.cpp DatasetCatalog.h
    DatasetPublisher.cpp DatasetPublisher.h
    HttpServer.cpp HttpServer.h
    MapServer.cpp MapServer.h
    NavigationSessions.cpp NavigationSessions.h
    OnlineMaps.cpp OnlineMaps.h
    PlannedRoutes.cpp PlannedRoutes.h)
target_include_directories(p1_server PUBLIC "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(p1_server PUBLIC p1_protocol p1_storage p1_data_import p1_map_tiles p1_navigation_core Qt6::Core PRIVATE Qt6::Concurrent p1_voice_commands Boost::headers Threads::Threads)
target_compile_definitions(p1_server PRIVATE P1_SERVER_VERSION="${PROJECT_VERSION}")
qt_add_executable(p1-map-server main.cpp)
qt_add_executable(p1-map-publish PublishMain.cpp)
foreach(server_target p1_server p1-map-server p1-map-publish)
    target_compile_options(${server_target} PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
endforeach()
foreach(server_target p1-map-server p1-map-publish)
    target_link_libraries(${server_target} PRIVATE p1_server)
    target_compile_definitions(${server_target} PRIVATE P1_SERVER_VERSION="${PROJECT_VERSION}")
endforeach()
install(TARGETS p1-map-server p1-map-publish RUNTIME DESTINATION bin)
