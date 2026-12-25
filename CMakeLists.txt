cmake_minimum_required(VERSION 3.29)
project(EndstoneOptimizer VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_LINKER_TYPE LLD)

set(ENDSTONE_RUNTIME_SDK "0.11.17" CACHE STRING "Endstone SDK version (0.11.17 verified baseline, 0.11.18 compatibility candidate)")
if(ENDSTONE_RUNTIME_SDK STREQUAL "0.11.17")
    set(ENDSTONE_SDK_REV 8504e04d2660d616a33fbe0730419e357f27d840)
elseif(ENDSTONE_RUNTIME_SDK STREQUAL "0.11.18")
    set(ENDSTONE_SDK_REV d90d27a2add4991c5fd24c6440bf80f3bedc92e5)
else()
    message(FATAL_ERROR "Unsupported ENDSTONE_RUNTIME_SDK: ${ENDSTONE_RUNTIME_SDK}")
endif()

include(FetchContent)
FetchContent_Declare(expected-lite
    GIT_REPOSITORY https://github.com/martinmoene/expected-lite.git
    GIT_TAG 182165b584dad130afaf4bcd25b8629799baea38)
FetchContent_Declare(endstone
    GIT_REPOSITORY https://github.com/EndstoneMC/endstone.git
    GIT_TAG ${ENDSTONE_SDK_REV}
    GIT_SUBMODULES "")
FetchContent_Declare(json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG 55f93686c01528224f448c19128836e7df245f72)
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(endstone json)
find_package(Threads REQUIRED)

add_library(optimizer_core OBJECT src/Core.cpp src/Analysis.cpp src/EntityAnalysis.cpp src/Topology.cpp src/Advisor.cpp src/CapabilityLayer.cpp src/ChunkPlan.cpp src/AddonEngine.cpp src/WorkloadGovernor.cpp src/AutotuningEngine.cpp src/NativeObserverExtension.cpp src/WorkerPool.cpp src/NativeDiagnostics.cpp src/WorldPreparation.cpp src/ManagerIpc.cpp)
target_include_directories(optimizer_core PUBLIC include)
target_link_libraries(optimizer_core PUBLIC nlohmann_json::nlohmann_json Threads::Threads)
set_target_properties(optimizer_core PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    target_compile_definitions(optimizer_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(optimizer_core PRIVATE psapi bcrypt advapi32)
else()
    target_compile_options(optimizer_core PUBLIC -stdlib=libc++)
    target_link_options(optimizer_core PUBLIC -stdlib=libc++)
endif()

endstone_add_plugin(optimizer src/Plugin.cpp)
target_link_libraries(optimizer PRIVATE optimizer_core)
target_compile_definitions(optimizer PRIVATE OPTIMIZER_VERSION="${PROJECT_VERSION}")

add_executable(optimizer-tools src/ToolsMain.cpp src/PackTools.cpp)
target_link_libraries(optimizer-tools PRIVATE optimizer_core)
if(WIN32)
    target_compile_definitions(optimizer-tools PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(optimizer-tools PRIVATE bcrypt)
endif()

include(CTest)
if(BUILD_TESTING)
    endstone_add_plugin(dimension_sdk_probe tests/DimensionSdkProbe.cpp)
    add_executable(optimizer_tests tests/CoreTest.cpp)
    target_link_libraries(optimizer_tests PRIVATE optimizer_core)
    add_test(NAME optimizer-core COMMAND optimizer_tests)
    add_executable(optimizer-crash-recovery tests/CrashRecoveryTest.cpp)
    target_link_libraries(optimizer-crash-recovery PRIVATE optimizer_core)
    add_test(NAME optimizer-crash-recovery COMMAND optimizer-crash-recovery)
    add_executable(optimizer-addon-bench tests/AddonBench.cpp)
    target_link_libraries(optimizer-addon-bench PRIVATE optimizer_core)
    add_executable(optimizer-workload-bench tests/WorkloadBench.cpp)
    target_link_libraries(optimizer-workload-bench PRIVATE optimizer_core)
    add_executable(optimizer-tuning-bench tests/TuningBench.cpp)
    target_link_libraries(optimizer-tuning-bench PRIVATE optimizer_core)
    add_executable(optimizer-multicore-bench tests/MulticoreBench.cpp)
    target_link_libraries(optimizer-multicore-bench PRIVATE optimizer_core)
    add_executable(optimizer-worldprep-bench tests/WorldPrepBench.cpp)
    target_link_libraries(optimizer-worldprep-bench PRIVATE optimizer_core)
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
