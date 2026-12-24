#include "common/timestamp.hpp"

namespace lobsim {

namespace {

std::string zero_padded(std::uint64_t value, std::size_t width) {
    std::string digits = std::to_string(value);
    if (digits.size() < width) {
        digits.insert(0, width - digits.size(), '0');
    }
    return digits;
}

}  // namespace

std::string to_string(Timestamp time) {
    constexpr std::uint64_t kNsPerSecond = 1'000'000'000;
    const std::uint64_t seconds = time.ns / kNsPerSecond;
    return zero_padded(seconds / 3600, 2) + ':' + zero_padded(seconds / 60 % 60, 2) + ':' +
           zero_padded(seconds % 60, 2) + '.' + zero_padded(time.ns % kNsPerSecond, 9);
}

}  // namespace lobsim
