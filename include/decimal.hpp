#pragma once

// ============================================================
// decimal.hpp —— C++20 任意精度十进制浮点数
// 值 = (-1)^neg * mag * 10^exp ，mag 是无符号大整数（limb 小端）
// 声明 / 定义分离：本头文件统一声明（含必须驻留头文件的模板定义），
// 非模板定义统一见 decimal.cpp。
// ============================================================
#include <algorithm>
#include <charconv>
#include <cmath>
#include <compare>          // partial_ordering
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>       // std::hash
#include <future>           // std::async / std::future（多线程乘法）
#include <iostream>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>           // std::thread::hardware_concurrency
#include <type_traits>
#include <utility>          // std::move
#include <vector>

#include "integer.hpp"   // Integer：混合比较/算术与互转需要（decimal 依赖 integer，反向不行）

#ifdef __clang__
// clang（libc++）的浮点 from_chars 只有 float/double 重载，long double 缺失；
// toFloating 对 long double 改走 strtold 路线（见类内模板定义）。
#include <cerrno>           // errno / ERANGE（strtold 路线）
#include <cstdlib>          // std::strtold
#endif

class Decimal {
public:
    // 值的类别：有限值、三种无穷（正/负/无符号）与 NaN。
    enum class Kind : std::uint8_t {
        Finite,
        PositiveInfinity,
        NegativeInfinity,
        Infinity,   // 无符号无穷：「除以零」的结果，不参与符号运算
        NaN
    };

    enum class RoundingMode {
        Truncate,
        HalfUp,
        HalfEven
    };

private:
    using u32 = std::uint32_t;
    using u64 = unsigned long long;
    using i64 = long long;
    using LimbVec = std::vector<u32>;

public:
    struct Config {
        // 对齐展开允许的最大十进制位数（默认 100000）：加法（operator+）与
        // 比较（cmpAbs）在把两数对齐到较小指数（mulPow10 补 10 的幂）之前，
        // 先估算展开后的十进制位数，超过 alignLimit 即抛 std::length_error。
        // 行为变化：以前上限与 maxOutputChars 同为 1 亿位，故 1e200000 + 1
        // 能算；现在超过 10 万位对齐展开就会抛 std::length_error（语义已确认）。
        i64 alignLimit = 100'000;
        i64 maxOutputChars = 100'000'000;
        i64 divPrecision = 50;
        RoundingMode rounding = RoundingMode::HalfUp;
        // min(a,b) 的 limb 数低于等于该阈值时不启用多线程乘法
        i64 mulThreadThreshold = 4096;
        // 多线程乘法最多使用的线程数；hardware_concurrency 返回 0 时回退 4
        unsigned maxThreads = [] {
            const unsigned h = std::thread::hardware_concurrency();
            return h == 0 ? 4u : h;
        }();
    };

    static Config& config() noexcept {
        static Config c;
        return c;
    }

    // ---------------- 构造 ----------------
    Decimal() = default;

    // 拷贝/移动成员：四个成员均为值类型（vector/bool/枚举/整数），
    // 默认实现即安全高效，无需自定义。
    Decimal(const Decimal&) = default;
    Decimal& operator=(const Decimal&) = default;
    Decimal(Decimal&&) noexcept = default;
    Decimal& operator=(Decimal&&) noexcept = default;

    // 与另一个 Decimal 交换四个成员（含指数 exp_），标准 swap 惯用法。
    void swap(Decimal& other) noexcept;

    // 从有符号整数构造，负值取其绝对值表示并置符号位。
    Decimal(long long v);
    Decimal(unsigned long long v);

    template <std::integral T>
        requires (!std::same_as<std::remove_cvref_t<T>, long long> &&
    !std::same_as<std::remove_cvref_t<T>, unsigned long long>)
        Decimal(T v) {
        if constexpr (std::is_signed_v<T>)
            *this = Decimal(static_cast<long long>(v));
        else
            *this = Decimal(static_cast<unsigned long long>(v));
    }

