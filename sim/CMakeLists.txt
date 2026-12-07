# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
cmake_minimum_required(VERSION 3.16)
project(echodock-sim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# dsp56300 (GPLv3) at 5694221 with sim/patches applied (see the README)
set(DSP56300_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/dsp56300 CACHE PATH "dsp56300 checkout")
add_subdirectory(${DSP56300_DIR} dsp56300 EXCLUDE_FROM_ALL)

set(CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../core)
add_library(epcore STATIC ${CORE_DIR}/flash.cpp ${CORE_DIR}/dock.cpp ${CORE_DIR}/controller.cpp)
target_include_directories(epcore PUBLIC ${CORE_DIR} PRIVATE ${DSP56300_DIR}/source)
target_link_libraries(epcore PUBLIC dsp56kEmu)

# the DSP program alone, parameters poked by hand
add_executable(probe probe.cpp)
target_include_directories(probe PRIVATE ${DSP56300_DIR}/source)
target_link_libraries(probe PRIVATE dsp56kEmu)

# the controller and the DSP program, as the plugin runs them
add_executable(render render.cpp wav.h)
target_link_libraries(render PRIVATE epcore)
