// integer.cpp —— Integer 非模板成员的统一定义
#include "integer.hpp"

#include <cstdint>

// ---------------- 构造 / 交换 ----------------
void Integer::swap(Integer& other) noexcept {
    using std::swap;
    swap(mag_, other.mag_);
    swap(neg_, other.neg_);
    swap(kind_, other.kind_);
}

Integer::Integer(std::int64_t value) {
    std::uint64_t u = (value < 0)
        ? (std::uint64_t{ 0 } - static_cast<std::uint64_t>(value))
        : static_cast<std::uint64_t>(value);
    while (u != 0) {
        mag_.push_back(static_cast<std::uint32_t>(u & 0xFFFFFFFFu));
        u >>= 32;
    }
    neg_ = (value < 0) && !mag_.empty();
}

Integer::Integer(std::string_view s) {
    // 区分「空串」与「只有符号、缺数字」两种错误。
    if (s.empty()) throw std::invalid_argument("Integer: 空字符串");
    std::size_t i = 0;
    bool neg = false;
    bool hasSign = false;
    if (s[0] == '+' || s[0] == '-') {
        hasSign = true;
        neg = (s[0] == '-');
        i = 1;
    }
    if (i == s.size()) throw std::invalid_argument("Integer: 缺少数字");

    // infinity 解析与 toString() 一一对应（保证往返自洽）：'-infinity' 为负无穷，
    // '+infinity' 为正无穷，不带符号的 "infinity" 为无符号无穷；
    // 带任意符号的 nan 都解析为 NaN；缩写 inf 不接受（抛 invalid_argument）。
    std::string_view rest = s.substr(i);
    if (iequals(rest, "infinity")) {
        kind_ = neg ? Kind::NegativeInfinity
            : (hasSign ? Kind::PositiveInfinity : Kind::Infinity);
        return;
    }
    if (iequals(rest, "nan")) {
        kind_ = Kind::NaN;
        return;
    }

    // 科学计数法 / 带小数点的输入（含 '.' 或 'e'/'E'）：归一化为普通十进制
    // 整数串后递归走下面的原有路径完成构建。负指数由 fromScientific 抛
    // std::invalid_argument（Integer 无法表示分数）。
    if (rest.find_first_of(".eE") != std::string_view::npos) {
        *this = fromScientific(rest, neg);
        return;
    }

    const std::size_t len = s.size() - i;
    const std::size_t num_chunks = (len + 8) / 9;
    std::vector<std::uint32_t> chunks(num_chunks);
    for (std::size_t k = 0; k < num_chunks; ++k) {
        std::size_t end = s.size() - 9 * k;
        std::size_t start = (end >= i + 9) ? end - 9 : i;
        std::uint32_t val = 0;
        for (std::size_t p = start; p < end; ++p) {
            unsigned char ch = static_cast<unsigned char>(s[p]);
            if (ch < static_cast<unsigned char>('0') ||
                ch > static_cast<unsigned char>('9'))
                throw std::invalid_argument("Integer: 字符串含非法字符");
            val = val * 10u + (ch - static_cast<unsigned char>('0'));
        }
        chunks[num_chunks - 1 - k] = val;
    }

    *this = fromBase1e9(chunks.data(), chunks.size());
    if (neg && !mag_.empty()) this->neg_ = true;
    normalize();
}

// ---------------- 特殊值工厂 ----------------
Integer Integer::infinity(int sign) noexcept {
    Integer r;
    r.kind_ = (sign < 0) ? Kind::NegativeInfinity : Kind::PositiveInfinity;
    return r;
}
Integer Integer::positiveInfinity() noexcept {
    Integer r;
    r.kind_ = Kind::PositiveInfinity;
    return r;
}
Integer Integer::negativeInfinity() noexcept {
    Integer r;
    r.kind_ = Kind::NegativeInfinity;
    return r;
}
Integer Integer::unsignedInfinity() noexcept {
    Integer r;
    r.kind_ = Kind::Infinity;
    return r;
}
Integer Integer::nan() noexcept {
    Integer r;
    r.kind_ = Kind::NaN;
    return r;
}

