add_executable(big_math_test
        test_main.cpp
        test_integer.cpp
        test_decimal.cpp
)

target_link_libraries(big_math_test
    PRIVATE
        big_math
        doctest::doctest
)

add_test(
    NAME big_math_test
    COMMAND big_math_test
)