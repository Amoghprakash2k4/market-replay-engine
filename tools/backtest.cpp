#include <array>
#include <cstdio>
#include <exception>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "backtest/market_event.hpp"
#include "backtest/results.hpp"
#include "backtest/simulator.hpp"
#include "backtest/strategies.hpp"
#include "itch/mapped_file.hpp"

namespace {

using namespace lobsim;
using namespace lobsim::backtest;
using namespace std::chrono_literals;

constexpr Timestamp at(std::uint64_t hour, std::uint64_t minute) {
    return Timestamp{(hour * 60 + minute) * 60'000'000'000};
}

// From a minute after the open, past the opening auction, to 5 minutes before the close.
constexpr Timestamp kStart = at(9, 31);
constexpr Timestamp kEnd = at(15, 55);
constexpr Qty kQty = 100;

std::unique_ptr<Strategy> make_strategy(std::string_view name) {
    if (name == "join") {
        return std::make_unique<JoinBestBid>(Schedule{kStart, kEnd, 10s}, 5s, kQty);
    }
    if (name == "cross") {
        return std::make_unique<CrossSpread>(Schedule{kStart, kEnd, 1min}, kQty);
    }
    throw std::invalid_argument("unknown strategy: " + std::string{name});
}

struct Run {
    const char* label;
    const char* directory;
    FillModel model;
    CancelRule rule;
};

constexpr std::array kRuns{
    Run{"naive", "naive", FillModel::Naive, CancelRule::Exact},
    Run{"queue, exact", "exact", FillModel::QueueAware, CancelRule::Exact},
    Run{"queue, all ahead", "all_ahead", FillModel::QueueAware, CancelRule::AllAhead},
    Run{"queue, proportional", "proportional", FillModel::QueueAware, CancelRule::Proportional},
    Run{"queue, none ahead", "none_ahead", FillModel::QueueAware, CancelRule::NoneAhead},
};

void print(const char* label, const RunResult& result) {
    std::uint64_t orders = 0;
    std::uint64_t filled_orders = 0;
    std::uint64_t sent = 0;
    std::uint64_t filled = 0;
    for (const OrderRecord& order : result.orders) {
        if (order.limit && order.status != OrderStatus::Rejected) {
            ++orders;
            filled_orders += order.filled == order.qty ? 1 : 0;
            sent += order.qty;
            filled += order.filled;
        }
    }
    const auto percent = [](std::uint64_t part, std::uint64_t whole) {
        return whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
    };
    std::printf("%-20s %7llu %9.1f%% %9.1f%% %7zu %12s %10s %6lld\n", label,
                static_cast<unsigned long long>(orders), percent(filled_orders, orders),
                percent(filled, sent), result.fills.size(), to_string(result.profit()).c_str(),
                to_string(result.account.fees).c_str(),
                static_cast<long long>(result.account.position));
}

int run(const std::string& path, const std::string& symbol, const std::string& strategy,
        std::chrono::microseconds latency, const std::string& output) {
    const std::vector<MarketEvent> events = [&] {
        const itch::MappedFile file{path};
        return load_day(file.bytes(), symbol);
    }();
    std::printf("%s, %s, %lld us each way, %zu market events\n\n", symbol.c_str(), strategy.c_str(),
                static_cast<long long>(latency.count()), events.size());

    // Runs share only the events, which never change, so they can run at once.
    std::vector<std::future<RunResult>> results;
    results.reserve(kRuns.size());
    for (const Run& r : kRuns) {
        results.push_back(std::async(std::launch::async, [&] {
            const Config config{.fill_model = r.model,
                                .cancel_rule = r.rule,
                                .data_latency = latency,
                                .order_latency = latency,
                                .response_latency = latency};
            return run_backtest(config, events, *make_strategy(strategy));
        }));
    }
    std::printf("%-20s %7s %10s %10s %7s %12s %10s %6s\n", "fill model", "limits", "full", "shares",
                "fills", "profit $", "fees $", "left");
    for (std::size_t i = 0; i < kRuns.size(); ++i) {
        const RunResult result = results[i].get();
        print(kRuns[i].label, result);
        if (!output.empty()) {
            write_csv(result, std::filesystem::path{output} / kRuns[i].directory);
        }
    }
    return 0;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes this signature.
int main(int argc, char** argv) {
    if (argc < 4 || argc > 6) {
        std::fprintf(stderr,
                     "Usage: %s FILE SYMBOL join|cross [LATENCY_US] [OUTPUT_DIRECTORY]\n"
                     "Runs the strategy once per fill model and compares them.\n",
                     argv[0]);
        return 2;
    }
    try {
        const std::chrono::microseconds latency{argc > 4 ? std::stoll(argv[4]) : 0};
        return run(argv[1], argv[2], argv[3], latency, argc > 5 ? argv[5] : "");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
        return 1;
    }
}
