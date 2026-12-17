cmake_minimum_required(VERSION 3.21)

# Prefer the local Qt MinGW toolchain only when it exists on this Windows host.
set(LOCAL_QT_ROOT "D:/Software/Edit/Qt")
if(WIN32 AND EXISTS "${LOCAL_QT_ROOT}/Tools/mingw1310_64/bin/g++.exe")
    set(CMAKE_C_COMPILER "${LOCAL_QT_ROOT}/Tools/mingw1310_64/bin/gcc.exe" CACHE FILEPATH "C compiler")
    set(CMAKE_CXX_COMPILER "${LOCAL_QT_ROOT}/Tools/mingw1310_64/bin/g++.exe" CACHE FILEPATH "C++ compiler")
endif()

project(LogManager LANGUAGES CXX)

if(NOT CMAKE_PREFIX_PATH AND WIN32 AND EXISTS "${LOCAL_QT_ROOT}/6.11.1/mingw_64")
    set(CMAKE_PREFIX_PATH "${LOCAL_QT_ROOT}/6.11.1/mingw_64" CACHE PATH "Qt 6 installation prefix")
endif()
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(spdlog CONFIG REQUIRED)
find_package(Threads REQUIRED)

# MinGW: statically linked dependencies (spdlog/fmt) reference pthread
# symbols (__gthr_win32_mutex_*). Link winpthread explicitly; the static
# import library from the Qt-bundled MinGW is used to keep runtime clean.
if(MINGW)
    # Static winpthread provides the __gthr_win32_* internal symbols that
    # statically built dependencies (spdlog/fmt) reference; the .dll.a
    # import lib only exports the pthread_* API.
    set(WINPTHREADS_HINTS
        "D:/Software/Edit/Qt/Tools/mingw1310_64/x86_64-w64-mingw32/lib"
        "D:/Software/Edit/Qt/Tools/mingw1120_64/x86_64-w64-mingw32/lib"
        "C:/mingw64/x86_64-w64-mingw32/lib")
    find_file(WINPTHREADS_STATIC_LIB NAMES libwinpthread.a
        HINTS ${WINPTHREADS_HINTS} NO_DEFAULT_PATH)
    if(WINPTHREADS_STATIC_LIB)
        set(WINPTHREADS_LIB "${WINPTHREADS_STATIC_LIB}")
    else()
        find_library(WINPTHREADS_LIB NAMES winpthread
            HINTS ${WINPTHREADS_HINTS} NO_DEFAULT_PATH)
    endif()
    if(WINPTHREADS_LIB AND NOT WINPTHREADS_LIB-NOTFOUND)
        set(CMAKE_CXX_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES} ${WINPTHREADS_LIB}")
        message(STATUS "Linking winpthread: ${WINPTHREADS_LIB}")
    else()
        message(WARNING "libwinpthread.a not found; MinGW link may fail on pthread symbols")
    endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(LogManager
    app/main.cpp
    ui/main_window.cpp
    ui/main_window.h
    ui/log_table_model.cpp
    ui/log_table_model.h
    ui/trace_waterfall_widget.cpp
    ui/trace_waterfall_widget.h
    ui/cluster_dialog.cpp
    ui/cluster_dialog.h
    src/core/log_reader.cpp
    src/core/log_data_source.cpp
    src/core/encoding.cpp
    src/core/file_tailer.cpp
    src/core/file_watcher.cpp
    src/core/directory_monitor.cpp
    include/core/directory_monitor.h
    src/core/monitor_source.cpp
    src/core/log_monitor.cpp
    include/core/log_monitor.h
    src/logger/logger.cpp
    src/parser/log_parser.cpp
    src/parser/log_filter.cpp
    src/storage/sqlite_db.cpp
    src/storage/log_storage.cpp
    src/storage/log_archive.cpp
    src/storage/sql_log_source.cpp
    src/analysis/trace_geometry.cpp
    include/analysis/trace_geometry.h
    src/analysis/message_template.cpp
    include/analysis/message_template.h
)
target_include_directories(LogManager PRIVATE include ui)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
target_link_libraries(LogManager PRIVATE Qt6::Widgets spdlog::spdlog Threads::Threads unofficial::sqlite3::sqlite3)

