cmake_minimum_required(VERSION 3.16)
project(iport80 VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(MSVC)
    add_compile_options(/W4 /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# Emulator core (CPU, bus/timing model, machine/event scheduler, loader, disassembler)
add_library(iport80core STATIC
    src/cpu8085.cpp
    src/disasm.cpp
    src/loader.cpp
    src/machine.cpp
)
target_include_directories(iport80core PUBLIC src)

# Command-line emulator
add_executable(8085 src/main.cpp)
target_link_libraries(8085 PRIVATE iport80core)

# Tests
include(CTest)
if(BUILD_TESTING)
    add_executable(iport80_tests tests/testcases.cpp)
    target_link_libraries(iport80_tests PRIVATE iport80core)
    add_test(NAME unit_tests COMMAND iport80_tests)

    # End-to-end: run every example program and require a clean HLT
    file(GLOB IPORT80_EXAMPLES ${CMAKE_CURRENT_SOURCE_DIR}/examples/*.txt)
    foreach(example ${IPORT80_EXAMPLES})
        get_filename_component(example_name ${example} NAME_WE)
        add_test(NAME example_${example_name} COMMAND 8085 -q ${example})
    endforeach()
endif()
