
#include "logsearcher/bench/report.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace logsearcher::bench {

// ── Pretty console table ───────────────────────────────────────────────────
void ReportGenerator::print_console(const std::vector<BenchmarkResult>& results) {
    if (results.empty()) {
        std::cout << "(No benchmark results)\n";
        return;
    }

    // Header
    std::cout << "\n"
              << std::string(100, '=') << "\n"
              << "  BENCHMARK RESULTS\n"
              << std::string(100, '=') << "\n\n";

    // Column widths
    const int w_label   = 20;
    const int w_threads = 8;
    const int w_wall    = 12;
    const int w_tp      = 12;
    const int w_match   = 10;
    const int w_p99     = 10;
    const int w_steal   = 14;

    // Header row
    std::cout << std::left
              << std::setw(w_label)   << "Config"
              << std::setw(w_threads) << "Threads"
              << std::setw(w_wall)    << "Wall (ms)"
              << std::setw(w_tp)      << "GB/s"
              << std::setw(w_match)   << "Matches"
              << std::setw(w_p99)     << "p99 (us)"
              << std::setw(w_steal)   << "Steal Rate"
              << "\n"
              << std::string(w_label + w_threads + w_wall + w_tp + w_match + w_p99 + w_steal, '-')
              << "\n";

    // Data rows
    for (const auto& r : results) {
        std::cout << std::left << std::fixed
                  << std::setw(w_label)   << r.label
                  << std::setw(w_threads) << r.num_threads
                  << std::setw(w_wall)    << std::setprecision(1) << r.wall_time_ms
                  << std::setw(w_tp)      << std::setprecision(2) << r.throughput_gbps
                  << std::setw(w_match)   << r.total_matches
                  << std::setw(w_p99)     << std::setprecision(0) << r.latency.p99_us;

        if (r.total_steal_attempts > 0) {
            std::cout << std::setw(w_steal)
                      << std::setprecision(1)
                      << (r.steal_success_rate * 100.0) << "%";
        } else {
            std::cout << std::setw(w_steal) << "N/A";
        }
        std::cout << "\n";
    }

    std::cout << "\n" << std::string(100, '=') << "\n\n";

    // Per-config latency detail
    for (const auto& r : results) {
        std::cout << "  " << r.label << " (threads=" << r.num_threads << "):\n"
                  << "    Latency: mean=" << std::setprecision(0) << r.latency.mean_us
                  << "us  median=" << r.latency.median_us
                  << "us  p95=" << r.latency.p95_us
                  << "us  p99=" << r.latency.p99_us
                  << "us  max=" << r.latency.max_us << "us\n"
                  << "    Bytes: " << format_bytes(r.total_bytes)
                  << "  Chunks: " << r.total_chunks
                  << "  Wall: " << std::setprecision(1) << r.wall_time_ms
                  << " +/- " << r.wall_time_stddev << " ms\n";

        if (r.total_steal_attempts > 0) {
            std::cout << "    Steals: " << r.total_steal_successes
                      << "/" << r.total_steal_attempts
                      << " (" << std::setprecision(1)
                      << (r.steal_success_rate * 100.0) << "% success)\n";
        }
        std::cout << "\n";
    }
}

// ── CSV output ─────────────────────────────────────────────────────────────
void ReportGenerator::write_csv(
    const std::filesystem::path& output,
    const std::vector<BenchmarkResult>& results)
{
    std::ofstream ofs(output);
    if (!ofs.is_open()) {
        std::cerr << "Error: cannot open " << output << " for writing\n";
        return;
    }

    // Header
    ofs << "label,threads,chunk_size_mb,wall_ms,wall_stddev_ms,"
        << "throughput_gbps,total_bytes,total_matches,total_chunks,"
        << "latency_mean_us,latency_median_us,latency_p95_us,latency_p99_us,"
        << "latency_max_us,latency_stddev_us,"
        << "steal_attempts,steal_successes,steal_success_rate\n";

    for (const auto& r : results) {
        ofs << r.label << ","
            << r.num_threads << ","
            << (r.chunk_size / (1024 * 1024)) << ","
            << std::fixed << std::setprecision(2)
            << r.wall_time_ms << ","
            << r.wall_time_stddev << ","
            << r.throughput_gbps << ","
            << r.total_bytes << ","
            << r.total_matches << ","
            << r.total_chunks << ","
            << r.latency.mean_us << ","
            << r.latency.median_us << ","
            << r.latency.p95_us << ","
            << r.latency.p99_us << ","
            << r.latency.max_us << ","
            << r.latency.stddev_us << ","
            << r.total_steal_attempts << ","
            << r.total_steal_successes << ","
            << std::setprecision(4) << r.steal_success_rate
            << "\n";
    }

    std::cout << "[REPORT] CSV written to: " << output << "\n";
}

// ── Markdown table output ──────────────────────────────────────────────────
void ReportGenerator::write_markdown(
    const std::filesystem::path& output,
    const std::vector<BenchmarkResult>& results)
{
    std::ofstream ofs(output);
    if (!ofs.is_open()) {
        std::cerr << "Error: cannot open " << output << " for writing\n";
        return;
    }

    ofs << "# Benchmark Results\n\n";
    ofs << "| Config | Threads | Wall (ms) | GB/s | Matches | p99 (µs) | Steal Rate |\n";
    ofs << "|--------|---------|-----------|------|---------|----------|------------|\n";

    for (const auto& r : results) {
        ofs << "| " << r.label
            << " | " << r.num_threads
            << " | " << std::fixed << std::setprecision(1) << r.wall_time_ms
            << " | " << std::setprecision(2) << r.throughput_gbps
            << " | " << r.total_matches
            << " | " << std::setprecision(0) << r.latency.p99_us
            << " | ";

        if (r.total_steal_attempts > 0) {
            ofs << std::setprecision(1) << (r.steal_success_rate * 100.0) << "%";
        } else {
            ofs << "N/A";
        }
        ofs << " |\n";
    }

    std::cout << "[REPORT] Markdown written to: " << output << "\n";
}

// ── Utilities ──────────────────────────────────────────────────────────────
std::string ReportGenerator::format_bytes(size_t bytes) {
    const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    int unit_idx = 0;
    double size = static_cast<double>(bytes);

    while (size >= 1024.0 && unit_idx < 4) {
        size /= 1024.0;
        ++unit_idx;
    }

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << size << " " << units[unit_idx];
    return oss.str();
}

std::string ReportGenerator::format_duration(double ms) {
    std::ostringstream oss;
    if (ms < 1.0) {
        oss << std::fixed << std::setprecision(0) << (ms * 1000.0) << " µs";
    } else if (ms < 1000.0) {
        oss << std::fixed << std::setprecision(1) << ms << " ms";
    } else {
        oss << std::fixed << std::setprecision(2) << (ms / 1000.0) << " s";
    }
    return oss.str();
}

} // namespace logsearcher::bench
