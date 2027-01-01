#pragma once

// ============================================================
// decimal.hpp —— C++23 任意精度十进制浮点数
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
#include <limits>
#include <locale>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>           // std::thread::hardware_concurrency
#include <type_traits>
#include <vector>

#include "integer.hpp"   // integer：混合比较/算术与互转需要（decimal 依赖 integer，反向不行）

#ifdef __clang__
// clang（libc++）的浮点 from_chars 只有 float/double 重载，long double 缺失；
// to_floating 对 long double 改走 strtold 路线（见类内模板定义）。
#include <cerrno>           // errno / ERANGE（strtold 路线）
#include <cstdlib>          // std::strtold
#endif

class decimal {
public:
    // 值的类别：有限值、三种无穷（正/负/无符号）与 NaN。
    enum class kind : std::uint8_t {
        finite,
        positive_infinity,
        negative_infinity,
        infinity,   // 无符号无穷：「除以零」的结果，不参与符号运算
        nan
    };

    enum class rounding_mode {
        truncate,
        half_up,
        half_even
    };

private:
    using u32 = std::uint32_t;
    using u64 = unsigned long long;
    using i64 = long long;
    using limb_vec = std::vector<u32>;

public:
    struct config {
        // 对齐展开允许的最大十进制位数（默认 100000）：加法（operator+）与
        // 比较（cmp_abs）在把两数对齐到较小指数（mul_pow10 补 10 的幂）之前，
        // 先估算展开后的十进制位数，超过 align_limit 即抛 std::length_error。
        // 行为变化：以前上限与 max_output_chars 同为 1 亿位，故 1e200000 + 1
        // 能算；现在超过 10 万位对齐展开就会抛 std::length_error（语义已确认）。
        i64 align_limit = 100'000;
        i64 max_output_chars = 100'000'000;
        i64 div_precision = 50;
        rounding_mode rounding = rounding_mode::half_up;
        // min(a,b) 的 limb 数低于等于该阈值时不启用多线程乘法
        i64 mul_thread_threshold = 4096;
        // 多线程乘法最多使用的线程数；hardware_concurrency 返回 0 时回退 4
        unsigned max_threads = [] {
            const unsigned h = std::thread::hardware_concurrency();
            return h == 0 ? 4u : h;
        }();
    };

    static config& get_config() noexcept {
        static config c;
        return c;
    }

    // ---------------- 构造 ----------------
    decimal() = default;

    // 拷贝/移动成员：四个成员均为值类型（vector/bool/枚举/整数），
    // 默认实现即安全高效，无需自定义。
    decimal(const decimal&) = default;
    decimal& operator=(const decimal&) = default;
    decimal(decimal&&) noexcept = default;
    decimal& operator=(decimal&&) noexcept = default;

    // 与另一个 decimal 交换四个成员（含指数 exp_），标准 swap 惯用法。
    void swap(decimal& other) noexcept;

    // 从有符号整数构造，负值取其绝对值表示并置符号位。
    explicit decimal(long long v);

    explicit decimal(unsigned long long v);

    template <std::integral T>
        requires (!std::same_as<std::remove_cvref_t<T>, long long> &&
    !std::same_as<std::remove_cvref_t<T>, unsigned long long>)
    explicit decimal(T v) {
        if constexpr (std::is_signed_v<T>)
            *this = decimal(static_cast<long long>(v));
        else
            *this = decimal(static_cast<unsigned long long>(v));
    }

    explicit decimal(const std::string& s);
    explicit decimal(const char* s);

    explicit decimal(float v);

    explicit decimal(double v);

    explicit decimal(long double v);

    template <std::floating_point T>
        requires (!std::same_as<std::remove_cvref_t<T>, float> &&
    !std::same_as<std::remove_cvref_t<T>, double> &&
        !std::same_as<std::remove_cvref_t<T>, long double>)
    explicit decimal(T v) : decimal(static_cast<long double>(v)) {}

    // 从 integer 精确构造：有限值经十进制字符串中转（integer::to_string 输出完整
    // 数字，from_digits 精确回收），负号与三种无穷 / NaN 按 kind 一一映射。
    // 该构造是显式的；integer 与 decimal 的混合运算/比较由专用自由函数支持，
    // 不依赖隐式转换。
    explicit decimal(const integer& v);

