cmake_minimum_required(VERSION 3.20)
project(HakoCastCore C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
endif()

option(HAKOCAST_CORE_SHARED "Build hakocast_core as a shared library (DLL on Windows)" OFF)

find_package(Threads REQUIRED)

set(HAKOCAST_CORE_SOURCES
    src/engine/core_engine.cpp
    src/infra/crypto_token_generator.cpp
    src/infra/ffmpeg_command_builder.cpp
    src/infra/ffprobe_runner.cpp
    src/infra/fsevents_watcher.cpp
    src/infra/path_guard.cpp
    src/infra/process_spawner.cpp
    src/infra/text_normalizer.cpp
    src/network/api_controller.cpp
    src/network/auth_middleware.cpp
    src/network/bonjour_advertiser.cpp
    src/network/hls_controller.cpp
    src/network/http_server.cpp
    src/repository/database.cpp
    src/repository/folder_repository.cpp
    src/repository/history_repository.cpp
    src/repository/settings_repository.cpp
    src/repository/video_repository.cpp
    src/service/hls_transcode_session.cpp
    src/service/library_service.cpp
    src/service/media_asset_generator.cpp
    src/service/scan_scheduler.cpp
    src/service/stream_session_manager.cpp
    src/service/subtitle_cache.cpp)

if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite3.c")
    list(APPEND HAKOCAST_CORE_SOURCES third_party/sqlite3.c)
else()
    find_package(SQLite3 REQUIRED)
endif()

add_library(hakocast_core_impl STATIC ${HAKOCAST_CORE_SOURCES})
target_include_directories(hakocast_core_impl PUBLIC include src)
target_include_directories(hakocast_core_impl SYSTEM PUBLIC third_party)

if(MSVC)
    target_compile_options(hakocast_core_impl PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /utf-8>)
    target_compile_definitions(hakocast_core_impl PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
else()
    target_compile_options(hakocast_core_impl PRIVATE -Wall -Wextra)
endif()

target_link_libraries(hakocast_core_impl PUBLIC Threads::Threads)
if(TARGET SQLite::SQLite3)
    target_link_libraries(hakocast_core_impl PUBLIC SQLite::SQLite3)
endif()

if(APPLE)
    target_link_libraries(hakocast_core_impl PUBLIC
        "-framework CoreFoundation" "-framework CoreServices" "-framework Security" "-framework CFNetwork")
elseif(WIN32)
    target_link_libraries(hakocast_core_impl PUBLIC ws2_32 bcrypt dnsapi normaliz ole32 user32)
endif()

add_library(hakocast_core STATIC src/core_api.cpp)
target_link_libraries(hakocast_core PUBLIC hakocast_core_impl)
if(MSVC)
    target_compile_options(hakocast_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(hakocast_core PRIVATE -Wall -Wextra)
endif()

if(HAKOCAST_CORE_SHARED)
    add_library(hakocast_core_dll SHARED src/core_api.cpp)
    set_target_properties(hakocast_core_dll PROPERTIES OUTPUT_NAME hakocast_core)
    target_compile_definitions(hakocast_core_dll PUBLIC HAKOCAST_CORE_SHARED PRIVATE HAKOCAST_CORE_EXPORTS)
    target_link_libraries(hakocast_core_dll PRIVATE hakocast_core_impl)
    if(MSVC)
        target_compile_options(hakocast_core_dll PRIVATE /W4 /utf-8)
    else()
        target_compile_options(hakocast_core_dll PRIVATE -Wall -Wextra)
    endif()
endif()

# コアだけを動かす動作確認用
add_executable(hakocast_dev src/dev_main.cpp)
if(MSVC)
    target_compile_options(hakocast_dev PRIVATE /W4 /utf-8)
else()
    target_compile_options(hakocast_dev PRIVATE -Wall -Wextra)
endif()
target_link_libraries(hakocast_dev PRIVATE hakocast_core)

enable_testing()
add_executable(hakocast_tests tests/tests.cpp)
if(MSVC)
    target_compile_options(hakocast_tests PRIVATE /W4 /utf-8)
else()
    target_compile_options(hakocast_tests PRIVATE -Wall -Wextra)
endif()
target_link_libraries(hakocast_tests PRIVATE hakocast_core)
add_test(NAME core COMMAND hakocast_tests)

# ffmpeg / ffprobe が PATH に必要
add_executable(hakocast_stream_tests tests/stream_tests.cpp)
if(MSVC)
    target_compile_options(hakocast_stream_tests PRIVATE /W4 /utf-8)
else()
    target_compile_options(hakocast_stream_tests PRIVATE -Wall -Wextra)
endif()
target_link_libraries(hakocast_stream_tests PRIVATE hakocast_core)
add_test(NAME stream COMMAND hakocast_stream_tests)

add_executable(hakocast_engine_tests tests/engine_tests.cpp tests/c_api_check.c)
if(MSVC)
    target_compile_options(hakocast_engine_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /utf-8>)
else()
    target_compile_options(hakocast_engine_tests PRIVATE -Wall -Wextra)
endif()
target_link_libraries(hakocast_engine_tests PRIVATE hakocast_core)
add_test(NAME engine COMMAND hakocast_engine_tests)
