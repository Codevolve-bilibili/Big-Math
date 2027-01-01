// integer.cpp —— integer 非模板成员的统一定义
#include "integer.hpp"

#include <cstdint>

// ---------------- 构造 / 交换 ----------------
void integer::swap(integer& other) noexcept {
    using std::swap;
    swap(mag_, other.mag_);
    swap(neg_, other.neg_);
    swap(kind_, other.kind_);
}

integer::integer(const std::int64_t value) {
    std::uint64_t u = (value < 0)
        ? (std::uint64_t{ 0 } - static_cast<std::uint64_t>(value))
        : static_cast<std::uint64_t>(value);
    while (u != 0) {
        mag_.push_back(static_cast<std::uint32_t>(u & 0xFFFFFFFFu));
        u >>= 32;
    }
    neg_ = (value < 0) && !mag_.empty();
}

integer::integer(const std::string_view s) {
    // 区分「空串」与「只有符号、缺数字」两种错误。
    if (s.empty()) throw std::invalid_argument("integer: 空字符串");
    std::size_t i = 0;
    bool neg = false;
    bool has_sign = false;
    if (s[0] == '+' || s[0] == '-') {
        has_sign = true;
        neg = (s[0] == '-');
        i = 1;
    }
    if (i == s.size()) throw std::invalid_argument("integer: 缺少数字");

    // infinity 解析与 to_string() 一一对应（保证往返自洽）：'-infinity' 为负无穷，
    // '+infinity' 为正无穷，不带符号的 "infinity" 为无符号无穷；
    // 带任意符号的 nan 都解析为 NaN；缩写 inf 不接受（抛 invalid_argument）。
    const std::string_view rest = s.substr(i);
    if (i_equals(rest, "infinity")) {
        kind_ = neg ? kind::negative_infinity
            : (has_sign ? kind::positive_infinity : kind::infinity);
        return;
    }
    if (i_equals(rest, "nan")) {
        kind_ = kind::nan;
        return;
    }

    // 科学计数法 / 带小数点的输入（含 '.' 或 'e'/'E'）：归一化为普通十进制
    // 整数串后递归走下面的原有路径完成构建。负指数由 from_scientific 抛
    // std::invalid_argument（integer 无法表示分数）。
    if (rest.find_first_of(".eE") != std::string_view::npos) {
        *this = from_scientific(rest, neg);
        return;
    }

    const std::size_t len = s.size() - i;
    const std::size_t num_chunks = (len + 8) / 9;
    std::vector<std::uint32_t> chunks(num_chunks);
    for (std::size_t k = 0; k < num_chunks; ++k) {
        const std::size_t end = s.size() - 9 * k;
        const std::size_t start = (end >= i + 9) ? end - 9 : i;
        std::uint32_t val = 0;
        for (std::size_t p = start; p < end; ++p) {
            const auto ch = static_cast<unsigned char>(s[p]);
            if (ch < static_cast<unsigned char>('0') ||
                ch > static_cast<unsigned char>('9'))
                throw std::invalid_argument("integer: 字符串含非法字符");
            val = val * 10u + (ch - static_cast<unsigned char>('0'));
        }
        chunks[num_chunks - 1 - k] = val;
    }

    *this = from_base1_e9(chunks.data(), chunks.size());
    if (neg && !mag_.empty()) this->neg_ = true;
    normalize();
}

// ---------------- 特殊值工厂 ----------------
integer integer::infinity(const int sign) noexcept {
    integer r;
    r.kind_ = (sign < 0) ? kind::negative_infinity : kind::positive_infinity;
    return r;
}
integer integer::positive_infinity() noexcept {
    integer r;
    r.kind_ = kind::positive_infinity;
    return r;
}
integer integer::negative_infinity() noexcept {
    integer r;
    r.kind_ = kind::negative_infinity;
    return r;
}
integer integer::unsigned_infinity() noexcept {
    integer r;
    r.kind_ = kind::infinity;
    return r;
}
integer integer::nan() noexcept {
    integer r;
    r.kind_ = kind::nan;
    return r;
}

// ---------------- 观察 ----------------
bool integer::is_finite() const noexcept { return kind_ == kind::finite; }
bool integer::is_infinite() const noexcept {
    return kind_ == kind::positive_infinity || kind_ == kind::negative_infinity
        || kind_ == kind::infinity;
}
bool integer::is_nan() const noexcept { return kind_ == kind::nan; }
bool integer::is_positive_infinity() const noexcept { return kind_ == kind::positive_infinity; }
bool integer::is_negative_infinity() const noexcept { return kind_ == kind::negative_infinity; }
bool integer::is_unsigned_infinity() const noexcept { return kind_ == kind::infinity; }
bool integer::is_zero() const noexcept {
    return kind_ == kind::finite && mag_.empty();
}
bool integer::is_negative() const noexcept {
    if (kind_ == kind::negative_infinity) return true;
    if (kind_ == kind::positive_infinity || kind_ == kind::nan) return false;
    return neg_ && !mag_.empty();
}
bool integer::is_even() const {
    if (!is_finite()) throw std::domain_error("integer: is_even 非有限值");
    return mag_.empty() || (mag_[0] & 1u) == 0;
}
bool integer::is_odd() const {
    if (!is_finite()) throw std::domain_error("integer: is_odd 非有限值");
    return !mag_.empty() && (mag_[0] & 1u) == 1;
}
integer::operator bool() const noexcept { return !is_zero(); }