    // ---------------- 特殊值工厂 ----------------
    [[nodiscard]] static decimal infinity(int sign = 1) noexcept;
    [[nodiscard]] static decimal positive_infinity() noexcept;
    [[nodiscard]] static decimal negative_infinity() noexcept;
    // 无符号无穷：有限非零值除以零的结果。
    [[nodiscard]] static decimal unsigned_infinity() noexcept;
    [[nodiscard]] static decimal nan() noexcept;

    // ---------------- 观察 ----------------
    [[nodiscard]] bool is_finite()           const noexcept;
    // 三种无穷（正、负、无符号）都算无穷。
    [[nodiscard]] bool is_infinite()         const noexcept;
    [[nodiscard]] bool is_nan()              const noexcept;
    [[nodiscard]] bool is_positive_infinity() const noexcept;
    [[nodiscard]] bool is_negative_infinity() const noexcept;
    [[nodiscard]] bool is_unsigned_infinity() const noexcept;

    [[nodiscard]] std::size_t hash() const noexcept;

    // ---------------- 复合赋值 ----------------
    decimal& operator+=(const decimal& o);
    decimal& operator-=(const decimal& o);
    decimal& operator*=(const decimal& o);
    decimal& operator/=(const decimal& o);

    // ---------------- 运算 ----------------
    // 加法：把两数对齐到较小指数后做 limb 加减；无穷按「同类保留、异类 NaN」处理。
    decimal operator+(const decimal& o) const;

    // ---------------- 一元运算 ----------------
    // 一元正号：原样返回（与 integer 一致）。
    [[nodiscard]] decimal operator+() const;

    // 一元负号：正/负无穷互换；无符号无穷取负后仍是无符号无穷（符号丢失）。
    decimal operator-() const;

    // 二元减法：无穷结果一律保留符号——同类无穷相减 → NaN（+∞ - (+∞)）；
    // 无符号无穷与 ±∞ 是异类 → NaN；异号的有符号无穷相减 = 被减数本身
    //（+∞ - (-∞) = +∞，-∞ - (+∞) = -∞）；有限值 - 有符号无穷 = 反号的无穷
    //（3 - (+∞) = -∞，3 - (-∞) = +∞）；有限值 - 无符号无穷 = 无符号无穷
    //（无符号无穷没有符号可保留）；其余委托给加法和一元负号。
    decimal operator-(const decimal& o) const;

    decimal operator*(const decimal& o) const;

    decimal operator/(const decimal& o) const;

    [[nodiscard]] decimal divide(const decimal& o, i64 precision,
                   rounding_mode mode = rounding_mode::half_up) const;

    // ---------------- 比较 ----------------
    friend bool
        operator==(const decimal& a, const decimal& b);
    friend std::partial_ordering
        operator<=>(const decimal& a, const decimal& b);

    // ---------------- 查询 ----------------
    [[nodiscard]] bool is_zero() const noexcept;
    [[nodiscard]] bool is_negative() const noexcept;
    // 奇偶性：仅对整数值（exp_ >= 0，normalize 保证 exp_ < 0 时小数部分非 0）
    // 有定义。非有限值抛 std::domain_error；小数部分非 0 抛 std::domain_error。
    // 值为 mag × 10^exp：exp_ > 0 且 mag 非 0 时个位必为 0（偶）；exp_ == 0 时
    // 基 1e9 limb 小端表示下 mag_[0] 的十进制个位即整个值的个位。
    [[nodiscard]] bool is_even() const;
    [[nodiscard]] bool is_odd() const;
    // 显式转 bool：非零即真（与 integer 一致）。
    [[nodiscard]] explicit operator bool() const noexcept;
    // 有限值返回规范化后的有效数字位数；零值至少返回 1；非有限值返回 0。
    [[nodiscard]] i64 precision() const noexcept;
    [[nodiscard]] i64 exponent() const noexcept;

    // 十进制字符串输出；输出长度受 get_config().max_output_chars 限制。
    [[nodiscard]] std::string to_string() const;

    // 科学计数法输出：[-]d[.dddd]E+/-XX——一位整数位，小数点后是其余全部
    // 有效数字（任意精度，不截断），指数带显式符号。例：0.0012 → "1.2E-3"，
    // 0 → "0E+0"；特殊值与 to_string() 相同（"+Infinity"/"-Infinity"/"Infinity"/"NaN"）。
    // 指数 = exp_ + dec_digits(mag_) - 1，直接由 (mag_, exp_) 计算，不构造大十进制串。
    // 输出可被本类 from_string 读回且值相等（往返自洽）。
    [[nodiscard]] std::string to_scientific_string() const;

