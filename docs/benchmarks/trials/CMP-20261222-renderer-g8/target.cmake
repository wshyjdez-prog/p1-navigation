add_executable(rbench /tmp/claude-1000/s/192008682986/scratchpad/bench.cpp)
target_link_libraries(rbench PRIVATE p1_ui)
add_executable(rflow /tmp/claude-1000/s/192008682986/scratchpad/flow.cpp)
target_link_libraries(rflow PRIVATE p1_ui p1_navigation Qt6::Test)
