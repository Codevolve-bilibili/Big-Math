#pragma once

// ============================================================
// integer.hpp —— 任意精度整数（C++23，无 UB）
// 声明 / 定义分离：本头文件统一声明（含必须驻留头文件的模板定义），
// 非模板定义统一见 integer.cpp。
// ============================================================
#include <algorithm>
#include <charconv>         // std::from_chars（浮点转换）
#include <cstdint>
#include <compare>
#include <concepts>         // std::integral
#include <functional>       // std::hash
#include <future>           // std::async / std::future（多线程乘法）
#include <istream>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>           // std::thread::hardware_concurrency
#include <type_traits>      // std::is_signed_v / std::make_unsigned_t
#include <vector>

#ifdef __clang__
// clang（libc++）的浮点 from_chars 只有 float/double 重载，long double 缺失；
// to_floating 对 long double 改走 strtold 路线（见 integer.cpp 同名片段说明）。
#include <cerrno>           // errno / ERANGE（strtold 路线）
#include <cmath>            // HUGE_VALL
#include <cstdlib>          // std::strtold
#endif

class integer {
public:
    // 值的类别：有限值、三种无穷（正/负/无符号）与 NaN。
    enum class kind : std::uint8_t {
        finite,
        positive_infinity,
        negative_infinity,
        infinity,   // 无符号无穷：「除以零」的结果，不参与符号运算
        nan
    };

    // ================= 构造 =================
    integer() noexcept = default;

    // ---------------- 全局配置 ----------------
    struct config {
        // min(a,b) 的 limb 数低于等于该阈值时不启用多线程乘法
        std::int64_t mul_thread_threshold = 4096;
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

    // 拷贝/移动成员：三个成员均为值类型（vector/bool/枚举），
    // 默认实现即安全高效，无需自定义。
    integer(const integer&) = default;
    integer& operator=(const integer&) = default;
    integer(integer&&) noexcept = default;
    integer& operator=(integer&&) noexcept = default;

    // 与另一个 integer 交换三个成员，标准 swap 惯用法。
    void swap(integer& other) noexcept;

    // 从 std::int64_t 构造，按 2^32 拆分为小端 limb。
    explicit integer(std::int64_t value);

    // 其他内建整型（含 bool / char / unsigned 等）：有符号统一委托 std::int64_t 路径，
    // 无符号按位拆分（不经过 std::int64_t，避免宽类型截断）。std::int64_t 自身仍走上面的
    // 非模板重载（requires 排除后非模板优先，行为不变）。
    template <std::integral T>
        requires (!std::same_as<std::remove_cvref_t<T>, std::int64_t>)
    explicit integer(T v) {
        if constexpr (std::is_signed_v<T>) {
            *this = integer(static_cast<std::int64_t>(v));
        } else {
            auto u = static_cast<std::uint64_t>(v);
            while (u != 0) {
                mag_.push_back(static_cast<std::uint32_t>(u & 0xFFFFFFFFu));
                u >>= 32;
            }
        }
    }

    // 从十进制字符串解析；大小写不敏感地接受 infinity / nan（可带符号）。
    explicit integer(std::string_view s);

    // ---- 特殊值工厂 ----
    [[nodiscard]] static integer infinity(int sign = 1) noexcept;
    [[nodiscard]] static integer positive_infinity() noexcept;
    [[nodiscard]] static integer negative_infinity() noexcept;
    // 无符号无穷：有限非零值除以零的结果。
    [[nodiscard]] static integer unsigned_infinity() noexcept;
    [[nodiscard]] static integer nan() noexcept;

    // ================= 观察 =================
    [[nodiscard]] bool is_finite()           const noexcept;
    // 三种无穷（正、负、无符号）都算无穷。
    [[nodiscard]] bool is_infinite()         const noexcept;
    [[nodiscard]] bool is_nan()              const noexcept;
    [[nodiscard]] bool is_positive_infinity() const noexcept;
    [[nodiscard]] bool is_negative_infinity() const noexcept;
    [[nodiscard]] bool is_unsigned_infinity() const noexcept;
    [[nodiscard]] bool is_zero()             const noexcept;
    [[nodiscard]] bool is_negative() const noexcept;
    [[nodiscard]] bool is_even() const;
    [[nodiscard]] bool is_odd() const;
    [[nodiscard]] explicit operator bool() const noexcept;

