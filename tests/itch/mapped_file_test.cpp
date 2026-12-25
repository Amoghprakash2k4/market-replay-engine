#include "itch/mapped_file.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

namespace lobsim::itch {
namespace {

class MappedFileTest : public testing::Test {
protected:
    // ctest runs each test as its own process, possibly at the same time, so
    // each needs its own file name.
    void SetUp() override {
        path_ = testing::TempDir() + "lobsim_" +
                testing::UnitTest::GetInstance()->current_test_info()->name();
    }
    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }
    void write(const std::string& text) const { std::ofstream{path_, std::ios::binary} << text; }

    std::string path_;
};

TEST_F(MappedFileTest, ExposesTheExactContents) {
    write("abc");
    const MappedFile file{path_};
    ASSERT_EQ(file.bytes().size(), 3U);
    EXPECT_EQ(file.bytes()[0], std::byte{'a'});
    EXPECT_EQ(file.bytes()[2], std::byte{'c'});
}

TEST_F(MappedFileTest, EmptyFileGivesEmptySpan) {
    write("");
    EXPECT_TRUE(MappedFile{path_}.bytes().empty());
}

TEST_F(MappedFileTest, MissingFileThrows) {
    EXPECT_THROW(MappedFile{path_}, std::system_error);
}

TEST_F(MappedFileTest, MoveTransfersOwnership) {
    write("abc");
    MappedFile first{path_};
    const MappedFile second{std::move(first)};
    EXPECT_EQ(second.bytes().size(), 3U);
    EXPECT_EQ(second.bytes()[1], std::byte{'b'});
}

}  // namespace
}  // namespace lobsim::itch