std::size_t integer::bit_length() const noexcept {
    if (kind_ != kind::finite) return 0;
    if (mag_.empty()) return 0;
    std::uint32_t top = mag_.back();
    std::size_t bits = (mag_.size() - 1) * 32;
    while (top != 0) { ++bits; top >>= 1; }
    return bits;
}

std::size_t integer::hash() const noexcept {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const std::uint64_t x) {
        h ^= x;
        h *= 1099511628211ull;
        };
    mix(static_cast<std::uint64_t>(kind_));
    mix(neg_);
    mix(mag_.size());
    for (const auto limb : mag_) mix(limb);
    return h;
}

std::string integer::to_string() const {
    switch (kind_) {
        case kind::positive_infinity: return "+Infinity";
        case kind::negative_infinity: return "-Infinity";
        case kind::infinity:         return "Infinity";
        case kind::nan:              return "NaN";
        case kind::finite:           break;
    }
    if (mag_.empty()) return "0";
    std::vector<std::uint32_t> v = mag_;
    std::string out;
    // 每个 32 位 limb 最多产生 10 位十进制数字，一次 reserve 避免反复扩容
    out.reserve(mag_.size() * 10 + 2);
    while (!v.empty()) {
        std::uint64_t rem = 0;
        for (std::size_t i = v.size(); i-- > 0;) {
            constexpr std::uint32_t chunk = 1'000'000'000;
            const std::uint64_t cur = (rem << 32) | v[i];
            v[i] = static_cast<std::uint32_t>(cur / chunk);
            rem = cur % chunk;
        }
        while (!v.empty() && v.back() == 0) v.pop_back();
        auto r = static_cast<std::uint32_t>(rem);
        for (int k = 0; k < 9 && (!v.empty() || r != 0); ++k) {
            out.push_back(static_cast<char>('0' + r % 10u));
            r /= 10u;
        }
    }
    if (neg_) out.push_back('-');
    std::ranges::reverse(out);
    return out;
}

std::string integer::to_scientific_string() const {
    switch (kind_) {
        case kind::positive_infinity: return "+Infinity";
        case kind::negative_infinity: return "-Infinity";
        case kind::infinity:         return "Infinity";
        case kind::nan:              return "NaN";
        case kind::finite:           break;
    }
    const std::string s = to_string();
    if (s == "0") return "0E+0";
    const std::size_t start = (s[0] == '-') ? 1 : 0;
    // 去掉尾数部分的十进制尾随 0（有效数字尾部不含 0），如 10^30 → "1E+30"
    const std::size_t last = s.find_last_not_of('0');
    std::string out;
    out.reserve(s.size() + 8);
    if (start == 1) out += '-';
    out += s[start];
    if (last > start) {
        out += '.';
        out += s.substr(start + 1, last - start);
    }
    out += "E+";
    out += std::to_string(static_cast<long long>(s.size() - start - 1));
    return out;
}

// ---------------- 一元运算 ----------------
integer integer::operator+() const { return *this; }

integer integer::operator-() const {
    if (kind_ == kind::nan) return *this;
    integer r = *this;
    if (r.kind_ == kind::positive_infinity)      r.kind_ = kind::negative_infinity;
    else if (r.kind_ == kind::negative_infinity) r.kind_ = kind::positive_infinity;
    else if (!r.mag_.empty())                   r.neg_ = !r.neg_;
    return r;
}

integer& integer::operator++() { return *this += integer(1); }
integer integer::operator++(int) { integer t = *this; ++(*this); return t; }
integer& integer::operator--() { return *this -= integer(1); }
integer integer::operator--(int) { integer t = *this; --(*this); return t; }

// ---------------- 复合赋值 ----------------
integer& integer::operator+=(const integer& rhs) {
    if (is_nan() || rhs.is_nan()) { *this = nan(); return *this; }
    if (is_infinite() || rhs.is_infinite()) {
        // 无穷参与加法时一律保留符号：单个无穷即结果本身（有限值 + (-∞) = -∞），
        // 同类无穷相加不变；异类无穷（含无符号与 ±∞）相加 → NaN。
        if (is_infinite() && rhs.is_infinite()) {
            if (kind_ == rhs.kind_) return *this;
            *this = nan();
            return *this;
        }
        if (rhs.is_infinite()) *this = rhs;
        return *this;
    }
    if (neg_ == rhs.neg_) {
        // 先取符号再赋值：rhs 可能与 *this 是同一对象（如 a += a），
        // 赋值后 rhs.neg_ 已被覆盖，不能此时再读。
        const bool sgn = neg_;
        *this = add_mag(*this, rhs);
        this->neg_ = sgn;
    } else {
        const bool sgn = neg_;
        if (const auto cmp = cmp_mag(*this, rhs); cmp == std::strong_ordering::equal) {
            mag_.clear(); neg_ = false;
        } else if (cmp == std::strong_ordering::greater) {
            *this = sub_mag(*this, rhs);
            this->neg_ = sgn;
        } else {
            *this = sub_mag(rhs, *this);
            this->neg_ = rhs.neg_;
        }
    }
    normalize();
    return *this;
}

