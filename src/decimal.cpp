// decimal.cpp —— Decimal 非模板成员与数学自由函数的统一定义
#include "decimal.hpp"

#include <cassert>

// ---------------- 构造 / 交换 ----------------
void Decimal::swap(Decimal& other) noexcept {
    using std::swap;
    swap(kind_, other.kind_);
    swap(neg_, other.neg_);
    swap(mag_, other.mag_);
    swap(exp_, other.exp_);
}

Decimal::Decimal(long long v) {
    if (v == 0) return;
    if (v < 0) {
        neg_ = true;
        assignUnsigned(0ULL - static_cast<unsigned long long>(v));
    } else {
        assignUnsigned(static_cast<unsigned long long>(v));
    }
    normalize();   // 保证与字符串解析等价的唯一表示
}

Decimal::Decimal(unsigned long long v) {
    if (v == 0) return;
    assignUnsigned(v);
    normalize();   // 同上
}

Decimal::Decimal(const std::string& s) { *this = fromString(s); }
Decimal::Decimal(const char* s) : Decimal(std::string(s)) {}

Decimal::Decimal(float v) {
    if (std::isnan(v)) { kind_ = Kind::NaN; return; }
    if (std::isinf(v)) {
        kind_ = (v < 0) ? Kind::NegativeInfinity : Kind::PositiveInfinity;
        return;
    }
    char buf[32];
    auto res = std::to_chars(buf, buf + sizeof(buf), v,
                             std::chars_format::general,
                             std::numeric_limits<float>::max_digits10);
    if (res.ec != std::errc())
        throw std::runtime_error("Decimal: float 格式化失败");
    *this = fromString(std::string(buf, res.ptr));
}

Decimal::Decimal(double v) {
    if (std::isnan(v)) { kind_ = Kind::NaN; return; }
    if (std::isinf(v)) {
        kind_ = (v < 0) ? Kind::NegativeInfinity : Kind::PositiveInfinity;
        return;
    }
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), v,
                             std::chars_format::general,
                             std::numeric_limits<double>::max_digits10);
    if (res.ec != std::errc())
        throw std::runtime_error("Decimal: double 格式化失败");
    *this = fromString(std::string(buf, res.ptr));
}

Decimal::Decimal(long double v) {
    if (std::isnan(v)) { kind_ = Kind::NaN; return; }
    if (std::isinf(v)) {
        kind_ = (v < 0) ? Kind::NegativeInfinity : Kind::PositiveInfinity;
        return;
    }
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss.precision(std::numeric_limits<long double>::max_digits10);
    oss << v;
    *this = fromString(oss.str());
}

Decimal::Decimal(const Integer& v) {
    if (v.isNaN())              { kind_ = Kind::NaN; return; }
    if (v.isPositiveInfinity()) { kind_ = Kind::PositiveInfinity; return; }
    if (v.isNegativeInfinity()) { kind_ = Kind::NegativeInfinity; return; }
    if (v.isUnsignedInfinity()) { kind_ = Kind::Infinity; return; }
    *this = fromString(v.toString());
}

// ---------------- 特殊值工厂 ----------------
Decimal Decimal::infinity(int sign) noexcept {
    Decimal r;
    r.kind_ = (sign < 0) ? Kind::NegativeInfinity : Kind::PositiveInfinity;
    return r;
}
Decimal Decimal::positiveInfinity() noexcept {
    Decimal r; r.kind_ = Kind::PositiveInfinity; return r;
}
Decimal Decimal::negativeInfinity() noexcept {
    Decimal r; r.kind_ = Kind::NegativeInfinity; return r;
}
Decimal Decimal::unsignedInfinity() noexcept {
    Decimal r; r.kind_ = Kind::Infinity; return r;
}
Decimal Decimal::nan() noexcept {
    Decimal r; r.kind_ = Kind::NaN; return r;
}

// ---------------- 观察 ----------------
bool Decimal::isFinite() const noexcept { return kind_ == Kind::Finite; }
bool Decimal::isInfinite() const noexcept {
    return kind_ == Kind::PositiveInfinity || kind_ == Kind::NegativeInfinity
        || kind_ == Kind::Infinity;
}
bool Decimal::isNaN() const noexcept { return kind_ == Kind::NaN; }
bool Decimal::isPositiveInfinity() const noexcept { return kind_ == Kind::PositiveInfinity; }
bool Decimal::isNegativeInfinity() const noexcept { return kind_ == Kind::NegativeInfinity; }
bool Decimal::isUnsignedInfinity() const noexcept { return kind_ == Kind::Infinity; }

std::size_t Decimal::hash() const noexcept {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t x) {
        h ^= x;
        h *= 1099511628211ull;
        };
    mix(static_cast<std::uint64_t>(kind_));
    mix(static_cast<std::uint64_t>(neg_));
    mix(static_cast<std::uint64_t>(exp_));
    mix(static_cast<std::uint64_t>(mag_.size()));
    for (auto limb : mag_) mix(limb);
    return static_cast<std::size_t>(h);
}

// ---------------- 复合赋值 ----------------
Decimal& Decimal::operator+=(const Decimal& o) { *this = *this + o; return *this; }
Decimal& Decimal::operator-=(const Decimal& o) { *this = *this - o; return *this; }
Decimal& Decimal::operator*=(const Decimal& o) { *this = *this * o; return *this; }
Decimal& Decimal::operator/=(const Decimal& o) { *this = *this / o; return *this; }

// ---------------- 运算 ----------------
Decimal Decimal::operator+(const Decimal& o) const {
    if (isNaN() || o.isNaN()) return nan();
    if (isInfinite() || o.isInfinite()) {
        // 无穷参与加法时一律保留符号：单个无穷即结果本身（有限值 + (-∞) = -∞），
        // 同类无穷相加不变；异类无穷（含无符号与 ±∞）相加为 NaN。
        if (isInfinite() && o.isInfinite()) {
            if (kind_ == o.kind_) return *this;
            return nan();
        }
        return isInfinite() ? *this : o;
    }

    if (mag_.empty()) return o;
    if (o.mag_.empty()) return *this;

    const i64 e = std::min(exp_, o.exp_);
    const i64 aAlign = satAdd(decDigits(mag_), satSub(exp_, e));
    const i64 bAlign = satAdd(decDigits(o.mag_), satSub(o.exp_, e));
    if (std::max(aAlign, bAlign) > config().alignLimit)
        throw std::length_error("Decimal: 对齐展开超过 alignLimit");

    LimbVec am, bm;
    if (exp_ >= o.exp_) {
        am = mulPow10(mag_, exp_ - e);
        bm = o.mag_;
    } else {
        am = mag_;
        bm = mulPow10(o.mag_, o.exp_ - e);
    }

    Decimal r;
    r.exp_ = e;
    if (neg_ == o.neg_) {
        r.mag_ = addMag(am, bm);
        r.neg_ = neg_;
    } else {
        int c = cmpMag(am, bm);
        if (c == 0) return Decimal();
        if (c > 0) { r.mag_ = subMag(am, bm); r.neg_ = neg_; } else { r.mag_ = subMag(bm, am); r.neg_ = o.neg_; }
    }
    r.normalize();
    return r;
}

// ---------------- 一元运算 ----------------
Decimal Decimal::operator+() const { return *this; }

Decimal Decimal::operator-() const {
    if (isNaN()) return *this;
    if (isInfinite()) {
        Decimal r = *this;
        if (kind_ == Kind::Infinity) return r;
        r.kind_ = (kind_ == Kind::PositiveInfinity)
            ? Kind::NegativeInfinity : Kind::PositiveInfinity;
        return r;
    }
    Decimal r = *this;
    if (!r.mag_.empty()) r.neg_ = !r.neg_;
    return r;
}

Decimal Decimal::operator-(const Decimal& o) const {
    if (isNaN() || o.isNaN()) return nan();
    if (isInfinite() && o.isInfinite()) {
        if (kind_ == o.kind_) return nan();
        if (isUnsignedInfinity() || o.isUnsignedInfinity()) return nan();
        return *this;
    }
    if (o.isInfinite())
        return o.isUnsignedInfinity() ? unsignedInfinity() : -o;
    return *this + (-o);
}

Decimal Decimal::operator*(const Decimal& o) const {
    if (isNaN() || o.isNaN()) return nan();
    const bool thisZero = isFinite() && mag_.empty();
    const bool oZero = o.isFinite() && o.mag_.empty();
    if (isInfinite() || o.isInfinite()) {
        if (thisZero || oZero) return nan();   // 无穷 × 0 → NaN
        // 无符号无穷没有符号可保留：参与乘法时结果仍是无符号无穷（刻意例外）。
        if (isUnsignedInfinity() || o.isUnsignedInfinity())
            return unsignedInfinity();
        const bool resNeg = isNegative() != o.isNegative();
        return resNeg ? negativeInfinity() : positiveInfinity();
    }

    if (mag_.empty() || o.mag_.empty()) return Decimal();

    if (satAdd(decDigits(mag_), decDigits(o.mag_)) > config().maxOutputChars)
        throw std::length_error("Decimal: 乘法结果过大");

    Decimal r;
    r.mag_ = mulMag(mag_, o.mag_);
    r.exp_ = checkedAdd(exp_, o.exp_);
    r.neg_ = (neg_ != o.neg_);
    r.normalize();
    return r;
}

Decimal Decimal::operator/(const Decimal& o) const {
    return divide(o, config().divPrecision, config().rounding);
}

