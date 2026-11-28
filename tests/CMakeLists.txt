# Whole-plugin tests: ceiling, true peak, latency, delta / bypass nulls, 1:1, linking, oversampling, dither, loudness
# (BS.1770 / EBU Tech 3342), processor stress, state, presets and editor snapshots.
#   StMasterPluginTests [--snapshot <dir>] [--usecases <dir> [scene ...]] [--render <in.wav> <out.wav> [param=value ...]]
juce_add_console_app(StMasterPluginTests PRODUCT_NAME "StMasterPluginTests")
target_sources(StMasterPluginTests PRIVATE PluginTests.cpp Snapshots.cpp UseCases.cpp)
target_compile_features(StMasterPluginTests PRIVATE cxx_std_20)
target_link_libraries(StMasterPluginTests PRIVATE STMASTER)
target_include_directories(StMasterPluginTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../Source")
target_include_directories(StMasterPluginTests PRIVATE $<TARGET_PROPERTY:STMASTER,INCLUDE_DIRECTORIES>)
target_compile_definitions(StMasterPluginTests PRIVATE $<TARGET_PROPERTY:STMASTER,COMPILE_DEFINITIONS> $<TARGET_PROPERTY:STMASTER,INTERFACE_COMPILE_DEFINITIONS>)
