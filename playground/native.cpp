// The same calls as web.cpp, as a normal program. A test compares its answers with those of
// the published WebAssembly: tests/playground/same_answers.mjs.
#include <cstdio>
#include <exception>
#include <string>

#include "demo.hpp"

using namespace lobsim;
using namespace lobsim::playground;

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes this signature.
int main(int argc, char** argv) {
    try {
        const std::string what = argc > 3 ? argv[1] : "";
        const auto number = [&](int i) { return std::stoull(argv[i]); };
        std::string answer;
        if (what == "view" && argc == 5) {
            Demo demo{static_cast<std::uint32_t>(number(2)), static_cast<std::uint32_t>(number(3))};
            answer = demo.view(Timestamp{number(4)});
        } else if (what == "orders" && argc == 5) {
            const Demo demo{static_cast<std::uint32_t>(number(2)),
                            static_cast<std::uint32_t>(number(3))};
            answer = demo.orders(argv[4]);
        } else if (what == "backtest" && argc == 5) {
            const Demo demo{static_cast<std::uint32_t>(number(2)),
                            static_cast<std::uint32_t>(number(3))};
            answer = demo.backtest(static_cast<std::uint32_t>(number(4)));
        } else if (what == "feed" && argc == 5) {
            answer = check_feed(static_cast<std::uint32_t>(number(2)),
                                static_cast<std::uint32_t>(number(3)), argv[4]);
        } else {
            std::fprintf(stderr,
                         "Usage: %s view SEED MINUTES NS | orders SEED MINUTES TEXT |\n"
                         "       backtest SEED MINUTES HOLD_MS |\n"
                         "       feed SEED MINUTES FAULT\n",
                         argv[0]);
            return 2;
        }
        std::printf("%s\n", answer.c_str());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
        return 1;
    }
}