    [[nodiscard]] std::size_t bit_length() const noexcept;

    // 显式使用 uint64_t 累加，避免 32 位 size_t 平台上的截断。
    [[nodiscard]] std::size_t hash() const noexcept;

    // 十进制字符串输出，逐 1e9 短除取余；特殊值输出 +Infinity/-Infinity/Infinity/NaN。
    [[nodiscard]] std::string to_string() const;

    // 科学计数法输出：[-]d[.dddd]E+/-XX——一位整数位，小数点后是其余全部
    // 有效数字（任意精度，不截断），指数带显式符号。例：12345 → "1.2345E+4"，
    // 0 → "0E+0"；特殊值与 to_string() 相同（"+Infinity"/"-Infinity"/"Infinity"/"NaN"）。
    // 输出可被本类字符串构造读回且值相等（指数恒非负，无需考虑负指数回读）。
    [[nodiscard]] std::string to_scientific_string() const;

    // ================= 一元运算 =================
    [[nodiscard]] integer operator+() const;

    [[nodiscard]] integer operator-() const;

    integer& operator++();
    integer  operator++(int);
    integer& operator--();
    integer  operator--(int);

    // ================= 复合赋值 =================
    integer& operator+=(const integer& rhs);
    integer& operator-=(const integer& rhs);
    integer& operator*=(const integer& rhs);
    integer& operator/=(const integer& rhs);
    integer& operator%=(const integer& rhs);

    // ================= 二元运算 =================
    friend integer operator+(integer lhs, const integer& rhs);
    friend integer operator-(integer lhs, const integer& rhs);
    friend integer operator*(integer lhs, const integer& rhs);
    friend integer operator/(integer lhs, const integer& rhs);
    friend integer operator%(integer lhs, const integer& rhs);

    // ================= 比较 =================
    friend bool operator==(const integer& a, const integer& b);
    friend std::partial_ordering
        operator<=>(const integer& a, const integer& b);

    // ================= 流 =================
    friend std::ostream& operator<<(std::ostream& os, const integer& v);
    friend std::istream& operator>>(std::istream& is, integer& v);

    // ================= 附加功能 =================
    // 绝对值：NaN 原样返回；无符号无穷仍为无符号无穷；±无穷返回正无穷
    //（即「去掉符号」）；有限值清 neg_。
    [[nodiscard]] integer abs() const;

    [[nodiscard]] integer pow(std::int64_t e) const;

    [[nodiscard]] integer gcd(const integer& other) const;

    [[nodiscard]] integer lcm(const integer& other) const;

    [[nodiscard]] std::int64_t to_int64() const;

    // ---- 整数类型转换 ----
    // 非有限值或超出目标类型范围抛 std::overflow_error（消息格式与 to_int64 一致）；
    // 负数转无符号类型同样抛 std::overflow_error。统一走私有模板 to_integer<T>
    // 从 mag_ limbs 安全累加并做上下界检查。
    [[nodiscard]] int to_int() const;
    [[nodiscard]] unsigned int to_uint() const;
    [[nodiscard]] long to_long() const;
    [[nodiscard]] unsigned long to_ulong() const;
    [[nodiscard]] long long to_long_long() const;

    // ---- 浮点类型转换 ----
    // 非有限值抛 std::overflow_error；有限值经 to_scientific_string() 生成科学计数字符串，
    // 再用 std::from_chars（chars_format::scientific）解析；clang（libc++）下
    // long double 的 from_chars 缺失，改走 std::strtold。大数按浮点舍入
    // （可能舍入，精度有损失），超出目标浮点范围抛 std::overflow_error。
    [[nodiscard]] double to_double() const;
    [[nodiscard]] long double to_long_double() const;

private:
    static constexpr std::uint64_t base = std::uint64_t{ 1 } << 32;

    std::vector<std::uint32_t> mag_;
    bool neg_ = false;
    kind kind_ = kind::finite;

    // 去掉高位 0 limb，并把零的符号位归一化为 false。
    void normalize() noexcept;

