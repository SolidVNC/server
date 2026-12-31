# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Build "press", which answers the permission prompts in the Wayland rigs.

set(rig_sources tests/rigs/press.cpp)
# The license of this protocol is LGPL, thus this repository does not contain it
# and no product uses it. The package plasma-wayland-protocols supplies it.
find_file(KDE_FAKE_INPUT plasma-wayland-protocols/fake-input.xml PATH_SUFFIXES share)
if(KDE_FAKE_INPUT)
  solidvnc_protocol(${KDE_FAKE_INPUT} rig_sources)
endif()

add_executable(press ${rig_sources})
target_include_directories(press PRIVATE src)
target_link_libraries(press PRIVATE solidvnc_platform ${SOLIDVNC_PLATFORM_LIBRARIES})
if(KDE_FAKE_INPUT)
  target_compile_definitions(press PRIVATE HAVE_FAKE_INPUT)
endif()
