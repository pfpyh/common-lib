set(TARGET_NAME test-${TARGET_NAME})
project(${TARGET_NAME})

include(../../cmake/CommonLib.cmake)
compile_flatbuffer_schemas(${TARGET_NAME}
                          "${CMAKE_CURRENT_SOURCE_DIR}/schema"
                          "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB_RECURSE SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
list(FILTER SOURCES EXCLUDE REGEX "/standalone/")

if(NOT COMMON_LIB_BUILD_MATH)
    # Math tests need the math include path/library added below.
    list(FILTER SOURCES EXCLUDE REGEX "/math/")
endif()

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

if(MSVC)
    # COMMO-76 measurement step: /W4 without /WX, own code only.
    # Headers under extern/ (googletest/asio/flatbuffers) are external.
    target_compile_options(${TARGET_NAME} PRIVATE
                           /W4 /external:W0
                           "/external:I${CMAKE_SOURCE_DIR}/extern")
endif()

target_include_directories(${TARGET_NAME}
                           PRIVATE 
                           ${INCLUDES})

target_link_directories(${TARGET_NAME}
                        PRIVATE 
                        ${LINKS})

target_link_libraries(${TARGET_NAME}
                      PRIVATE 
                      ${DEPENDENCIES})

if(COMMON_LIB_BUILD_MATH)
    # math target is defined under extension/, added after common/;
    # link by name and add its public include root directly.
    target_include_directories(${TARGET_NAME}
                               PRIVATE
                               ${CMAKE_CURRENT_SOURCE_DIR}/../../extension/math/include)
    target_link_libraries(${TARGET_NAME}
                          PRIVATE
                          common-math-lib)
    if(WIN32)
        # common-math-lib is a shared library; place its DLL next to the
        # test executable so it can start (gtest_discover_tests runs it).
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
                           COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                   $<TARGET_FILE:common-math-lib>
                                   $<TARGET_FILE_DIR:${TARGET_NAME}>)
    endif()
endif()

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
        /USTRICT_MODE_ENABLED /ULINUX /UWINDOWS
        /W4 /external:W0 "/external:I${CMAKE_SOURCE_DIR}/extern")
else()
    target_compile_options(test-standalone-headers PRIVATE
        -USTRICT_MODE_ENABLED -ULINUX -UWINDOWS -Wno-unused-function)
endif()
# Building the test target must also build the header checks, so the
# public_headers_compile test cannot pass without them being compiled.
add_dependencies(${TARGET_NAME} test-standalone-headers)