    // ---- 整数类型转换公共内核 ----
    // 从 mag_ limbs 安全累加（n 个 limb 的值 ≥ 2^(32(n-1))，超宽直接判溢出，
    // 剩余部分在 uint64 内累加不会溢出），再按目标类型做上下界检查。
    // fn 为函数名、tn 为目标类型名，仅用于错误消息。
    template <typename T>
    [[nodiscard]] T to_integer(const char* fn, const char* tn) const {
        if (!is_finite())
            throw std::overflow_error(std::string("integer::") + fn + ": 非有限值");
        using U = std::make_unsigned_t<T>;
        constexpr U umax = static_cast<U>(std::numeric_limits<T>::max());
        if (constexpr std::size_t k_max_limbs = (sizeof(T) * 8 + 31) / 32; mag_.size() > k_max_limbs)
            throw std::overflow_error(std::string("integer::") + fn + ": 超出 " + tn + " 范围");
        std::uint64_t u = 0;
        for (std::size_t i = mag_.size(); i-- > 0;)
            u = (u << 32) | mag_[i];   // 至多 k_max_limbs(≤2) 个 limb，uint64 够用
        if constexpr (!std::is_signed_v<T>) {
            // 负数转无符号类型一律溢出（即便模能装下）
            if (neg_)
                throw std::overflow_error(std::string("integer::") + fn + ": 超出 " + tn + " 范围");
        }
        // 有符号负数允许到达 umax + 1（补码最小值的最小模）
        auto lim = static_cast<std::uint64_t>(umax);
        if constexpr (std::is_signed_v<T>) {
            if (neg_) ++lim;
        }
        if (u > lim)
            throw std::overflow_error(std::string("integer::") + fn + ": 超出 " + tn + " 范围");
        if (!neg_) return static_cast<T>(u);
        if (u == static_cast<std::uint64_t>(umax) + 1)
            return std::numeric_limits<T>::min();
        return static_cast<T>(-static_cast<std::int64_t>(u));
    }

    // ---- 浮点类型转换公共内核 ----
    // 科学计数字符串 + std::from_chars 路线；range error 视为溢出。
    // clang（libc++）下 from_chars 无 long double 重载，改走 strtold 路线。
    template <typename T>
    [[nodiscard]] T to_floating(const char* fn, const char* tn) const {
        if (!is_finite())
            throw std::overflow_error(std::string("integer::") + fn + ": 非有限值");
        const std::string s = to_scientific_string();
        T v{};
#ifdef __clang__
        if constexpr (std::is_same_v<T, long double>) {
            // libc++ 的浮点 from_chars 只有 float/double 重载，long double 走 strtold
            errno = 0;
            char* end = nullptr;
            v = std::strtold(s.c_str(), &end);
            if (end != s.c_str() + s.size())
                throw std::runtime_error(std::string("integer::") + fn + ": 科学计数字符串解析失败");
            if (errno == ERANGE && (v == HUGE_VALL || v == -HUGE_VALL))
                throw std::overflow_error(std::string("integer::") + fn + ": 超出 " + tn + " 范围");
        } else {
            const auto r = std::from_chars(s.data(), s.data() + s.size(), v,
                                           std::chars_format::scientific);
            if (r.ec == std::errc::result_out_of_range)
                throw std::overflow_error(std::string("integer::") + fn + ": 超出 " + tn + " 范围");
            if (r.ec != std::errc())
                throw std::runtime_error(std::string("integer::") + fn + ": 科学计数字符串解析失败");
        }
#else
        const auto r = std::from_chars(s.data(), s.data() + s.size(), v,
                                       std::chars_format::scientific);
        if (r.ec == std::errc::result_out_of_range)
            throw std::overflow_error(std::string("integer::") + fn + ": 超出 " + tn + " 范围");
        if (r.ec != std::errc())
            throw std::runtime_error(std::string("integer::") + fn + ": 科学计数字符串解析失败");
#endif
        return v;
    }

