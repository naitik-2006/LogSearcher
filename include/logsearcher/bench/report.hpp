#pragma once

/// @file report.hpp
/// @brief Report generation for benchmark results.
///        Outputs to console (pretty table), CSV, and Markdown.

#include "logsearcher/bench/benchmark_harness.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace logsearcher::bench {

class ReportGenerator {
public:
    /// Print a formatted table to stdout.
    static void print_console(const std::vector<BenchmarkResult>& results);

    /// Write results to a CSV file (for Python/Matplotlib analysis).
    static void write_csv(
        const std::filesystem::path& output,
        const std::vector<BenchmarkResult>& results);

    /// Write results as a Markdown table (for README.md).
    static void write_markdown(
        const std::filesystem::path& output,
        const std::vector<BenchmarkResult>& results);

    /// Format a byte count as a human-readable string (e.g., "4.52 GB").
    [[nodiscard]] static std::string format_bytes(size_t bytes);

    /// Format a duration in milliseconds as a human-readable string.
    [[nodiscard]] static std::string format_duration(double ms);
};

} // namespace logsearcher::bench
