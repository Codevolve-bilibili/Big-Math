// decimal.cpp —— decimal 非模板成员与数学自由函数的统一定义
#include "decimal.hpp"

#include <sstream>
#include <cassert>

// ---------------- 构造 / 交换 ----------------
void decimal::swap(decimal& other) noexcept {
    using std::swap;
    swap(kind_, other.kind_);
    swap(neg_, other.neg_);
    swap(mag_, other.mag_);
    swap(exp_, other.exp_);
}

decimal::decimal(const long long v) {
    if (v == 0) return;
    if (v < 0) {
        neg_ = true;
        assign_unsigned(0ULL - static_cast<unsigned long long>(v));
    } else {
        assign_unsigned(static_cast<unsigned long long>(v));
    }
    normalize();   // 保证与字符串解析等价的唯一表示
}

decimal::decimal(const unsigned long long v) {
    if (v == 0) return;
    assign_unsigned(v);
    normalize();   // 同上
}

decimal::decimal(const std::string& s) { *this = from_string(s); }
decimal::decimal(const char* s) : decimal(std::string(s)) {}

decimal::decimal(const float v) {
    if (std::isnan(v)) { kind_ = kind::nan; return; }
    if (std::isinf(v)) {
        kind_ = (v < 0) ? kind::negative_infinity : kind::positive_infinity;
        return;
    }
    char buf[32];
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v,
                                         std::chars_format::general,
                                         std::numeric_limits<float>::max_digits10);
    if (ec != std::errc())
        throw std::runtime_error("decimal::decimal: float 格式化失败");
    *this = from_string(std::string(buf, ptr));
}

decimal::decimal(const double v) {
    if (std::isnan(v)) { kind_ = kind::nan; return; }
    if (std::isinf(v)) {
        kind_ = (v < 0) ? kind::negative_infinity : kind::positive_infinity;
        return;
    }
    char buf[64];
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v,
                                         std::chars_format::general,
                                         std::numeric_limits<double>::max_digits10);
    if (ec != std::errc())
        throw std::runtime_error("decimal::decimal: double 格式化失败");
    *this = from_string(std::string(buf, ptr));
}

decimal::decimal(const long double v) {
    if (std::isnan(v)) { kind_ = kind::nan; return; }
    if (std::isinf(v)) {
        kind_ = (v < 0) ? kind::negative_infinity : kind::positive_infinity;
        return;
    }
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss.precision(std::numeric_limits<long double>::max_digits10);
    oss << v;
    *this = from_string(oss.str());
}

decimal::decimal(const integer& v) {
    if (v.is_nan())              { kind_ = kind::nan; return; }
    if (v.is_positive_infinity()) { kind_ = kind::positive_infinity; return; }
    if (v.is_negative_infinity()) { kind_ = kind::negative_infinity; return; }
    if (v.is_unsigned_infinity()) { kind_ = kind::infinity; return; }
    *this = from_string(v.to_string());
}

// ---------------- 特殊值工厂 ----------------
decimal decimal::infinity(const int sign) noexcept {
    decimal r;
    r.kind_ = (sign < 0) ? kind::negative_infinity : kind::positive_infinity;
    return r;
}
decimal decimal::positive_infinity() noexcept {
    decimal r; r.kind_ = kind::positive_infinity; return r;
}
decimal decimal::negative_infinity() noexcept {
    decimal r; r.kind_ = kind::negative_infinity; return r;
}
decimal decimal::unsigned_infinity() noexcept {
    decimal r; r.kind_ = kind::infinity; return r;
}
decimal decimal::nan() noexcept {
    decimal r; r.kind_ = kind::nan; return r;
}

// ---------------- 观察 ----------------
bool decimal::is_finite() const noexcept { return kind_ == kind::finite; }
bool decimal::is_infinite() const noexcept {
    return kind_ == kind::positive_infinity || kind_ == kind::negative_infinity
        || kind_ == kind::infinity;
}
bool decimal::is_nan() const noexcept { return kind_ == kind::nan; }
bool decimal::is_positive_infinity() const noexcept { return kind_ == kind::positive_infinity; }
bool decimal::is_negative_infinity() const noexcept { return kind_ == kind::negative_infinity; }
bool decimal::is_unsigned_infinity() const noexcept { return kind_ == kind::infinity; }

std::size_t decimal::hash() const noexcept {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const std::uint64_t x) {
        h ^= x;
        h *= 1099511628211ull;
        };
    mix(static_cast<std::uint64_t>(kind_));
    mix(neg_);
    mix(static_cast<std::uint64_t>(exp_));
    mix(mag_.size());
    for (const auto limb : mag_) mix(limb);
    return h;
}

// ---------------- 复合赋值 ----------------
decimal& decimal::operator+=(const decimal& o) { *this = *this + o; return *this; }
decimal& decimal::operator-=(const decimal& o) { *this = *this - o; return *this; }
decimal& decimal::operator*=(const decimal& o) { *this = *this * o; return *this; }
decimal& decimal::operator/=(const decimal& o) { *this = *this / o; return *this; }

// ---------------- 运算 ----------------
decimal decimal::operator+(const decimal& o) const {
    if (is_nan() || o.is_nan()) return nan();
    if (is_infinite() || o.is_infinite()) {
        // 无穷参与加法时一律保留符号：单个无穷即结果本身（有限值 + (-∞) = -∞），
        // 同类无穷相加不变；异类无穷（含无符号与 ±∞）相加为 NaN。
        if (is_infinite() && o.is_infinite()) {
            if (kind_ == o.kind_) return *this;
            return nan();
        }
        return is_infinite() ? *this : o;
    }

    if (mag_.empty()) return o;
    if (o.mag_.empty()) return *this;

    const i64 e = std::min(exp_, o.exp_);
    const i64 a_align = sat_add(dec_digits(mag_), sat_sub(exp_, e));
    if (const i64 b_align = sat_add(dec_digits(o.mag_), sat_sub(o.exp_, e)); std::max(a_align, b_align) > get_config().align_limit)
        throw std::length_error("decimal::operator+: 对齐展开超过 align_limit");

    limb_vec am, bm;
    if (exp_ >= o.exp_) {
        am = mul_pow10(mag_, exp_ - e);
        bm = o.mag_;
    } else {
        am = mag_;
        bm = mul_pow10(o.mag_, o.exp_ - e);
    }

    decimal r;
    r.exp_ = e;
    if (neg_ == o.neg_) {
        r.mag_ = add_mag(am, bm);
        r.neg_ = neg_;
    } else {
        const int c = cmp_mag(am, bm);
        if (c == 0) return {};
        if (c > 0) { r.mag_ = sub_mag(am, bm); r.neg_ = neg_; } else { r.mag_ = sub_mag(bm, am); r.neg_ = o.neg_; }
    }
    r.normalize();
    return r;
}

// ---------------- 一元运算 ----------------
decimal decimal::operator+() const { return *this; }

decimal decimal::operator-() const {
    if (is_nan()) return *this;
    if (is_infinite()) {
        decimal r = *this;
        if (kind_ == kind::infinity) return r;
        r.kind_ = (kind_ == kind::positive_infinity)
            ? kind::negative_infinity : kind::positive_infinity;
        return r;
    }
    decimal r = *this;
    if (!r.mag_.empty()) r.neg_ = !r.neg_;
    return r;
}

decimal decimal::operator-(const decimal& o) const {
    if (is_nan() || o.is_nan()) return nan();
    if (is_infinite() && o.is_infinite()) {
        if (kind_ == o.kind_) return nan();
        if (is_unsigned_infinity() || o.is_unsigned_infinity()) return nan();
        return *this;
    }
    if (o.is_infinite())
        return o.is_unsigned_infinity() ? unsigned_infinity() : -o;
    return *this + (-o);
}

decimal decimal::operator*(const decimal& o) const {
    if (is_nan() || o.is_nan()) return nan();
    const bool this_zero = is_finite() && mag_.empty();
    const bool o_zero = o.is_finite() && o.mag_.empty();
    if (is_infinite() || o.is_infinite()) {
        if (this_zero || o_zero) return nan();   // 无穷 × 0 → NaN
        // 无符号无穷没有符号可保留：参与乘法时结果仍是无符号无穷（刻意例外）。
        if (is_unsigned_infinity() || o.is_unsigned_infinity())
            return unsigned_infinity();
        const bool res_neg = is_negative() != o.is_negative();
        return res_neg ? negative_infinity() : positive_infinity();
    }

    if (mag_.empty() || o.mag_.empty()) return {};

    if (sat_add(dec_digits(mag_), dec_digits(o.mag_)) > get_config().max_output_chars)
        throw std::length_error("decimal::operator*: 乘法结果过大");

    decimal r;
    r.mag_ = mul_mag(mag_, o.mag_);
    r.exp_ = checked_add(exp_, o.exp_);
    r.neg_ = (neg_ != o.neg_);
    r.normalize();
    return r;
}

decimal decimal::operator/(const decimal& o) const {
    return divide(o, get_config().div_precision, get_config().rounding);
}