// ---------------- 观察 ----------------
bool Integer::isFinite() const noexcept { return kind_ == Kind::Finite; }
bool Integer::isInfinite() const noexcept {
    return kind_ == Kind::PositiveInfinity || kind_ == Kind::NegativeInfinity
        || kind_ == Kind::Infinity;
}
bool Integer::isNaN() const noexcept { return kind_ == Kind::NaN; }
bool Integer::isPositiveInfinity() const noexcept { return kind_ == Kind::PositiveInfinity; }
bool Integer::isNegativeInfinity() const noexcept { return kind_ == Kind::NegativeInfinity; }
bool Integer::isUnsignedInfinity() const noexcept { return kind_ == Kind::Infinity; }
bool Integer::isZero() const noexcept {
    return kind_ == Kind::Finite && mag_.empty();
}
bool Integer::isNegative() const noexcept {
    if (kind_ == Kind::NegativeInfinity) return true;
    if (kind_ == Kind::PositiveInfinity || kind_ == Kind::NaN) return false;
    return neg_ && !mag_.empty();
}
bool Integer::isEven() const {
    if (!isFinite()) throw std::domain_error("Integer: isEven 非有限值");
    return mag_.empty() || (mag_[0] & 1u) == 0;
}
bool Integer::isOdd() const {
    if (!isFinite()) throw std::domain_error("Integer: isOdd 非有限值");
    return !mag_.empty() && (mag_[0] & 1u) == 1;
}
Integer::operator bool() const noexcept { return !isZero(); }

std::size_t Integer::bitLength() const noexcept {
    if (kind_ != Kind::Finite) return 0;
    if (mag_.empty()) return 0;
    std::uint32_t top = mag_.back();
    std::size_t bits = (mag_.size() - 1) * 32;
    while (top != 0) { ++bits; top >>= 1; }
    return bits;
}

std::size_t Integer::hash() const noexcept {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t x) {
        h ^= x;
        h *= 1099511628211ull;
        };
    mix(static_cast<std::uint64_t>(kind_));
    mix(static_cast<std::uint64_t>(neg_));
    mix(static_cast<std::uint64_t>(mag_.size()));
    for (auto limb : mag_) mix(limb);
    return static_cast<std::size_t>(h);
}

std::string Integer::toString() const {
    switch (kind_) {
        case Kind::PositiveInfinity: return "+Infinity";
        case Kind::NegativeInfinity: return "-Infinity";
        case Kind::Infinity:         return "Infinity";
        case Kind::NaN:              return "NaN";
        case Kind::Finite:           break;
    }
    if (mag_.empty()) return "0";
    std::vector<std::uint32_t> v = mag_;
    std::string out;
    // 每个 32 位 limb 最多产生 10 位十进制数字，一次 reserve 避免反复扩容
    out.reserve(mag_.size() * 10 + 2);
    constexpr std::uint32_t CHUNK = 1'000'000'000;
    while (!v.empty()) {
        std::uint64_t rem = 0;
        for (std::size_t i = v.size(); i-- > 0;) {
            const std::uint64_t cur = (rem << 32) | v[i];
            v[i] = static_cast<std::uint32_t>(cur / CHUNK);
            rem = cur % CHUNK;
        }
        while (!v.empty() && v.back() == 0) v.pop_back();
        std::uint32_t r = static_cast<std::uint32_t>(rem);
        for (int k = 0; k < 9 && (!v.empty() || r != 0); ++k) {
            out.push_back(static_cast<char>('0' + r % 10u));
            r /= 10u;
        }
    }
    if (neg_) out.push_back('-');
    std::reverse(out.begin(), out.end());
    return out;
}

