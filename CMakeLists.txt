cmake_minimum_required(VERSION 3.16)

project(common-lib VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)

if (WIN32)
    add_definitions(-DWINDOWS)
elseif (UNIX)
    add_definitions(-DLINUX)
endif()

# CommonLib Configuration #################################################
if(NOT DEFINED COMMON_LIB_BUILD_TESTING)
    set(COMMON_LIB_BUILD_TESTING ON)
endif()
message(STATUS "COMMON_LIB_BUILD_TESTING = ${COMMON_LIB_BUILD_TESTING}")

if(NOT DEFINED COMMON_LIB_BUILD_MATH)
    set(COMMON_LIB_BUILD_MATH ON)
endif()
message(STATUS "COMMON_LIB_BUILD_MATH = ${COMMON_LIB_BUILD_MATH}")

if(NOT DEFINED COMMON_LIB_STRICT_MODE)
    set(COMMON_LIB_STRICT_MODE ON)
endif()
message(STATUS "COMMON_LIB_STRICT_MODE = ${COMMON_LIB_STRICT_MODE}")

set(EVENT_THREADS 4 CACHE STRING "Number of threads used by EventBus (default: 4)")
message(STATUS "COMMON_LIB_EVENT_THREADS = ${EVENT_THREADS}")
###########################################################################

# GoogleTest ##############################################################
set(GTEST_ROOT ${CMAKE_CURRENT_LIST_DIR}/extern/googletest)
set(GTEST_INCLUDES ${GTEST_ROOT}/googletest/include
                   ${GTEST_ROOT}/googlemock/include)
set(GTEST_LINKS ${CMAKE_CURRENT_BINARY_DIR}/lib)
###########################################################################

# Coverage ##############################################################
option(ENABLE_COVERAGE "Enable code coverage reporting" OFF)
if(ENABLE_COVERAGE)
    include(cmake/CodeCoverage.cmake)
    message(STATUS "Code coverage enabled")
endif()
########################################################################

# Sanitizers ##############################################################
# COMMON_LIB_SANITIZER: none (default) | address | thread
#  - address : AddressSanitizer + UndefinedBehaviorSanitizer (UB aborts the test)
#  - thread  : ThreadSanitizer
# ASan and TSan cannot be combined, so run them as separate builds.
# The flags are set through CMAKE_*_FLAGS before any add_subdirectory() so that
# the shared library, the tests and the third-party submodules (googletest,
# flatbuffers) are all built with the same sanitizer runtime.
set(COMMON_LIB_SANITIZER "none" CACHE STRING "Sanitizer to enable: none, address or thread")
set_property(CACHE COMMON_LIB_SANITIZER PROPERTY STRINGS none address thread)
message(STATUS "COMMON_LIB_SANITIZER = ${COMMON_LIB_SANITIZER}")

if(NOT COMMON_LIB_SANITIZER STREQUAL "none")
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        message(FATAL_ERROR "COMMON_LIB_SANITIZER is supported only with GCC/Clang on Linux")
    endif()
    if(ENABLE_COVERAGE)
        message(FATAL_ERROR "COMMON_LIB_SANITIZER cannot be combined with ENABLE_COVERAGE")
    endif()

    if(COMMON_LIB_SANITIZER STREQUAL "address")
        set(COMMON_LIB_SANITIZER_FLAGS "-fsanitize=address,undefined -fno-sanitize-recover=undefined")
    elseif(COMMON_LIB_SANITIZER STREQUAL "thread")
        set(COMMON_LIB_SANITIZER_FLAGS "-fsanitize=thread")
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # GCC reports -Wtsan for std::atomic_thread_fence (used by asio), and the
            # project builds with -Werror. Keep it a warning instead of a build error.
            string(APPEND COMMON_LIB_SANITIZER_FLAGS " -Wno-error=tsan")
        endif()
    else()
        message(FATAL_ERROR "Unknown COMMON_LIB_SANITIZER value: ${COMMON_LIB_SANITIZER} (none, address or thread)")
    endif()
    string(APPEND COMMON_LIB_SANITIZER_FLAGS " -fno-omit-frame-pointer -g -O1")

    string(APPEND CMAKE_C_FLAGS " ${COMMON_LIB_SANITIZER_FLAGS}")
    string(APPEND CMAKE_CXX_FLAGS " ${COMMON_LIB_SANITIZER_FLAGS}")
    string(APPEND CMAKE_EXE_LINKER_FLAGS " ${COMMON_LIB_SANITIZER_FLAGS}")
    string(APPEND CMAKE_SHARED_LINKER_FLAGS " ${COMMON_LIB_SANITIZER_FLAGS}")
    message(STATUS "Sanitizer enabled: ${COMMON_LIB_SANITIZER} (${COMMON_LIB_SANITIZER_FLAGS})")
endif()
###########################################################################

# Boost.asio ##############################################################
set(ASIO_ROOT ${CMAKE_CURRENT_LIST_DIR}/extern/asio)
set(ASIO_INCLUDES ${BOOST_ASIO_ROOT}
                  ${ASIO_ROOT}/include)
###########################################################################

set(INCLUDES ${CMAKE_CURRENT_LIST_DIR}/include
             ${CMAKE_CURRENT_LIST_DIR}
             ${ASIO_INCLUDES}
             ${BOOST_ASIO_INCLUDES})

set(LINKS ${CMAKE_CURRENT_BINARY_DIR}
          ${CMAKE_CURRENT_BINARY_DIR}/Debug
          ${CMAKE_CURRENT_BINARY_DIR}/Release
          ${LINKS})

file(GLOB_RECURSE SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)

if(COMMON_LIB_STRICT_MODE)
    add_definitions(-DSTRICT_MODE_ENABLED=1)
else()
    add_definitions(-DSTRICT_MODE_ENABLED=0)
endif()

include(CTest)
enable_testing()

add_subdirectory(common)
add_subdirectory(extension)
add_subdirectory(extern)

if(ENABLE_COVERAGE)
    add_coverage_target(DEPENDS test-common-lib)
endif()