decimal decimal::divide(const decimal& o, i64 precision,
                        const rounding_mode mode) const {
    if (is_nan() || o.is_nan()) return nan();
    if (is_infinite() && o.is_infinite()) return nan();
    if (is_infinite()) {
        // 无符号无穷除以任何有限值（含 0）仍为无符号无穷。
        if (is_unsigned_infinity()) return unsigned_infinity();
        const bool res_neg = is_negative() != o.is_negative();
        return res_neg ? negative_infinity() : positive_infinity();
    }
    if (o.is_infinite()) return {};   // 有限值 / 无穷 → 0
    if (o.mag_.empty()) {
        // 【刻意例外】除以零产生的是「无符号无穷」，不属于 ±∞，也不保留被除数
        // 的符号：0 / 0 → NaN；有限非零值 / 0（无论正负）→ 无符号 Infinity。
        if (mag_.empty()) return nan();
        return unsigned_infinity();
    }
    if (mag_.empty()) return {};
    if (precision < 1)
        throw std::invalid_argument("decimal::divide: precision 必须 >= 1");
    if (precision > get_config().max_output_chars)
        throw std::length_error("decimal::divide: precision 过大");

    if (std::max(dec_digits(mag_), dec_digits(o.mag_)) > get_config().max_output_chars)
        throw std::length_error("decimal::divide: 除法操作数过大");

    const i64 n = std::max({ dec_digits(mag_), dec_digits(o.mag_), precision });

    limb_vec q0, rem;
    div_mod_mag(mag_, o.mag_, q0, rem);

    std::string s = to_digits(q0);
    if (s == "0") s.clear();
    i64 t = 0;
    i64 sig = static_cast<i64>(s.size());

    while (sig < n + 1 && !rem.empty()) {
        rem = mul_small(rem, 10);
        limb_vec d;
        div_mod_mag(rem, o.mag_, d, rem);
        const char c = static_cast<char>('0' + (d.empty() ? 0 : d[0]));
        ++t;
        if (sig > 0 || c != '0') {
            s.push_back(c);
            ++sig;
        }
    }

    assert(!s.empty() && "decimal::divide: quotient digits should not be empty");

    i64 exp_result = checked_sub(checked_sub(exp_, o.exp_), t);

    if (static_cast<i64>(s.size()) > n) {
        const i64 k = static_cast<i64>(s.size()) - n;
        const char guard = s[static_cast<size_t>(n)];
        bool round_up = false;
        switch (mode) {
            case rounding_mode::truncate:
                break;
            case rounding_mode::half_up:
                round_up = (guard >= '5');
                break;
            case rounding_mode::half_even:
                if (guard > '5') round_up = true;
                else if (guard == '5') {
                    bool any_tail = false;
                    for (size_t i = static_cast<size_t>(n) + 1; i < s.size(); ++i) {
                        if (s[i] != '0') { any_tail = true; break; }
                    }
                    if (any_tail) round_up = true;
                    else {
                        const int last = (n > 0) ? (s[static_cast<size_t>(n - 1)] - '0') : 0;
                        round_up = (last % 2 == 1);
                    }
                }
                break;
        }
        s.resize(static_cast<size_t>(n));
        if (round_up) {
            bool overflow = true;
            for (i64 i = n - 1; i >= 0; --i) {
                if (s[static_cast<size_t>(i)] < '9') {
                    s[static_cast<size_t>(i)] += 1;
                    overflow = false;
                    break;
                }
                s[static_cast<size_t>(i)] = '0';
            }
            if (overflow) {
                s.assign(static_cast<size_t>(n), '0');
                s[0] = '1';
                exp_result = checked_add(exp_result, 1);
            }
        }
        exp_result = checked_add(exp_result, k);
    }

    decimal r;
    r.mag_ = from_digits(s);
    r.exp_ = exp_result;
    r.neg_ = (neg_ != o.neg_);
    r.normalize();
    return r;
}

// ---------------- 比较 ----------------
[[nodiscard]] bool operator==(const decimal& a, const decimal& b) {
    if (a.is_nan() || b.is_nan()) return false;
    if (a.is_infinite() || b.is_infinite()) return a.kind_ == b.kind_;
    if (a.mag_.empty() || b.mag_.empty())
        return a.mag_.empty() && b.mag_.empty();
    if (a.neg_ != b.neg_) return false;
    return a.cmp_abs(b) == 0;
}

[[nodiscard]] std::partial_ordering operator<=>(const decimal& a, const decimal& b) {
    if (a.is_nan() || b.is_nan()) return std::partial_ordering::unordered;

    // 无符号无穷大于一切有限值，与正、负无穷之间两两无序（unordered）。
    if (a.is_infinite() && b.is_infinite()) {
        if (a.kind_ == b.kind_) return std::partial_ordering::equivalent;
        if (a.is_unsigned_infinity() || b.is_unsigned_infinity())
            return std::partial_ordering::unordered;
        return a.kind_ == decimal::kind::negative_infinity
            ? std::partial_ordering::less : std::partial_ordering::greater;
    }
    if (a.is_infinite())
        return a.kind_ == decimal::kind::negative_infinity
        ? std::partial_ordering::less : std::partial_ordering::greater;
    if (b.is_infinite())
        return (b.kind_ == decimal::kind::positive_infinity || b.is_unsigned_infinity())
        ? std::partial_ordering::less : std::partial_ordering::greater;

    if (a.mag_.empty() && b.mag_.empty()) return std::partial_ordering::equivalent;
    if (a.mag_.empty())
        return b.neg_ ? std::partial_ordering::greater : std::partial_ordering::less;
    if (b.mag_.empty())
        return a.neg_ ? std::partial_ordering::less : std::partial_ordering::greater;
    if (a.neg_ != b.neg_)
        return a.neg_ ? std::partial_ordering::less : std::partial_ordering::greater;

    const int c = a.cmp_abs(b);
    if (c == 0) return std::partial_ordering::equivalent;
    bool a_less = c < 0;
    if (a.neg_) a_less = !a_less;
    return a_less ? std::partial_ordering::less : std::partial_ordering::greater;
}

// ---------------- 查询 ----------------
bool decimal::is_zero() const noexcept {
    return kind_ == kind::finite && mag_.empty();
}
bool decimal::is_negative() const noexcept {
    if (kind_ == kind::negative_infinity) return true;
    if (kind_ == kind::positive_infinity || kind_ == kind::nan) return false;
    return neg_ && !mag_.empty();
}
bool decimal::is_even() const {
    if (!is_finite()) throw std::domain_error("decimal::is_even: 非有限值");
    if (exp_ < 0) throw std::domain_error("decimal::is_even: 不是整数");
    return mag_.empty() || exp_ > 0 || (mag_[0] % 2u) == 0;
}
bool decimal::is_odd() const {
    if (!is_finite()) throw std::domain_error("decimal::is_odd: 非有限值");
    if (exp_ < 0) throw std::domain_error("decimal::is_odd: 不是整数");
    return !mag_.empty() && exp_ == 0 && (mag_[0] % 2u) == 1;
}
decimal::operator bool() const noexcept { return !is_zero(); }
long long decimal::precision() const noexcept {
    if (kind_ != kind::finite) return 0;
    return dec_digits(mag_);
}
long long decimal::exponent() const noexcept {
    if (kind_ != kind::finite) return 0;
    return exp_;
}

std::string decimal::to_string() const {
    switch (kind_) {
        case kind::positive_infinity: return "+Infinity";
        case kind::negative_infinity: return "-Infinity";
        case kind::infinity:         return "Infinity";
        case kind::nan:              return "NaN";
        case kind::finite:           break;
    }
    if (mag_.empty()) return "0";

    const i64 dlen = dec_digits(mag_);
    const i64 limit = get_config().max_output_chars;

    i64 out_len;
    if (exp_ >= 0) {
        if (exp_ > limit)
            throw std::length_error("decimal::to_string: 结果过大");
        out_len = sat_add(dlen, exp_);
    } else {
        if (const i64 point = sat_add(dlen, exp_); point > 0) {
            out_len = sat_add(dlen, 1);
        } else {
            if (exp_ < 2 - limit)
                throw std::length_error("decimal::to_string: 结果过大");
            out_len = 2 - exp_;
        }
    }
    if (out_len > limit)
        throw std::length_error("decimal::to_string: 结果过大");

    const std::string d = to_digits(mag_);
    std::string out;
    out.reserve(static_cast<size_t>(out_len) + 2);
    if (neg_) out += '-';
    if (exp_ >= 0) {
        out += d;
        out.append(static_cast<size_t>(exp_), '0');
    } else {
        if (const i64 point = static_cast<i64>(d.size()) + exp_; point > 0) {
            out += d.substr(0, static_cast<size_t>(point));
            out += '.';
            out += d.substr(static_cast<size_t>(point));
        } else {
            out += "0.";
            out.append(static_cast<size_t>(-point), '0');
            out += d;
        }
    }
    return out;
}

std::string decimal::to_scientific_string() const {
    switch (kind_) {
        case kind::positive_infinity: return "+Infinity";
        case kind::negative_infinity: return "-Infinity";
        case kind::infinity:         return "Infinity";
        case kind::nan:              return "NaN";
        case kind::finite:           break;
    }
    if (mag_.empty()) return "0E+0";
    const std::string d = to_digits(mag_);
    // 十进制科学计数法指数；checked_add 防 i64 溢出
    const i64 e = checked_add(exp_, dec_digits(mag_) - 1);
    std::string out;
    out.reserve(d.size() + 24);
    if (neg_) out += '-';
    out += d[0];
    if (d.size() > 1) {
        out += '.';
        out += d.substr(1);
    }
    out += 'E';
    if (e >= 0) {
        out += '+';
        out += std::to_string(e);
    } else {
        out += std::to_string(e);   // to_string 自带 '-'，且能安全处理 i64 最小值
    }
    return out;
}

// ---------------- 类型转换 ----------------
int decimal::to_int() const {
    return to_integer<int>("to_int", "int");
}
unsigned int decimal::to_uint() const {
    return to_integer<unsigned int>("to_uint", "unsigned int");
}
long decimal::to_long() const {
    return to_integer<long>("to_long", "long");
}
unsigned long decimal::to_ulong() const {
    return to_integer<unsigned long>("to_ulong", "unsigned long");
}
long long decimal::to_long_long() const {
    return to_integer<long long>("to_long_long", "long long");
}
long long decimal::to_int64() const {
    return to_integer<long long>("to_int64", "long long");
}
double decimal::to_double() const {
    return to_floating<double>("to_double", "double");
}
long double decimal::to_long_double() const {
    return to_floating<long double>("to_long_double", "long double");
}

integer decimal::to_integer() const {
    if (!is_finite())
        throw std::overflow_error("decimal::to_integer: 非有限值");
    if (exp_ < 0)
        throw std::domain_error("decimal::to_integer: 不是整数");
    if (mag_.empty()) return integer{};
    if (const i64 total = sat_add(dec_digits(mag_), exp_); total > get_config().max_output_chars)
        throw std::length_error("decimal::to_integer: 结果过大");
    std::string digits = to_digits(mag_);
    digits.append(static_cast<std::size_t>(exp_), '0');
    if (neg_) digits.insert(digits.begin(), '-');
    return integer(std::string_view(digits));   // 显式构造；整数串解析精确
}

