/// @file file_walker.cpp
/// @brief Recursive directory traversal with filtering and size-based sorting.

#include "logsearcher/core/file_walker.hpp"

#include <algorithm>
#include <fstream>

#include <utility>

namespace logsearcher {

std::vector<std::filesystem::path> FileWalker::walk(
    const std::filesystem::path& root,
    const WalkOptions& opts)
{
    namespace fs = std::filesystem;

    std::vector<std::pair<fs::path, uintmax_t>> files_with_sizes;

    // If root is a single file, check it directly
    if (fs::is_regular_file(root)) {
        auto file_size = fs::file_size(root);

        if (opts.min_file_size > 0 && file_size < opts.min_file_size) {
            return {};
        }
        if (opts.max_file_size > 0 && file_size > opts.max_file_size) {
            return {};
        }
        if (opts.skip_binary && is_binary_file(root)) {
            return {};
        }
        if (!opts.extensions.empty()) {
            std::string ext = root.extension().string();
            bool found = false;
            for (const auto& e : opts.extensions) {
                if (ext == e) { found = true; break; }
            }
            if (!found) return {};
        }

        return { root };
    }

    // Directory traversal
    if (!fs::is_directory(root)) {
        return {};
    }

    // Configure directory iterator options
    auto dir_opts = fs::directory_options::skip_permission_denied;
    if (opts.follow_symlinks) {
        dir_opts |= fs::directory_options::follow_directory_symlink;
    }

    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, dir_opts, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec) {
            ec.clear();
            continue;  // Skip entries we can't access
        }

        const auto& entry = *it;

        // Enforce max depth
        if (opts.max_depth > 0 &&
            static_cast<size_t>(it.depth()) > opts.max_depth) {
            it.disable_recursion_pending();
            continue;
        }

        // Only process regular files
        if (!entry.is_regular_file(ec) || ec) {
            ec.clear();
            continue;
        }

        const auto& path = entry.path();

        // Extension filter
        if (!opts.extensions.empty()) {
            std::string ext = path.extension().string();
            bool found = false;
            for (const auto& e : opts.extensions) {
                if (ext == e) { found = true; break; }
            }
            if (!found) continue;
        }

        // Size filter
        auto file_size = entry.file_size(ec);
        if (ec) { ec.clear(); continue; }

        if (opts.min_file_size > 0 && file_size < opts.min_file_size) {
            continue;
        }
        if (opts.max_file_size > 0 && file_size > opts.max_file_size) {
            continue;
        }

        // Binary detection
        if (opts.skip_binary && is_binary_file(path)) {
            continue;
        }

        files_with_sizes.emplace_back(path, file_size);
    }

    // Sort by file size DESCENDING — largest files first for load balancing.
    // When threads grab work from the pool, handing out big files first
    // means the small files fill in the scheduling gaps at the end,
    // reducing tail latency.
    std::sort(files_with_sizes.begin(), files_with_sizes.end(),
        [](const auto& a, const auto& b) {
            return a.second > b.second;
        });

    // Extract just the paths
    std::vector<fs::path> result;
    result.reserve(files_with_sizes.size());
    for (auto& [path, size] : files_with_sizes) {
        result.push_back(std::move(path));
    }

    return result;
}

bool FileWalker::is_binary_file(
    const std::filesystem::path& filepath,
    size_t sample_size)
{
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        return false;  // Can't open — caller will handle the error
    }

    // Read a small sample from the beginning
    std::vector<char> buffer(sample_size);
    file.read(buffer.data(), static_cast<std::streamsize>(sample_size));
    auto bytes_read = static_cast<size_t>(file.gcount());

    // A file is "binary" if it contains null bytes in the sample
    for (size_t i = 0; i < bytes_read; ++i) {
        if (buffer[i] == '\0') {
            return true;
        }
    }

    return false;
}

} // namespace logsearcher
