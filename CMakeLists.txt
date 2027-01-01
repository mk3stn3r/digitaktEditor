cmake_minimum_required(VERSION 3.22)

# macOS: what std::filesystem and friends need, and what JUCE supports. For one
# program that runs on both kinds of Mac: -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Oldest macOS it runs on")

project(DigitaktPatternEditor VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(APPLE)
    enable_language(OBJC)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
endif()

if(WIN32)
    # The programs then run without the Visual C++ runtime being installed.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_definitions(NOMINMAX _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
    # The sources are UTF-8, and JUCE's files have more sections than the old
    # object format holds.
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/utf-8> $<$<COMPILE_LANGUAGE:C,CXX>:/bigobj>
                        $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
endif()

# Link-time optimisation is off by default. It needs well over 2 GB to link
# this app, and on a small machine GCC dies with an internal compiler error in
# lto-wrapper rather than a clean out-of-memory message - which is a miserable
# thing to debug. Turn it on with -DDTK_ENABLE_LTO=ON if you have the headroom.
option(DTK_ENABLE_LTO "Build with link-time optimisation (needs plenty of RAM)" OFF)

# Which versions to build. ./build.sh sets these; see "Build" in the README.
option(DTK_BUILD_X11   "The editor window (on Linux it needs the X11 development packages)" ON)
option(DTK_BUILD_TUI   "digitakt-tui, for the terminal (needs ncurses, no X)" OFF)
option(DTK_BUILD_WEB   "digitakt-web, used from a browser (no X)" OFF)
option(DTK_BUILD_VSTI  "The editor as a VST3 instrument" OFF)
option(DTK_BUILD_DIGIEMU_VST "The emulated Digitakt as a VST3 instrument" OFF)
option(DTK_BUILD_DIGIEMU_APP "The emulated Digitakt as a program of its own" OFF)
option(DTK_BUILD_TESTS "The test suites and diagnostic tools (needs X11 packages)" ${DTK_BUILD_X11})
option(DTK_LINK        "Ableton Link in the standalone versions" ON)

include(FetchContent)
find_package(Threads REQUIRED)
if(UNIX AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(ALSA REQUIRED alsa)
endif()

# Only the versions with a window need JUCE's own CMake setup, which builds
# helper programs that already want X11 and freetype. The others just compile
# the few JUCE modules they use, so they build on a machine without either.
if(DTK_BUILD_X11 OR DTK_BUILD_VSTI OR DTK_BUILD_TESTS OR DTK_BUILD_DIGIEMU_VST OR DTK_BUILD_DIGIEMU_APP)
    set(DTK_NEEDS_GUI ON)
else()
    set(DTK_NEEDS_GUI OFF)
endif()

# Point at an existing JUCE checkout with -DJUCE_PATH=/path/to/JUCE,
# otherwise it is fetched automatically (~200 MB, one time). Linux stays on the
# version everything was tried with; today's Xcode and Visual Studio need a
# newer one. build.sh and build.bat name the same versions.
if(UNIX AND NOT APPLE)
    set(DTK_JUCE_VERSION 8.0.4)
else()
    set(DTK_JUCE_VERSION 8.0.14)
endif()
if(DEFINED JUCE_PATH)
    get_filename_component(DTK_JUCE_DIR "${JUCE_PATH}" ABSOLUTE)
else()
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${DTK_JUCE_VERSION}
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  not-added-automatically)
    FetchContent_MakeAvailable(JUCE)
    set(DTK_JUCE_DIR "${juce_SOURCE_DIR}")
endif()
if(DTK_NEEDS_GUI)
    add_subdirectory("${DTK_JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
endif()

#== the emulated Digitakt: processor, board, +Drive ============================
# Without JUCE. It is always compiled for speed: unoptimised, it would not keep
# up with the sound.
add_library(digiemu_core STATIC
    Source/Digiemu/Card.cpp
    Source/Digiemu/Cpu.cpp
    Source/Digiemu/Digitakt.cpp
    Source/Digiemu/Drive.cpp
    Source/Digiemu/Machine.cpp)
set_target_properties(digiemu_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(digiemu_core PRIVATE $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
    target_compile_options(digiemu_core PRIVATE -O3)
endif()
set(DIGIEMU_JUCE_SOURCES Source/Digiemu/EmulatedDigitakt.cpp)
set(DIGIEMU_PANEL_SOURCES ${DIGIEMU_JUCE_SOURCES} Source/Digiemu/PanelComponent.cpp)

# Ableton Link is header-only; asio comes with it as a submodule.
add_library(dtk_link INTERFACE)
if(DTK_LINK)
    if(DEFINED LINK_PATH)
        get_filename_component(DTK_LINK_DIR "${LINK_PATH}" ABSOLUTE)
    else()
        FetchContent_Declare(AbletonLink
            GIT_REPOSITORY https://github.com/Ableton/link.git
            GIT_TAG        Link-3.1.2
            GIT_SHALLOW    TRUE
            GIT_SUBMODULES modules/asio-standalone
            SOURCE_SUBDIR  not-added-automatically)
        FetchContent_MakeAvailable(AbletonLink)
        set(DTK_LINK_DIR "${abletonlink_SOURCE_DIR}")
    endif()
    include("${DTK_LINK_DIR}/AbletonLinkConfig.cmake")
    target_link_libraries(dtk_link INTERFACE Ableton::Link)
    target_compile_definitions(dtk_link INTERFACE DTK_ABLETON_LINK=1)
else()
    target_compile_definitions(dtk_link INTERFACE DTK_ABLETON_LINK=0)
endif()

# Pattern format, engine and device code: in every version.
set(DTK_SHARED_SOURCES
    Source/ApiClient.cpp
    Source/BlankData.cpp
    Source/DigitaktCore.cpp
    Source/DigitaktMidi.cpp
    Source/DumpRequester.cpp
    Source/ElektronApi.cpp
    Source/EmulatorLink.cpp
    Source/EmulatorSend.cpp
    ${DIGIEMU_JUCE_SOURCES}
    Source/Groove.cpp
    Source/TrackLengths.cpp
    Source/GrooveMidi.cpp
    Source/LinkSync.cpp
    Source/LiveRecorder.cpp
    Source/Log.cpp
    Source/PatternJson.cpp
    Source/PatternRenderer.cpp
    Source/PhraseLanes.cpp
    Source/RawMidiOut.cpp
    Source/Recorder.cpp
    Source/SampleImport.cpp
    Source/SamplePool.cpp
    Source/SampleProcessing.cpp
    Source/SequencerEngine.cpp
    Source/SoundSettings.cpp)

# The editor itself: the same in its own window and in a DAW.
set(DTK_EDITOR_SOURCES ${DTK_SHARED_SOURCES}
    Source/Digiemu/PanelComponent.cpp
    Source/AppMenu.cpp
    Source/ArrangePanel.cpp
    Source/Firmware.cpp
    Source/FirmwarePanel.cpp
    Source/GroovePanel.cpp
    Source/InstrumentsPanel.cpp
    Source/MainComponent.cpp
    Source/PatternBankBar.cpp
    Source/PatternChain.cpp
    Source/PatternGrid.cpp
    Source/PluginRack.cpp
    Source/PluginState.cpp
    Source/PoolPanel.cpp
    Source/RecordController.cpp
    Source/RecordPanel.cpp
    Source/RemotePanel.cpp
    Source/SamplesPanel.cpp
    Source/SettingsPanel.cpp
    Source/EmulatorSettings.cpp)

set(DTK_EDITOR_DEFINITIONS
    DTK_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_LV2=1)

set(DTK_EDITOR_LIBRARIES
    juce::juce_gui_basics
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_gui_extra)

#== the icon ===================================================================
# The programs carry it themselves on macOS and Windows (ICON_BIG). X11 and the
# browser get it from this.
set(DTK_ICON "${CMAKE_BINARY_DIR}/generated/icon/AppIconData.h")
add_custom_command(OUTPUT "${DTK_ICON}"
    COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_SOURCE_DIR}/Assets/icon-256.png
            -DOUT=${DTK_ICON} -DNAME=appIcon -P ${CMAKE_SOURCE_DIR}/Tools/embed-binary.cmake
    DEPENDS Assets/icon-256.png Tools/embed-binary.cmake
    VERBATIM)
add_custom_target(dtk_icon_file DEPENDS "${DTK_ICON}")
add_library(dtk_icon INTERFACE)
add_dependencies(dtk_icon dtk_icon_file)
target_include_directories(dtk_icon INTERFACE "${CMAKE_BINARY_DIR}/generated/icon")

#== the window ================================================================
if(DTK_BUILD_X11)
    juce_add_gui_app(DigitaktPatternEditor
        PRODUCT_NAME  "Digitakt Pattern Editor"
        COMPANY_NAME  "digitakt-py"
        VERSION       ${PROJECT_VERSION}
        BUNDLE_ID     local.digitakt-py.editor
        ICON_BIG      "${CMAKE_SOURCE_DIR}/Assets/icon.png"
        ICON_SMALL    "${CMAKE_SOURCE_DIR}/Assets/icon-48.png"
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "For recording takes and samples from an audio input."
        PLUGINHOST_AU TRUE
        NEEDS_CURL    FALSE
        NEEDS_WEB_BROWSER FALSE)
    target_sources(DigitaktPatternEditor PRIVATE Source/Main.cpp ${DTK_EDITOR_SOURCES})
    target_compile_definitions(DigitaktPatternEditor PRIVATE ${DTK_EDITOR_DEFINITIONS}
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:DigitaktPatternEditor,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:DigitaktPatternEditor,JUCE_VERSION>")

    # Export symbols and keep frame pointers so the crash handler's backtrace
    # names functions instead of printing bare addresses. Costs nothing
    # measurable and is the difference between a usable crash report and a
    # useless one.
    if(UNIX AND NOT APPLE)
        target_link_options(DigitaktPatternEditor PRIVATE -rdynamic)
        target_compile_options(DigitaktPatternEditor PRIVATE -fno-omit-frame-pointer)
    endif()

    target_link_libraries(DigitaktPatternEditor
        PRIVATE ${DTK_EDITOR_LIBRARIES} dtk_icon digiemu_core dtk_link ${ALSA_LINK_LIBRARIES}
        PUBLIC  juce::juce_recommended_config_flags
                juce::juce_recommended_warning_flags)
    if(DTK_ENABLE_LTO)
        target_link_libraries(DigitaktPatternEditor PUBLIC juce::juce_recommended_lto_flags)
    endif()
endif()

#== the VST3 instrument ========================================================
if(DTK_BUILD_VSTI)
    juce_add_plugin(DigitaktPlugin
        PRODUCT_NAME  "Digitakt Pattern Editor"
        COMPANY_NAME  "digitakt-py"
        VERSION       ${PROJECT_VERSION}
        BUNDLE_ID     local.digitakt-py.plugin
        ICON_BIG      "${CMAKE_SOURCE_DIR}/Assets/icon.png"
        ICON_SMALL    "${CMAKE_SOURCE_DIR}/Assets/icon-48.png"
        PLUGINHOST_AU TRUE
        FORMATS       VST3
        PLUGIN_MANUFACTURER_CODE Dtpy
        PLUGIN_CODE   Dted
        IS_SYNTH      TRUE
        NEEDS_MIDI_INPUT  TRUE
        NEEDS_MIDI_OUTPUT TRUE
        VST3_CATEGORIES Instrument Sampler
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        # JUCE's step that writes moduleinfo.json loads the finished plugin,
        # which needs a display on some machines. Hosts do not need the file.
        VST3_AUTO_MANIFEST FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        NEEDS_CURL    FALSE
        NEEDS_WEB_BROWSER FALSE)
    target_sources(DigitaktPlugin PRIVATE Source/Plugin.cpp ${DTK_EDITOR_SOURCES})
    # No Link here: following the DAW already includes it.
    target_compile_definitions(DigitaktPlugin PUBLIC ${DTK_EDITOR_DEFINITIONS}
        DTK_ABLETON_LINK=0
        JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(DigitaktPlugin
        PRIVATE ${DTK_EDITOR_LIBRARIES} dtk_icon digiemu_core ${ALSA_LINK_LIBRARIES}
        PUBLIC  juce::juce_recommended_config_flags)
endif()

#== digiemu: only the emulated Digitakt ========================================
set(formats)
if(DTK_BUILD_DIGIEMU_VST)
    list(APPEND formats VST3)
endif()
if(DTK_BUILD_DIGIEMU_APP)
    list(APPEND formats Standalone)
endif()
if(formats)
    juce_add_plugin(Digiemu
        PRODUCT_NAME  "digiemu"
        COMPANY_NAME  "digitakt-py"
        VERSION       ${PROJECT_VERSION}
        BUNDLE_ID     local.digitakt-py.digiemu
        ICON_BIG      "${CMAKE_SOURCE_DIR}/Assets/icon.png"
        ICON_SMALL    "${CMAKE_SOURCE_DIR}/Assets/icon-48.png"
        FORMATS       ${formats}
        PLUGIN_MANUFACTURER_CODE Dtpy
        PLUGIN_CODE   Demu
        IS_SYNTH      TRUE
        NEEDS_MIDI_INPUT  TRUE
        NEEDS_MIDI_OUTPUT TRUE
        VST3_CATEGORIES Instrument Sampler
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "For the Digitakt's audio inputs."
        VST3_AUTO_MANIFEST FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        NEEDS_CURL    FALSE
        NEEDS_WEB_BROWSER FALSE)
    target_sources(Digiemu PRIVATE Source/Digiemu/Plugin.cpp ${DIGIEMU_PANEL_SOURCES})
    target_compile_definitions(Digiemu PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(Digiemu
        PRIVATE juce::juce_audio_utils dtk_icon digiemu_core ${ALSA_LINK_LIBRARIES}
        PUBLIC  juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()

#== without X ==================================================================
if(DTK_BUILD_TUI OR DTK_BUILD_WEB)
    set(M "${DTK_JUCE_DIR}/modules")
    if(APPLE)
        set(X mm)               # the same modules as Objective-C++
    else()
        set(X cpp)
    endif()
    add_library(dtk_headless STATIC
        ${DTK_SHARED_SOURCES}
        Source/Headless/Console.cpp
        Source/Headless/Session.cpp
        "${M}/juce_core/juce_core.${X}"
        "${M}/juce_core/juce_core_CompilationTime.cpp"
        "${M}/juce_events/juce_events.${X}"
        "${M}/juce_audio_basics/juce_audio_basics.${X}"
        "${M}/juce_audio_devices/juce_audio_devices.${X}"
        "${M}/juce_audio_formats/juce_audio_formats.${X}")
    # The +Drive browser is a window tab for now, and its client with it.
    get_target_property(files dtk_headless SOURCES)
    list(REMOVE_ITEM files Source/ApiClient.cpp)
    set_target_properties(dtk_headless PROPERTIES SOURCES "${files}")

    target_include_directories(dtk_headless PUBLIC "${M}" Source ${ALSA_INCLUDE_DIRS})
    target_compile_definitions(dtk_headless PUBLIC
        $<IF:$<CONFIG:Debug>,DEBUG=1,NDEBUG=1>
        DTK_VERSION="${PROJECT_VERSION}"
        DTK_NO_PLUGIN_HOSTING=1
        JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
        JUCE_STANDALONE_APPLICATION=1
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_MODULE_AVAILABLE_juce_core=1
        JUCE_MODULE_AVAILABLE_juce_events=1
        JUCE_MODULE_AVAILABLE_juce_audio_basics=1
        JUCE_MODULE_AVAILABLE_juce_audio_devices=1
        JUCE_MODULE_AVAILABLE_juce_audio_formats=1)
    target_link_libraries(dtk_headless PUBLIC
        digiemu_core dtk_link ${ALSA_LINK_LIBRARIES} Threads::Threads ${CMAKE_DL_LIBS})
    if(UNIX AND NOT APPLE)
        target_link_libraries(dtk_headless PUBLIC rt)
        # The oldest Raspberry Pis have 64-bit atomics only as library calls.
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            target_link_libraries(dtk_headless PUBLIC atomic)
        endif()
    elseif(APPLE)
        foreach(f Cocoa Foundation IOKit Security Accelerate CoreAudio CoreMIDI
                  AudioToolbox QuartzCore)
            target_link_libraries(dtk_headless PUBLIC "-framework ${f}")
        endforeach()
    endif()
    # Visual C++ takes its libraries from the JUCE sources themselves.
endif()

if(DTK_BUILD_TUI)
    if(WIN32)
        # Windows has no curses. PDCurses draws on its console and is compiled in.
        if(DEFINED PDCURSES_PATH)
            get_filename_component(PDC "${PDCURSES_PATH}" ABSOLUTE)
        else()
            FetchContent_Declare(PDCurses
                GIT_REPOSITORY https://github.com/wmcbrine/PDCurses.git
                GIT_TAG        3.9
                GIT_SHALLOW    TRUE
                SOURCE_SUBDIR  not-added-automatically)
            FetchContent_MakeAvailable(PDCurses)
            set(PDC "${pdcurses_SOURCE_DIR}")
        endif()
        file(GLOB files "${PDC}/pdcurses/*.c" "${PDC}/wincon/*.c")
        add_library(dtk_curses STATIC ${files})
        target_include_directories(dtk_curses PRIVATE "${PDC}/wincon" PUBLIC "${PDC}")
        target_compile_definitions(dtk_curses PUBLIC PDC_WIDE PDC_FORCE_UTF8 INTERFACE PDC_NCMOUSE)
        target_link_libraries(dtk_curses PUBLIC user32 advapi32)
        set(CURSES_LIBRARIES dtk_curses)
    elseif(APPLE)
        # The system's own ncurses knows wide characters; Screen.cpp asks for them.
        find_package(Curses REQUIRED)
    else()
        set(CURSES_NEED_WIDE TRUE)
        set(CURSES_NEED_NCURSES TRUE)
        find_package(Curses REQUIRED)
    endif()
    add_executable(digitakt-tui Source/Terminal/Main.cpp Source/Terminal/Screen.cpp
                                Source/Terminal/Tui.cpp
        Source/Terminal/TuiEmulator.cpp)
    target_include_directories(digitakt-tui PRIVATE ${CURSES_INCLUDE_DIRS})
    target_link_libraries(digitakt-tui PRIVATE dtk_headless ${CURSES_LIBRARIES})
endif()

if(DTK_BUILD_WEB)
    # The page is compiled in, so the program is a single file.
    set(DTK_PAGE "${CMAKE_BINARY_DIR}/generated/WebPage.h")
    add_custom_command(OUTPUT "${DTK_PAGE}"
        COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_SOURCE_DIR}/Source/Web/page.html
                -DOUT=${DTK_PAGE} -P ${CMAKE_SOURCE_DIR}/Tools/embed.cmake
        DEPENDS Source/Web/page.html Tools/embed.cmake
        VERBATIM)
    add_executable(digitakt-web Source/Web/Main.cpp Source/Web/HttpServer.cpp
                                Source/Web/Api.cpp "${DTK_PAGE}")
    target_include_directories(digitakt-web PRIVATE "${CMAKE_BINARY_DIR}/generated")
    target_link_libraries(digitakt-web PRIVATE dtk_headless dtk_icon)
endif()

enable_testing()
if(DTK_BUILD_TUI OR DTK_BUILD_WEB)
    # Following a DAW and Link, and the web server's access rules. Needs no X
    # either, so it is there whenever the headless versions are.
    add_executable(TestSync Tests/TestSync.cpp Source/Web/HttpServer.cpp)
    target_link_libraries(TestSync PRIVATE dtk_headless)
    add_test(NAME sync COMMAND TestSync)
    add_executable(TestLiveRecord Tests/TestLiveRecord.cpp)
    target_link_libraries(TestLiveRecord PRIVATE dtk_headless)
    add_test(NAME liverecord COMMAND TestLiveRecord)

    # The emulated Digitakt: its processor, its board and its place among the
    # MIDI ports. With DIGITAKT_OS=file.syx it also runs that operating system.
    add_executable(TestEmulator Tests/TestEmulator.cpp)
    target_link_libraries(TestEmulator PRIVATE dtk_headless)
    add_test(NAME emulator COMMAND TestEmulator)

    # How much of a machine the engine needs, e.g. to try a Raspberry Pi.
    add_executable(dtk-bench EXCLUDE_FROM_ALL Tools/dtk-bench.cpp)
    target_link_libraries(dtk-bench PRIVATE dtk_headless)
endif()

if(NOT DTK_BUILD_TESTS)
    return()
endif()

#== tests and tools ============================================================
# The core has no JUCE dependency, so it can be tested on its own. This is
# what proves byte-exact agreement with the Python implementation.
add_executable(TestCore Tests/TestCore.cpp Source/DigitaktCore.cpp Source/BlankData.cpp)
target_include_directories(TestCore PRIVATE Source)

# The API layer is JUCE-free too, so the upload protocol is tested against a
# mock device rather than only on hardware.
add_executable(TestApi Tests/TestApi.cpp Source/ElektronApi.cpp
                       Source/DigitaktCore.cpp Source/BlankData.cpp)
target_include_directories(TestApi PRIVATE Source)

# Audio import needs JUCE's format readers, so this one links JUCE.
juce_add_console_app(TestPatternJson PRODUCT_NAME "TestPatternJson")
target_sources(TestPatternJson PRIVATE
    Tests/TestPatternJson.cpp
    Source/PatternJson.cpp
    Source/Groove.cpp
    Source/TrackLengths.cpp
    Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestPatternJson PRIVATE Source)
target_compile_definitions(TestPatternJson PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(TestPatternJson PRIVATE
    juce::juce_core
    juce::juce_recommended_config_flags)

juce_add_console_app(TestSampleImport PRODUCT_NAME "TestSampleImport")
target_sources(TestSampleImport PRIVATE
    Tests/TestSampleImport.cpp
    Source/SampleImport.cpp
    Source/ElektronApi.cpp
    Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestSampleImport PRIVATE Source)
target_compile_definitions(TestSampleImport PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(TestSampleImport PRIVATE
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags)

# The sequencer is testable without a sound card: the audio callback can be
# driven directly with scratch buffers.
juce_add_console_app(TestEngine PRODUCT_NAME "TestEngine")
target_sources(TestEngine PRIVATE
    Tests/TestEngine.cpp
    Source/SequencerEngine.cpp
    Source/PluginRack.cpp
    Source/Log.cpp
    Source/Groove.cpp
    Source/TrackLengths.cpp
    Source/SampleProcessing.cpp
    Source/GroovePanel.cpp
    Source/SampleProcessing.cpp
    Source/PatternChain.cpp
    Source/PhraseLanes.cpp
    Source/PatternRenderer.cpp
    Source/GrooveMidi.cpp
    Source/Recorder.cpp
    Source/Firmware.cpp
    Source/RecordController.cpp
    Source/RecordPanel.cpp
    Source/ArrangePanel.cpp
    Source/SamplePool.cpp
    Source/SampleImport.cpp
    Source/ElektronApi.cpp
    Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestEngine PRIVATE Source)
target_compile_definitions(TestEngine PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1)
target_link_libraries(TestEngine PRIVATE
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_recommended_config_flags)

juce_add_console_app(TestRecordController PRODUCT_NAME "TestRecordController")
target_sources(TestRecordController PRIVATE
    Tests/TestRecordController.cpp
    Source/SettingsPanel.cpp
    Source/SoundSettings.cpp
    Source/RecordController.cpp
    Source/Recorder.cpp
    Source/Firmware.cpp
    Source/SequencerEngine.cpp
    Source/PluginRack.cpp
    Source/Log.cpp
    Source/Groove.cpp
    Source/TrackLengths.cpp
    Source/SampleProcessing.cpp
    Source/SamplePool.cpp
    Source/SampleImport.cpp
    Source/ElektronApi.cpp
    Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestRecordController PRIVATE Source)
target_compile_definitions(TestRecordController PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1)
target_link_libraries(TestRecordController PRIVATE
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags)

# A GUI-free sender, for isolating transfer problems on real hardware.
# Built through JUCE's own CMake API so it works the same whether JUCE came
# from -DJUCE_PATH or was fetched automatically.
# It is about ALSA's raw ports, so it only makes sense on Linux.
if(UNIX AND NOT APPLE)
juce_add_console_app(dtk-send PRODUCT_NAME "dtk-send")
target_sources(dtk-send PRIVATE
    Tools/dtk-send.cpp
    Source/RawMidiOut.cpp
    Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(dtk-send PRIVATE Source)
target_compile_definitions(dtk-send PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(dtk-send PRIVATE
    juce::juce_core
    juce::juce_recommended_config_flags)

# RawMidiOut talks to ALSA directly; juce_core does not pull it in.
    target_link_libraries(dtk-send PRIVATE ${ALSA_LIBRARIES})
    target_include_directories(dtk-send PRIVATE ${ALSA_INCLUDE_DIRS})
    target_link_directories(dtk-send PRIVATE ${ALSA_LIBRARY_DIRS})
endif()

juce_add_console_app(TestRack PRODUCT_NAME "TestRack")
target_sources(TestRack PRIVATE Tests/TestRack.cpp Source/PluginRack.cpp Source/Log.cpp)
target_include_directories(TestRack PRIVATE Source)
target_compile_definitions(TestRack PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1)
target_link_libraries(TestRack PRIVATE
    juce::juce_audio_processors
    juce::juce_recommended_config_flags)

juce_add_console_app(TestPluginWindow PRODUCT_NAME "TestPluginWindow")
target_sources(TestPluginWindow PRIVATE Tests/TestPluginWindow.cpp)
target_include_directories(TestPluginWindow PRIVATE Source)
target_compile_definitions(TestPluginWindow PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1)
target_link_libraries(TestPluginWindow PRIVATE
    juce::juce_audio_processors
    juce::juce_recommended_config_flags)

juce_add_console_app(TestPatternGrid PRODUCT_NAME "TestPatternGrid")
target_sources(TestPatternGrid PRIVATE Tests/TestPatternGrid.cpp
    Source/PatternGrid.cpp Source/SamplePool.cpp Source/SampleProcessing.cpp
    Source/SampleImport.cpp Source/ElektronApi.cpp
    Source/Groove.cpp Source/DigitaktCore.cpp Source/BlankData.cpp)
target_include_directories(TestPatternGrid PRIVATE Source)
target_compile_definitions(TestPatternGrid PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(TestPatternGrid PRIVATE
    juce::juce_audio_formats
    juce::juce_gui_basics
    juce::juce_recommended_config_flags)

# Loads one plugin and opens its editor, and nothing else. Used to decide
# whether a plugin crash has anything to do with this project's own code.
juce_add_gui_app(dtk-hostcheck PRODUCT_NAME "dtk-hostcheck" NEEDS_CURL FALSE
                 NEEDS_WEB_BROWSER FALSE)
target_sources(dtk-hostcheck PRIVATE Tools/dtk-hostcheck.cpp Source/Log.cpp)
target_include_directories(dtk-hostcheck PRIVATE Source)
target_compile_definitions(dtk-hostcheck PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1)
target_link_libraries(dtk-hostcheck PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_gui_basics
    juce::juce_recommended_config_flags)
if(UNIX AND NOT APPLE)
    target_link_options(dtk-hostcheck PRIVATE -rdynamic)
    target_compile_options(dtk-hostcheck PRIVATE -fno-omit-frame-pointer)
endif()

# Groove maths and the undo history are JUCE-free, so this one builds in a
# second and the timing can be pinned exactly.
add_executable(TestGroove Tests/TestGroove.cpp Source/Groove.cpp Source/TrackLengths.cpp
    Source/DigitaktCore.cpp Source/BlankData.cpp)
target_include_directories(TestGroove PRIVATE Source)

add_executable(TestLongPattern Tests/TestLongPattern.cpp
    Source/GrooveMidi.cpp Source/PatternRenderer.cpp Source/SampleProcessing.cpp
    Source/PhraseLanes.cpp Source/Groove.cpp Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestLongPattern PRIVATE Source)

add_executable(TestFirmware Tests/TestFirmware.cpp Source/Firmware.cpp)
target_include_directories(TestFirmware PRIVATE Source)

add_executable(TestRecorder Tests/TestRecorder.cpp Source/Recorder.cpp)
target_include_directories(TestRecorder PRIVATE Source)
target_link_libraries(TestRecorder PRIVATE Threads::Threads)

add_executable(TestGrooveMidi Tests/TestGrooveMidi.cpp
    Source/GrooveMidi.cpp Source/PatternRenderer.cpp Source/SampleProcessing.cpp
    Source/PhraseLanes.cpp Source/Groove.cpp Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestGrooveMidi PRIVATE Source)

add_executable(TestArrangement Tests/TestArrangement.cpp
    Source/SampleProcessing.cpp Source/PatternChain.cpp Source/PhraseLanes.cpp
    Source/PatternRenderer.cpp Source/Groove.cpp Source/DigitaktCore.cpp
    Source/BlankData.cpp)
target_include_directories(TestArrangement PRIVATE Source)

add_test(NAME core COMMAND TestCore)
add_test(NAME api COMMAND TestApi)
add_test(NAME sample_import COMMAND TestSampleImport)
add_test(NAME engine COMMAND TestEngine)
add_test(NAME rack COMMAND TestRack)
add_test(NAME pluginwindow COMMAND TestPluginWindow)
add_test(NAME patterngrid COMMAND TestPatternGrid)
add_test(NAME groove COMMAND TestGroove)
add_test(NAME arrangement COMMAND TestArrangement)
add_test(NAME groovemidi COMMAND TestGrooveMidi)
add_test(NAME recorder COMMAND TestRecorder)
add_test(NAME firmware COMMAND TestFirmware)
add_test(NAME longpattern COMMAND TestLongPattern)
add_test(NAME patternjson COMMAND TestPatternJson)
add_test(NAME recordcontroller COMMAND TestRecordController)

if(DTK_BUILD_VSTI)
    juce_add_console_app(TestPlugin PRODUCT_NAME "TestPlugin")
    target_sources(TestPlugin PRIVATE Tests/TestPlugin.cpp)
    target_compile_definitions(TestPlugin PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
        JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(TestPlugin PRIVATE
        juce::juce_audio_processors juce::juce_audio_utils
        juce::juce_recommended_config_flags)
    get_target_property(DTK_VST3 DigitaktPlugin_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
    add_test(NAME plugin COMMAND TestPlugin "${DTK_VST3}")
endif()

if(DTK_BUILD_DIGIEMU_VST)
    juce_add_console_app(TestDigiemu PRODUCT_NAME "TestDigiemu")
    target_sources(TestDigiemu PRIVATE Tests/TestDigiemu.cpp ${DIGIEMU_JUCE_SOURCES})
    target_include_directories(TestDigiemu PRIVATE Source)
    target_compile_definitions(TestDigiemu PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
        JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(TestDigiemu PRIVATE
        digiemu_core juce::juce_audio_processors juce::juce_audio_formats
        juce::juce_recommended_config_flags)
    get_target_property(DIGIEMU_VST3 Digiemu_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
    add_test(NAME digiemu COMMAND TestDigiemu "${DIGIEMU_VST3}")
endif()
