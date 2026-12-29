cmake_minimum_required(VERSION 3.24)
project(Totems VERSION 1.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
option(TOTEMS_GUI "Build the desktop application and its tests" ON)
option(TOTEMS_REQUIRE_INTEGRATION "Fail instead of skipping when scsynth or built SynthDefs are missing" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Test)
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()
add_compile_definitions(QT_NO_CAST_TO_ASCII QT_NO_KEYWORDS)

add_library(totems_core STATIC
  src/core/model.cpp src/core/language.cpp src/core/scheme.cpp src/core/registry.cpp
  src/core/validate.cpp src/core/evaluate.cpp src/core/edit.cpp src/core/project.cpp)
target_include_directories(totems_core PUBLIC src)
target_link_libraries(totems_core PUBLIC Qt6::Core)

add_library(totems_runtime STATIC
  src/runtime/clock.cpp src/runtime/engine.cpp src/runtime/session.cpp src/runtime/scheduler.cpp)
target_link_libraries(totems_runtime PUBLIC totems_core)

add_executable(totems_trace src/runtime/trace_main.cpp)
target_link_libraries(totems_trace PRIVATE totems_runtime)

if(TOTEMS_GUI)
  include(cmake/gui.cmake)
endif()
include(cmake/synthdefs.cmake)
enable_testing()
add_subdirectory(tests)
