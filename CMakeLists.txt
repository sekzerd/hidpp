cmake_minimum_required(VERSION 3.20)

project(
    hidpp
    VERSION 1.0.0
    DESCRIPTION "Small, modern C++20 USB HID library for Windows, Linux and macOS"
    HOMEPAGE_URL "https://github.com/sekzerd/hidpp"
    LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(HIDPP_IS_TOP_LEVEL ON)
else()
    set(HIDPP_IS_TOP_LEVEL OFF)
endif()

include(GNUInstallDirs)

option(HIDPP_BUILD_TESTS "Build the test suite" ${HIDPP_IS_TOP_LEVEL})
option(HIDPP_BUILD_EXAMPLES "Build the examples" ${HIDPP_IS_TOP_LEVEL})
option(HIDPP_WARNINGS "Add the project's warning flags" ON)

set(HIDPP_SOURCES
    src/core.cpp
    src/common/descriptor.cpp
    src/common/error.cpp
    src/common/report.cpp)

if(WIN32)
    list(
        APPEND
        HIDPP_SOURCES
        src/win/enumerate.cpp
        src/win/endpoint.cpp
        src/win/winapi.cpp)
elseif(APPLE)
    list(APPEND HIDPP_SOURCES src/darwin/enumerate.cpp src/darwin/endpoint.cpp)
elseif(UNIX)
    list(APPEND HIDPP_SOURCES src/linux/enumerate.cpp src/linux/endpoint.cpp)
else()
    message(FATAL_ERROR "hidpp: no backend for this platform")
endif()

add_library(hidpp ${HIDPP_SOURCES})
add_library(hidpp::hidpp ALIAS hidpp)

# Strict ISO C++20: the Linux backend needs it so that GNU dialect mode does
# not predefine the macro `linux`, which would collide with hidpp::linux.
if(WIN32 AND BUILD_SHARED_LIBS)
    # MSVC exports nothing without __declspec(dllexport); let CMake synthesise
    # the exports instead of decorating the public API with a macro.
    set_target_properties(hidpp PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

set_target_properties(
    hidpp
    PROPERTIES CXX_EXTENSIONS OFF
               CXX_STANDARD 20
               CXX_STANDARD_REQUIRED ON
               POSITION_INDEPENDENT_CODE ON
               VERSION ${PROJECT_VERSION}
               SOVERSION ${PROJECT_VERSION_MAJOR})

target_compile_features(hidpp PUBLIC cxx_std_20)
target_include_directories(
    hidpp PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                 $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

if(WIN32)
    # No third party dependency: the library talks to the Windows HID stack
    # through these system libraries, the same ones hidapi uses. advapi32 is
    # needed for the report descriptor some drivers leave in the registry, and
    # MSVC does not link it implicitly.
    target_link_libraries(hidpp PRIVATE setupapi hid cfgmgr32 advapi32)
    target_compile_definitions(hidpp PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
                                             UNICODE _UNICODE)
elseif(APPLE)
    target_link_libraries(hidpp PRIVATE "-framework IOKit" "-framework CoreFoundation")
    find_package(Threads REQUIRED)
    target_link_libraries(hidpp PRIVATE Threads::Threads)
elseif(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(hidpp PRIVATE Threads::Threads)
endif()

if(HIDPP_WARNINGS)
    if(MSVC)
        target_compile_options(hidpp PRIVATE /W4 /permissive- /utf-8 /EHsc)
    else()
        target_compile_options(hidpp PRIVATE -Wall -Wextra -Wpedantic -Wshadow
                                             -Wconversion -Wsign-conversion)
    endif()
endif()

if(HIDPP_BUILD_TESTS OR HIDPP_BUILD_EXAMPLES)
    enable_testing()
endif()

if(HIDPP_BUILD_TESTS)
    add_executable(
        hidpp_tests
        tests/main.cpp
        tests/test_descriptor.cpp
        tests/test_endpoint.cpp
        tests/test_enumerate.cpp
        tests/test_error.cpp
        tests/test_report.cpp)
    target_link_libraries(hidpp_tests PRIVATE hidpp::hidpp)
    if(HIDPP_WARNINGS)
        if(MSVC)
            target_compile_options(hidpp_tests PRIVATE /W4 /permissive- /utf-8)
        else()
            target_compile_options(hidpp_tests PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endif()
    add_test(NAME hidpp_tests COMMAND hidpp_tests)
endif()

if(HIDPP_BUILD_EXAMPLES)
    add_executable(hidpp_list examples/list_devices.cpp)
    target_link_libraries(hidpp_list PRIVATE hidpp::hidpp)

    add_executable(hidpp_write_report examples/write_report.cpp)
    target_link_libraries(hidpp_write_report PRIVATE hidpp::hidpp)
endif()

include(CMakePackageConfigHelpers)

install(
    TARGETS hidpp
    EXPORT hidppTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(DIRECTORY include/hidpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(
    EXPORT hidppTargets
    FILE hidppTargets.cmake
    NAMESPACE hidpp::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/hidpp)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/hidppConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)

configure_package_config_file(
    cmake/hidppConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/hidppConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/hidpp)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/hidppConfig.cmake
              ${CMAKE_CURRENT_BINARY_DIR}/hidppConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/hidpp)
