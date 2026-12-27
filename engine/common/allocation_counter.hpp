#pragma once

#include <cstdint>

namespace lobsim {

// Heap allocations made by the whole program so far. Only for programs that link
// lobsim_allocation_counter, which replaces operator new for everything in them.
// Memory with an unusually large alignment isn't counted; this project uses none.
[[nodiscard]] std::uint64_t allocation_count() noexcept;

}  // namespace lobsim
