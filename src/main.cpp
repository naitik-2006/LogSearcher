/// @file main.cpp
/// @brief CLI entry point for LogSearcher.
///
///        Modes:
///          search  — Search files for a pattern using V1 or V2 pool.
///          bench   — Run A/B benchmark comparing V1 and V2.
///
///        Usage:
///          logsearcher search <pattern> <path> [options]
///          logsearcher bench  <pattern> <path> [options]
///
///        Options:
///          --threads <N>          Number of threads (default: hardware_concurrency)
///          --pool <mutex|steal>   Pool type for search mode (default: mutex)
///          --chunk-size <MB>      Chunk size in megabytes (default: 64)
///          --case-insensitive     Case-insensitive search
///          --ext <.log,.txt>      File extensions to include
///          --warmup <N>           Benchmark warmup iterations (default: 1)
///          --iterations <N>       Benchmark measured iterations (default: 3)
///          --csv <path>           Output CSV benchmark results to file
///          --markdown <path>      Output Markdown results to file

#include "logsearcher/bench/benchmark_harness.hpp"
#include "logsearcher/bench/report.hpp"
#include "logsearcher/core/chunk_splitter.hpp"
#include "logsearcher/core/file_walker.hpp"
#include "logsearcher/core/mmap_reader.hpp"
#include "logsearcher/core/result.hpp"
#include "logsearcher/core/search_engine.hpp"
#include "logsearcher/pool_v1/mutex_thread_pool.hpp"
#include "logsearcher/pool_v2/work_stealing_pool.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

// ── CLI argument parser ────────────────────────────────────────────────────
struct Args {
    enum class Mode { SEARCH, BENCH, HELP };

    Mode        mode            = Mode::HELP;
    std::string pattern;
    fs::path    target_path;

    // Search options
    std::string pool_type       = "mutex";   // "mutex" or "steal"
    size_t      num_threads     = std::thread::hardware_concurrency();
    size_t      chunk_size_kb   = 16;
    bool        case_sensitive  = true;

    // File filter
    std::vector<std::string> extensions;

    // Benchmark options
    size_t      warmup          = 1;
    size_t      iterations      = 3;
    fs::path    csv_output;
    fs::path    md_output;
};

void print_usage(const char* program) {
    std::cout << R"(
╔══════════════════════════════════════════════════════════════════╗
║                     LogSearcher v1.0.0                          ║
║  High-Performance mmap Log Search Engine with Concurrency A/B   ║
╚══════════════════════════════════════════════════════════════════╝

Usage:
  )" << program << R"( search <pattern> <path> [options]
  )" << program << R"( bench  <pattern> <path> [options]

Modes:
  search    Search files for a pattern and display results
  bench     Run A/B benchmark (V1 Mutex vs V2 WorkStealing)

Options:
  --threads <N>          Worker thread count (default: )" << std::thread::hardware_concurrency() << R"()
  --pool <mutex|steal>   Thread pool type for search mode (default: mutex)
  --chunk-size <KB>      Chunk size in KB (default: 16)
  --case-insensitive     Case-insensitive matching
  --ext <.log,.txt>      Comma-separated file extensions to include
  --warmup <N>           Benchmark warmup iterations (default: 1)
  --iterations <N>       Benchmark measured iterations (default: 3)
  --csv <path>           Write CSV results to file
  --markdown <path>      Write Markdown results to file

Examples:
  )" << program << R"( search "ERROR" ./logs --threads 8
  )" << program << R"( search "timeout" /var/log --pool steal --ext .log
  )" << program << R"( bench "ERROR" ./logs --iterations 5 --csv results.csv
)";
}

