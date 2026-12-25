#pragma once

#include <cstddef>
#include <span>
#include <string>

namespace lobsim::itch {

// A read-only memory-mapped file. The OS loads pages as they are touched, so an
// 8 GB file needs no 8 GB buffer and no copy from kernel to user memory.
class MappedFile {
public:
    // Throws std::system_error if the file can't be opened or mapped.
    explicit MappedFile(const std::string& path);
    ~MappedFile();

    MappedFile(MappedFile&& other) noexcept;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    MappedFile& operator=(MappedFile&&) = delete;

    // Valid only while this object is alive.
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return bytes_; }

private:
    std::span<const std::byte> bytes_;
};

}  // namespace lobsim::itch