Decimal Decimal::divide(const Decimal& o, i64 precision,
                        RoundingMode mode) const {
    if (isNaN() || o.isNaN()) return nan();
    if (isInfinite() && o.isInfinite()) return nan();
    if (isInfinite()) {
        // 无符号无穷除以任何有限值（含 0）仍为无符号无穷。
        if (isUnsignedInfinity()) return unsignedInfinity();
        const bool resNeg = isNegative() != o.isNegative();
        return resNeg ? negativeInfinity() : positiveInfinity();
    }
    if (o.isInfinite()) return Decimal();   // 有限值 / 无穷 → 0
    if (o.mag_.empty()) {
        // 【刻意例外】除以零产生的是「无符号无穷」，不属于 ±∞，也不保留被除数
        // 的符号：0 / 0 → NaN；有限非零值 / 0（无论正负）→ 无符号 Infinity。
        if (mag_.empty()) return nan();
        return unsignedInfinity();
    }
    if (mag_.empty()) return Decimal();
    if (precision < 1)
        throw std::invalid_argument("Decimal: precision 必须 >= 1");
    if (precision > config().maxOutputChars)
        throw std::length_error("Decimal: precision 过大");

    if (std::max(decDigits(mag_), decDigits(o.mag_)) > config().maxOutputChars)
        throw std::length_error("Decimal: 除法操作数过大");

    const i64 N = std::max({ decDigits(mag_), decDigits(o.mag_), precision });

    LimbVec q0, rem;
    divmodMag(mag_, o.mag_, q0, rem);

    std::string s = toDigits(q0);
    if (s == "0") s.clear();
    i64 t = 0;
    i64 sig = static_cast<i64>(s.size());

    while (sig < N + 1 && !rem.empty()) {
        rem = mulSmall(rem, 10);
        LimbVec d;
        divmodMag(rem, o.mag_, d, rem);
        char c = static_cast<char>('0' + (d.empty() ? 0 : d[0]));
        ++t;
        if (sig > 0 || c != '0') {
            s.push_back(c);
            ++sig;
        }
    }

    assert(!s.empty() && "Decimal::divide: quotient digits should not be empty");

    i64 expResult = checkedSub(checkedSub(exp_, o.exp_), t);

    if (static_cast<i64>(s.size()) > N) {
        const i64 k = static_cast<i64>(s.size()) - N;
        const char guard = s[static_cast<size_t>(N)];
        bool roundUp = false;
        switch (mode) {
            case RoundingMode::Truncate:
                break;
            case RoundingMode::HalfUp:
                roundUp = (guard >= '5');
                break;
            case RoundingMode::HalfEven:
                if (guard > '5') roundUp = true;
                else if (guard == '5') {
                    bool anyTail = false;
                    for (size_t i = static_cast<size_t>(N) + 1; i < s.size(); ++i) {
                        if (s[i] != '0') { anyTail = true; break; }
                    }
                    if (anyTail) roundUp = true;
                    else {
                        int last = (N > 0) ? (s[static_cast<size_t>(N - 1)] - '0') : 0;
                        roundUp = (last % 2 == 1);
                    }
                }
                break;
        }
        s.resize(static_cast<size_t>(N));
        if (roundUp) {
            bool overflow = true;
            for (i64 i = N - 1; i >= 0; --i) {
                if (s[static_cast<size_t>(i)] < '9') {
                    s[static_cast<size_t>(i)] += 1;
                    overflow = false;
                    break;
                }
                s[static_cast<size_t>(i)] = '0';
            }
            if (overflow) {
                s.assign(static_cast<size_t>(N), '0');
                s[0] = '1';
                expResult = checkedAdd(expResult, 1);
            }
        }
        expResult = checkedAdd(expResult, k);
    }

    Decimal r;
    r.mag_ = fromDigits(s);
    r.exp_ = expResult;
    r.neg_ = (neg_ != o.neg_);
    r.normalize();
    return r;
}

// ---------------- 比较 ----------------
[[nodiscard]] bool operator==(const Decimal& a, const Decimal& b) {
    if (a.isNaN() || b.isNaN()) return false;
    if (a.isInfinite() || b.isInfinite()) return a.kind_ == b.kind_;
    if (a.mag_.empty() || b.mag_.empty())
        return a.mag_.empty() && b.mag_.empty();
    if (a.neg_ != b.neg_) return false;
    return a.cmpAbs(b) == 0;
}

[[nodiscard]] std::partial_ordering operator<=>(const Decimal& a, const Decimal& b) {
    if (a.isNaN() || b.isNaN()) return std::partial_ordering::unordered;

    // 无符号无穷大于一切有限值，与正、负无穷之间两两无序（unordered）。
    if (a.isInfinite() && b.isInfinite()) {
        if (a.kind_ == b.kind_) return std::partial_ordering::equivalent;
        if (a.isUnsignedInfinity() || b.isUnsignedInfinity())
            return std::partial_ordering::unordered;
        return a.kind_ == Decimal::Kind::NegativeInfinity
            ? std::partial_ordering::less : std::partial_ordering::greater;
    }
    if (a.isInfinite())
        return a.kind_ == Decimal::Kind::NegativeInfinity
        ? std::partial_ordering::less : std::partial_ordering::greater;
    if (b.isInfinite())
        return (b.kind_ == Decimal::Kind::PositiveInfinity || b.isUnsignedInfinity())
        ? std::partial_ordering::less : std::partial_ordering::greater;

    if (a.mag_.empty() && b.mag_.empty()) return std::partial_ordering::equivalent;
    if (a.mag_.empty())
        return b.neg_ ? std::partial_ordering::greater : std::partial_ordering::less;
    if (b.mag_.empty())
        return a.neg_ ? std::partial_ordering::less : std::partial_ordering::greater;
    if (a.neg_ != b.neg_)
        return a.neg_ ? std::partial_ordering::less : std::partial_ordering::greater;

    int c = a.cmpAbs(b);
    if (c == 0) return std::partial_ordering::equivalent;
    bool a_less = c < 0;
    if (a.neg_) a_less = !a_less;
    return a_less ? std::partial_ordering::less : std::partial_ordering::greater;
}

// ---------------- 查询 ----------------
bool Decimal::isZero() const noexcept {
    return kind_ == Kind::Finite && mag_.empty();
}
bool Decimal::isNegative() const noexcept {
    if (kind_ == Kind::NegativeInfinity) return true;
    if (kind_ == Kind::PositiveInfinity || kind_ == Kind::NaN) return false;
    return neg_ && !mag_.empty();
}
bool Decimal::isEven() const {
    if (!isFinite()) throw std::domain_error("Decimal: isEven 非有限值");
    if (exp_ < 0) throw std::domain_error("Decimal::isEven: 不是整数");
    return mag_.empty() || exp_ > 0 || (mag_[0] % 2u) == 0;
}
bool Decimal::isOdd() const {
    if (!isFinite()) throw std::domain_error("Decimal: isOdd 非有限值");
    if (exp_ < 0) throw std::domain_error("Decimal::isOdd: 不是整数");
    return !mag_.empty() && exp_ == 0 && (mag_[0] % 2u) == 1;
}
Decimal::operator bool() const noexcept { return !isZero(); }
long long Decimal::precision() const noexcept {
    if (kind_ != Kind::Finite) return 0;
    return decDigits(mag_);
}
long long Decimal::exponent() const noexcept {
    if (kind_ != Kind::Finite) return 0;
    return exp_;
}