    // ---- 科学计数法 / 带小数点输入的归一化解析 ----
    // body 形如 [digits][.digits][(e|E)[+-]digits]（符号已被主构造拆出），
    // 展开成普通十进制整数串后递归走主构造的原有路径完成构建。
    // 显式负指数抛 std::invalid_argument（integer 无法表示分数）；
    // 小数部分与指数合并后不能整除的（如 "1.23E1" = 12.3）同样抛 std::invalid_argument。
    [[nodiscard]] static integer from_scientific(std::string_view body, bool neg);

    static bool i_equals(std::string_view a, std::string_view b) noexcept;

    // 分治构建：每次把 chunks 对半拆开，合并为
    // left * 10^(9*(n-mid)) + right。复杂度 O(n^1.585)。
    [[nodiscard]] static integer from_base1_e9(const std::uint32_t* chunks, std::size_t n);

    [[nodiscard]] static integer pow_of10_times9(std::size_t k);

    [[nodiscard]] static std::strong_ordering
        cmp_mag(const integer& a, const integer& b) noexcept;

    [[nodiscard]] static integer add_mag(const integer& a, const integer& b);

    [[nodiscard]] static integer sub_mag(const integer& a, const integer& b);

    // 原 O(n*m) 竖式乘法内核：小规模与基准路径，保持原有写法不变。
    [[nodiscard]] static integer mul_mag_schoolbook(const integer& a, const integer& b);

    // 把无符号 limb 数组 p（基 2^32）按 off 个 limb 的位移累加进 r，
    // 进位沿 r 继续传播。调用方必须保证 r 有足够长度容纳总和
    // （乘积 < B^(na+nb)，因此进位必然在 r.size() 内耗尽）。
    static void add_shifted_mag(std::vector<std::uint32_t>& r,
                              const std::vector<std::uint32_t>& p, std::size_t off);

    // Karatsuba 分治阈值：min(n,m) 不超过该 limb 数时退回竖式乘法。
    // 32 是常见的经验阈值，再大递归收益递减而分配开销上升。
    static constexpr std::size_t k_karatsuba_threshold = 32;

    // Karatsuba：取较长操作数的一半位置 k 作为两个操作数的共同切分点
    //（a = a1·B^k + a0，b = b1·B^k + b0），r = z0 + (z1 - z0 - z2)·B^k + z2·B^(2k)，
    // 其中 z1 = (a0+a1)(b0+b1) ≥ z0 + z2（数学上保证非负，sub_mag 安全）。
    // 注意：两操作数必须按同一 k 切分，分别按各自一半切会让交叉项位移不一致而算错。
    // 纯单线程实现：多线程 worker 直接调用它，避免套娃开线程。
    [[nodiscard]] static integer mul_mag_karatsuba(const integer& a, const integer& b);

    // 多线程乘法：把 limb 较多的操作数切成 T 个连续块，
    // 每线程算「块 × 另一个完整操作数」的部分积，最后按位移累加进结果。
    // 启动前对配置做防御性 clamp；future.get() 重新抛出 worker 内的异常。
    [[nodiscard]] static integer mul_mag_parallel(const integer& a, const integer& b);

    // 乘法分发器：超过阈值走多线程，否则走单线程 Karatsuba（内部再按阈值退回竖式）。
    [[nodiscard]] static integer mul_mag(const integer& a, const integer& b);

    static void div_mod_mag(const integer& a, const integer& b, integer& q, integer& r);

