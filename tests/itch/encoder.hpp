#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace lobsim::itch {

// Builds ITCH bytes field by field. Shares no code or offsets with the decoder,
// so a wrong offset in either one makes a test fail.
class Encoder {
public:
    Encoder& begin(char type, std::uint16_t locate, std::uint16_t tracking, std::uint64_t ns) {
        finish();
        start_ = bytes_.size();
        open_ = true;
        return u16(0).chr(type).u16(locate).u16(tracking).uint(ns, 6);
    }
    Encoder& chr(char c) { return uint(static_cast<unsigned char>(c), 1); }
    Encoder& u16(std::uint64_t v) { return uint(v, 2); }
    Encoder& u32(std::uint64_t v) { return uint(v, 4); }
    Encoder& u64(std::uint64_t v) { return uint(v, 8); }
    Encoder& text(std::string_view s, std::size_t width) {
        for (std::size_t i = 0; i < width; ++i) {
            chr(i < s.size() ? s[i] : ' ');
        }
        return *this;
    }

    std::vector<std::byte> take() {
        finish();
        return bytes_;
    }

private:
    Encoder& uint(std::uint64_t value, unsigned width) {
        for (unsigned i = width; i-- > 0;) {
            bytes_.push_back(static_cast<std::byte>((value >> (8U * i)) & 0xFFU));
        }
        return *this;
    }
    // The length is only known once every field has been written.
    void finish() {
        if (open_) {
            const std::size_t length = bytes_.size() - start_ - 2;
            bytes_[start_] = static_cast<std::byte>(length >> 8U);
            bytes_[start_ + 1] = static_cast<std::byte>(length & 0xFFU);
            open_ = false;
        }
    }

    std::vector<std::byte> bytes_;
    std::size_t start_ = 0;
    bool open_ = false;
};

}  // namespace lobsim::itch
