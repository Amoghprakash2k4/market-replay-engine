#include "itch/mapped_file.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>
#include <utility>

namespace lobsim::itch {

MappedFile::MappedFile(const std::string& path) {
    const auto fail = [&path](int error) {
        throw std::system_error(error, std::generic_category(), path);
    };

    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        fail(errno);
    }
    struct stat info{};
    if (::fstat(fd, &info) != 0) {
        const int error = errno;
        ::close(fd);
        fail(error);
    }
    const auto size = static_cast<std::size_t>(info.st_size);
    if (size == 0) {
        ::close(fd);  // mmap rejects a zero length; an empty span is correct.
        return;
    }

    void* const address = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    const int error = errno;
    ::close(fd);  // The mapping keeps the file open by itself.
    if (address == MAP_FAILED) {
        fail(error);
    }
    // Only a hint to read ahead, so a failure doesn't matter.
    (void)::madvise(address, size, MADV_SEQUENTIAL);
    bytes_ = {static_cast<const std::byte*>(address), size};
}

MappedFile::~MappedFile() {
    if (!bytes_.empty()) {
        ::munmap(const_cast<std::byte*>(bytes_.data()), bytes_.size());
    }
}

MappedFile::MappedFile(MappedFile&& other) noexcept : bytes_(std::exchange(other.bytes_, {})) {}

}  // namespace lobsim::itch
