cmake_minimum_required(VERSION 3.24)
project(VoiceRack VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.4
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

juce_add_gui_app(VoiceRack
    PRODUCT_NAME "Voice Rack"
    COMPANY_NAME "NicBrem")

target_sources(VoiceRack PRIVATE Source/Main.cpp)

# Inter (SIL Open Font License, Resources/fonts/Inter-LICENSE.txt), embedded so no font install is needed.
juce_add_binary_data(VoiceRackData SOURCES
    Resources/fonts/Inter-ExtraLight.ttf
    Resources/fonts/Inter-Regular.ttf
    Resources/fonts/Inter-SemiBold.ttf)

target_compile_definitions(VoiceRack PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_WASAPI=1
    JUCE_ASIO=0
    JUCE_DIRECTSOUND=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:VoiceRack,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:VoiceRack,JUCE_VERSION>")

target_link_libraries(VoiceRack PRIVATE
    VoiceRackData
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
