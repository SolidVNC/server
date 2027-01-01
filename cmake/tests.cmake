# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Build the unit tests.

add_executable(test_service
  tests/main.cpp
  tests/printing/test_ipp_message.cpp
  tests/printing/test_ipp_printer.cpp
  tests/service/test_access.cpp
  tests/service/test_accounts.cpp
  tests/service/test_activity_log.cpp
  tests/service/test_control.cpp
  tests/service/test_gatekeeper.cpp
  tests/service/test_gateway_door.cpp
  tests/service/test_helper.cpp
  tests/service/test_pointer_shape.cpp
  tests/service/test_input_control.cpp
  tests/service/test_joined_capture.cpp
  tests/service/test_keyboard_input.cpp
  tests/service/test_monitor_layout.cpp
  tests/service/test_local_addresses.cpp
  tests/service/test_managed_settings.cpp
  tests/service/test_radius.cpp
  tests/service/test_router.cpp
  tests/service/test_screen_reader.cpp
  tests/service/test_session_effects.cpp
  tests/service/test_settings.cpp
  tests/service/test_single_sign_on.cpp
  tests/service/test_vnc_server.cpp)
target_include_directories(test_service SYSTEM PRIVATE ${doctest_SOURCE_DIR})
target_include_directories(test_service PRIVATE tests)
# The core has a small gateway for tests.
FetchContent_GetProperties(solidvnc_core)
set_source_files_properties(tests/service/test_gateway_door.cpp PROPERTIES
  INCLUDE_DIRECTORIES "${solidvnc_core_SOURCE_DIR}/tests/support;${solidvnc_core_SOURCE_DIR}/src/p2p")
# The test of single sign-on makes keys with the encryption library of the core.
target_link_libraries(test_service PRIVATE solidvnc_service solidvnc_mbedtls)
# tests/windows/service.ps1 uses this client.
add_executable(sendkeys tests/rigs/sendkeys.cpp)
target_link_libraries(sendkeys PRIVATE solidvnc::files solidvnc::p2p solidvnc::print solidvnc::rfb solidvnc::sso)
# tests/rigs/server.sh uses this client.
add_dependencies(test_service vncprobe sendkeys)
set_target_properties(vncprobe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
add_test(NAME service COMMAND test_service)
