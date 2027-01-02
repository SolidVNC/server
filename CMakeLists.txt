# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
cmake_minimum_required(VERSION 3.24)
project(solidvnc-server VERSION 0.1.0 LANGUAGES C CXX)

option(SOLIDVNC_TESTS "Build the tests" OFF)
option(SOLIDVNC_RIGS "Build the helper of the Wayland rigs (Linux only)" OFF)
option(SOLIDVNC_FUZZ "Build the fuzz tests (Linux and clang only)" OFF)
option(SOLIDVNC_SERVER "Build the server" ON)
option(SOLIDVNC_WINDOW "Build the settings window (clang or clang-retro only)" OFF)
option(SOLIDVNC_WERROR "Stop the build on a compiler warning" OFF)

include(cmake/dependencies.cmake)
if(SOLIDVNC_FUZZ)
  # The libraries must have the coverage data that the fuzzer reads. The core does the same.
  add_compile_options(-fsanitize=fuzzer-no-link)
endif()
# The local connection between the server and its window.
add_library(solidvnc_control STATIC
  src/control/control_client.cpp
  src/control/control_server.cpp
  src/control/message.cpp)
target_include_directories(solidvnc_control PUBLIC include src)
target_link_libraries(solidvnc_control PUBLIC solidvnc::base)
if(WIN32)
  target_sources(solidvnc_control PRIVATE src/control/local_socket_windows.cpp src/control/pipe_windows.cpp)
  target_link_libraries(solidvnc_control PUBLIC solidvnc_platform PRIVATE advapi32)
else()
  target_sources(solidvnc_control PRIVATE src/control/local_socket_unix.cpp src/control/socket_stream.cpp)
endif()
solidvnc_options(solidvnc_control)

if(SOLIDVNC_WINDOW)
  add_subdirectory(src/window)
endif()
include(cmake/notices.cmake)
if(NOT SOLIDVNC_SERVER)
  return()
endif()

include(cmake/platform.cmake)
add_library(solidvnc_platform STATIC src/image.cpp src/pointer_shape.cpp src/joined_capture.cpp src/sound_capture.cpp
  src/platform/file_desk.cpp src/platform/keyboard_input.cpp
  src/platform/monitor_layout.cpp ${SOLIDVNC_PLATFORM_SOURCES})
target_include_directories(solidvnc_platform PUBLIC include)
target_link_libraries(solidvnc_platform PUBLIC solidvnc::files PRIVATE solidvnc::base ${SOLIDVNC_PLATFORM_LIBRARIES})

add_executable(sharetrial tools/sharetrial.cpp)
target_link_libraries(sharetrial PRIVATE solidvnc_platform)

add_library(solidvnc_service STATIC
  src/printing/ipp_message.cpp
  src/printing/ipp_printer.cpp
  src/printing/local_http.cpp
  src/printing/print_desk.cpp
  src/printing/print_feed.cpp
  src/router/find_router.cpp
  src/router/http.cpp
  src/router/port_control.cpp
  src/router/port_keeper.cpp
  src/router/udp_socket.cpp
  src/router/upnp.cpp
  src/service/access_list.cpp
  src/service/accounts_$<IF:$<BOOL:${WIN32}>,windows,unix>.cpp
  src/service/activity_log.cpp
  src/service/address_rules.cpp
  src/service/credentials.cpp
  src/service/file_messages.cpp
  src/service/gatekeeper.cpp
  src/service/gateway_door.cpp
  src/service/helper_channel.cpp
  src/service/helper_host.cpp
  src/service/helper_keeper.cpp
  src/service/helper_platform.cpp
  src/service/input_control.cpp
  src/service/local_addresses.cpp
  src/service/network_cards.cpp
  src/service/log_file.cpp
  src/service/managed_settings.cpp
  src/service/radius.cpp
  src/service/screen_reader.cpp
  src/service/session_effects.cpp
  src/service/session_recorder.cpp
  src/service/settings.cpp
  src/service/shared_desktop.cpp
  src/service/sign_in_guard.cpp
  src/service/single_sign_on.cpp
  src/service/sound_feed.cpp
  src/service/text.cpp
  src/service/vnc_server.cpp
  src/service/work_queue.cpp
  src/service/workplace.cpp)
target_include_directories(solidvnc_service PUBLIC include src)
target_link_libraries(solidvnc_service PUBLIC solidvnc_control solidvnc_platform solidvnc::p2p solidvnc::policy
  solidvnc::record solidvnc::print solidvnc::rfb solidvnc::sso PRIVATE solidvnc_mbedtls)
