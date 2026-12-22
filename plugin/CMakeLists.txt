cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
project(LOOPLAB VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)

if(DEFINED JUCE_DIR_LOCAL)
  add_subdirectory(${JUCE_DIR_LOCAL} JUCE)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE GIT_TAG 9.0.7 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
endif()

set(FORMATS VST3 Standalone)
if(APPLE)
  list(APPEND FORMATS AU)
endif()

juce_add_plugin(LOOPLAB
  PRODUCT_NAME "LOOP LAB"
  COMPANY_NAME "Mirko"
  BUNDLE_ID "it.mirko.looplab"
  PLUGIN_MANUFACTURER_CODE Mrko
  PLUGIN_CODE Lplb
  FORMATS ${FORMATS}
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_WEB_BROWSER TRUE
  NEEDS_WEBVIEW2 TRUE
  MICROPHONE_PERMISSION_ENABLED TRUE
  VST3_CATEGORIES Fx Delay
  AU_MAIN_TYPE kAudioUnitType_MusicEffect)

juce_add_binary_data(LOOPLAB_UI SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../ui/index.html)

target_sources(LOOPLAB PRIVATE Processor.cpp Editor.cpp)
target_compile_definitions(LOOPLAB PUBLIC
  JUCE_WEB_BROWSER=1 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
target_link_libraries(LOOPLAB
  PRIVATE LOOPLAB_UI juce::juce_audio_utils juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

option(LOOPLAB_TESTS "compila la prova di salvataggio" OFF)
if(LOOPLAB_TESTS)
  add_executable(state_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/state.cpp)
  target_link_libraries(state_test PRIVATE LOOPLAB)
  target_include_directories(state_test PRIVATE $<TARGET_PROPERTY:LOOPLAB,INCLUDE_DIRECTORIES>)
  target_compile_definitions(state_test PRIVATE $<TARGET_PROPERTY:LOOPLAB,COMPILE_DEFINITIONS>)
endif()
