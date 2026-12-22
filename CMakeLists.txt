cmake_minimum_required(VERSION 3.29)
project(EndstoneOptimizer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_LINKER_TYPE LLD)

include(FetchContent)
set(OPTIMIZER_ENDSTONE_SDK "0.11.17" CACHE STRING "Pinned Endstone SDK for this build")
set_property(CACHE OPTIMIZER_ENDSTONE_SDK PROPERTY STRINGS 0.11.17 0.11.18)
if(OPTIMIZER_ENDSTONE_SDK STREQUAL "0.11.18")
    set(endstone_revision d90d27a2add4991c5fd24c6440bf80f3bedc92e5)
    set(optimizer_build_version 1.1.0-dev)
elseif(OPTIMIZER_ENDSTONE_SDK STREQUAL "0.11.17")
    set(endstone_revision 8504e04d2660d616a33fbe0730419e357f27d840)
    set(optimizer_build_version ${PROJECT_VERSION})
else()
    message(FATAL_ERROR "Unsupported Endstone SDK: ${OPTIMIZER_ENDSTONE_SDK}")
endif()
FetchContent_Declare(expected-lite
    GIT_REPOSITORY https://github.com/martinmoene/expected-lite.git
    GIT_TAG 182165b584dad130afaf4bcd25b8629799baea38)
FetchContent_Declare(endstone
    GIT_REPOSITORY https://github.com/EndstoneMC/endstone.git
    GIT_TAG ${endstone_revision}
    GIT_SUBMODULES "")
FetchContent_Declare(json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG 55f93686c01528224f448c19128836e7df245f72)
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(endstone json)
find_package(Threads REQUIRED)

add_library(optimizer_core OBJECT src/Core.cpp src/Analysis.cpp src/EntityAnalysis.cpp src/Topology.cpp src/Advisor.cpp src/CapabilityLayer.cpp src/NativeObserverExtension.cpp)
target_include_directories(optimizer_core PUBLIC include)
target_link_libraries(optimizer_core PUBLIC nlohmann_json::nlohmann_json Threads::Threads)
set_target_properties(optimizer_core PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    target_compile_definitions(optimizer_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(optimizer_core PRIVATE psapi)
else()
    target_compile_options(optimizer_core PUBLIC -stdlib=libc++)
    target_link_options(optimizer_core PUBLIC -stdlib=libc++)
endif()

endstone_add_plugin(optimizer src/Plugin.cpp src/Pregeneration.cpp)
target_link_libraries(optimizer PRIVATE optimizer_core)
target_compile_definitions(optimizer PRIVATE OPTIMIZER_VERSION="${optimizer_build_version}"
    OPTIMIZER_ENDSTONE_SDK="${OPTIMIZER_ENDSTONE_SDK}")

add_executable(optimizer-tools src/ToolsMain.cpp src/PackTools.cpp src/ChunkPlan.cpp)
target_link_libraries(optimizer-tools PRIVATE optimizer_core)
if(WIN32)
    target_compile_definitions(optimizer-tools PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(optimizer-tools PRIVATE bcrypt)
endif()

include(CTest)
if(BUILD_TESTING)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(optimizer-startup-cache-probe benchmarks/StartupCacheProbe.cpp)
        endstone_add_plugin(allocator_sdk_probe tests/AllocatorSdkProbe.cpp)
        target_link_libraries(allocator_sdk_probe PRIVATE ${CMAKE_DL_LIBS})
        set_target_properties(allocator_sdk_probe PROPERTIES EXCLUDE_FROM_ALL TRUE)
    endif()
    endstone_add_plugin(dimension_sdk_probe tests/DimensionSdkProbe.cpp)
    add_executable(optimizer_tests tests/CoreTest.cpp)
    target_link_libraries(optimizer_tests PRIVATE optimizer_core)
    add_test(NAME optimizer-core COMMAND optimizer_tests)
    add_executable(optimizer_upstream_chunk_api upstream/endstone-chunk-lifecycle/tests/chunk_lifecycle_contract_test.cpp)
    FetchContent_GetProperties(expected-lite)
    target_include_directories(optimizer_upstream_chunk_api PRIVATE
        upstream/endstone-chunk-lifecycle/include
        upstream/endstone-chunk-lifecycle/src
        "${endstone_SOURCE_DIR}/include"
        "${expected-lite_SOURCE_DIR}/include")
    if(NOT expected-lite_SOURCE_DIR)
        target_link_libraries(optimizer_upstream_chunk_api PRIVATE nonstd::expected-lite)
    endif()
    if(NOT WIN32)
        target_compile_options(optimizer_upstream_chunk_api PRIVATE -stdlib=libc++ -Wall -Wextra)
        target_link_options(optimizer_upstream_chunk_api PRIVATE -stdlib=libc++)
    endif()
    add_test(NAME optimizer-upstream-chunk-api COMMAND optimizer_upstream_chunk_api)
    add_executable(optimizer-report-concurrency benchmarks/ReportConcurrency.cpp)
    target_link_libraries(optimizer-report-concurrency PRIVATE optimizer_core)
    add_executable(optimizer-history-snapshot benchmarks/HistorySnapshot.cpp)
    target_link_libraries(optimizer-history-snapshot PRIVATE optimizer_core)
    find_package(Python3 3.11 QUIET COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME optimizer-benchmark-tools COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_benchmarks.py")
        add_test(NAME optimizer-tools COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tools.py" $<TARGET_FILE:optimizer-tools>)
        add_test(NAME optimizer-analysis COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analysis.py")
    endif()
endif()
