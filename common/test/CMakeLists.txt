set(TARGET_NAME test-${TARGET_NAME})
project(${TARGET_NAME})

include(../../cmake/CommonLib.cmake)
compile_flatbuffer_schemas(${TARGET_NAME}
                          "${CMAKE_CURRENT_SOURCE_DIR}/schema"
                          "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB_RECURSE SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
list(FILTER SOURCES EXCLUDE REGEX "/standalone/")

set(INCLUDES ${CMAKE_CURRENT_LIST_DIR}/include
             ${GTEST_INCLUDES}
             ${INCLUDES})

set(LINKS ${GTEST_LINKS}
          ${LINKS})

set(DEPENDENCIES ${DEPENDENCIES}
                 common-lib
                 gtest
                 gmock)

add_executable(${TARGET_NAME} ${SOURCES})

target_include_directories(${TARGET_NAME}
                           PRIVATE 
                           ${INCLUDES})

target_link_directories(${TARGET_NAME}
                        PRIVATE 
                        ${LINKS})

target_link_libraries(${TARGET_NAME}
                      PRIVATE 
                      ${DEPENDENCIES})

if(NOT CMAKE_CROSSCOMPILING)
    include(GoogleTest)
    gtest_discover_tests(${TARGET_NAME}) 
else()
    message(STATUS "Cross-compiling detected. Skipping CTest registration for ${TARGET_NAME}.")
endif()

if(ENABLE_COVERAGE)
    include(../../cmake/CodeCoverage.cmake)
    target_enable_coverage(${TARGET_NAME})
    target_enable_coverage(common-lib)   # 라이브러리도 계측 대상에 포함
endif()


# Standalone public-header compile checks: compile each header as the
# first include of its own TU, without the project platform/strict-mode
# definitions, so missing includes/defaults cannot be masked. The
# OBJECT library is built but not linked into the test executable, so
# the header defaults cannot conflict with the configured definitions
# of the other sources (one-definition rule).
file(GLOB STANDALONE_SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/standalone/*.cpp)
if(NOT COMMON_LIB_BUILD_MATH)
    list(FILTER STANDALONE_SOURCES EXCLUDE REGEX "standalone_common_extension_math_")
endif()
add_library(test-standalone-headers OBJECT ${STANDALONE_SOURCES})
target_include_directories(test-standalone-headers PRIVATE ${INCLUDES})
if(COMMON_LIB_BUILD_MATH)
    target_include_directories(test-standalone-headers PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../../extension/math/include)
endif()
if(MSVC)
    target_compile_options(test-standalone-headers PRIVATE
        /USTRICT_MODE_ENABLED /ULINUX /UWINDOWS)
else()
    target_compile_options(test-standalone-headers PRIVATE
        -USTRICT_MODE_ENABLED -ULINUX -UWINDOWS -Wno-unused-function)
endif()
# Building the test target must also build the header checks, so the
# public_headers_compile test cannot pass without them being compiled.
add_dependencies(${TARGET_NAME} test-standalone-headers)
