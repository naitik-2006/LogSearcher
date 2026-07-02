/// @file benchmark_harness.cpp
/// @brief Orchestrates A/B benchmarks between V1 (Mutex) and V2 (WorkStealing).

#include "logsearcher/bench/benchmark_harness.hpp"
#include "logsearcher/core/chunk_splitter.hpp"
#include "logsearcher/core/file_walker.hpp"
#include "logsearcher/core/mmap_reader.hpp"
#include "logsearcher/core/result.hpp"
#include "logsearcher/core/search_engine.hpp"
#include "logsearcher/pool_v1/mutex_thread_pool.hpp"
#include "logsearcher/pool_v2/work_stealing_pool.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numeric>
#include <vector>

namespace logsearcher::bench {

// ── Run a single V1 (Mutex Pool) iteration ─────────────────────────────────
double BenchmarkHarness::run_single_v1(
    const BenchmarkConfig& config,
    MetricsCollector& metrics,
    size_t& match_count)
{
    match_count = 0;
    metrics.reset();

    // Discover files
    auto files = FileWalker::walk(config.target_path);

    // Create search engine
    SearchConfig search_cfg;
    search_cfg.case_sensitive = config.case_sensitive;
    SearchEngine engine(config.pattern, search_cfg);

    // Create chunk config
    ChunkConfig chunk_cfg;
    chunk_cfg.target_size = config.chunk_size;

    // Create thread pool
    v1::MutexThreadPool pool(config.num_threads);
    ResultCollector collector;

    // Start timing
    auto start = Clock::now();

    // Submit all work
    std::vector<std::future<void>> futures;
    std::vector<MMapReader> readers;  // Keep mappings alive until futures resolve
    size_t worker_round_robin = 0;

    for (const auto& filepath : files) {
        readers.push_back(MMapReader::open(filepath));
        auto& reader = readers.back();
        if (!reader.is_open()) { readers.pop_back(); continue; }
        reader.advise(MMapAdvice::SEQUENTIAL);

        auto chunks = ChunkSplitter::split(reader.data(), reader.size(), chunk_cfg);

        for (auto& chunk : chunks) {
            size_t worker_id = worker_round_robin++ % config.num_threads;
            futures.push_back(pool.submit(
                [&engine, chunk, &collector, &metrics, worker_id, &filepath]() {
                    auto chunk_start = Clock::now();

                    auto matches = engine.search(chunk);

                    auto chunk_end = Clock::now();
                    double latency_us = std::chrono::duration<double, std::micro>(
                        chunk_end - chunk_start).count();

                    metrics.thread_metrics(worker_id)
                        .record_chunk(latency_us, chunk.length);

                    ChunkResult result;
                    result.chunk_id       = chunk.chunk_id;
                    result.filepath       = filepath;
                    result.matches        = std::move(matches);
                    result.bytes_searched = chunk.length;
                    result.search_time_us = latency_us;
                    collector.submit(std::move(result));
                }
            ));
        }
    }

    // Wait for all tasks to complete
    for (auto& f : futures) {
        f.get();
    }

    auto end = Clock::now();
    double wall_ms = std::chrono::duration<double, std::milli>(end - start).count();

    auto report = collector.finalize(wall_ms);
    match_count = report.total_matches;

    return wall_ms;
}

// ── Run a single V2 (Work-Stealing) iteration ──────────────────────────────
double BenchmarkHarness::run_single_v2(
    const BenchmarkConfig& config,
    MetricsCollector& metrics,
    size_t& match_count,
    size_t& steal_attempts,
    size_t& steal_successes)
{
    match_count     = 0;
    steal_attempts  = 0;
    steal_successes = 0;
    metrics.reset();

    auto files = FileWalker::walk(config.target_path);

    SearchConfig search_cfg;
    search_cfg.case_sensitive = config.case_sensitive;
    SearchEngine engine(config.pattern, search_cfg);

    ChunkConfig chunk_cfg;
    chunk_cfg.target_size = config.chunk_size;

    v2::WorkStealingPool pool(config.num_threads);
    ResultCollector collector;

    auto start = Clock::now();

    std::vector<std::future<void>> futures;
    std::vector<MMapReader> readers;  // Keep mappings alive until futures resolve
    size_t worker_hint = 0;

    for (const auto& filepath : files) {
        readers.push_back(MMapReader::open(filepath));
        auto& reader = readers.back();
        if (!reader.is_open()) { readers.pop_back(); continue; }
        reader.advise(MMapAdvice::SEQUENTIAL);

        auto chunks = ChunkSplitter::split(reader.data(), reader.size(), chunk_cfg);

        for (auto& chunk : chunks) {
            size_t hint = worker_hint++ % config.num_threads;
            futures.push_back(pool.submit_to(
                [&engine, chunk, &collector, &metrics, hint, &filepath]() {
                    auto chunk_start = Clock::now();

                    auto matches = engine.search(chunk);

                    auto chunk_end = Clock::now();
                    double latency_us = std::chrono::duration<double, std::micro>(
                        chunk_end - chunk_start).count();

                    metrics.thread_metrics(hint)
                        .record_chunk(latency_us, chunk.length);

                    ChunkResult result;
                    result.chunk_id       = chunk.chunk_id;
                    result.filepath       = filepath;
                    result.matches        = std::move(matches);
                    result.bytes_searched = chunk.length;
                    result.search_time_us = latency_us;
                    collector.submit(std::move(result));
                },
                hint
            ));
        }
    }

    for (auto& f : futures) {
        f.get();
    }

    auto end = Clock::now();
    double wall_ms = std::chrono::duration<double, std::milli>(end - start).count();

    auto report = collector.finalize(wall_ms);
    match_count     = report.total_matches;
    steal_attempts  = pool.total_steal_attempts();
    steal_successes = pool.total_steal_successes();

    return wall_ms;
}

// ── Run the full benchmark suite ────────────────────────────────────────────
std::vector<BenchmarkResult> BenchmarkHarness::run(
    const std::vector<BenchmarkConfig>& configs)
{
    std::vector<BenchmarkResult> results;
    results.reserve(configs.size());

    for (const auto& config : configs) {
        std::cout << "\n[BENCH] Running: " << config.label
                  << " | threads=" << config.num_threads
                  << " | chunk=" << (config.chunk_size / (1024 * 1024)) << "MB"
                  << std::endl;

        MetricsCollector metrics(config.num_threads);
        std::vector<double> wall_times;
        wall_times.reserve(config.num_warmup + config.num_iterations);

        bool is_v2 = (config.label.find("WorkSteal") != std::string::npos ||
                      config.label.find("V2") != std::string::npos);

        size_t match_count = 0;
        size_t steal_attempts = 0;
        size_t steal_successes = 0;

        // ── Warmup ──
        for (size_t w = 0; w < config.num_warmup; ++w) {
            std::cout << "  [warmup " << (w + 1) << "/" << config.num_warmup << "]" << std::flush;
            if (is_v2) {
                run_single_v2(config, metrics, match_count, steal_attempts, steal_successes);
            } else {
                run_single_v1(config, metrics, match_count);
            }
            std::cout << " done" << std::endl;
        }

        // ── Measured iterations ──
        wall_times.clear();
        for (size_t it = 0; it < config.num_iterations; ++it) {
            std::cout << "  [iter " << (it + 1) << "/" << config.num_iterations << "]" << std::flush;
            double wall_ms;
            if (is_v2) {
                wall_ms = run_single_v2(config, metrics, match_count,
                                         steal_attempts, steal_successes);
            } else {
                wall_ms = run_single_v1(config, metrics, match_count);
            }
            wall_times.push_back(wall_ms);
            std::cout << " " << wall_ms << " ms" << std::endl;
        }

        // ── Compute statistics ──
        BenchmarkResult result;
        result.label       = config.label;
        result.num_threads = config.num_threads;
        result.chunk_size  = config.chunk_size;

        // Wall time: mean ± stddev
        double sum = std::accumulate(wall_times.begin(), wall_times.end(), 0.0);
        result.wall_time_ms = sum / static_cast<double>(wall_times.size());

        double sq_sum = 0.0;
        for (double t : wall_times) {
            double diff = t - result.wall_time_ms;
            sq_sum += diff * diff;
        }
        result.wall_time_stddev = std::sqrt(
            sq_sum / static_cast<double>(wall_times.size()));

        // Throughput
        result.total_bytes  = metrics.total_bytes();
        result.total_chunks = metrics.total_chunks();
        if (result.wall_time_ms > 0) {
            double gb  = static_cast<double>(result.total_bytes) / (1024.0 * 1024.0 * 1024.0);
            double sec = result.wall_time_ms / 1000.0;
            result.throughput_gbps = gb / sec;
        }

        result.total_matches = match_count;
        result.latency       = metrics.aggregate();

        // V2 steal metrics
        if (is_v2) {
            result.total_steal_attempts  = steal_attempts;
            result.total_steal_successes = steal_successes;
            if (steal_attempts > 0) {
                result.steal_success_rate =
                    static_cast<double>(steal_successes) /
                    static_cast<double>(steal_attempts);
            }
        }

        results.push_back(std::move(result));
    }

    return results;
}

} // namespace logsearcher::bench