    // ---------------- 类型转换 ----------------
    // 与 integer 保持完全一致的函数名、签名与异常行为：
    // 非有限值抛 std::overflow_error；exp_ < 0（带小数部分）抛 std::domain_error；
    // 超出目标类型范围（含负数转无符号）抛 std::overflow_error。
    // 统一走私有模板 to_integer<T>；浮点转换经 to_scientific_string() +
    // std::from_chars（chars_format::scientific），大数可能舍入。
    [[nodiscard]] int to_int() const;
    [[nodiscard]] unsigned int to_uint() const;
    [[nodiscard]] long to_long() const;
    [[nodiscard]] unsigned long to_ulong() const;
    [[nodiscard]] long long to_long_long() const;
    [[nodiscard]] long long to_int64() const;
    [[nodiscard]] double to_double() const;
    [[nodiscard]] long double to_long_double() const;

    // 转 integer（精确，不受 int64 范围限制）：非有限值抛 std::overflow_error；
    // 带小数部分（exp_ < 0）抛 std::domain_error；展开 mag × 10^exp 的十进制位数
    // 超过 max_output_chars 抛 std::length_error（防内存爆炸）。
    [[nodiscard]] integer to_integer() const;

    // ---------------- 附加功能 ----------------
    // 绝对值：NaN 原样返回；无符号无穷仍为无符号无穷；±无穷返回正无穷
    //（与 integer::abs 语义一致，即「去掉符号」）；有限值清 neg_。
    [[nodiscard]] decimal abs() const;

    // 整数次幂：e == 0 恒为 1（含 NaN / 无穷的 0 次方）；NaN 的任何非零次幂
    // 为 NaN；e < 0 按 1 / pow(-e) 计算（decimal 可表示分数，精度与舍入走
    // get_config().div_precision 与 get_config().rounding），无穷的负指数为 0；
    // e > 0 用快速幂（平方-乘），无穷结果的符号规则与乘法一致
    //（无符号无穷参与则结果无符号）。0 的负指数抛 std::invalid_argument。
    [[nodiscard]] decimal pow(std::int64_t e) const;

    // 最大公约数，仅对整数值（exp_ >= 0）定义：非整数输入抛 std::domain_error；
    // NaN 参与为 NaN；任一输入为无穷则返回正无穷（与 integer 一致）。
    // 欧几里得辗转相除，直接在基 1e9 limb 数组上取模，结果非负。
    // 指数差过大的操作数会抛 std::length_error（受 align_limit 限制）：
    // 展开前估算 dec_digits(mag_) + exp_（对齐目标指数为 0），超限时拒绝分配。
    [[nodiscard]] decimal gcd(const decimal& other) const;

    // 最小公倍数，仅对整数值定义（同 gcd 的整数性与异常约定）；
    // 任一输入为 0 时结果为 0（与 integer 一致）。lcm = |a| / gcd × |b|。
    // 指数差过大的操作数会抛 std::length_error（受 align_limit 限制）：
    // 展开前估算 dec_digits(mag_) + exp_（对齐目标指数为 0），超限时拒绝分配。
    [[nodiscard]] decimal lcm(const decimal& other) const;

    // ---------------- 流 ----------------
    friend std::ostream& operator<<(std::ostream& os, const decimal& v);
    // std::cin >> decimal 支持：按 token 读取后交给 from_string 解析；
    // 解析失败或指数溢出时置 failbit，且不修改 v。
    friend std::istream& operator>>(std::istream& is, decimal& v);

private:
    static constexpr u32 k_base = 1'000'000'000;

    kind     kind_ = kind::finite;
    bool     neg_ = false;
    limb_vec  mag_;
    i64      exp_ = 0;

    void assign_unsigned(unsigned long long u);

    // normalize 除了去掉整 limb 的 0，还去掉最低 limb 的十进制尾随 0，
    // 从而保证 (mag_, exp_) 表示唯一 —— 这是 hash() 与 operator== 一致性的前提。
    void normalize();

