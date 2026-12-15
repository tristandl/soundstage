cmake_minimum_required(VERSION 3.22)
project(Soundstage VERSION 0.15.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)
endif()

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
FetchContent_Declare(JUCE
    URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/8.0.6
    URL_HASH SHA256=95752f8e8b37d802b4c10182bc757de7d88f0c8899e879afa8798589be306a11)
FetchContent_MakeAvailable(JUCE)

add_library(soundstage_core STATIC src/core/TimingSplit.cpp src/core/SpectralSolo.cpp src/core/SongIndex.cpp src/core/Analysis.cpp src/core/DisplayScene.cpp)
target_include_directories(soundstage_core PUBLIC src/core)
target_compile_definitions(soundstage_core PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
target_link_libraries(soundstage_core PRIVATE juce::juce_dsp)

juce_add_gui_app(Soundstage PRODUCT_NAME "Soundstage"
    BUNDLE_ID "audio.soundstage.analyser" COMPANY_NAME "Soundstage"
    NEEDS_CURL FALSE NEEDS_WEB_BROWSER FALSE)
target_compile_definitions(Soundstage PRIVATE SOUNDSTAGE_VERSION="${PROJECT_VERSION}")
target_sources(Soundstage PRIVATE src/app/PartExport.cpp src/app/PartsPanel.cpp src/app/PassageEditor.cpp src/app/SplitEditor.cpp src/app/SplitPreview.cpp src/app/SongParts.cpp src/app/StableParts.cpp src/app/SongSuggestions.cpp src/app/PartNames.cpp src/app/Main.cpp src/app/PercussionView.cpp src/app/Playback.cpp src/app/Stage.cpp)
target_link_libraries(Soundstage PRIVATE soundstage_core juce::juce_gui_basics
    juce::juce_audio_devices juce::juce_audio_formats)
juce_add_binary_data(reference_audio SOURCES assets/reference.wav)
target_link_libraries(Soundstage PRIVATE reference_audio)

include(CTest)
if(BUILD_TESTING)
    add_executable(analysis_tests tests/AnalysisTests.cpp)
    target_link_libraries(analysis_tests PRIVATE soundstage_core)
    add_test(NAME analysis COMMAND analysis_tests)
    add_executable(display_scene_tests tests/DisplaySceneTests.cpp)
    target_link_libraries(display_scene_tests PRIVATE soundstage_core)
    add_test(NAME display_scene COMMAND display_scene_tests)
    add_executable(part_export_tests tests/PartExportTests.cpp src/app/PartExport.cpp src/app/SplitPreview.cpp)
    target_link_libraries(part_export_tests PRIVATE soundstage_core juce::juce_audio_formats)
    add_test(NAME part_export COMMAND part_export_tests)
    add_executable(part_names_tests tests/PartNamesTests.cpp src/app/SongParts.cpp src/app/StableParts.cpp src/app/SongSuggestions.cpp src/app/PartNames.cpp)
    target_link_libraries(part_names_tests PRIVATE soundstage_core juce::juce_core)
    add_test(NAME part_names COMMAND part_names_tests)
endif()

add_executable(soundstage_analyse tools/Analyse.cpp)
target_link_libraries(soundstage_analyse PRIVATE soundstage_core juce::juce_audio_formats)
