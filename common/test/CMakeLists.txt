set(TARGET_NAME test-${TARGET_NAME})
project(${TARGET_NAME})

include(../../cmake/CommonLib.cmake)
compile_flatbuffer_schemas(${TARGET_NAME}
                          "${CMAKE_CURRENT_SOURCE_DIR}/schema"
                          "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB_RECURSE SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
if(NOT COMMON_LIB_BUILD_MATH)
    list(FILTER SOURCES EXCLUDE REGEX "standalone_common_extension_math_")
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
# definitions, so missing includes/defaults cannot be masked.
file(GLOB STANDALONE_SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/standalone/*.cpp)
foreach(standalone_src ${STANDALONE_SOURCES})
    if(MSVC)
        set_source_files_properties(${standalone_src} PROPERTIES
            COMPILE_OPTIONS "/USTRICT_MODE_ENABLED;/ULINUX;/UWINDOWS")
    else()
        set_source_files_properties(${standalone_src} PROPERTIES
            COMPILE_OPTIONS "-USTRICT_MODE_ENABLED;-ULINUX;-UWINDOWS;-Wno-unused-function")
    endif()
endforeach()
if(COMMON_LIB_BUILD_MATH)
    file(GLOB STANDALONE_MATH_SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/standalone/standalone_common_extension_math_*.cpp)
    set_source_files_properties(${STANDALONE_MATH_SOURCES} PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/../../extension/math/include")
endif()