std::string Decimal::toString() const {
    switch (kind_) {
        case Kind::PositiveInfinity: return "+Infinity";
        case Kind::NegativeInfinity: return "-Infinity";
        case Kind::Infinity:         return "Infinity";
        case Kind::NaN:              return "NaN";
        case Kind::Finite:           break;
    }
    if (mag_.empty()) return "0";

    const i64 dlen = decDigits(mag_);
    const i64 limit = config().maxOutputChars;

    i64 outLen;
    if (exp_ >= 0) {
        if (exp_ > limit)
            throw std::length_error("Decimal: toString 结果过大");
        outLen = satAdd(dlen, exp_);
    } else {
        const i64 point = satAdd(dlen, exp_);
        if (point > 0) {
            outLen = satAdd(dlen, 1);
        } else {
            if (exp_ < 2 - limit)
                throw std::length_error("Decimal: toString 结果过大");
            outLen = 2 - exp_;
        }
    }
    if (outLen > limit)
        throw std::length_error("Decimal: toString 结果过大");

    std::string d = toDigits(mag_);
    std::string out;
    out.reserve(static_cast<size_t>(outLen) + 2);
    if (neg_) out += '-';
    if (exp_ >= 0) {
        out += d;
        out.append(static_cast<size_t>(exp_), '0');
    } else {
        const i64 point = static_cast<i64>(d.size()) + exp_;
        if (point > 0) {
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

std::string Decimal::toScientificString() const {
    switch (kind_) {
        case Kind::PositiveInfinity: return "+Infinity";
        case Kind::NegativeInfinity: return "-Infinity";
        case Kind::Infinity:         return "Infinity";
        case Kind::NaN:              return "NaN";
        case Kind::Finite:           break;
    }
    if (mag_.empty()) return "0E+0";
    const std::string d = toDigits(mag_);
    // 十进制科学计数法指数；checkedAdd 防 i64 溢出
    const i64 e = checkedAdd(exp_, decDigits(mag_) - 1);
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
int Decimal::toInt() const {
    return toInteger<int>("toInt", "int");
}
unsigned int Decimal::toUInt() const {
    return toInteger<unsigned int>("toUInt", "unsigned int");
}
long Decimal::toLong() const {
    return toInteger<long>("toLong", "long");
}
unsigned long Decimal::toULong() const {
    return toInteger<unsigned long>("toULong", "unsigned long");
}
long long Decimal::toLongLong() const {
    return toInteger<long long>("toLongLong", "long long");
}
long long Decimal::toInt64() const {
    return toInteger<long long>("toInt64", "int64");
}
double Decimal::toDouble() const {
    return toFloating<double>("toDouble", "double");
}
long double Decimal::toLongDouble() const {
    return toFloating<long double>("toLongDouble", "long double");
}

Integer Decimal::toInteger() const {
    if (!isFinite())
        throw std::overflow_error("Decimal::toInteger: 非有限值");
    if (exp_ < 0)
        throw std::domain_error("Decimal::toInteger: 不是整数");
    if (mag_.empty()) return Integer{};
    const i64 total = satAdd(decDigits(mag_), exp_);
    if (total > config().maxOutputChars)
        throw std::length_error("Decimal::toInteger: 结果过大");
    std::string digits = toDigits(mag_);
    digits.append(static_cast<std::size_t>(exp_), '0');
    if (neg_) digits.insert(digits.begin(), '-');
    return Integer(std::string_view(digits));   // 显式构造；整数串解析精确
}

// ---------------- 附加功能 ----------------
Decimal Decimal::abs() const {
    if (isNaN()) return *this;
    if (isUnsignedInfinity()) return unsignedInfinity();
    if (isInfinite()) return positiveInfinity();
    Decimal r = *this;
    r.neg_ = false;
    return r;
}

Decimal Decimal::pow(std::int64_t e) const {
    if (e == 0) return Decimal(1);   // NaN^0 = 1, ±inf^0 = 1, x^0 = 1
    if (isNaN()) return nan();
    if (e < 0) {
        if (isZero()) throw std::invalid_argument("Decimal::pow: 0 的负指数");
        if (isInfinite()) return Decimal();   // 无穷的负指数 → 0
        // 防 INT64_MIN 取反溢出：-(e+1) = |e|-1，再乘一次底数凑齐 |e|
        const i64 q = -(e + 1);
        return Decimal(1) / (this->pow(q) * *this);
    }
    // e > 0：快速幂，复用 operator*（含无穷符号规则），强异常安全
    Decimal result(1);
    Decimal base = *this;
    while (e > 0) {
        if (e & 1) result = result * base;
        e >>= 1;
        if (e > 0) base = base * base;
    }
    return result;
}

Decimal Decimal::gcd(const Decimal& other) const {
    if (isNaN() || other.isNaN()) return nan();
    if (isInfinite() || other.isInfinite()) return positiveInfinity();
    if (exp_ < 0) throw std::domain_error("Decimal::gcd: 不是整数");
    if (other.exp_ < 0) throw std::domain_error("Decimal::gcd: 不是整数");
    // 对齐展开防护（与 operator+/cmpAbs 一致）：在 mulPow10 分配内存之前
    // 估算展开后的十进制位数 = decDigits(mag) + exp，超过 alignLimit 即抛。
    // satAdd 防止 decDigits + exp 溢出（exp >= 0 已保证，satSub 亦防极端值）。
    const i64 aAlign = satAdd(decDigits(mag_), exp_);
    const i64 bAlign = satAdd(decDigits(other.mag_), other.exp_);
    if (std::max(aAlign, bAlign) > config().alignLimit)
        throw std::length_error("Decimal: 对齐展开超过 alignLimit");
    // 整数值 = mag × 10^exp（exp >= 0），展开成纯 limb 整数后取模
    LimbVec a = mulPow10(mag_, exp_);
    LimbVec b = mulPow10(other.mag_, other.exp_);
    while (!b.empty()) {
        LimbVec q, r;
        divmodMag(a, b, q, r);
        a = std::move(b);
        b = std::move(r);
    }
    Decimal r;
    r.mag_ = std::move(a);
    r.normalize();   // 保证唯一表示，否则与等值的规范化 Decimal 相比 hash 不一致
    return r;
}

Decimal Decimal::lcm(const Decimal& other) const {
    if (isNaN() || other.isNaN()) return nan();
    if (isInfinite() || other.isInfinite()) return positiveInfinity();
    if (exp_ < 0) throw std::domain_error("Decimal::lcm: 不是整数");
    if (other.exp_ < 0) throw std::domain_error("Decimal::lcm: 不是整数");
    if (isZero() || other.isZero()) return Decimal();
    const Decimal g = this->gcd(other);   // 内部已做对齐展开防护
    // 中间结果 |a|/gcd × |b| 仍需展开 mag × 10^exp（同 gcd 的防护，先估算后分配）
    const i64 aAlign = satAdd(decDigits(mag_), exp_);
    const i64 bAlign = satAdd(decDigits(other.mag_), other.exp_);
    if (std::max(aAlign, bAlign) > config().alignLimit)
        throw std::length_error("Decimal: 对齐展开超过 alignLimit");
    LimbVec a = mulPow10(mag_, exp_);
    LimbVec b = mulPow10(other.mag_, other.exp_);
    LimbVec q, r;
    // gcd 结果已 normalize（尾随零并入 g.exp_），除法必须用完整整数值
    // mag × 10^exp 展开；g ≤ |a| 保证其位数已被上面的 alignLimit 检查覆盖。
    divmodMag(a, mulPow10(g.mag_, g.exp_), q, r);   // |a| / gcd，余数必为 0
    Decimal res;
    res.mag_ = mulMag(q, b);
    res.normalize();   // 同上：保证唯一表示，hash 与 == 一致
    return res;
}

// ---------------- 流 ----------------
std::ostream& operator<<(std::ostream& os, const Decimal& v) {
    return os << v.toString();
}

std::istream& operator>>(std::istream& is, Decimal& v) {
    std::string token;
    if (!(is >> token)) return is;

    try {
        Decimal tmp = Decimal::fromString(std::move(token));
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
void Decimal::assignUnsigned(unsigned long long u) {
    while (u > 0) {
        mag_.push_back(static_cast<u32>(u % kBase));
        u /= kBase;
    }
}

void Decimal::normalize() {
    if (kind_ != Kind::Finite) return;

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
        exp_ = satAdd(exp_, satMul(9, static_cast<i64>(z)));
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
        LimbVec q;
        divSmall(mag_, divisor, q);
        trim(q);
        mag_ = std::move(q);
        exp_ = satAdd(exp_, static_cast<i64>(zeros));
    }
}

long long Decimal::satAdd(long long a, long long b) noexcept {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b)
        return std::numeric_limits<i64>::max();
    if (b < 0 && a < std::numeric_limits<i64>::min() - b)
        return std::numeric_limits<i64>::min();
    return a + b;
}

long long Decimal::satSub(long long a, long long b) noexcept {
    if (b > 0 && a < std::numeric_limits<i64>::min() + b)
        return std::numeric_limits<i64>::min();
    if (b < 0 && a > std::numeric_limits<i64>::max() + b)
        return std::numeric_limits<i64>::max();
    return a - b;
}

long long Decimal::satMul(long long a, long long b) noexcept {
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

int Decimal::cmpAbs(const Decimal& o) const {
    if (mag_.empty() && o.mag_.empty()) return 0;
    if (mag_.empty()) return -1;
    if (o.mag_.empty()) return 1;

    const i64 aMag = satAdd(decDigits(mag_), exp_);
    const i64 bMag = satAdd(decDigits(o.mag_), o.exp_);
    if (aMag != bMag) return (aMag < bMag) ? -1 : 1;

    const i64 e = std::min(exp_, o.exp_);
    // 指数相等时两操作数都直接用 mag_ 比较，根本不发生 mulPow10 展开，
    // 不能按「展开后的位数」拒绝比较——否则两个同指数的大数（如 20 万位×20 万位
    // 的乘积，位数超 alignLimit 但 exp 差为 0）一比较就误抛 length_error，
    // 异常逃出 main 导致 terminate/abort（Release 下表现为无声退出码 127）。
    if (exp_ != o.exp_) {
        const i64 aAlign = satAdd(decDigits(mag_), satSub(exp_, e));
        const i64 bAlign = satAdd(decDigits(o.mag_), satSub(o.exp_, e));
        if (std::max(aAlign, bAlign) > config().alignLimit)
            throw std::length_error("Decimal: 对齐展开超过 alignLimit");
    }
    LimbVec a = (exp_ >= o.exp_) ? mulPow10(mag_, exp_ - e) : mag_;
    LimbVec b = (o.exp_ >= exp_) ? mulPow10(o.mag_, o.exp_ - e) : o.mag_;
    return cmpMag(a, b);
}

long long Decimal::checkedAdd(long long a, long long b) {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b)
        throw std::overflow_error("Decimal: 指数溢出");
    if (b < 0 && a < std::numeric_limits<i64>::min() - b)
        throw std::overflow_error("Decimal: 指数溢出");
    return a + b;
}

long long Decimal::checkedSub(long long a, long long b) {
    if (b < 0 && a > std::numeric_limits<i64>::max() + b)
        throw std::overflow_error("Decimal: 指数溢出");
    if (b > 0 && a < std::numeric_limits<i64>::min() + b)
        throw std::overflow_error("Decimal: 指数溢出");
    return a - b;
}

// ================= 大整数底层 =================
void Decimal::trim(LimbVec& v) {
    while (!v.empty() && v.back() == 0) v.pop_back();
}

int Decimal::cmpMag(const LimbVec& a, const LimbVec& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = a.size(); i-- > 0; )
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

std::vector<std::uint32_t> Decimal::addMag(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    const LimbVec& big = (a.size() >= b.size()) ? a : b;
    const LimbVec& sml = (a.size() >= b.size()) ? b : a;
    LimbVec r(big.size());
    u64 carry = 0;
    size_t i = 0;
    for (; i < sml.size(); ++i) {
        u64 cur = static_cast<u64>(big[i]) + sml[i] + carry;
        r[i] = static_cast<u32>(cur % kBase);
        carry = cur / kBase;
    }
    for (; i < big.size(); ++i) {
        u64 cur = static_cast<u64>(big[i]) + carry;
        r[i] = static_cast<u32>(cur % kBase);
        carry = cur / kBase;
    }
    if (carry) r.push_back(static_cast<u32>(carry));
    return r;
}

std::vector<std::uint32_t> Decimal::subMag(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    LimbVec r(a.size());
    i64 borrow = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        i64 cur = static_cast<i64>(a[i]) - borrow
            - (i < b.size() ? static_cast<i64>(b[i]) : 0);
        if (cur < 0) { cur += kBase; borrow = 1; } else borrow = 0;
        r[i] = static_cast<u32>(cur);
    }
    trim(r);
    return r;
}

std::vector<std::uint32_t> Decimal::mulMagSchoolbook(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    if (a.empty() || b.empty()) return {};
    LimbVec r(a.size() + b.size(), 0);
    for (size_t i = 0; i < a.size(); ++i) {
        u64 carry = 0;
        for (size_t j = 0; j < b.size(); ++j) {
            u64 cur = static_cast<u64>(a[i]) * b[j] + r[i + j] + carry;
            r[i + j] = static_cast<u32>(cur % kBase);
            carry = cur / kBase;
        }
        size_t k = i + b.size();
        while (carry) {
            u64 cur = static_cast<u64>(r[k]) + carry;
            r[k] = static_cast<u32>(cur % kBase);
            carry = cur / kBase;
            ++k;
        }
    }
    trim(r);
    return r;
}

void Decimal::addShifted(std::vector<std::uint32_t>& r, const std::vector<std::uint32_t>& p, size_t off) {
    u64 carry = 0;
    size_t i = 0;
    for (; i < p.size(); ++i) {
        u64 cur = static_cast<u64>(r[off + i]) + p[i] + carry;
        r[off + i] = static_cast<u32>(cur % kBase);
        carry = cur / kBase;
    }
    size_t k = off + i;
    while (carry) {
        u64 cur = static_cast<u64>(r[k]) + carry;
        r[k] = static_cast<u32>(cur % kBase);
        carry = cur / kBase;
        ++k;
    }
}

std::vector<std::uint32_t> Decimal::mulMagKaratsuba(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    const LimbVec* pa = &a;
    const LimbVec* pb = &b;
    if (pa->size() < pb->size()) std::swap(pa, pb);
    const size_t n = pb->size();
    if (n <= kKaratsubaThreshold) return mulMagSchoolbook(*pa, *pb);
    const size_t k = pa->size() / 2;
    const size_t kb = std::min(k, pb->size());
    LimbVec a0(pa->begin(), pa->begin() + static_cast<std::ptrdiff_t>(k));
    LimbVec a1(pa->begin() + static_cast<std::ptrdiff_t>(k), pa->end());
    LimbVec b0(pb->begin(), pb->begin() + static_cast<std::ptrdiff_t>(kb));
    LimbVec b1(pb->begin() + static_cast<std::ptrdiff_t>(kb), pb->end());
    LimbVec z0 = mulMagKaratsuba(a0, b0);
    LimbVec z2 = mulMagKaratsuba(a1, b1);
    LimbVec as = addMag(a0, a1);      // 和最大 k+1 limb
    LimbVec bs = addMag(b0, b1);
    LimbVec z1 = mulMagKaratsuba(as, bs);
    z1 = subMag(z1, z0);              // z1 - z0 ≥ z2，不会借穿
    z1 = subMag(z1, z2);
    LimbVec r(pa->size() + pb->size(), 0);
    std::copy(z0.begin(), z0.end(), r.begin());
    addShifted(r, z1, k);
    addShifted(r, z2, 2 * k);
    trim(r);
    return r;
}

std::vector<std::uint32_t> Decimal::mulMagParallel(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    const LimbVec& lng = (a.size() >= b.size()) ? a : b;
    const LimbVec& sht = (a.size() >= b.size()) ? b : a;
    unsigned mt = config().maxThreads;
    if (mt < 1) mt = 1;                       // 防御：maxThreads < 1 视为 1
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;                      // 无法获知核数时回退 4
    const unsigned T = std::min({ mt, hw, static_cast<unsigned>(lng.size()) });
    if (T <= 1) return mulMagKaratsuba(a, b); // 切块无意义，退回单线程
    const size_t block = (lng.size() + T - 1) / T;
    std::vector<std::future<LimbVec>> futs;
    futs.reserve(T);
    for (unsigned t = 0; t < T; ++t) {
        const size_t lo = static_cast<size_t>(t) * block;
        if (lo >= lng.size()) break;
        const size_t hi = std::min(lo + block, lng.size());
        // 线程内跑纯单线程 Karatsuba；块与整个 sht 只读共享，无数据竞争
        futs.push_back(std::async(std::launch::async, [&lng, &sht, lo, hi] {
            return mulMagKaratsuba(
                LimbVec(lng.begin() + static_cast<std::ptrdiff_t>(lo),
                        lng.begin() + static_cast<std::ptrdiff_t>(hi)), sht);
        }));
    }
    LimbVec r(a.size() + b.size(), 0);
    for (unsigned t = 0; t < futs.size(); ++t) {
        LimbVec part = futs[t].get();         // 异常在此重新抛出
        addShifted(r, part, static_cast<size_t>(t) * block);
    }
    trim(r);
    return r;
}

std::vector<std::uint32_t> Decimal::mulMag(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    if (a.empty() || b.empty()) return {};
    i64 thr = config().mulThreadThreshold;
    if (thr < 1) thr = 1;                     // 防御：阈值 < 1 视为 1
    if (static_cast<i64>(std::min(a.size(), b.size())) > thr)
        return mulMagParallel(a, b);
    return mulMagKaratsuba(a, b);
}

std::vector<std::uint32_t> Decimal::mulSmall(const std::vector<std::uint32_t>& a, std::uint32_t m) {
    if (m == 0 || a.empty()) return {};
    LimbVec r(a.size());
    u64 carry = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        u64 cur = static_cast<u64>(a[i]) * m + carry;
        r[i] = static_cast<u32>(cur % kBase);
        carry = cur / kBase;
    }
    while (carry) {
        r.push_back(static_cast<u32>(carry % kBase));
        carry /= kBase;
    }
    return r;
}

std::vector<std::uint32_t> Decimal::mulPow10(const std::vector<std::uint32_t>& a, long long n) {
    if (a.empty() || n <= 0) return a;
    LimbVec r = a;
    const i64 whole = n / 9, rem = n % 9;
    u32 p = 1;
    for (i64 i = 0; i < rem; ++i) p *= 10;
    if (p != 1) r = mulSmall(r, p);
    if (whole > 0) r.insert(r.begin(), static_cast<size_t>(whole), 0);
    return r;
}

std::uint32_t Decimal::divSmall(const std::vector<std::uint32_t>& a, std::uint32_t d, std::vector<std::uint32_t>& q) {
    q.resize(a.size());
    u64 rem = 0;
    for (size_t i = a.size(); i-- > 0; ) {
        u64 cur = static_cast<u64>(a[i]) + rem * kBase;
        q[i] = static_cast<u32>(cur / d);
        rem = cur % d;
    }
    return static_cast<u32>(rem);
}

void Decimal::divmodMag(const std::vector<std::uint32_t>& uu, const std::vector<std::uint32_t>& vv,
                        std::vector<std::uint32_t>& qq, std::vector<std::uint32_t>& rr) {
    if (vv.empty()) throw std::invalid_argument("Decimal: 除数为 0");
    if (cmpMag(uu, vv) < 0) { qq.clear(); rr = uu; return; }

    if (vv.size() == 1) {
        u32 rem = divSmall(uu, vv[0], qq);
        trim(qq);
        rr.clear();
        if (rem) rr.push_back(rem);
        return;
    }

    const u64 B = kBase;
    const u32 d = static_cast<u32>(B / (static_cast<u64>(vv.back()) + 1));
    LimbVec v = mulSmall(vv, d);
    LimbVec u = mulSmall(uu, d);

    const size_t n = v.size();
    const size_t m = u.size() - n;
    u.push_back(0);
    qq.assign(m + 1, 0);

    for (size_t j = m + 1; j-- > 0; ) {
        u64 num = static_cast<u64>(u[j + n]) * B + u[j + n - 1];
        u64 qhat = num / v[n - 1];
        u64 rhat = num % v[n - 1];
        while (qhat >= B ||
               qhat * v[n - 2] > B * rhat + u[j + n - 2]) {
            --qhat;
            rhat += v[n - 1];
            if (rhat >= B) break;
        }
        i64 borrow = 0;
        u64 carry = 0;
        for (size_t i = 0; i < n; ++i) {
            u64 p = qhat * v[i] + carry;
            carry = p / B;
            i64 sub = static_cast<i64>(u[j + i]) - static_cast<i64>(p % B) + borrow;
            if (sub < 0) { sub += static_cast<i64>(B); borrow = -1; } else borrow = 0;
            u[j + i] = static_cast<u32>(sub);
        }
        i64 sub = static_cast<i64>(u[j + n]) - static_cast<i64>(carry) + borrow;
        if (sub < 0) {
            --qhat;
            u[j + n] = static_cast<u32>(sub + static_cast<i64>(B));
            u64 c = 0;
            for (size_t i = 0; i < n; ++i) {
                u64 s = static_cast<u64>(u[j + i]) + v[i] + c;
                u[j + i] = static_cast<u32>(s % B);
                c = s / B;
            }
            u[j + n] = static_cast<u32>(static_cast<u64>(u[j + n]) + c);
        } else {
            u[j + n] = static_cast<u32>(sub);
        }
        assert(qhat < B && "divmodMag: qhat out of range");
        qq[j] = static_cast<u32>(qhat);
    }

    LimbVec rem(u.begin(), u.begin() + static_cast<std::ptrdiff_t>(n));
    LimbVec tmp;
    [[maybe_unused]] u32 rmd = divSmall(rem, d, tmp);
    // 归一化除法余数应能被 d 整除；用断言暴露潜在 bug，而不是静默 push。
    assert(rmd == 0 && "divmodMag: normalized remainder must be divisible by d");
    rem = std::move(tmp);
    trim(rem);
    rr = rem;
    trim(qq);
}

// ---------- 十进制字符串 <-> limb 数组 ----------
std::vector<std::uint32_t> Decimal::fromDigits(const std::string& s) {
    LimbVec v;
    size_t i = s.size();
    while (i > 0) {
        size_t lo = (i >= 9) ? i - 9 : 0;
        u32 val = 0;
        for (size_t j = lo; j < i; ++j)
            val = val * 10 + static_cast<u32>(s[j] - '0');
        v.push_back(val);
        i = lo;
    }
    trim(v);
    return v;
}

std::string Decimal::toDigits(const LimbVec& a) {
    if (a.empty()) return "0";
    std::string s = std::to_string(a.back());
    // 每个 limb 恰好 9 位十进制，一次 reserve 避免反复扩容
    s.reserve(a.size() * 9 + 1);
    char buf[10];
    for (size_t i = a.size() - 1; i-- > 0; ) {
        auto res = std::to_chars(buf, buf + 10, a[i]);
        size_t n = static_cast<size_t>(res.ptr - buf);
        s.append(9 - n, '0');
        s.append(buf, n);
    }
    return s;
}

long long Decimal::decDigits(const std::vector<std::uint32_t>& a) noexcept {
    if (a.empty()) return 1;
    u32 hi = a.back();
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

bool Decimal::iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + 32);
        if (ca != cb) return false;
    }
    return true;
}