    explicit Decimal(const std::string& s);
    explicit Decimal(const char* s);

    Decimal(float v);
    Decimal(double v);
    Decimal(long double v);

    template <std::floating_point T>
        requires (!std::same_as<std::remove_cvref_t<T>, float> &&
    !std::same_as<std::remove_cvref_t<T>, double> &&
        !std::same_as<std::remove_cvref_t<T>, long double>)
        Decimal(T v) : Decimal(static_cast<long double>(v)) {}

    // 从 Integer 精确构造：有限值经十进制字符串中转（Integer::toString 输出完整
    // 数字，fromDigits 精确回收），负号与三种无穷 / NaN 按 kind 一一映射。
    // non-explicit：支持 Integer 与 Decimal 的混合运算与比较。
    Decimal(const Integer& v);

    // ---------------- 特殊值工厂 ----------------
    [[nodiscard]] static Decimal infinity(int sign = 1) noexcept;
    [[nodiscard]] static Decimal positiveInfinity() noexcept;
    [[nodiscard]] static Decimal negativeInfinity() noexcept;
    // 无符号无穷：有限非零值除以零的结果。
    [[nodiscard]] static Decimal unsignedInfinity() noexcept;
    [[nodiscard]] static Decimal nan() noexcept;

    // ---------------- 观察 ----------------
    [[nodiscard]] bool isFinite()           const noexcept;
    // 三种无穷（正、负、无符号）都算无穷。
    [[nodiscard]] bool isInfinite()         const noexcept;
    [[nodiscard]] bool isNaN()              const noexcept;
    [[nodiscard]] bool isPositiveInfinity() const noexcept;
    [[nodiscard]] bool isNegativeInfinity() const noexcept;
    [[nodiscard]] bool isUnsignedInfinity() const noexcept;

    [[nodiscard]] std::size_t hash() const noexcept;

    // ---------------- 复合赋值 ----------------
    Decimal& operator+=(const Decimal& o);
    Decimal& operator-=(const Decimal& o);
    Decimal& operator*=(const Decimal& o);
    Decimal& operator/=(const Decimal& o);

    // ---------------- 运算 ----------------
    // 加法：把两数对齐到较小指数后做 limb 加减；无穷按「同类保留、异类 NaN」处理。
    Decimal operator+(const Decimal& o) const;

    // ---------------- 一元运算 ----------------
    // 一元正号：原样返回（与 Integer 一致）。
    [[nodiscard]] Decimal operator+() const;

    // 一元负号：正/负无穷互换；无符号无穷取负后仍是无符号无穷（符号丢失）。
    Decimal operator-() const;

    // 二元减法：无穷结果一律保留符号——同类无穷相减 → NaN（+∞ - (+∞)）；
    // 无符号无穷与 ±∞ 是异类 → NaN；异号的有符号无穷相减 = 被减数本身
    //（+∞ - (-∞) = +∞，-∞ - (+∞) = -∞）；有限值 - 有符号无穷 = 反号的无穷
    //（3 - (+∞) = -∞，3 - (-∞) = +∞）；有限值 - 无符号无穷 = 无符号无穷
    //（无符号无穷没有符号可保留）；其余委托给加法和一元负号。
    Decimal operator-(const Decimal& o) const;

    Decimal operator*(const Decimal& o) const;

    Decimal operator/(const Decimal& o) const;

    Decimal divide(const Decimal& o, i64 precision,
                   RoundingMode mode = RoundingMode::HalfUp) const;

    // ---------------- 比较 ----------------
    friend bool
        operator==(const Decimal& a, const Decimal& b);
    friend std::partial_ordering
        operator<=>(const Decimal& a, const Decimal& b);

