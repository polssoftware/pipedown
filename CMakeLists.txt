cmake_minimum_required(VERSION 3.22)
project(PIPEDOWN VERSION 1.0.0 LANGUAGES C CXX)

set(JUCE_DIR "" CACHE PATH "Path to a JUCE checkout")
if(JUCE_DIR)
    add_subdirectory("${JUCE_DIR}" juce)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.12 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(PIPEDOWN COMPANY_NAME "polS Software"
    BUNDLE_ID software.pols.pipedown PLUGIN_MANUFACTURER_CODE PolS PLUGIN_CODE PdPq
    FORMATS VST3 VST3_CATEGORIES Fx EQ PRODUCT_NAME "PIPEDOWN")
target_sources(PIPEDOWN PRIVATE Plugin.cpp Editor.h SpectralEngine.h)
target_compile_features(PIPEDOWN PRIVATE cxx_std_17)
target_compile_definitions(PIPEDOWN PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(PIPEDOWN PRIVATE juce::juce_audio_processors
    juce::juce_recommended_config_flags)

include(CTest)
if(BUILD_TESTING)
    add_executable(SpectralTests Tests.cpp)
    target_compile_features(SpectralTests PRIVATE cxx_std_17)
    target_compile_definitions(SpectralTests PRIVATE JUCE_PLUGINHOST_VST3=1)
    target_link_libraries(SpectralTests PRIVATE PIPEDOWN
        juce::juce_audio_processors juce::juce_audio_formats)
    add_test(NAME SpectralTests COMMAND SpectralTests
        "${CMAKE_CURRENT_BINARY_DIR}/PIPEDOWN_artefacts/$<CONFIG>/VST3/PIPEDOWN.vst3")
endif()