Decimal Decimal::fromString(std::string s) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
        neg = (s[i] == '-');
        ++i;
    }

    // 特殊值：大小写不敏感地接受 infinity / nan。'-infinity' 为负无穷，
    // '+infinity' 为正无穷，不带符号的 "infinity" 为无符号无穷（与 toString()
    // 一一对应，保证往返自洽）；带任意符号的 nan 都解析为 NaN；
    // 缩写 inf 不接受（抛 invalid_argument）。
    {
        std::string_view rest(s.data() + i, s.size() - i);
        if (iequals(rest, "infinity")) {
            Decimal r;
            r.kind_ = neg ? Kind::NegativeInfinity
                : (i > 0 ? Kind::PositiveInfinity : Kind::Infinity);
            return r;
        }
        if (iequals(rest, "nan")) {
            Decimal r;
            r.kind_ = Kind::NaN;
            return r;
        }
    }

    std::string digits;
    i64 exp10 = 0;
    bool seenDigit = false, seenDot = false;
    for (; i < s.size(); ++i) {
        char c = s[i];
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits.push_back(c);
            if (seenDot) --exp10;
            seenDigit = true;
        } else if (c == '.' && !seenDot) {
            seenDot = true;
        } else if (c == 'e' || c == 'E') {
            std::string_view expStr(s.data() + i + 1, s.size() - i - 1);
            if (expStr.empty())
                throw std::invalid_argument("Decimal: 缺少指数数字");
            size_t k = 0;
            bool expNeg = false;
            if (expStr[0] == '+' || expStr[0] == '-') {
                expNeg = (expStr[0] == '-');
                k = 1;
            }
            if (k >= expStr.size())
                throw std::invalid_argument("Decimal: 指数非法");
            for (size_t j = k; j < expStr.size(); ++j) {
                if (!std::isdigit(static_cast<unsigned char>(expStr[j])))
                    throw std::invalid_argument("Decimal: 指数非法");
            }
            i64 ev = 0;
            auto [ptr, ec] = std::from_chars(
                expStr.data() + k, expStr.data() + expStr.size(), ev);
            if (ec == std::errc::result_out_of_range)
                throw std::overflow_error("Decimal: 指数超出范围");
            if (ec != std::errc() || ptr != expStr.data() + expStr.size())
                throw std::invalid_argument("Decimal: 指数非法");
            if (expNeg) exp10 = checkedSub(exp10, ev);
            else        exp10 = checkedAdd(exp10, ev);
            break;
        } else {
            throw std::invalid_argument("Decimal: 字符串含非法字符");
        }
    }
    if (!seenDigit) throw std::invalid_argument("Decimal: 字符串含非法字符");

    size_t p = digits.find_first_not_of('0');
    if (p == std::string::npos) return Decimal();
    digits.erase(0, p);
    size_t q = digits.find_last_not_of('0');
    if (q + 1 < digits.size()) {
        exp10 = checkedAdd(exp10, static_cast<i64>(digits.size() - (q + 1)));
        digits.erase(q + 1);
    }

    Decimal r;
    r.mag_ = fromDigits(digits);
    r.exp_ = exp10;
    r.neg_ = neg;
    r.normalize();
    return r;
}

