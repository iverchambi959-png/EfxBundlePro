cmake_minimum_required(VERSION 3.22)
project(EfxBundlePro VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(JUCE_DIR "" CACHE PATH "Carpeta local de JUCE (opcional)")
if(JUCE_DIR)
  add_subdirectory(${JUCE_DIR} JUCE)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW ON)
  FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(EfxBundlePro
  COMPANY_NAME "Iver Chambi Audio"
  PLUGIN_MANUFACTURER_CODE IvCh
  PLUGIN_CODE Efxb
  FORMATS VST3 Standalone
  PRODUCT_NAME "EfxBundlePro"
  BUNDLE_ID com.iverchambi.efxbundlepro
  NEEDS_MIDI_INPUT FALSE
  MICROPHONE_PERMISSION_ENABLED TRUE
  VST3_CATEGORIES Fx)

set(CORE Source/VocalEditor/Dsp.cpp Source/VocalEditor/Workspace.cpp)
target_sources(EfxBundlePro PRIVATE ${CORE} Source/VocalEditor/EditorView.cpp Source/Plugin.cpp)
set(DEFS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_MP3AUDIOFORMAT=1)
target_compile_definitions(EfxBundlePro PUBLIC ${DEFS})
target_link_libraries(EfxBundlePro
  PRIVATE juce::juce_audio_utils juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(RenderTest)
target_sources(RenderTest PRIVATE Tests/RenderTest.cpp Source/VocalEditor/Dsp.cpp)
target_compile_definitions(RenderTest PRIVATE ${DEFS})
target_link_libraries(RenderTest PRIVATE juce::juce_audio_formats juce::juce_dsp juce::juce_data_structures)
enable_testing()
add_test(NAME render COMMAND RenderTest)
