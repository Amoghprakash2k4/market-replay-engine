#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <span>
#include <string>
#include <vector>

#include "itch/mapped_file.hpp"
#include "itch/reader.hpp"

namespace lobsim::itch {
namespace {

// Uses every decoded number. Without this the compiler would see that nobody
// reads the fields, delete the decoding, and the benchmark would time nothing.
struct ChecksumHandler : NullHandler {
    std::uint64_t sum = 0;

    void add(std::uint64_t value) { sum += value; }
    void add(Price price) { sum += static_cast<std::uint64_t>(price.raw); }

    void on_add(const AddOrder& m) {
        add(m.id);
        add(m.qty);
        add(m.price);
        add(static_cast<std::uint64_t>(m.side));
    }
    void on_execute(const ExecuteOrder& m) {
        add(m.id);
        add(m.qty);
        add(m.match_number);
    }
    void on_execute_with_price(const ExecuteOrderWithPrice& m) {
        add(m.id);
        add(m.qty);
        add(m.match_number);
        add(m.price);
    }
    void on_cancel(const CancelOrder& m) {
        add(m.id);
        add(m.cancelled_qty);
    }
    void on_delete(const DeleteOrder& m) { add(m.id); }
    void on_replace(const ReplaceOrder& m) {
        add(m.old_id);
        add(m.new_id);
        add(m.qty);
        add(m.price);
    }
    void on_trade(const NonCrossTrade& m) {
        add(m.id);
        add(m.qty);
        add(m.price);
        add(m.match_number);
    }
    void on_message(char /*type*/, const MessageHeader& header) {
        add(header.locate);
        add(header.time.ns);
    }
};

std::string data_path() {
    const char* const from_env = std::getenv("LOBSIM_ITCH_FILE");
    return from_env != nullptr ? from_env : "data/12302019.NASDAQ_ITCH50";
}

void report(benchmark::State& state, std::uint64_t messages, std::size_t bytes) {
    state.SetItemsProcessed(static_cast<std::int64_t>(messages));
    state.SetBytesProcessed(static_cast<std::int64_t>(bytes) * state.iterations());
}

// The whole day straight from the mapped file. If the file isn't in the page
// cache this mostly measures the disk, not the parser.
void BM_ParseFullDayFromDisk(benchmark::State& state) {
    try {
        const MappedFile file{data_path()};
        std::uint64_t messages = 0;
        for (auto _ : state) {
            ChecksumHandler handler;
            const ParseResult result = Parser{file.bytes()}.run(handler);
            benchmark::DoNotOptimize(handler.sum);
            if (result.status != ParseStatus::Complete) {
                state.SkipWithError("the file did not parse to the end");
                break;
            }
            messages += result.messages;
        }
        report(state, messages, file.bytes().size());
    } catch (const std::exception& error) {
        state.SkipWithError(error.what());
    }
}

// The whole day, timing only the parser. Each chunk is copied into memory with
// the clock stopped. Chunks are far bigger than the CPU caches, so the parser
// still reads from main memory, as it would in a real replay.
void BM_ParseFullDayInMemory(benchmark::State& state) {
    constexpr std::size_t kChunk = std::size_t{256} << 20U;
    try {
        const MappedFile file{data_path()};
        std::vector<std::byte> buffer(kChunk);
        std::uint64_t messages = 0;
        for (auto _ : state) {
            ChecksumHandler handler;
            std::chrono::duration<double> parsing{0};
            std::size_t offset = 0;
            while (offset < file.bytes().size()) {
                const auto source = file.bytes().subspan(offset);
                const std::size_t size = std::min(kChunk, source.size());
                std::memcpy(buffer.data(), source.data(), size);

                const auto start = std::chrono::steady_clock::now();
                const ParseResult result = Parser{std::span{buffer}.first(size)}.run(handler);
                parsing += std::chrono::steady_clock::now() - start;

                // A chunk normally ends mid-message; the next one starts there.
                const bool last = size == source.size();
                if (result.status == ParseStatus::Malformed || result.offset == 0 ||
                    (last && result.status != ParseStatus::Complete)) {
                    state.SkipWithError("the file did not parse to the end");
                    return;
                }
                offset += result.offset;
                messages += result.messages;
            }
            benchmark::DoNotOptimize(handler.sum);
            state.SetIterationTime(parsing.count());
        }
        report(state, messages, file.bytes().size());
    } catch (const std::exception& error) {
        state.SkipWithError(error.what());
    }
}

// Each run is one pass over the whole day; three runs, so the median is usable.
BENCHMARK(BM_ParseFullDayFromDisk)
    ->Iterations(1)
    ->Repetitions(3)
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ParseFullDayInMemory)
    ->Iterations(1)
    ->Repetitions(3)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace lobsim::itch
