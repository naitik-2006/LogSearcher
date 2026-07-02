#pragma once

///        Searches a raw byte range (Chunk) for all occurrences of a pattern.
///        Uses Boyer-Moore as the default algorithm for O(n/m) average-case
///        performance, with a naive fallback for short patterns.

#include "logsearcher/core/result.hpp"

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

namespace logsearcher {

/// Available search algorithms.
enum class SearchAlgorithm {
    NAIVE,          ///< Linear scan — simple but O(n*m) worst case
    BOYER_MOORE,    ///< Bad-character rule — O(n/m) average, O(n*m) worst
};

/// Configuration for the search engine.
struct SearchConfig {
    SearchAlgorithm algorithm       = SearchAlgorithm::BOYER_MOORE;
    bool            case_sensitive  = true;
    size_t          max_matches     = 0;  ///< 0 = unlimited
};

class SearchEngine {
public:
    /// Construct a search engine for a given pattern.
    /// Pre-computes any lookup tables (e.g., Boyer-Moore bad-character table).
    explicit SearchEngine(std::string_view pattern, const SearchConfig& config = {});

    /// Search a chunk for all pattern occurrences.
    ///
    /// For each match found:
    ///   1. Walk backward from match position to find line start ('\n' or chunk start).
    ///   2. Walk forward to find line end ('\n' or chunk end).
    ///   3. Emit SearchMatch with:
    ///      - Absolute line number (chunk.preceding_newlines + local line count)
    ///      - Absolute byte offset (chunk.file_offset + local position)
    ///      - Column number within the line
    ///      - string_view of the entire line (zero-copy into mmap memory)
    ///
    /// @param chunk  The chunk to search.
    /// @returns      Vector of SearchMatch structs.
    [[nodiscard]] std::vector<SearchMatch> search(const Chunk& chunk) const;

    /// Get the pattern being searched for.
    [[nodiscard]] std::string_view pattern() const noexcept { return pattern_; }

private:
    /// Boyer-Moore bad-character shift table.
    /// For each possible byte value (0–255), stores how far we can shift
    /// the pattern on a mismatch.
    using BadCharTable = std::array<size_t, 256>;

    /// Build the bad-character table for Boyer-Moore.
    [[nodiscard]] static BadCharTable build_bad_char_table(std::string_view pattern);

    /// Naive linear search — used for patterns shorter than 4 bytes
    /// where Boyer-Moore overhead isn't worthwhile.
    [[nodiscard]] std::vector<size_t> search_naive(
        const char* data, size_t len) const;

    /// Boyer-Moore search using the bad-character heuristic.
    [[nodiscard]] std::vector<size_t> search_boyer_moore(
        const char* data, size_t len) const;

    /// Convert raw byte offsets into SearchMatch structs with line info.
    [[nodiscard]] std::vector<SearchMatch> build_matches(
        const Chunk& chunk,
        const std::vector<size_t>& match_positions) const;

    std::string     pattern_;
    SearchConfig    config_;
    BadCharTable    bad_char_table_;
};

} // namespace logsearcher
