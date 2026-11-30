cmake_minimum_required(VERSION 3.21)
project(LegionControlCenter VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(legion_telemetry src/telemetry.cpp)
target_include_directories(legion_telemetry PUBLIC src)

include(CTest)
if(BUILD_TESTING)
    add_executable(telemetry_test tests/telemetry_test.cpp)
    target_link_libraries(telemetry_test PRIVATE legion_telemetry)
    add_test(NAME telemetry_simulator COMMAND telemetry_test)
endif()
