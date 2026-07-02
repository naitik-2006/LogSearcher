#pragma once

/// @file result.hpp
/// @brief Core data types used throughout the LogSearcher engine.
///        These are lightweight, zero-copy-friendly value types that flow
///        through the entire search pipeline.

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace logsearcher {

// ────────────────────────────────────────────────────────────────────────────
// Chunk: a contiguous byte range within a memory-mapped file.
// Points directly into the mmap'd region — zero copies.
// ────────────────────────────────────────────────────────────────────────────
struct Chunk {
    const char* data      = nullptr;  ///< Pointer into the mmap'd region
    size_t      length    = 0;        ///< Byte count of this chunk
    size_t      chunk_id  = 0;        ///< Monotonic ID for result ordering
    size_t      file_offset = 0;      ///< Byte offset of this chunk within the file

    /// Number of newlines preceding this chunk in the file.
    /// Used to compute absolute line numbers from chunk-relative ones.
    size_t      preceding_newlines = 0;
};

// ────────────────────────────────────────────────────────────────────────────
// SearchMatch: a single pattern occurrence within a chunk.
// The `line` field is a string_view into mmap memory — no allocation.
// ────────────────────────────────────────────────────────────────────────────
struct SearchMatch {
    size_t           line_number;   ///< 1-indexed line number within the file
    size_t           byte_offset;   ///< Absolute byte offset of the match in the file
    size_t           column;        ///< 1-indexed column within the line
    std::string_view line;          ///< The full line containing the match (view into mmap)
};

// ────────────────────────────────────────────────────────────────────────────
// ChunkResult: all matches found within a single chunk, plus metadata.
// ────────────────────────────────────────────────────────────────────────────
struct ChunkResult {
    size_t                     chunk_id;
    std::filesystem::path      filepath;
    std::vector<SearchMatch>   matches;
    size_t                     bytes_searched = 0;
    double                     search_time_us = 0.0;  ///< Microseconds to search this chunk
};

// ────────────────────────────────────────────────────────────────────────────
// FinalReport: aggregated results after all chunks across all files are done.
// ────────────────────────────────────────────────────────────────────────────
struct FinalReport {
    size_t total_matches     = 0;
    size_t total_files       = 0;
    size_t total_bytes       = 0;
    double total_time_ms     = 0.0;
    double throughput_gbps   = 0.0;

    /// All matches, sorted by file path → byte offset for deterministic output.
    std::vector<ChunkResult> chunk_results;
};

// ────────────────────────────────────────────────────────────────────────────
// ResultCollector: thread-safe aggregation of ChunkResults from workers.
// ────────────────────────────────────────────────────────────────────────────
class ResultCollector {
public:
    /// Called by worker threads after searching a chunk.
    /// Thread-safe: internally locks a mutex.
    void submit(ChunkResult&& result) {
        const size_t match_count = result.matches.size();
        const size_t bytes = result.bytes_searched;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            results_.push_back(std::move(result));
        }
        total_matches_.fetch_add(match_count, std::memory_order_relaxed);
        total_bytes_.fetch_add(bytes, std::memory_order_relaxed);
    }

    /// Called once after all work is complete.
    /// Sorts results for deterministic output and computes aggregate stats.
    [[nodiscard]] FinalReport finalize(double wall_time_ms) {
        FinalReport report;
        report.total_time_ms   = wall_time_ms;
        report.total_matches   = total_matches_.load(std::memory_order_relaxed);
        report.total_bytes     = total_bytes_.load(std::memory_order_relaxed);
        report.total_files     = count_unique_files();

        // Throughput: bytes → gigabytes, ms → seconds
        if (wall_time_ms > 0.0) {
            double gb = static_cast<double>(report.total_bytes) / (1024.0 * 1024.0 * 1024.0);
            double sec = wall_time_ms / 1000.0;
            report.throughput_gbps = gb / sec;
        }

        // Sort by filepath, then by chunk_id for deterministic ordering
        std::sort(results_.begin(), results_.end(),
            [](const ChunkResult& a, const ChunkResult& b) {
                if (a.filepath != b.filepath) return a.filepath < b.filepath;
                return a.chunk_id < b.chunk_id;
            });

        report.chunk_results = std::move(results_);
        return report;
    }

    /// Reset for re-use across benchmark iterations.
    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        results_.clear();
        total_matches_.store(0, std::memory_order_relaxed);
        total_bytes_.store(0, std::memory_order_relaxed);
    }

private:
    [[nodiscard]] size_t count_unique_files() const {
        std::vector<std::filesystem::path> paths;
        paths.reserve(results_.size());
        for (const auto& r : results_) {
            paths.push_back(r.filepath);
        }
        std::sort(paths.begin(), paths.end());
        auto last = std::unique(paths.begin(), paths.end());
        return static_cast<size_t>(std::distance(paths.begin(), last));
    }

    std::mutex                  mutex_;
    std::vector<ChunkResult>    results_;
    std::atomic<size_t>         total_matches_{0};
    std::atomic<size_t>         total_bytes_{0};
};

} // namespace logsearcher
