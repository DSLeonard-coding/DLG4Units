#Modular cern etc CMake, D.S. Leonard 2026 MIT
cmake_minimum_required(VERSION 3.15)

project("DLG4Units" LANGUAGES NONE)

# DLG4Units: typesafe units, header-only. MIT.
cmake_minimum_required(VERSION 3.15)
project(DLG4Units LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Only build tests when this is the top-level project, so consumers who pull
# this in via dsl_add_repo() don't get gtest and test targets.
if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_DLG4UNITS_TOPLEVEL ON)
else ()
    set(_DLG4UNITS_TOPLEVEL OFF)
endif ()
option(DLG4UNITS_BUILD_TESTS "Build DLG4Units tests" ${_DLG4UNITS_TOPLEVEL})
option(DLG4UNITS_SANITIZE    "Build tests with ASan+UBSan" ON)






#-----------------------------------------------------------------------------#
# The library: header-only INTERFACE target
#-----------------------------------------------------------------------------#
add_library(DLG4Units INTERFACE)
add_library(DLG4::Units ALIAS DLG4Units)

# Header lives in the top directory for now. If we move it to
# include/DLG4/, change only this line and the install() below.
target_include_directories(DLG4Units INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)
target_include_directories(DLG4Units INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>)
#target_link_libraries(DLG4Units INTERFACE Geant4_Target)
#users may have their own Geant build needs/quirks/target-names:
target_link_libraries(DLG4Units INTERFACE )
target_compile_features(DLG4Units INTERFACE cxx_std_17)

#install(FILES DLG4Units.hh DESTINATION include/DLG4)
install(DIRECTORY include/ DESTINATION include)

if (DLG4UNITS_BUILD_TESTS)

    #-----------------------------------------------------------------------------#
    # CPM package management provided by DSLGetRepo wrapper
    # www.github.dom/DSLeonard-coding/DSLGetRepos
    #-----------------------------------------------------------------------------#
    include(cmake/CSP/CSP.cmake)


    #-----------------------------------------------------------------------------#
    #Configure cmake helpers
    #-----------------------------------------------------------------------------#
    # Get the helpers.
    csp_get_project( DSLeonard-cmake https://github.com/DSLeonard-coding/DSLeonard-cmake master)
    set(DSL_CMAKE_PATH "${DSLeonard-cmake_SOURCE_DIR}/cmake/DSL/")

    set(SETUP_FILE "DLG4ModuSim_setup.sh")
    set(SETUP_SCRIPT "$ENV{HOME}/${SETUP_FILE}")

    #-----------------------------------------------------------------------------#
    #Include helpers and ROOT/Geant builders
    #-----------------------------------------------------------------------------#
    include("${DSL_CMAKE_PATH}/cern/Geant4_Target.cmake")
    include("${DSL_CMAKE_PATH}/utils/misc.cmake")
    include("${DSL_CMAKE_PATH}/utils/Setup_Paths.cmake")
    include("${DSL_CMAKE_PATH}/utils/gtests.cmake")

    set(_san_opt "")
    if (DLG4UNITS_SANITIZE)
        set(_san_opt SANITIZE)
    endif ()

    add_test_suite(
            PREFIX units
            TARGET DLG4::Units
            TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests"
            ${_san_opt}
    )
    # Link Geant4 to the test executable(s) created by add_test_suite
    if (TARGET units_runtime_tests)
        target_link_libraries(units_runtime_tests PRIVATE Geant4_Target)
    endif ()
endif ()


