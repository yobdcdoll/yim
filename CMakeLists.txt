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
  src/core/pinyin.cpp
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

# ---------------------------------------------------------------------------
# YimIme.dll: x64 TSF text service (TIP). Loaded into host application processes,
# so it contains no networking code, only local lexicon files + named-pipe IPC.
# ---------------------------------------------------------------------------
add_library(YimIme SHARED
  src/tsf/dllmain.cpp
  src/tsf/classfactory.cpp
  src/tsf/register.cpp
  src/tsf/module_state.cpp
  src/tsf/edit_session.cpp
  src/tsf/candidate_window.cpp
  src/tsf/text_service.cpp
  src/tsf/YimIme.def
)
target_link_libraries(YimIme PRIVATE yim_core yim_common ole32 oleaut32 uuid user32 gdi32 advapi32)
set_target_properties(YimIme PROPERTIES OUTPUT_NAME "YimIme" PREFIX "" SUFFIX ".dll")
target_compile_definitions(YimIme PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# Diagnostic/activation CLI for the TIP language profile (used by scripts and tests).
add_executable(yim_tipctl src/tools/yim_tipctl.cpp)
target_link_libraries(yim_tipctl PRIVATE ole32 oleaut32 uuid)
target_include_directories(yim_tipctl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

# Tests are appended below.

if(YIM_BUILD_TESTS)
  enable_testing()
  add_executable(yim_core_tests tests/core_tests.cpp)
  target_link_libraries(yim_core_tests PRIVATE yim_core yim_common)
  target_compile_definitions(yim_core_tests PRIVATE YIM_SOURCE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME core_tests COMMAND yim_core_tests)

  add_executable(yim_lexquery tests/lexquery.cpp)
  target_link_libraries(yim_lexquery PRIVATE yim_core yim_common)
endif()