    // ---------------- 查询 ----------------
    [[nodiscard]] bool isZero() const noexcept;
    [[nodiscard]] bool isNegative() const noexcept;
    // 奇偶性：仅对整数值（exp_ >= 0，normalize 保证 exp_ < 0 时小数部分非 0）
    // 有定义。非有限值抛 std::domain_error；小数部分非 0 抛 std::domain_error。
    // 值为 mag × 10^exp：exp_ > 0 且 mag 非 0 时个位必为 0（偶）；exp_ == 0 时
    // 基 1e9 limb 小端表示下 mag_[0] 的十进制个位即整个值的个位。
    [[nodiscard]] bool isEven() const;
    [[nodiscard]] bool isOdd() const;
    // 显式转 bool：非零即真（与 Integer 一致）。
    [[nodiscard]] explicit operator bool() const noexcept;
    [[nodiscard]] i64 precision() const noexcept;
    [[nodiscard]] i64 exponent() const noexcept;

    // 十进制字符串输出；输出长度受 config().maxOutputChars 限制。
    [[nodiscard]] std::string toString() const;

    // 科学计数法输出：[-]d[.dddd]E+/-XX——一位整数位，小数点后是其余全部
    // 有效数字（任意精度，不截断），指数带显式符号。例：0.0012 → "1.2E-3"，
    // 0 → "0E+0"；特殊值与 toString() 相同（"+Infinity"/"-Infinity"/"Infinity"/"NaN"）。
    // 指数 = exp_ + decDigits(mag_) - 1，直接由 (mag_, exp_) 计算，不构造大十进制串。
    // 输出可被本类 fromString 读回且值相等（往返自洽）。
    [[nodiscard]] std::string toScientificString() const;

    // ---------------- 类型转换 ----------------
    // 与 Integer 保持完全一致的函数名、签名与异常行为：
    // 非有限值抛 std::overflow_error；exp_ < 0（带小数部分）抛 std::domain_error；
    // 超出目标类型范围（含负数转无符号）抛 std::overflow_error。
    // 统一走私有模板 toInteger<T>；浮点转换经 toScientificString() +
    // std::from_chars（chars_format::scientific），大数可能舍入。
    [[nodiscard]] int toInt() const;
    [[nodiscard]] unsigned int toUInt() const;
    [[nodiscard]] long toLong() const;
    [[nodiscard]] unsigned long toULong() const;
    [[nodiscard]] long long toLongLong() const;
    [[nodiscard]] long long toInt64() const;
    [[nodiscard]] double toDouble() const;
    [[nodiscard]] long double toLongDouble() const;

    // 转 Integer（精确，不受 int64 范围限制）：非有限值抛 std::overflow_error；
    // 带小数部分（exp_ < 0）抛 std::domain_error；展开 mag × 10^exp 的十进制位数
    // 超过 maxOutputChars 抛 std::length_error（防内存爆炸）。
    [[nodiscard]] Integer toInteger() const;

    // ---------------- 附加功能 ----------------
    // 绝对值：NaN 原样返回；无符号无穷仍为无符号无穷；±无穷返回正无穷
    //（与 Integer::abs 语义一致，即「去掉符号」）；有限值清 neg_。
    [[nodiscard]] Decimal abs() const;

    // 整数次幂：e == 0 恒为 1（含 NaN / 无穷的 0 次方）；NaN 的任何非零次幂
    // 为 NaN；e < 0 按 1 / pow(-e) 计算（Decimal 可表示分数，精度与舍入走
    // config().divPrecision 与 config().rounding），无穷的负指数为 0；
    // e > 0 用快速幂（平方-乘），无穷结果的符号规则与乘法一致
    //（无符号无穷参与则结果无符号）。0 的负指数抛 std::invalid_argument。
    [[nodiscard]] Decimal pow(std::int64_t e) const;

    // 最大公约数，仅对整数值（exp_ >= 0）定义：非整数输入抛 std::domain_error；
    // NaN 参与为 NaN；任一输入为无穷则返回正无穷（与 Integer 一致）。
    // 欧几里得辗转相除，直接在基 1e9 limb 数组上取模，结果非负。
    // 指数差过大的操作数会抛 std::length_error（受 alignLimit 限制）：
    // 展开前估算 decDigits(mag) + exp（对齐目标指数为 0），超限时拒绝分配。
    [[nodiscard]] Decimal gcd(const Decimal& other) const;