// ---------------- 附加功能 ----------------
decimal decimal::abs() const {
    if (is_nan()) return *this;
    if (is_unsigned_infinity()) return unsigned_infinity();
    if (is_infinite()) return positive_infinity();
    decimal r = *this;
    r.neg_ = false;
    return r;
}

decimal decimal::pow(std::int64_t e) const {
    if (e == 0) return decimal(1);   // NaN^0 = 1, ±inf^0 = 1, x^0 = 1
    if (is_nan()) return nan();
    if (e < 0) {
        if (is_zero()) throw std::invalid_argument("decimal::pow: 0 的负指数");
        if (is_infinite()) return {};   // 无穷的负指数 → 0
        // 防 INT64_MIN 取反溢出：-(e+1) = |e|-1，再乘一次底数凑齐 |e|
        const i64 q = -(e + 1);
        return decimal(1) / (this->pow(q) * *this);
    }
    // e > 0：快速幂，复用 operator*（含无穷符号规则），强异常安全
    decimal result(1);
    decimal base = *this;
    while (e > 0) {
        if (e & 1) result = result * base;
        e >>= 1;
        if (e > 0) base = base * base;
    }
    return result;
}

decimal decimal::gcd(const decimal& other) const {
    if (is_nan() || other.is_nan()) return nan();
    if (is_infinite() || other.is_infinite()) return positive_infinity();
    if (exp_ < 0) throw std::domain_error("decimal::gcd: 不是整数");
    if (other.exp_ < 0) throw std::domain_error("decimal::gcd: 不是整数");
    // 对齐展开防护（与 operator+/cmp_abs 一致）：在 mul_pow10 分配内存之前
    // 估算展开后的十进制位数 = dec_digits(mag_) + exp_，超过 align_limit 即抛。
    // sat_add 防止 dec_digits(mag_) + exp_ 溢出（exp_ >= 0 已保证，sat_sub 亦防极端值）。
    const i64 a_align = sat_add(dec_digits(mag_), exp_);
    if (const i64 b_align = sat_add(dec_digits(other.mag_), other.exp_); std::max(a_align, b_align) > get_config().align_limit)
        throw std::length_error("decimal::gcd: 对齐展开超过 align_limit");
    // 整数值 = mag × 10^exp（exp >= 0），展开成纯 limb 整数后取模
    limb_vec a = mul_pow10(mag_, exp_);
    limb_vec b = mul_pow10(other.mag_, other.exp_);
    while (!b.empty()) {
        limb_vec q, r;
        div_mod_mag(a, b, q, r);
        a = std::move(b);
        b = std::move(r);
    }
    decimal r;
    r.mag_ = std::move(a);
    r.normalize();   // 保证唯一表示，否则与等值的规范化 decimal 相比 hash 不一致
    return r;
}

decimal decimal::lcm(const decimal& other) const {
    if (is_nan() || other.is_nan()) return nan();
    if (is_infinite() || other.is_infinite()) return positive_infinity();
    if (exp_ < 0) throw std::domain_error("decimal::lcm: 不是整数");
    if (other.exp_ < 0) throw std::domain_error("decimal::lcm: 不是整数");
    if (is_zero() || other.is_zero()) return {};
    const decimal g = this->gcd(other);   // 内部已做对齐展开防护
    // 中间结果 |a|/gcd × |b| 仍需展开 mag × 10^exp（同 gcd 的防护，先估算后分配）
    const i64 a_align = sat_add(dec_digits(mag_), exp_);
    if (const i64 b_align = sat_add(dec_digits(other.mag_), other.exp_); std::max(a_align, b_align) > get_config().align_limit)
        throw std::length_error("decimal::lcm: 对齐展开超过 align_limit");
    const limb_vec a = mul_pow10(mag_, exp_);
    const limb_vec b = mul_pow10(other.mag_, other.exp_);
    limb_vec q, r;
    // gcd 结果已 normalize（尾随零并入 g.exp_），除法必须用完整整数值
    // mag × 10^exp 展开；g ≤ |a| 保证其位数已被上面的 align_limit 检查覆盖。
    div_mod_mag(a, mul_pow10(g.mag_, g.exp_), q, r);   // |a| / gcd，余数必为 0
    decimal res;
    res.mag_ = mul_mag(q, b);
    res.normalize();   // 同上：保证唯一表示，hash 与 == 一致
    return res;
}

// ---------------- 流 ----------------
std::ostream& operator<<(std::ostream& os, const decimal& v) {
    return os << v.to_string();
}

std::istream& operator>>(std::istream& is, decimal& v) {
    std::string token;
    if (!(is >> token)) return is;

    try {
        decimal tmp = decimal::from_string(token);
        v = std::move(tmp);
    } catch (const std::invalid_argument&) {
        is.setstate(std::ios::failbit);
    } catch (const std::overflow_error&) {
        is.setstate(std::ios::failbit);
    } catch (const std::length_error&) {
        is.setstate(std::ios::failbit);
    }
    return is;
}

// ---------------- 私有工具 ----------------
void decimal::assign_unsigned(unsigned long long u) {
    while (u > 0) {
        mag_.push_back(static_cast<u32>(u % k_base));
        u /= k_base;
    }
}

void decimal::normalize() {
    if (kind_ != kind::finite) return;

    // 1. 去掉低位整 limb 的 0
    size_t z = 0;
    while (z < mag_.size() && mag_[z] == 0) ++z;
    if (z == mag_.size()) {
        mag_.clear();
        exp_ = 0;
        neg_ = false;
        return;
    }
    if (z > 0) {
        exp_ = sat_add(exp_, sat_mul(9, static_cast<i64>(z)));
        mag_.erase(mag_.begin(),
                   mag_.begin() + static_cast<std::ptrdiff_t>(z));
    }

    // 2. 去掉最低 limb 的十进制尾随 0
    //    此时 mag_[0] != 0；整个数能被 10 整除的次数 = mag_[0] 的尾随 0 数。
    u32 v0 = mag_[0];
    int zeros = 0;
    while (v0 % 10 == 0) { v0 /= 10; ++zeros; }
    if (zeros > 0) {
        u32 divisor = 1;
        for (int i = 0; i < zeros; ++i) divisor *= 10;
        limb_vec q;
        div_small(mag_, divisor, q);
        trim(q);
        mag_ = std::move(q);
        exp_ = sat_add(exp_, static_cast<i64>(zeros));
    }
}

long long decimal::sat_add(const long long a, const long long b) noexcept {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b)
        return std::numeric_limits<i64>::max();
    if (b < 0 && a < std::numeric_limits<i64>::min() - b)
        return std::numeric_limits<i64>::min();
    return a + b;
}

long long decimal::sat_sub(const long long a, const long long b) noexcept {
    if (b > 0 && a < std::numeric_limits<i64>::min() + b)
        return std::numeric_limits<i64>::min();
    if (b < 0 && a > std::numeric_limits<i64>::max() + b)
        return std::numeric_limits<i64>::max();
    return a - b;
}

long long decimal::sat_mul(const long long a, const long long b) noexcept {
    if (a == 0 || b == 0) return 0;
    constexpr i64 imin = std::numeric_limits<i64>::min();
    constexpr i64 imax = std::numeric_limits<i64>::max();
    if (a > 0) {
        if (b > 0) {
            if (a > imax / b) return imax;
        } else {
            if (b < imin / a) return imin;
        }
    } else {
        if (b > 0) {
            if (a < imin / b) return imin;
        } else {
            if (a < imax / b) return imax;
        }
    }
    return a * b;
}

int decimal::cmp_abs(const decimal& o) const {
    if (mag_.empty() && o.mag_.empty()) return 0;
    if (mag_.empty()) return -1;
    if (o.mag_.empty()) return 1;

    const i64 a_mag = sat_add(dec_digits(mag_), exp_);
    if (const i64 b_mag = sat_add(dec_digits(o.mag_), o.exp_); a_mag != b_mag) return (a_mag < b_mag) ? -1 : 1;

    const i64 e = std::min(exp_, o.exp_);
    // 指数相等时两操作数都直接用 mag_ 比较，根本不发生 mul_pow10 展开，
    // 不能按「展开后的位数」拒绝比较——否则两个同指数的大数（如 20 万位×20 万位
    // 的乘积，位数超 align_limit 但 exp 差为 0）一比较就误抛 length_error，
    // 异常逃出 main 导致 terminate/abort（Release 下表现为无声退出码 127）。
    if (exp_ != o.exp_) {
        const i64 a_align = sat_add(dec_digits(mag_), sat_sub(exp_, e));
        if (const i64 b_align = sat_add(dec_digits(o.mag_), sat_sub(o.exp_, e)); std::max(a_align, b_align) > get_config().align_limit)
            throw std::length_error("decimal::cmp_abs: 对齐展开超过 align_limit");
    }
    const limb_vec a = (exp_ >= o.exp_) ? mul_pow10(mag_, exp_ - e) : mag_;
    const limb_vec b = (o.exp_ >= exp_) ? mul_pow10(o.mag_, o.exp_ - e) : o.mag_;
    return cmp_mag(a, b);
}

long long decimal::checked_add(const long long a, const long long b) {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b)
        throw std::overflow_error("decimal::checked_add: 指数溢出");
    if (b < 0 && a < std::numeric_limits<i64>::min() - b)
        throw std::overflow_error("decimal::checked_add: 指数溢出");
    return a + b;
}

long long decimal::checked_sub(const long long a, const long long b) {
    if (b < 0 && a > std::numeric_limits<i64>::max() + b)
        throw std::overflow_error("decimal::checked_sub: 指数溢出");
    if (b > 0 && a < std::numeric_limits<i64>::min() + b)
        throw std::overflow_error("decimal::checked_sub: 指数溢出");
    return a - b;
}

// ================= 大整数底层 =================
void decimal::trim(limb_vec& v) {
    while (!v.empty() && v.back() == 0) v.pop_back();
}

int decimal::cmp_mag(const limb_vec& a, const limb_vec& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = a.size(); i-- > 0; )
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