    static void knuth_div_mod(const std::vector<std::uint32_t>& u_in,
                            const std::vector<std::uint32_t>& v_in,
                            std::vector<std::uint32_t>& q,
                            std::vector<std::uint32_t>& r);
};

// ================= 自由数学函数（ADL 入口） =================
// 设计：integer 位于全局命名空间，std::pow(x, i) / std::sqrt(x) 等调用经由
// ADL 找到这里的重载（integer 不可隐式转算术类型，标准库重载不可行）。
// 与浮点数的混合算术刻意不做（避免隐式截断的精度语义争议），需要时请显式转换。

// 整数幂：有限指数完全复用成员 integer::pow(std::int64_t) 的语义（含奇偶符号）。
// 指数超出 std::int64_t 时按极限处理：|底|=1 → 1（奇偶不可知取偶）；负指数 → 0；
// 正指数 → +∞（奇偶不可知取偶）。无穷指数按 IEEE 极限语义：|底|>1 时
// 正无穷指数 → +∞、负无穷指数 → 0；|底|=1 → 1；无符号无穷指数 → 无符号无穷。
[[nodiscard]] integer pow(const integer& base, const integer& exp);

// 精确整数平方根（下取整）：结果 r 满足 r² ≤ n < (r+1)²（java.math.BigInteger.sqrt 语义）。
// 负数抛 std::domain_error；NaN → NaN；±∞ → +∞；无符号无穷 → 无符号无穷。
// 牛顿迭代 x ← (x + n/x)/2：初值 2^⌈bit_length/2⌉ ≥ √n 保证序列单调下降到不动点，
// 全程整数运算，不转 double。
[[nodiscard]] integer sqrt(const integer& n);

// 绝对值：转发成员（NaN 原样返回；±∞ → +∞；无符号无穷仍为无符号无穷）。
[[nodiscard]] integer abs(const integer& v);
[[nodiscard]] integer fabs(const integer& v);

// 最大公约数 / 最小公倍数：转发成员（NaN 传播；任一无穷 → +∞）。
[[nodiscard]] integer gcd(const integer& a, const integer& b);
[[nodiscard]] integer lcm(const integer& a, const integer& b);

// ================= 与内建整型的混合接口 =================
// 整型精确转 integer 后参与比较 / 算术，结果恒为 integer。
// 只写 == 与 <=> 两个模板，由 C++20 重写候选自动生成 !=、<、<=、>、>=；
// 模板对 T 精确匹配，优先级高于需要用户转换的 (integer, integer) 重载。
// （模板必须驻留头文件。）

template <std::integral T>
[[nodiscard]] bool operator==(const integer& a, T b) { return a == integer(b); }
template <std::integral T>
[[nodiscard]] bool operator==(T a, const integer& b) { return integer(a) == b; }
template <std::integral T>
[[nodiscard]] std::partial_ordering operator<=>(const integer& a, T b) { return a <=> integer(b); }
template <std::integral T>
[[nodiscard]] std::partial_ordering operator<=>(T a, const integer& b) { return integer(a) <=> b; }

template <std::integral T>
[[nodiscard]] integer operator+(const integer& a, T b) { return a + integer(b); }
template <std::integral T>
[[nodiscard]] integer operator+(T a, const integer& b) { return integer(a) + b; }
template <std::integral T>
[[nodiscard]] integer operator-(const integer& a, T b) { return a - integer(b); }
template <std::integral T>
[[nodiscard]] integer operator-(T a, const integer& b) { return integer(a) - b; }
template <std::integral T>
[[nodiscard]] integer operator*(const integer& a, T b) { return a * integer(b); }
template <std::integral T>
[[nodiscard]] integer operator*(T a, const integer& b) { return integer(a) * b; }
template <std::integral T>
[[nodiscard]] integer operator/(const integer& a, T b) { return a / integer(b); }
template <std::integral T>
[[nodiscard]] integer operator/(T a, const integer& b) { return integer(a) / b; }
template <std::integral T>
[[nodiscard]] integer operator%(const integer& a, T b) { return a % integer(b); }
template <std::integral T>
[[nodiscard]] integer operator%(T a, const integer& b) { return integer(a) % b; }

// std:: 限定调用的转发重载声明：MSVC 模块对导入类型不执行全局命名空间的 ADL，
// std::pow(x, i) 等限定名调用找不到上面的全局重载；在 std 内提供同签名转发
// 函数（与下方 std::hash 特化同一手法），使限定名查找直接命中。定义见 integer.cpp。
namespace big_math {
    [[nodiscard]] integer pow(const integer& base, const integer& exp);
    [[nodiscard]] integer sqrt(const integer& n);
    [[nodiscard]] integer abs(const integer& v);
    [[nodiscard]] integer fabs(const integer& v);
    [[nodiscard]] integer gcd(const integer& a, const integer& b);
    [[nodiscard]] integer lcm(const integer& a, const integer& b);
}

// std::hash 特化，方便直接放入无序容器。
template <>
struct std::hash<integer> {
    std::size_t operator()(const integer& i) const noexcept {
        return i.hash();
    }
};
