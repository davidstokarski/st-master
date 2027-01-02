# Whole-plugin tests: ceiling, true peak, latency, delta / bypass nulls, 1:1, linking, oversampling, dither, loudness
# (BS.1770 / EBU Tech 3342), processor stress, state, presets, sessions of released versions and editor snapshots.
#   StMasterPluginTests [--state-compat] [--only <test> ...] [--snapshot <dir>] [--usecases <dir> [scene ...]] [--render <in.wav> <out.wav> [param=value ...]]
juce_add_console_app(StMasterPluginTests PRODUCT_NAME "StMasterPluginTests")
target_sources(StMasterPluginTests PRIVATE PluginTests.cpp StateCompat.cpp Snapshots.cpp UseCases.cpp)
target_compile_features(StMasterPluginTests PRIVATE cxx_std_20)
target_link_libraries(StMasterPluginTests PRIVATE STMASTER)
target_include_directories(StMasterPluginTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../Source")
target_include_directories(StMasterPluginTests PRIVATE $<TARGET_PROPERTY:STMASTER,INCLUDE_DIRECTORIES>)
target_compile_definitions(StMasterPluginTests PRIVATE $<TARGET_PROPERTY:STMASTER,COMPILE_DEFINITIONS> $<TARGET_PROPERTY:STMASTER,INTERFACE_COMPILE_DEFINITIONS>)

# sessions and references of the released version (see fixtures/README.md), embedded so the tool runs anywhere
file(GLOB STMASTER_STATE_FIXTURES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.csv" "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.gz" "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.zip")
juce_add_binary_data(StMasterStateFixtures HEADER_NAME "StateFixtures.h" NAMESPACE "StateFixtures" SOURCES ${STMASTER_STATE_FIXTURES})
target_link_libraries(StMasterPluginTests PRIVATE StMasterStateFixtures)
if(APPLE)
    target_link_libraries(StMasterPluginTests PRIVATE "-framework AudioToolbox")
endif()
