// Times the order book alone: no validation, no disk, no parsing in the
// per-message numbers. `replay` is the tool that proves the book is right.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "book/books.hpp"
#include "itch/mapped_file.hpp"
#include "itch/reader.hpp"

namespace {

using namespace lobsim;
using Clock = std::chrono::steady_clock;

std::atomic<std::uint64_t> allocations{0};

}  // namespace

// Count every heap allocation in the program, to show when the book makes none.
void* operator new(std::size_t size) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* const memory = std::malloc(size); memory != nullptr) {
        return memory;
    }
    throw std::bad_alloc{};
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t /*size*/) noexcept {
    std::free(memory);
}

namespace {

// How many messages took each number of nanoseconds. Allocated up front, so
// recording a sample costs one increment.
class Histogram {
public:
    Histogram() : counts_(kBuckets) {}

    void record(std::uint64_t ns) {
        ++counts_[std::min<std::uint64_t>(ns, kBuckets - 1)];
        max_ = std::max(max_, ns);
        sum_ += ns;
        ++total_;
    }
    [[nodiscard]] std::uint64_t percentile(double fraction) const {
        const auto rank = static_cast<std::uint64_t>(fraction * static_cast<double>(total_));
        std::uint64_t seen = 0;
        for (std::size_t ns = 0; ns < kBuckets; ++ns) {
            seen += counts_[ns];
            if (seen > rank) {
                return ns;
            }
        }
        return max_;
    }
    [[nodiscard]] std::uint64_t max() const { return max_; }
    [[nodiscard]] double mean() const {
        return static_cast<double>(sum_) / static_cast<double>(std::max<std::uint64_t>(total_, 1));
    }

private:
    static constexpr std::size_t kBuckets = 1'000'000;  // Up to 1 ms.
    std::vector<std::uint64_t> counts_;
    std::uint64_t max_ = 0;
    std::uint64_t sum_ = 0;
    std::uint64_t total_ = 0;
};

// Applies every message to its book. With kTimed, also times each one.
template <typename Books, bool kTimed>
class Apply : public itch::NullHandler {
public:
    void on_add(const itch::AddOrder& m) {
        measure([&] { return books_.at(m.header.locate).add(m.id, m.side, m.price, m.qty); });
    }
    void on_execute(const itch::ExecuteOrder& m) {
        measure([&] { return books_.at(m.header.locate).execute(m.id, m.qty); });
    }
    void on_execute_with_price(const itch::ExecuteOrderWithPrice& m) {
        measure([&] { return books_.at(m.header.locate).execute(m.id, m.qty); });
    }
    void on_cancel(const itch::CancelOrder& m) {
        measure([&] { return books_.at(m.header.locate).cancel(m.id, m.cancelled_qty); });
    }
    void on_delete(const itch::DeleteOrder& m) {
        measure([&] { return books_.at(m.header.locate).remove(m.id); });
    }
    void on_replace(const itch::ReplaceOrder& m) {
        measure(
            [&] { return books_.at(m.header.locate).replace(m.old_id, m.new_id, m.price, m.qty); });
    }

    // Creating each book when its stock is announced, hours before the open,
    // keeps that allocation away from the first order.
    void on_stock_directory(const itch::StockDirectory& m) { books_.at(m.header.locate); }

    std::uint64_t refused = 0;
    Histogram latency;

private:
    template <typename Operation>
    void measure(Operation operation) {
        if constexpr (kTimed) {
            const auto start = Clock::now();
            const book::BookResult result = operation();
            const auto elapsed = Clock::now() - start;
            latency.record(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()));
            refused += result != book::BookResult::Ok ? 1U : 0U;
        } else {
            refused += operation() != book::BookResult::Ok ? 1U : 0U;
        }
    }

    Books books_{book::kFullDay};
};

template <typename Books, bool kTimed>
int run(const std::string& path, std::size_t limit) {
    constexpr std::size_t kChunk = std::size_t{256} << 20U;
    const itch::MappedFile file{path};
    const auto data = file.bytes().first(std::min(limit, file.bytes().size()));
    std::vector<std::byte> buffer(kChunk);
    const auto handler = std::make_unique<Apply<Books, kTimed>>();

    std::chrono::duration<double> elapsed{0};
    std::uint64_t messages = 0;
    std::uint64_t late_allocations = 0;
    std::size_t offset = 0;
    while (offset < data.size()) {
        // Copy with the clock stopped, so the disk is never timed.
        const std::size_t size = std::min(kChunk, data.size() - offset);
        std::memcpy(buffer.data(), data.data() + offset, size);
        const std::uint64_t allocations_before = allocations.load();
        const auto start = Clock::now();
        const itch::ParseResult result =
            itch::Parser{std::span<const std::byte>{buffer}.first(size)}.run(*handler);
        elapsed += Clock::now() - start;
        if (offset > 0) {  // The first chunk, up to just after the open, is the warm-up.
            late_allocations += allocations.load() - allocations_before;
        }
        messages += result.messages;
        if (result.status == itch::ParseStatus::Malformed || result.offset == 0) {
            std::fprintf(stderr, "Bad data near byte %zu\n", offset + result.offset);
            return 1;
        }
        if (offset + size == data.size()) {
            break;  // A limit normally cuts the last message short.
        }
        offset += result.offset;
    }

    std::printf("messages %llu  refused %llu  allocations after warm-up %llu\n",
                static_cast<unsigned long long>(messages),
                static_cast<unsigned long long>(handler->refused),
                static_cast<unsigned long long>(late_allocations));
    if constexpr (kTimed) {
        const Histogram& h = handler->latency;
        std::printf("ns per message: mean %.0f  p50 %llu  p99 %llu  p99.9 %llu  max %llu\n",
                    h.mean(), static_cast<unsigned long long>(h.percentile(0.5)),
                    static_cast<unsigned long long>(h.percentile(0.99)),
                    static_cast<unsigned long long>(h.percentile(0.999)),
                    static_cast<unsigned long long>(h.max()));
    } else {
        std::printf("%.2f s  %.2f M messages/s\n", elapsed.count(),
                    static_cast<double>(messages) / elapsed.count() / 1e6);
    }
    return handler->refused == 0 ? 0 : 1;
}

template <typename Books>
int choose(const std::string& path, bool timed, std::size_t limit) {
    return timed ? run<Books, true>(path, limit) : run<Books, false>(path, limit);
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes this signature.
int main(int argc, char** argv) {
    if (argc < 4 || argc > 5) {
        std::fprintf(stderr, "Usage: %s FILE map|fast throughput|latency [MEGABYTES]\n", argv[0]);
        return 2;
    }
    try {
        const std::string_view book = argv[2];
        const bool timed = std::string_view{argv[3]} == "latency";
        const std::size_t limit =
            argc == 5 ? std::stoull(argv[4]) << 20U : static_cast<std::size_t>(-1);
        if (book == "map") {
            return choose<book::MapBooks>(argv[1], timed, limit);
        }
        if (book == "fast") {
            return choose<book::FastBooks>(argv[1], timed, limit);
        }
        std::fprintf(stderr, "Unknown book %s\n", argv[2]);
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
        return 1;
    }
}