// ================= 混合比较与混合四则定义 =================
bool operator==(const Integer& a, const Decimal& b) { return Decimal(a) == b; }
bool operator==(const Decimal& a, const Integer& b) { return a == Decimal(b); }
std::partial_ordering operator<=>(const Integer& a, const Decimal& b) { return Decimal(a) <=> b; }
std::partial_ordering operator<=>(const Decimal& a, const Integer& b) { return a <=> Decimal(b); }

Decimal operator+(const Integer& a, const Decimal& b) { return Decimal(a) + b; }
Decimal operator+(const Decimal& a, const Integer& b) { return a + Decimal(b); }
Decimal operator-(const Integer& a, const Decimal& b) { return Decimal(a) - b; }
Decimal operator-(const Decimal& a, const Integer& b) { return a - Decimal(b); }
Decimal operator*(const Integer& a, const Decimal& b) { return Decimal(a) * b; }
Decimal operator*(const Decimal& a, const Integer& b) { return a * Decimal(b); }
Decimal operator/(const Integer& a, const Decimal& b) { return Decimal(a) / b; }
Decimal operator/(const Decimal& a, const Integer& b) { return a / Decimal(b); }

// ============================================================
// 内部辅助命名空间：仅为支撑下列自由函数实现，不建议直接使用。
// （仅在本翻译单元定义，不对外暴露。）
// ============================================================
namespace dmath {
    // 工作精度：divPrecision + 10 位保护数字
    long long workPrecision() {
        return Decimal::config().divPrecision + 10;
    }
    // 把 x 舍入到 p 位有效数字（HalfUp）。divide 只补精度不截断，所以走科学计数字符串
    // 截断：有效数字 ≤ p 时原样返回；否则看第 p+1 位进位（99..9 全进位时指数 +1）。
    Decimal roundTo(const Decimal& x, long long p) {
        if (!x.isFinite() || x.isZero()) return x;
        const std::string s = x.toScientificString();   // [-]d[.dddd]E±XX（全部有效数字）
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
        return Decimal((neg ? "-" : "") + m + "E" + std::to_string(e));   // 显式 string 构造
    }
    // 相邻两次迭代在 p 位有效数字下相等即收敛
    bool converged(const Decimal& x, const Decimal& y, long long p) {
        return roundTo(x, p) == roundTo(y, p);
    }
    // 级数终止判断：当前项 < 10^-p（科学指数 = exp + prec − 1，直接比指数，
    // 不做除法）。零项同样视为可忽略。
    bool negligible(const Decimal& term, long long p) {
        return term.isZero() || term.exponent() + term.precision() - 1 < -p;
    }

    // 按十进制字符串截断 / 进位的取整内核（floor/ceil/trunc/round 共用）。
    // 有限值且 exp_ < 0（确有非零小数部分）才走到这里；mode：0 trunc、
    // 1 floor（向 −∞）、2 ceil（向 +∞）、3 round（四舍五入 HalfUp，远离零）。
    // trunc/round 按首位被丢弃数字决定；floor/ceil 看是否存在非零小数部分
    // （normalize 保证 exp_ < 0 时末位数字非 0，小数部分必然非零）。
    Decimal roundCore(const Decimal& x, int mode) {
        std::string s = x.toString();            // [-]ddd.ddd / [-]0.ddd
        const bool neg = !s.empty() && s[0] == '-';
        if (neg) s.erase(s.begin());
        const std::size_t dot = s.find('.');
        std::string ip = (dot == std::string::npos) ? s : s.substr(0, dot);
        const std::string fp = (dot == std::string::npos) ? std::string() : s.substr(dot + 1);
        const int firstFrac = fp.empty() ? 0 : fp.front() - '0';
        bool up = false;                          // 整数部分是否需要 +1
        switch (mode) {
            case 0: up = false; break;                                                        // trunc
            case 1: up = neg; break;                                                          // floor
            case 2: up = !neg; break;                                                         // ceil
            default: up = firstFrac >= 5; break;                                              // round HalfUp
        }
        if (!up) {
            if (ip == "0") return Decimal();                  // ±0.xxx 向零/向下到 0
            return Decimal(neg ? "-" + ip : ip);              // 显式 string 构造，精确
        }
        // 整数部分 +1（纯数字串进位）
        std::string r = ip;
        std::size_t i = r.size();
        for (; i > 0; --i) {
            if (r[i - 1] != '9') { ++r[i - 1]; break; }
            r[i - 1] = '0';
        }
        if (i == 0) r.insert(r.begin(), '1');
        return Decimal(neg ? "-" + r : r);
    }

