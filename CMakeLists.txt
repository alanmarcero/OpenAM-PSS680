# OpenAM-PSS680 -- Hardware-Level PSS-680 Emulator (VST3 / AU / LV2 / CLAP / Standalone)
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS Universal architectures")
    endif()
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PSS680_VERSION LIMIT_COUNT 1)
string(STRIP "${PSS680_VERSION}" PSS680_VERSION)

project(OpenAMPSS680 VERSION ${PSS680_VERSION} LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options($<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/Zc:lambda>)

include(CTest)
enable_testing()
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/OpenAMSuite.cmake)

option(PSS680_TRADEMARK_FREE "Use OpenAM silkscreen branding" ON)

# Pure C++17 hardware emulator, SysEx codec, and standalone FM engine (zero JUCE dependency)
add_library(pss680_core STATIC
    emu/Cpu65c02.cpp
    emu/Ym3420Opu.cpp
    emu/Ym3419Ryp7.cpp
    emu/Pss680Board.cpp
    emu/Pss680Names.cpp
    emu/Pss680Sysex.cpp
    emu/Pss680StandaloneFm.cpp
    dsp/StereoChorus.cpp)
set_target_properties(pss680_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_include_directories(pss680_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(pss680_core PRIVATE /O2 /W3)
else()
    # Avoid APFS case-insensitive shadowing of libc++ <version> by root VERSION file
    target_compile_options(pss680_core PUBLIC -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(pss680_core PRIVATE -O3 -Wall -Wextra)
endif()
if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(pss680_core PRIVATE /O2 /clang:-O3)
endif()

option(PSS680_BUILD_TESTS "Build 65C02, YM3420/YM3419, SysEx, Params, and FM tests" ON)
if(PSS680_BUILD_TESTS)
    add_executable(test_65c02 tests/test_65c02.cpp)
    target_link_libraries(test_65c02 PRIVATE pss680_core)
    add_test(NAME pss680_cpu_65c02 COMMAND test_65c02)

    add_executable(test_chips tests/test_chips.cpp)
    target_link_libraries(test_chips PRIVATE pss680_core)
    add_test(NAME pss680_chips COMMAND test_chips)

    add_executable(test_pss680_sysex tests/test_pss680_sysex.cpp)
    target_link_libraries(test_pss680_sysex PRIVATE pss680_core)
    add_test(NAME pss680_sysex COMMAND test_pss680_sysex WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(test_pss680_params tests/test_pss680_params.cpp)
    target_link_libraries(test_pss680_params PRIVATE pss680_core)
    add_test(NAME pss680_params COMMAND test_pss680_params)

    add_executable(test_pss680_fm tests/test_pss680_fm.cpp)
    target_link_libraries(test_pss680_fm PRIVATE pss680_core)
    add_test(NAME pss680_fm COMMAND test_pss680_fm WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(test_pss680_hw tests/test_pss680_hw.cpp)
    target_link_libraries(test_pss680_hw PRIVATE pss680_core)

    add_executable(test_deep_verify tests/test_deep_verify.cpp)
    target_link_libraries(test_deep_verify PRIVATE pss680_core)

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/yamaha_pss680_XE416D00_prog.bin" OR EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/xe416d00.bin")
        add_test(NAME pss680_hw_rom_tests COMMAND test_pss680_hw WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    endif()
endif()

option(PSS680_BUILD_PLUGIN "Build JUCE VST3 / AU / LV2 / CLAP / Standalone plugin" ON)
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

    juce_add_binary_data(Pss680FontData
        HEADER_NAME "Pss680FontData.h"
        NAMESPACE Pss680FontData
        SOURCES
            fonts/ArchivoCondensed-Bold.ttf
            fonts/ArchivoSemiCondensed-Bold.ttf
            fonts/Archivo-BoldItalic.ttf
            fonts/JetBrainsMono-Medium.ttf
            fonts/Michroma-Regular.ttf)
    set_target_properties(Pss680FontData PROPERTIES POSITION_INDEPENDENT_CODE ON)

    juce_add_binary_data(Pss680PresetData
        HEADER_NAME "Pss680PresetData.h"
        NAMESPACE Pss680PresetData
        SOURCES
            presets/Alan_M_PSS680_Bank_A.syx
            presets/Alan_M_PSS680_Bank_A_names.txt
            presets/pss680_factory_100.syx
            presets/pss680_factory_100_names.txt
            presets/keri_ferenc_100.syx
            presets/keri_ferenc_100_names.txt
            presets/alfonse_music_34.syx
            presets/alfonse_music_34_names.txt
            presets/gouldin84_25.syx
            presets/gouldin84_25_names.txt)
    set_target_properties(Pss680PresetData PROPERTIES POSITION_INDEPENDENT_CODE ON)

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
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    set(PSS680_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/Pss680Look.cpp
        src/ui/Pss680EditorDeck.cpp
        src/ui/Pss680Panel.cpp)

    target_sources(OpenAMPSS680 PRIVATE ${PSS680_PLUGIN_SOURCES})
    target_include_directories(OpenAMPSS680 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(MSVC)
        target_include_directories(OpenAMPSS680 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    else()
        target_compile_options(OpenAMPSS680 PRIVATE -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    target_compile_definitions(OpenAMPSS680 PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_REPORT_APP_USAGE=0
        $<$<BOOL:${PSS680_TRADEMARK_FREE}>:PSS680_TRADEMARK_FREE=1>)
    target_link_libraries(OpenAMPSS680
        PRIVATE
            pss680_core
            Pss680FontData
            Pss680PresetData
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
        PUBLIC
            juce::juce_recommended_config_flags)

    if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(OpenAMPSS680 PUBLIC /O2 /clang:-O3)
    endif()

    openam_configure_audio_drivers(OpenAMPSS680)
    openam_attach_low_latency_standalone(OpenAMPSS680 "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenAMPSS680 "com.alanmarcero.openampss680" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenAMPSS680)

    option(PSS680_SNAPSHOT "Build headless UI screenshot and verification tool" ON)
    if(PSS680_SNAPSHOT)
        juce_add_console_app(OpenAmPss680Shot PRODUCT_NAME "OpenAmPss680Shot")
        target_sources(OpenAmPss680Shot PRIVATE tools/snapshot.cpp ${PSS680_PLUGIN_SOURCES})
        target_include_directories(OpenAmPss680Shot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        if(MSVC)
            target_include_directories(OpenAmPss680Shot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        else()
            target_compile_options(OpenAmPss680Shot PRIVATE -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        target_compile_definitions(OpenAmPss680Shot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JucePlugin_VersionString="${PSS680_VERSION}"
            JUCE_MODAL_LOOPS_PERMITTED=1
            $<$<BOOL:${PSS680_TRADEMARK_FREE}>:PSS680_TRADEMARK_FREE=1>)
        target_link_libraries(OpenAmPss680Shot PRIVATE
            pss680_core
            Pss680FontData
            Pss680PresetData
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags)
        if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(OpenAmPss680Shot PRIVATE /O2 /clang:-O3)
        endif()
        add_test(NAME pss680_ui_suite_checks COMMAND OpenAmPss680Shot --demo --norom --test-ui)
    endif()
endif()
