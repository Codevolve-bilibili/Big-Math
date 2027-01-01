#include "doctest/doctest.h"
#include "decimal.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

#undef CHECK_THROWS_AS
#define CHECK_THROWS_AS(expr, exception_type) \
    CHECK([&]() -> bool { \
        try { \
            (void)(expr); \
        } catch (const exception_type&) { \
            return true; \
        } catch (...) { \
            return false; \
        } \
        return false; \
    }())

namespace {

struct GlobalConfigFixture {
    integer::config saved_integer;
    decimal::config saved_decimal;

    GlobalConfigFixture()
        : saved_integer(integer::get_config()),
          saved_decimal(decimal::get_config()) {
        reset_config();
    }

    ~GlobalConfigFixture() {
        integer::get_config() = saved_integer;
        decimal::get_config() = saved_decimal;
    }

    static void reset_config() {
        auto& ic = integer::get_config();
        ic.mul_thread_threshold = 4096;
        ic.max_threads = 2;

        auto& dc = decimal::get_config();
        dc.align_limit = 100'000;
        dc.max_output_chars = 100'000'000;
        dc.div_precision = 50;
        dc.rounding = decimal::rounding_mode::half_up;
        dc.mul_thread_threshold = 4096;
        dc.max_threads = 2;
    }
};

template <class Exception, class Callable>
bool throws_with_fragment(Callable&& callable, std::string_view fragment) {
    try {
        (void)std::forward<Callable>(callable)();
    } catch (const Exception& e) {
        return std::string_view(e.what()).find(fragment) != std::string_view::npos;
    } catch (...) {
        return false;
    }
    return false;
}

void check_near(double actual, double expected, double epsilon = 1e-12) {
    CHECK(actual == doctest::Approx(expected).epsilon(epsilon));
}

void check_near(const decimal& value, double expected, double epsilon = 1e-12) {
    check_near(value.to_double(), expected, epsilon);
}

} // namespace

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 构造、拷贝、移动与交换") {
    SUBCASE("默认构造和拷贝移动") {
        decimal zero;
        CHECK(zero.is_zero());
        CHECK(zero.is_finite());
        CHECK(!zero);
        CHECK(zero.to_string() == "0");

        decimal original("12.345");
        decimal copied(original);
        decimal assigned;
        assigned = original;
        CHECK(copied == original);
        CHECK(assigned == original);

        decimal moved(std::move(copied));
        CHECK(moved == original);
        decimal move_assigned;
        move_assigned = std::move(assigned);
        CHECK(move_assigned == original);

        decimal a("1.25");
        decimal b("-2.5");
        a.swap(b);
        CHECK(a.to_string() == "-2.5");
        CHECK(b.to_string() == "1.25");
        using std::swap;
        swap(a, b);
        CHECK(a.to_string() == "1.25");
        CHECK(b.to_string() == "-2.5");
    }

    SUBCASE("整型构造") {
        CHECK(decimal(0LL).is_zero());
        CHECK(decimal(1234567890123LL).to_string() == "1234567890123");
        CHECK(decimal(-1234567890123LL).to_string() == "-1234567890123");
        CHECK(decimal(1234567890123ULL).to_string() == "1234567890123");
        CHECK(decimal(static_cast<int>(-42)).to_string() == "-42");
        CHECK(decimal(static_cast<unsigned int>(42)).to_string() == "42");
        CHECK(decimal(static_cast<short>(-7)).to_string() == "-7");
        CHECK(decimal(static_cast<unsigned short>(7)).to_string() == "7");
        CHECK(decimal(static_cast<char>('A')).to_string() == "65");
        CHECK(decimal(true).to_string() == "1");
    }

    SUBCASE("浮点构造") {
        check_near(decimal(0.0f), 0.0f);
        check_near(decimal(0.1f), 0.1f, 1e-7);
        check_near(decimal(-2.5), -2.5);
        check_near(decimal(3.141592653589793238462643383279502884L),
                   3.141592653589793, 1e-15);
        CHECK(decimal(std::numeric_limits<float>::infinity()).is_positive_infinity());
        CHECK(decimal(-std::numeric_limits<double>::infinity()).is_negative_infinity());
        CHECK(decimal(std::numeric_limits<long double>::quiet_NaN()).is_nan());
    }

    SUBCASE("字符串和 C 字符串构造") {
        CHECK(decimal(std::string("123.4500")).to_string() == "123.45");
        CHECK(decimal("-0.001200").to_string() == "-0.0012");
        CHECK(decimal("1.23E+4").to_string() == "12300");
        CHECK(decimal("1.23e-3").to_string() == "0.00123");
        CHECK(decimal("+INFINITY").is_positive_infinity());
        CHECK(decimal("-Infinity").is_negative_infinity());
        CHECK(decimal("INFINITY").is_unsigned_infinity());
        CHECK(decimal("infinity").is_unsigned_infinity());
        CHECK(decimal("NaN").is_nan());
        CHECK(decimal("123").to_string() == "123");
    }

    SUBCASE("integer 构造") {
        CHECK(decimal(integer("123456789012345678901234567890")).to_string()
              == "123456789012345678901234567890");
        CHECK(decimal(integer(-42)).to_string() == "-42");
        CHECK(decimal(integer::positive_infinity()).is_positive_infinity());
        CHECK(decimal(integer::negative_infinity()).is_negative_infinity());
        CHECK(decimal(integer::unsigned_infinity()).is_unsigned_infinity());
        CHECK(decimal(integer::nan()).is_nan());
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 特殊值、哈希和状态") {
    SUBCASE("特殊值工厂") {
        CHECK(decimal::infinity(1).is_positive_infinity());
        CHECK(decimal::infinity(-1).is_negative_infinity());
        CHECK(decimal::positive_infinity().is_positive_infinity());
        CHECK(decimal::negative_infinity().is_negative_infinity());
        CHECK(decimal::unsigned_infinity().is_unsigned_infinity());
        CHECK(decimal::nan().is_nan());

        for (const decimal& value : {
                 decimal::positive_infinity(), decimal::negative_infinity(),
                 decimal::unsigned_infinity()}) {
            CHECK(value.is_infinite());
            CHECK(!value.is_finite());
        }
        CHECK(!decimal::nan().is_infinite());
        CHECK(!decimal::nan().is_finite());
    }

    SUBCASE("hash 一致") {
        const decimal a("12.340");
        const decimal b("12.34");
        const decimal c("12.35");
        CHECK(a.hash() == b.hash());
        CHECK(std::hash<decimal>{}(a) == a.hash());
        CHECK(a.hash() != c.hash());
        CHECK_NOTHROW((void)decimal::nan().hash());
    }

    SUBCASE("零、符号、bool、精度和指数") {
        CHECK(decimal(0).is_zero());
        CHECK(decimal("0.00").is_zero());
        CHECK(!decimal("0.01").is_zero());
        CHECK(!decimal(0));
        CHECK(decimal("0.01"));
        CHECK(!decimal("1.2").is_negative());
        CHECK(decimal("-1.2").is_negative());

        CHECK(decimal("12.34").precision() == 4);
        CHECK(decimal("12.34").exponent() == -2);
        CHECK(decimal("1200").precision() == 2);
        CHECK(decimal("1200").exponent() == 2);
        CHECK(decimal("0.0012").precision() == 2);
        CHECK(decimal("0.0012").exponent() == -4);
        // 当前实现对零值返回 1；头文件未明确零值 precision 语义，先固定实际行为。
        CHECK(decimal(0).precision() == 1);
        CHECK(decimal(0).exponent() == 0);
        CHECK(decimal::nan().precision() == 0);
        CHECK(decimal::positive_infinity().exponent() == 0);
    }

    SUBCASE("整数奇偶性") {
        CHECK(decimal("12").is_even());
        CHECK(!decimal("13").is_even());
        CHECK(decimal("13").is_odd());
        CHECK(!decimal("12").is_odd());
        CHECK(decimal("1200").is_even());
        CHECK(decimal("12.00").is_even());
        CHECK_THROWS_AS(decimal("12.5").is_even(), std::domain_error);
        CHECK_THROWS_AS(decimal("12.5").is_odd(), std::domain_error);
        CHECK_THROWS_AS(decimal::nan().is_even(), std::domain_error);
        CHECK_THROWS_AS(decimal::positive_infinity().is_odd(), std::domain_error);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 字符串输出和科学计数法") {
    SUBCASE("普通十进制") {
        CHECK(decimal(0).to_string() == "0");
        CHECK(decimal("123.45").to_string() == "123.45");
        CHECK(decimal("-0.0012").to_string() == "-0.0012");
        CHECK(decimal("1200.00").to_string() == "1200");
        CHECK(decimal("0.0000000001").to_string() == "0.0000000001");
    }

    SUBCASE("科学计数法") {
        CHECK(decimal(0).to_scientific_string() == "0E+0");
        CHECK(decimal("123.45").to_scientific_string() == "1.2345E+2");
        CHECK(decimal("0.0012").to_scientific_string() == "1.2E-3");
        CHECK(decimal("1200").to_scientific_string() == "1.2E+3");
        CHECK(decimal("-0.0012").to_scientific_string() == "-1.2E-3");
        CHECK(decimal("1000000000000").to_scientific_string() == "1E+12");
    }

    SUBCASE("特殊值输出") {
        CHECK(decimal::positive_infinity().to_string() == "+Infinity");
        CHECK(decimal::negative_infinity().to_string() == "-Infinity");
        CHECK(decimal::unsigned_infinity().to_string() == "Infinity");
        CHECK(decimal::nan().to_string() == "NaN");
        CHECK(decimal::positive_infinity().to_scientific_string() == "+Infinity");
        CHECK(decimal::nan().to_scientific_string() == "NaN");
    }

    SUBCASE("字符串往返") {
        for (const std::string text : {
                 "0", "123.45", "-0.0012", "1.23E+8", "1.23e-8",
                 "1200", "-9876543210.123456789"}) {
            const decimal value(text);
            CHECK(decimal(value.to_scientific_string()) == value);
            CHECK(decimal(value.to_string()) == value);
        }
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 算术、复合赋值和舍入除法") {
    SUBCASE("加减乘除") {
        CHECK(decimal("1.25") + decimal("2.5") == decimal("3.75"));
        CHECK(decimal("3.75") - decimal("1.25") == decimal("2.5"));
        CHECK(decimal("1.25") * decimal("2.4") == decimal("3"));
        CHECK(decimal("7.5") / decimal("2.5") == decimal("3"));
        CHECK(decimal("-1.25") + decimal("2.5") == decimal("1.25"));
        CHECK(decimal("1.25") - decimal("2.5") == decimal("-1.25"));
        CHECK(decimal("-1.25") * decimal("2.4") == decimal("-3"));
        CHECK(decimal("-7.5") / decimal("2.5") == decimal("-3"));
    }

    SUBCASE("复合赋值和自别名") {
        decimal a("1.25");
        CHECK((a += decimal("0.75")) == decimal("2"));
        CHECK((a -= decimal("0.5")) == decimal("1.5"));
        CHECK((a *= decimal("2")) == decimal("3"));
        CHECK((a /= decimal("2")) == decimal("1.5"));

        decimal self("2");
        self += self;
        CHECK(self == decimal("4"));
        self *= self;
        CHECK(self == decimal("16"));
    }

    SUBCASE("一元正负") {
        CHECK(+decimal("1.25") == decimal("1.25"));
        CHECK(-decimal("1.25") == decimal("-1.25"));
        CHECK(-decimal("-1.25") == decimal("1.25"));
        CHECK((-decimal::positive_infinity()).is_negative_infinity());
        CHECK((-decimal::unsigned_infinity()).is_unsigned_infinity());
    }

    SUBCASE("divide 三种舍入模式") {
        const decimal one(1);
        const decimal eight(8);

        CHECK(one.divide(eight, 2, decimal::rounding_mode::truncate).to_string()
              == "0.12");
        CHECK(one.divide(eight, 2, decimal::rounding_mode::half_up).to_string()
              == "0.13");
        CHECK(one.divide(eight, 2, decimal::rounding_mode::half_even).to_string()
              == "0.12");

        CHECK(decimal(-1).divide(eight, 2, decimal::rounding_mode::half_up).to_string()
              == "-0.13");
        CHECK(decimal(-1).divide(eight, 2, decimal::rounding_mode::half_even).to_string()
              == "-0.12");
        CHECK(decimal(1).divide(decimal(3), 5, decimal::rounding_mode::truncate).to_string()
              == "0.33333");
        CHECK(decimal(2).divide(decimal(3), 5, decimal::rounding_mode::half_up).to_string()
              == "0.66667");
        CHECK(decimal(2).divide(decimal(3), 5, decimal::rounding_mode::half_even).to_string()
              == "0.66667");
    }

    SUBCASE("全局除法精度和舍入配置") {
        decimal::get_config().div_precision = 3;
        decimal::get_config().rounding = decimal::rounding_mode::truncate;
        CHECK((decimal(1) / decimal(7)).to_string() == "0.142");

        decimal::get_config().rounding = decimal::rounding_mode::half_up;
        CHECK((decimal(1) / decimal(7)).to_string() == "0.143");
    }

    SUBCASE("除零和无穷运算") {
        CHECK((decimal(7) / decimal(0)).is_unsigned_infinity());
        CHECK((decimal(-7) / decimal(0)).is_unsigned_infinity());
        CHECK((decimal(0) / decimal(0)).is_nan());
        CHECK((decimal(1) + decimal::nan()).is_nan());
        CHECK((decimal::positive_infinity() + decimal(1)).is_positive_infinity());
        CHECK((decimal(1) - decimal::positive_infinity()).is_negative_infinity());
        CHECK((decimal::positive_infinity() - decimal::positive_infinity()).is_nan());
        CHECK((decimal::positive_infinity() * decimal(0)).is_nan());
        CHECK((decimal::unsigned_infinity() * decimal(2)).is_unsigned_infinity());
        CHECK((decimal::positive_infinity() / decimal(0)).is_positive_infinity());
        CHECK((decimal(1) / decimal::positive_infinity()).is_zero());
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 比较和混合运算") {
    SUBCASE("decimal 比较") {
        CHECK(decimal("1.25") == decimal("1.250"));
        CHECK(decimal("1.25") != decimal("1.26"));
        CHECK(decimal("1.2") < decimal("1.21"));
        CHECK(decimal("1.2") <= decimal("1.2"));
        CHECK(decimal("2") > decimal("1.9"));
        CHECK(decimal("2") >= decimal("2"));
        CHECK((decimal("1") <=> decimal("2")) == std::partial_ordering::less);
        CHECK((decimal("2") <=> decimal("2")) == std::partial_ordering::equivalent);
        CHECK((decimal::nan() <=> decimal(1)) == std::partial_ordering::unordered);
        CHECK((decimal::unsigned_infinity() <=> decimal::positive_infinity())
              == std::partial_ordering::unordered);
    }

    SUBCASE("与 integer 和内建算术类型混合比较") {
        const decimal value("2.5");
        CHECK(value != integer(2));
        CHECK(value > integer(2));
        CHECK(integer(3) > value);
        CHECK((value <=> integer(2)) == std::partial_ordering::greater);
        CHECK((integer(2) <=> value) == std::partial_ordering::less);

        CHECK(value == 2.5);
        CHECK(2.5 == value);
        CHECK(value != 2);
        CHECK(value > 2);
        CHECK(2 < value);
        CHECK(value <= 2.5);
        CHECK(2.5 >= value);
        CHECK((value <=> 2.5) == std::partial_ordering::equivalent);
        CHECK((2U <=> value) == std::partial_ordering::less);
        CHECK((value <=> 3.0f) == std::partial_ordering::less);

        CHECK(integer(2) == 2.0);
        CHECK(2.0 == integer(2));
        CHECK(integer(2) < 2.5);
        CHECK(2.5 > integer(2));
        CHECK((integer(2) <=> 2.5) == std::partial_ordering::less);
    }

    SUBCASE("integer 与 decimal 混合四则") {
        CHECK(integer(2) + decimal("0.5") == decimal("2.5"));
        CHECK(decimal("0.5") + integer(2) == decimal("2.5"));
        CHECK(integer(3) - decimal("0.5") == decimal("2.5"));
        CHECK(decimal("3") - integer(1) == decimal("2"));
        CHECK(integer(2) * decimal("2.5") == decimal("5"));
        CHECK(decimal("2.5") * integer(2) == decimal("5"));
        CHECK(integer(5) / decimal("2") == decimal("2.5"));
        CHECK(decimal("5") / integer(2) == decimal("2.5"));
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 类型转换") {
    SUBCASE("整数转换") {
        CHECK(decimal("123").to_int() == 123);
        CHECK(decimal("123").to_uint() == 123u);
        CHECK(decimal("123").to_long() == 123L);
        CHECK(decimal("123").to_ulong() == 123UL);
        CHECK(decimal("123").to_long_long() == 123LL);
        CHECK(decimal("123").to_int64() == 123LL);
        CHECK(decimal("-123").to_int64() == -123LL);
        CHECK(decimal("12.00").to_int() == 12);

        CHECK(decimal(std::to_string(std::numeric_limits<int>::max())).to_int()
              == std::numeric_limits<int>::max());
        CHECK(decimal(std::to_string(std::numeric_limits<int>::min())).to_int()
              == std::numeric_limits<int>::min());
        CHECK(decimal(std::to_string(std::numeric_limits<unsigned int>::max())).to_uint()
              == std::numeric_limits<unsigned int>::max());
        CHECK(decimal(std::to_string(std::numeric_limits<long long>::max())).to_int64()
              == std::numeric_limits<long long>::max());
        CHECK(decimal(std::to_string(std::numeric_limits<long long>::min())).to_int64()
              == std::numeric_limits<long long>::min());
    }

    SUBCASE("非整数、溢出和负数转无符号") {
        CHECK_THROWS_AS(decimal("1.5").to_int(), std::domain_error);
        CHECK_THROWS_AS(decimal("1.5").to_int64(), std::domain_error);
        CHECK_THROWS_AS(decimal("2147483648").to_int(), std::overflow_error);
        CHECK_THROWS_AS(decimal("9223372036854775808").to_int64(), std::overflow_error);
        CHECK_THROWS_AS(decimal("-1").to_uint(), std::overflow_error);
        CHECK_THROWS_AS(decimal("-1").to_ulong(), std::overflow_error);
        CHECK_THROWS_AS(decimal::positive_infinity().to_int(), std::overflow_error);
        CHECK_THROWS_AS(decimal::nan().to_int64(), std::overflow_error);
    }

    SUBCASE("浮点转换") {
        check_near(decimal("123.456").to_double(), 123.456);
        check_near(decimal("-0.00125").to_long_double(), -0.00125L);
        CHECK_THROWS_AS(decimal::positive_infinity().to_double(), std::overflow_error);
        CHECK_THROWS_AS(decimal::negative_infinity().to_long_double(), std::overflow_error);
        CHECK_THROWS_AS(decimal::nan().to_double(), std::overflow_error);
    }

    SUBCASE("to_integer 精确转换") {
        CHECK(decimal("123.00").to_integer() == integer(123));
        CHECK(decimal("-1200").to_integer() == integer(-1200));
        CHECK(decimal("123456789012345678901234567890").to_integer()
              == integer("123456789012345678901234567890"));
        CHECK_THROWS_AS(decimal("1.5").to_integer(), std::domain_error);
        CHECK_THROWS_AS(decimal::nan().to_integer(), std::overflow_error);
        CHECK_THROWS_AS(decimal::positive_infinity().to_integer(), std::overflow_error);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: abs pow gcd lcm") {
    SUBCASE("abs") {
        CHECK(decimal("-1.25").abs() == decimal("1.25"));
        CHECK(decimal("1.25").abs() == decimal("1.25"));
        CHECK(decimal::negative_infinity().abs().is_positive_infinity());
        CHECK(decimal::unsigned_infinity().abs().is_unsigned_infinity());
        CHECK(decimal::nan().abs().is_nan());
    }

    SUBCASE("pow") {
        CHECK(decimal(2).pow(0) == decimal(1));
        CHECK(decimal(2).pow(10) == decimal(1024));
        CHECK(decimal(-2).pow(3) == decimal(-8));
        CHECK(decimal(2).pow(-2) == decimal("0.25"));
        CHECK(decimal(0).pow(0) == decimal(1));
        CHECK(decimal::nan().pow(2).is_nan());
        CHECK(decimal::positive_infinity().pow(-1).is_zero());
        CHECK(decimal::negative_infinity().pow(2).is_positive_infinity());
        CHECK_THROWS_AS(decimal(0).pow(-1), std::invalid_argument);
    }

    SUBCASE("gcd 和 lcm") {
        CHECK(decimal("12").gcd(decimal("18")) == decimal(6));
        CHECK(decimal("-12").gcd(decimal("18")) == decimal(6));
        CHECK(decimal("12.00").gcd(decimal("18.0")) == decimal(6));
        CHECK(decimal("12").lcm(decimal("18")) == decimal(36));
        CHECK(decimal(0).lcm(decimal(18)) == decimal(0));
        CHECK(decimal::nan().gcd(decimal(2)).is_nan());
        CHECK(decimal(2).lcm(decimal::positive_infinity()).is_positive_infinity());
        CHECK_THROWS_AS(decimal("1.5").gcd(decimal(2)), std::domain_error);
        CHECK_THROWS_AS(decimal(12).lcm(decimal("1.5")), std::domain_error);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 流输入输出") {
    SUBCASE("输出") {
        std::ostringstream out;
        out << decimal("-12.34");
        CHECK(out.str() == "-12.34");
        out << ' ' << decimal::nan();
        CHECK(out.str() == "-12.34 NaN");
    }

    SUBCASE("合法输入") {
        std::istringstream in(" -12.34 1.25e2 ");
        decimal a;
        decimal b;
        in >> a >> b;
        CHECK(a == decimal("-12.34"));
        CHECK(b == decimal("125"));
        CHECK(!in.fail());
    }

    SUBCASE("非法输入失败且不覆盖原值") {
        const std::string tokens[] = {
            "", "abc", "-", "1e", "1e+", "1e2x", "1.2.3",
            "1e999999999999999999999", "inf"
        };
        for (const auto& token : tokens) {
            std::istringstream in(token);
            decimal value("9.9");
            in >> value;
            CHECK(in.fail());
            CHECK(value == decimal("9.9"));
        }
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 取整、根、指数和对数") {
    SUBCASE("floor ceil trunc round") {
        CHECK(floor(decimal("1.2")) == decimal(1));
        CHECK(floor(decimal("-1.2")) == decimal(-2));
        CHECK(ceil(decimal("1.2")) == decimal(2));
        CHECK(ceil(decimal("-1.2")) == decimal(-1));
        CHECK(trunc(decimal("1.9")) == decimal(1));
        CHECK(trunc(decimal("-1.9")) == decimal(-1));
        CHECK(round(decimal("2.5")) == decimal(3));
        CHECK(round(decimal("-2.5")) == decimal(-3));
        CHECK(floor(decimal::positive_infinity()).is_positive_infinity());
        CHECK(ceil(decimal::nan()).is_nan());
    }

    SUBCASE("sqrt cbrt") {
        check_near(sqrt(decimal(2)).to_double(), std::sqrt(2.0), 1e-12);
        CHECK(sqrt(decimal(16)) == decimal(4));
        CHECK(cbrt(decimal(8)) == decimal(2));
        CHECK(cbrt(decimal(-27)) == decimal(-3));
        CHECK(sqrt(decimal::positive_infinity()).is_positive_infinity());
        CHECK(sqrt(decimal::negative_infinity()).is_nan());
        CHECK_THROWS_AS(sqrt(decimal(-1)), std::domain_error);
    }

    SUBCASE("exp log 家族") {
        check_near(exp(decimal(1)).to_double(), std::exp(1.0), 1e-12);
        check_near(log(decimal("2.718281828459045")).to_double(), 1.0, 1e-12);
        CHECK(log2(decimal(8)) == decimal(3));
        CHECK(log10(decimal(1000)) == decimal(3));
        CHECK(log1p(decimal(0)) == decimal(0));
        check_near(log1p(decimal(1)).to_double(), std::log(2.0), 1e-12);
        CHECK(log(decimal(0)).is_negative_infinity());
        CHECK(log1p(decimal(-1)).is_negative_infinity());
        CHECK_THROWS_AS(log(decimal(-1)), std::domain_error);
        CHECK_THROWS_AS(log2(decimal(-1)), std::domain_error);
        CHECK_THROWS_AS(log10(decimal(-1)), std::domain_error);
        CHECK_THROWS_AS(log1p(decimal(-2)), std::domain_error);
    }

    SUBCASE("pow 自由函数") {
        CHECK(pow(decimal(2), decimal(10)) == decimal(1024));
        check_near(pow(decimal(2), decimal("0.5")).to_double(), std::sqrt(2.0), 1e-12);
        CHECK(pow(decimal(2), decimal(-2)) == decimal("0.25"));
        CHECK(pow(decimal(-2), decimal("0.5")).is_nan());
        CHECK_THROWS_AS(pow(decimal(0), decimal(-1)), std::invalid_argument);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 三角函数") {
    SUBCASE("sin cos tan") {
        CHECK(sin(decimal(0)).is_zero());
        CHECK(cos(decimal(0)) == decimal(1));
        CHECK(tan(decimal(0)).is_zero());
        check_near(sin(decimal(1)).to_double(), std::sin(1.0), 1e-12);
        check_near(cos(decimal(1)).to_double(), std::cos(1.0), 1e-12);
        check_near(tan(decimal(1)).to_double(), std::tan(1.0), 1e-10);
        CHECK(sin(decimal::positive_infinity()).is_nan());
        CHECK(cos(decimal::nan()).is_nan());
    }

    SUBCASE("反三角函数") {
        check_near(asin(decimal("0.5")).to_double(), std::asin(0.5), 1e-12);
        check_near(acos(decimal("0.5")).to_double(), std::acos(0.5), 1e-12);
        check_near(atan(decimal(1)).to_double(), std::atan(1.0), 1e-12);
        check_near(atan2(decimal(1), decimal(1)).to_double(), std::atan2(1.0, 1.0), 1e-12);
        CHECK(asin(decimal(1)) != decimal::positive_infinity());
        // 负数分支：acos(x) = π/2 + asin(|x|)。
        check_near(acos(decimal("-0.5")).to_double(), 2.0943951023931953, 1e-12);
        check_near(acos(decimal(-1)).to_double(), 3.141592653589793, 1e-12);
        CHECK(atan(decimal::positive_infinity()).to_double()
              == doctest::Approx(std::acos(-1.0) / 2.0).epsilon(1e-12));
        CHECK_THROWS_AS(asin(decimal("1.1")), std::domain_error);
        CHECK_THROWS_AS(acos(decimal("-1.1")), std::domain_error);
        CHECK_THROWS_AS(atan2(decimal(0), decimal(0)), std::domain_error);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 双曲函数、余数和 hypot") {
    SUBCASE("双曲函数") {
        check_near(sinh(decimal(1)).to_double(), std::sinh(1.0), 1e-12);
        check_near(cosh(decimal(1)).to_double(), std::cosh(1.0), 1e-12);
        check_near(tanh(decimal(1)).to_double(), std::tanh(1.0), 1e-12);
        check_near(asinh(decimal(1)).to_double(), std::asinh(1.0), 1e-12);
        check_near(acosh(decimal(2)).to_double(), std::acosh(2.0), 1e-12);
        check_near(atanh(decimal("0.5")).to_double(), std::atanh(0.5), 1e-12);
        CHECK_THROWS_AS(acosh(decimal("0.5")), std::domain_error);
        CHECK_THROWS_AS(atanh(decimal(1)), std::domain_error);
    }

    SUBCASE("fmod remainder hypot") {
        CHECK(fmod(decimal(7), decimal(3)) == decimal(1));
        CHECK(fmod(decimal(-7), decimal(3)) == decimal(-1));
        CHECK(remainder(decimal(8), decimal(3)) == decimal(-1));
        CHECK(hypot(decimal(3), decimal(4)) == decimal(5));
        CHECK(hypot(decimal::positive_infinity(), decimal(1)).is_positive_infinity());
        CHECK(fmod(decimal(1), decimal(0)).is_nan());
        CHECK(remainder(decimal(1), decimal(0)).is_nan());
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: big_math 命名空间转发") {
    const decimal x("1.23456789");
    const decimal y("2.34567891");

    CHECK(big_math::pow(x, decimal(2)) == pow(x, decimal(2)));
    CHECK(big_math::sqrt(x) == sqrt(x));
    CHECK(big_math::cbrt(x) == cbrt(x));
    CHECK(big_math::exp(x) == exp(x));
    CHECK(big_math::log(x) == log(x));
    CHECK(big_math::log2(x) == log2(x));
    CHECK(big_math::log10(x) == log10(x));
    CHECK(big_math::log1p(decimal("0.1")) == log1p(decimal("0.1")));
    CHECK(big_math::abs(-x) == abs(-x));
    CHECK(big_math::fabs(-x) == fabs(-x));
    CHECK(big_math::floor(x) == floor(x));
    CHECK(big_math::ceil(x) == ceil(x));
    CHECK(big_math::trunc(x) == trunc(x));
    CHECK(big_math::round(x) == round(x));
    CHECK(big_math::fmod(decimal(7), decimal(3)) == fmod(decimal(7), decimal(3)));
    CHECK(big_math::remainder(decimal(8), decimal(3)) == remainder(decimal(8), decimal(3)));
    CHECK(big_math::hypot(x, y) == hypot(x, y));
    CHECK(big_math::sin(x) == sin(x));
    CHECK(big_math::cos(x) == cos(x));
    CHECK(big_math::tan(x) == tan(x));
    CHECK(big_math::asin(decimal("0.5")) == asin(decimal("0.5")));
    CHECK(big_math::acos(decimal("0.5")) == acos(decimal("0.5")));
    CHECK(big_math::atan(x) == atan(x));
    CHECK(big_math::atan2(y, x) == atan2(y, x));
    CHECK(big_math::sinh(x) == sinh(x));
    CHECK(big_math::cosh(x) == cosh(x));
    CHECK(big_math::tanh(x) == tanh(x));
    CHECK(big_math::asinh(x) == asinh(x));
    CHECK(big_math::acosh(decimal(2)) == acosh(decimal(2)));
    CHECK(big_math::atanh(decimal("0.5")) == atanh(decimal("0.5")));
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 配置限制和异常类型") {
    SUBCASE("divide precision 非法和过大") {
        CHECK_THROWS_AS(decimal(1).divide(decimal(3), 0), std::invalid_argument);
        CHECK_THROWS_AS(decimal(1).divide(decimal(3), -1), std::invalid_argument);

        decimal::get_config().max_output_chars = 10;
        CHECK_THROWS_AS(decimal(1).divide(decimal(3), 11), std::length_error);
        CHECK_THROWS_AS(decimal("12345678901").divide(decimal(1), 1), std::length_error);
    }

    SUBCASE("align_limit 限制加法、比较和 gcd") {
        decimal::get_config().align_limit = 5;
        CHECK_THROWS_AS(decimal("1000000") + decimal(1), std::length_error);
        CHECK_THROWS_AS(decimal("1234567") < decimal("123456e1"), std::length_error);
        CHECK_THROWS_AS(decimal("1000000").gcd(decimal(1)), std::length_error);
        CHECK_THROWS_AS(decimal("1000000").lcm(decimal(1)), std::length_error);
    }

    SUBCASE("max_output_chars 限制输出、乘法和 to_integer") {
        decimal::get_config().max_output_chars = 10;
        CHECK_THROWS_AS(decimal("1e10").to_string(), std::length_error);
        CHECK_THROWS_AS(decimal("123456") * decimal("123456"), std::length_error);
        CHECK_THROWS_AS(decimal("1e10").to_integer(), std::length_error);
    }

    SUBCASE("异常消息关键片段") {
        CHECK(throws_with_fragment<std::invalid_argument>(
            [] { decimal("1e"); }, "指数"));
        CHECK(throws_with_fragment<std::domain_error>(
            [] { (void)sqrt(decimal(-1)); }, "负数"));
        CHECK(throws_with_fragment<std::overflow_error>(
            [] { (void)decimal::nan().to_int(); }, "非有限值"));
        CHECK(throws_with_fragment<std::length_error>(
            [] {
                decimal::get_config().align_limit = 3;
                decimal("100000") + decimal(1);
            }, "align_limit"));
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "decimal: 小数据多线程乘法配置") {
    decimal::get_config().mul_thread_threshold = 1;
    decimal::get_config().max_threads = 2;

    const decimal a("1e30");
    const decimal b("1e30");
    const decimal expected("1e60");
    CHECK(a * b == expected);
}
