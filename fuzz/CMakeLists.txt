# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial

# Add one fuzz test.
#
# Parameters:
#   name  The name of the program.
function(solidvnc_server_fuzz name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE solidvnc_service)
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
  solidvnc_options(${name})
  add_dependencies(fuzz ${name})
endfunction()

add_custom_target(fuzz)
solidvnc_server_fuzz(fuzz_control)
solidvnc_server_fuzz(fuzz_helper)
solidvnc_server_fuzz(fuzz_printer)
solidvnc_server_fuzz(fuzz_radius)