if(WIN32)
  target_sources(solidvnc_service PRIVATE src/service/seat_windows.cpp)
  target_link_libraries(solidvnc_service PRIVATE advapi32 wsock32)
else()
  target_link_libraries(solidvnc_service PRIVATE pam)
  if(APPLE)
    target_sources(solidvnc_service PRIVATE src/service/seat_macos.cpp)
    target_link_libraries(solidvnc_service PRIVATE "-framework ApplicationServices"
      "-framework SystemConfiguration")
  else()
    pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
    target_sources(solidvnc_service PRIVATE src/service/linux_desktops.cpp src/service/linux_program.cpp
      src/service/seat_linux.cpp)
    target_link_libraries(solidvnc_service PRIVATE PkgConfig::SYSTEMD)
  endif()
endif()

add_executable(solidvnc-server src/server/main.cpp src/server/run_server.cpp src/server/server_host.cpp)
if(WIN32)
  enable_language(RC)
  target_sources(solidvnc-server PRIVATE src/server/service_windows.cpp src/server/solidvnc-server.rc)
  set_source_files_properties(src/server/solidvnc-server.rc PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}
    OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/solidvnc-question.ico)
else()
  target_sources(solidvnc-server PRIVATE src/server/service_unix.cpp
    src/server/service_$<IF:$<BOOL:${APPLE}>,macos,linux>.cpp)
  file(READ packaging/launchd/com.solidvnc.server.plist SOLIDVNC_DAEMON)
  file(READ packaging/launchd/com.solidvnc.server.helper.plist SOLIDVNC_AGENT)
  file(READ packaging/pam/solidvnc.macos SOLIDVNC_PAM_MACOS)
  file(READ packaging/systemd/solidvnc-server.service SOLIDVNC_UNIT)
  file(READ packaging/pam/solidvnc.debian SOLIDVNC_PAM_DEBIAN)
  file(READ packaging/pam/solidvnc.fedora SOLIDVNC_PAM_FEDORA)
  file(READ packaging/pam/solidvnc-desktop.debian SOLIDVNC_PAM_DESKTOP_DEBIAN)
  file(READ packaging/pam/solidvnc-desktop.fedora SOLIDVNC_PAM_DESKTOP_FEDORA)
  if(NOT APPLE)
    target_sources(solidvnc-server PRIVATE src/server/desktop_linux.cpp)
    target_link_libraries(solidvnc-server PRIVATE pam)
  endif()
  configure_file(src/server/service_files.h.in service_files.h @ONLY)
  target_include_directories(solidvnc-server PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
endif()
target_include_directories(solidvnc-server PRIVATE src/server)
target_link_libraries(solidvnc-server PRIVATE solidvnc_service)

set(targets solidvnc_platform sharetrial solidvnc_service solidvnc-server)
if(WIN32)
  target_sources(solidvnc_service PRIVATE src/logon/logon_pipe.cpp)
  # The logon screen of Windows Vista and later loads this library.
  include(CheckIncludeFiles)
  check_include_files("windows.h;credentialprovider.h" HAVE_CREDENTIAL_PROVIDER LANGUAGE CXX)
  if(HAVE_CREDENTIAL_PROVIDER)
    add_library(solidvnc-logon SHARED src/logon/credential_provider.cpp src/logon/logon_pipe.cpp
      src/logon/solidvnc-logon.def)
    set_target_properties(solidvnc-logon PROPERTIES PREFIX "")
    target_link_libraries(solidvnc-logon PRIVATE solidvnc::base ole32 secur32)
    list(APPEND targets solidvnc-logon)
  endif()
endif()
if(SOLIDVNC_TESTS)
  enable_testing()
  include(cmake/tests.cmake)
  list(APPEND targets test_service sendkeys)
endif()
if(SOLIDVNC_FUZZ)
  add_subdirectory(fuzz)
endif()
if(SOLIDVNC_RIGS)
  include(cmake/rigs.cmake)
  list(APPEND targets press)
endif()

foreach(target ${targets})
  target_compile_features(${target} PUBLIC cxx_std_20)
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8
      $<$<BOOL:${SOLIDVNC_WERROR}>:/WX>)
  else()
    # GCC 13 gives incorrect overflow warnings for std::vector with -O3.
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wshadow
      $<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>
      $<$<BOOL:${SOLIDVNC_WERROR}>:-Werror>)
  endif()
  if(WIN32)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
      _CRT_SECURE_NO_WARNINGS)
  endif()
endforeach()
