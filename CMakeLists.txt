cmake_minimum_required(VERSION 3.16)
project(so2a VERSION 0.1.0 LANGUAGES CXX)

file(GLOB SO2A_SOURCES CONFIGURE_DEPENDS src/*.cpp)
add_executable(so2a ${SO2A_SOURCES})
target_compile_features(so2a PRIVATE cxx_std_17)
target_compile_options(so2a PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
target_include_directories(so2a PRIVATE src)

include(GNUInstallDirs)
install(TARGETS so2a RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

enable_testing()
add_test(NAME integration
    COMMAND ${CMAKE_COMMAND} -E env SO2A_UNDER_TEST=$<TARGET_FILE:so2a>
            python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.py $<TARGET_FILE:so2a>)
