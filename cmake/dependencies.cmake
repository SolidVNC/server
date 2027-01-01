# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Each dependency has a fixed commit, thus all builds use the same source.
if(DEFINED ENV{FETCHCONTENT_BASE_DIR})
  # CI keeps this directory for the next run.
  set(FETCHCONTENT_BASE_DIR "$ENV{FETCHCONTENT_BASE_DIR}" CACHE PATH "The dependencies")
endif()
include(FetchContent)

# To use a local copy, set FETCHCONTENT_SOURCE_DIR_SOLIDVNC_CORE.
FetchContent_Declare(solidvnc_core
  GIT_REPOSITORY https://github.com/SolidVNC/core.git
  GIT_TAG 7e87611506e715d3761cb80bc6b2649ade5fc67b
  EXCLUDE_FROM_ALL)

# Get the core without its own tests. They have the same options as this
# project. The variables of a function do not change those. The test client of
# the core connects to the server in tests/rigs/server.sh.
function(solidvnc_get_core)
  set(SOLIDVNC_TOOLS ${SOLIDVNC_TESTS})
  foreach(option TESTS BENCH FUZZ)
    set(SOLIDVNC_${option} OFF)
  endforeach()
  FetchContent_MakeAvailable(solidvnc_core)
endfunction()
solidvnc_get_core()

if(SOLIDVNC_TESTS)
  FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG 2d0a9359a60c51affe2a9bebb1be1dca47868151 # v2.5.3
    SOURCE_SUBDIR solidvnc-not-used
    EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(doctest)
endif()

# The settings window has the same appearance as the client, and uses its MFC
# library. Get the client without its programs and tests.
if(SOLIDVNC_WINDOW)
  FetchContent_Declare(solidvnc_client
    GIT_REPOSITORY https://github.com/SolidVNC/client.git
    GIT_TAG 8b1b6ae00873fb0c1e3c046ffaad1c03ecd6e479
    EXCLUDE_FROM_ALL)
  function(solidvnc_get_client)
    foreach(option TESTS BENCH)
      set(SOLIDVNC_${option} OFF)
    endforeach()
    FetchContent_MakeAvailable(solidvnc_client)
  endfunction()
  solidvnc_get_client()
endif()
