# 本项目写的构建文件，代替上游的 CMakeLists.txt：只编译静态库，并把普通话词典放进程序。
# 上游的 CPP_PINYIN2_EMBED_DICTS 选项在这个提交中无效：它要排除的占位文件 EmbeddedTables.cpp 仍被编译，查到的总是空词典。
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(dictionary "${CMAKE_CURRENT_BINARY_DIR}/embedded_dialects.cpp")
file(GLOB tables CONFIGURE_DEPENDS data/dialects/mandarin/*)
add_custom_command(OUTPUT "${dictionary}"
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/tools/embed_dialects.py" --out "${dictionary}"
            --data "${CMAKE_CURRENT_LIST_DIR}/data/dialects" --dialects mandarin
    DEPENDS tools/embed_dialects.py ${tables} VERBATIM)
file(GLOB_RECURSE sources CONFIGURE_DEPENDS src/*.cpp)
list(REMOVE_ITEM sources "${CMAKE_CURRENT_LIST_DIR}/src/dict/EmbeddedTables.cpp")
add_library(cpp-pinyin2 STATIC ${sources} "${dictionary}")
target_include_directories(cpp-pinyin2 SYSTEM PUBLIC include PRIVATE src src/dict)
target_compile_definitions(cpp-pinyin2 PUBLIC CPP_PINYIN2_STATIC CPP_PINYIN2_EMBED_DICTS=1
    PRIVATE CPP_PINYIN2_LIBRARY CPP_PINYIN2_VERSION_STRING="2.0.0" CPP_PINYIN2_DICT_SUBDIR="")
target_link_libraries(cpp-pinyin2 PRIVATE ${CMAKE_DL_LIBS})
set_target_properties(cpp-pinyin2 PROPERTIES AUTOMOC OFF)
