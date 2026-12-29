cmake_minimum_required(VERSION 3.24)
project(agent_buddy_simulator VERSION 0.7.0 LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
option(AGENT_SIM_SDL "Build the SDL2 desktop backend" ON)
option(AGENT_SIM_SANITIZE "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

option(AGENT_SIM_DEVICE_LIMITS "Build with the JC4827W543C LVGL pool size and color depth" OFF)
if(AGENT_SIM_DEVICE_LIMITS)
  add_compile_definitions(LV_MEM_SIZE=327680 LV_COLOR_DEPTH=16)
endif()

include(FetchContent)
# cJSON 1.7.19 declares a CMake 3.0 policy baseline, removed by CMake 4.
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0" AND NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()
set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE FILEPATH "" FORCE)
set(LV_CONF_BUILD_DISABLE_EXAMPLES ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_DEMOS ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)
FetchContent_Declare(lvgl
  URL https://codeload.github.com/lvgl/lvgl/tar.gz/refs/tags/v9.2.2
  URL_HASH SHA256=129b4e00e06639fa79d7e8a6cab3c1ecce2445b1a246652ccd34f22e7b17ad6f
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UTILS OFF CACHE BOOL "" FORCE)
set(ENABLE_TARGET_EXPORT OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(cjson
  URL https://codeload.github.com/DaveGamble/cJSON/tar.gz/refs/tags/v1.7.19
  URL_HASH SHA256=7fa616e3046edfa7a28a32d5f9eacfd23f92900fe1f8ccd988c1662f30454562
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(lvgl cjson)
include(cmake/lvgl-mask.cmake)

add_library(agent_model STATIC src/agent_model.c src/demo_source.c src/live_source.c src/desk_sound.c src/utf8.c)
target_include_directories(agent_model PUBLIC src)
target_include_directories(agent_model PRIVATE "${cjson_SOURCE_DIR}")
target_link_libraries(agent_model PRIVATE cjson)
if(NOT MSVC)
  target_link_libraries(agent_model PUBLIC m)
endif()
add_library(agent_radar STATIC ../agent_desk_device/ld2450.c)
target_include_directories(agent_radar PUBLIC src ../agent_desk_device)
add_library(agent_ui STATIC src/agent_ui.c src/desk_review.c src/desk_draft.c src/desk_views.c src/agent_theme.c src/pixel_animation.c
  fonts/agent_font_12.c fonts/agent_font_16.c fonts/agent_font_24.c fonts/agent_session_cjk_16.c fonts/agent_pixel.c)
target_include_directories(agent_ui PUBLIC src)
target_link_libraries(agent_ui PUBLIC agent_model lvgl::lvgl)

add_executable(agent-buddy-sim src/main.c src/platform.c)
target_link_libraries(agent-buddy-sim PRIVATE agent_ui agent_radar)
target_compile_definitions(agent-buddy-sim PRIVATE
  AGENT_DEFAULT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/multi-agent-demo.json")
if(AGENT_SIM_SDL)
  # Keep command-line diagnostics available with the MinGW SDL2 package.
  set(SDL2_NO_MWINDOWS ON)
  find_package(SDL2 2.0.18 CONFIG REQUIRED)
  target_link_libraries(agent-buddy-sim PRIVATE SDL2::SDL2)
  target_compile_definitions(agent-buddy-sim PRIVATE AGENT_SIM_SDL=1 SDL_MAIN_HANDLED)
  if(WIN32)
    add_custom_command(TARGET agent-buddy-sim POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:agent-buddy-sim>"
      COMMENT "Copying the SDL2 runtime beside the simulator")
  endif()
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(sound-tests tests/test_sound.c)
  target_link_libraries(sound-tests PRIVATE agent_model)
  add_test(NAME sound-playback COMMAND sound-tests)
  add_executable(radar-tests tests/test_ld2450.c)
  target_link_libraries(radar-tests PRIVATE agent_radar)
  add_test(NAME radar-presence COMMAND radar-tests)
  add_executable(simulator-tests tests/test_simulator.c src/platform.c)
  target_link_libraries(simulator-tests PRIVATE agent_ui agent_radar)
  target_compile_definitions(simulator-tests PRIVATE
    AGENT_HUB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/hub-questions.json"
    AGENT_DEFAULT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/codex-demo.json"
    AGENT_FONT_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/fonts/corpus.txt")
  add_test(NAME simulator-behavior COMMAND simulator-tests)
  add_executable(hub-device-tests tests/test_hub_device.c src/platform.c)
  target_link_libraries(hub-device-tests PRIVATE agent_ui)
  target_compile_definitions(hub-device-tests PRIVATE
    AGENT_HUB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/hub-questions.json")
  add_test(NAME hub-device-flow COMMAND hub-device-tests)
  add_executable(panel-tests tests/test_panel.c)
  target_link_libraries(panel-tests PRIVATE agent_ui)
  add_test(NAME panel-partial-redraw COMMAND panel-tests)
  add_executable(source-tests tests/test_sources.c)
  target_link_libraries(source-tests PRIVATE agent_model)
  target_compile_definitions(source-tests PRIVATE AGENT_MIXED_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/multi-agent-demo.json")
  add_test(NAME mixed-and-live-sources COMMAND source-tests)
  add_test(NAME headless-render COMMAND agent-buddy-sim
    --headless --state working --snapshot "${CMAKE_CURRENT_BINARY_DIR}/working.ppm")
endif()

foreach(target agent_model agent_radar agent_ui agent-buddy-sim simulator-tests source-tests panel-tests radar-tests sound-tests hub-device-tests)
  if(TARGET ${target})
    if(MSVC)
      target_compile_options(${target} PRIVATE /W4 /utf-8)
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
  endif()
endforeach()
if(AGENT_SIM_SANITIZE AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  foreach(target lvgl cjson agent_model agent_radar agent_ui agent-buddy-sim simulator-tests source-tests panel-tests radar-tests sound-tests hub-device-tests)
    if(TARGET ${target})
      target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(${target} PUBLIC -fsanitize=address,undefined)
    endif()
  endforeach()
endif()