    // ---- 级数 ----
    // atan 泰勒级数：Σ (−1)^k x^(2k+1)/(2k+1)，|x| < 1 收敛
    Decimal atanTaylor(const Decimal& x, long long p) {
        const Decimal x2 = x * x;
        Decimal term = x;
        Decimal sum = x;
        bool neg = true;
        const long long maxIter = 4 * p + 100;   // 防死循环保护
        for (long long k = 1; k < maxIter; ++k) {
            term = (term * x2 * Decimal(2 * k - 1)).divide(Decimal(2 * k + 1), p + 10);
            term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = neg ? sum - term : sum + term;
            neg = !neg;
        }
        return sum;
    }
    // atanh 泰勒级数：Σ x^(2k+1)/(2k+1)，|x| < 1 收敛（log 内核用）
    Decimal atanhTaylor(const Decimal& t, long long p) {
        const Decimal t2 = t * t;
        Decimal term = t;
        Decimal sum = t;
        const long long maxIter = 6 * p + 100;
        for (long long k = 1; k < maxIter; ++k) {
            term = (term * t2 * Decimal(2 * k - 1)).divide(Decimal(2 * k + 1), p + 10);
            term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = sum + term;
        }
        return sum;
    }
    // exp 泰勒级数：Σ f^k/k!（用于 f ∈ [0,1) 与 e^1）
    Decimal expSeries(const Decimal& f, long long p) {
        Decimal term(1);
        Decimal sum(1);
        const long long maxIter = p + 60;
        for (long long k = 1; k < maxIter; ++k) {
            term = (term * f).divide(Decimal(k), p + 10);
            term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = sum + term;
        }
        return sum;
    }
    // sin 泰勒级数（|r| ≤ π/4 时快速收敛）
    Decimal sinTaylor(const Decimal& r, long long p) {
        const Decimal r2 = r * r;
        Decimal term = r;
        Decimal sum = r;
        bool neg = true;
        const long long maxIter = 4 * p + 100;
        for (long long k = 1; k < maxIter; ++k) {
            term = (term * r2).divide(Decimal((2 * k) * (2 * k + 1)), p + 10);
            term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = neg ? sum - term : sum + term;
            neg = !neg;
        }
        return sum;
    }
    // cos 泰勒级数（|r| ≤ π/4 时快速收敛）
    Decimal cosTaylor(const Decimal& r, long long p) {
        const Decimal r2 = r * r;
        Decimal term(1);
        Decimal sum(1);
        bool neg = true;
        const long long maxIter = 4 * p + 100;
        for (long long k = 1; k < maxIter; ++k) {
            term = (term * r2).divide(Decimal((2 * k - 1) * (2 * k)), p + 10);
            term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
            if (negligible(term, p)) break;
            sum = neg ? sum - term : sum + term;
            neg = !neg;
        }
        return sum;
    }

    // ---- 高精度 π：Machin 公式 π = 16·atan(1/5) − 4·atan(1/239) ----
    Decimal computePi(long long p) {
        const Decimal inv5 = Decimal(1).divide(Decimal(5), p);
        const Decimal inv239 = Decimal(1).divide(Decimal(239), p);
        return atanTaylor(inv5, p) * Decimal(16) - atanTaylor(inv239, p) * Decimal(4);
    }
    struct PiCache {
        Decimal value;
        long long prec = 0;
        std::mutex mu;
    };
    // 按精度缓存（首次或精度提升时重算）；加锁保证多线程下无数据竞争
    const Decimal& piCached(long long p) {
        static PiCache cache;
        std::lock_guard<std::mutex> lk(cache.mu);
        if (cache.prec < p) {
            cache.value = computePi(p + 10);
            cache.prec = p + 10;
        }
        return cache.value;
    }

    // ---- 牛顿迭代内核 ----
    // sqrt：x ← (x + a/x)/2。初值 10^(e/2)（e 为科学指数），任意正初值均收敛，
    // 量级估计只为减少迭代次数。除法按 p 位有效数字。
    Decimal sqrtNewton(const Decimal& a, long long p) {
        const long long ex = a.exponent();
        if (ex > (std::numeric_limits<long long>::max)() - a.precision())
            throw std::length_error("Decimal::sqrt: 指数过大");
        const long long e = ex + a.precision() - 1;
        Decimal x = Decimal(10).pow((e + 1) / 2);
        const long long maxIter = 4 * p + 100;
        for (long long i = 0; i < maxIter; ++i) {
            Decimal next = (x + a.divide(x, p)).divide(Decimal(2), p + 10);
            next = roundTo(next, p + 5);   // keep digit count bounded each iter
            if (converged(next, x, p)) { x = next; break; }
            x = next;
        }
        return x;
    }
    // cbrt：x ← (2x + a/x²)/3（对 |a| 迭代，符号在外层处理）
    Decimal cbrtNewton(const Decimal& aAbs, long long p) {
        const long long ex = aAbs.exponent();
        if (ex > (std::numeric_limits<long long>::max)() - aAbs.precision())
            throw std::length_error("Decimal::cbrt: 指数过大");
        const long long e = ex + aAbs.precision() - 1;
        Decimal x = Decimal(10).pow((e + 1) / 3);
        const long long maxIter = 6 * p + 100;
        for (long long i = 0; i < maxIter; ++i) {
            const Decimal ax = aAbs.divide(x * x, p + 10);
            Decimal next = (x * Decimal(2) + ax).divide(Decimal(3), p + 10);
            next = roundTo(next, p + 5);
            if (converged(next, x, p)) { x = next; break; }
            x = next;
        }
        return x;
    }

    // exp 内核：x 有限。x = n + f（n = ⌊x⌋，f ∈ [0,1)）；e^x = e^n × e^f。
    // 负数转成正数计算后取倒数。n 上限保护：e^n 位数 ≈ 0.4343·n，超过即拒绝，
    // 防无意义的超长计算。
    Decimal expCore(const Decimal& x, long long p) {
        if (x.isNegative())
            return Decimal(1).divide(expCore(-x, p), p + 10);
        const Decimal n = roundCore(x, 1);                 // floor（精确，无精度舍入）
        if (n > Decimal(2'000'000))
            throw std::length_error("Decimal::exp: 结果位数过多");
        const long long ni = n.toInt64();
        const Decimal f = x - n;
        const Decimal ef = expSeries(f, p);
        if (ni == 0) return ef;
        const Decimal e = roundTo(expSeries(Decimal(1), p + 10), p + 10);
        return e.pow(ni) * ef;
    }

    // log 内核：x 有限正数。x < 1 先取倒数；反复开平方把 x 归约到 (0,2)，
    // 再用 log(x) = 2·atanh((x−1)/(x+1))，最后乘回 2^k。
    Decimal logCore(const Decimal& x, long long p) {
        bool invert = false;
        Decimal v = x;
        if (v < Decimal(1)) {
            v = Decimal(1).divide(v, p + 10);
            invert = true;
        }
        long long k = 0;
        while (v >= Decimal(2)) {
            v = sqrtNewton(v, p + 10);
            ++k;
        }
        const Decimal t = (v - Decimal(1)).divide(v + Decimal(1), p + 10);
        Decimal s = atanhTaylor(t, p + 10) * Decimal(2);
        if (k > 0) s = s * Decimal(2).pow(k);              // 2^k 精确
        if (invert) s = -s;
        return s;
    }

    // atan 内核（v ≥ 0 有限）：|v|>1 用 π/2 − atan(1/v) 归约；否则半角公式
    // atan(v) = 2·atan(v/(1+√(1+v²))) 把参数压到 ≤ 0.4142 再泰勒展开。
    Decimal atanUnit(const Decimal& v, long long p) {
        const Decimal sq = sqrtNewton(Decimal(1) + v * v, p + 20);
        const Decimal u = v.divide(Decimal(1) + sq, p + 20);
        return atanTaylor(u, p + 10) * Decimal(2);
    }
    Decimal atanAny(const Decimal& v, long long p) {
        const Decimal& pi = piCached(p + 10);
        const Decimal halfPi = pi.divide(Decimal(2), p + 20);
        if (v == Decimal(1)) return halfPi.divide(Decimal(2), p + 10);
        if (v > Decimal(1)) return halfPi - atanUnit(Decimal(1).divide(v, p + 20), p);
        return atanUnit(v, p);
    }
    // asin 内核：v ∈ [0,1] 有限；asin(v) = atan(v/√(1−v²))
    Decimal asinCore(const Decimal& v, long long p) {
        const Decimal one(1);
        if (v == one) {
            const Decimal& pi = piCached(p + 10);
            return pi.divide(Decimal(2), p + 20);
        }
        return atanUnit(v.divide(sqrtNewton(one - v * v, p + 20), p + 20), p);
    }

