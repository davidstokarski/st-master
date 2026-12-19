# Builds capture.cpp with the source of a released version. See ../README.md.
#   cmake -S tests/fixtures/capture -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELEASED_DIR=<that version's source>
#         -DST_SHELL_DIR=<the st-shell of that time> -DST_COPY_AFTER_BUILD=OFF
#   cmake --build <dir> --target capture        (only this target: nothing gets installed)
cmake_minimum_required(VERSION 3.24)
project(MasterCapture VERSION 1.0.0 LANGUAGES C CXX OBJC OBJCXX)
set(RELEASED_DIR "" CACHE PATH "Source of the released version (git archive)")
set(STMASTER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
add_subdirectory("${RELEASED_DIR}" released)

juce_add_console_app(capture PRODUCT_NAME capture)
target_sources(capture PRIVATE capture.cpp)
target_compile_features(capture PRIVATE cxx_std_20)
target_link_libraries(capture PRIVATE STMASTER)
target_include_directories(capture PRIVATE "${RELEASED_DIR}/Source" $<TARGET_PROPERTY:STMASTER,INCLUDE_DIRECTORIES>)
target_compile_definitions(capture PRIVATE $<TARGET_PROPERTY:STMASTER,COMPILE_DEFINITIONS> $<TARGET_PROPERTY:STMASTER,INTERFACE_COMPILE_DEFINITIONS>)