    // ---- 整数类型转换公共内核 ----
    // 值 = mag_ × 10^exp_（exp_ ≥ 0 已保证）。normalize 保证 mag_ 无前导 0、无十进制
    // 尾随 0，故「dec_digits(mag_) + exp_」即十进制总位数，超过目标类型最大值的位数
    // 时必然溢出；位数够小再展开成短串用 from_chars 累加并做上下界检查。
    // fn 为函数名、tn 为目标类型名，仅用于错误消息。
    template <typename T>
    [[nodiscard]] T to_integer(const char* fn, const char* tn) const {
        if (!is_finite())
            throw std::overflow_error(std::string("decimal::") + fn + ": 非有限值");
        if (exp_ < 0)
            throw std::domain_error(std::string("decimal::") + fn + ": 不是整数");
        // using U = std::make_unsigned_t<T>; // 多余
        constexpr auto umax =
            static_cast<unsigned long long>(std::numeric_limits<T>::max());
        if (mag_.empty()) return T{ 0 };
        // 位数上界快速排查（有符号类型的最小值与最大值位数相同，故用 max 即可）
        if (const i64 total = sat_add(dec_digits(mag_), exp_); total > static_cast<i64>(std::to_string(umax).size()))
            throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
        std::string digits = to_digits(mag_);
        digits.append(static_cast<std::size_t>(exp_), '0');   // total ≤ 20 余，量极小
        unsigned long long u = 0;
        if (const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), u); ec == std::errc::result_out_of_range)
            throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
        if constexpr (!std::is_signed_v<T>) {
            // 负数转无符号类型一律溢出
            if (neg_)
                throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
            if (u > umax)
                throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
            return static_cast<T>(u);
        } else {
            if (!neg_) {
                if (u > umax)
                    throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
                return static_cast<T>(u);
            }
            // 有符号负数允许到达 umax + 1（补码最小值的最小模）
            if (u > umax + 1)
                throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
            if (u == umax + 1) return std::numeric_limits<T>::min();
            return static_cast<T>(-static_cast<long long>(u));
        }
    }

    // ---- 浮点类型转换公共内核 ----
    // 科学计数字符串 + std::from_chars 路线；range error 视为溢出。
    // 大数按浮点舍入（可能舍入，精度有损失）。
    // clang（libc++）下 from_chars 无 long double 重载，改走 strtold 路线。
    template <typename T>
    [[nodiscard]] T to_floating(const char* fn, const char* tn) const {
        if (!is_finite())
            throw std::overflow_error(std::string("decimal::") + fn + ": 非有限值");
        const std::string s = to_scientific_string();
        T v{};
#ifdef __clang__
        if constexpr (std::is_same_v<T, long double>) {
            // libc++ 的浮点 from_chars 只有 float/double 重载，long double 走 strtold
            errno = 0;
            char* end = nullptr;
            v = std::strtold(s.c_str(), &end);
            if (end != s.c_str() + s.size())
                throw std::runtime_error(std::string("decimal::") + fn + ": 科学计数字符串解析失败");
            if (errno == ERANGE && (v == HUGE_VALL || v == -HUGE_VALL))
                throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
        } else {
            const auto r = std::from_chars(s.data(), s.data() + s.size(), v,
                                           std::chars_format::scientific);
            if (r.ec == std::errc::result_out_of_range)
                throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
            if (r.ec != std::errc())
                throw std::runtime_error(std::string("decimal::") + fn + ": 科学计数字符串解析失败");
        }
#else
        const auto r = std::from_chars(s.data(), s.data() + s.size(), v,
                                       std::chars_format::scientific);
        if (r.ec == std::errc::result_out_of_range)
            throw std::overflow_error(std::string("decimal::") + fn + ": 超出 " + tn + " 范围");
        if (r.ec != std::errc())
            throw std::runtime_error(std::string("decimal::") + fn + ": 科学计数字符串解析失败");
#endif
        return v;
    }

    static i64 sat_add(i64 a, i64 b) noexcept;
    static i64 sat_sub(i64 a, i64 b) noexcept;
    static i64 sat_mul(i64 a, i64 b) noexcept;

    [[nodiscard]] int cmp_abs(const decimal& o) const;

    static i64 checked_add(i64 a, i64 b);
    static i64 checked_sub(i64 a, i64 b);

    // ================= 大整数底层 =================
    static void trim(limb_vec& v);

    static int cmp_mag(const limb_vec& a, const limb_vec& b);

    static limb_vec add_mag(const limb_vec& a, const limb_vec& b);

    static limb_vec sub_mag(const limb_vec& a, const limb_vec& b);

    // 原 O(n*m) 竖式乘法内核：小规模与基准路径，保持原有写法不变。
    static limb_vec mul_mag_schoolbook(const limb_vec& a, const limb_vec& b);

    // 把 limb 数组 p（基 1e9）按 off 个 limb 的位移累加进 r，进位沿 r 传播。
    // 调用方保证 r 足够长（乘积的 limb 数不超过两个操作数 limb 数之和，进位必在 r.size() 内耗尽）。
    static void add_shifted(limb_vec& r, const limb_vec& p, size_t off);

    // Karatsuba 分治阈值（limb 数，基 1e9），超过后收益递减而分配开销上升。
    static constexpr size_t k_karatsuba_threshold = 32;

    // Karatsuba：取较长操作数的一半位置 k 作为两个操作数的共同切分点
    //（a = a1·B^k + a0，b = b1·B^k + b0），r = z0 + (z1 - z0 - z2)·B^k + z2·B^(2k)；
    // z1 = (a0+a1)(b0+b1) ≥ z0 + z2，两次 sub_mag 中间结果非负。
    // 注意：两操作数必须按同一 k 切分，分别按各自一半切会让交叉项位移不一致而算错。
    // 纯单线程实现：多线程 worker 直接调用它，避免套娃开线程。
    static limb_vec mul_mag_karatsuba(const limb_vec& a, const limb_vec& b);

    // 多线程乘法：把 limb 较多的操作数切成 T 个连续块，
    // 每线程算「块 × 另一个完整操作数」的部分积，按位移累加进结果。
    // 启动前对配置做防御性 clamp；future.get() 重新抛出 worker 内的异常。
    static limb_vec mul_mag_parallel(const limb_vec& a, const limb_vec& b);

    // 乘法分发器：超过阈值走多线程，否则走单线程 Karatsuba（内部再按阈值退回竖式）。
    static limb_vec mul_mag(const limb_vec& a, const limb_vec& b);

    static limb_vec mul_small(const limb_vec& a, u32 m);

    static limb_vec mul_pow10(const limb_vec& a, i64 n);

    static u32 div_small(const limb_vec& a, u32 d, limb_vec& q);

    // 允许 uu 与 rr 别名（rr 在 uu 读取完毕后才会被写入）。
    static void div_mod_mag(const limb_vec& uu, const limb_vec& vv,
                          limb_vec& qq, limb_vec& rr);

    // ---------- 十进制字符串 <-> limb 数组 ----------
    static limb_vec from_digits(const std::string& s);

    static std::string to_digits(const limb_vec& a);

    static i64 dec_digits(const limb_vec& a) noexcept;

    static bool i_equals(std::string_view a, std::string_view b) noexcept;

    static decimal from_string(const std::string &s);
};