std::vector<std::uint32_t> decimal::add_mag(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    const limb_vec& big = (a.size() >= b.size()) ? a : b;
    const limb_vec& sml = (a.size() >= b.size()) ? b : a;
    limb_vec r(big.size());
    u64 carry = 0;
    size_t i = 0;
    for (; i < sml.size(); ++i) {
        const u64 cur = static_cast<u64>(big[i]) + sml[i] + carry;
        r[i] = static_cast<u32>(cur % k_base);
        carry = cur / k_base;
    }
    for (; i < big.size(); ++i) {
        const u64 cur = static_cast<u64>(big[i]) + carry;
        r[i] = static_cast<u32>(cur % k_base);
        carry = cur / k_base;
    }
    if (carry) r.push_back(static_cast<u32>(carry));
    return r;
}

std::vector<std::uint32_t> decimal::sub_mag(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    limb_vec r(a.size());
    i64 borrow = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        i64 cur = static_cast<i64>(a[i]) - borrow
            - (i < b.size() ? static_cast<i64>(b[i]) : 0);
        if (cur < 0) { cur += k_base; borrow = 1; } else borrow = 0;
        r[i] = static_cast<u32>(cur);
    }
    trim(r);
    return r;
}

std::vector<std::uint32_t> decimal::mul_mag_schoolbook(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    if (a.empty() || b.empty()) return {};
    limb_vec r(a.size() + b.size(), 0);
    for (size_t i = 0; i < a.size(); ++i) {
        u64 carry = 0;
        for (size_t j = 0; j < b.size(); ++j) {
            const u64 cur = static_cast<u64>(a[i]) * b[j] + r[i + j] + carry;
            r[i + j] = static_cast<u32>(cur % k_base);
            carry = cur / k_base;
        }
        size_t k = i + b.size();
        while (carry) {
            const u64 cur = static_cast<u64>(r[k]) + carry;
            r[k] = static_cast<u32>(cur % k_base);
            carry = cur / k_base;
            ++k;
        }
    }
    trim(r);
    return r;
}

void decimal::add_shifted(std::vector<std::uint32_t>& r, const std::vector<std::uint32_t>& p, const size_t off) {
    u64 carry = 0;
    size_t i = 0;
    for (; i < p.size(); ++i) {
        const u64 cur = static_cast<u64>(r[off + i]) + p[i] + carry;
        r[off + i] = static_cast<u32>(cur % k_base);
        carry = cur / k_base;
    }
    size_t k = off + i;
    while (carry) {
        const u64 cur = static_cast<u64>(r[k]) + carry;
        r[k] = static_cast<u32>(cur % k_base);
        carry = cur / k_base;
        ++k;
    }
}

std::vector<std::uint32_t> decimal::mul_mag_karatsuba(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    const limb_vec* pa = &a;
    const limb_vec* pb = &b;
    if (pa->size() < pb->size()) std::swap(pa, pb);
    if (const size_t n = pb->size(); n <= k_karatsuba_threshold) return mul_mag_schoolbook(*pa, *pb);
    const size_t k = pa->size() / 2;
    const size_t kb = std::min(k, pb->size());
    const limb_vec a0(pa->begin(), pa->begin() + static_cast<std::ptrdiff_t>(k));
    const limb_vec a1(pa->begin() + static_cast<std::ptrdiff_t>(k), pa->end());
    const limb_vec b0(pb->begin(), pb->begin() + static_cast<std::ptrdiff_t>(kb));
    const limb_vec b1(pb->begin() + static_cast<std::ptrdiff_t>(kb), pb->end());
    limb_vec z0 = mul_mag_karatsuba(a0, b0);
    const limb_vec z2 = mul_mag_karatsuba(a1, b1);
    const limb_vec as = add_mag(a0, a1);      // 和最大 k+1 limb
    const limb_vec bs = add_mag(b0, b1);
    limb_vec z1 = mul_mag_karatsuba(as, bs);
    z1 = sub_mag(z1, z0);              // z1 - z0 ≥ z2，不会借穿
    z1 = sub_mag(z1, z2);
    limb_vec r(pa->size() + pb->size(), 0);
    std::ranges::copy(z0, r.begin()); // std::copy(z0.begin(), z0.end(), r.begin());
    add_shifted(r, z1, k);
    add_shifted(r, z2, 2 * k);
    trim(r);
    return r;
}

std::vector<std::uint32_t> decimal::mul_mag_parallel(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    const limb_vec& lng = (a.size() >= b.size()) ? a : b;
    const limb_vec& sht = (a.size() >= b.size()) ? b : a;
    unsigned mt = get_config().max_threads;
    if (mt < 1) mt = 1;                       // 防御：max_threads < 1 视为 1
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;                      // 无法获知核数时回退 4
    const unsigned T = std::min({ mt, hw, static_cast<unsigned>(lng.size()) });
    if (T <= 1) return mul_mag_karatsuba(a, b); // 切块无意义，退回单线程
    const size_t block = (lng.size() + T - 1) / T;
    std::vector<std::future<limb_vec>> futs;
    futs.reserve(T);
    for (unsigned t = 0; t < T; ++t) {
        const size_t lo = static_cast<size_t>(t) * block;
        if (lo >= lng.size()) break;
        const size_t hi = std::min(lo + block, lng.size());
        // 线程内跑纯单线程 Karatsuba；块与整个 sht 只读共享，无数据竞争
        futs.push_back(std::async(std::launch::async, [&lng, &sht, lo, hi] {
            return mul_mag_karatsuba(
                limb_vec(lng.begin() + static_cast<std::ptrdiff_t>(lo),
                        lng.begin() + static_cast<std::ptrdiff_t>(hi)), sht);
        }));
    }
    limb_vec r(a.size() + b.size(), 0);
    for (unsigned t = 0; t < futs.size(); ++t) {
        limb_vec part = futs[t].get();         // 异常在此重新抛出
        add_shifted(r, part, static_cast<size_t>(t) * block);
    }
    trim(r);
    return r;
}

std::vector<std::uint32_t> decimal::mul_mag(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    if (a.empty() || b.empty()) return {};
    i64 thr = get_config().mul_thread_threshold;
    if (thr < 1) thr = 1;                     // 防御：阈值 < 1 视为 1
    if (static_cast<i64>(std::min(a.size(), b.size())) > thr)
        return mul_mag_parallel(a, b);
    return mul_mag_karatsuba(a, b);
}

std::vector<std::uint32_t> decimal::mul_small(const std::vector<std::uint32_t>& a, std::uint32_t m) {
    if (m == 0 || a.empty()) return {};
    limb_vec r(a.size());
    u64 carry = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const u64 cur = static_cast<u64>(a[i]) * m + carry;
        r[i] = static_cast<u32>(cur % k_base);
        carry = cur / k_base;
    }
    while (carry) {
        r.push_back(static_cast<u32>(carry % k_base));
        carry /= k_base;
    }
    return r;
}

std::vector<std::uint32_t> decimal::mul_pow10(const std::vector<std::uint32_t>& a, const long long n) {
    if (a.empty() || n <= 0) return a;
    limb_vec r = a;
    const i64 whole = n / 9, rem = n % 9;
    u32 p = 1;
    for (i64 i = 0; i < rem; ++i) p *= 10;
    if (p != 1) r = mul_small(r, p);
    if (whole > 0) r.insert(r.begin(), static_cast<size_t>(whole), 0);
    return r;
}

std::uint32_t decimal::div_small(const std::vector<std::uint32_t>& a, const std::uint32_t d, std::vector<std::uint32_t>& q) {
    q.resize(a.size());
    u64 rem = 0;
    for (size_t i = a.size(); i-- > 0; ) {
        const u64 cur = static_cast<u64>(a[i]) + rem * k_base;
        q[i] = static_cast<u32>(cur / d);
        rem = cur % d;
    }
    return static_cast<u32>(rem);
}

void decimal::div_mod_mag(const std::vector<std::uint32_t>& uu, const std::vector<std::uint32_t>& vv,
                        std::vector<std::uint32_t>& qq, std::vector<std::uint32_t>& rr) {
    if (vv.empty()) throw std::invalid_argument("decimal::div_mod_mag: 除数为 0");
    if (cmp_mag(uu, vv) < 0) { qq.clear(); rr = uu; return; }

    if (vv.size() == 1) {
        const u32 rem = div_small(uu, vv[0], qq);
        trim(qq);
        rr.clear();
        if (rem) rr.push_back(rem);
        return;
    }

    constexpr u64 b = k_base;
    const u32 d = static_cast<u32>(b / (static_cast<u64>(vv.back()) + 1));
    const limb_vec v = mul_small(vv, d);
    limb_vec u = mul_small(uu, d);

    const size_t n = v.size();
    const size_t m = u.size() - n;
    u.push_back(0);
    qq.assign(m + 1, 0);

    for (size_t j = m + 1; j-- > 0; ) {
        const u64 num = static_cast<u64>(u[j + n]) * b + u[j + n - 1];
        u64 qhat = num / v[n - 1];
        u64 rhat = num % v[n - 1];
        while (qhat >= b ||
               qhat * v[n - 2] > b * rhat + u[j + n - 2]) {
            --qhat;
            rhat += v[n - 1];
            if (rhat >= b) break;
        }
        i64 borrow = 0;
        u64 carry = 0;
        for (size_t i = 0; i < n; ++i) {
            const u64 p = qhat * v[i] + carry;
            carry = p / b;
            i64 sub = static_cast<i64>(u[j + i]) - static_cast<i64>(p % b) + borrow;
            if (sub < 0) { sub += static_cast<i64>(b); borrow = -1; } else borrow = 0;
            u[j + i] = static_cast<u32>(sub);
        }
        if (const i64 sub = static_cast<i64>(u[j + n]) - static_cast<i64>(carry) + borrow; sub < 0) {
            --qhat;
            u[j + n] = static_cast<u32>(sub + static_cast<i64>(b));
            u64 c = 0;
            for (size_t i = 0; i < n; ++i) {
                const u64 s = static_cast<u64>(u[j + i]) + v[i] + c;
                u[j + i] = static_cast<u32>(s % b);
                c = s / b;
            }
            u[j + n] = static_cast<u32>(static_cast<u64>(u[j + n]) + c);
        } else {
            u[j + n] = static_cast<u32>(sub);
        }
        assert(qhat < b && "decimal::div_mod_mag: qhat out of range");
        qq[j] = static_cast<u32>(qhat);
    }

    limb_vec rem(u.begin(), u.begin() + static_cast<std::ptrdiff_t>(n));
    limb_vec tmp;
    [[maybe_unused]] const u32 rmd = div_small(rem, d, tmp);
    // 归一化除法余数应能被 d 整除；用断言暴露潜在 bug，而不是静默 push。
    assert(rmd == 0 && "decimal::div_mod_mag: normalized remainder must be divisible by d");
    rem = std::move(tmp);
    trim(rem);
    rr = rem;
    trim(qq);
}