    // 最小公倍数，仅对整数值定义（同 gcd 的整数性与异常约定）；
    // 任一输入为 0 时结果为 0（与 Integer 一致）。lcm = |a| / gcd × |b|。
    // 指数差过大的操作数会抛 std::length_error（受 alignLimit 限制）：
    // 展开前估算 decDigits(mag) + exp（对齐目标指数为 0），超限时拒绝分配。
    [[nodiscard]] Decimal lcm(const Decimal& other) const;

    // ---------------- 流 ----------------
    friend std::ostream& operator<<(std::ostream& os, const Decimal& v);
    // std::cin >> Decimal 支持：按 token 读取后交给 fromString 解析；
    // 解析失败或指数溢出时置 failbit，且不修改 v。
    friend std::istream& operator>>(std::istream& is, Decimal& v);

private:
    static constexpr u32 kBase = 1'000'000'000;

    Kind     kind_ = Kind::Finite;
    bool     neg_ = false;
    LimbVec  mag_;
    i64      exp_ = 0;

    void assignUnsigned(unsigned long long u);

    // normalize 除了去掉整 limb 的 0，还去掉最低 limb 的十进制尾随 0，
    // 从而保证 (mag_, exp_) 表示唯一 —— 这是 hash() 与 operator== 一致性的前提。
    void normalize();

