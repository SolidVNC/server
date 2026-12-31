# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# The settings window. It uses the appearance and the MFC library of the client.

# The functions of the client for resources use these variables of FetchContent.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
FetchContent_GetProperties(mfc)
if(WIN32)
  set(mfc_portable FALSE)
  enable_language(RC)
else()
  set(mfc_portable TRUE)
endif()

add_executable(solidvnc-server-window WIN32
  main.cpp
  server_link.cpp
  server_program_$<IF:$<BOOL:${WIN32}>,windows,unix>.cpp
  server_window.cpp
  settings_sheet.cpp
  state_view.cpp
  tray_icon_$<IF:$<BOOL:${WIN32}>,windows,none>.cpp
  ../service/access_list.cpp
  ../service/text.cpp)
target_include_directories(solidvnc-server-window PRIVATE ../../include ..)
target_link_libraries(solidvnc-server-window PRIVATE solidvnc_gui solidvnc_control)
target_compile_definitions(solidvnc-server-window PRIVATE SOLIDVNC_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_compile_definitions(solidvnc-server-window PRIVATE NOMINMAX)
  if(NOT CLANG_RETRO_TARGET STREQUAL "win95")
    target_compile_definitions(solidvnc-server-window PRIVATE UNICODE _UNICODE)
  endif()
endif()
solidvnc_options(solidvnc-server-window)
set_target_properties(solidvnc-server-window PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

file(GLOB icons RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS res/*)
solidvnc_add_resources(solidvnc-server-window server.rc resource.h ${icons})
