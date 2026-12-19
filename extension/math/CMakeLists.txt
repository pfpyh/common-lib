set(TARGET_NAME common-math-lib)

project(${TARGET_NAME})

add_library(${TARGET_NAME} SHARED
            src/angle.cpp)
add_library(common::math ALIAS ${TARGET_NAME})

# The public math headers include common/CommonHeader.hpp, so consumers
# need both include roots. Math uses no symbols from the core library,
# therefore it does not link against common-lib.
target_include_directories(${TARGET_NAME}
                           PUBLIC
                           ${CMAKE_CURRENT_SOURCE_DIR}/include
                           ${CMAKE_CURRENT_SOURCE_DIR}/../../common/include)

target_compile_features(${TARGET_NAME} PUBLIC cxx_std_17)

target_compile_definitions(${TARGET_NAME}
                           PRIVATE
                           BUILDING_COMMON_LIB)

if(UNIX)
    target_compile_options(${TARGET_NAME}
                           PRIVATE
                           -Wall -Wextra -Wpedantic -Werror)
endif()
