#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <string>
#include <string_view>
#include <utility>

#include "book/book_builder.hpp"
#include "common/timestamp.hpp"
#include "itch/mapped_file.hpp"
#include "itch/reader.hpp"
#include "itch/symbols.hpp"

namespace {

using namespace lobsim;

constexpr Timestamp at_hour(std::uint64_t hour) {
    return Timestamp{hour * 3600 * 1'000'000'000};
}

// Builds every book, and prints one symbol's book at a few times of day.
template <typename Books>
class Replay : public book::BasicBookBuilder<Books> {
public:
    using Base = book::BasicBookBuilder<Books>;

    explicit Replay(std::string symbol)
        : Base(Base::kDefaultCheckInterval, book::kFullDay), symbol_(std::move(symbol)) {}

    void on_stock_directory(const itch::StockDirectory& m) {
        Base::on_stock_directory(m);
        if (m.symbol.view() == symbol_) {
            locate_ = m.header.locate;
        }
    }

    void on_message(char /*type*/, const itch::MessageHeader& header) {
        if (next_ < kSnapshots.size() && header.time >= kSnapshots[next_]) {
            print_snapshot(header.time);
            ++next_;
        }
    }

private:
    static constexpr std::array kSnapshots{at_hour(10), at_hour(12), at_hour(15)};

    void print_snapshot(Timestamp time) const {
        std::printf("%s at %s\n", symbol_.c_str(), to_string(time).c_str());
        const auto* const book = this->book(locate_);
        if (book == nullptr) {
            std::printf("  no orders\n\n");
            return;
        }
        const auto bids = book->depth(Side::Buy, 5);
        const auto asks = book->depth(Side::Sell, 5);
        std::printf("  %6s %8s %10s | %-10s %8s %6s\n", "orders", "shares", "bid", "ask", "shares",
                    "orders");
        for (std::size_t i = 0; i < std::max(bids.size(), asks.size()); ++i) {
            if (i < bids.size()) {
                std::printf("  %6zu %8llu %10s |", bids[i].orders,
                            static_cast<unsigned long long>(bids[i].qty),
                            to_string(bids[i].price).c_str());
            } else {
                std::printf("  %26s |", "");
            }
            if (i < asks.size()) {
                std::printf(" %-10s %8llu %6zu", to_string(asks[i].price).c_str(),
                            static_cast<unsigned long long>(asks[i].qty), asks[i].orders);
            }
            std::printf("\n");
        }
        std::printf("\n");
    }

    std::string symbol_;
    itch::StockLocate locate_ = 0;
    std::size_t next_ = 0;
};

void print_count(const char* label, std::uint64_t value) {
    std::printf("%-28s %12llu\n", label, static_cast<unsigned long long>(value));
}

template <typename Books>
int run(const std::string& path, const std::string& symbol) {
    const itch::MappedFile file{path};
    Replay<Books> replay{symbol};

    const auto start = std::chrono::steady_clock::now();
    const itch::ParseResult result = itch::Parser{file.bytes()}.run(replay);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    replay.check_all();

    const book::BuildStats& stats = replay.stats();
    print_count("Messages", result.messages);
    print_count("Orders left at the end", replay.order_count());
    print_count("Executions checked", stats.executions);
    print_count("Full book checks", stats.full_checks);
    print_count("Executions out of turn", stats.out_of_turn);
    print_count("Executions past the price", stats.past_price);
    print_count("Crossed while halted", stats.crossed_in_halt);
    print_count("Failed executions", stats.failed_executions);
    print_count("Failed updates", stats.failed_updates);
    print_count("Crossed books", stats.crossed);
    print_count("Corrupt books", stats.corrupt);
    std::printf("%-28s %12.2f s (%.1f M messages/s)\n", "Replay time", elapsed.count(),
                static_cast<double>(result.messages) / elapsed.count() / 1e6);

    for (const std::string& problem : replay.problems()) {
        std::printf("  %s\n", problem.c_str());
    }
    if (result.status != itch::ParseStatus::Complete) {
        std::printf("The file did not parse to the end\n");
        return 1;
    }
    const bool clean =
        stats.failed_executions + stats.failed_updates + stats.crossed + stats.corrupt == 0;
    std::printf("%s\n", clean ? "OK: no violations" : "FAILED: see the counts above");
    return clean ? 0 : 1;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes this signature.
int main(int argc, char** argv) {
    if (argc < 2 || argc > 4) {
        std::fprintf(stderr, "Usage: %s FILE [SYMBOL_TO_PRINT] [fast|map]\n", argv[0]);
        return 2;
    }
    try {
        const std::string symbol = argc > 2 ? argv[2] : "AAPL";
        const std::string_view book = argc > 3 ? argv[3] : "fast";
        if (book == "fast") {
            return run<book::FastBooks>(argv[1], symbol);
        }
        if (book == "map") {
            return run<book::MapBooks>(argv[1], symbol);
        }
        std::fprintf(stderr, "Unknown book %s\n", argv[3]);
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
        return 1;
    }
}
