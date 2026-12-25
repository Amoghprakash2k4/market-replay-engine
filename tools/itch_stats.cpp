#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>

#include "common/timestamp.hpp"
#include "itch/mapped_file.hpp"
#include "itch/reader.hpp"
#include "itch/symbols.hpp"

namespace {

using namespace lobsim;

struct StatsHandler : itch::NullHandler {
    std::array<std::uint64_t, 256> counts{};
    itch::SymbolDirectory symbols;
    std::uint64_t total = 0;
    std::uint64_t out_of_order = 0;
    Timestamp first;
    Timestamp last;

    void on_stock_directory(const itch::StockDirectory& message) { symbols.add(message); }

    void on_message(char type, const itch::MessageHeader& header) {
        ++counts[static_cast<unsigned char>(type)];
        if (total == 0) {
            first = header.time;
        } else if (header.time < last) {
            ++out_of_order;
        }
        last = header.time;
        ++total;
    }
};

const char* describe(char type) {
    switch (type) {
        case 'S':
            return "system event";
        case 'R':
            return "stock directory";
        case 'H':
            return "trading action";
        case 'Y':
            return "short sale restriction";
        case 'L':
            return "market participant position";
        case 'V':
            return "circuit breaker levels";
        case 'W':
            return "circuit breaker status";
        case 'K':
            return "IPO quoting period";
        case 'J':
            return "auction collar";
        case 'h':
            return "operational halt";
        case 'A':
            return "add order";
        case 'F':
            return "add order, with participant";
        case 'E':
            return "execute";
        case 'C':
            return "execute, with price";
        case 'X':
            return "partial cancel";
        case 'D':
            return "delete";
        case 'U':
            return "replace";
        case 'P':
            return "trade (hidden order)";
        case 'Q':
            return "cross trade (auction)";
        case 'B':
            return "broken trade";
        case 'I':
            return "auction imbalance";
        case 'N':
            return "retail interest";
        default:
            return "unknown";
    }
}

const char* describe(itch::ParseStatus status) {
    switch (status) {
        case itch::ParseStatus::Complete:
            return "complete";
        case itch::ParseStatus::Truncated:
            return "TRUNCATED";
        case itch::ParseStatus::Malformed:
            return "MALFORMED";
    }
    return "unknown";
}

int run(const std::string& path, const std::string& symbol) {
    const itch::MappedFile file{path};
    const itch::Parser parser{file.bytes()};
    StatsHandler stats;
    itch::ParseResult result;

    const auto start = std::chrono::steady_clock::now();
    if (symbol.empty()) {
        result = parser.run(stats);
    } else {
        itch::SymbolFilter filter{symbol, stats};
        result = parser.run(filter);
        if (!filter.locate()) {
            std::fprintf(stderr, "Symbol %s is not in this file\n", symbol.c_str());
            return 1;
        }
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;

    for (std::size_t i = 0; i < stats.counts.size(); ++i) {
        if (stats.counts[i] != 0) {
            const char type = static_cast<char>(i);
            std::printf("%c  %-28s %12llu\n", type, describe(type),
                        static_cast<unsigned long long>(stats.counts[i]));
        }
    }
    std::printf("\nMessages counted  %llu\n", static_cast<unsigned long long>(stats.total));
    std::printf("Symbols           %zu\n", stats.symbols.size());
    std::printf("First message     %s\n", to_string(stats.first).c_str());
    std::printf("Last message      %s\n", to_string(stats.last).c_str());
    std::printf("Out of order      %llu\n", static_cast<unsigned long long>(stats.out_of_order));
    std::printf("Parse time        %.2f s (%.1f M messages/s)\n", elapsed.count(),
                static_cast<double>(result.messages) / elapsed.count() / 1e6);
    std::printf("Status            %s at byte %zu of %zu\n", describe(result.status), result.offset,
                file.bytes().size());
    return result.status == itch::ParseStatus::Complete ? 0 : 1;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes this signature.
int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "Usage: %s FILE [SYMBOL]\n", argv[0]);
        return 2;
    }
    try {
        return run(argv[1], argc == 3 ? argv[2] : "");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
        return 1;
    }
}
