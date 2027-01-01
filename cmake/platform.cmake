# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Select the source files and the libraries of the target system.
#
# Sets these variables:
#   SOLIDVNC_PLATFORM_SOURCES    The source files.
#   SOLIDVNC_PLATFORM_LIBRARIES  The libraries.

if(WIN32)
  set(SOLIDVNC_PLATFORM_SOURCES src/platform/windows.cpp src/platform/dxgi.cpp
    src/platform/windows_program.cpp src/platform/windows_queue.cpp src/platform/windows_sound.cpp)
  set(SOLIDVNC_PLATFORM_LIBRARIES user32 gdi32 advapi32 ole32 winspool)
  return()
endif()

if(APPLE)
  enable_language(OBJCXX)
  set(SOLIDVNC_PLATFORM_SOURCES src/platform/macos.mm src/platform/cups_queue.cpp src/platform/run_program.cpp)
  set_source_files_properties(src/platform/macos.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  # The program has the icon of the approval question as an array of bytes.
  file(READ packaging/icons/solidvnc-question.png icon HEX)
  string(REGEX REPLACE "(..)" "0x\\1," SOLIDVNC_QUESTION_BYTES "${icon}")
  configure_file(src/platform/icon_bytes.h.in icon_bytes.h @ONLY)
  include_directories(${CMAKE_CURRENT_BINARY_DIR})
  set(SOLIDVNC_PLATFORM_LIBRARIES "-framework AppKit" "-framework QuartzCore" "-framework ApplicationServices"
    "-framework Carbon" "-framework CoreMedia" "-framework CoreVideo" "-weak_framework ScreenCaptureKit")
  return()
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11 xext xtst xdamage xfixes xrandr xi)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET
  wayland-client xkbcommon gio-2.0 gio-unix-2.0 libpipewire-0.3)
pkg_get_variable(WAYLAND_PROTOCOLS wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(SOLIDVNC_PLATFORM_SOURCES src/platform/linux.cpp src/platform/x11.cpp src/platform/wayland.cpp
  src/platform/wayland_clipboard.cpp src/platform/cups_queue.cpp src/platform/run_program.cpp
  src/platform/desktop_session.cpp src/platform/pipewire.cpp src/platform/pulse_sound.cpp)
set(SOLIDVNC_PLATFORM_LIBRARIES PkgConfig::X11 PkgConfig::WAYLAND ${CMAKE_DL_LIBS})

set(SOLIDVNC_PROTOCOLS ${CMAKE_CURRENT_BINARY_DIR}/protocols)
file(MAKE_DIRECTORY ${SOLIDVNC_PROTOCOLS})
include_directories(SYSTEM ${SOLIDVNC_PROTOCOLS})
file(READ packaging/icons/solidvnc-question.svg SOLIDVNC_QUESTION_ICON)
configure_file(src/platform/icons.h.in icons.h @ONLY)
include_directories(${CMAKE_CURRENT_BINARY_DIR})

# Make the C code for one Wayland protocol.
#
# Parameters:
#   protocol  The XML file.
#   sources   The variable that gets the names of the C files.
function(solidvnc_protocol protocol sources)
  get_filename_component(name ${protocol} NAME_WE)
  get_filename_component(path ${protocol} ABSOLUTE)
  set(output ${SOLIDVNC_PROTOCOLS}/${name}.c ${SOLIDVNC_PROTOCOLS}/${name}-client-protocol.h)
  add_custom_command(
    OUTPUT ${output}
    COMMAND ${WAYLAND_SCANNER} private-code ${path} ${SOLIDVNC_PROTOCOLS}/${name}.c
    COMMAND ${WAYLAND_SCANNER} client-header ${path} ${SOLIDVNC_PROTOCOLS}/${name}-client-protocol.h
    DEPENDS ${path})
  set(${sources} ${${sources}} ${output} PARENT_SCOPE)
endfunction()

foreach(protocol ${WAYLAND_PROTOCOLS}/stable/xdg-shell/xdg-shell.xml
    ${WAYLAND_PROTOCOLS}/unstable/xdg-output/xdg-output-unstable-v1.xml
    protocols/virtual-keyboard-unstable-v1.xml protocols/wlr-screencopy-unstable-v1.xml
    protocols/wlr-data-control-unstable-v1.xml
    protocols/wlr-virtual-pointer-unstable-v1.xml)
  solidvnc_protocol(${protocol} SOLIDVNC_PLATFORM_SOURCES)
endforeach()
