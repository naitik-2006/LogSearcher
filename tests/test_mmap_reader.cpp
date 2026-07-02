/// @file test_mmap_reader.cpp
/// @brief Unit tests for the MMapReader.

#include "logsearcher/core/mmap_reader.hpp"

#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace logsearcher;

class MMapReaderTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Create a temporary test file
        test_dir_ = fs::temp_directory_path() / "logsearcher_test";
        fs::create_directories(test_dir_);

        test_file_ = test_dir_ / "test_data.txt";
        std::ofstream ofs(test_file_, std::ios::binary);
        test_content_ = "Line 1: Hello World\nLine 2: Testing mmap\nLine 3: End\n";
        ofs << test_content_;
        ofs.close();
    }

    void TearDown() override {
        fs::remove_all(test_dir_);
    }

    fs::path    test_dir_;
    fs::path    test_file_;
    std::string test_content_;
};

TEST_F(MMapReaderTest, OpensAndMapsFile) {
    auto reader = MMapReader::open(test_file_);

    EXPECT_TRUE(reader.is_open());
    EXPECT_EQ(reader.size(), test_content_.size());
    EXPECT_NE(reader.data(), nullptr);
}

TEST_F(MMapReaderTest, DataMatchesFileContents) {
    auto reader = MMapReader::open(test_file_);

    std::string_view mapped(reader.data(), reader.size());
    EXPECT_EQ(mapped, test_content_);
}

TEST_F(MMapReaderTest, ThrowsOnNonexistentFile) {
    EXPECT_THROW(
        MMapReader::open(test_dir_ / "nonexistent.txt"),
        std::runtime_error
    );
}

TEST_F(MMapReaderTest, HandlesEmptyFile) {
    auto empty_file = test_dir_ / "empty.txt";
    std::ofstream(empty_file).close();

    auto reader = MMapReader::open(empty_file);

    EXPECT_EQ(reader.size(), 0u);
    // data() may be nullptr for empty files — that's fine
}

TEST_F(MMapReaderTest, MoveConstructorTransfersOwnership) {
    auto reader1 = MMapReader::open(test_file_);
    const char* original_data = reader1.data();
    size_t original_size = reader1.size();

    MMapReader reader2(std::move(reader1));

    EXPECT_FALSE(reader1.is_open());
    EXPECT_TRUE(reader2.is_open());
    EXPECT_EQ(reader2.data(), original_data);
    EXPECT_EQ(reader2.size(), original_size);
}

TEST_F(MMapReaderTest, MoveAssignmentTransfersOwnership) {
    auto reader1 = MMapReader::open(test_file_);

    MMapReader reader2;
    reader2 = std::move(reader1);

    EXPECT_FALSE(reader1.is_open());
    EXPECT_TRUE(reader2.is_open());
}

TEST_F(MMapReaderTest, CloseReleasesMapping) {
    auto reader = MMapReader::open(test_file_);
    EXPECT_TRUE(reader.is_open());

    reader.close();
    EXPECT_FALSE(reader.is_open());
    EXPECT_EQ(reader.data(), nullptr);
    EXPECT_EQ(reader.size(), 0u);
}

TEST_F(MMapReaderTest, AdviseDoesNotCrash) {
    auto reader = MMapReader::open(test_file_);

    // These should not throw or crash — they're just hints
    EXPECT_NO_THROW(reader.advise(MMapAdvice::SEQUENTIAL));
    EXPECT_NO_THROW(reader.advise(MMapAdvice::WILLNEED));
    EXPECT_NO_THROW(reader.advise(MMapAdvice::RANDOM));
    EXPECT_NO_THROW(reader.advise(MMapAdvice::NORMAL));
}

TEST_F(MMapReaderTest, FilepathIsPreserved) {
    auto reader = MMapReader::open(test_file_);
    EXPECT_EQ(reader.filepath(), test_file_);
}