// 提供全局别名 rounding_mode，便于直接使用 decimal 的舍入模式枚举。
using rounding_mode = decimal::rounding_mode;

// ================= 混合比较与混合四则 =================
// integer ↔ decimal：integer 一侧经隐式构造（decimal(const integer&) 精确转换）
// 转 decimal 后比较 / 运算。只写 == 与 <=>（重写候选生成其余 4 个），混合四则
// 共 8 个自由函数，结果恒为 decimal。ADL 对 integer（全局）与 decimal（全局）
// 两个命名空间都生效。（非模板，定义见 decimal.cpp）
[[nodiscard]] bool operator==(const integer& a, const decimal& b);
[[nodiscard]] bool operator==(const decimal& a, const integer& b);
[[nodiscard]] std::partial_ordering
operator<=>(const integer& a, const decimal& b);
[[nodiscard]] std::partial_ordering
operator<=>(const decimal& a, const integer& b);

[[nodiscard]] decimal operator+(const integer& a, const decimal& b);
[[nodiscard]] decimal operator+(const decimal& a, const integer& b);
[[nodiscard]] decimal operator-(const integer& a, const decimal& b);
[[nodiscard]] decimal operator-(const decimal& a, const integer& b);
[[nodiscard]] decimal operator*(const integer& a, const decimal& b);
[[nodiscard]] decimal operator*(const decimal& a, const integer& b);
[[nodiscard]] decimal operator/(const integer& a, const decimal& b);
[[nodiscard]] decimal operator/(const decimal& a, const integer& b);

