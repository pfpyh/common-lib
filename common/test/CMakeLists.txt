set(TARGET_NAME test-${TARGET_NAME})
project(${TARGET_NAME})

include(../../cmake/CommonLib.cmake)
compile_flatbuffer_schemas(${TARGET_NAME}
                          "${CMAKE_CURRENT_SOURCE_DIR}/schema"
                          "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(GLOB_RECURSE SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)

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