integer& integer::operator-=(const integer& rhs) {
    if (is_nan() || rhs.is_nan()) { *this = nan(); return *this; }
    if (is_infinite() || rhs.is_infinite()) {
        if (is_infinite() && rhs.is_infinite()) {
            // 同类无穷相减 → NaN（如 +∞ - (+∞)）；无符号无穷与 ±∞ 是异类 → NaN；
            // 异号的有符号无穷相减 = 被减数本身（+∞ - (-∞) = +∞，-∞ - (+∞) = -∞）。
            if (kind_ == rhs.kind_) { *this = nan(); return *this; }
            if (is_unsigned_infinity() || rhs.is_unsigned_infinity()) {
                *this = nan();
                return *this;
            }
            return *this;
        }
        if (rhs.is_infinite()) {
            // 有限值 - 有符号无穷 = 反号的无穷（3 - (+∞) = -∞，3 - (-∞) = +∞）；
            // 有限值 - 无符号无穷 = 无符号无穷（无符号无穷没有符号可保留）。
            *this = rhs.is_unsigned_infinity() ? unsigned_infinity() : -rhs;
            return *this;
        }
        return *this;  // this 是无穷，减去有限值仍为自身
    }
    return *this += (-rhs);
}

integer& integer::operator*=(const integer& rhs) {
    if (is_nan() || rhs.is_nan()) { *this = nan(); return *this; }
    if (is_infinite() || rhs.is_infinite()) {
        const bool this_zero = is_finite() && mag_.empty();
        const bool rhs_zero = rhs.is_finite() && rhs.mag_.empty();
        if (this_zero || rhs_zero) { *this = nan(); return *this; }  // 无穷 × 0 → NaN
        // 无符号无穷没有符号可保留：参与乘法时结果仍是无符号无穷（刻意例外）。
        if (is_unsigned_infinity() || rhs.is_unsigned_infinity()) {
            kind_ = kind::infinity;
            mag_.clear();
            neg_ = false;   // 符号已含在 kind_ 里，残留 neg_ 会破坏 hash 与 == 的一致性
            return *this;
        }
        const bool result_neg = is_negative() != rhs.is_negative();
        kind_ = result_neg ? kind::negative_infinity : kind::positive_infinity;
        mag_.clear();
        neg_ = false;       // 同上：kind_ 已表达符号，neg_ 必须复位
        return *this;
    }
    const bool sgn = (neg_ != rhs.neg_);
    *this = mul_mag(*this, rhs);
    this->neg_ = sgn && !this->mag_.empty();
    return *this;
}

integer& integer::operator/=(const integer& rhs) {
    if (is_nan() || rhs.is_nan()) { *this = nan(); return *this; }
    if (is_infinite() && rhs.is_infinite()) { *this = nan(); return *this; }
    if (is_infinite()) {
        // 无符号无穷除以任何有限值（含 0）仍为无符号无穷。
        if (is_unsigned_infinity()) {
            kind_ = kind::infinity;
            mag_.clear();
            neg_ = false;
            return *this;
        }
        const bool result_neg = is_negative() != rhs.is_negative();
        kind_ = result_neg ? kind::negative_infinity : kind::positive_infinity;
        mag_.clear();
        neg_ = false;       // kind_ 已表达符号，neg_ 必须复位，避免 hash 与 == 不一致
        return *this;
    }
    if (rhs.is_infinite()) { *this = integer{}; return *this; }  // 有限值 / 无穷 → 0
    if (rhs.mag_.empty()) {
        // 【刻意例外】除以零产生的是「无符号无穷」，不属于 ±∞，也不保留被除数
        // 的符号：0 / 0 → NaN；有限非零值 / 0（无论正负）→ 无符号 Infinity。
        if (mag_.empty()) { *this = nan(); return *this; }
        kind_ = kind::infinity;
        mag_.clear();
        neg_ = false;
        return *this;
    }
    const bool sgn = (neg_ != rhs.neg_);
    integer q, r;
    div_mod_mag(*this, rhs, q, r);
    *this = std::move(q);
    this->neg_ = sgn && !this->mag_.empty();
    return *this;
}

integer& integer::operator%=(const integer& rhs) {
    if (is_nan() || rhs.is_nan()) { *this = nan(); return *this; }
    if (is_infinite()) { *this = nan(); return *this; }
    if (rhs.is_infinite())       return *this;
    if (rhs.mag_.empty()) {
        *this = nan();
        return *this;
    }
    const bool sgn = neg_;
    integer q, r;
    div_mod_mag(*this, rhs, q, r);
    *this = std::move(r);
    this->neg_ = sgn && !this->mag_.empty();
    return *this;
}

