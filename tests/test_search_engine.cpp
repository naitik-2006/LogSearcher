/// @file test_search_engine.cpp
/// @brief Unit tests for the Boyer-Moore search engine.

#include "logsearcher/core/search_engine.hpp"

#include <gtest/gtest.h>
#include <string>

using namespace logsearcher;

// ── Helper: create a chunk from a string ───────────────────────────────────
Chunk make_chunk(const std::string& text, size_t preceding_newlines = 0) {
    Chunk c;
    c.data               = text.data();
    c.length             = text.size();
    c.chunk_id           = 0;
    c.file_offset        = 0;
    c.preceding_newlines = preceding_newlines;
    return c;
}

// ── Basic matching ─────────────────────────────────────────────────────────
TEST(SearchEngine, FindsSingleMatch) {
    std::string text = "2024-01-15 ERROR: Connection timeout\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches[0].line_number, 1u);
    EXPECT_EQ(matches[0].column, 12u);
    EXPECT_NE(matches[0].line.find("ERROR"), std::string_view::npos);
}

TEST(SearchEngine, FindsMultipleMatchesOnDifferentLines) {
    std::string text =
        "line 1 ERROR first\n"
        "line 2 OK\n"
        "line 3 ERROR second\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 2u);
    EXPECT_EQ(matches[0].line_number, 1u);
    EXPECT_EQ(matches[1].line_number, 3u);
}

TEST(SearchEngine, FindsMultipleMatchesOnSameLine) {
    std::string text = "ERROR and ERROR again\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 2u);
    EXPECT_EQ(matches[0].column, 1u);
    EXPECT_EQ(matches[1].column, 11u);
}

TEST(SearchEngine, NoMatchReturnsEmpty) {
    std::string text = "Everything is fine\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    EXPECT_TRUE(matches.empty());
}

TEST(SearchEngine, EmptyChunkReturnsEmpty) {
    Chunk empty_chunk{};
    SearchEngine engine("test");
    auto matches = engine.search(empty_chunk);
    EXPECT_TRUE(matches.empty());
}

// ── Case sensitivity ───────────────────────────────────────────────────────
TEST(SearchEngine, CaseSensitiveByDefault) {
    std::string text = "error Error ERROR\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
}

TEST(SearchEngine, CaseInsensitiveSearch) {
    std::string text = "error Error ERROR\n";
    auto chunk = make_chunk(text);

    SearchConfig cfg;
    cfg.case_sensitive = false;
    SearchEngine engine("error", cfg);
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 3u);
}

// ── Algorithm selection ────────────────────────────────────────────────────
TEST(SearchEngine, NaiveAlgorithmWorks) {
    std::string text = "find the needle in the haystack\n";
    auto chunk = make_chunk(text);

    SearchConfig cfg;
    cfg.algorithm = SearchAlgorithm::NAIVE;
    SearchEngine engine("needle", cfg);
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
}

// ── Line number computation with preceding newlines ────────────────────────
TEST(SearchEngine, PrecedingNewlinesAffectLineNumber) {
    std::string text = "match here\n";
    auto chunk = make_chunk(text, 100);  // 100 lines before this chunk

    SearchEngine engine("match");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches[0].line_number, 101u);  // 100 preceding + 1
}

// ── Max matches limit ──────────────────────────────────────────────────────
TEST(SearchEngine, MaxMatchesLimit) {
    std::string text =
        "ERROR 1\nERROR 2\nERROR 3\nERROR 4\nERROR 5\n";
    auto chunk = make_chunk(text);

    SearchConfig cfg;
    cfg.max_matches = 3;
    SearchEngine engine("ERROR", cfg);
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 3u);
}

// ── Edge cases ─────────────────────────────────────────────────────────────
TEST(SearchEngine, PatternAtStartOfChunk) {
    std::string text = "ERROR at the beginning\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches[0].column, 1u);
}

TEST(SearchEngine, PatternAtEndOfLine) {
    std::string text = "ends with ERROR\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("ERROR");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
}

TEST(SearchEngine, SingleCharPattern) {
    std::string text = "aXbXc\n";
    auto chunk = make_chunk(text);

    SearchEngine engine("X");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 2u);
}

// ── Boyer-Moore specific: bad character rule ───────────────────────────────
TEST(SearchEngine, BoyerMooreSkipsEfficiently) {
    // A long text with the pattern at the very end.
    // Boyer-Moore should skip most of the text.
    std::string text(10000, 'a');
    text += "NEEDLE";
    text += '\n';
    auto chunk = make_chunk(text);

    SearchEngine engine("NEEDLE");
    auto matches = engine.search(chunk);

    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches[0].byte_offset, 10000u);
}