Args parse_args(int argc, char** argv) {
    Args args;

    if (argc < 2) return args;

    std::string mode_str = argv[1];
    if (mode_str == "search") {
        args.mode = Args::Mode::SEARCH;
    } else if (mode_str == "bench") {
        args.mode = Args::Mode::BENCH;
    } else {
        return args;  // Will show help
    }

    if (argc < 4) {
        std::cerr << "Error: search/bench requires <pattern> and <path>\n";
        return args;
    }

    args.pattern     = argv[2];
    args.target_path = argv[3];

    // Parse options
    for (int i = 4; i < argc; ++i) {
        std::string opt = argv[i];

        if (opt == "--threads" && i + 1 < argc) {
            args.num_threads = static_cast<size_t>(std::atoi(argv[++i]));
        } else if (opt == "--pool" && i + 1 < argc) {
            args.pool_type = argv[++i];
        } else if (opt == "--chunk-size" && i + 1 < argc) {
            args.chunk_size_kb = std::stoull(argv[++i]);
        } else if (opt == "--case-insensitive") {
            args.case_sensitive = false;
        } else if (opt == "--ext" && i + 1 < argc) {
            std::string ext_str = argv[++i];
            std::istringstream ss(ext_str);
            std::string ext;
            while (std::getline(ss, ext, ',')) {
                if (!ext.empty()) {
                    args.extensions.push_back(ext);
                }
            }
        } else if (opt == "--warmup" && i + 1 < argc) {
            args.warmup = static_cast<size_t>(std::atoi(argv[++i]));
        } else if (opt == "--iterations" && i + 1 < argc) {
            args.iterations = static_cast<size_t>(std::atoi(argv[++i]));
        } else if (opt == "--csv" && i + 1 < argc) {
            args.csv_output = argv[++i];
        } else if (opt == "--markdown" && i + 1 < argc) {
            args.md_output = argv[++i];
        }
    }

    return args;
}

// ── Search mode ────────────────────────────────────────────────────────────
int run_search(const Args& args) {
    using namespace logsearcher;
    using Clock = std::chrono::high_resolution_clock;

    std::cout << "[SEARCH] Pattern: \"" << args.pattern << "\"\n"
              << "[SEARCH] Path: " << args.target_path << "\n"
              << "[SEARCH] Threads: " << args.num_threads << "\n"
              << "[SEARCH] Pool: " << args.pool_type << "\n"
              << "[SEARCH] Chunk size: " << args.chunk_size_kb << " KB\n\n";

    // Discover files
    WalkOptions walk_opts;
    walk_opts.extensions = args.extensions;
    auto files = FileWalker::walk(args.target_path, walk_opts);

    if (files.empty()) {
        std::cout << "No matching files found.\n";
        return 0;
    }

    std::cout << "[SEARCH] Found " << files.size() << " file(s)\n\n";

    SearchConfig search_cfg;
    search_cfg.case_sensitive = args.case_sensitive;
    SearchEngine engine(args.pattern, search_cfg);

    ChunkConfig chunk_cfg;
    chunk_cfg.target_size = args.chunk_size_kb * 1024;

    ResultCollector collector;
    std::vector<MMapReader> readers;  // Keep mappings alive for printing!

    auto start = Clock::now();

    if (args.pool_type == "steal") {
        // V2: Work-stealing pool
        v2::WorkStealingPool pool(args.num_threads);
        std::vector<std::future<void>> futures;

        for (const auto& filepath : files) {
            readers.push_back(MMapReader::open(filepath));
            auto& reader = readers.back();
            if (!reader.is_open()) { readers.pop_back(); continue; }
            reader.advise(MMapAdvice::SEQUENTIAL);

            auto chunks = ChunkSplitter::split(
                reader.data(), reader.size(), chunk_cfg);

            for (auto& chunk : chunks) {
                futures.push_back(pool.submit(
                    [&engine, chunk, &collector, &filepath]() {
                        auto matches = engine.search(chunk);
                        ChunkResult result;
                        result.chunk_id       = chunk.chunk_id;
                        result.filepath       = filepath;
                        result.matches        = std::move(matches);
                        result.bytes_searched = chunk.length;
                        collector.submit(std::move(result));
                    }
                ));
            }
        }

        for (auto& f : futures) f.get();
    } else {
        // V1: Mutex pool (default)
        v1::MutexThreadPool pool(args.num_threads);
        std::vector<std::future<void>> futures;

        for (const auto& filepath : files) {
            readers.push_back(MMapReader::open(filepath));
            auto& reader = readers.back();
            if (!reader.is_open()) { readers.pop_back(); continue; }
            reader.advise(MMapAdvice::SEQUENTIAL);

            auto chunks = ChunkSplitter::split(
                reader.data(), reader.size(), chunk_cfg);

            for (auto& chunk : chunks) {
                futures.push_back(pool.submit(
                    [&engine, chunk, &collector, &filepath]() {
                        auto matches = engine.search(chunk);
                        ChunkResult result;
                        result.chunk_id       = chunk.chunk_id;
                        result.filepath       = filepath;
                        result.matches        = std::move(matches);
                        result.bytes_searched = chunk.length;
                        collector.submit(std::move(result));
                    }
                ));
            }
        }

        for (auto& f : futures) f.get();
    }

    auto end = Clock::now();
    double wall_ms = std::chrono::duration<double, std::milli>(end - start).count();
    auto report = collector.finalize(wall_ms);

    // Print results
    for (const auto& cr : report.chunk_results) {
        for (const auto& m : cr.matches) {
            std::cout << cr.filepath.string()
                      << ":" << m.line_number
                      << ":" << m.column
                      << ": " << m.line << "\n";
        }
    }

    // Summary
    std::cout << "\n" << std::string(60, '-') << "\n"
              << "Files: " << report.total_files
              << "  Matches: " << report.total_matches
              << "  Bytes: " << bench::ReportGenerator::format_bytes(report.total_bytes)
              << "\nTime: " << bench::ReportGenerator::format_duration(wall_ms)
              << "  Throughput: "
              << std::fixed << std::setprecision(2) << report.throughput_gbps << " GB/s\n";

    return 0;
}