// ---------------- 二元运算 ----------------
[[nodiscard]] integer operator+(integer lhs, const integer& rhs) { return lhs += rhs; }
[[nodiscard]] integer operator-(integer lhs, const integer& rhs) { return lhs -= rhs; }
[[nodiscard]] integer operator*(integer lhs, const integer& rhs) { return lhs *= rhs; }
[[nodiscard]] integer operator/(integer lhs, const integer& rhs) { return lhs /= rhs; }
[[nodiscard]] integer operator%(integer lhs, const integer& rhs) { return lhs %= rhs; }

// ---------------- 比较 ----------------
[[nodiscard]] bool operator==(const integer& a, const integer& b) {
    if (a.is_nan() || b.is_nan()) return false;
    if (a.kind_ != b.kind_) return false;
    if (a.is_finite()) return a.neg_ == b.neg_
        && integer::cmp_mag(a, b) == std::strong_ordering::equal;
    return true;
}

[[nodiscard]] std::partial_ordering operator<=>(const integer& a, const integer& b) {
    if (a.is_nan() || b.is_nan()) return std::partial_ordering::unordered;

    // 无符号无穷大于一切有限值，与正、负无穷之间两两无序（unordered）。
    if (a.is_infinite() && b.is_infinite()) {
        if (a.kind_ == b.kind_) return std::partial_ordering::equivalent;
        if (a.is_unsigned_infinity() || b.is_unsigned_infinity())
            return std::partial_ordering::unordered;
        return a.kind_ == integer::kind::negative_infinity
            ? std::partial_ordering::less : std::partial_ordering::greater;
    }
    if (a.is_infinite())
        return a.kind_ == integer::kind::negative_infinity
        ? std::partial_ordering::less : std::partial_ordering::greater;
    if (b.is_infinite())
        return (b.kind_ == integer::kind::positive_infinity || b.is_unsigned_infinity())
        ? std::partial_ordering::less : std::partial_ordering::greater;

    if (a.neg_ != b.neg_)
        return a.neg_ ? std::partial_ordering::less : std::partial_ordering::greater;
    const auto c = integer::cmp_mag(a, b);
    if (c == std::strong_ordering::equal) return std::partial_ordering::equivalent;
    bool a_less = (c == std::strong_ordering::less);
    if (a.neg_) a_less = !a_less;
    return a_less ? std::partial_ordering::less : std::partial_ordering::greater;
}

// ---------------- 流 ----------------
std::ostream& operator<<(std::ostream& os, const integer& v) {
    return os << v.to_string();
}
std::istream& operator>>(std::istream& is, integer& v) {
    std::string tok;
    if (!(is >> tok)) return is;
    try {
        v = integer(tok);
    } catch (const std::invalid_argument&) {
        is.setstate(std::ios_base::failbit);
    } catch (const std::overflow_error&) {
        is.setstate(std::ios_base::failbit);
    } catch (const std::length_error&) {
        is.setstate(std::ios_base::failbit);
    }
    return is;
}

// ---------------- 附加功能 ----------------
integer integer::abs() const {
    if (is_nan()) return *this;
    if (is_unsigned_infinity()) return unsigned_infinity();
    if (is_infinite()) return positive_infinity();
    integer r = *this;
    r.neg_ = false;
    return r;
}

integer integer::pow(std::int64_t e) const {
    if (e == 0) return integer(1);   // NaN^0 = 1, ±inf^0 = 1, x^0 = 1
    if (is_nan()) return nan();
    if (e < 0) {
        if (is_zero()) throw std::invalid_argument("integer::pow: 0^负数");
        if (is_finite() && mag_.size() == 1 && mag_[0] == 1) {
            integer r(1);
            if (neg_ && (e % 2 != 0)) r.neg_ = true;
            return r;
        }
        return integer{};   // |base|>1 时向下取整为 0
    }
    if (is_infinite()) {
        // 符号保留：(-∞) 的奇次 = -∞、偶次 = +∞；(+∞) 的任何正次 = +∞；
        // 无符号无穷（没有符号）仍为无符号无穷。
        if (is_unsigned_infinity()) return unsigned_infinity();
        if (is_negative_infinity() && (e & 1)) return negative_infinity();
        return positive_infinity();
    }
    if (is_zero()) return integer{};
    integer result(1);
    integer base_there = *this;
    while (e > 0) {
        if (e & 1) result *= base_there;
        e >>= 1;
        if (e > 0) base_there *= base_there;
    }
    return result;
}

integer integer::gcd(const integer& other) const {
    if (is_nan() || other.is_nan()) return nan();
    if (is_infinite() || other.is_infinite()) return positive_infinity();
    integer a = this->abs();
    integer b = other.abs();
    while (!b.is_zero()) {
        integer r = a % b;
        a = std::move(b);
        b = std::move(r);
    }
    return a;
}

integer integer::lcm(const integer& other) const {
    if (is_nan() || other.is_nan()) return nan();
    if (is_infinite() || other.is_infinite()) return positive_infinity();
    if (is_zero() || other.is_zero()) return integer{};
    return (this->abs() / this->gcd(other) * other.abs());
}

