# Big-Math

Big-Math 是一个使用 C++23 实现的大整数与高精度十进制数运算库，提供 `integer` 和 `decimal` 两个核心类型，支持四则运算、比较、流输入输出、类型转换、常用数学函数以及特殊值处理。

## 功能概览

### `integer`

- 任意精度有符号整数，支持从内建整型、十进制字符串和科学计数法字符串构造。
- 支持四则运算、复合赋值、自增自减、比较和流输入输出。
- 支持 `abs`、`pow`、`gcd`、`lcm`、`sqrt`、`bit_length`、`hash` 等操作。
- 支持转换为 `int`、`unsigned int`、`long`、`unsigned long`、`long long`、`std::int64_t`、`double`、`long double` 等类型。
- 支持有限值、正无穷、负无穷、无符号无穷和 `NaN` 等特殊值。
- 乘法实现包含分治、Karatsuba、多线程等路径，并可通过全局配置调整线程阈值和线程数。

### `decimal`

- 任意精度十进制数，内部使用十进制指数和 limb 数组表示。
- 支持四则运算、比较、流输入输出、精确转换为 `integer` 以及转换为内建数值类型。
- 支持 `divide` 按指定有效数字精度除法，并可选择舍入模式。
- 支持 `floor`、`ceil`、`trunc`、`round`、`sqrt`、`cbrt`、`exp`、`log`、`log2`、`log10`、`log1p`、三角函数、双曲函数、`fmod`、`remainder`、`hypot` 等数学函数。
- 支持 `integer` 与 `decimal` 的混合运算和比较。
- 支持有限值、正无穷、负无穷、无符号无穷和 `NaN` 等特殊值。

## 环境要求

- CMake 3.50 或更高版本
- 支持 C++23 的编译器
- 项目当前在 CMake 中启用了测试目标，并构建静态库 `big_math`

## 构建与测试

以下命令仅作为项目原有构建方式说明。

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

在 Windows 多配置生成器（例如 Visual Studio）下，可指定 Release 配置：

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

其他 CMake 项目可通过目标 `big_math::big_math` 链接，并将 `include/` 加入头文件搜索路径：

```cmake
add_subdirectory(Big-Math)
target_link_libraries(your_target PRIVATE big_math::big_math)
```

## 快速开始

```cpp
#include <iostream>

#include "decimal.hpp"
#include "integer.hpp"

int main() {
    integer a("123456789012345678901234567890");
    integer b("987654321098765432109876543210");

    std::cout << a + b << '\n';
    std::cout << a.to_scientific_string() << '\n';

    decimal x("1.2345678901234567890123456789");
    decimal y("2.5");

    std::cout << x.divide(y, 40) << '\n';
    std::cout << sqrt(x) << '\n';
}
```

示例中的 `sqrt(x)` 通过 ADL 命中 `decimal` 的数学函数重载。

## 全局配置

两个类型分别提供进程级配置对象，通过 `get_config()` 访问：

```cpp
#include "decimal.hpp"
#include "integer.hpp"

int main() {
    integer::get_config().max_threads = 4;

    decimal::get_config().div_precision = 60;
    decimal::get_config().rounding = decimal::rounding_mode::half_even;
}
```

`integer::config` 当前包含：

- `mul_thread_threshold`：启用多线程乘法的 limb 数阈值。
- `max_threads`：多线程乘法最多使用的线程数。

`decimal::config` 当前包含：

- `align_limit`：对齐展开时允许的最大十进制位数。
- `max_output_chars`：十进制字符串输出的最大字符数。
- `div_precision`：除法和部分数学函数使用的默认有效数字精度。
- `rounding`：默认舍入模式。
- `mul_thread_threshold`：启用多线程乘法的 limb 数阈值。
- `max_threads`：多线程乘法最多使用的线程数。

`decimal::rounding_mode` 也提供全局别名 `rounding_mode`，包含 `truncate`、`half_up` 和 `half_even` 三个枚举值。

配置对象是可变的进程级单例；如果多个线程会并发修改配置，应自行同步，或在启动并发计算前完成设置。

## 特殊值与字符串协议

库支持 `infinity`、`nan` 等特殊值的解析，以及 `+Infinity`、`-Infinity`、`Infinity`、`NaN` 等输出形式。科学计数法输出使用类似 `1.2345E+4`、`0E+0` 的形式。

## 测试现状

测试基于 doctest，`tests/test_main.cpp` 保留 Windows UTF-8 控制台代码页设置，并提供 doctest 自定义 `main`；`test_integer.cpp` 与 `test_decimal.cpp` 分别覆盖两个核心类型的公开 API、边界值、异常类型、流操作、数学函数、配置隔离和小数据多线程场景。

当前测试规模为 **27 个 `TEST_CASE`、83 个 `SUBCASE`、736 个断言**。在 Windows + Ninja + Clang 环境下，Debug 与 Release 构建均为 0 warning、0 error。

Debug 与 Release 均构建成功，且为 0 warning、0 error；`ctest` 全部通过，doctest 统计为 **27/27 个测试用例、736/736 个断言通过**，源码静态统计为 **83 个 `SUBCASE`**。

此前测试发现的 `decimal::acos` 负数分支错误已修复：非负数使用 `π/2 - asin(|x|)`，负数使用 `π/2 + asin(|x|)`；对应的两条负数 `acos` 断言保留并通过。

测试中的全局配置通过 RAII fixture 保存并恢复；配置限制类用例会临时调小阈值，多线程用例使用小数据并将线程数限制为 2。当前仅在 Windows + Clang 环境验证，尚未在 MSVC 或 GCC 下构建。

## 许可证

本项目使用 MIT License，详见 [`LICENSE`](LICENSE)。