// decimal 与内建算术类型的混合比较：整型 / 浮点都精确转 decimal 后比较
// （浮点经 to_chars max_digits10 构造，精确表示其值）。模板对 T 精确匹配，
// 优先级高于需要用户转换的 (decimal, decimal) 重载；decimal 自身不是算术
// 类型，不会劫持同类比较。
// （MSVC 该版本 <concepts> 无 std::arithmetic 概念，用 integral || floating_point 等价约束）
// （模板必须驻留头文件。）
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] bool operator==(const decimal& a, T b) { return a == decimal(b); }
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] bool operator==(T a, const decimal& b) { return decimal(a) == b; }
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] std::partial_ordering operator<=>(const decimal& a, T b) { return a <=> decimal(b); }
template <typename T>
    requires (std::integral<T> || std::floating_point<T>)
[[nodiscard]] std::partial_ordering operator<=>(T a, const decimal& b) { return decimal(a) <=> b; }

// integer 与内建浮点的混合比较（在 decimal.hpp 声明：integer.hpp 不能包含
// decimal；integer 精确转 decimal、浮点按 max_digits10 精确转 decimal 后比较）。
// 与整型的混合比较在 integer.hpp（integral 模板），两边约束互斥，不会二义。
template <std::floating_point T>
[[nodiscard]] bool operator==(const integer& a, T b) { return decimal(a) == decimal(b); }
template <std::floating_point T>
[[nodiscard]] bool operator==(T a, const integer& b) { return decimal(a) == decimal(b); }
template <std::floating_point T>
[[nodiscard]] std::partial_ordering operator<=>(const integer& a, T b) { return decimal(a) <=> decimal(b); }
template <std::floating_point T>
[[nodiscard]] std::partial_ordering operator<=>(T a, const integer& b) { return decimal(a) <=> decimal(b); }

// ================= 数学函数 =================
// 全部为全局命名空间的自由函数：std::sqrt(x) / std::pow(x, y) 等调用
// 经由 ADL 命中这里的重载。目标有效数字 = get_config().div_precision + 10 位保护
// 数字内部计算，最终结果按 div_precision 位有效数字 half_up 舍入返回。
// 除法精度逐次调用 divide(o, precision) 显式控制，不修改全局 get_config()，
// 无 RAII 恢复的负担；所有级数 / 迭代都有终止条件与最大迭代次数保护。
// （内部辅助命名空间 dmath 仅在 decimal.cpp 内实现，不对外暴露。）

// ---- 取整 ----
// floor/ceil/trunc/round 是精确操作（不做有效数字舍入）。exp_ ≥ 0 时已是整数
// 原样返回；exp_ < 0 时经十进制字符串截断/进位。非有限值原样传播：
// NaN → NaN，±∞ → ±∞，无符号无穷 → 无符号无穷。
[[nodiscard]] decimal floor(const decimal& x);
[[nodiscard]] decimal ceil(const decimal& x);
[[nodiscard]] decimal trunc(const decimal& x);
// 四舍五入（half_up，恰好 0.5 时远离零）：看被丢弃部分的首位数字
[[nodiscard]] decimal round(const decimal& x);

// ---- 绝对值 ----
[[nodiscard]] decimal abs(const decimal& v);
[[nodiscard]] decimal fabs(const decimal& v);

// ---- 平方根 / 立方根 ----
[[nodiscard]] decimal sqrt(const decimal& x);
[[nodiscard]] decimal cbrt(const decimal& x);

// ---- exp / log 家族 ----
[[nodiscard]] decimal exp(const decimal& x);
[[nodiscard]] decimal log(const decimal& x);
[[nodiscard]] decimal log2(const decimal& x);
[[nodiscard]] decimal log10(const decimal& x);
// log1p(x) = log(1+x)；x = −1 → −∞（log 0），x < −1 抛 domain_error
[[nodiscard]] decimal log1p(const decimal& x);

// ---- 幂 ----
// pow(x, y) = exp(y·log(x))，特殊情况按 IEEE 语义：
// y = 0 → 1（含 NaN 底）；NaN 传播；0 的负指数抛 std::invalid_argument
//（与成员 decimal::pow 一致）；负底数的非整数指数 → NaN；负底数的整数指数
// 按奇偶定号；±∞ 的幂按符号规则；无符号无穷原样传播。
[[nodiscard]] decimal pow(const decimal& base, const decimal& exp);