std::int64_t integer::to_int64() const {
    if (!is_finite()) throw std::overflow_error("integer::to_int64: 非有限值");
    if (mag_.size() > 2) throw std::overflow_error("integer::to_int64: 超出 64 位整数范围");
    std::uint64_t u = 0;
    for (std::size_t i = mag_.size(); i-- > 0;)
        u = (u << 32) | mag_[i];
    if (neg_) {
        if (u > (std::uint64_t{ 1 } << 63))
            throw std::overflow_error("integer::to_int64: 超出 64 位整数范围");
        if (u == (std::uint64_t{ 1 } << 63))
            return std::numeric_limits<std::int64_t>::min();
        return -static_cast<std::int64_t>(u);
    }
    if (u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        throw std::overflow_error("integer::to_int64: 超出 64 位整数范围");
    return static_cast<std::int64_t>(u);
}

int integer::to_int() const {
    return to_integer<int>("to_int", "int");
}
unsigned int integer::to_uint() const {
    return to_integer<unsigned int>("to_uint", "unsigned int");
}
long integer::to_long() const {
    return to_integer<long>("to_long", "long");
}
unsigned long integer::to_ulong() const {
    return to_integer<unsigned long>("to_ulong", "unsigned long");
}
long long integer::to_long_long() const {
    return to_integer<long long>("to_long_long", "long long");
}

double integer::to_double() const {
    return to_floating<double>("to_double", "double");
}
long double integer::to_long_double() const {
    return to_floating<long double>("to_long_double", "long double");
}

// ---------------- 私有工具 ----------------
void integer::normalize() noexcept {
    if (kind_ != kind::finite) return;
    while (!mag_.empty() && mag_.back() == 0) mag_.pop_back();
    if (mag_.empty()) neg_ = false;
}

integer integer::from_scientific(std::string_view body, bool neg) {
    std::string digits;
    std::size_t frac_len = 0;
    bool seen_digit = false, seen_dot = false;
    std::size_t i = 0;
    for (; i < body.size(); ++i) {
        const char c = body[i];
        if (c >= '0' && c <= '9') {
            digits.push_back(c);
            if (seen_dot) ++frac_len;
            seen_digit = true;
        } else if (c == '.' && !seen_dot) {
            seen_dot = true;
        } else if (c == 'e' || c == 'E') {
            break;
        } else {
            throw std::invalid_argument("integer: 字符串含非法字符");
        }
    }
    if (!seen_digit) throw std::invalid_argument("integer: 缺少数字");

    // 指数部分（可带显式符号）；非法字符抛 invalid_argument，
    // 提前限幅避免后续 i64 运算溢出（10^15 位远超实际可用范围）。
    long long exp_val = 0;
    if (i < body.size()) {
        ++i;  // 跳过 'e' / 'E'
        bool exp_neg = false;
        if (i < body.size() && (body[i] == '+' || body[i] == '-')) {
            exp_neg = (body[i] == '-');
            ++i;
        }
        if (i == body.size())
            throw std::invalid_argument("integer: 科学计数法缺少指数");
        for (; i < body.size(); ++i) {
            const char c = body[i];
            if (c < '0' || c > '9')
                throw std::invalid_argument("integer: 科学计数法指数非法");
            if (exp_val > 1'000'000'000'000'000LL / 10)
                throw std::overflow_error("integer: 科学计数法指数过大");
            exp_val = exp_val * 10 + (c - '0');
        }
        if (exp_neg) exp_val = -exp_val;
    }

    // 去掉前导 0；全 0 直接得 0（符号归一化由主构造完成）
    const std::size_t p = digits.find_first_not_of('0');
    if (p == std::string::npos) return integer{};

    // integer 无法表示分数：显式负指数直接拒绝
    if (exp_val < 0)
        throw std::invalid_argument("integer: 科学计数法指数不能为负");

    // scale = 指数 - 小数位数：值为 digits × 10^scale
    if (const long long scale = exp_val - static_cast<long long>(frac_len); scale < 0) {
        // 负 scale 需能整除：末尾 |scale| 位必须全为 0（不足则必然带小数）
        const auto k = static_cast<std::size_t>(-scale);
        if (k >= digits.size() - p ||
            digits.find_first_not_of('0', digits.size() - k) != std::string::npos)
            throw std::invalid_argument("integer: 科学计数法结果不是整数");
        digits.erase(digits.size() - k);
        digits.erase(0, p);
    } else {
        if (constexpr long long k_max_scale = 1'000'000; scale > k_max_scale)
            throw std::length_error("integer: 科学计数法结果过大");
        digits.erase(0, p);
        digits.append(static_cast<std::size_t>(scale), '0');
    }

    if (neg) digits.insert(digits.begin(), '-');
    // 纯十进制串（无 '.'/'e'），走主构造原有路径，不会再次进入本函数
    return integer(std::string_view(digits));
}

bool integer::i_equals(std::string_view a, const std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + 32);
        if (ca != cb) return false;
    }
    return true;
}

integer integer::from_base1_e9(const std::uint32_t* chunks, std::size_t n) {
    if (n == 0) return integer{};
    if (n == 1) return integer(static_cast<std::int64_t>(chunks[0]));
    const std::size_t mid = n / 2;
    const integer left = from_base1_e9(chunks, mid);
    const integer right = from_base1_e9(chunks + mid, n - mid);
    const integer mult = pow_of10_times9(n - mid);
    return left * mult + right;
}

