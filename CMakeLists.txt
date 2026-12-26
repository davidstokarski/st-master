cmake_minimum_required(VERSION 3.24)
# Before project(): afterwards they would do nothing, and the plug-in would need the macOS of the Mac that built it.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
project(STMASTER VERSION 0.2.5 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# ST Shell: use a sibling checkout (../st-shell) when present, otherwise fetch
# it. Override with -DST_SHELL_DIR=/path/to/st-shell.
# ---------------------------------------------------------------------------
set(ST_SHELL_DIR "" CACHE PATH "Path to a local st-shell checkout")
set(ST_SHELL_TAG "main" CACHE STRING "st-shell git ref to fetch")

if(ST_SHELL_DIR STREQUAL "" AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../st-shell/CMakeLists.txt")
    set(ST_SHELL_DIR "${CMAKE_CURRENT_LIST_DIR}/../st-shell")
endif()

if(NOT ST_SHELL_DIR STREQUAL "")
    message(STATUS "Using local st-shell at ${ST_SHELL_DIR}")
    add_subdirectory("${ST_SHELL_DIR}" "${CMAKE_BINARY_DIR}/_deps/st-shell-build")
else()
    include(FetchContent)
    FetchContent_Declare(st_shell
        GIT_REPOSITORY https://github.com/davidstokarski/st-shell.git
        GIT_TAG        ${ST_SHELL_TAG}
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(st_shell)
endif()

file(GLOB_RECURSE STMASTER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/Source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Source/*.h")

st_add_plugin(STMASTER
    PRODUCT_NAME    "ST Master"
    PLUGIN_CODE     Stms
    VERSION         ${PROJECT_VERSION}
    BUNDLE_SUFFIX   stmaster
    VST3_CATEGORIES Fx Dynamics Mastering
    SOURCES         ${STMASTER_SOURCES})

target_include_directories(STMASTER PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Source")

option(STMASTER_BUILD_TESTS "Build the whole-plugin test tool" OFF)
if(STMASTER_BUILD_TESTS)
    add_subdirectory(tests)
endif()
