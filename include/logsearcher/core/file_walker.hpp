#pragma once

/// @brief Recursive directory traversal with filtering.
///        Walks a directory tree and returns files matching extension,
///        size, and binary-detection filters. Files are sorted largest-first
///        for better thread pool load balancing.

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace logsearcher {

/// Configuration for directory walking.
struct WalkOptions {
    /// File extensions to include (e.g., ".log", ".txt").
    /// Empty = include all files.
    std::vector<std::string> extensions = {};

    /// Minimum file size in bytes. Files smaller than this are skipped.
    size_t min_file_size = 0;

    /// Maximum file size in bytes. 0 = no limit.
    size_t max_file_size = 0;

    /// If true, skip files that appear to be binary
    /// (contain null bytes in the first 512 bytes).
    bool skip_binary = true;

    /// If true, follow symbolic links during traversal.
    bool follow_symlinks = false;

    /// Maximum directory depth. 0 = unlimited.
    size_t max_depth = 0;
};

class FileWalker {
public:
    /// Walk a path and return matching files.
    ///
    /// If `root` is a regular file, returns it directly (if it passes filters).
    /// If `root` is a directory, recursively traverses and filters.
    ///
    /// Results are sorted by file size in **descending** order.
    /// Rationale: handing the largest files to the thread pool first produces
    /// better load balancing — small files fill in the gaps at the end.
    ///
    /// @param root  Path to a file or directory.
    /// @param opts  Filtering options.
    /// @returns     Vector of file paths, sorted largest-first.
    [[nodiscard]] static std::vector<std::filesystem::path> walk(
        const std::filesystem::path& root,
        const WalkOptions& opts = {}
    );

    /// Quick check: does a file appear to be binary?
    /// Reads the first `sample_size` bytes and looks for null bytes.
    [[nodiscard]] static bool is_binary_file(
        const std::filesystem::path& filepath,
        size_t sample_size = 512
    );
};

} // namespace logsearcher