integer integer::pow_of10_times9(std::size_t k) {
    integer result(1);
    integer base_there(1'000'000'000LL);
    while (k > 0) {
        if (k & 1) result *= base_there;
        k >>= 1;
        if (k > 0) base_there *= base_there;
    }
    return result;
}

std::strong_ordering integer::cmp_mag(const integer& a, const integer& b) noexcept {
    if (a.mag_.size() != b.mag_.size())
        return a.mag_.size() < b.mag_.size()
        ? std::strong_ordering::less : std::strong_ordering::greater;
    for (std::size_t i = a.mag_.size(); i-- > 0;)
        if (a.mag_[i] != b.mag_[i])
            return a.mag_[i] < b.mag_[i]
            ? std::strong_ordering::less : std::strong_ordering::greater;
    return std::strong_ordering::equal;
}

integer integer::add_mag(const integer& a, const integer& b) {
    integer r;
    r.mag_.reserve(std::max(a.mag_.size(), b.mag_.size()) + 1);
    std::uint64_t carry = 0;
    const std::size_t n = std::max(a.mag_.size(), b.mag_.size());
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint64_t x = (i < a.mag_.size()) ? a.mag_[i] : 0;
        const std::uint64_t y = (i < b.mag_.size()) ? b.mag_[i] : 0;
        const std::uint64_t s = x + y + carry;
        r.mag_.push_back(static_cast<std::uint32_t>(s & 0xFFFFFFFFu));
        carry = s >> 32;
    }
    if (carry != 0) r.mag_.push_back(static_cast<std::uint32_t>(carry));
    return r;
}

integer integer::sub_mag(const integer& a, const integer& b) {
    integer r;
    r.mag_.resize(a.mag_.size());
    std::int64_t borrow = 0;
    for (std::size_t i = 0; i < a.mag_.size(); ++i) {
        const std::int64_t x = a.mag_[i];
        const std::int64_t y = (i < b.mag_.size()) ? b.mag_[i] : 0;
        if (const std::int64_t d = x - y - borrow; d < 0) {
            r.mag_[i] = static_cast<std::uint32_t>(d + static_cast<std::int64_t>(base));
            borrow = 1;
        } else {
            r.mag_[i] = static_cast<std::uint32_t>(d);
            borrow = 0;
        }
    }
    r.normalize();
    return r;
}

integer integer::mul_mag_schoolbook(const integer& a, const integer& b) {
    if (a.mag_.empty() || b.mag_.empty()) return integer{};
    integer r;
    r.mag_.assign(a.mag_.size() + b.mag_.size(), 0);
    for (std::size_t i = 0; i < a.mag_.size(); ++i) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; j < b.mag_.size(); ++j) {
            const std::uint64_t cur = static_cast<std::uint64_t>(a.mag_[i]) * b.mag_[j]
                + r.mag_[i + j] + carry;
            r.mag_[i + j] = static_cast<std::uint32_t>(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        r.mag_[i + b.mag_.size()] = static_cast<std::uint32_t>(carry);
    }
    r.normalize();
    return r;
}

void integer::add_shifted_mag(std::vector<std::uint32_t>& r,
                            const std::vector<std::uint32_t>& p, const std::size_t off) {
    std::uint64_t carry = 0;
    std::size_t i = 0;
    for (; i < p.size(); ++i) {
        const std::uint64_t cur = static_cast<std::uint64_t>(r[off + i]) + p[i] + carry;
        r[off + i] = static_cast<std::uint32_t>(cur & 0xFFFFFFFFu);
        carry = cur >> 32;
    }
    for (std::size_t k = off + i; carry != 0; ++k) {
        const std::uint64_t cur = static_cast<std::uint64_t>(r[k]) + carry;
        r[k] = static_cast<std::uint32_t>(cur & 0xFFFFFFFFu);
        carry = cur >> 32;
    }
}

integer integer::mul_mag_karatsuba(const integer& a, const integer& b) {
    const integer* pa = &a;
    const integer* pb = &b;
    if (pa->mag_.size() < pb->mag_.size()) std::swap(pa, pb);
    if (const std::size_t n = pb->mag_.size(); n <= k_karatsuba_threshold) return mul_mag_schoolbook(*pa, *pb);
    const std::size_t k = pa->mag_.size() / 2;
    const std::size_t kb = std::min(k, pb->mag_.size());
    integer a0, a1, b0, b1;
    a0.mag_.assign(pa->mag_.begin(), pa->mag_.begin() + static_cast<std::ptrdiff_t>(k));
    a1.mag_.assign(pa->mag_.begin() + static_cast<std::ptrdiff_t>(k), pa->mag_.end());
    b0.mag_.assign(pb->mag_.begin(), pb->mag_.begin() + static_cast<std::ptrdiff_t>(kb));
    b1.mag_.assign(pb->mag_.begin() + static_cast<std::ptrdiff_t>(kb), pb->mag_.end());
    integer z0 = mul_mag_karatsuba(a0, b0);
    integer z2 = mul_mag_karatsuba(a1, b1);
    integer as = add_mag(a0, a1);      // 和最大 k+1 limb
    integer bs = add_mag(b0, b1);
    integer z1 = mul_mag_karatsuba(as, bs);
    z1 = sub_mag(z1, z0);              // z1 - z0 ≥ z2，两次减法都不会出现负中间结果
    z1 = sub_mag(z1, z2);
    integer r;
    r.mag_.assign(pa->mag_.size() + pb->mag_.size(), 0);
    std::ranges::copy(z0.mag_, r.mag_.begin()); // std::copy(z0.mag_.begin(), z0.mag_.end(), r.mag_.begin());
    add_shifted_mag(r.mag_, z1.mag_, k);
    add_shifted_mag(r.mag_, z2.mag_, 2 * k);
    r.normalize();
    return r;
}

