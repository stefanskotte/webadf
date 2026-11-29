# The one version of the wifirom firmware: ../VERSION plus git, for the main board AND the adapter. Both targets call
# this, with the same git scope, so one commit gives both the identical string (the main board compares the adapter's
# reported version with its own, Task 4). The scope is everything either image is built from: wifi-rom/firmware and
# the floppy's sources the main board compiles in place (wifi-floppy/firmware/src).
# wifirom_version_header(<target> <MACRO> <output header>)
set(WIFIROM_VERSION_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
function(wifirom_version_header target macro out)
  add_custom_target(${target} ALL
    BYPRODUCTS ${out}
    COMMAND ${CMAKE_COMMAND} -DVERSION_FILE=${WIFIROM_VERSION_ROOT}/VERSION -DSRC_DIR=${WIFIROM_VERSION_ROOT}
            "-DPATHS=.;../../wifi-floppy/firmware/src" -DOUT=${out} -DMACRO=${macro}
            -P ${WIFIROM_VERSION_ROOT}/cmake/gen_version_header.cmake
    COMMENT "Resolving firmware version" VERBATIM)
endfunction()