# The exes link against the runtime libraries of whichever MinGW compiled them
# (Qt-bundled 13.1 on the dev box). Windows DLL search checks the exe's own
# directory before PATH, so deploy the matching runtime DLLs next to the
# binaries: a run under a foreign PATH (e.g. a plain PowerShell terminal with
# C:\mingw64 ahead of everything) then loads the *matching* libstdc++ instead
# of an incompatible one, instead of dying inside it (0xC0000005).
if(MINGW)
    get_filename_component(MINGW_RUNTIME_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(MINGW_RUNTIME_DLL "libstdc++-6.dll" "libgcc_s_seh-1.dll" "libwinpthread-1.dll")
        if(EXISTS "${MINGW_RUNTIME_BIN}/${MINGW_RUNTIME_DLL}")
            add_custom_command(TARGET LogManager POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MINGW_RUNTIME_BIN}/${MINGW_RUNTIME_DLL}" "${CMAKE_CURRENT_BINARY_DIR}"
                COMMENT "Deploying ${MINGW_RUNTIME_DLL} next to the binaries")
        endif()
    endforeach()
endif()

function(deploy_mingw_runtime target_name)
    # Windows DLL search checks the exe's own directory before PATH. Deploying
    # the matching runtime DLLs next to the binary makes every run pick the
    # compatible libstdc++, even from terminals whose PATH resolves C:\mingw64
    # first (an incompatible DLL there previously crashed LogManager with
    # 0xC0000005 inside libstdc++-6.dll).
    if(MINGW)
        set(_runtime_dlls
            "${MINGW_RUNTIME_BIN}/libstdc++-6.dll"
            "${MINGW_RUNTIME_BIN}/libgcc_s_seh-1.dll"
            "${MINGW_RUNTIME_BIN}/libwinpthread-1.dll")
        foreach(_dll IN LISTS _runtime_dlls)
            if(EXISTS "${_dll}")
                list(APPEND _deploy_cmds COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "${CMAKE_CURRENT_BINARY_DIR}")
            endif()
        endforeach()
        if(_deploy_cmds)
            add_custom_command(TARGET ${target_name} POST_BUILD
                ${_deploy_cmds}
                COMMENT "Deploying matching MinGW runtime DLLs next to ${target_name}")
        endif()
    endif()
endfunction()

add_executable(gen_logs tools/gen_logs/gen_logs.cpp)
deploy_mingw_runtime(gen_logs)

add_executable(live_writer tools/live_writer/live_writer.cpp src/logger/logger.cpp)
target_include_directories(live_writer PRIVATE include)
target_link_libraries(live_writer PRIVATE spdlog::spdlog Threads::Threads)
deploy_mingw_runtime(live_writer)

enable_testing()
find_package(GTest CONFIG REQUIRED)
add_executable(parser_tests
    tests/parser_tests.cpp
    src/core/log_reader.cpp
    src/core/encoding.cpp
    src/parser/log_parser.cpp
    src/parser/log_filter.cpp
)
target_include_directories(parser_tests PRIVATE include)
target_link_libraries(parser_tests PRIVATE GTest::gtest_main)
target_compile_definitions(parser_tests PRIVATE
    TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
)
add_test(NAME parser_tests COMMAND parser_tests)

add_executable(logger_tests
    tests/logger_roundtrip_test.cpp
    src/logger/logger.cpp
    src/core/log_reader.cpp
    src/core/encoding.cpp
    src/parser/log_parser.cpp
)
target_include_directories(logger_tests PRIVATE include)
target_link_libraries(logger_tests PRIVATE GTest::gtest_main spdlog::spdlog)
add_test(NAME logger_tests COMMAND logger_tests)

add_executable(logger_thread_tests
    tests/logger_thread_test.cpp
    src/logger/logger.cpp
    src/parser/log_parser.cpp
)
target_include_directories(logger_thread_tests PRIVATE include)
target_link_libraries(logger_thread_tests PRIVATE GTest::gtest_main spdlog::spdlog)
add_test(NAME logger_thread_tests COMMAND logger_thread_tests)

add_executable(parser_format_tests
    tests/parser_format_test.cpp
    src/parser/log_parser.cpp
)
target_include_directories(parser_format_tests PRIVATE include)
target_link_libraries(parser_format_tests PRIVATE GTest::gtest_main)
target_compile_definitions(parser_format_tests PRIVATE
    TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
)
add_test(NAME parser_format_tests COMMAND parser_format_tests)

add_executable(reader_multi_tests
    tests/reader_multi_test.cpp
    src/core/log_reader.cpp
    src/core/encoding.cpp
    src/parser/log_parser.cpp
)
target_include_directories(reader_multi_tests PRIVATE include)
target_link_libraries(reader_multi_tests PRIVATE GTest::gtest_main)
target_compile_definitions(reader_multi_tests PRIVATE
    TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
)
add_test(NAME reader_multi_tests COMMAND reader_multi_tests)