integer integer::mul_mag_parallel(const integer& a, const integer& b) {
    const integer& lng = (a.mag_.size() >= b.mag_.size()) ? a : b;
    const integer& sht = (a.mag_.size() >= b.mag_.size()) ? b : a;
    unsigned mt = get_config().max_threads;
    if (mt < 1) mt = 1;                       // 防御：max_threads < 1 视为 1
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;                      // 无法获知核数时回退 4
    const unsigned T = std::min({ mt, hw,
        static_cast<unsigned>(lng.mag_.size()) });
    if (T <= 1) return mul_mag_karatsuba(a, b); // 切块无意义，退回单线程
    const std::size_t block = (lng.mag_.size() + T - 1) / T;
    std::vector<std::future<std::vector<std::uint32_t>>> futs;
    futs.reserve(T);
    for (unsigned t = 0; t < T; ++t) {
        const std::size_t lo = static_cast<std::size_t>(t) * block;
        if (lo >= lng.mag_.size()) break;
        const std::size_t hi = std::min(lo + block, lng.mag_.size());
        // 线程内跑纯单线程 Karatsuba；块与整个 sht 都是只读共享，无数据竞争
        futs.push_back(std::async(std::launch::async, [&lng, &sht, lo, hi] {
            integer blk;
            blk.mag_.assign(lng.mag_.begin() + static_cast<std::ptrdiff_t>(lo),
                            lng.mag_.begin() + static_cast<std::ptrdiff_t>(hi));
            return mul_mag_karatsuba(blk, sht).mag_;
        }));
    }
    integer r;
    r.mag_.assign(a.mag_.size() + b.mag_.size(), 0);
    for (unsigned t = 0; t < futs.size(); ++t) {
        std::vector<std::uint32_t> part = futs[t].get();  // 异常在此重新抛出
        add_shifted_mag(r.mag_, part, static_cast<std::size_t>(t) * block);
    }
    r.normalize();
    return r;
}

integer integer::mul_mag(const integer& a, const integer& b) {
    if (a.mag_.empty() || b.mag_.empty()) return integer{};
    std::int64_t thr = get_config().mul_thread_threshold;
    if (thr < 1) thr = 1;                     // 防御：阈值 < 1 视为 1
    if (static_cast<std::int64_t>(std::min(a.mag_.size(), b.mag_.size())) > thr)
        return mul_mag_parallel(a, b);
    return mul_mag_karatsuba(a, b);
}

void integer::div_mod_mag(const integer& a, const integer& b, integer& q, integer& r) {
    if (b.mag_.empty()) throw std::invalid_argument("integer: 除数为 0");
    q = integer{};
    r = integer{};

    if (cmp_mag(a, b) == std::strong_ordering::less) {
        r.mag_ = a.mag_;
        return;
    }

    if (b.mag_.size() == 1) {
        const std::uint32_t v = b.mag_[0];
        q.mag_.assign(a.mag_.size(), 0);
        std::uint64_t rem = 0;
        for (std::size_t i = a.mag_.size(); i-- > 0;) {
            const std::uint64_t cur = (rem << 32) | a.mag_[i];
            q.mag_[i] = static_cast<std::uint32_t>(cur / v);
            rem = cur % v;
        }
        q.normalize();
        if (rem != 0) r.mag_.push_back(static_cast<std::uint32_t>(rem));
        return;
    }

    knuth_div_mod(a.mag_, b.mag_, q.mag_, r.mag_);
    q.normalize();
    r.normalize();
}

