FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.16.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(sane_tests
    test_Capture.cpp
    test_CaptureButtons.cpp
    test_CaptureKeys.cpp
    test_CapturePlayer.cpp
    test_ColorMaps.cpp
    test_Fft.cpp
    test_InputTap.cpp
    test_NullReport.cpp
    test_NullResidual.cpp
    test_NullSummary.cpp
    test_PhaseAnalysis.cpp
    test_SpectrumAccuracy.cpp
    test_SpectrumAnalyzer.cpp
    test_SpectrumGeometry.cpp
    test_TapCheck.cpp
    test_TransientAnalyzer.cpp
    test_OutputGuard.cpp)
target_link_libraries(sane_tests PRIVATE sane_dsp sane_tools Catch2::Catch2WithMain)

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(sane_tests)
