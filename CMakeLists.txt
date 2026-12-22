cmake_minimum_required(VERSION 3.20)
project(YIM VERSION 0.1.0 LANGUAGES CXX)

# Self-contained binaries: static CRT keeps the TIP DLL independent of the VC++
# redistributable inside arbitrary host processes (Notepad, browsers, Office...).
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/utf-8 /W4 /permissive-)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(YIM_BUILD_TESTS "Build YIM unit tests" ON)

# ---------------------------------------------------------------------------
# Common utilities: JSON, UTF-8, paths, named-pipe IPC. No networking code.
# ---------------------------------------------------------------------------
add_library(yim_common STATIC
  src/common/json.cpp
  src/common/utf.cpp
  src/common/paths.cpp
  src/common/ipc.cpp
)
target_include_directories(yim_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(yim_common PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# ---------------------------------------------------------------------------
# Core lexicon: base dictionary, hotword snapshot, personal frequency, ranking.
# ---------------------------------------------------------------------------
add_library(yim_core STATIC
  src/core/lexicon.cpp
)
target_link_libraries(yim_core PUBLIC yim_common)

# ---------------------------------------------------------------------------
# yim_service.exe: background hotword updater + named-pipe IPC server.
# All network access (WinHTTP) is confined to this executable.
# ---------------------------------------------------------------------------
add_executable(yim_service
  src/service/main.cpp
  src/service/hotword_source.cpp
  src/service/hotword_service.cpp
)
target_link_libraries(yim_service PRIVATE yim_core yim_common winhttp)

# Further targets (YimIme TIP DLL, tests) are appended below.

if(YIM_BUILD_TESTS)
  enable_testing()
  add_executable(yim_core_tests tests/core_tests.cpp)
  target_link_libraries(yim_core_tests PRIVATE yim_core yim_common)
  target_compile_definitions(yim_core_tests PRIVATE YIM_SOURCE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME core_tests COMMAND yim_core_tests)
endif()