void integer::knuth_div_mod(const std::vector<std::uint32_t>& u_in,
                          const std::vector<std::uint32_t>& v_in,
                          std::vector<std::uint32_t>& q,
                          std::vector<std::uint32_t>& r) {
    const std::size_t n = v_in.size();
    const std::size_t m = u_in.size() - n;

    int s = 0;
    {
        std::uint32_t top = v_in.back();
        while ((top & 0x80000000u) == 0) { top <<= 1; ++s; }
    }

    std::vector<std::uint32_t> v(n);
    if (s == 0) {
        v = v_in;
    } else {
        std::uint32_t carry = 0;
        for (std::size_t i = 0; i < n; ++i) {
            v[i] = (v_in[i] << s) | carry;
            carry = v_in[i] >> (32 - s);
        }
    }

    std::vector<std::uint32_t> u(m + n + 1, 0);
    if (s == 0) {
        std::ranges::copy(u_in, u.begin()); // std::copy(u_in.begin(), u_in.end(), u.begin());
    } else {
        std::uint32_t carry = 0;
        for (std::size_t i = 0; i < u_in.size(); ++i) {
            u[i] = (u_in[i] << s) | carry;
            carry = u_in[i] >> (32 - s);
        }
        u[u_in.size()] = carry;
    }

    q.assign(m + 1, 0);

    constexpr std::uint64_t b = std::uint64_t{ 1 } << 32;

    for (std::size_t j = m + 1; j-- > 0;) {
        const std::uint64_t num = (static_cast<std::uint64_t>(u[j + n]) << 32) | u[j + n - 1];
        std::uint64_t qhat = num / v[n - 1];
        std::uint64_t rhat = num % v[n - 1];

        while (qhat >= b ||
               (rhat < b && qhat * v[n - 2] >((rhat << 32) | u[j + n - 2]))) {
            --qhat;
            rhat += v[n - 1];
        }

        std::uint64_t carry = 0;
        std::int64_t  borrow = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint64_t p = qhat * v[i] + carry;
            carry = p >> 32;
            std::int64_t t = static_cast<std::int64_t>(u[i + j])
                - static_cast<std::int64_t>(p & 0xFFFFFFFFULL)
                - borrow;
            if (t < 0) { t += static_cast<std::int64_t>(b); borrow = 1; } else { borrow = 0; }
            u[i + j] = static_cast<std::uint32_t>(t);
        }
        std::int64_t t = static_cast<std::int64_t>(u[j + n])
            - static_cast<std::int64_t>(carry) - borrow;

        if (t < 0) {
            t += static_cast<std::int64_t>(b);
            u[j + n] = static_cast<std::uint32_t>(t);
            --qhat;
            std::uint64_t c = 0;
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint64_t sum = static_cast<std::uint64_t>(u[i + j]) + v[i] + c;
                u[i + j] = static_cast<std::uint32_t>(sum);
                c = sum >> 32;
            }
            u[j + n] += static_cast<std::uint32_t>(c);
        } else {
            u[j + n] = static_cast<std::uint32_t>(t);
        }

        q[j] = static_cast<std::uint32_t>(qhat);
    }

    r.assign(n, 0);
    if (s == 0) {
        for (std::size_t i = 0; i < n; ++i) r[i] = u[i];
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint32_t hi = (i + 1 < n) ? u[i + 1] : 0;
            r[i] = (u[i] >> s) | (hi << (32 - s));
        }
    }
}

// ================= 自由数学函数定义 =================
integer pow(const integer& base, const integer& exp) {
    if (exp.is_zero()) return integer(1);            // x^0 = 1（含 NaN / 无穷底）
    if (base.is_nan() || exp.is_nan()) return integer::nan();
    if (base.is_zero()) {
        // 与成员 pow 一致：0 的负指数抛 invalid_argument
        if (exp.is_negative()) throw std::invalid_argument("integer::pow: 0^负数");
        return integer{};
    }
    if (exp.is_finite()) {
        try {
            return base.pow(exp.to_int64());         // 语义基准路径（超范围抛 overflow_error）
        } catch (const std::overflow_error&) {
            // 指数超出 std::int64_t：按下面的极限语义继续
        }
        if (base.abs() == integer(1)) return integer(1);
        if (exp.is_negative()) return integer{};
        return integer::positive_infinity();
    }
    // 无穷指数
    if (base.abs() == integer(1)) return integer(1);
    if (exp.is_negative_infinity()) return integer{}; // |底|>1：0
    if (exp.is_positive_infinity()) return integer::positive_infinity();
    return integer::unsigned_infinity();             // 无符号无穷指数：无符号无穷
}

integer sqrt(const integer& n) {
    if (n.is_nan()) return integer::nan();
    if (n.is_infinite())
        return n.is_unsigned_infinity() ? integer::unsigned_infinity() : integer::positive_infinity();
    if (n.is_negative()) throw std::domain_error("integer::sqrt: 负数");
    if (n.is_zero()) return integer{};
    integer x = integer(2).pow(static_cast<std::int64_t>((n.bit_length() + 1) / 2));
    while (true) {
        integer y = (x + n / x) / integer(2);
        if (y >= x) break;      // 单调下降触碰不动点：x 即下取整平方根
        x = std::move(y);
    }
    return x;
}

integer abs(const integer& v) { return v.abs(); }
integer fabs(const integer& v) { return v.abs(); }

integer gcd(const integer& a, const integer& b) { return a.gcd(b); }
integer lcm(const integer& a, const integer& b) { return a.lcm(b); }

namespace big_math {
    integer pow(const integer& base, const integer& exp) { return ::pow(base, exp); }
    integer sqrt(const integer& n) { return ::sqrt(n); }
    integer abs(const integer& v) { return ::abs(v); }
    integer fabs(const integer& v) { return ::fabs(v); }
    integer gcd(const integer& a, const integer& b) { return ::gcd(a, b); }
    integer lcm(const integer& a, const integer& b) { return ::lcm(a, b); }
}
