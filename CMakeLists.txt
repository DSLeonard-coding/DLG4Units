cmake_minimum_required(VERSION 3.15)
project(DLG4Units LANGUAGES CXX)

add_library(DLG4Units INTERFACE)
add_library(DLG4::Units ALIAS DLG4Units)
target_include_directories(DLG4Units INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(DLG4Units INTERFACE cxx_std_17)

# ...your tests block unchanged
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


