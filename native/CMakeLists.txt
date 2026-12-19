cmake_minimum_required(VERSION 3.21)
project(reaper_easymidi VERSION 0.5.0 LANGUAGES CXX)

# Native REAPER extension: shows the Easy Midi page (dist/index.html) in a web view
# and inserts what it sends as MIDI items through the REAPER API. Linux and Windows.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)
FetchContent_Declare(reaper_sdk
  GIT_REPOSITORY https://github.com/justinfrankel/reaper-sdk.git
  GIT_TAG 61cc0d4ada1e4d8438186ed8ba5e5f9d72b148b9
  SOURCE_SUBDIR none)
FetchContent_Declare(webview
  GIT_REPOSITORY https://github.com/webview/webview.git
  GIT_TAG f244320ab0d82fdab98a094e02996fc26d0ffd0c)
set(WEBVIEW_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(WEBVIEW_BUILD_STATIC_LIBRARY OFF CACHE BOOL "" FORCE)
set(WEBVIEW_BUILD_AMALGAMATION OFF CACHE BOOL "" FORCE)
set(WEBVIEW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WEBVIEW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WEBVIEW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(WEBVIEW_ENABLE_CHECKS OFF CACHE BOOL "" FORCE)
set(WEBVIEW_INSTALL_TARGETS OFF CACHE BOOL "" FORCE)
set(WEBVIEW_ENABLE_PACKAGING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(reaper_sdk webview)

add_library(easymidi_core STATIC src/song.cpp src/transport.cpp src/lanes.cpp)
target_include_directories(easymidi_core PUBLIC src ${reaper_sdk_SOURCE_DIR}/sdk)
target_compile_definitions(easymidi_core PUBLIC NOMINMAX WDL_NO_DEFINE_MINMAX)

if(NOT WIN32)
  # reaper_plugin.h includes ../WDL/swell/swell.h for HWND and friends on Linux.
  FetchContent_Declare(wdl
    GIT_REPOSITORY https://github.com/justinfrankel/WDL.git
    GIT_TAG 7e9c721bfc2a0bd0a439f9dac60bdd2c66612b41
    SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(wdl)
  target_include_directories(easymidi_core PUBLIC ${wdl_SOURCE_DIR}/WDL)
  target_compile_definitions(easymidi_core PUBLIC SWELL_PROVIDED_BY_APP)
endif()

set(PLUGIN_SOURCES src/main.cpp src/editor.cpp src/preview.cpp)
if(NOT WIN32)
  # Receives SWELL's function table from REAPER (SWELL_dllMain).
  list(APPEND PLUGIN_SOURCES ${wdl_SOURCE_DIR}/WDL/swell/swell-modstub-generic.cpp)
endif()
add_library(reaper_easymidi SHARED ${PLUGIN_SOURCES})
target_link_libraries(reaper_easymidi PRIVATE easymidi_core webview::core)
# REAPER loads any reaper_*.dll / reaper_*.so from UserPlugins.
if(WIN32)
  set_target_properties(reaper_easymidi PROPERTIES PREFIX "" OUTPUT_NAME "reaper_easymidi-x64")
else()
  set_target_properties(reaper_easymidi PROPERTIES PREFIX "" OUTPUT_NAME "reaper_easymidi-${CMAKE_SYSTEM_PROCESSOR}")
endif()
if(WIN32)
  target_link_libraries(reaper_easymidi PRIVATE ole32 shell32 shlwapi user32 version advapi32)
endif()

option(EASYMIDI_TESTS "Build tests" ON)
if(EASYMIDI_TESTS)
  enable_testing()
  add_executable(song_test tests/song_test.cpp tests/mock_reaper.cpp)
  target_link_libraries(song_test PRIVATE easymidi_core)
  add_test(NAME song_test COMMAND song_test)
  add_executable(transport_test tests/transport_test.cpp tests/mock_reaper.cpp)
  target_link_libraries(transport_test PRIVATE easymidi_core)
  add_test(NAME transport_test COMMAND transport_test)
  if(NOT WIN32)
    # Opens the real page in the web view outside REAPER and sends a pattern through the bridge.
    add_executable(editor_test tests/editor_test.cpp tests/mock_reaper.cpp src/editor.cpp src/preview.cpp)
    target_link_libraries(editor_test PRIVATE easymidi_core webview::core)
    target_compile_definitions(editor_test PRIVATE EASYMIDI_PAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../dist")
    # Loads the built extension like REAPER does and runs its action.
    add_executable(plugin_test tests/plugin_test.cpp tests/mock_reaper.cpp)
    target_link_libraries(plugin_test PRIVATE easymidi_core webview::core ${CMAKE_DL_LIBS})
    target_compile_definitions(plugin_test PRIVATE EASYMIDI_PAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../dist"
      EASYMIDI_PLUGIN="$<TARGET_FILE:reaper_easymidi>")
    add_dependencies(plugin_test reaper_easymidi)
  endif()
endif()
