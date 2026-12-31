# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
cmake_minimum_required(VERSION 3.24)
project(solidvnc-server VERSION 0.1.0 LANGUAGES C CXX)

option(SOLIDVNC_RIGS "Build the helper of the Wayland rigs (Linux only)" OFF)
option(SOLIDVNC_WERROR "Stop the build on a compiler warning" OFF)

include(cmake/platform.cmake)

add_library(solidvnc_platform STATIC src/image.cpp ${SOLIDVNC_PLATFORM_SOURCES})
target_include_directories(solidvnc_platform PUBLIC include)
target_link_libraries(solidvnc_platform PRIVATE ${SOLIDVNC_PLATFORM_LIBRARIES})

add_executable(sharetrial tools/sharetrial.cpp)
target_link_libraries(sharetrial PRIVATE solidvnc_platform)

set(targets solidvnc_platform sharetrial)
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
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wshadow
      $<$<BOOL:${SOLIDVNC_WERROR}>:-Werror>)
  endif()
  if(WIN32)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
      _CRT_SECURE_NO_WARNINGS)
  endif()
endforeach()
