// Its own file, never inlined into callers: GCC otherwise sees our free() next to
// someone's new and reports a mismatch that isn't there.
#include "common/allocation_counter.hpp"

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace {
std::atomic<std::uint64_t> allocations{0};
}  // namespace

std::uint64_t lobsim::allocation_count() noexcept {
    return allocations.load(std::memory_order_relaxed);
}

// The nothrow version must be replaced too. AddressSanitizer brings its own, and
// memory from that can't be released by the operator delete below.
void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    allocations.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(size);
}
void* operator new(std::size_t size) {
    if (void* const memory = operator new(size, std::nothrow); memory != nullptr) {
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