// ── Benchmark mode ─────────────────────────────────────────────────────────
int run_benchmark(const Args& args) {
    using namespace logsearcher::bench;

    std::cout << "\n"
              << std::string(60, '=') << "\n"
              << "  LogSearcher Benchmark Suite\n"
              << "  Pattern: \"" << args.pattern << "\"\n"
              << "  Path: " << args.target_path << "\n"
              << "  Iterations: " << args.iterations
              << " (warmup: " << args.warmup << ")\n"
              << std::string(60, '=') << "\n";

    // Generate benchmark configurations:
    std::vector<BenchmarkConfig> configs;
    std::vector<size_t> thread_counts = {8};

    for (size_t threads : thread_counts) {
        // V1: Mutex pool
        BenchmarkConfig v1;
        v1.label          = "V1_Mutex";
        v1.num_threads    = threads;
        v1.num_warmup     = args.warmup;
        v1.num_iterations = args.iterations;
        v1.chunk_size     = args.chunk_size_kb * 1024;
        v1.target_path    = args.target_path;
        v1.pattern        = args.pattern;
        v1.case_sensitive = args.case_sensitive;
        configs.push_back(v1);

        // V2: Work-stealing pool
        BenchmarkConfig v2;
        v2.label          = "V2_WorkSteal";
        v2.num_threads    = threads;
        v2.num_warmup     = args.warmup;
        v2.num_iterations = args.iterations;
        v2.chunk_size     = args.chunk_size_kb * 1024;
        v2.target_path    = args.target_path;
        v2.pattern        = args.pattern;
        v2.case_sensitive = args.case_sensitive;
        configs.push_back(v2);
    }

    // Run benchmarks
    auto results = BenchmarkHarness::run(configs);

    // Output results
    ReportGenerator::print_console(results);

    if (!args.csv_output.empty()) {
        ReportGenerator::write_csv(args.csv_output, results);
    }
    if (!args.md_output.empty()) {
        ReportGenerator::write_markdown(args.md_output, results);
    }

    return 0;
}

// ── main ───────────────────────────────────────────────────────────────────
int main(int argc, char** argv) {
    std::cerr << "[DEBUG] main() entered, argc=" << argc << std::endl;
    std::cerr.flush();
    try {
        auto args = parse_args(argc, argv);
        std::cerr << "[DEBUG] args parsed, mode=" << static_cast<int>(args.mode) << std::endl;

        switch (args.mode) {
            case Args::Mode::SEARCH:
                return run_search(args);
            case Args::Mode::BENCH:
                return run_benchmark(args);
            case Args::Mode::HELP:
            default:
                print_usage(argv[0]);
                return 0;
        }
    } catch (const std::exception& e) {
        std::cerr << "\n[FATAL] " << e.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "\n[FATAL] Unknown exception\n";
        return 1;
    }
}
