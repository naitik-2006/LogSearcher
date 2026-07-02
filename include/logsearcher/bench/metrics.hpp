#pragma once

/// @file metrics.hpp
/// @brief Per-thread latency recording and statistical aggregation.
///        Each worker records its own metrics in a cache-line-aligned struct
///        to avoid contention. Metrics are aggregated after all work completes.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <vector>

namespace logsearcher::bench {

/// Aggregated statistics computed from raw latency samples.
struct LatencyStats {
    double mean_us    = 0.0;
    double median_us  = 0.0;
    double p50_us     = 0.0;
    double p95_us     = 0.0;
    double p99_us     = 0.0;
    double max_us     = 0.0;
    double min_us     = 0.0;
    double stddev_us  = 0.0;
    size_t sample_count = 0;
};

/// Per-thread metrics collection (one per worker thread).
/// Aligned to cache-line boundary to prevent false sharing.
struct alignas(64) ThreadMetrics {
    std::vector<double> chunk_latencies_us;  ///< Per-chunk latency in microseconds
    size_t              chunks_processed = 0;
    size_t              bytes_processed  = 0;

    void record_chunk(double latency_us, size_t bytes) {
        chunk_latencies_us.push_back(latency_us);
        ++chunks_processed;
        bytes_processed += bytes;
    }

    void reset() {
        chunk_latencies_us.clear();
        chunks_processed = 0;
        bytes_processed  = 0;
    }
};

/// Aggregates metrics across all worker threads.
class MetricsCollector {
public:
    explicit MetricsCollector(size_t num_threads)
        : per_thread_(num_threads)
    {}

    /// Get the metrics struct for a specific worker.
    /// Workers call this to record their latencies without contention.
    ThreadMetrics& thread_metrics(size_t thread_id) {
        return per_thread_[thread_id];
    }

    /// Aggregate all thread-local metrics into statistics.
    [[nodiscard]] LatencyStats aggregate() const {
        // Collect all latency samples into one vector
        std::vector<double> all_latencies;
        size_t total_samples = 0;
        for (const auto& tm : per_thread_) {
            total_samples += tm.chunk_latencies_us.size();
        }
        all_latencies.reserve(total_samples);

        for (const auto& tm : per_thread_) {
            all_latencies.insert(all_latencies.end(),
                tm.chunk_latencies_us.begin(),
                tm.chunk_latencies_us.end());
        }

        if (all_latencies.empty()) {
            return {};
        }

        // Sort for percentile computation
        std::sort(all_latencies.begin(), all_latencies.end());

        LatencyStats stats;
        stats.sample_count = all_latencies.size();
        stats.min_us = all_latencies.front();
        stats.max_us = all_latencies.back();

        // Mean
        double sum = std::accumulate(all_latencies.begin(),
                                     all_latencies.end(), 0.0);
        stats.mean_us = sum / static_cast<double>(stats.sample_count);

        // Standard deviation
        double sq_sum = 0.0;
        for (double v : all_latencies) {
            double diff = v - stats.mean_us;
            sq_sum += diff * diff;
        }
        stats.stddev_us = std::sqrt(sq_sum / static_cast<double>(stats.sample_count));

        // Percentiles
        auto percentile = [&](double p) -> double {
            double rank = (p / 100.0) * static_cast<double>(stats.sample_count - 1);
            size_t lo = static_cast<size_t>(std::floor(rank));
            size_t hi = static_cast<size_t>(std::ceil(rank));
            if (lo == hi) return all_latencies[lo];
            double frac = rank - static_cast<double>(lo);
            return all_latencies[lo] * (1.0 - frac) + all_latencies[hi] * frac;
        };

        stats.median_us = percentile(50.0);
        stats.p50_us    = stats.median_us;
        stats.p95_us    = percentile(95.0);
        stats.p99_us    = percentile(99.0);

        return stats;
    }

    /// Total bytes processed across all threads.
    [[nodiscard]] size_t total_bytes() const {
        size_t total = 0;
        for (const auto& tm : per_thread_) {
            total += tm.bytes_processed;
        }
        return total;
    }

    /// Total chunks processed across all threads.
    [[nodiscard]] size_t total_chunks() const {
        size_t total = 0;
        for (const auto& tm : per_thread_) {
            total += tm.chunks_processed;
        }
        return total;
    }

    /// Reset all metrics for re-use across benchmark iterations.
    void reset() {
        for (auto& tm : per_thread_) {
            tm.reset();
        }
    }

private:
    std::vector<ThreadMetrics> per_thread_;
};

} // namespace logsearcher::bench