// ---------- 十进制字符串 <-> limb 数组 ----------
std::vector<std::uint32_t> decimal::from_digits(const std::string& s) {
    limb_vec v;
    size_t i = s.size();
    while (i > 0) {
        const size_t lo = (i >= 9) ? i - 9 : 0;
        u32 val = 0;
        for (size_t j = lo; j < i; ++j)
            val = val * 10 + static_cast<u32>(s[j] - '0');
        v.push_back(val);
        i = lo;
    }
    trim(v);
    return v;
}

std::string decimal::to_digits(const limb_vec& a) {
    if (a.empty()) return "0";
    std::string s = std::to_string(a.back());
    // 每个 limb 恰好 9 位十进制，一次 reserve 避免反复扩容
    s.reserve(a.size() * 9 + 1);
    char buf[10];
    for (size_t i = a.size() - 1; i-- > 0; ) {
        const auto [ptr, ec] = std::to_chars(buf, buf + 10, a[i]);
        const auto n = static_cast<size_t>(ptr - buf);
        s.append(9 - n, '0');
        s.append(buf, n);
    }
    return s;
}

long long decimal::dec_digits(const std::vector<std::uint32_t>& a) noexcept {
    if (a.empty()) return 1;
    const u32 hi = a.back();
    int d;
    if (hi >= 100000000u) d = 9;
    else if (hi >= 10000000u)  d = 8;
    else if (hi >= 1000000u)   d = 7;
    else if (hi >= 100000u)    d = 6;
    else if (hi >= 10000u)     d = 5;
    else if (hi >= 1000u)      d = 4;
    else if (hi >= 100u)       d = 3;
    else if (hi >= 10u)        d = 2;
    else                       d = 1;
    return static_cast<i64>(d) + 9 * static_cast<i64>(a.size() - 1);
}

bool decimal::i_equals(const std::string_view a, const std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + 32);
        if (ca != cb) return false;
    }
    return true;
}

decimal decimal::from_string(const std::string &s) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
        neg = (s[i] == '-');
        ++i;
    }

    // 特殊值：大小写不敏感地接受 infinity / nan。'-infinity' 为负无穷，
    // '+infinity' 为正无穷，不带符号的 "infinity" 为无符号无穷（与 to_string()
    // 一一对应，保证往返自洽）；带任意符号的 nan 都解析为 NaN；
    // 缩写 inf 不接受（抛 invalid_argument）。
    {
        const std::string_view rest(s.data() + i, s.size() - i);
        if (i_equals(rest, "infinity")) {
            decimal r;
            r.kind_ = neg ? kind::negative_infinity
                : (i > 0 ? kind::positive_infinity : kind::infinity);
            return r;
        }
        if (i_equals(rest, "nan")) {
            decimal r;
            r.kind_ = kind::nan;
            return r;
        }
    }

    std::string digits;
    i64 exp10 = 0;
    bool seen_digit = false, seen_dot = false;
    for (; i < s.size(); ++i) {
        if (const char c = s[i]; std::isdigit(static_cast<unsigned char>(c))) {
            digits.push_back(c);
            if (seen_dot) --exp10;
            seen_digit = true;
        } else if (c == '.' && !seen_dot) {
            seen_dot = true;
        } else if (c == 'e' || c == 'E') {
            const std::string_view exp_str(s.data() + i + 1, s.size() - i - 1);
            if (exp_str.empty())
                throw std::invalid_argument("decimal::from_string: 缺少指数数字");
            size_t k = 0;
            bool exp_neg = false;
            if (exp_str[0] == '+' || exp_str[0] == '-') {
                exp_neg = (exp_str[0] == '-');
                k = 1;
            }
            if (k >= exp_str.size())
                throw std::invalid_argument("decimal::from_string: 指数非法");
            for (size_t j = k; j < exp_str.size(); ++j) {
                if (!std::isdigit(static_cast<unsigned char>(exp_str[j])))
                    throw std::invalid_argument("decimal::from_string: 指数非法");
            }
            i64 ev = 0;
            auto [ptr, ec] = std::from_chars(
                exp_str.data() + k, exp_str.data() + exp_str.size(), ev);
            if (ec == std::errc::result_out_of_range)
                throw std::overflow_error("decimal::from_string: 指数超出范围");
            if (ec != std::errc() || ptr != exp_str.data() + exp_str.size())
                throw std::invalid_argument("decimal::from_string: 指数非法");
            if (exp_neg) exp10 = checked_sub(exp10, ev);
            else        exp10 = checked_add(exp10, ev);
            break;
        } else {
            throw std::invalid_argument("decimal::from_string: 字符串含非法字符");
        }
    }
    if (!seen_digit) throw std::invalid_argument("decimal::from_string: 字符串含非法字符");

    const size_t p = digits.find_first_not_of('0');
    if (p == std::string::npos) return {};
    digits.erase(0, p);
    if (const size_t q = digits.find_last_not_of('0'); q + 1 < digits.size()) {
        exp10 = checked_add(exp10, static_cast<i64>(digits.size() - (q + 1)));
        digits.erase(q + 1);
    }

    decimal r;
    r.mag_ = from_digits(digits);
    r.exp_ = exp10;
    r.neg_ = neg;
    r.normalize();
    return r;
}

// ================= 混合比较与混合四则定义 =================
bool operator==(const integer& a, const decimal& b) { return decimal(a) == b; }
bool operator==(const decimal& a, const integer& b) { return a == decimal(b); }
std::partial_ordering operator<=>(const integer& a, const decimal& b) { return decimal(a) <=> b; }
std::partial_ordering operator<=>(const decimal& a, const integer& b) { return a <=> decimal(b); }

decimal operator+(const integer& a, const decimal& b) { return decimal(a) + b; }
decimal operator+(const decimal& a, const integer& b) { return a + decimal(b); }
decimal operator-(const integer& a, const decimal& b) { return decimal(a) - b; }
decimal operator-(const decimal& a, const integer& b) { return a - decimal(b); }
decimal operator*(const integer& a, const decimal& b) { return decimal(a) * b; }
decimal operator*(const decimal& a, const integer& b) { return a * decimal(b); }
decimal operator/(const integer& a, const decimal& b) { return decimal(a) / b; }
decimal operator/(const decimal& a, const integer& b) { return a / decimal(b); }

// ============================================================
// 内部辅助命名空间：仅为支撑下列自由函数实现，不建议直接使用。
// （仅在本翻译单元定义，不对外暴露。）
// ============================================================
namespace dmath {
    // 工作精度：div_precision + 10 位保护数字
    static long long work_precision() {
        return decimal::get_config().div_precision + 10;
    }
    // 把 x 舍入到 p 位有效数字（half_up）。divide 只补精度不截断，所以走科学计数字符串
    // 截断：有效数字 ≤ p 时原样返回；否则看第 p+1 位进位（99..9 全进位时指数 +1）。
    static decimal round_to(const decimal& x, const long long p) {
        if (!x.is_finite() || x.is_zero()) return x;
        const std::string s = x.to_scientific_string();   // [-]d[.dddd]E±XX（全部有效数字）
        const bool neg = s[0] == '-';
        const std::size_t start = neg ? 1 : 0;
        const std::size_t epos = s.find('E', start);
        const std::string mant = s.substr(start, epos - start);   // d[.dddd]
        std::string digits;
        digits.reserve(mant.size());
        digits.push_back(mant[0]);
        if (mant.size() > 2) digits.append(mant, 2, std::string::npos);   // 去掉 '.'
        if (static_cast<long long>(digits.size()) <= p) return x;
        const bool up = digits[static_cast<std::size_t>(p)] >= '5';
        digits.resize(static_cast<std::size_t>(p));
        if (up) {
            std::size_t i = digits.size();
            for (; i > 0; --i) {
                if (digits[i - 1] != '9') { ++digits[i - 1]; break; }
                digits[i - 1] = '0';
            }
            if (i == 0) digits.insert(digits.begin(), '1');   // 99..9 进位溢出
        }
        long long e = std::stoll(s.substr(epos + 1));
        if (digits.size() > static_cast<std::size_t>(p)) ++e;   // 进位溢出多一位
        std::string m;
        m.push_back(digits[0]);
        if (digits.size() > 1) { m += '.'; m.append(digits, 1, std::string::npos); }
        return decimal((neg ? "-" : "") + m + "E" + std::to_string(e));   // 显式 string 构造
    }
    // 相邻两次迭代在 p 位有效数字下相等即收敛
    static bool converged(const decimal& x, const decimal& y, long long p) {
        return round_to(x, p) == round_to(y, p);
    }
    // 级数终止判断：当前项 < 10^-p（科学指数 = exp + prec − 1，直接比指数，
    // 不做除法）。零项同样视为可忽略。
    static bool negligible(const decimal& term, const long long p) {
        return term.is_zero() || term.exponent() + term.precision() - 1 < -p;
    }

    // 按十进制字符串截断 / 进位的取整内核（floor/ceil/trunc/round 共用）。
    // 有限值且 exp_ < 0（确有非零小数部分）才走到这里；mode：0 trunc、
    // 1 floor（向 −∞）、2 ceil（向 +∞）、3 round（四舍五入 half_up，远离零）。
    // trunc/round 按首位被丢弃数字决定；floor/ceil 看是否存在非零小数部分
    // （normalize 保证 exp_ < 0 时末位数字非 0，小数部分必然非零）。
    static decimal round_core(const decimal& x, const int mode) {
        std::string s = x.to_string();            // [-]ddd.ddd / [-]0.ddd
        const bool neg = !s.empty() && s[0] == '-';
        if (neg) s.erase(s.begin());
        const std::size_t dot = s.find('.');
        const std::string ip = (dot == std::string::npos) ? s : s.substr(0, dot);
        const std::string fp = (dot == std::string::npos) ? std::string() : s.substr(dot + 1);
        const int first_frac = fp.empty() ? 0 : fp.front() - '0';
        bool up;                          // 整数部分是否需要 +1
        switch (mode) {
            case 0: up = false; break;                                                        // trunc
            case 1: up = neg; break;                                                          // floor
            case 2: up = !neg; break;                                                         // ceil
            default: up = first_frac >= 5; break;                                              // round half_up
        }
        if (!up) {
            if (ip == "0") return {};                  // ±0.xxx 向零/向下到 0
            return decimal(neg ? "-" + ip : ip);              // 显式 string 构造，精确
        }
        // 整数部分 +1（纯数字串进位）
        std::string r = ip;
        std::size_t i = r.size();
        for (; i > 0; --i) {
            if (r[i - 1] != '9') { ++r[i - 1]; break; }
            r[i - 1] = '0';
        }
        if (i == 0) r.insert(r.begin(), '1');
        return decimal(neg ? "-" + r : r);
    }

