find_package(Qt6 6.5 REQUIRED COMPONENTS Gui Widgets Network)
# Qt 6.8 links AGL, which the macOS 26 SDK no longer ships. Nothing here uses it.
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL)
  get_target_property(_gl WrapOpenGL::WrapOpenGL INTERFACE_LINK_LIBRARIES)
  if(_gl)
    list(FILTER _gl EXCLUDE REGEX "AGL")
    set_target_properties(WrapOpenGL::WrapOpenGL PROPERTIES INTERFACE_LINK_LIBRARIES "${_gl}")
  endif()
endif()
add_library(totems_sc STATIC src/sc/osc.cpp src/sc/backend.cpp src/sc/server.cpp)
target_link_libraries(totems_sc PUBLIC totems_runtime Qt6::Network)
add_library(totems_ui STATIC src/ui/layout.cpp src/ui/performance.cpp src/ui/chooser.cpp src/ui/canvas.cpp src/ui/carved.cpp src/ui/navigator.cpp src/ui/accessible.cpp src/ui/window.cpp)
target_link_libraries(totems_ui PUBLIC totems_sc Qt6::Widgets)
if(APPLE)
  enable_language(OBJCXX)
  target_sources(totems_ui PRIVATE src/ui/activity.mm)
  set_source_files_properties(src/ui/activity.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc SKIP_AUTOMOC ON)
  target_link_libraries(totems_ui PUBLIC "-framework Foundation")
else()
  target_sources(totems_ui PRIVATE src/ui/activity.cpp)
endif()

add_executable(Totems MACOSX_BUNDLE WIN32 src/ui/main.cpp)
target_link_libraries(Totems PRIVATE totems_ui)
target_compile_definitions(Totems PRIVATE TOTEMS_VERSION="${PROJECT_VERSION}")
set_target_properties(Totems PROPERTIES
  MACOSX_BUNDLE_GUI_IDENTIFIER org.totems.Totems
  MACOSX_BUNDLE_BUNDLE_NAME Totems
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
if(APPLE)
  set(TOTEMS_RESOURCE_DIR $<TARGET_FILE_DIR:Totems>/../Resources)
else()
  set(TOTEMS_RESOURCE_DIR $<TARGET_FILE_DIR:Totems>)
endif()
# Resources are staged by their own target so that editing one never needs a relink.
add_custom_target(stage_resources ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/synthdefs/compiled ${TOTEMS_RESOURCE_DIR}/synthdefs
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/examples ${TOTEMS_RESOURCE_DIR}/examples VERBATIM)
add_dependencies(stage_resources Totems)

add_executable(make_examples EXCLUDE_FROM_ALL src/ui/make_examples.cpp)
target_link_libraries(make_examples PRIVATE totems_ui)

# A copy of the application that carries its own Qt, signed for this machine only.
if(APPLE)
  find_program(MACDEPLOYQT macdeployqt HINTS ${Qt6_DIR}/../../../bin)
  if(MACDEPLOYQT)
    add_custom_target(package_app
      COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/package
      COMMAND ${CMAKE_COMMAND} -E copy_directory $<TARGET_BUNDLE_DIR:Totems> ${CMAKE_BINARY_DIR}/package/Totems.app
      COMMAND ${MACDEPLOYQT} ${CMAKE_BINARY_DIR}/package/Totems.app
      COMMAND codesign --force --deep --sign - ${CMAKE_BINARY_DIR}/package/Totems.app
      VERBATIM)
    add_dependencies(package_app stage_resources)
  endif()
endif()
