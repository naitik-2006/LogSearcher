#pragma once

/// @file mmap_reader.hpp
/// @brief RAII memory-mapped file reader with cross-platform support.
///        Maps files directly into virtual address space, bypassing read()
///        syscall overhead. The mapped region provides a raw const char*
///        pointer for zero-copy access.
///
/// Platform abstraction:
///   Linux/macOS : mmap() / munmap() / madvise()
///   Windows     : CreateFileMapping() / MapViewOfFile() / UnmapViewOfFile()

#include <cstddef>
#include <filesystem>
#include <string>

namespace logsearcher {

/// Access pattern hint for the OS kernel's page prefetcher.
enum class MMapAdvice {
    NORMAL,      ///< Default — no special treatment
    SEQUENTIAL,  ///< We will scan linearly (prefetch aggressively)
    RANDOM,      ///< We will access randomly (don't prefetch)
    WILLNEED,    ///< Preload pages into memory before we touch them
};

/// RAII wrapper around a memory-mapped file.
/// Movable, non-copyable. Automatically unmaps on destruction.
class MMapReader {
public:
    MMapReader() = default;
    ~MMapReader();

    // Move semantics — transfer ownership
    MMapReader(MMapReader&& other) noexcept;
    MMapReader& operator=(MMapReader&& other) noexcept;

    // Non-copyable
    MMapReader(const MMapReader&) = delete;
    MMapReader& operator=(const MMapReader&) = delete;

    /// Map a file into memory.
    /// @param filepath  Path to the file to map.
    /// @returns         MMapReader with valid data() and size().
    /// @throws          std::runtime_error on failure (file not found, permission denied, etc.)
    [[nodiscard]] static MMapReader open(const std::filesystem::path& filepath);

    /// Advise the kernel about our intended access pattern.
    /// On Linux, calls madvise(). On Windows, this is a hint via PrefetchVirtualMemory
    /// or a no-op depending on the advice type.
    void advise(MMapAdvice advice) const;

    /// Pointer to the start of the mapped region.
    [[nodiscard]] const char* data() const noexcept { return data_; }

    /// Size of the mapped region in bytes.
    [[nodiscard]] size_t size() const noexcept { return size_; }

    /// Whether a file is currently mapped.
    [[nodiscard]] bool is_open() const noexcept { return data_ != nullptr; }

    /// The path of the mapped file.
    [[nodiscard]] const std::filesystem::path& filepath() const noexcept { return filepath_; }

    /// Explicitly unmap the file (also called by destructor).
    void close();

private:
    const char*            data_     = nullptr;
    size_t                 size_     = 0;
    std::filesystem::path  filepath_;

#ifdef _WIN32
    void*  file_handle_    = nullptr;  // HANDLE to the file
    void*  mapping_handle_ = nullptr;  // HANDLE to the file mapping object
#else
    int    fd_             = -1;       // File descriptor
#endif
};

} // namespace logsearcher
