# OpenAM-PSS680 — Hardware-Level Yamaha PortaSound PSS-680 Emulator (VST3 / Standalone)
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    endif()
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PSS680_VERSION LIMIT_COUNT 1)
string(STRIP "${PSS680_VERSION}" PSS680_VERSION)

project(OpenAMPSS680 VERSION ${PSS680_VERSION} LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Pure C++17 hardware emulator + audio DSP core (zero JUCE dependency)
add_library(pss680_core STATIC
    emu/Cpu65c02.cpp
    emu/Ym3420Opu.cpp
    emu/Ym3419Ryp7.cpp
    emu/Pss680Board.cpp
    emu/Pss680Names.cpp
    dsp/StereoChorus.cpp)
target_include_directories(pss680_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    target_compile_options(pss680_core PRIVATE /O2 /W3)
else()
    target_compile_options(pss680_core PRIVATE -O3 -Wall -Wextra)
endif()

# Headless CPU, Sound Chip, and Full Hardware Verification Tests
option(PSS680_BUILD_TESTS "Build 65C02, YM3420/YM3419, and PSS-680 hardware tests" ON)
if(PSS680_BUILD_TESTS)
    add_executable(test_65c02 tests/test_65c02.cpp)
    target_link_libraries(test_65c02 PRIVATE pss680_core)

    add_executable(test_chips tests/test_chips.cpp)
    target_link_libraries(test_chips PRIVATE pss680_core)

    add_executable(test_pss680_hw tests/test_pss680_hw.cpp)
    target_link_libraries(test_pss680_hw PRIVATE pss680_core)

    add_executable(test_deep_verify tests/test_deep_verify.cpp)
    target_link_libraries(test_deep_verify PRIVATE pss680_core)
endif()

option(PSS680_BUILD_PLUGIN "Build JUCE VST3 / Standalone plugin" ON)
if(PSS680_BUILD_PLUGIN)
    set(PSS680_JUCE_DIR "" CACHE PATH "Path to local JUCE 8 checkout (empty: fetch from GitHub)")
    if(PSS680_JUCE_DIR)
        add_subdirectory(${PSS680_JUCE_DIR} juce)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    set(PSS680_FORMATS "" CACHE STRING "Plugin formats (default: VST3 Standalone; AU on macOS; LV2 on Linux)")
    if(PSS680_FORMATS)
        set(FORMATS ${PSS680_FORMATS})
    else()
        set(FORMATS VST3 Standalone)
        if(APPLE)
            list(APPEND FORMATS AU)
        elseif(UNIX)
            list(APPEND FORMATS LV2)
        endif()
    endif()

    juce_add_plugin(OpenAMPSS680
        PRODUCT_NAME "OpenAM-PSS680"
        COMPANY_NAME "Alan Marcero"
        BUNDLE_ID "com.alanmarcero.openampss680"
        PLUGIN_MANUFACTURER_CODE Amrc
        PLUGIN_CODE P680
        FORMATS ${FORMATS}
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        LV2URI "https://github.com/alanmarcero/OpenAM-PSS680"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    set(PSS680_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/Pss680Panel.cpp)

    target_sources(OpenAMPSS680 PRIVATE ${PSS680_PLUGIN_SOURCES})
    target_include_directories(OpenAMPSS680 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src)
    target_compile_definitions(OpenAMPSS680 PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_REPORT_APP_USAGE=0)
    target_link_libraries(OpenAMPSS680
        PRIVATE
            pss680_core
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags)

    option(PSS680_SNAPSHOT "Build headless UI screenshot and verification tool" ON)
    if(PSS680_SNAPSHOT)
        juce_add_console_app(OpenAmPss680Shot PRODUCT_NAME "OpenAmPss680Shot")
        target_sources(OpenAmPss680Shot PRIVATE tools/snapshot.cpp ${PSS680_PLUGIN_SOURCES})
        target_include_directories(OpenAmPss680Shot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src)
        target_compile_definitions(OpenAmPss680Shot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JUCE_MODAL_LOOPS_PER_PERFORM=1
            JUCE_MODAL_LOOPS_PERMITTED=1)
        target_link_libraries(OpenAmPss680Shot PRIVATE
            pss680_core
            juce::juce_audio_utils
            juce::juce_recommended_config_flags)
    endif()
endif()
