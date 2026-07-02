#pragma once

/// @file benchmark_harness.hpp
/// @brief Orchestrates A/B benchmarks between V1 (Mutex) and V2 (WorkStealing).
///        Runs configurable iterations, collects metrics, and produces results.

#include "logsearcher/bench/metrics.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace logsearcher::bench {

/// Configuration for a single benchmark run.
struct BenchmarkConfig {
    std::string label;         ///< "V1_Mutex" or "V2_WorkStealing"
    size_t      num_threads;   ///< Thread count (1, 2, 4, 8, 16, ...)
    size_t      num_warmup;    ///< Warmup iterations (results discarded)
    size_t      num_iterations;///< Measured iterations
    size_t      chunk_size;    ///< Chunk size in bytes (default 64MB)

    std::filesystem::path target_path;  ///< File or directory to search
    std::string           pattern;      ///< Search pattern
    bool                  case_sensitive = true;
};

/// Result of a single benchmark configuration.
struct BenchmarkResult {
    std::string label;
    size_t      num_threads        = 0;
    size_t      chunk_size         = 0;

    // Timing
    double      wall_time_ms       = 0.0;    ///< Average wall-clock time across iterations
    double      wall_time_stddev   = 0.0;    ///< Stddev of wall times across iterations

    // Throughput
    double      throughput_gbps    = 0.0;    ///< GB/s processed (avg)
    size_t      total_bytes        = 0;      ///< Total bytes scanned
    size_t      total_files        = 0;      ///< Number of files processed
    size_t      total_chunks       = 0;      ///< Number of chunks processed

    // Correctness
    size_t      total_matches      = 0;      ///< Pattern match count

    // Latency
    LatencyStats latency;                    ///< Per-chunk latency statistics

    // V2-specific: work-stealing metrics
    size_t      total_steal_attempts  = 0;
    size_t      total_steal_successes = 0;
    double      steal_success_rate    = 0.0;  ///< successes / attempts
};

/// Orchestrates benchmark execution.
class BenchmarkHarness {
public:
    /// Run a suite of benchmark configurations.
    /// For each config:
    ///   1. Run warmup iterations (discard results)
    ///   2. Run measured iterations, recording wall time + per-chunk latencies
    ///   3. Compute statistics (mean, stddev, percentiles)
    ///   4. Store BenchmarkResult
    ///
    /// @param configs  Vector of configurations to benchmark.
    /// @returns        Vector of results, one per configuration.
    [[nodiscard]] static std::vector<BenchmarkResult> run(
        const std::vector<BenchmarkConfig>& configs);

private:
    /// Run a single configuration for one iteration.
    /// Returns wall time in milliseconds.
    static double run_single_v1(
        const BenchmarkConfig& config,
        MetricsCollector& metrics,
        size_t& match_count);

    static double run_single_v2(
        const BenchmarkConfig& config,
        MetricsCollector& metrics,
        size_t& match_count,
        size_t& steal_attempts,
        size_t& steal_successes);

    /// High-precision wall clock.
    using Clock = std::chrono::high_resolution_clock;
};

} // namespace logsearcher::bench