    // ---- 整数类型转换公共内核 ----
    // 值 = mag × 10^exp（exp_ ≥ 0 已保证）。normalize 保证 mag 无前导 0、无十进制
    // 尾随 0，故「decDigits(mag) + exp」即十进制总位数，超过目标类型最大值的位数
    // 时必然溢出；位数够小再展开成短串用 from_chars 累加并做上下界检查。
    // fn 为函数名、tn 为目标类型名，仅用于错误消息。
    template <typename T>
    [[nodiscard]] T toInteger(const char* fn, const char* tn) const {
        if (!isFinite())
            throw std::overflow_error(std::string("Decimal::") + fn + ": 非有限值");
        if (exp_ < 0)
            throw std::domain_error(std::string("Decimal::") + fn + ": 不是整数");
        // using U = std::make_unsigned_t<T>; // 多余
        constexpr unsigned long long umax =
            static_cast<unsigned long long>(std::numeric_limits<T>::max());
        if (mag_.empty()) return T{ 0 };
        // 位数上界快速排查（有符号类型的最小值与最大值位数相同，故用 max 即可）
        const i64 total = satAdd(decDigits(mag_), exp_);
        if (total > static_cast<i64>(std::to_string(umax).size()))
            throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
        std::string digits = toDigits(mag_);
        digits.append(static_cast<std::size_t>(exp_), '0');   // total ≤ 20 余，量极小
        unsigned long long u = 0;
        const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), u);
        if (r.ec == std::errc::result_out_of_range)
            throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
        if constexpr (!std::is_signed_v<T>) {
            // 负数转无符号类型一律溢出
            if (neg_)
                throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
            if (u > umax)
                throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
            return static_cast<T>(u);
        } else {
            if (!neg_) {
                if (u > umax)
                    throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
                return static_cast<T>(u);
            }
            // 有符号负数允许到达 umax + 1（补码最小值的最小模）
            if (u > umax + 1)
                throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
            if (u == umax + 1) return std::numeric_limits<T>::min();
            return static_cast<T>(-static_cast<long long>(u));
        }
    }

    // ---- 浮点类型转换公共内核 ----
    // 科学计数字符串 + std::from_chars 路线；range error 视为溢出。
    // 大数按浮点舍入（可能舍入，精度有损失）。
    // clang（libc++）下 from_chars 无 long double 重载，改走 strtold 路线。
    template <typename T>
    [[nodiscard]] T toFloating(const char* fn, const char* tn) const {
        if (!isFinite())
            throw std::overflow_error(std::string("Decimal::") + fn + ": 非有限值");
        const std::string s = toScientificString();
        T v{};
#ifdef __clang__
        if constexpr (std::is_same_v<T, long double>) {
            // libc++ 的浮点 from_chars 只有 float/double 重载，long double 走 strtold
            errno = 0;
            char* end = nullptr;
            v = std::strtold(s.c_str(), &end);
            if (end != s.c_str() + s.size())
                throw std::runtime_error(std::string("Decimal::") + fn + ": 科学计数字符串解析失败");
            if (errno == ERANGE && (v == HUGE_VALL || v == -HUGE_VALL))
                throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
        } else {
            const auto r = std::from_chars(s.data(), s.data() + s.size(), v,
                                           std::chars_format::scientific);
            if (r.ec == std::errc::result_out_of_range)
                throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
            if (r.ec != std::errc())
                throw std::runtime_error(std::string("Decimal::") + fn + ": 科学计数字符串解析失败");
        }
#else
        const auto r = std::from_chars(s.data(), s.data() + s.size(), v,
                                       std::chars_format::scientific);
        if (r.ec == std::errc::result_out_of_range)
            throw std::overflow_error(std::string("Decimal::") + fn + ": 超出 " + tn + " 范围");
        if (r.ec != std::errc())
            throw std::runtime_error(std::string("Decimal::") + fn + ": 科学计数字符串解析失败");
#endif
        return v;
    }

    static i64 satAdd(i64 a, i64 b) noexcept;
    static i64 satSub(i64 a, i64 b) noexcept;
    static i64 satMul(i64 a, i64 b) noexcept;

    int cmpAbs(const Decimal& o) const;

    static i64 checkedAdd(i64 a, i64 b);
    static i64 checkedSub(i64 a, i64 b);

    // ================= 大整数底层 =================
    static void trim(LimbVec& v);

    static int cmpMag(const LimbVec& a, const LimbVec& b);

    static LimbVec addMag(const LimbVec& a, const LimbVec& b);

    static LimbVec subMag(const LimbVec& a, const LimbVec& b);

    // 原 O(n*m) 竖式乘法内核：小规模与基准路径，保持原有写法不变。
    static LimbVec mulMagSchoolbook(const LimbVec& a, const LimbVec& b);

    // 把 limb 数组 p（基 1e9）按 off 个 limb 的位移累加进 r，进位沿 r 传播。
    // 调用方保证 r 足够长（乘积 < kBase^(na+nb)，进位必在 r.size() 内耗尽）。
    static void addShifted(LimbVec& r, const LimbVec& p, size_t off);

    // Karatsuba 分治阈值（limb 数，基 1e9），超过后收益递减而分配开销上升。
    static constexpr size_t kKaratsubaThreshold = 32;

    // Karatsuba：取较长操作数的一半位置 k 作为两个操作数的共同切分点
    //（a = a1·B^k + a0，b = b1·B^k + b0），r = z0 + (z1 - z0 - z2)·B^k + z2·B^(2k)；
    // z1 = (a0+a1)(b0+b1) ≥ z0 + z2，两次 subMag 中间结果非负。
    // 注意：两操作数必须按同一 k 切分，分别按各自一半切会让交叉项位移不一致而算错。
    // 纯单线程实现：多线程 worker 直接调用它，避免套娃开线程。
    static LimbVec mulMagKaratsuba(const LimbVec& a, const LimbVec& b);

    // 多线程乘法：把 limb 较多的操作数切成 T 个连续块，
    // 每线程算「块 × 另一个完整操作数」的部分积，按位移累加进结果。
    // 启动前对配置做防御性 clamp；future.get() 重新抛出 worker 内的异常。
    static LimbVec mulMagParallel(const LimbVec& a, const LimbVec& b);

    // 乘法分发器：超过阈值走多线程，否则走单线程 Karatsuba（内部再按阈值退回竖式）。
    static LimbVec mulMag(const LimbVec& a, const LimbVec& b);

    static LimbVec mulSmall(const LimbVec& a, u32 m);

    static LimbVec mulPow10(const LimbVec& a, i64 n);

    static u32 divSmall(const LimbVec& a, u32 d, LimbVec& q);

    // 允许 uu 与 rr 别名（rr 在 uu 读取完毕后才会被写入）。
    static void divmodMag(const LimbVec& uu, const LimbVec& vv,
                          LimbVec& qq, LimbVec& rr);

    // ---------- 十进制字符串 <-> limb 数组 ----------
    static LimbVec fromDigits(const std::string& s);

    static std::string toDigits(const LimbVec& a);

    static i64 decDigits(const LimbVec& a) noexcept;

    static bool iequals(std::string_view a, std::string_view b) noexcept;

    static Decimal fromString(std::string s);
};

