// What the web page can call, compiled to WebAssembly by `make site`. Plain C functions,
// because that is all JavaScript can see. Times cross as double, which is exact up to 2^53:
// a day has fewer nanoseconds.
#include <emscripten/emscripten.h>

#include <exception>
#include <memory>

#include "demo.hpp"
#include "market.hpp"

using namespace lobsim;
using namespace lobsim::playground;

namespace {

std::unique_ptr<Demo> demo;
std::vector<std::byte> feed;

// JavaScript copies the text at once, so one buffer is enough.
template <typename Work>
const char* answer(Work work) {
    static std::string text;
    try {
        text = work();
    } catch (const std::exception& error) {
        text = std::string{"{\"error\":\""} + error.what() + "\"}";
    }
    return text.c_str();
}

}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE const char* demo_open(unsigned seed, unsigned minutes) {
    return answer([&] {
        demo = std::make_unique<Demo>(seed, minutes);
        return std::string{"{}"};
    });
}
EMSCRIPTEN_KEEPALIVE const char* demo_view(double ns) {
    return answer([&] { return demo->view(Timestamp{static_cast<std::uint64_t>(ns)}); });
}
EMSCRIPTEN_KEEPALIVE const char* demo_orders(const char* text) {
    return answer([&] { return demo->orders(text); });
}
EMSCRIPTEN_KEEPALIVE const char* demo_backtest(unsigned hold_ms) {
    return answer([&] { return demo->backtest(hold_ms); });
}
EMSCRIPTEN_KEEPALIVE const char* feed_check(unsigned seed, unsigned minutes, const char* fault) {
    return answer([&] { return check_feed(seed, minutes, fault); });
}
// Two steps, so that the page can time the second one alone.
EMSCRIPTEN_KEEPALIVE void speed_prepare() {
    feed = make_market(1, 120);
}
EMSCRIPTEN_KEEPALIVE double speed_run() {
    return static_cast<double>(rebuild(feed));
}
}
