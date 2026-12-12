cmake_minimum_required(VERSION 3.22)

# macOS only (ignored on Windows): one universal binary for Intel and Apple
# Silicon Macs, running on macOS 10.13 (High Sierra) or newer. These must be
# set before project().
set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "Mac architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")

project(FeedbackFinder VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Link the MSVC runtime statically so the plugin doesn't need the
# Visual C++ Redistributable installed on the machine that runs it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ---------------------------------------------------------------------------
# JUCE: downloaded automatically the first time you configure.
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# ---------------------------------------------------------------------------
# Detector + notch planner: plain C++ with no JUCE, shared by plugin and CLI
# ---------------------------------------------------------------------------
add_library(FeedbackFinderDSP STATIC
    Source/DSP/FeedbackDetector.cpp
    Source/DSP/NotchPlanner.cpp
)
target_include_directories(FeedbackFinderDSP PUBLIC Source)
target_compile_features(FeedbackFinderDSP PUBLIC cxx_std_17)
if (MSVC)
    target_compile_options(FeedbackFinderDSP PRIVATE /W4)
endif()

# ---------------------------------------------------------------------------
# The plugin
# ---------------------------------------------------------------------------
juce_add_plugin(FeedbackFinder
    PRODUCT_NAME                "Feedback Finder"
    COMPANY_NAME                "FeedbackFinder"
    BUNDLE_ID                   "com.feedbackfinder.plugin"
    PLUGIN_MANUFACTURER_CODE    Fbfd
    PLUGIN_CODE                 Fbf1
    FORMATS                     VST3 Standalone
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES             Fx EQ
    # macOS Standalone app: asks for microphone access (plugins use the host's).
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT  "Feedback Finder needs the microphone input to detect and remove feedback."
    # Copying into C:\Program Files needs admin rights, so we copy by hand.
    COPY_PLUGIN_AFTER_BUILD     FALSE
)

target_sources(FeedbackFinder PRIVATE
    Source/Plugin/PluginProcessor.cpp
    Source/Plugin/PluginEditor.cpp
    Source/Plugin/SpectrumDisplay.cpp
    Source/Plugin/AnalysisEngine.cpp
    Source/Plugin/DetectionPanel.cpp
)

target_include_directories(FeedbackFinder PRIVATE Source)

target_compile_definitions(FeedbackFinder PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(FeedbackFinder
    PRIVATE
        FeedbackFinderDSP
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# macOS: ad-hoc code signing ("-" = no Apple developer certificate). Apple
# Silicon refuses to load unsigned code; Intel Macs don't need it, but it
# doesn't hurt. Users still have to remove the download quarantine (README).
if (APPLE)
    foreach(target FeedbackFinder_VST3 FeedbackFinder_Standalone)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:${target}>"
            COMMENT "Ad-hoc signing ${target}")
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Command-line test tool
# ---------------------------------------------------------------------------
juce_add_console_app(FeedbackFinderCLI
    PRODUCT_NAME "FeedbackFinderCLI"
)

target_sources(FeedbackFinderCLI PRIVATE
    Tools/FeedbackFinderCLI/Main.cpp
    Tools/FeedbackFinderCLI/TestSignals.cpp
    Tools/FeedbackFinderCLI/StressSim.cpp
    Source/Plugin/AnalysisEngine.cpp
)

target_include_directories(FeedbackFinderCLI PRIVATE Source)

target_compile_definitions(FeedbackFinderCLI PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)

target_link_libraries(FeedbackFinderCLI
    PRIVATE
        FeedbackFinderDSP
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
