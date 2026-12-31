cmake_minimum_required (VERSION 3.22)

project (EasyLooper VERSION 0.2.0 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)

if (EXISTS "${CMAKE_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory (JUCE)
else()
    include (FetchContent)
    FetchContent_Declare (
        juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.15
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable (juce)
endif()

juce_add_plugin (EasyLooper
    COMPANY_NAME "Kamil Karpinski"
    BUNDLE_ID "com.kamikarpinski.easylooper"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Kmlp
    PLUGIN_CODE Elp1
    FORMATS AU VST3
    PRODUCT_NAME "Easy Looper"
)

add_custom_target (LooperBuildInfo
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
        "-DVERSION=${PROJECT_VERSION}"
        "-DOUTPUT=${CMAKE_BINARY_DIR}/generated/BuildInfo.h"
        -P "${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake"
    BYPRODUCTS "${CMAKE_BINARY_DIR}/generated/BuildInfo.h"
    VERBATIM
)

set (LOOPER_SHARED
    Source/Shared/BuildInfo.cpp
    Source/Engine/MultiLooper.cpp
    Source/Shared/LooperCore.cpp
    Source/Shared/LooperPanel.cpp
)

target_sources (EasyLooper PRIVATE Source/Plugin/Processor.cpp ${LOOPER_SHARED})
target_include_directories (EasyLooper PRIVATE Source/Engine Source/Shared "${CMAKE_BINARY_DIR}/generated")
add_dependencies (EasyLooper LooperBuildInfo)

target_compile_definitions (EasyLooper
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries (EasyLooper
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

enable_testing()

# Samodzielna aplikacja: 4 kanały, metronom, MIDI bezpośrednio z CoreMIDI.
juce_add_gui_app (EasyLooperApp
    COMPANY_NAME "Kamil Karpinski"
    BUNDLE_ID "com.kamikarpinski.easylooper.app"
    PRODUCT_NAME "Easy Looper"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Easy Looper nagrywa instrument z wybranego wejścia audio."
)

target_sources (EasyLooperApp
    PRIVATE
        Source/App/Main.cpp
        Source/App/MainComponent.cpp
        ${LOOPER_SHARED}
)
target_include_directories (EasyLooperApp PRIVATE Source/Engine Source/Shared "${CMAKE_BINARY_DIR}/generated")
add_dependencies (EasyLooperApp LooperBuildInfo)

target_compile_definitions (EasyLooperApp
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:EasyLooperApp,JUCE_VERSION>"
)

target_link_libraries (EasyLooperApp
    PRIVATE
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

add_executable (MultiLooperTests Tests/MultiLooperTests.cpp Source/Engine/MultiLooper.cpp)
target_include_directories (MultiLooperTests PRIVATE Source/Engine)
add_test (NAME MultiLooperTests COMMAND MultiLooperTests)