    // ---- 级数 ----
    // atan 泰勒级数：Σ (−1)^k x^(2k+1)/(2k+1)，|x| < 1 收敛
    static decimal atan_taylor(const decimal& x, const long long p) {
        const decimal x2 = x * x;
        decimal term = x;
        decimal sum = x;
        bool neg = true;
        const long long max_iter = 4 * p + 100;   // 防死循环保护
        for (long long k = 1; k < max_iter; ++k) {
            term = (term * x2 * decimal(2 * k - 1)).divide(decimal(2 * k + 1), p + 10);
            term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = neg ? sum - term : sum + term;
            neg = !neg;
        }
        return sum;
    }
    // atanh 泰勒级数：Σ x^(2k+1)/(2k+1)，|x| < 1 收敛（log 内核用）
    static decimal atanh_taylor(const decimal& t, const long long p) {
        const decimal t2 = t * t;
        decimal term = t;
        decimal sum = t;
        const long long max_iter = 6 * p + 100;
        for (long long k = 1; k < max_iter; ++k) {
            term = (term * t2 * decimal(2 * k - 1)).divide(decimal(2 * k + 1), p + 10);
            term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = sum + term;
        }
        return sum;
    }
    // exp 泰勒级数：Σ f^k/k!（用于 f ∈ [0,1) 与 e^1）
    static decimal exp_series(const decimal& f, const long long p) {
        decimal term(1);
        decimal sum(1);
        const long long max_iter = p + 60;
        for (long long k = 1; k < max_iter; ++k) {
            term = (term * f).divide(decimal(k), p + 10);
            term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = sum + term;
        }
        return sum;
    }
    // sin 泰勒级数（|r| ≤ π/4 时快速收敛）
    static decimal sin_taylor(const decimal& r, const long long p) {
        const decimal r2 = r * r;
        decimal term = r;
        decimal sum = r;
        bool neg = true;
        const long long max_iter = 4 * p + 100;
        for (long long k = 1; k < max_iter; ++k) {
            term = (term * r2).divide(decimal((2 * k) * (2 * k + 1)), p + 10);
            term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = neg ? sum - term : sum + term;
            neg = !neg;
        }
        return sum;
    }
    // cos 泰勒级数（|r| ≤ π/4 时快速收敛）
    static decimal cos_taylor(const decimal& r, const long long p) {
        const decimal r2 = r * r;
        decimal term(1);
        decimal sum(1);
        bool neg = true;
        const long long max_iter = 4 * p + 100;
        for (long long k = 1; k < max_iter; ++k) {
            term = (term * r2).divide(decimal((2 * k - 1) * (2 * k)), p + 10);
            term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = neg ? sum - term : sum + term;
            neg = !neg;
        }
        return sum;
    }

    // ---- 高精度 π：Machin 公式 π = 16·atan(1/5) − 4·atan(1/239) ----
    static decimal compute_pi(const long long p) {
        const decimal inv5 = decimal(1).divide(decimal(5), p);
        const decimal inv239 = decimal(1).divide(decimal(239), p);
        return atan_taylor(inv5, p) * decimal(16) - atan_taylor(inv239, p) * decimal(4);
    }
    namespace {
        struct pi_cache {
            decimal value;
            long long prec = 0;
            std::mutex mu;
        };
    }
    // 按精度缓存（首次或精度提升时重算）；加锁保证多线程下无数据竞争
    static const decimal& pi_cached(const long long p) {
        static pi_cache cache;
        std::lock_guard<std::mutex> lk(cache.mu);
        if (cache.prec < p) {
            cache.value = compute_pi(p + 10);
            cache.prec = p + 10;
        }
        return cache.value;
    }

    // ---- 牛顿迭代内核 ----
    // sqrt：x ← (x + a/x)/2。初值 10^(e/2)（e 为科学指数），任意正初值均收敛，
    // 量级估计只为减少迭代次数。除法按 p 位有效数字。
    static decimal sqrt_newton(const decimal& a, const long long p) {
        const long long ex = a.exponent();
        if (ex > (std::numeric_limits<long long>::max)() - a.precision())
            throw std::length_error("decimal::sqrt_newton: 指数过大");
        const long long e = ex + a.precision() - 1;
        decimal x = decimal(10).pow((e + 1) / 2);
        const long long max_iter = 4 * p + 100;
        for (long long i = 0; i < max_iter; ++i) {
            decimal next = (x + a.divide(x, p)).divide(decimal(2), p + 10);
            next = round_to(next, p + 5);   // keep digit count bounded each iter
            if (converged(next, x, p)) { x = next; break; }
            x = next;
        }
        return x;
    }
    // cbrt：x ← (2x + a/x²)/3（对 |a| 迭代，符号在外层处理）
    static decimal cbrt_newton(const decimal& a_abs, const long long p) {
        const long long ex = a_abs.exponent();
        if (ex > (std::numeric_limits<long long>::max)() - a_abs.precision())
            throw std::length_error("decimal::cbrt_newton: 指数过大");
        const long long e = ex + a_abs.precision() - 1;
        decimal x = decimal(10).pow((e + 1) / 3);
        const long long max_iter = 6 * p + 100;
        for (long long i = 0; i < max_iter; ++i) {
            const decimal ax = a_abs.divide(x * x, p + 10);
            decimal next = (x * decimal(2) + ax).divide(decimal(3), p + 10);
            next = round_to(next, p + 5);
            if (converged(next, x, p)) { x = next; break; }
            x = next;
        }
        return x;
    }

    // exp 内核：x 有限。x = n + f（n = ⌊x⌋，f ∈ [0,1)）；e^x = e^n × e^f。
    // 负数转成正数计算后取倒数。n 上限保护：e^n 位数 ≈ 0.4343·n，超过即拒绝，
    // 防无意义的超长计算。
    static decimal exp_core(const decimal& x, const long long p) {
        if (x.is_negative())
            return decimal(1).divide(exp_core(-x, p), p + 10);
        const decimal n = round_core(x, 1);                 // floor（精确，无精度舍入）
        if (n > decimal(2'000'000))
            throw std::length_error("decimal::exp_core: 结果位数过多");
        const long long ni = n.to_int64();
        const decimal f = x - n;
        decimal ef = exp_series(f, p);
        if (ni == 0) return ef;
        const decimal e = round_to(exp_series(decimal(1), p + 10), p + 10);
        return e.pow(ni) * ef;
    }

    // log 内核：x 有限正数。x < 1 先取倒数；反复开平方把 x 归约到 (0,2)，
    // 再用 log(x) = 2·atanh((x−1)/(x+1))，最后乘回 2^k。
    static decimal log_core(const decimal& x, const long long p) {
        bool invert = false;
        decimal v = x;
        if (v < decimal(1)) {
            v = decimal(1).divide(v, p + 10);
            invert = true;
        }
        long long k = 0;
        while (v >= decimal(2)) {
            v = sqrt_newton(v, p + 10);
            ++k;
        }
        const decimal t = (v - decimal(1)).divide(v + decimal(1), p + 10);
        decimal s = atanh_taylor(t, p + 10) * decimal(2);
        if (k > 0) s = s * decimal(2).pow(k);              // 2^k 精确
        if (invert) s = -s;
        return s;
    }

    // atan 内核（v ≥ 0 有限）：|v|>1 用 π/2 − atan(1/v) 归约；否则半角公式
    // atan(v) = 2·atan(v/(1+√(1+v²))) 把参数压到 ≤ 0.4142 再泰勒展开。
    static decimal atan_unit(const decimal& v, const long long p) {
        const decimal sq = sqrt_newton(decimal(1) + v * v, p + 20);
        const decimal u = v.divide(decimal(1) + sq, p + 20);
        return atan_taylor(u, p + 10) * decimal(2);
    }

    static decimal atan_any(const decimal& v, const long long p) {
        const decimal& pi = pi_cached(p + 10);
        const decimal half_pi = pi.divide(decimal(2), p + 20);
        if (v == decimal(1)) return half_pi.divide(decimal(2), p + 10);
        if (v > decimal(1)) return half_pi - atan_unit(decimal(1).divide(v, p + 20), p);
        return atan_unit(v, p);
    }
    // asin 内核：v ∈ [0,1] 有限；asin(v) = atan(v/√(1−v²))
    static decimal asin_core(const decimal& v, const long long p) {
        const decimal one(1);
        if (v == one) {
            const decimal& pi = pi_cached(p + 10);
            return pi.divide(decimal(2), p + 20);
        }
        return atan_unit(v.divide(sqrt_newton(one - v * v, p + 20), p + 20), p);
    }

    // sin/cos 参数归约 + 级数内核：n = round(x/(π/2))，r = x − n·π/2 ∈ [−π/4, π/4]，
    // 按 n mod 4 的象限把 sin/cos(r) 组合成结果。
    static int mod4(const decimal& n) {
        // n 为有限整数（可负）：十进制末两位决定 mod 4（100 是 4 的倍数），
        // 指数 ≥ 2 时末尾必为 "00"，to_string 自然给出，无需特判。
        std::string s = n.to_string();
        const bool neg = !s.empty() && s[0] == '-';
        if (neg) s.erase(s.begin());
        int last_two = 0;
        if (s.size() >= 2)
            last_two = (s[s.size() - 2] - '0') * 10 + (s[s.size() - 1] - '0');
        else if (s.size() == 1)
            last_two = s[0] - '0';
        int m = last_two % 4;
        if (neg && m != 0) m = 4 - m;                      // 负数归一化到 0..3
        return m;
    }

