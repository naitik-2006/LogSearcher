/// @file test_chunk_splitter.cpp
/// @brief Unit tests for the ChunkSplitter.

#include "logsearcher/core/chunk_splitter.hpp"

#include <gtest/gtest.h>
#include <numeric>
#include <string>

using namespace logsearcher;

TEST(ChunkSplitter, EmptyInputReturnsNoChunks) {
    auto chunks = ChunkSplitter::split(nullptr, 0);
    EXPECT_TRUE(chunks.empty());
}

TEST(ChunkSplitter, SmallFileReturnsSingleChunk) {
    std::string text = "line 1\nline 2\nline 3\n";
    auto chunks = ChunkSplitter::split(text.data(), text.size());

    ASSERT_EQ(chunks.size(), 1u);
    EXPECT_EQ(chunks[0].length, text.size());
    EXPECT_EQ(chunks[0].file_offset, 0u);
    EXPECT_EQ(chunks[0].preceding_newlines, 0u);
}

TEST(ChunkSplitter, SplitsOnNewlineBoundaries) {
    // Create text larger than a small target size
    std::string text;
    for (int i = 0; i < 100; ++i) {
        text += "line " + std::to_string(i) + " with some padding data\n";
    }

    ChunkConfig config;
    config.target_size = 200;  // Small target to force multiple chunks
    config.min_size    = 10;

    auto chunks = ChunkSplitter::split(text.data(), text.size(), config);

    ASSERT_GT(chunks.size(), 1u);

    // Verify all chunks end on newline boundaries (except possibly the last)
    for (size_t i = 0; i < chunks.size() - 1; ++i) {
        const char* chunk_end = chunks[i].data + chunks[i].length - 1;
        EXPECT_EQ(*chunk_end, '\n')
            << "Chunk " << i << " does not end on a newline boundary";
    }

    // Verify chunks cover the entire file (no gaps, no overlaps)
    size_t total = 0;
    for (const auto& c : chunks) {
        total += c.length;
    }
    EXPECT_EQ(total, text.size());

    // Verify chunk IDs are sequential
    for (size_t i = 0; i < chunks.size(); ++i) {
        EXPECT_EQ(chunks[i].chunk_id, i);
    }

    // Verify file offsets are contiguous
    size_t expected_offset = 0;
    for (const auto& c : chunks) {
        EXPECT_EQ(c.file_offset, expected_offset);
        expected_offset += c.length;
    }
}

TEST(ChunkSplitter, PrecedingNewlinesAreCorrect) {
    std::string text = "A\nB\nC\nD\nE\n";

    ChunkConfig config;
    config.target_size = 3;  // Force splits after ~3 bytes
    config.min_size    = 1;

    auto chunks = ChunkSplitter::split(text.data(), text.size(), config);

    // First chunk should have 0 preceding newlines
    EXPECT_EQ(chunks[0].preceding_newlines, 0u);

    // Each subsequent chunk's preceding_newlines should equal the total
    // newlines in all prior chunks
    size_t running_count = 0;
    for (size_t i = 0; i < chunks.size(); ++i) {
        EXPECT_EQ(chunks[i].preceding_newlines, running_count)
            << "Mismatch at chunk " << i;
        running_count += ChunkSplitter::count_newlines(
            chunks[i].data, chunks[i].data + chunks[i].length);
    }
}

TEST(ChunkSplitter, CountNewlinesWorks) {
    std::string text = "a\nb\nc\nd\n";
    size_t count = ChunkSplitter::count_newlines(text.data(),
                                                  text.data() + text.size());
    EXPECT_EQ(count, 4u);
}

TEST(ChunkSplitter, CountNewlinesEmptyRange) {
    std::string text = "no newlines";
    size_t count = ChunkSplitter::count_newlines(text.data(),
                                                  text.data() + text.size());
    EXPECT_EQ(count, 0u);
}