std::string Integer::toScientificString() const {
    switch (kind_) {
        case Kind::PositiveInfinity: return "+Infinity";
        case Kind::NegativeInfinity: return "-Infinity";
        case Kind::Infinity:         return "Infinity";
        case Kind::NaN:              return "NaN";
        case Kind::Finite:           break;
    }
    const std::string s = toString();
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
Integer Integer::operator+() const { return *this; }

Integer Integer::operator-() const {
    if (kind_ == Kind::NaN) return *this;
    Integer r = *this;
    if (r.kind_ == Kind::PositiveInfinity)      r.kind_ = Kind::NegativeInfinity;
    else if (r.kind_ == Kind::NegativeInfinity) r.kind_ = Kind::PositiveInfinity;
    else if (!r.mag_.empty())                   r.neg_ = !r.neg_;
    return r;
}

Integer& Integer::operator++() { return *this += Integer(1); }
Integer Integer::operator++(int) { Integer t = *this; ++(*this); return t; }
Integer& Integer::operator--() { return *this -= Integer(1); }
Integer Integer::operator--(int) { Integer t = *this; --(*this); return t; }

// ---------------- 复合赋值 ----------------
Integer& Integer::operator+=(const Integer& rhs) {
    if (isNaN() || rhs.isNaN()) { *this = nan(); return *this; }
    if (isInfinite() || rhs.isInfinite()) {
        // 无穷参与加法时一律保留符号：单个无穷即结果本身（有限值 + (-∞) = -∞），
        // 同类无穷相加不变；异类无穷（含无符号与 ±∞）相加 → NaN。
        if (isInfinite() && rhs.isInfinite()) {
            if (kind_ == rhs.kind_) return *this;
            *this = nan();
            return *this;
        }
        if (rhs.isInfinite()) *this = rhs;
        return *this;
    }
    if (neg_ == rhs.neg_) {
        // 先取符号再赋值：rhs 可能与 *this 是同一对象（如 a += a），
        // 赋值后 rhs.neg_ 已被覆盖，不能此时再读。
        const bool sgn = neg_;
        *this = addMag(*this, rhs);
        this->neg_ = sgn;
    } else {
        const bool sgn = neg_;
        const auto cmp = cmpMag(*this, rhs);
        if (cmp == std::strong_ordering::equal) {
            mag_.clear(); neg_ = false;
        } else if (cmp == std::strong_ordering::greater) {
            *this = subMag(*this, rhs);
            this->neg_ = sgn;
        } else {
            *this = subMag(rhs, *this);
            this->neg_ = rhs.neg_;
        }
    }
    normalize();
    return *this;
}

Integer& Integer::operator-=(const Integer& rhs) {
    if (isNaN() || rhs.isNaN()) { *this = nan(); return *this; }
    if (isInfinite() || rhs.isInfinite()) {
        if (isInfinite() && rhs.isInfinite()) {
            // 同类无穷相减 → NaN（如 +∞ - (+∞)）；无符号无穷与 ±∞ 是异类 → NaN；
            // 异号的有符号无穷相减 = 被减数本身（+∞ - (-∞) = +∞，-∞ - (+∞) = -∞）。
            if (kind_ == rhs.kind_) { *this = nan(); return *this; }
            if (isUnsignedInfinity() || rhs.isUnsignedInfinity()) {
                *this = nan();
                return *this;
            }
            return *this;
        }
        if (rhs.isInfinite()) {
            // 有限值 - 有符号无穷 = 反号的无穷（3 - (+∞) = -∞，3 - (-∞) = +∞）；
            // 有限值 - 无符号无穷 = 无符号无穷（无符号无穷没有符号可保留）。
            *this = rhs.isUnsignedInfinity() ? unsignedInfinity() : -rhs;
            return *this;
        }
        return *this;  // this 是无穷，减去有限值仍为自身
    }
    return *this += (-rhs);
}

Integer& Integer::operator*=(const Integer& rhs) {
    if (isNaN() || rhs.isNaN()) { *this = nan(); return *this; }
    if (isInfinite() || rhs.isInfinite()) {
        bool this_zero = isFinite() && mag_.empty();
        bool rhs_zero = rhs.isFinite() && rhs.mag_.empty();
        if (this_zero || rhs_zero) { *this = nan(); return *this; }  // 无穷 × 0 → NaN
        // 无符号无穷没有符号可保留：参与乘法时结果仍是无符号无穷（刻意例外）。
        if (isUnsignedInfinity() || rhs.isUnsignedInfinity()) {
            kind_ = Kind::Infinity;
            mag_.clear();
            neg_ = false;   // 符号已含在 kind_ 里，残留 neg_ 会破坏 hash 与 == 的一致性
            return *this;
        }
        bool result_neg = isNegative() != rhs.isNegative();
        kind_ = result_neg ? Kind::NegativeInfinity : Kind::PositiveInfinity;
        mag_.clear();
        neg_ = false;       // 同上：kind_ 已表达符号，neg_ 必须复位
        return *this;
    }
    const bool sgn = (neg_ != rhs.neg_);
    *this = mulMag(*this, rhs);
    this->neg_ = sgn && !this->mag_.empty();
    return *this;
}

Integer& Integer::operator/=(const Integer& rhs) {
    if (isNaN() || rhs.isNaN()) { *this = nan(); return *this; }
    if (isInfinite() && rhs.isInfinite()) { *this = nan(); return *this; }
    if (isInfinite()) {
        // 无符号无穷除以任何有限值（含 0）仍为无符号无穷。
        if (isUnsignedInfinity()) {
            kind_ = Kind::Infinity;
            mag_.clear();
            neg_ = false;
            return *this;
        }
        bool result_neg = isNegative() != rhs.isNegative();
        kind_ = result_neg ? Kind::NegativeInfinity : Kind::PositiveInfinity;
        mag_.clear();
        neg_ = false;       // kind_ 已表达符号，neg_ 必须复位，避免 hash 与 == 不一致
        return *this;
    }
    if (rhs.isInfinite()) { *this = Integer{}; return *this; }  // 有限值 / 无穷 → 0
    if (rhs.mag_.empty()) {
        // 【刻意例外】除以零产生的是「无符号无穷」，不属于 ±∞，也不保留被除数
        // 的符号：0 / 0 → NaN；有限非零值 / 0（无论正负）→ 无符号 Infinity。
        if (mag_.empty()) { *this = nan(); return *this; }
        kind_ = Kind::Infinity;
        mag_.clear();
        neg_ = false;
        return *this;
    }
    const bool sgn = (neg_ != rhs.neg_);
    Integer q, r;
    divModMag(*this, rhs, q, r);
    *this = std::move(q);
    this->neg_ = sgn && !this->mag_.empty();
    return *this;
}

Integer& Integer::operator%=(const Integer& rhs) {
    if (isNaN() || rhs.isNaN()) { *this = nan(); return *this; }
    if (isInfinite()) { *this = nan(); return *this; }
    if (rhs.isInfinite())       return *this;
    if (rhs.mag_.empty()) {
        *this = nan();
        return *this;
    }
    const bool sgn = neg_;
    Integer q, r;
    divModMag(*this, rhs, q, r);
    *this = std::move(r);
    this->neg_ = sgn && !this->mag_.empty();
    return *this;
}

// ---------------- 二元运算 ----------------
[[nodiscard]] Integer operator+(Integer lhs, const Integer& rhs) { return lhs += rhs; }
[[nodiscard]] Integer operator-(Integer lhs, const Integer& rhs) { return lhs -= rhs; }
[[nodiscard]] Integer operator*(Integer lhs, const Integer& rhs) { return lhs *= rhs; }
[[nodiscard]] Integer operator/(Integer lhs, const Integer& rhs) { return lhs /= rhs; }
[[nodiscard]] Integer operator%(Integer lhs, const Integer& rhs) { return lhs %= rhs; }

// ---------------- 比较 ----------------
[[nodiscard]] bool operator==(const Integer& a, const Integer& b) {
    if (a.isNaN() || b.isNaN()) return false;
    if (a.kind_ != b.kind_) return false;
    if (a.isFinite()) return a.neg_ == b.neg_
        && Integer::cmpMag(a, b) == std::strong_ordering::equal;
    return true;
}

[[nodiscard]] std::partial_ordering operator<=>(const Integer& a, const Integer& b) {
    if (a.isNaN() || b.isNaN()) return std::partial_ordering::unordered;

    // 无符号无穷大于一切有限值，与正、负无穷之间两两无序（unordered）。
    if (a.isInfinite() && b.isInfinite()) {
        if (a.kind_ == b.kind_) return std::partial_ordering::equivalent;
        if (a.isUnsignedInfinity() || b.isUnsignedInfinity())
            return std::partial_ordering::unordered;
        return a.kind_ == Integer::Kind::NegativeInfinity
            ? std::partial_ordering::less : std::partial_ordering::greater;
    }
    if (a.isInfinite())
        return a.kind_ == Integer::Kind::NegativeInfinity
        ? std::partial_ordering::less : std::partial_ordering::greater;
    if (b.isInfinite())
        return (b.kind_ == Integer::Kind::PositiveInfinity || b.isUnsignedInfinity())
        ? std::partial_ordering::less : std::partial_ordering::greater;

    if (a.neg_ != b.neg_)
        return a.neg_ ? std::partial_ordering::less : std::partial_ordering::greater;
    auto c = Integer::cmpMag(a, b);
    if (c == std::strong_ordering::equal) return std::partial_ordering::equivalent;
    bool a_less = (c == std::strong_ordering::less);
    if (a.neg_) a_less = !a_less;
    return a_less ? std::partial_ordering::less : std::partial_ordering::greater;
}

// ---------------- 流 ----------------
std::ostream& operator<<(std::ostream& os, const Integer& v) {
    return os << v.toString();
}
std::istream& operator>>(std::istream& is, Integer& v) {
    std::string tok;
    if (!(is >> tok)) return is;
    try {
        v = Integer(tok);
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
Integer Integer::abs() const {
    if (isNaN()) return *this;
    if (isUnsignedInfinity()) return unsignedInfinity();
    if (isInfinite()) return positiveInfinity();
    Integer r = *this;
    r.neg_ = false;
    return r;
}

Integer Integer::pow(std::int64_t e) const {
    if (e == 0) return Integer(1);   // NaN^0 = 1, ±inf^0 = 1, x^0 = 1
    if (isNaN()) return nan();
    if (e < 0) {
        if (isZero()) throw std::invalid_argument("Integer::pow: 0^负数");
        if (isFinite() && mag_.size() == 1 && mag_[0] == 1) {
            Integer r(1);
            if (neg_ && (e % 2 != 0)) r.neg_ = true;
            return r;
        }
        return Integer{};   // |base|>1 时向下取整为 0
    }
    if (isInfinite()) {
        // 符号保留：(-∞) 的奇次 = -∞、偶次 = +∞；(+∞) 的任何正次 = +∞；
        // 无符号无穷（没有符号）仍为无符号无穷。
        if (isUnsignedInfinity()) return unsignedInfinity();
        if (isNegativeInfinity() && (e & 1)) return negativeInfinity();
        return positiveInfinity();
    }
    if (isZero()) return Integer{};
    Integer result(1);
    Integer base = *this;
    while (e > 0) {
        if (e & 1) result *= base;
        e >>= 1;
        if (e > 0) base *= base;
    }
    return result;
}

Integer Integer::gcd(const Integer& other) const {
    if (isNaN() || other.isNaN()) return nan();
    if (isInfinite() || other.isInfinite()) return positiveInfinity();
    Integer a = this->abs();
    Integer b = other.abs();
    while (!b.isZero()) {
        Integer r = a % b;
        a = std::move(b);
        b = std::move(r);
    }
    return a;
}

Integer Integer::lcm(const Integer& other) const {
    if (isNaN() || other.isNaN()) return nan();
    if (isInfinite() || other.isInfinite()) return positiveInfinity();
    if (isZero() || other.isZero()) return Integer{};
    return (this->abs() / this->gcd(other) * other.abs());
}

std::int64_t Integer::toInt64() const {
    if (!isFinite()) throw std::overflow_error("Integer::toInt64: 非有限值");
    if (mag_.size() > 2) throw std::overflow_error("Integer::toInt64: 超出 int64 范围");
    std::uint64_t u = 0;
    for (std::size_t i = mag_.size(); i-- > 0;)
        u = (u << 32) | mag_[i];
    if (neg_) {
        if (u > (std::uint64_t{ 1 } << 63))
            throw std::overflow_error("Integer::toInt64: 超出 int64 范围");
        if (u == (std::uint64_t{ 1 } << 63))
            return std::numeric_limits<std::int64_t>::min();
        return -static_cast<std::int64_t>(u);
    }
    if (u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        throw std::overflow_error("Integer::toInt64: 超出 int64 范围");
    return static_cast<std::int64_t>(u);
}

int Integer::toInt() const {
    return toInteger<int>("toInt", "int");
}
unsigned int Integer::toUInt() const {
    return toInteger<unsigned int>("toUInt", "unsigned int");
}
long Integer::toLong() const {
    return toInteger<long>("toLong", "long");
}
unsigned long Integer::toULong() const {
    return toInteger<unsigned long>("toULong", "unsigned long");
}
long long Integer::toLongLong() const {
    return toInteger<long long>("toLongLong", "long long");
}

double Integer::toDouble() const {
    return toFloating<double>("toDouble", "double");
}
long double Integer::toLongDouble() const {
    return toFloating<long double>("toLongDouble", "long double");
}

// ---------------- 私有工具 ----------------
void Integer::normalize() noexcept {
    if (kind_ != Kind::Finite) return;
    while (!mag_.empty() && mag_.back() == 0) mag_.pop_back();
    if (mag_.empty()) neg_ = false;
}

Integer Integer::fromScientific(std::string_view body, bool neg) {
    std::string digits;
    std::size_t fracLen = 0;
    bool seenDigit = false, seenDot = false;
    std::size_t i = 0;
    for (; i < body.size(); ++i) {
        const char c = body[i];
        if (c >= '0' && c <= '9') {
            digits.push_back(c);
            if (seenDot) ++fracLen;
            seenDigit = true;
        } else if (c == '.' && !seenDot) {
            seenDot = true;
        } else if (c == 'e' || c == 'E') {
            break;
        } else {
            throw std::invalid_argument("Integer: 字符串含非法字符");
        }
    }
    if (!seenDigit) throw std::invalid_argument("Integer: 缺少数字");

    // 指数部分（可带显式符号）；非法字符抛 invalid_argument，
    // 提前限幅避免后续 i64 运算溢出（10^15 位远超实际可用范围）。
    long long expVal = 0;
    if (i < body.size()) {
        ++i;  // 跳过 'e' / 'E'
        bool expNeg = false;
        if (i < body.size() && (body[i] == '+' || body[i] == '-')) {
            expNeg = (body[i] == '-');
            ++i;
        }
        if (i == body.size())
            throw std::invalid_argument("Integer: 科学计数法缺少指数");
        for (; i < body.size(); ++i) {
            const char c = body[i];
            if (c < '0' || c > '9')
                throw std::invalid_argument("Integer: 科学计数法指数非法");
            if (expVal > 1'000'000'000'000'000LL / 10)
                throw std::overflow_error("Integer: 科学计数法指数过大");
            expVal = expVal * 10 + (c - '0');
        }
        if (expNeg) expVal = -expVal;
    }

    // 去掉前导 0；全 0 直接得 0（符号归一化由主构造完成）
    const std::size_t p = digits.find_first_not_of('0');
    if (p == std::string::npos) return Integer{};

    // Integer 无法表示分数：显式负指数直接拒绝
    if (expVal < 0)
        throw std::invalid_argument("Integer: 科学计数法指数不能为负");

    // scale = 指数 - 小数位数：值为 digits × 10^scale
    const long long scale = expVal - static_cast<long long>(fracLen);
    if (scale < 0) {
        // 负 scale 需能整除：末尾 |scale| 位必须全为 0（不足则必然带小数）
        const std::size_t k = static_cast<std::size_t>(-scale);
        if (k >= digits.size() - p ||
            digits.find_first_not_of('0', digits.size() - k) != std::string::npos)
            throw std::invalid_argument("Integer: 科学计数法结果不是整数");
        digits.erase(digits.size() - k);
        digits.erase(0, p);
    } else {
        constexpr long long kMaxScale = 1'000'000;   // 结果位数上限，防内存爆炸
        if (scale > kMaxScale)
            throw std::length_error("Integer: 科学计数法结果过大");
        digits.erase(0, p);
        digits.append(static_cast<std::size_t>(scale), '0');
    }

    if (neg) digits.insert(digits.begin(), '-');
    // 纯十进制串（无 '.'/'e'），走主构造原有路径，不会再次进入本函数
    return Integer(std::string_view(digits));
}

bool Integer::iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + 32);
        if (ca != cb) return false;
    }
    return true;
}

Integer Integer::fromBase1e9(const std::uint32_t* chunks, std::size_t n) {
    if (n == 0) return Integer{};
    if (n == 1) return Integer(static_cast<std::int64_t>(chunks[0]));
    std::size_t mid = n / 2;
    Integer left = fromBase1e9(chunks, mid);
    Integer right = fromBase1e9(chunks + mid, n - mid);
    Integer mult = powOf10Times9(n - mid);
    return left * mult + right;
}

Integer Integer::powOf10Times9(std::size_t k) {
    Integer result(1);
    Integer base(1'000'000'000LL);
    while (k > 0) {
        if (k & 1) result *= base;
        k >>= 1;
        if (k > 0) base *= base;
    }
    return result;
}

std::strong_ordering Integer::cmpMag(const Integer& a, const Integer& b) noexcept {
    if (a.mag_.size() != b.mag_.size())
        return a.mag_.size() < b.mag_.size()
        ? std::strong_ordering::less : std::strong_ordering::greater;
    for (std::size_t i = a.mag_.size(); i-- > 0;)
        if (a.mag_[i] != b.mag_[i])
            return a.mag_[i] < b.mag_[i]
            ? std::strong_ordering::less : std::strong_ordering::greater;
    return std::strong_ordering::equal;
}

Integer Integer::addMag(const Integer& a, const Integer& b) {
    Integer r;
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

Integer Integer::subMag(const Integer& a, const Integer& b) {
    Integer r;
    r.mag_.resize(a.mag_.size());
    std::int64_t borrow = 0;
    for (std::size_t i = 0; i < a.mag_.size(); ++i) {
        const std::int64_t x = a.mag_[i];
        const std::int64_t y = (i < b.mag_.size()) ? b.mag_[i] : 0;
        const std::int64_t d = x - y - borrow;
        if (d < 0) {
            r.mag_[i] = static_cast<std::uint32_t>(d + static_cast<std::int64_t>(BASE));
            borrow = 1;
        } else {
            r.mag_[i] = static_cast<std::uint32_t>(d);
            borrow = 0;
        }
    }
    r.normalize();
    return r;
}

Integer Integer::mulMagSchoolbook(const Integer& a, const Integer& b) {
    if (a.mag_.empty() || b.mag_.empty()) return Integer{};
    Integer r;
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

void Integer::addShiftedMag(std::vector<std::uint32_t>& r,
                            const std::vector<std::uint32_t>& p, std::size_t off) {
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

Integer Integer::mulMagKaratsuba(const Integer& a, const Integer& b) {
    const Integer* pa = &a;
    const Integer* pb = &b;
    if (pa->mag_.size() < pb->mag_.size()) std::swap(pa, pb);
    const std::size_t n = pb->mag_.size();
    if (n <= kKaratsubaThreshold) return mulMagSchoolbook(*pa, *pb);
    const std::size_t k = pa->mag_.size() / 2;
    const std::size_t kb = std::min(k, pb->mag_.size());
    Integer a0, a1, b0, b1;
    a0.mag_.assign(pa->mag_.begin(), pa->mag_.begin() + static_cast<std::ptrdiff_t>(k));
    a1.mag_.assign(pa->mag_.begin() + static_cast<std::ptrdiff_t>(k), pa->mag_.end());
    b0.mag_.assign(pb->mag_.begin(), pb->mag_.begin() + static_cast<std::ptrdiff_t>(kb));
    b1.mag_.assign(pb->mag_.begin() + static_cast<std::ptrdiff_t>(kb), pb->mag_.end());
    Integer z0 = mulMagKaratsuba(a0, b0);
    Integer z2 = mulMagKaratsuba(a1, b1);
    Integer as = addMag(a0, a1);      // 和最大 k+1 limb
    Integer bs = addMag(b0, b1);
    Integer z1 = mulMagKaratsuba(as, bs);
    z1 = subMag(z1, z0);              // z1 - z0 ≥ z2，两次减法都不会出现负中间结果
    z1 = subMag(z1, z2);
    Integer r;
    r.mag_.assign(pa->mag_.size() + pb->mag_.size(), 0);
    std::copy(z0.mag_.begin(), z0.mag_.end(), r.mag_.begin());
    addShiftedMag(r.mag_, z1.mag_, k);
    addShiftedMag(r.mag_, z2.mag_, 2 * k);
    r.normalize();
    return r;
}

Integer Integer::mulMagParallel(const Integer& a, const Integer& b) {
    const Integer& lng = (a.mag_.size() >= b.mag_.size()) ? a : b;
    const Integer& sht = (a.mag_.size() >= b.mag_.size()) ? b : a;
    unsigned mt = config().maxThreads;
    if (mt < 1) mt = 1;                       // 防御：maxThreads < 1 视为 1
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;                      // 无法获知核数时回退 4
    const unsigned T = std::min({ mt, hw,
        static_cast<unsigned>(lng.mag_.size()) });
    if (T <= 1) return mulMagKaratsuba(a, b); // 切块无意义，退回单线程
    const std::size_t block = (lng.mag_.size() + T - 1) / T;
    std::vector<std::future<std::vector<std::uint32_t>>> futs;
    futs.reserve(T);
    for (unsigned t = 0; t < T; ++t) {
        const std::size_t lo = static_cast<std::size_t>(t) * block;
        if (lo >= lng.mag_.size()) break;
        const std::size_t hi = std::min(lo + block, lng.mag_.size());
        // 线程内跑纯单线程 Karatsuba；块与整个 sht 都是只读共享，无数据竞争
        futs.push_back(std::async(std::launch::async, [&lng, &sht, lo, hi] {
            Integer blk;
            blk.mag_.assign(lng.mag_.begin() + static_cast<std::ptrdiff_t>(lo),
                            lng.mag_.begin() + static_cast<std::ptrdiff_t>(hi));
            return mulMagKaratsuba(blk, sht).mag_;
        }));
    }
    Integer r;
    r.mag_.assign(a.mag_.size() + b.mag_.size(), 0);
    for (unsigned t = 0; t < futs.size(); ++t) {
        std::vector<std::uint32_t> part = futs[t].get();  // 异常在此重新抛出
        addShiftedMag(r.mag_, part, static_cast<std::size_t>(t) * block);
    }
    r.normalize();
    return r;
}

Integer Integer::mulMag(const Integer& a, const Integer& b) {
    if (a.mag_.empty() || b.mag_.empty()) return Integer{};
    std::int64_t thr = config().mulThreadThreshold;
    if (thr < 1) thr = 1;                     // 防御：阈值 < 1 视为 1
    if (static_cast<std::int64_t>(std::min(a.mag_.size(), b.mag_.size())) > thr)
        return mulMagParallel(a, b);
    return mulMagKaratsuba(a, b);
}

void Integer::divModMag(const Integer& a, const Integer& b, Integer& q, Integer& r) {
    if (b.mag_.empty()) throw std::invalid_argument("Integer: 除数为 0");
    q = Integer{};
    r = Integer{};

    if (cmpMag(a, b) == std::strong_ordering::less) {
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

    knuthDivMod(a.mag_, b.mag_, q.mag_, r.mag_);
    q.normalize();
    r.normalize();
}

void Integer::knuthDivMod(const std::vector<std::uint32_t>& u_in,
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
        std::copy(u_in.begin(), u_in.end(), u.begin());
    } else {
        std::uint32_t carry = 0;
        for (std::size_t i = 0; i < u_in.size(); ++i) {
            u[i] = (u_in[i] << s) | carry;
            carry = u_in[i] >> (32 - s);
        }
        u[u_in.size()] = carry;
    }

    q.assign(m + 1, 0);

    constexpr std::uint64_t B = std::uint64_t{ 1 } << 32;

    for (std::size_t j = m + 1; j-- > 0;) {
        std::uint64_t num = (static_cast<std::uint64_t>(u[j + n]) << 32) | u[j + n - 1];
        std::uint64_t qhat = num / v[n - 1];
        std::uint64_t rhat = num % v[n - 1];

        while (qhat >= B ||
               (rhat < B && qhat * v[n - 2] >((rhat << 32) | u[j + n - 2]))) {
            --qhat;
            rhat += v[n - 1];
        }

        std::uint64_t carry = 0;
        std::int64_t  borrow = 0;
        for (std::size_t i = 0; i < n; ++i) {
            std::uint64_t p = qhat * v[i] + carry;
            carry = p >> 32;
            std::int64_t t = static_cast<std::int64_t>(u[i + j])
                - static_cast<std::int64_t>(p & 0xFFFFFFFFULL)
                - borrow;
            if (t < 0) { t += static_cast<std::int64_t>(B); borrow = 1; } else { borrow = 0; }
            u[i + j] = static_cast<std::uint32_t>(t);
        }
        std::int64_t t = static_cast<std::int64_t>(u[j + n])
            - static_cast<std::int64_t>(carry) - borrow;

        if (t < 0) {
            t += static_cast<std::int64_t>(B);
            u[j + n] = static_cast<std::uint32_t>(t);
            --qhat;
            std::uint64_t c = 0;
            for (std::size_t i = 0; i < n; ++i) {
                std::uint64_t sum = static_cast<std::uint64_t>(u[i + j]) + v[i] + c;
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
            std::uint32_t hi = (i + 1 < n) ? u[i + 1] : 0;
            r[i] = (u[i] >> s) | (hi << (32 - s));
        }
    }
}

// ================= 自由数学函数定义 =================
Integer pow(const Integer& base, const Integer& exp) {
    if (exp.isZero()) return Integer(1);            // x^0 = 1（含 NaN / 无穷底）
    if (base.isNaN() || exp.isNaN()) return Integer::nan();
    if (base.isZero()) {
        // 与成员 pow 一致：0 的负指数抛 invalid_argument
        if (exp.isNegative()) throw std::invalid_argument("Integer::pow: 0^负数");
        return Integer{};
    }
    if (exp.isFinite()) {
        try {
            return base.pow(exp.toInt64());         // 语义基准路径（超范围抛 overflow_error）
        } catch (const std::overflow_error&) {
            // 指数超出 int64：按下面的极限语义继续
        }
        if (base.abs() == Integer(1)) return Integer(1);
        if (exp.isNegative()) return Integer{};
        return Integer::positiveInfinity();
    }
    // 无穷指数
    if (base.abs() == Integer(1)) return Integer(1);
    if (exp.isNegativeInfinity()) return Integer{}; // |底|>1：0
    if (exp.isPositiveInfinity()) return Integer::positiveInfinity();
    return Integer::unsignedInfinity();             // 无符号无穷指数：无符号无穷
}

Integer sqrt(const Integer& n) {
    if (n.isNaN()) return Integer::nan();
    if (n.isInfinite())
        return n.isUnsignedInfinity() ? Integer::unsignedInfinity() : Integer::positiveInfinity();
    if (n.isNegative()) throw std::domain_error("Integer::sqrt: 负数");
    if (n.isZero()) return Integer{};
    Integer x = Integer(2).pow(static_cast<std::int64_t>((n.bitLength() + 1) / 2));
    while (true) {
        Integer y = (x + n / x) / Integer(2);
        if (y >= x) break;      // 单调下降触碰不动点：x 即下取整平方根
        x = std::move(y);
    }
    return x;
}

Integer abs(const Integer& v) { return v.abs(); }
Integer fabs(const Integer& v) { return v.abs(); }

Integer gcd(const Integer& a, const Integer& b) { return a.gcd(b); }
Integer lcm(const Integer& a, const Integer& b) { return a.lcm(b); }

// std:: 限定调用的转发重载定义
namespace std {
    Integer pow(const Integer& base, const Integer& exp) { return ::pow(base, exp); }
    Integer sqrt(const Integer& n) { return ::sqrt(n); }
    Integer abs(const Integer& v) { return ::abs(v); }
    Integer fabs(const Integer& v) { return ::fabs(v); }
    Integer gcd(const Integer& a, const Integer& b) { return ::gcd(a, b); }
    Integer lcm(const Integer& a, const Integer& b) { return ::lcm(a, b); }
}
