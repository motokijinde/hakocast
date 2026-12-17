cmake_minimum_required(VERSION 3.20)
project(HakoCastCore C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)

find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

add_library(hakocast_core STATIC
    src/core_api.cpp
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
target_include_directories(hakocast_core PUBLIC include src)
target_include_directories(hakocast_core SYSTEM PUBLIC third_party)
target_compile_options(hakocast_core PRIVATE -Wall -Wextra)
target_link_libraries(hakocast_core PUBLIC SQLite::SQLite3 Threads::Threads
    "-framework CoreFoundation" "-framework CoreServices" "-framework Security" "-framework CFNetwork")

# コアだけを動かす動作確認用
add_executable(hakocast_dev src/dev_main.cpp)
target_link_libraries(hakocast_dev PRIVATE hakocast_core)

enable_testing()
add_executable(hakocast_tests tests/tests.cpp)
target_compile_options(hakocast_tests PRIVATE -Wall -Wextra)
target_link_libraries(hakocast_tests PRIVATE hakocast_core)
add_test(NAME core COMMAND hakocast_tests)

# ffmpeg / ffprobe が PATH に必要
add_executable(hakocast_stream_tests tests/stream_tests.cpp)
target_compile_options(hakocast_stream_tests PRIVATE -Wall -Wextra)
target_link_libraries(hakocast_stream_tests PRIVATE hakocast_core)
add_test(NAME stream COMMAND hakocast_stream_tests)

add_executable(hakocast_engine_tests tests/engine_tests.cpp tests/c_api_check.c)
target_compile_options(hakocast_engine_tests PRIVATE -Wall -Wextra)
target_link_libraries(hakocast_engine_tests PRIVATE hakocast_core)
add_test(NAME engine COMMAND hakocast_engine_tests)
