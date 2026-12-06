cmake_minimum_required(VERSION 3.20)
project(bond_pricing_engine VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Strict IEEE-754 compliance: never enable -ffast-math
set(ENGINE_COMPILE_FLAGS
    -O3
    -Wall
    -Wextra
    -Wpedantic
    -Werror
)

add_library(bond_core STATIC
    src/decimal/decimal12.cpp
    src/calendar/civil_date.cpp
    src/calendar/calendar.cpp
    src/daycount/daycount.cpp
    src/schedule/schedule.cpp
    src/curve/zero_curve.cpp
    src/pricing/bond_pricer.cpp
    src/elasticity/demand_model.cpp
    src/io/json.cpp
    src/io/csv.cpp
    src/io/sha256.cpp
    src/io/serializers.cpp
)

target_include_directories(bond_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(bond_core PRIVATE ${ENGINE_COMPILE_FLAGS})

find_package(Threads REQUIRED)
target_link_libraries(bond_core PUBLIC Threads::Threads)

add_executable(bond_engine src/main.cpp)
target_link_libraries(bond_engine PRIVATE bond_core)
target_compile_options(bond_engine PRIVATE ${ENGINE_COMPILE_FLAGS})

enable_testing()
add_executable(bond_tests tests/test_main.cpp)
target_link_libraries(bond_tests PRIVATE bond_core)
target_compile_options(bond_tests PRIVATE ${ENGINE_COMPILE_FLAGS})

add_test(NAME bond_engine_tests COMMAND bond_tests)
