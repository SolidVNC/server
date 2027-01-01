# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make the file notices/third-party.txt in the build directory. It has the
# license notices of the parts that other projects made. Each archive contains
# this file. The client makes a different file with this name for its programs.

set(SOLIDVNC_SERVER_NOTICES "${CMAKE_BINARY_DIR}/notices/third-party.txt")
file(WRITE "${SOLIDVNC_SERVER_NOTICES}" "SolidVNC server contains parts from these projects.\n")

# Add one part to the notices.
#
# Parameters:
#   name  The name of the part.
#   text  Its notice.
function(solidvnc_server_notice name text)
  string(REPEAT "=" 72 line)
  file(APPEND "${SOLIDVNC_SERVER_NOTICES}" "\n${line}\n${name}\n${line}\n\n${text}\n")
endfunction()

# Add a dependency from FetchContent to the notices.
#
# Parameters:
#   name        The name of the part.
#   dependency  Its name for FetchContent.
#   file        The file with its license.
function(solidvnc_dependency_notice name dependency file)
  FetchContent_GetProperties(${dependency} SOURCE_DIR directory)
  file(READ "${directory}/${file}" text)
  solidvnc_server_notice("${name}" "${text}")
endfunction()

solidvnc_dependency_notice("zlib" zlib LICENSE)
solidvnc_dependency_notice("Mbed TLS (used with Apache-2.0, and changed by SolidVNC)" mbedtls LICENSE)
solidvnc_dependency_notice("zstd" zstd LICENSE)
solidvnc_dependency_notice("Opus" opus COPYING)
solidvnc_server_notice("EFF large word list"
  "Copyright the Electronic Frontier Foundation, https://www.eff.org/dice\n\
License: Creative Commons Attribution 4.0 International,\n\
https://creativecommons.org/licenses/by/4.0/\n\
SolidVNC changed only the format of the list.")
if(SOLIDVNC_WINDOW)
  solidvnc_dependency_notice("clang-retro MFC (changed by SolidVNC)" mfc LICENSE)
  # The license of these two files is at their end.
  FetchContent_GetProperties(mfc)
  file(READ "${mfc_SOURCE_DIR}/port/src/third_party/stb_truetype.h" text)
  string(FIND "${text}" "This software is available under 2 licenses" start REVERSE)
  if(start EQUAL -1)
    message(FATAL_ERROR "There is no license notice in stb_truetype.h.")
  endif()
  string(SUBSTRING "${text}" ${start} -1 text)
  solidvnc_server_notice("stb_truetype and stb_image, by Sean Barrett" "${text}")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  file(GLOB protocols "${PROJECT_SOURCE_DIR}/protocols/*.xml")
  foreach(protocol ${protocols})
    file(READ "${protocol}" text)
    string(REGEX REPLACE ".*<copyright>(.*)</copyright>.*" "\\1" text "${text}")
    get_filename_component(name "${protocol}" NAME_WE)
    solidvnc_server_notice("The Wayland protocol ${name}" "${text}")
  endforeach()
endif()
