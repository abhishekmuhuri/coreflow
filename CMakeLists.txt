cmake_minimum_required(VERSION 3.20)
project(coreflow LANGUAGES CXX)

find_package(Threads REQUIRED)
add_library(coreflow src/scheduler.cpp src/task_graph.cpp)
target_include_directories(coreflow PUBLIC include)
target_compile_features(coreflow PUBLIC cxx_std_20)
target_link_libraries(coreflow PUBLIC Threads::Threads)

add_executable(benchmark examples/benchmark.cpp)
target_link_libraries(benchmark PRIVATE coreflow)

include(CTest)
if(BUILD_TESTING)
    add_executable(scheduler_tests tests/scheduler_tests.cpp)
    target_link_libraries(scheduler_tests PRIVATE coreflow)
    add_test(NAME scheduler COMMAND scheduler_tests)
    set_tests_properties(scheduler PROPERTIES TIMEOUT 30)
endif()
