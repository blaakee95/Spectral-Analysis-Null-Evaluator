cmake_minimum_required(VERSION 3.22)

project(SANE VERSION 0.1.1 LANGUAGES C CXX)

set(SANE_IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/iPlug2")

# The plugin is built by default on Windows (the dev VM: VST3) and macOS (VST3 and AU, built by
# GitHub Actions). Elsewhere (WSL/Linux) the default is the DSP tests only; pass
# -DSANE_BUILD_PLUGIN=ON to build a Linux VST3 once iPlug2's Linux dev packages are installed.
if((WIN32 OR APPLE) AND EXISTS "${SANE_IPLUG2_DIR}/iPlug2.cmake")
    set(_sane_plugin_default ON)
else()
    set(_sane_plugin_default OFF)
endif()
option(SANE_BUILD_PLUGIN "Build the SANE VST3 plugin (needs the iPlug2 submodule and VST3 SDK)" ${_sane_plugin_default})
option(SANE_BUILD_TESTS  "Build the DSP unit tests (fetches Catch2)" ON)
option(SANE_BUILD_TOOLS  "Build the offline analysis tools (sane_analyze)" ON)
option(SANE_TEST_HOOKS   "Build the plugin's test hooks (SANE_TAP_DUMP). Turn off for release builds" ON)

include(FetchContent)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# iPlug2 sets the C++ standard and (on MSVC) the static runtime globally, so it is
# included before any target is defined; that keeps sane_dsp and the tests consistent
# with the plugin.
if(SANE_BUILD_PLUGIN)
    if(NOT EXISTS "${SANE_IPLUG2_DIR}/iPlug2.cmake")
        message(FATAL_ERROR "iPlug2 submodule missing. Run: git submodule update --init")
    endif()
    set(IPLUG2_DIR "${SANE_IPLUG2_DIR}" CACHE PATH "iPlug2 root directory")
    set(IPLUG2_CXX_STANDARD 20 CACHE STRING "C++ standard for iPlug2")
    include(${IPLUG2_DIR}/iPlug2.cmake)
    find_package(iPlug2 REQUIRED)
else()
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# sane_dsp: analysis and safety code in plain C++ (no framework). Unit-tested.
# ---------------------------------------------------------------------------
add_library(sane_dsp STATIC
    source/dsp/analysis/Capture.cpp
    source/dsp/analysis/CapturePlayer.cpp
    source/dsp/analysis/Fft.cpp
    source/dsp/analysis/NullResidual.cpp
    source/dsp/analysis/NullSummary.cpp
    source/dsp/analysis/SpectrumAnalyzer.cpp
    source/dsp/analysis/TransientAnalyzer.cpp
)
target_include_directories(sane_dsp PUBLIC source)

# ---------------------------------------------------------------------------
# Offline tools: WAV I/O and null analysis for rendered files (see .dev/docs/dev-environment.md)
# ---------------------------------------------------------------------------
if(SANE_BUILD_TOOLS OR SANE_BUILD_TESTS)
    add_library(sane_tools STATIC
        tools/FrameDump.cpp
        tools/NullReport.cpp
        tools/TapCheck.cpp
        tools/WavFile.cpp
    )
    target_include_directories(sane_tools PUBLIC tools)
    target_link_libraries(sane_tools PUBLIC sane_dsp)
endif()
if(SANE_BUILD_TOOLS)
    add_executable(sane_analyze tools/sane_analyze.cpp)
    target_link_libraries(sane_analyze PRIVATE sane_tools)
endif()

# ---------------------------------------------------------------------------
# Plugin (iPlug2)
# ---------------------------------------------------------------------------
if(SANE_BUILD_PLUGIN)
    set(_sane_formats VST3)
    if(APPLE)
        list(APPEND _sane_formats AU) # Logic and other Audio Unit hosts
    endif()
    iplug_add_plugin(SANE
        SOURCES
            source/SANE.cpp
            source/SANE.h
            source/dsp/analysis/InputTap.h
            source/testhooks/TapDump.h
            source/ui/CaptureBarControl.h
            source/ui/CaptureButtons.h
            source/ui/CaptureKeys.h
            source/ui/CaptureView.h
            source/ui/DrawHelpers.h
            source/ui/ColorMaps.h
            source/ui/GLSupport.h
            source/ui/Messages.h
            source/ui/PhaseControl.h
            source/ui/SpectrumControls.h
            source/ui/SpectrumGeometry.h
            source/ui/SummaryControl.h
            source/ui/TransientControls.h
            resources/resource.h
        RESOURCES
            resources/fonts/Roboto-Regular.ttf
        FORMATS ${_sane_formats}
        LINK sane_dsp)
    foreach(_fmt ${_sane_formats})
        string(TOLOWER ${_fmt} _target_suffix)
        if(SANE_TEST_HOOKS)
            target_compile_definitions(SANE-${_target_suffix} PRIVATE SANE_TEST_HOOKS)
        endif()
        if(APPLE)
            # Info.plists come from templates, so their versions follow project(): the AU's version
            # integer is 0xMMmmpp, the same encoding as PLUG_VERSION_HEX in config.h.
            math(EXPR SANE_VERSION_INT "(${PROJECT_VERSION_MAJOR} << 16) | (${PROJECT_VERSION_MINOR} << 8) | ${PROJECT_VERSION_PATCH}")
            math(EXPR SANE_VERSION_HEX "${SANE_VERSION_INT}" OUTPUT_FORMAT HEXADECIMAL)
            set(_plist "${CMAKE_BINARY_DIR}/plist/SANE-${_fmt}-Info.plist")
            configure_file(resources/SANE-${_fmt}-Info.plist.in "${_plist}" @ONLY)
            set_target_properties(SANE-${_target_suffix} PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${_plist}")
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(SANE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
