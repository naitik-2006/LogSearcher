#pragma once

#include "logsearcher/core/result.hpp"

#include <cstddef>
#include <vector>

namespace logsearcher {

/// Configuration for chunk splitting.
struct ChunkConfig {
    /// Target chunk size in bytes. The actual chunk size may be slightly
    /// larger because we scan forward to the next newline boundary.
    /// Default: 64 MB — a sweet spot between parallelism granularity
    /// and per-chunk overhead.
    size_t target_size = 2 * 1024 * 1024;

    /// Minimum chunk size. Files smaller than this are returned as a
    /// single chunk (no point spawning a thread for 4KB).
    size_t min_size = 4 * 1024;
};

class ChunkSplitter {
public:
    /// Split a memory region into chunks aligned to newline boundaries.
    ///
    /// Algorithm:
    ///   1. Start at offset 0.
    ///   2. Advance by target_size bytes.
    ///   3. Scan forward from that position to find the next '\n'.
    ///   4. Emit a Chunk from [offset, newline_pos + 1).
    ///   5. Repeat until the end of the region.
    ///
    /// The last chunk captures any remaining bytes (may be smaller than target).
    /// Each chunk also records how many newlines precede it, so the search
    /// engine can compute absolute line numbers.
    ///
    [[nodiscard]] static std::vector<Chunk> split(
        const char* data,
        size_t      total_len,
        const ChunkConfig& config = {}
    );

    /// Count the number of newline characters in a byte range.
    /// Used internally and exposed for testing.
    [[nodiscard]] static size_t count_newlines(const char* start, const char* end);
};

} // namespace logsearcher