    static decimal sin_core(const decimal& x, const long long p) {
        const decimal& pi = pi_cached(p + 10);
        const decimal half_pi = pi.divide(decimal(2), p + 20);
        // 商的整数位数估计，保证 round 截断正确；指数极端值提前拒绝（防 i64 溢出）
        const long long expx = x.exponent();
        if (expx > 900'000'000'000'000'000LL)
            throw std::length_error("decimal::sin_core: 参数过大，无法归约");
        const long long id_est = x.precision() + expx;      // precision ≤ 1e8，不会溢出
        if (id_est > 1'000'000)
            throw std::length_error("decimal::sin_core: 参数过大，无法归约");
        const long long qprec = std::max(p + 20, id_est + 10);
        const decimal q = x.divide(half_pi, qprec);
        const decimal n = round_core(q, 3);                 // 最近整数（half_up）
        const decimal r = x - n * half_pi;
        switch (mod4(n)) {
            case 0:  return sin_taylor(r, p + 10);
            case 1:  return cos_taylor(r, p + 10);
            case 2:  return -sin_taylor(r, p + 10);
            default: return -cos_taylor(r, p + 10);
        }
    }

    static decimal cos_core(const decimal& x, const long long p) {
        const decimal& pi = pi_cached(p + 10);
        const decimal half_pi = pi.divide(decimal(2), p + 20);
        const long long expx = x.exponent();
        if (expx > 900'000'000'000'000'000LL)
            throw std::length_error("decimal::cos_core: 参数过大，无法归约");
        const long long id_est = x.precision() + expx;
        if (id_est > 1'000'000)
            throw std::length_error("decimal::cos_core: 参数过大，无法归约");
        const long long qprec = std::max(p + 20, id_est + 10);
        const decimal q = x.divide(half_pi, qprec);
        const decimal n = round_core(q, 3);
        const decimal r = x - n * half_pi;
        switch (mod4(n)) {
            case 0:  return cos_taylor(r, p + 10);
            case 1:  return -sin_taylor(r, p + 10);
            case 2:  return -cos_taylor(r, p + 10);
            default: return sin_taylor(r, p + 10);
        }
    }

    // sinh/cosh 内核：|x| ≤ 1 用级数避免 e^x − e^−x 的灾难性抵消；更大参数用
    // exp 组合（e^−x 相对 e^x 可忽略，无抵消问题）。
    static decimal sinh_core(const decimal& x, const long long p) {
        if (x.abs() <= decimal(1)) {
            const decimal x2 = x * x;
            decimal term = x;
            decimal sum = x;
            const long long max_iter = 4 * p + 100;
            for (long long k = 1; k < max_iter; ++k) {
                term = (term * x2).divide(decimal((2 * k) * (2 * k + 1)), p + 10);
                term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
                if (negligible(term, p)) break;
                sum = sum + term;
            }
            return sum;
        }
        const decimal e = exp_core(x, p);
        const decimal e_inv = decimal(1).divide(e, p + 10);
        return (e - e_inv).divide(decimal(2), p + 10);
    }

    static decimal cosh_core(const decimal& x, const long long p) {
        if (x.abs() <= decimal(1)) {
            const decimal x2 = x * x;
            decimal term(1);
            decimal sum(1);
            const long long max_iter = 4 * p + 100;
            for (long long k = 1; k < max_iter; ++k) {
                term = (term * x2).divide(decimal((2 * k - 1) * (2 * k)), p + 10);
                term = round_to(term, p + 5);   // divide pads only, truncate noise digits each iter
                if (negligible(term, p)) break;
                sum = sum + term;
            }
            return sum;
        }
        const decimal e = exp_core(x.abs(), p);
        const decimal e_inv = decimal(1).divide(e, p + 10);
        return (e + e_inv).divide(decimal(2), p + 10);
    }

    // a/b 商的整数位数上界（≤0 时商绝对值 < 1），供 fmod/remainder 选择除法精度。
    // 指数极端值提前拒绝，防 i64 溢出。
    static long long quotient_int_digits(const decimal& a, const decimal& b) {
        const long long ea = a.exponent(), eb = b.exponent();
        if (ea > (std::numeric_limits<long long>::max)() / 2 ||
            eb < (std::numeric_limits<long long>::min)() / 2)
            throw std::length_error("decimal::quotient_int_digits: 参数指数过大");
        const long long d = a.precision() + ea - b.precision() - eb;
        return d > 0 ? d : 0;
    }
} // namespace dmath

// ================= 数学函数定义 =================

// ---- 取整 ----
decimal floor(const decimal& x) {
    if (!x.is_finite()) return x;
    if (x.exponent() >= 0 || x.is_zero()) return x;
    return dmath::round_core(x, 1);
}
decimal ceil(const decimal& x) {
    if (!x.is_finite()) return x;
    if (x.exponent() >= 0 || x.is_zero()) return x;
    return dmath::round_core(x, 2);
}
decimal trunc(const decimal& x) {
    if (!x.is_finite()) return x;
    if (x.exponent() >= 0 || x.is_zero()) return x;
    return dmath::round_core(x, 0);
}
decimal round(const decimal& x) {
    if (!x.is_finite()) return x;
    if (x.exponent() >= 0 || x.is_zero()) return x;
    return dmath::round_core(x, 3);
}

// ---- 绝对值 ----
decimal abs(const decimal& v) { return v.abs(); }
decimal fabs(const decimal& v) { return v.abs(); }

// ---- 平方根 / 立方根 ----
decimal sqrt(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_negative_infinity()) return decimal::nan();   // IEEE：sqrt(−∞) = NaN
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    if (x.is_negative()) throw std::domain_error("decimal::sqrt: 负数");
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::sqrt_newton(x, p), decimal::get_config().div_precision);
}
decimal cbrt(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return x;   // 符号随 kind 传播（−∞ → −∞）
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    decimal r = dmath::cbrt_newton(x.abs(), p);
    if (x.is_negative()) r = -r;
    return dmath::round_to(r, decimal::get_config().div_precision);
}

// ---- exp / log 家族 ----
decimal exp(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_negative_infinity()) return {};   // e^−∞ = 0
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    if (x.is_zero()) return decimal(1);
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::exp_core(x, p), decimal::get_config().div_precision);
}
decimal log(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_negative_infinity()) return decimal::nan();   // IEEE：log(−∞) = NaN
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    if (x.is_negative()) throw std::domain_error("decimal::log: 非正数");
    if (x.is_zero()) return decimal::negative_infinity();      // IEEE：log(0) = −∞
    if (x == decimal(1)) return {};
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::log_core(x, p), decimal::get_config().div_precision);
}
decimal log2(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_negative_infinity()) return decimal::nan();
        return x;
    }
    if (x.is_negative()) throw std::domain_error("decimal::log2: 非正数");
    if (x.is_zero()) return decimal::negative_infinity();
    if (x == decimal(1)) return {};
    const long long p = dmath::work_precision();
    const decimal ln2 = dmath::log_core(decimal(2), p);
    return dmath::round_to(dmath::log_core(x, p).divide(ln2, p + 10),
                          decimal::get_config().div_precision);
}
decimal log10(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_negative_infinity()) return decimal::nan();
        return x;
    }
    if (x.is_negative()) throw std::domain_error("decimal::log10: 非正数");
    if (x.is_zero()) return decimal::negative_infinity();
    if (x == decimal(1)) return {};
    const long long p = dmath::work_precision();
    const decimal ln10 = dmath::log_core(decimal(10), p);
    return dmath::round_to(dmath::log_core(x, p).divide(ln10, p + 10),
                          decimal::get_config().div_precision);
}
decimal log1p(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_negative_infinity()) throw std::domain_error("decimal::log1p: x <= -1");
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    const decimal t = decimal(1) + x;
    if (t.is_zero()) return decimal::negative_infinity();
    if (t.is_negative()) throw std::domain_error("decimal::log1p: x <= -1");
    if (x.is_zero()) return {};
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::log_core(t, p), decimal::get_config().div_precision);
}

// ---- 幂 ----
decimal pow(const decimal& base, const decimal& exp) {
    if (exp.is_zero()) return decimal(1);
    if (base.is_nan() || exp.is_nan()) return decimal::nan();
    if (base.is_zero()) {
        if (exp.is_negative()) throw std::invalid_argument("decimal::pow: 0 的负指数");
        return {};
    }
    const decimal one(1);
    const decimal b_abs = base.abs();
    if (exp.is_infinite()) {
        // 无穷指数：|底|>1 → 正指数 ±∞/负指数 0；|底|<1 反之；|底|=1 → 1
        if (b_abs == one) return decimal(1);
        const bool gt1 = b_abs > one;
        const bool pos_exp = !exp.is_negative();   // 无符号无穷按正处理
        const bool to_inf = (gt1 == pos_exp);
        if (exp.is_unsigned_infinity())
            return to_inf ? decimal::unsigned_infinity() : decimal();
        return to_inf ? decimal::positive_infinity() : decimal();
    }
    if (base.is_infinite()) {
        if (exp.is_negative()) return {};   // 无穷的负指数 → 0
        // 正指数：符号 = 底符号 × 指数奇偶；非整数指数视为偶
        if (base.is_unsigned_infinity()) return decimal::unsigned_infinity();
        const bool neg = base.is_negative_infinity() && exp.exponent() == 0 && exp.is_odd();
        return neg ? decimal::negative_infinity() : decimal::positive_infinity();
    }
    if (b_abs == one) {
        if (base.is_negative()) {
            if (exp.exponent() < 0) return decimal::nan();   // (−1)^分数 → NaN
            return exp.is_odd() ? decimal(-1) : decimal(1);
        }
        return decimal(1);
    }
    const bool neg_base = base.is_negative();
    if (neg_base && exp.exponent() < 0) return decimal::nan();   // 负底数非整数指数
    const long long p = dmath::work_precision();
    decimal result = dmath::exp_core(exp * dmath::log_core(b_abs, p + 10), p + 10);
    if (neg_base && exp.is_odd()) result = -result;
    return dmath::round_to(result, decimal::get_config().div_precision);
}

