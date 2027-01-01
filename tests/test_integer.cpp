#include "doctest/doctest.h"
#include "integer.hpp"
#include "decimal.hpp"

#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>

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

} // namespace

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 构造、拷贝、移动与交换") {
    SUBCASE("默认构造和 int64 构造") {
        integer zero;
        CHECK(zero.is_zero());
        CHECK(zero.is_finite());
        CHECK(!zero);
        CHECK(zero.to_string() == "0");

        integer positive(1234567890123LL);
        integer negative(-9876543210987LL);
        CHECK(positive.to_string() == "1234567890123");
        CHECK(negative.to_string() == "-9876543210987");
        CHECK(positive.is_positive_infinity() == false);
        CHECK(negative.is_negative());
        CHECK(!positive.is_negative());

        CHECK(integer(std::numeric_limits<std::int64_t>::max()).to_string()
              == "9223372036854775807");
        CHECK(integer(std::numeric_limits<std::int64_t>::min()).to_string()
              == "-9223372036854775808");
    }

    SUBCASE("其他内建整型构造") {
        CHECK(integer(true) == 1);
        CHECK(integer(false) == 0);
        CHECK(integer(static_cast<char>('A')) == 65);
        CHECK(integer(static_cast<short>(-12)) == -12);
        CHECK(integer(static_cast<unsigned short>(65535)) == 65535);
        CHECK(integer(123u) == 123);
        CHECK(integer(-123) == -123);
        CHECK(integer(1234567890123LL) == 1234567890123LL);
        CHECK(integer(1234567890123ULL) == 1234567890123ULL);
        CHECK(integer(static_cast<unsigned long>(4294967295UL)) == 4294967295ULL);
        CHECK(integer(static_cast<long long>(-4294967296LL)) == -4294967296LL);
    }

    SUBCASE("字符串构造") {
        CHECK(integer("0").to_string() == "0");
        CHECK(integer("000123").to_string() == "123");
        CHECK(integer("+456").to_string() == "456");
        CHECK(integer("-789").to_string() == "-789");
        CHECK(integer("123456789012345678901234567890").to_string()
              == "123456789012345678901234567890");
        CHECK(integer("+INFINITY").is_positive_infinity());
        CHECK(integer("-Infinity").is_negative_infinity());
        CHECK(integer("INFINITY").is_unsigned_infinity());
        CHECK(integer("infinity").is_unsigned_infinity());
        CHECK(integer("NaN").is_nan());
        CHECK(integer("-NAN").is_nan());
        CHECK(integer("1.23E2").to_string() == "123");
        CHECK(integer("12.30E1").to_string() == "123");
    }

    SUBCASE("拷贝、移动和 swap") {
        integer original(42);
        integer copied(original);
        integer assigned;
        assigned = original;
        CHECK(copied == original);
        CHECK(assigned == original);

        integer moved(std::move(copied));
        CHECK(moved == 42);

        integer move_assigned;
        move_assigned = std::move(assigned);
        CHECK(move_assigned == 42);

        integer a(1);
        integer b(-2);
        a.swap(b);
        CHECK(a == -2);
        CHECK(b == 1);
        using std::swap;
        swap(a, b);
        CHECK(a == 1);
        CHECK(b == -2);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 特殊值工厂与谓词") {
    SUBCASE("工厂和类别") {
        const integer positive = integer::positive_infinity();
        const integer negative = integer::negative_infinity();
        const integer unsigned_inf = integer::unsigned_infinity();
        const integer nan = integer::nan();
        const integer infinity_one = integer::infinity(1);
        const integer infinity_minus = integer::infinity(-1);
        const integer infinity_zero = integer::infinity(0);

        CHECK(infinity_one.is_positive_infinity());
        CHECK(infinity_minus.is_negative_infinity());
        CHECK(infinity_zero.is_positive_infinity());
        CHECK(positive.is_infinite());
        CHECK(negative.is_infinite());
        CHECK(unsigned_inf.is_infinite());
        CHECK(!positive.is_finite());
        CHECK(!negative.is_finite());
        CHECK(!unsigned_inf.is_finite());
        CHECK(!nan.is_finite());
        CHECK(!nan.is_infinite());
        CHECK(nan.is_nan());
        CHECK(!positive.is_nan());
        CHECK(unsigned_inf.is_unsigned_infinity());
        CHECK(!positive.is_unsigned_infinity());
        CHECK(!negative.is_positive_infinity());
    }

    SUBCASE("特殊值字符串") {
        CHECK(integer::positive_infinity().to_string() == "+Infinity");
        CHECK(integer::negative_infinity().to_string() == "-Infinity");
        CHECK(integer::unsigned_infinity().to_string() == "Infinity");
        CHECK(integer::nan().to_string() == "NaN");
        CHECK(integer::positive_infinity().to_scientific_string() == "+Infinity");
        CHECK(integer::negative_infinity().to_scientific_string() == "-Infinity");
        CHECK(integer::unsigned_infinity().to_scientific_string() == "Infinity");
        CHECK(integer::nan().to_scientific_string() == "NaN");
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 状态查询、位长度和哈希") {
    SUBCASE("零、符号、奇偶和 bool") {
        CHECK(integer(0).is_zero());
        CHECK(!integer(1).is_zero());
        CHECK(!integer(1).is_negative());
        CHECK(integer(-1).is_negative());
        CHECK(integer(2).is_even());
        CHECK(!integer(2).is_odd());
        CHECK(integer(3).is_odd());
        CHECK(!integer(3).is_even());
        CHECK(!integer(0));
        CHECK(integer(-1));
        CHECK(integer::negative_infinity().is_negative());
        CHECK(!integer::positive_infinity().is_negative());
    }

    SUBCASE("非有限值奇偶性抛 domain_error") {
        CHECK_THROWS_AS(integer::nan().is_even(), std::domain_error);
        CHECK_THROWS_AS(integer::positive_infinity().is_odd(), std::domain_error);
        CHECK_THROWS_AS(integer::negative_infinity().is_even(), std::domain_error);
        CHECK_THROWS_AS(integer::unsigned_infinity().is_odd(), std::domain_error);
    }

    SUBCASE("bit_length") {
        CHECK(integer(0).bit_length() == 0);
        CHECK(integer(1).bit_length() == 1);
        CHECK(integer(2).bit_length() == 2);
        CHECK(integer(2147483647LL).bit_length() == 31);
        CHECK(integer(2147483648LL).bit_length() == 32);
        CHECK(integer(4294967296LL).bit_length() == 33);
        CHECK(integer::nan().bit_length() == 0);
        CHECK(integer::positive_infinity().bit_length() == 0);
    }

    SUBCASE("hash 与 std::hash") {
        const integer a(123456789);
        const integer b(123456789);
        const integer c(123456790);
        CHECK(a.hash() == b.hash());
        CHECK(std::hash<integer>{}(a) == a.hash());
        CHECK(a.hash() != c.hash());
        CHECK_NOTHROW((void)integer::nan().hash());
        CHECK_NOTHROW((void)integer::unsigned_infinity().hash());
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 十进制和科学计数法输出") {
    SUBCASE("普通整数和零") {
        CHECK(integer(0).to_string() == "0");
        CHECK(integer(42).to_string() == "42");
        CHECK(integer(-42).to_string() == "-42");
        CHECK(integer("123456789012345678901234567890").to_string()
              == "123456789012345678901234567890");
    }

    SUBCASE("科学计数法") {
        CHECK(integer(0).to_scientific_string() == "0E+0");
        CHECK(integer(12345).to_scientific_string() == "1.2345E+4");
        CHECK(integer(1000).to_scientific_string() == "1E+3");
        CHECK(integer(-12345).to_scientific_string() == "-1.2345E+4");
        CHECK(integer("1000000000000").to_scientific_string() == "1E+12");
        CHECK(integer("120000").to_scientific_string() == "1.2E+5");

        const integer parsed("1.2345E4");
        CHECK(parsed.to_scientific_string() == "1.2345E+4");
        CHECK(integer("1E3").to_scientific_string() == "1E+3");
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 一元、自增和复合赋值") {
    SUBCASE("一元运算") {
        const integer a(5);
        CHECK(+a == 5);
        CHECK(-a == -5);
        CHECK(-integer(-5) == 5);
        CHECK((-integer::positive_infinity()).is_negative_infinity());
        CHECK((-integer::negative_infinity()).is_positive_infinity());
        CHECK((-integer::unsigned_infinity()).is_unsigned_infinity());
        CHECK((-integer::nan()).is_nan());
    }

    SUBCASE("前后置增减") {
        integer a(5);
        CHECK(++a == 6);
        CHECK(a == 6);
        CHECK(a++ == 6);
        CHECK(a == 7);
        CHECK(--a == 6);
        CHECK(a-- == 6);
        CHECK(a == 5);
    }

    SUBCASE("复合算术赋值") {
        integer a(10);
        CHECK((a += integer(3)) == 13);
        CHECK(a == 13);
        CHECK((a -= integer(5)) == 8);
        CHECK(a == 8);
        CHECK((a *= integer(4)) == 32);
        CHECK(a == 32);
        CHECK((a /= integer(7)) == 4);
        CHECK(a == 4);
        CHECK((a %= integer(3)) == 1);
        CHECK(a == 1);

        integer self(7);
        self += self;
        CHECK(self == 14);
        self *= self;
        CHECK(self == 196);
    }

    SUBCASE("负数除法和取余符号") {
        CHECK(integer(-7) / integer(3) == -2);
        CHECK(integer(7) / integer(-3) == -2);
        CHECK(integer(-7) % integer(3) == -1);
        CHECK(integer(7) % integer(-3) == 1);
        CHECK(integer(-7) % integer(-3) == -1);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 二元算术和特殊值运算") {
    SUBCASE("二元四则和取余") {
        CHECK(integer(12) + integer(3) == 15);
        CHECK(integer(12) - integer(3) == 9);
        CHECK(integer(12) * integer(3) == 36);
        CHECK(integer(12) / integer(3) == 4);
        CHECK(integer(13) % integer(3) == 1);
        CHECK(integer(-12) + integer(5) == -7);
        CHECK(integer(-12) - integer(-5) == -7);
        CHECK(integer(-12) * integer(5) == -60);
    }

    SUBCASE("除零、零除和 NaN") {
        const integer nonzero(7);
        CHECK((nonzero / integer(0)).is_unsigned_infinity());
        CHECK((integer(-7) / integer(0)).is_unsigned_infinity());
        CHECK((integer(0) / integer(0)).is_nan());
        CHECK((integer(7) % integer(0)).is_nan());
        CHECK((integer(7) + integer::nan()).is_nan());
        CHECK((integer::nan() * integer(2)).is_nan());
    }

    SUBCASE("无穷运算") {
        CHECK((integer::positive_infinity() + integer(1)).is_positive_infinity());
        CHECK((integer(1) - integer::positive_infinity()).is_negative_infinity());
        CHECK((integer::positive_infinity() - integer::positive_infinity()).is_nan());
        CHECK((integer::positive_infinity() * integer(0)).is_nan());
        CHECK((integer::positive_infinity() * integer(-2)).is_negative_infinity());
        CHECK((integer::unsigned_infinity() + integer::positive_infinity()).is_nan());
        CHECK((integer::unsigned_infinity() * integer(2)).is_unsigned_infinity());
        CHECK((integer::positive_infinity() / integer(0)).is_positive_infinity());
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 比较和混合内建整型") {
    SUBCASE("integer 之间比较") {
        CHECK(integer(1) == integer(1));
        CHECK(integer(1) != integer(2));
        CHECK(integer(1) < integer(2));
        CHECK(integer(2) <= integer(2));
        CHECK(integer(3) > integer(2));
        CHECK(integer(3) >= integer(3));
        CHECK((integer(1) <=> integer(2)) == std::partial_ordering::less);
        CHECK((integer(2) <=> integer(2)) == std::partial_ordering::equivalent);
        CHECK((integer(3) <=> integer(2)) == std::partial_ordering::greater);
        CHECK((integer::nan() <=> integer(1)) == std::partial_ordering::unordered);
    }

    SUBCASE("与内建整型混合比较") {
        const integer value(42);
        CHECK(value == 42);
        CHECK(42 == value);
        CHECK(value != 43);
        CHECK(43 != value);
        CHECK(value > 41);
        CHECK(41 < value);
        CHECK(value <= 42);
        CHECK(42 >= value);
        CHECK((value <=> 42LL) == std::partial_ordering::equivalent);
        CHECK((42U <=> value) == std::partial_ordering::equivalent);
        CHECK((value <=> static_cast<short>(43)) == std::partial_ordering::less);
        CHECK((static_cast<unsigned long long>(41) <=> value)
              == std::partial_ordering::less);
    }

    SUBCASE("混合算术") {
        const integer value(10);
        CHECK(value + 5 == 15);
        CHECK(5 + value == 15);
        CHECK(value - 3 == 7);
        CHECK(20 - value == 10);
        CHECK(value * 3 == 30);
        CHECK(3 * value == 30);
        CHECK(value / 2 == 5);
        CHECK(100 / value == 10);
        CHECK(value % 3 == 1);
        CHECK(11 % value == 1);
        CHECK(value + 5ULL == 15);
        CHECK(5LL + value == 15);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 流输入输出") {
    SUBCASE("输出") {
        std::ostringstream out;
        out << integer(-12345);
        CHECK(out.str() == "-12345");
        out << ' ' << integer::nan();
        CHECK(out.str() == "-12345 NaN");
    }

    SUBCASE("合法输入") {
        std::istringstream in(" -456 789 ");
        integer a;
        integer b;
        in >> a >> b;
        CHECK(a == -456);
        CHECK(b == 789);
        CHECK(!in.fail());
    }

    SUBCASE("非法输入置 failbit 且不覆盖原值") {
        const std::string invalid_tokens[] = {
            "abc", "-", "+", "12a", "1e", "1e+", "1e2x", "1e-1",
            "1.23E1", "1e999999999999999999999"
        };
        for (const auto& token : invalid_tokens) {
            std::istringstream in(token);
            integer value(99);
            in >> value;
            CHECK(in.fail());
            CHECK(value == 99);
        }
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: abs pow gcd lcm") {
    SUBCASE("abs") {
        CHECK(integer(-123).abs() == 123);
        CHECK(integer(123).abs() == 123);
        CHECK(integer(0).abs() == 0);
        CHECK(integer::positive_infinity().abs().is_positive_infinity());
        CHECK(integer::negative_infinity().abs().is_positive_infinity());
        CHECK(integer::unsigned_infinity().abs().is_unsigned_infinity());
        CHECK(integer::nan().abs().is_nan());
    }

    SUBCASE("pow") {
        CHECK(integer(2).pow(0) == 1);
        CHECK(integer(2).pow(10) == 1024);
        CHECK(integer(-2).pow(3) == -8);
        CHECK(integer(-2).pow(2) == 4);
        CHECK(integer(2).pow(-3) == 0);
        CHECK(integer(-1).pow(-3) == -1);
        CHECK(integer::positive_infinity().pow(2).is_positive_infinity());
        CHECK(integer::negative_infinity().pow(3).is_negative_infinity());
        CHECK(integer::negative_infinity().pow(2).is_positive_infinity());
        CHECK(integer::unsigned_infinity().pow(2).is_unsigned_infinity());
        CHECK(integer::nan().pow(2).is_nan());
        CHECK_THROWS_AS(integer(0).pow(-1), std::invalid_argument);
    }

    SUBCASE("gcd 和 lcm") {
        CHECK(integer(12).gcd(integer(18)) == 6);
        CHECK(integer(-12).gcd(integer(18)) == 6);
        CHECK(integer(0).gcd(integer(18)) == 18);
        CHECK(integer(12).lcm(integer(18)) == 36);
        CHECK(integer(0).lcm(integer(18)) == 0);
        CHECK(integer(12).lcm(integer(-18)) == 36);
        CHECK(integer::nan().gcd(integer(2)).is_nan());
        CHECK(integer(2).lcm(integer::positive_infinity()).is_positive_infinity());
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 内建类型转换") {
    SUBCASE("整数转换成功") {
        CHECK(integer(123).to_int() == 123);
        CHECK(integer(123).to_uint() == 123u);
        CHECK(integer(123).to_long() == 123L);
        CHECK(integer(123).to_ulong() == 123UL);
        CHECK(integer(123).to_long_long() == 123LL);
        CHECK(integer(123).to_int64() == 123LL);

        CHECK(integer(std::to_string(std::numeric_limits<int>::max())).to_int()
              == std::numeric_limits<int>::max());
        CHECK(integer(std::to_string(std::numeric_limits<int>::min())).to_int()
              == std::numeric_limits<int>::min());
        CHECK(integer(std::to_string(std::numeric_limits<unsigned int>::max())).to_uint()
              == std::numeric_limits<unsigned int>::max());
        CHECK(integer(std::to_string(std::numeric_limits<long>::max())).to_long()
              == std::numeric_limits<long>::max());
        CHECK(integer(std::to_string(std::numeric_limits<unsigned long>::max())).to_ulong()
              == std::numeric_limits<unsigned long>::max());
        CHECK(integer(std::to_string(std::numeric_limits<long long>::max())).to_long_long()
              == std::numeric_limits<long long>::max());
        CHECK(integer(std::to_string(std::numeric_limits<long long>::min())).to_int64()
              == std::numeric_limits<long long>::min());
    }

    SUBCASE("整数转换溢出和负数转无符号") {
        CHECK_THROWS_AS(integer("2147483648").to_int(), std::overflow_error);
        CHECK_THROWS_AS(integer("-2147483649").to_int(), std::overflow_error);
        CHECK_THROWS_AS(integer("4294967296").to_uint(), std::overflow_error);
        CHECK_THROWS_AS(integer("9223372036854775808").to_int64(), std::overflow_error);
        CHECK_THROWS_AS(integer("-9223372036854775809").to_int64(), std::overflow_error);
        CHECK_THROWS_AS(integer(-1).to_uint(), std::overflow_error);
        CHECK_THROWS_AS(integer(-1).to_ulong(), std::overflow_error);
        CHECK(integer(-1).to_long_long() == -1);
        CHECK(integer(-1).to_int64() == -1);
    }

    SUBCASE("非有限值转换") {
        for (const integer& value : {
                 integer::positive_infinity(), integer::negative_infinity(),
                 integer::unsigned_infinity(), integer::nan()}) {
            CHECK_THROWS_AS(value.to_int(), std::overflow_error);
            CHECK_THROWS_AS(value.to_uint(), std::overflow_error);
            CHECK_THROWS_AS(value.to_long(), std::overflow_error);
            CHECK_THROWS_AS(value.to_ulong(), std::overflow_error);
            CHECK_THROWS_AS(value.to_long_long(), std::overflow_error);
            CHECK_THROWS_AS(value.to_int64(), std::overflow_error);
            CHECK_THROWS_AS(value.to_double(), std::overflow_error);
            CHECK_THROWS_AS(value.to_long_double(), std::overflow_error);
        }
    }

    SUBCASE("浮点转换") {
        CHECK(integer(0).to_double() == doctest::Approx(0.0));
        CHECK(integer(123456).to_double() == doctest::Approx(123456.0));
        CHECK(integer(-123456).to_long_double() == doctest::Approx(-123456.0L));

        const std::string huge_double = "1" + std::string(400, '0');
        CHECK_THROWS_AS(integer(huge_double).to_double(), std::overflow_error);

        const int ld_digits = std::numeric_limits<long double>::max_exponent10 + 2;
        const std::string huge_long_double = "1" + std::string(static_cast<std::size_t>(ld_digits), '0');
        CHECK_THROWS_AS(integer(huge_long_double).to_long_double(), std::overflow_error);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 自由函数与 big_math 转发") {
    SUBCASE("ADL 自由函数") {
        CHECK(sqrt(integer(16)) == 4);
        CHECK(sqrt(integer(15)) == 3);
        CHECK(abs(integer(-7)) == 7);
        CHECK(fabs(integer(-7)) == 7);
        CHECK(gcd(integer(12), integer(18)) == 6);
        CHECK(lcm(integer(12), integer(18)) == 36);
        CHECK(pow(integer(2), integer(10)) == 1024);
        CHECK(pow(integer(2), integer("9223372036854775808")).is_positive_infinity());
        CHECK(pow(integer(2), integer(-1)) == 0);
        CHECK_THROWS_AS(sqrt(integer(-1)), std::domain_error);
        CHECK(sqrt(integer::nan()).is_nan());
        CHECK(sqrt(integer::negative_infinity()).is_positive_infinity());
        CHECK(sqrt(integer::unsigned_infinity()).is_unsigned_infinity());
    }

    SUBCASE("big_math 命名空间转发") {
        CHECK(big_math::sqrt(integer(25)) == 5);
        CHECK(big_math::abs(integer(-8)) == 8);
        CHECK(big_math::fabs(integer(-8)) == 8);
        CHECK(big_math::gcd(integer(8), integer(12)) == 4);
        CHECK(big_math::lcm(integer(8), integer(12)) == 24);
        CHECK(big_math::pow(integer(3), integer(3)) == 27);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 解析与计算异常") {
    SUBCASE("invalid_argument") {
        CHECK_THROWS_AS(integer(""), std::invalid_argument);
        CHECK_THROWS_AS(integer("+"), std::invalid_argument);
        CHECK_THROWS_AS(integer("-"), std::invalid_argument);
        CHECK_THROWS_AS(integer("12x"), std::invalid_argument);
        CHECK_THROWS_AS(integer("1e"), std::invalid_argument);
        CHECK_THROWS_AS(integer("1e+"), std::invalid_argument);
        CHECK_THROWS_AS(integer("1e2x"), std::invalid_argument);
        CHECK_THROWS_AS(integer("1e-1"), std::invalid_argument);
        CHECK_THROWS_AS(integer("1.23E1"), std::invalid_argument);
        CHECK(throws_with_fragment<std::invalid_argument>(
            [] { integer("1e-1"); }, "不能为负"));
    }

    SUBCASE("domain_error") {
        CHECK_THROWS_AS(sqrt(integer(-4)), std::domain_error);
        CHECK_THROWS_AS(integer::nan().is_even(), std::domain_error);
    }

    SUBCASE("overflow_error") {
        CHECK_THROWS_AS(integer("9223372036854775808").to_int64(), std::overflow_error);
        CHECK_THROWS_AS(integer("1e999999999999999999999"), std::overflow_error);
        CHECK_THROWS_AS(integer::positive_infinity().to_int(), std::overflow_error);
    }

    SUBCASE("length_error") {
        CHECK_THROWS_AS(integer("1e1000001"), std::length_error);
    }

    SUBCASE("除零是刻意的特殊值而非异常") {
        CHECK((integer(1) / integer(0)).is_unsigned_infinity());
        CHECK((integer(0) / integer(0)).is_nan());
        CHECK_THROWS_AS(integer(0).pow(-1), std::invalid_argument);
    }
}

TEST_CASE_FIXTURE(GlobalConfigFixture, "integer: 小数据多线程乘法配置") {
    integer::get_config().mul_thread_threshold = 1;
    integer::get_config().max_threads = 2;

    const integer a("1e30");
    const integer b("1e30");
    const integer expected("1e60");
    CHECK(a * b == expected);
}
