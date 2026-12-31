# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Build the unit tests. CI keeps the source of doctest for the next run.
if(DEFINED ENV{FETCHCONTENT_BASE_DIR})
  set(FETCHCONTENT_BASE_DIR "$ENV{FETCHCONTENT_BASE_DIR}" CACHE PATH "The dependencies")
endif()
include(FetchContent)
FetchContent_Declare(doctest
  GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG 2d0a9359a60c51affe2a9bebb1be1dca47868151 # v2.5.3
  SOURCE_SUBDIR solidvnc-not-used
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(doctest)

add_executable(test_service
  tests/main.cpp
  tests/service/test_access.cpp
  tests/service/test_accounts.cpp
  tests/service/test_activity_log.cpp
  tests/service/test_gatekeeper.cpp
  tests/service/test_input_control.cpp
  tests/service/test_screen_reader.cpp
  tests/service/test_session_effects.cpp
  tests/service/test_settings.cpp)
target_include_directories(test_service SYSTEM PRIVATE ${doctest_SOURCE_DIR})
target_include_directories(test_service PRIVATE tests)
target_link_libraries(test_service PRIVATE solidvnc_service)
add_test(NAME service COMMAND test_service)