add_executable(parser_regex_tests
    tests/parser_regex_test.cpp
    src/parser/log_parser.cpp
)
target_include_directories(parser_regex_tests PRIVATE include)
target_link_libraries(parser_regex_tests PRIVATE GTest::gtest_main)
target_compile_definitions(parser_regex_tests PRIVATE
    TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
)
add_test(NAME parser_regex_tests COMMAND parser_regex_tests)

find_package(unofficial-sqlite3 CONFIG REQUIRED)
add_executable(storage_tests tests/storage_tests.cpp src/storage/sqlite_db.cpp src/storage/log_storage.cpp src/storage/log_archive.cpp src/storage/sql_log_source.cpp src/parser/log_filter.cpp)
target_include_directories(storage_tests PRIVATE include)
target_link_libraries(storage_tests PRIVATE GTest::gtest_main unofficial::sqlite3::sqlite3)
add_test(NAME storage_tests COMMAND storage_tests)

add_executable(tailer_tests tests/tailer_tests.cpp src/core/file_tailer.cpp src/core/file_watcher.cpp)
target_include_directories(tailer_tests PRIVATE include)
target_link_libraries(tailer_tests PRIVATE GTest::gtest_main)
add_test(NAME tailer_tests COMMAND tailer_tests)

add_executable(monitor_tests tests/monitor_tests.cpp src/core/monitor_source.cpp)
target_include_directories(monitor_tests PRIVATE include)
target_link_libraries(monitor_tests PRIVATE GTest::gtest_main Qt6::Core Threads::Threads unofficial::sqlite3::sqlite3)
add_test(NAME monitor_tests COMMAND monitor_tests)

add_executable(directory_monitor_tests
    tests/directory_monitor_tests.cpp
    src/core/directory_monitor.cpp
    include/core/directory_monitor.h
    src/core/monitor_source.cpp
    src/core/file_tailer.cpp
    src/core/file_watcher.cpp
    src/parser/log_parser.cpp
    src/storage/sqlite_db.cpp
    src/storage/log_storage.cpp
)
target_include_directories(directory_monitor_tests PRIVATE include)
target_link_libraries(directory_monitor_tests PRIVATE GTest::gtest_main Qt6::Core Threads::Threads unofficial::sqlite3::sqlite3)
add_test(NAME directory_monitor_tests COMMAND directory_monitor_tests)

add_executable(trace_geometry_tests
    tests/trace_geometry_tests.cpp
    src/analysis/trace_geometry.cpp
)
target_include_directories(trace_geometry_tests PRIVATE include)
target_link_libraries(trace_geometry_tests PRIVATE GTest::gtest_main)
add_test(NAME trace_geometry_tests COMMAND trace_geometry_tests)

add_executable(trace_waterfall_widget_tests
    tests/trace_waterfall_widget_tests.cpp
    ui/trace_waterfall_widget.cpp
    ui/trace_waterfall_widget.h
    src/analysis/trace_geometry.cpp
)
target_include_directories(trace_waterfall_widget_tests PRIVATE include ui)
target_link_libraries(trace_waterfall_widget_tests PRIVATE GTest::gtest_main Qt6::Widgets)
add_test(NAME trace_waterfall_widget_tests COMMAND trace_waterfall_widget_tests)
set_tests_properties(trace_waterfall_widget_tests PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(cluster_tests
    tests/cluster_tests.cpp
    src/analysis/message_template.cpp
    src/storage/log_storage.cpp
    src/storage/sqlite_db.cpp
    src/storage/sql_log_source.cpp
    src/parser/log_filter.cpp
)
target_include_directories(cluster_tests PRIVATE include)
target_link_libraries(cluster_tests PRIVATE GTest::gtest_main unofficial::sqlite3::sqlite3)
add_test(NAME cluster_tests COMMAND cluster_tests)

add_executable(cluster_visual_tests
    tests/cluster_visual_tests.cpp
    ui/cluster_dialog.cpp
    ui/cluster_dialog.h
    src/analysis/message_template.cpp
    src/storage/log_storage.cpp
    src/storage/sqlite_db.cpp
    src/storage/sql_log_source.cpp
    src/parser/log_filter.cpp
)
target_include_directories(cluster_visual_tests PRIVATE include ui)
target_link_libraries(cluster_visual_tests PRIVATE
    GTest::gtest_main Qt6::Widgets unofficial::sqlite3::sqlite3)
add_test(NAME cluster_visual_tests COMMAND cluster_visual_tests)
set_tests_properties(cluster_visual_tests PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