    // sin/cos 参数归约 + 级数内核：n = round(x/(π/2))，r = x − n·π/2 ∈ [−π/4, π/4]，
    // 按 n mod 4 的象限把 sin/cos(r) 组合成结果。
    int mod4(const Decimal& n) {
        // n 为有限整数（可负）：十进制末两位决定 mod 4（100 是 4 的倍数），
        // 指数 ≥ 2 时末尾必为 "00"，toString 自然给出，无需特判。
        std::string s = n.toString();
        const bool neg = !s.empty() && s[0] == '-';
        if (neg) s.erase(s.begin());
        int lastTwo = 0;
        if (s.size() >= 2)
            lastTwo = (s[s.size() - 2] - '0') * 10 + (s[s.size() - 1] - '0');
        else if (s.size() == 1)
            lastTwo = s[0] - '0';
        int m = lastTwo % 4;
        if (neg && m != 0) m = 4 - m;                      // 负数归一化到 0..3
        return m;
    }
    Decimal sinCore(const Decimal& x, long long p) {
        const Decimal& pi = piCached(p + 10);
        const Decimal halfPi = pi.divide(Decimal(2), p + 20);
        // 商的整数位数估计，保证 round 截断正确；指数极端值提前拒绝（防 i64 溢出）
        const long long expx = x.exponent();
        if (expx > 900'000'000'000'000'000LL)
            throw std::length_error("Decimal::sin: 参数过大，无法归约");
        const long long idEst = x.precision() + expx;      // precision ≤ 1e8，不会溢出
        if (idEst > 1'000'000)
            throw std::length_error("Decimal::sin: 参数过大，无法归约");
        const long long qprec = std::max(p + 20, idEst + 10);
        const Decimal q = x.divide(halfPi, qprec);
        const Decimal n = roundCore(q, 3);                 // 最近整数（HalfUp）
        const Decimal r = x - n * halfPi;
        switch (mod4(n)) {
            case 0:  return sinTaylor(r, p + 10);
            case 1:  return cosTaylor(r, p + 10);
            case 2:  return -sinTaylor(r, p + 10);
            default: return -cosTaylor(r, p + 10);
        }
    }
    Decimal cosCore(const Decimal& x, long long p) {
        const Decimal& pi = piCached(p + 10);
        const Decimal halfPi = pi.divide(Decimal(2), p + 20);
        const long long expx = x.exponent();
        if (expx > 900'000'000'000'000'000LL)
            throw std::length_error("Decimal::cos: 参数过大，无法归约");
        const long long idEst = x.precision() + expx;
        if (idEst > 1'000'000)
            throw std::length_error("Decimal::cos: 参数过大，无法归约");
        const long long qprec = std::max(p + 20, idEst + 10);
        const Decimal q = x.divide(halfPi, qprec);
        const Decimal n = roundCore(q, 3);
        const Decimal r = x - n * halfPi;
        switch (mod4(n)) {
            case 0:  return cosTaylor(r, p + 10);
            case 1:  return -sinTaylor(r, p + 10);
            case 2:  return -cosTaylor(r, p + 10);
            default: return sinTaylor(r, p + 10);
        }
    }

    // sinh/cosh 内核：|x| ≤ 1 用级数避免 e^x − e^−x 的灾难性抵消；更大参数用
    // exp 组合（e^−x 相对 e^x 可忽略，无抵消问题）。
    Decimal sinhCore(const Decimal& x, long long p) {
        if (x.abs() <= Decimal(1)) {
            const Decimal x2 = x * x;
            Decimal term = x;
            Decimal sum = x;
            const long long maxIter = 4 * p + 100;
            for (long long k = 1; k < maxIter; ++k) {
                term = (term * x2).divide(Decimal((2 * k) * (2 * k + 1)), p + 10);
                term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
                if (negligible(term, p)) break;
                sum = sum + term;
            }
            return sum;
        }
        const Decimal e = expCore(x, p);
        const Decimal eInv = Decimal(1).divide(e, p + 10);
        return (e - eInv).divide(Decimal(2), p + 10);
    }
    Decimal coshCore(const Decimal& x, long long p) {
        if (x.abs() <= Decimal(1)) {
            const Decimal x2 = x * x;
            Decimal term(1);
            Decimal sum(1);
            const long long maxIter = 4 * p + 100;
            for (long long k = 1; k < maxIter; ++k) {
                term = (term * x2).divide(Decimal((2 * k - 1) * (2 * k)), p + 10);
                term = roundTo(term, p + 5);   // divide pads only, truncate noise digits each iter
                if (negligible(term, p)) break;
                sum = sum + term;
            }
            return sum;
        }
        const Decimal e = expCore(x.abs(), p);
        const Decimal eInv = Decimal(1).divide(e, p + 10);
        return (e + eInv).divide(Decimal(2), p + 10);
    }

    // a/b 商的整数位数上界（≤0 时商绝对值 < 1），供 fmod/remainder 选择除法精度。
    // 指数极端值提前拒绝，防 i64 溢出。
    long long quotientIntDigits(const Decimal& a, const Decimal& b) {
        const long long ea = a.exponent(), eb = b.exponent();
        if (ea > (std::numeric_limits<long long>::max)() / 2 ||
            eb < (std::numeric_limits<long long>::min)() / 2)
            throw std::length_error("Decimal: 参数指数过大");
        const long long d = a.precision() + ea - b.precision() - eb;
        return d > 0 ? d : 0;
    }
} // namespace dmath

// ================= 数学函数定义 =================

// ---- 取整 ----
Decimal floor(const Decimal& x) {
    if (!x.isFinite()) return x;
    if (x.exponent() >= 0 || x.isZero()) return x;
    return dmath::roundCore(x, 1);
}
Decimal ceil(const Decimal& x) {
    if (!x.isFinite()) return x;
    if (x.exponent() >= 0 || x.isZero()) return x;
    return dmath::roundCore(x, 2);
}
Decimal trunc(const Decimal& x) {
    if (!x.isFinite()) return x;
    if (x.exponent() >= 0 || x.isZero()) return x;
    return dmath::roundCore(x, 0);
}
Decimal round(const Decimal& x) {
    if (!x.isFinite()) return x;
    if (x.exponent() >= 0 || x.isZero()) return x;
    return dmath::roundCore(x, 3);
}

// ---- 绝对值 ----
Decimal abs(const Decimal& v) { return v.abs(); }
Decimal fabs(const Decimal& v) { return v.abs(); }

// ---- 平方根 / 立方根 ----
Decimal sqrt(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isNegativeInfinity()) return Decimal::nan();   // IEEE：sqrt(−∞) = NaN
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    if (x.isNegative()) throw std::domain_error("Decimal::sqrt: 负数");
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::sqrtNewton(x, p), Decimal::config().divPrecision);
}
Decimal cbrt(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return x;   // 符号随 kind 传播（−∞ → −∞）
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    Decimal r = dmath::cbrtNewton(x.abs(), p);
    if (x.isNegative()) r = -r;
    return dmath::roundTo(r, Decimal::config().divPrecision);
}

// ---- exp / log 家族 ----
Decimal exp(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isNegativeInfinity()) return Decimal();   // e^−∞ = 0
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    if (x.isZero()) return Decimal(1);
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::expCore(x, p), Decimal::config().divPrecision);
}
Decimal log(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isNegativeInfinity()) return Decimal::nan();   // IEEE：log(−∞) = NaN
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    if (x.isNegative()) throw std::domain_error("Decimal::log: 非正数");
    if (x.isZero()) return Decimal::negativeInfinity();      // IEEE：log(0) = −∞
    if (x == Decimal(1)) return Decimal();
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::logCore(x, p), Decimal::config().divPrecision);
}
Decimal log2(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isNegativeInfinity()) return Decimal::nan();
        return x;
    }
    if (x.isNegative()) throw std::domain_error("Decimal::log2: 非正数");
    if (x.isZero()) return Decimal::negativeInfinity();
    if (x == Decimal(1)) return Decimal();
    const long long p = dmath::workPrecision();
    const Decimal ln2 = dmath::logCore(Decimal(2), p);
    return dmath::roundTo(dmath::logCore(x, p).divide(ln2, p + 10),
                          Decimal::config().divPrecision);
}
Decimal log10(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isNegativeInfinity()) return Decimal::nan();
        return x;
    }
    if (x.isNegative()) throw std::domain_error("Decimal::log10: 非正数");
    if (x.isZero()) return Decimal::negativeInfinity();
    if (x == Decimal(1)) return Decimal();
    const long long p = dmath::workPrecision();
    const Decimal ln10 = dmath::logCore(Decimal(10), p);
    return dmath::roundTo(dmath::logCore(x, p).divide(ln10, p + 10),
                          Decimal::config().divPrecision);
}
Decimal log1p(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isNegativeInfinity()) throw std::domain_error("Decimal::log1p: x <= -1");
        return x;   // +∞ → +∞；无符号无穷原样传播
    }
    const Decimal t = Decimal(1) + x;
    if (t.isZero()) return Decimal::negativeInfinity();
    if (t.isNegative()) throw std::domain_error("Decimal::log1p: x <= -1");
    if (x.isZero()) return Decimal();
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::logCore(t, p), Decimal::config().divPrecision);
}

// ---- 幂 ----
Decimal pow(const Decimal& base, const Decimal& exp) {
    if (exp.isZero()) return Decimal(1);
    if (base.isNaN() || exp.isNaN()) return Decimal::nan();
    if (base.isZero()) {
        if (exp.isNegative()) throw std::invalid_argument("Decimal::pow: 0 的负指数");
        return Decimal();
    }
    const Decimal one(1);
    const Decimal bAbs = base.abs();
    if (exp.isInfinite()) {
        // 无穷指数：|底|>1 → 正指数 ±∞/负指数 0；|底|<1 反之；|底|=1 → 1
        if (bAbs == one) return Decimal(1);
        const bool gt1 = bAbs > one;
        const bool posExp = !exp.isNegative();   // 无符号无穷按正处理
        const bool toInf = (gt1 == posExp);
        if (exp.isUnsignedInfinity())
            return toInf ? Decimal::unsignedInfinity() : Decimal();
        return toInf ? Decimal::positiveInfinity() : Decimal();
    }
    if (base.isInfinite()) {
        if (exp.isNegative()) return Decimal();   // 无穷的负指数 → 0
        // 正指数：符号 = 底符号 × 指数奇偶；非整数指数视为偶
        if (base.isUnsignedInfinity()) return Decimal::unsignedInfinity();
        const bool neg = base.isNegativeInfinity() && exp.exponent() == 0 && exp.isOdd();
        return neg ? Decimal::negativeInfinity() : Decimal::positiveInfinity();
    }
    if (bAbs == one) {
        if (base.isNegative()) {
            if (exp.exponent() < 0) return Decimal::nan();   // (−1)^分数 → NaN
            return exp.isOdd() ? Decimal(-1) : Decimal(1);
        }
        return Decimal(1);
    }
    const bool negBase = base.isNegative();
    if (negBase && exp.exponent() < 0) return Decimal::nan();   // 负底数非整数指数
    const long long p = dmath::workPrecision();
    Decimal result = dmath::expCore(exp * dmath::logCore(bAbs, p + 10), p + 10);
    if (negBase && exp.isOdd()) result = -result;
    return dmath::roundTo(result, Decimal::config().divPrecision);
}

