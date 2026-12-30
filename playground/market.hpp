#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lobsim::playground {

// When the made-up market opens. The stock is called DEMO and starts at $50.
inline constexpr std::uint64_t kSecond = 1'000'000'000;
inline constexpr std::uint64_t kOpen = 34'200 * kSecond;  // 9:30

// A made-up market as ITCH bytes, for the parser to read like a real file. The same
// seed always gives the same bytes, on every machine.
//
// Orders arrive, leave and trade at random, first come first served. Behind them is a value
// that wanders and that only some traders know. When it has left the market price, they
// take the orders on the wrong side of it, and others cancel theirs. That is what makes
// prices move, and what makes some fills bad news for whoever was waiting.
[[nodiscard]] std::vector<std::byte> make_market(std::uint32_t seed, std::uint32_t minutes);

}  // namespace lobsim::playground