// 保持 `RoundingMode::HalfUp` 旧写法可用。
using RoundingMode = Decimal::RoundingMode;

// ================= 混合比较与混合四则 =================
// Integer ↔ Decimal：Integer 一侧经隐式构造（Decimal(const Integer&) 精确转换）
// 转 Decimal 后比较 / 运算。只写 == 与 <=>（重写候选生成其余 4 个），混合四则
// 共 8 个自由函数，结果恒为 Decimal。ADL 对 Integer（全局）与 Decimal（全局）
// 两个命名空间都生效。（非模板，定义见 decimal.cpp）
[[nodiscard]] bool operator==(const Integer& a, const Decimal& b);
[[nodiscard]] bool operator==(const Decimal& a, const Integer& b);
[[nodiscard]] std::partial_ordering
operator<=>(const Integer& a, const Decimal& b);
[[nodiscard]] std::partial_ordering
operator<=>(const Decimal& a, const Integer& b);

[[nodiscard]] Decimal operator+(const Integer& a, const Decimal& b);
[[nodiscard]] Decimal operator+(const Decimal& a, const Integer& b);
[[nodiscard]] Decimal operator-(const Integer& a, const Decimal& b);
[[nodiscard]] Decimal operator-(const Decimal& a, const Integer& b);
[[nodiscard]] Decimal operator*(const Integer& a, const Decimal& b);
[[nodiscard]] Decimal operator*(const Decimal& a, const Integer& b);
[[nodiscard]] Decimal operator/(const Integer& a, const Decimal& b);
[[nodiscard]] Decimal operator/(const Decimal& a, const Integer& b);

// Decimal 与内建算术类型的混合比较：整型 / 浮点都精确转 Decimal 后比较
// （浮点经 to_chars max_digits10 构造，精确表示其值）。模板对 T 精确匹配，
// 优先级高于需要用户转换的 (Decimal, Decimal) 重载；Decimal 自身不是算术
// 类型，不会劫持同类比较。
// （MSVC 该版本 <concepts> 无 std::arithmetic 概念，用 integral || floating_point 等价约束）
// （模板必须驻留头文件。）
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] inline bool operator==(const Decimal& a, T b) { return a == Decimal(b); }
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] inline bool operator==(T a, const Decimal& b) { return Decimal(a) == b; }
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] inline std::partial_ordering operator<=>(const Decimal& a, T b) { return a <=> Decimal(b); }
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] inline std::partial_ordering operator<=>(T a, const Decimal& b) { return Decimal(a) <=> b; }

// Integer 与内建浮点的混合比较（在 decimal.hpp 声明：integer.hpp 不能包含
// decimal；Integer 精确转 Decimal、浮点按 max_digits10 精确转 Decimal 后比较）。
// 与整型的混合比较在 integer.hpp（integral 模板），两边约束互斥，不会二义。
template <std::floating_point T>
[[nodiscard]] inline bool operator==(const Integer& a, T b) { return Decimal(a) == Decimal(b); }
template <std::floating_point T>
[[nodiscard]] inline bool operator==(T a, const Integer& b) { return Decimal(a) == Decimal(b); }
template <std::floating_point T>
[[nodiscard]] inline std::partial_ordering operator<=>(const Integer& a, T b) { return Decimal(a) <=> Decimal(b); }
template <std::floating_point T>
[[nodiscard]] inline std::partial_ordering operator<=>(T a, const Integer& b) { return Decimal(a) <=> Decimal(b); }