// ---- 三角函数 ----
Decimal sin(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return Decimal::nan();
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::sinCore(x, p), Decimal::config().divPrecision);
}
Decimal cos(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return Decimal::nan();
    if (x.isZero()) return Decimal(1);
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::cosCore(x, p), Decimal::config().divPrecision);
}
Decimal tan(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return Decimal::nan();
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    const Decimal s = dmath::sinCore(x, p);
    const Decimal c = dmath::cosCore(x, p);
    return dmath::roundTo(s.divide(c, p + 10), Decimal::config().divPrecision);
}
Decimal asin(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite() || x.abs() > Decimal(1))
        throw std::domain_error("Decimal::asin: |x| > 1");
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    Decimal r = dmath::asinCore(x.abs(), p);
    if (x.isNegative()) r = -r;
    return dmath::roundTo(r, Decimal::config().divPrecision);
}
Decimal acos(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite() || x.abs() > Decimal(1))
        throw std::domain_error("Decimal::acos: |x| > 1");
    const long long p = dmath::workPrecision();
    const Decimal& pi = dmath::piCached(p + 10);
    const Decimal halfPi = pi.divide(Decimal(2), p + 20);
    // acos 是偶函数：acos(x) = π/2 − asin(|x|)
    return dmath::roundTo(halfPi - dmath::asinCore(x.abs(), p),
                          Decimal::config().divPrecision);
}
Decimal atan(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) {
        if (x.isUnsignedInfinity()) return x;
        const long long p = dmath::workPrecision();
        const Decimal& pi = dmath::piCached(p + 10);
        const Decimal halfPi = pi.divide(Decimal(2), p + 20);
        return dmath::roundTo(x.isNegative() ? -halfPi : halfPi,
                              Decimal::config().divPrecision);
    }
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    Decimal r = dmath::atanAny(x.abs(), p);
    if (x.isNegative()) r = -r;
    return dmath::roundTo(r, Decimal::config().divPrecision);
}
Decimal atan2(const Decimal& y, const Decimal& x) {
    if (x.isNaN() || y.isNaN()) return Decimal::nan();
    const long long p = dmath::workPrecision();
    const Decimal& pi = dmath::piCached(p + 10);
    const Decimal halfPi = pi.divide(Decimal(2), p + 20);
    if (y.isInfinite()) {
        if (y.isUnsignedInfinity()) return Decimal::nan();
        return dmath::roundTo(y.isNegative() ? -halfPi : halfPi,
                              Decimal::config().divPrecision);
    }
    if (x.isInfinite()) {
        if (x.isUnsignedInfinity()) return Decimal::nan();
        if (x.isNegative())
            return dmath::roundTo(y.isNegative() ? -pi : pi, Decimal::config().divPrecision);
        return Decimal();
    }
    if (x.isZero()) {
        if (y.isZero()) throw std::domain_error("Decimal::atan2: 两参数均为 0");
        return dmath::roundTo(y.isNegative() ? -halfPi : halfPi,
                              Decimal::config().divPrecision);
    }
    const Decimal a = dmath::atanAny(y.abs().divide(x.abs(), p + 20), p);
    Decimal result;
    if (x > Decimal(0)) {
        result = y.isNegative() ? -a : a;
    } else {
        result = y.isNegative() ? (a - pi) : (pi - a);   // 第二、三象限
    }
    return dmath::roundTo(result, Decimal::config().divPrecision);
}

// ---- 双曲函数 ----
Decimal sinh(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return x;   // 符号随 kind 传播
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::sinhCore(x, p), Decimal::config().divPrecision);
}
Decimal cosh(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return x;   // ±∞ / 无符号无穷 → +∞ / 无符号无穷
    if (x.isZero()) return Decimal(1);
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::coshCore(x, p), Decimal::config().divPrecision);
}
Decimal tanh(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return x.isNegative() ? Decimal(-1) : Decimal(1);
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    const Decimal s = dmath::sinhCore(x, p);
    const Decimal c = dmath::coshCore(x, p);
    return dmath::roundTo(s.divide(c, p + 10), Decimal::config().divPrecision);
}
Decimal asinh(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isInfinite()) return x;   // 符号随 kind 传播
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    const Decimal r = x.abs() + dmath::sqrtNewton(x.abs() * x.abs() + Decimal(1), p + 20);
    Decimal result = dmath::logCore(r, p + 10);
    if (x.isNegative()) result = -result;
    return dmath::roundTo(result, Decimal::config().divPrecision);
}
Decimal acosh(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.isPositiveInfinity()) return x;
    if (x.isNegativeInfinity() || x.isUnsignedInfinity() || x < Decimal(1))
        throw std::domain_error("Decimal::acosh: x < 1");
    const long long p = dmath::workPrecision();
    const Decimal r = x + dmath::sqrtNewton(x * x - Decimal(1), p + 20);
    return dmath::roundTo(dmath::logCore(r, p + 10), Decimal::config().divPrecision);
}
Decimal atanh(const Decimal& x) {
    if (x.isNaN()) return x;
    if (x.abs() >= Decimal(1)) throw std::domain_error("Decimal::atanh: |x| >= 1");
    if (x.isZero()) return x;
    const long long p = dmath::workPrecision();
    const Decimal t = (Decimal(1) + x).divide(Decimal(1) - x, p + 20);
    return dmath::roundTo(dmath::logCore(t, p + 10).divide(Decimal(2), p + 10),
                          Decimal::config().divPrecision);
}

// ---- 余数 ----
Decimal fmod(const Decimal& a, const Decimal& b) {
    if (a.isNaN() || b.isNaN()) return Decimal::nan();
    if (a.isInfinite() || b.isZero()) return Decimal::nan();
    if (b.isInfinite()) return a;
    if (a.isZero()) return a;
    const long long p = dmath::workPrecision();
    long long qprec = p + 10;
    const long long intD = dmath::quotientIntDigits(a, b);
    if (intD > 0) qprec = std::max(qprec, intD + 10);
    if (qprec > Decimal::config().maxOutputChars)
        throw std::length_error("Decimal::fmod: 商位数过多");
    Decimal q = a.divide(b, qprec);
    q = dmath::roundCore(q, 0);            // 向零截断（精确，无精度舍入）
    Decimal r = a - q * b;
    // 修正：r 调回 (−|b|, |b|) 且符号与 a 一致
    const Decimal ab = b.abs();
    for (int k = 0; k < 8 && !r.isZero(); ++k) {
        if (r.abs() >= ab) { r = r > Decimal(0) ? r - ab : r + ab; continue; }
        if ((r > Decimal(0)) == (a < Decimal(0))) { r = a < Decimal(0) ? r - ab : r + ab; }
        break;
    }
    return r;
}
Decimal remainder(const Decimal& a, const Decimal& b) {
    if (a.isNaN() || b.isNaN()) return Decimal::nan();
    if (a.isInfinite() || b.isZero()) return Decimal::nan();
    if (b.isInfinite()) return a;
    if (a.isZero()) return a;
    const long long p = dmath::workPrecision();
    long long qprec = p + 10;
    const long long intD = dmath::quotientIntDigits(a, b);
    if (intD > 0) qprec = std::max(qprec, intD + 10);
    if (qprec > Decimal::config().maxOutputChars)
        throw std::length_error("Decimal::remainder: 商位数过多");
    Decimal q = dmath::roundCore(a.divide(b, qprec), 3);   // 最近整数（HalfUp）
    Decimal r = a - q * b;
    // 修正：|r| 调回 ≤ |b|/2（/2 在十进制下精确终止）
    const Decimal ab = b.abs();
    const Decimal half = ab.divide(Decimal(2), p + 10);
    for (int k = 0; k < 8 && !r.isZero(); ++k) {
        if (r.abs() <= half) break;
        r = r > Decimal(0) ? r - ab : r + ab;
    }
    return r;
}

// ---- 其他 ----
Decimal hypot(const Decimal& a, const Decimal& b) {
    if (a.isNaN() || b.isNaN()) return Decimal::nan();
    if (a.isInfinite() || b.isInfinite()) return Decimal::positiveInfinity();
    if (a.isZero()) return b.abs();
    if (b.isZero()) return a.abs();
    const long long p = dmath::workPrecision();
    return dmath::roundTo(dmath::sqrtNewton(a * a + b * b, p),
                          Decimal::config().divPrecision);
}

// std:: 限定调用的转发重载定义
namespace std {
    Decimal pow(const Decimal& base, const Decimal& exp) { return ::pow(base, exp); }
    Decimal sqrt(const Decimal& x) { return ::sqrt(x); }
    Decimal cbrt(const Decimal& x) { return ::cbrt(x); }
    Decimal exp(const Decimal& x) { return ::exp(x); }
    Decimal log(const Decimal& x) { return ::log(x); }
    Decimal log2(const Decimal& x) { return ::log2(x); }
    Decimal log10(const Decimal& x) { return ::log10(x); }
    Decimal log1p(const Decimal& x) { return ::log1p(x); }
    Decimal abs(const Decimal& v) { return ::abs(v); }
    Decimal fabs(const Decimal& v) { return ::fabs(v); }
    Decimal floor(const Decimal& x) { return ::floor(x); }
    Decimal ceil(const Decimal& x) { return ::ceil(x); }
    Decimal trunc(const Decimal& x) { return ::trunc(x); }
    Decimal round(const Decimal& x) { return ::round(x); }
    Decimal fmod(const Decimal& a, const Decimal& b) { return ::fmod(a, b); }
    Decimal remainder(const Decimal& a, const Decimal& b) { return ::remainder(a, b); }
    Decimal hypot(const Decimal& a, const Decimal& b) { return ::hypot(a, b); }
    Decimal sin(const Decimal& x) { return ::sin(x); }
    Decimal cos(const Decimal& x) { return ::cos(x); }
    Decimal tan(const Decimal& x) { return ::tan(x); }
    Decimal asin(const Decimal& x) { return ::asin(x); }
    Decimal acos(const Decimal& x) { return ::acos(x); }
    Decimal atan(const Decimal& x) { return ::atan(x); }
    Decimal atan2(const Decimal& y, const Decimal& x) { return ::atan2(y, x); }
    Decimal sinh(const Decimal& x) { return ::sinh(x); }
    Decimal cosh(const Decimal& x) { return ::cosh(x); }
    Decimal tanh(const Decimal& x) { return ::tanh(x); }
    Decimal asinh(const Decimal& x) { return ::asinh(x); }
    Decimal acosh(const Decimal& x) { return ::acosh(x); }
    Decimal atanh(const Decimal& x) { return ::atanh(x); }
}
