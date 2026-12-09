# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
cmake_minimum_required(VERSION 3.22)

# set before project(): without it a macOS build only starts on the macOS version it was built on
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Oldest macOS the binaries run on")

project(EchoDock VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Echo Dock: runs the DSP program of a ToneCore Echo Park module's flash image that the user supplies, with a
# controller written for this project in place of the module's microcontroller.
# JUCE 8 (AGPLv3 option) for the WebView editor + dsp56300 (GPLv3): the combination is distributed under AGPLv3.
# No firmware is part of this project.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# third_party/: JUCE 8.0.15 with plugin/patches applied, dsp56300 at 5694221 with sim/patches applied (see the README)
set(JUCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/JUCE8 CACHE PATH "JUCE 8 checkout")
set(DSP56300_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/dsp56300 CACHE PATH "dsp56300 checkout")
set(CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../core)

add_subdirectory(${JUCE_DIR} JUCE EXCLUDE_FROM_ALL)
add_subdirectory(${DSP56300_DIR} dsp56300 EXCLUDE_FROM_ALL)

# the dock (DSP emulator) and the controller
add_library(epcore STATIC ${CORE_DIR}/flash.cpp ${CORE_DIR}/dock.cpp ${CORE_DIR}/controller.cpp)
target_include_directories(epcore PUBLIC ${CORE_DIR} PRIVATE ${DSP56300_DIR}/source)
target_link_libraries(epcore PUBLIC dsp56kEmu)

juce_add_plugin(EchoDock
	COMPANY_NAME "Echo Dock Project"
	PLUGIN_MANUFACTURER_CODE Ecdk
	PLUGIN_CODE Ecd1
	PRODUCT_NAME "Echo Dock"
	BUNDLE_ID io.github.patrickiel.echodock
	FORMATS VST3 AU Standalone
	IS_SYNTH FALSE
	NEEDS_MIDI_INPUT FALSE
	NEEDS_MIDI_OUTPUT FALSE
	EDITOR_WANTS_KEYBOARD_FOCUS FALSE
	COPY_PLUGIN_AFTER_BUILD FALSE
	NEEDS_WEB_BROWSER TRUE
	NEEDS_WEBVIEW2 TRUE
	VST3_CATEGORIES Fx Delay)

target_sources(EchoDock PRIVATE
	Source/PluginProcessor.cpp Source/PluginProcessor.h
	Source/PluginEditor.cpp Source/PluginEditor.h
	Source/WebEditor.cpp Source/WebEditor.h
	Source/FlashLibrary.cpp Source/FlashLibrary.h
	Source/Resampler.h Source/InputSense.h)

juce_add_binary_data(EchoDockUi SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../ui/index.html)

target_compile_definitions(EchoDock PUBLIC
	JUCE_WEB_BROWSER=1
	JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
	JUCE_USE_CURL=0
	JUCE_VST3_CAN_REPLACE_VST2=0
	JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(EchoDock PRIVATE
	epcore
	EchoDockUi
	juce::juce_gui_extra
	juce::juce_audio_utils
	juce::juce_audio_processors
	PUBLIC
	juce::juce_recommended_config_flags
	juce::juce_recommended_lto_flags)

# offline test of the processor (not part of the plugin)
add_executable(echodocktest EXCLUDE_FROM_ALL test/main.cpp)
target_link_libraries(echodocktest PRIVATE EchoDock juce::juce_recommended_config_flags)
target_include_directories(echodocktest PRIVATE $<TARGET_PROPERTY:EchoDock,INCLUDE_DIRECTORIES>)
target_compile_definitions(echodocktest PRIVATE $<TARGET_PROPERTY:EchoDock,COMPILE_DEFINITIONS>)
