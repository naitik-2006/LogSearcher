
#include "logsearcher/core/search_engine.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>

namespace logsearcher {

SearchEngine::SearchEngine(std::string_view pattern, const SearchConfig& config)
    : pattern_(pattern)
    , config_(config)
    , bad_char_table_{}
{
    if (pattern_.empty()) {
        throw std::invalid_argument("Search pattern cannot be empty");
    }

    // For case-insensitive search, store the pattern in lowercase
    if (!config_.case_sensitive) {
        std::transform(pattern_.begin(), pattern_.end(), pattern_.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }

    // Pre-compute the Boyer-Moore bad character table
    if (config_.algorithm == SearchAlgorithm::BOYER_MOORE) {
        bad_char_table_ = build_bad_char_table(pattern_);
    }
}

// ── Build bad-character table ──────────────────────────────────────────────
SearchEngine::BadCharTable SearchEngine::build_bad_char_table(std::string_view pat) {
    BadCharTable table;

    // Default shift: if a character isn't in the pattern, we can shift
    // the entire pattern length past it.
    table.fill(pat.size());

    // For each character in the pattern (except the last), record how far
    // from the end it appears. This tells us the minimum safe shift.
    for (size_t i = 0; i < pat.size() - 1; ++i) {
        auto idx = static_cast<unsigned char>(pat[i]);
        table[idx] = pat.size() - 1 - i;
    }

    return table;
}

std::vector<size_t> SearchEngine::search_naive(
    const char* data, size_t len) const
{
    std::vector<size_t> positions;
    size_t pat_len = pattern_.size();

    if (len < pat_len) return positions;

    size_t limit = len - pat_len;

    if (config_.case_sensitive) {
        for (size_t i = 0; i <= limit; ++i) {
            if (std::memcmp(data + i, pattern_.data(), pat_len) == 0) {
                positions.push_back(i);
                if (config_.max_matches > 0 && positions.size() >= config_.max_matches) {
                    break;
                }
            }
        }
    } else {
        // Case-insensitive: compare lowercased bytes
        for (size_t i = 0; i <= limit; ++i) {
            bool match = true;
            for (size_t j = 0; j < pat_len; ++j) {
                if (std::tolower(static_cast<unsigned char>(data[i + j])) !=
                    static_cast<unsigned char>(pattern_[j])) {
                    match = false;
                    break;
                }
            }
            if (match) {
                positions.push_back(i);
                if (config_.max_matches > 0 && positions.size() >= config_.max_matches) {
                    break;
                }
            }
        }
    }

    return positions;
}

std::vector<size_t> SearchEngine::search_boyer_moore(
    const char* data, size_t len) const
{
    std::vector<size_t> positions;
    size_t pat_len = pattern_.size();

    if (len < pat_len) return positions;

    // i = index in text aligned with the END of the pattern
    size_t i = pat_len - 1;

    while (i < len) {
        // Compare pattern right-to-left against text
        size_t j = pat_len - 1;
        size_t k = i;

        if (config_.case_sensitive) {
            while (data[k] == pattern_[j]) {
                if (j == 0) {
                    // Full match found at position k
                    positions.push_back(k);
                    if (config_.max_matches > 0 &&
                        positions.size() >= config_.max_matches) {
                        return positions;
                    }
                    break;
                }
                --k;
                --j;
            }
        } else {
            while (std::tolower(static_cast<unsigned char>(data[k])) ==
                   static_cast<unsigned char>(pattern_[j])) {
                if (j == 0) {
                    positions.push_back(k);
                    if (config_.max_matches > 0 &&
                        positions.size() >= config_.max_matches) {
                        return positions;
                    }
                    break;
                }
                --k;
                --j;
            }
        }

        // Shift using bad-character table
        unsigned char bad_char = config_.case_sensitive
            ? static_cast<unsigned char>(data[i])
            : static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(data[i])));

        size_t shift = bad_char_table_[bad_char];

        // Ensure we always advance by at least 1
        i += std::max(shift, static_cast<size_t>(1));
    }

    return positions;
}

std::vector<SearchMatch> SearchEngine::build_matches(
    const Chunk& chunk,
    const std::vector<size_t>& match_positions) const
{
    std::vector<SearchMatch> matches;
    matches.reserve(match_positions.size());
    // State for O(N) line counting across all matches in the chunk
    size_t current_local_lines = 0;
    const char* scan_start = chunk.data;

    for (size_t pos : match_positions) {
        SearchMatch m;

        // ── Find line boundaries ──
        // Walk backward to find start of line (or chunk start)
        const char* line_start = chunk.data + pos;
        while (line_start > chunk.data && *(line_start - 1) != '\n') {
            --line_start;
        }

        // Walk forward to find end of line (or chunk end)
        const char* chunk_end = chunk.data + chunk.length;
        const char* line_end = chunk.data + pos;
        if (const void* nl = std::memchr(line_end, '\n', static_cast<size_t>(chunk_end - line_end))) {
            line_end = static_cast<const char*>(nl);
        } else {
            line_end = chunk_end;
        }

        // ── Compute line number ──
        // Continue counting newlines from where we left off (O(N) instead of O(K*N))
        const char* match_ptr = chunk.data + pos;
        while (scan_start < match_ptr) {
            const void* nl = std::memchr(scan_start, '\n',
                static_cast<size_t>(match_ptr - scan_start));
            if (nl == nullptr) {
                scan_start = match_ptr;
                break;
            }
            ++current_local_lines;
            scan_start = static_cast<const char*>(nl) + 1;
        }

        // 1-indexed absolute line number
        m.line_number = chunk.preceding_newlines + current_local_lines + 1;

        // Absolute byte offset in the original file
        m.byte_offset = chunk.file_offset + pos;

        // 1-indexed column within the line
        m.column = static_cast<size_t>(chunk.data + pos - line_start) + 1;

        // Zero-copy view of the full line
        size_t line_len = static_cast<size_t>(line_end - line_start);
        m.line = std::string_view(line_start, line_len);

        matches.push_back(m);
    }

    return matches;
}

std::vector<SearchMatch> SearchEngine::search(const Chunk& chunk) const {
    if (chunk.data == nullptr || chunk.length == 0) {
        return {};
    }

    // Choose algorithm
    std::vector<size_t> positions;
    if (config_.algorithm == SearchAlgorithm::NAIVE || pattern_.size() < 4) {
        positions = search_naive(chunk.data, chunk.length);
    } else {
        positions = search_boyer_moore(chunk.data, chunk.length);
    }

    if (positions.empty()) {
        return {};
    }

    return build_matches(chunk, positions);
}

} // namespace logsearcher
