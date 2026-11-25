cmake_minimum_required(VERSION 3.22)

project(SANE VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SANE_BUILD_PLUGIN "Build the SANE VST3 plugin (fetches JUCE)" ON)
option(SANE_BUILD_TESTS  "Build the DSP unit tests (fetches Catch2)" ON)

include(FetchContent)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ---------------------------------------------------------------------------
# sane_dsp: analysis/correction code in plain C++ (no JUCE). Unit-tested.
# ---------------------------------------------------------------------------
add_library(sane_dsp STATIC
    source/dsp/analysis/NullResidual.cpp
)
target_include_directories(sane_dsp PUBLIC source)

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
if(SANE_BUILD_PLUGIN)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.15
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)

    juce_add_plugin(SANE
        PRODUCT_NAME             "SANE"
        COMPANY_NAME             "SANE"
        # Placeholder IDs: pick final 4-char codes before any release and never change them after.
        PLUGIN_MANUFACTURER_CODE Sanx
        PLUGIN_CODE              Sane
        FORMATS                  VST3
        IS_SYNTH                 FALSE
        NEEDS_MIDI_INPUT         FALSE
        NEEDS_MIDI_OUTPUT        FALSE
        IS_MIDI_EFFECT           FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD  FALSE
        VST3_CATEGORIES          Fx Analyzer)

    target_sources(SANE PRIVATE
        source/PluginProcessor.cpp
        source/PluginEditor.cpp)

    target_compile_definitions(SANE PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(SANE
        PRIVATE
            sane_dsp
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(SANE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
