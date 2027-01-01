#ifdef _WIN32
#include <windows.h>
#include <iostream>
#endif // #ifdef _WIN32

#ifdef _WIN32
namespace {
    class console_cp_guard final {
    public:
        console_cp_guard() {
            SetConsoleCP(CP_UTF8);
            SetConsoleOutputCP(CP_UTF8);
        }

        ~console_cp_guard() {
            std::cout.flush();
            std::cerr.flush();
            std::clog.flush();
            SetConsoleCP(s_old_cp_);
            SetConsoleOutputCP(s_old_out_cp_);
        }

        console_cp_guard(const console_cp_guard&) = delete;
        console_cp_guard(console_cp_guard&&) = delete;
        console_cp_guard& operator=(const console_cp_guard&) = delete;
        console_cp_guard& operator=(console_cp_guard&&) = delete;

    private:
        const UINT s_old_cp_{GetConsoleCP()};
        const UINT s_old_out_cp_{GetConsoleOutputCP()};
    };
} // namespace
#endif // #ifdef _WIN32

#define DOCTEST_CONFIG_IMPLEMENT
#include "doctest/doctest.h"

int main(int argc, char** argv) {
#ifdef _WIN32
    [[maybe_unused]] console_cp_guard guard;
#endif
    doctest::Context context(argc, argv);
    int result = context.run();
    if (context.shouldExit()) {
        return result;
    }
    return result;
}
