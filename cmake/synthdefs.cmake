include(cmake/find_supercollider.cmake)
set(TOTEMS_DEFS ${PROJECT_SOURCE_DIR}/synthdefs/compiled)
add_custom_target(build_synthdefs
  COMMAND ${CMAKE_COMMAND} -DSCLANG=${SCLANG} -DSCRIPT=${PROJECT_SOURCE_DIR}/synthdefs/build.scd
          -DMANIFESTS=${PROJECT_SOURCE_DIR}/synthdefs/manifests -DOUT=${TOTEMS_DEFS}
          -DWORK=${CMAKE_BINARY_DIR}/synthdefs-work -P ${PROJECT_SOURCE_DIR}/cmake/build_synthdefs.cmake
  USES_TERMINAL VERBATIM)
if(TARGET Totems)
  add_custom_command(TARGET build_synthdefs POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${TOTEMS_DEFS} ${TOTEMS_RESOURCE_DIR}/synthdefs VERBATIM)
endif()