// ---- 三角函数 ----
// 参数归约：先对 π/2 取模（round 到最近整数倍，r ∈ [−π/4, π/4]），级数求值。
// sin/cos(±∞) = NaN（IEEE，无符号无穷同样 NaN）。
[[nodiscard]] decimal sin(const decimal& x);
[[nodiscard]] decimal cos(const decimal& x);
[[nodiscard]] decimal tan(const decimal& x);
// asin/acos：|x| > 1 抛 std::domain_error；±1 → ±π/2
[[nodiscard]] decimal asin(const decimal& x);
[[nodiscard]] decimal acos(const decimal& x);
// atan：±∞ → ±π/2（无符号无穷原样传播）
[[nodiscard]] decimal atan(const decimal& x);
// atan2(y, x)：按象限处理；两参数均为 0 抛 std::domain_error；NaN 传播；
// y = ±∞ → ±π/2；x = −∞ → ±π（按 y 符号），x = +∞ → ±0。
[[nodiscard]] decimal atan2(const decimal& y, const decimal& x);

// ---- 双曲函数 ----
[[nodiscard]] decimal sinh(const decimal& x);
[[nodiscard]] decimal cosh(const decimal& x);
[[nodiscard]] decimal tanh(const decimal& x);
// asinh(x) = log(x + √(x²+1))
[[nodiscard]] decimal asinh(const decimal& x);
// acosh(x) = log(x + √(x²−1))：x < 1（含 −∞ / 无符号无穷）抛 std::domain_error
[[nodiscard]] decimal acosh(const decimal& x);
// atanh(x) = ½·log((1+x)/(1−x))：|x| ≥ 1（含无穷）抛 std::domain_error
[[nodiscard]] decimal atanh(const decimal& x);

// ---- 余数 ----
// fmod：向零截断的余数，结果符号与被除数 a 一致（或 0）。
// b = 0 或 a = ∞ → NaN（IEEE）；b = ∞ → a。
[[nodiscard]] decimal fmod(const decimal& a, const decimal& b);
// remainder：最近整数商（half_up）的余数，结果 ∈ (−|b|/2, |b|/2]。
[[nodiscard]] decimal remainder(const decimal& a, const decimal& b);

// ---- 其他 ----
// hypot(a, b) = √(a²+b²)；任一无穷操作数 → +∞（NaN 优先传播）
[[nodiscard]] decimal hypot(const decimal& a, const decimal& b);

// 函数（与下方 std::hash 特化同一手法），使限定名查找直接命中。定义见 decimal.cpp。
namespace big_math {
    [[nodiscard]] decimal pow(const decimal& base, const decimal& exp);
    [[nodiscard]] decimal sqrt(const decimal& x);
    [[nodiscard]] decimal cbrt(const decimal& x);
    [[nodiscard]] decimal exp(const decimal& x);
    [[nodiscard]] decimal log(const decimal& x);
    [[nodiscard]] decimal log2(const decimal& x);
    [[nodiscard]] decimal log10(const decimal& x);
    [[nodiscard]] decimal log1p(const decimal& x);
    [[nodiscard]] decimal abs(const decimal& v);
    [[nodiscard]] decimal fabs(const decimal& v);
    [[nodiscard]] decimal floor(const decimal& x);
    [[nodiscard]] decimal ceil(const decimal& x);
    [[nodiscard]] decimal trunc(const decimal& x);
    [[nodiscard]] decimal round(const decimal& x);
    [[nodiscard]] decimal fmod(const decimal& a, const decimal& b);
    [[nodiscard]] decimal remainder(const decimal& a, const decimal& b);
    [[nodiscard]] decimal hypot(const decimal& a, const decimal& b);
    [[nodiscard]] decimal sin(const decimal& x);
    [[nodiscard]] decimal cos(const decimal& x);
    [[nodiscard]] decimal tan(const decimal& x);
    [[nodiscard]] decimal asin(const decimal& x);
    [[nodiscard]] decimal acos(const decimal& x);
    [[nodiscard]] decimal atan(const decimal& x);
    [[nodiscard]] decimal atan2(const decimal& y, const decimal& x);
    [[nodiscard]] decimal sinh(const decimal& x);
    [[nodiscard]] decimal cosh(const decimal& x);
    [[nodiscard]] decimal tanh(const decimal& x);
    [[nodiscard]] decimal asinh(const decimal& x);
    [[nodiscard]] decimal acosh(const decimal& x);
    [[nodiscard]] decimal atanh(const decimal& x);
}

// std::hash 特化，方便直接放入无序容器。
template <>
struct std::hash<decimal> {
    std::size_t operator()(const decimal& d) const noexcept {
        return d.hash();
    }
};
