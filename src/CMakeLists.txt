add_library(big_math STATIC
        integer.cpp
        decimal.cpp
)

add_library(big_math::big_math ALIAS big_math)

target_include_directories(big_math
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_include_directories(big_math
    PUBLIC
        ${CMAKE_CURRENT_BINARY_DIR}
)