// ---- 三角函数 ----
decimal sin(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return decimal::nan();
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::sin_core(x, p), decimal::get_config().div_precision);
}
decimal cos(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return decimal::nan();
    if (x.is_zero()) return decimal(1);
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::cos_core(x, p), decimal::get_config().div_precision);
}
decimal tan(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return decimal::nan();
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    const decimal s = dmath::sin_core(x, p);
    const decimal c = dmath::cos_core(x, p);
    return dmath::round_to(s.divide(c, p + 10), decimal::get_config().div_precision);
}
decimal asin(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite() || x.abs() > decimal(1))
        throw std::domain_error("decimal::asin: |x| > 1");
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    decimal r = dmath::asin_core(x.abs(), p);
    if (x.is_negative()) r = -r;
    return dmath::round_to(r, decimal::get_config().div_precision);
}
decimal acos(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite() || x.abs() > decimal(1))
        throw std::domain_error("decimal::acos: |x| > 1");
    const long long p = dmath::work_precision();
    const decimal& pi = dmath::pi_cached(p + 10);
    const decimal half_pi = pi.divide(decimal(2), p + 20);
    // acos 不是偶函数：x >= 0 时为 π/2 - asin(|x|)，x < 0 时为 π/2 + asin(|x|)。
    const decimal asin_abs = dmath::asin_core(x.abs(), p);
    const decimal result = x.is_negative() ? half_pi + asin_abs : half_pi - asin_abs;
    return dmath::round_to(result, decimal::get_config().div_precision);
}
decimal atan(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) {
        if (x.is_unsigned_infinity()) return x;
        const long long p = dmath::work_precision();
        const decimal& pi = dmath::pi_cached(p + 10);
        const decimal half_pi = pi.divide(decimal(2), p + 20);
        return dmath::round_to(x.is_negative() ? -half_pi : half_pi,
                              decimal::get_config().div_precision);
    }
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    decimal r = dmath::atan_any(x.abs(), p);
    if (x.is_negative()) r = -r;
    return dmath::round_to(r, decimal::get_config().div_precision);
}
decimal atan2(const decimal& y, const decimal& x) {
    if (x.is_nan() || y.is_nan()) return decimal::nan();
    const long long p = dmath::work_precision();
    const decimal& pi = dmath::pi_cached(p + 10);
    const decimal half_pi = pi.divide(decimal(2), p + 20);
    if (y.is_infinite()) {
        if (y.is_unsigned_infinity()) return decimal::nan();
        return dmath::round_to(y.is_negative() ? -half_pi : half_pi,
                              decimal::get_config().div_precision);
    }
    if (x.is_infinite()) {
        if (x.is_unsigned_infinity()) return decimal::nan();
        if (x.is_negative())
            return dmath::round_to(y.is_negative() ? -pi : pi, decimal::get_config().div_precision);
        return {};
    }
    if (x.is_zero()) {
        if (y.is_zero()) throw std::domain_error("decimal::atan2: 两参数均为 0");
        return dmath::round_to(y.is_negative() ? -half_pi : half_pi,
                              decimal::get_config().div_precision);
    }
    const decimal a = dmath::atan_any(y.abs().divide(x.abs(), p + 20), p);
    decimal result;
    if (x > decimal(0)) {
        result = y.is_negative() ? -a : a;
    } else {
        result = y.is_negative() ? (a - pi) : (pi - a);   // 第二、三象限
    }
    return dmath::round_to(result, decimal::get_config().div_precision);
}

// ---- 双曲函数 ----
decimal sinh(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return x;   // 符号随 kind 传播
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::sinh_core(x, p), decimal::get_config().div_precision);
}
decimal cosh(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return x;   // ±∞ / 无符号无穷 → +∞ / 无符号无穷
    if (x.is_zero()) return decimal(1);
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::cosh_core(x, p), decimal::get_config().div_precision);
}
decimal tanh(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return x.is_negative() ? decimal(-1) : decimal(1);
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    const decimal s = dmath::sinh_core(x, p);
    const decimal c = dmath::cosh_core(x, p);
    return dmath::round_to(s.divide(c, p + 10), decimal::get_config().div_precision);
}
decimal asinh(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_infinite()) return x;   // 符号随 kind 传播
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    const decimal r = x.abs() + dmath::sqrt_newton(x.abs() * x.abs() + decimal(1), p + 20);
    decimal result = dmath::log_core(r, p + 10);
    if (x.is_negative()) result = -result;
    return dmath::round_to(result, decimal::get_config().div_precision);
}
decimal acosh(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.is_positive_infinity()) return x;
    if (x.is_negative_infinity() || x.is_unsigned_infinity() || x < decimal(1))
        throw std::domain_error("decimal::acosh: x < 1");
    const long long p = dmath::work_precision();
    const decimal r = x + dmath::sqrt_newton(x * x - decimal(1), p + 20);
    return dmath::round_to(dmath::log_core(r, p + 10), decimal::get_config().div_precision);
}
decimal atanh(const decimal& x) {
    if (x.is_nan()) return x;
    if (x.abs() >= decimal(1)) throw std::domain_error("decimal::atanh: |x| >= 1");
    if (x.is_zero()) return x;
    const long long p = dmath::work_precision();
    const decimal t = (decimal(1) + x).divide(decimal(1) - x, p + 20);
    return dmath::round_to(dmath::log_core(t, p + 10).divide(decimal(2), p + 10),
                          decimal::get_config().div_precision);
}

// ---- 余数 ----
decimal fmod(const decimal& a, const decimal& b) {
    if (a.is_nan() || b.is_nan()) return decimal::nan();
    if (a.is_infinite() || b.is_zero()) return decimal::nan();
    if (b.is_infinite()) return a;
    if (a.is_zero()) return a;
    const long long p = dmath::work_precision();
    long long qprec = p + 10;
    if (const long long int_d = dmath::quotient_int_digits(a, b); int_d > 0) qprec = std::max(qprec, int_d + 10);
    if (qprec > decimal::get_config().max_output_chars)
        throw std::length_error("decimal::fmod: 商位数过多");
    decimal q = a.divide(b, qprec);
    q = dmath::round_core(q, 0);            // 向零截断（精确，无精度舍入）
    decimal r = a - q * b;
    // 修正：r 调回 (−|b|, |b|) 且符号与 a 一致
    const decimal ab = b.abs();
    for (int k = 0; k < 8 && !r.is_zero(); ++k) {
        if (r.abs() >= ab) { r = r > decimal(0) ? r - ab : r + ab; continue; }
        if ((r > decimal(0)) == (a < decimal(0))) { r = a < decimal(0) ? r - ab : r + ab; }
        break;
    }
    return r;
}
decimal remainder(const decimal& a, const decimal& b) {
    if (a.is_nan() || b.is_nan()) return decimal::nan();
    if (a.is_infinite() || b.is_zero()) return decimal::nan();
    if (b.is_infinite()) return a;
    if (a.is_zero()) return a;
    const long long p = dmath::work_precision();
    long long qprec = p + 10;
    if (const long long int_d = dmath::quotient_int_digits(a, b); int_d > 0) qprec = std::max(qprec, int_d + 10);
    if (qprec > decimal::get_config().max_output_chars)
        throw std::length_error("decimal::remainder: 商位数过多");
    const decimal q = dmath::round_core(a.divide(b, qprec), 3);   // 最近整数（half_up）
    decimal r = a - q * b;
    // 修正：|r| 调回 ≤ |b|/2（/2 在十进制下精确终止）
    const decimal ab = b.abs();
    const decimal half = ab.divide(decimal(2), p + 10);
    for (int k = 0; k < 8 && !r.is_zero(); ++k) {
        if (r.abs() <= half) break;
        r = r > decimal(0) ? r - ab : r + ab;
    }
    return r;
}

// ---- 其他 ----
decimal hypot(const decimal& a, const decimal& b) {
    if (a.is_nan() || b.is_nan()) return decimal::nan();
    if (a.is_infinite() || b.is_infinite()) return decimal::positive_infinity();
    if (a.is_zero()) return b.abs();
    if (b.is_zero()) return a.abs();
    const long long p = dmath::work_precision();
    return dmath::round_to(dmath::sqrt_newton(a * a + b * b, p),
                          decimal::get_config().div_precision);
}

namespace big_math {
    decimal pow(const decimal& base, const decimal& exp) { return ::pow(base, exp); }
    decimal sqrt(const decimal& x) { return ::sqrt(x); }
    decimal cbrt(const decimal& x) { return ::cbrt(x); }
    decimal exp(const decimal& x) { return ::exp(x); }
    decimal log(const decimal& x) { return ::log(x); }
    decimal log2(const decimal& x) { return ::log2(x); }
    decimal log10(const decimal& x) { return ::log10(x); }
    decimal log1p(const decimal& x) { return ::log1p(x); }
    decimal abs(const decimal& v) { return ::abs(v); }
    decimal fabs(const decimal& v) { return ::fabs(v); }
    decimal floor(const decimal& x) { return ::floor(x); }
    decimal ceil(const decimal& x) { return ::ceil(x); }
    decimal trunc(const decimal& x) { return ::trunc(x); }
    decimal round(const decimal& x) { return ::round(x); }
    decimal fmod(const decimal& a, const decimal& b) { return ::fmod(a, b); }
    decimal remainder(const decimal& a, const decimal& b) { return ::remainder(a, b); }
    decimal hypot(const decimal& a, const decimal& b) { return ::hypot(a, b); }
    decimal sin(const decimal& x) { return ::sin(x); }
    decimal cos(const decimal& x) { return ::cos(x); }
    decimal tan(const decimal& x) { return ::tan(x); }
    decimal asin(const decimal& x) { return ::asin(x); }
    decimal acos(const decimal& x) { return ::acos(x); }
    decimal atan(const decimal& x) { return ::atan(x); }
    decimal atan2(const decimal& y, const decimal& x) { return ::atan2(y, x); }
    decimal sinh(const decimal& x) { return ::sinh(x); }
    decimal cosh(const decimal& x) { return ::cosh(x); }
    decimal tanh(const decimal& x) { return ::tanh(x); }
    decimal asinh(const decimal& x) { return ::asinh(x); }
    decimal acosh(const decimal& x) { return ::acosh(x); }
    decimal atanh(const decimal& x) { return ::atanh(x); }
}