// ================= 数学函数 =================
// 全部为全局命名空间的自由函数：std::sqrt(x) / std::pow(x, y) 等调用
// 经由 ADL 命中这里的重载。目标有效数字 = config().divPrecision + 10 位保护
// 数字内部计算，最终结果按 divPrecision 位有效数字 HalfUp 舍入返回。
// 除法精度逐次调用 divide(o, precision) 显式控制，不修改全局 config()，
// 无 RAII 恢复的负担；所有级数 / 迭代都有终止条件与最大迭代次数保护。
// （内部辅助命名空间 dmath 仅在 decimal.cpp 内实现，不对外暴露。）

// ---- 取整 ----
// floor/ceil/trunc/round 是精确操作（不做有效数字舍入）。exp_ ≥ 0 时已是整数
// 原样返回；exp_ < 0 时经十进制字符串截断/进位。非有限值原样传播：
// NaN → NaN，±∞ → ±∞，无符号无穷 → 无符号无穷。
[[nodiscard]] Decimal floor(const Decimal& x);
[[nodiscard]] Decimal ceil(const Decimal& x);
[[nodiscard]] Decimal trunc(const Decimal& x);
// 四舍五入（HalfUp，恰好 0.5 时远离零）：看被丢弃部分的首位数字
[[nodiscard]] Decimal round(const Decimal& x);

// ---- 绝对值 ----
[[nodiscard]] Decimal abs(const Decimal& v);
[[nodiscard]] Decimal fabs(const Decimal& v);

// ---- 平方根 / 立方根 ----
[[nodiscard]] Decimal sqrt(const Decimal& x);
[[nodiscard]] Decimal cbrt(const Decimal& x);

// ---- exp / log 家族 ----
[[nodiscard]] Decimal exp(const Decimal& x);
[[nodiscard]] Decimal log(const Decimal& x);
[[nodiscard]] Decimal log2(const Decimal& x);
[[nodiscard]] Decimal log10(const Decimal& x);
// log1p(x) = log(1+x)；x = −1 → −∞（log 0），x < −1 抛 domain_error
[[nodiscard]] Decimal log1p(const Decimal& x);

// ---- 幂 ----
// pow(x, y) = exp(y·log(x))，特殊情况按 IEEE 语义：
// y = 0 → 1（含 NaN 底）；NaN 传播；0 的负指数抛 std::invalid_argument
//（与成员 Decimal::pow 一致）；负底数的非整数指数 → NaN；负底数的整数指数
// 按奇偶定号；±∞ 的幂按符号规则；无符号无穷原样传播。
[[nodiscard]] Decimal pow(const Decimal& base, const Decimal& exp);

// ---- 三角函数 ----
// 参数归约：先对 π/2 取模（round 到最近整数倍，r ∈ [−π/4, π/4]），级数求值。
// sin/cos(±∞) = NaN（IEEE，无符号无穷同样 NaN）。
[[nodiscard]] Decimal sin(const Decimal& x);
[[nodiscard]] Decimal cos(const Decimal& x);
[[nodiscard]] Decimal tan(const Decimal& x);
// asin/acos：|x| > 1 抛 std::domain_error；±1 → ±π/2
[[nodiscard]] Decimal asin(const Decimal& x);
[[nodiscard]] Decimal acos(const Decimal& x);
// atan：±∞ → ±π/2（无符号无穷原样传播）
[[nodiscard]] Decimal atan(const Decimal& x);
// atan2(y, x)：按象限处理；两参数均为 0 抛 std::domain_error；NaN 传播；
// y = ±∞ → ±π/2；x = −∞ → ±π（按 y 符号），x = +∞ → ±0。
[[nodiscard]] Decimal atan2(const Decimal& y, const Decimal& x);

// ---- 双曲函数 ----
[[nodiscard]] Decimal sinh(const Decimal& x);
[[nodiscard]] Decimal cosh(const Decimal& x);
[[nodiscard]] Decimal tanh(const Decimal& x);
// asinh(x) = log(x + √(x²+1))
[[nodiscard]] Decimal asinh(const Decimal& x);
// acosh(x) = log(x + √(x²−1))：x < 1（含 −∞ / 无符号无穷）抛 std::domain_error
[[nodiscard]] Decimal acosh(const Decimal& x);
// atanh(x) = ½·log((1+x)/(1−x))：|x| ≥ 1（含无穷）抛 std::domain_error
[[nodiscard]] Decimal atanh(const Decimal& x);

// ---- 余数 ----
// fmod：向零截断的余数，结果符号与被除数 a 一致（或 0）。
// b = 0 或 a = ∞ → NaN（IEEE）；b = ∞ → a。
[[nodiscard]] Decimal fmod(const Decimal& a, const Decimal& b);
// remainder：最近整数商（HalfUp）的余数，结果 ∈ (−|b|/2, |b|/2]。
[[nodiscard]] Decimal remainder(const Decimal& a, const Decimal& b);

// ---- 其他 ----
// hypot(a, b) = √(a²+b²)；任一无穷操作数 → +∞（NaN 优先传播）
[[nodiscard]] Decimal hypot(const Decimal& a, const Decimal& b);

// std:: 限定调用的转发重载声明：MSVC 模块对导入类型不执行全局命名空间的 ADL，
// std::sqrt(x) 等限定名调用找不到上面的全局重载；在 std 内提供同签名转发
// 函数（与下方 std::hash 特化同一手法），使限定名查找直接命中。定义见 decimal.cpp。
namespace std {
    [[nodiscard]] Decimal pow(const Decimal& base, const Decimal& exp);
    [[nodiscard]] Decimal sqrt(const Decimal& x);
    [[nodiscard]] Decimal cbrt(const Decimal& x);
    [[nodiscard]] Decimal exp(const Decimal& x);
    [[nodiscard]] Decimal log(const Decimal& x);
    [[nodiscard]] Decimal log2(const Decimal& x);
    [[nodiscard]] Decimal log10(const Decimal& x);
    [[nodiscard]] Decimal log1p(const Decimal& x);
    [[nodiscard]] Decimal abs(const Decimal& v);
    [[nodiscard]] Decimal fabs(const Decimal& v);
    [[nodiscard]] Decimal floor(const Decimal& x);
    [[nodiscard]] Decimal ceil(const Decimal& x);
    [[nodiscard]] Decimal trunc(const Decimal& x);
    [[nodiscard]] Decimal round(const Decimal& x);
    [[nodiscard]] Decimal fmod(const Decimal& a, const Decimal& b);
    [[nodiscard]] Decimal remainder(const Decimal& a, const Decimal& b);
    [[nodiscard]] Decimal hypot(const Decimal& a, const Decimal& b);
    [[nodiscard]] Decimal sin(const Decimal& x);
    [[nodiscard]] Decimal cos(const Decimal& x);
    [[nodiscard]] Decimal tan(const Decimal& x);
    [[nodiscard]] Decimal asin(const Decimal& x);
    [[nodiscard]] Decimal acos(const Decimal& x);
    [[nodiscard]] Decimal atan(const Decimal& x);
    [[nodiscard]] Decimal atan2(const Decimal& y, const Decimal& x);
    [[nodiscard]] Decimal sinh(const Decimal& x);
    [[nodiscard]] Decimal cosh(const Decimal& x);
    [[nodiscard]] Decimal tanh(const Decimal& x);
    [[nodiscard]] Decimal asinh(const Decimal& x);
    [[nodiscard]] Decimal acosh(const Decimal& x);
    [[nodiscard]] Decimal atanh(const Decimal& x);
}

// std::hash 特化，方便直接放入无序容器。
namespace std {
    template <>
    struct hash<Decimal> {
        std::size_t operator()(const Decimal& d) const noexcept {
            return d.hash();
        }
    };
}
