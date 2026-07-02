/// @file mmap_reader.cpp
/// @brief Cross-platform memory-mapped file reader implementation.

#include "logsearcher/core/mmap_reader.hpp"

#include <stdexcept>
#include <string>
#include <utility>

// ── Platform-specific includes ─────────────────────────────────────────────
#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#else
    #include <fcntl.h>
    #include <sys/mman.h>
    #include <sys/stat.h>
    #include <unistd.h>
#endif

namespace logsearcher {

// ── Destructor ─────────────────────────────────────────────────────────────
MMapReader::~MMapReader() {
    close();
}

// ── Move constructor ───────────────────────────────────────────────────────
MMapReader::MMapReader(MMapReader&& other) noexcept
    : data_(other.data_)
    , size_(other.size_)
    , filepath_(std::move(other.filepath_))
#ifdef _WIN32
    , file_handle_(other.file_handle_)
    , mapping_handle_(other.mapping_handle_)
#else
    , fd_(other.fd_)
#endif
{
    other.data_ = nullptr;
    other.size_ = 0;
#ifdef _WIN32
    other.file_handle_    = nullptr;
    other.mapping_handle_ = nullptr;
#else
    other.fd_ = -1;
#endif
}

// ── Move assignment ────────────────────────────────────────────────────────
MMapReader& MMapReader::operator=(MMapReader&& other) noexcept {
    if (this != &other) {
        close();
        data_     = other.data_;
        size_     = other.size_;
        filepath_ = std::move(other.filepath_);
#ifdef _WIN32
        file_handle_    = other.file_handle_;
        mapping_handle_ = other.mapping_handle_;
        other.file_handle_    = nullptr;
        other.mapping_handle_ = nullptr;
#else
        fd_ = other.fd_;
        other.fd_ = -1;
#endif
        other.data_ = nullptr;
        other.size_ = 0;
    }
    return *this;
}

// ── Open & map file ────────────────────────────────────────────────────────
#ifdef _WIN32

MMapReader MMapReader::open(const std::filesystem::path& filepath) {
    MMapReader reader;
    reader.filepath_ = filepath;

    // Open file with read-only access
    reader.file_handle_ = CreateFileW(
        filepath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr
    );

    if (reader.file_handle_ == INVALID_HANDLE_VALUE) {
        reader.file_handle_ = nullptr;
        throw std::runtime_error(
            "Failed to open file: " + filepath.string() +
            " (error code: " + std::to_string(GetLastError()) + ")"
        );
    }

    // Get file size
    LARGE_INTEGER file_size;
    if (!GetFileSizeEx(reader.file_handle_, &file_size)) {
        CloseHandle(reader.file_handle_);
        reader.file_handle_ = nullptr;
        throw std::runtime_error(
            "Failed to get file size: " + filepath.string()
        );
    }

    reader.size_ = static_cast<size_t>(file_size.QuadPart);

    // Handle empty files gracefully
    if (reader.size_ == 0) {
        CloseHandle(reader.file_handle_);
        reader.file_handle_ = nullptr;
        return reader;
    }

    // Create file mapping object
    reader.mapping_handle_ = CreateFileMappingW(
        reader.file_handle_,
        nullptr,
        PAGE_READONLY,
        static_cast<DWORD>(reader.size_ >> 32),
        static_cast<DWORD>(reader.size_ & 0xFFFFFFFF),
        nullptr
    );

    if (reader.mapping_handle_ == nullptr) {
        CloseHandle(reader.file_handle_);
        reader.file_handle_ = nullptr;
        throw std::runtime_error(
            "Failed to create file mapping: " + filepath.string() +
            " (error code: " + std::to_string(GetLastError()) + ")"
        );
    }

    // Map view of file into address space
    void* mapped = MapViewOfFile(
        reader.mapping_handle_,
        FILE_MAP_READ,
        0, 0,
        reader.size_
    );

    if (mapped == nullptr) {
        CloseHandle(reader.mapping_handle_);
        CloseHandle(reader.file_handle_);
        reader.mapping_handle_ = nullptr;
        reader.file_handle_    = nullptr;
        throw std::runtime_error(
            "Failed to map view of file: " + filepath.string() +
            " (error code: " + std::to_string(GetLastError()) + ")"
        );
    }

    reader.data_ = static_cast<const char*>(mapped);
    return reader;
}

#else  // POSIX (Linux / macOS)

MMapReader MMapReader::open(const std::filesystem::path& filepath) {
    MMapReader reader;
    reader.filepath_ = filepath;

    // Open file descriptor (read-only)
    reader.fd_ = ::open(filepath.c_str(), O_RDONLY);
    if (reader.fd_ < 0) {
        throw std::runtime_error(
            "Failed to open file: " + filepath.string() +
            " (errno: " + std::to_string(errno) + ")"
        );
    }

    // Get file size via fstat
    struct stat st{};
    if (fstat(reader.fd_, &st) < 0) {
        ::close(reader.fd_);
        reader.fd_ = -1;
        throw std::runtime_error(
            "Failed to stat file: " + filepath.string()
        );
    }

    reader.size_ = static_cast<size_t>(st.st_size);

    // Handle empty files gracefully
    if (reader.size_ == 0) {
        ::close(reader.fd_);
        reader.fd_ = -1;
        return reader;
    }

    // Map file into memory
    void* mapped = mmap(
        nullptr,
        reader.size_,
        PROT_READ,
        MAP_PRIVATE,
        reader.fd_,
        0
    );

    if (mapped == MAP_FAILED) {
        ::close(reader.fd_);
        reader.fd_ = -1;
        throw std::runtime_error(
            "Failed to mmap file: " + filepath.string() +
            " (errno: " + std::to_string(errno) + ")"
        );
    }

    reader.data_ = static_cast<const char*>(mapped);
    return reader;
}

#endif

// ── Advise kernel about access pattern ─────────────────────────────────────
void MMapReader::advise([[maybe_unused]] MMapAdvice advice) const {
    if (data_ == nullptr || size_ == 0) return;

#ifdef _WIN32
    // Windows: FILE_FLAG_SEQUENTIAL_SCAN was already set during CreateFile.
    // For WILLNEED, we can use PrefetchVirtualMemory (Windows 8+).
    if (advice == MMapAdvice::WILLNEED) {
        WIN32_MEMORY_RANGE_ENTRY entry;
        entry.VirtualAddress = const_cast<void*>(static_cast<const void*>(data_));
        entry.NumberOfBytes  = size_;
        // PrefetchVirtualMemory may not be available on older Windows
        // Fail silently — it's just a hint.
        PrefetchVirtualMemory(GetCurrentProcess(), 1, &entry, 0);
    }
#else
    int posix_advice = MADV_NORMAL;
    switch (advice) {
        case MMapAdvice::NORMAL:     posix_advice = MADV_NORMAL;     break;
        case MMapAdvice::SEQUENTIAL: posix_advice = MADV_SEQUENTIAL; break;
        case MMapAdvice::RANDOM:     posix_advice = MADV_RANDOM;     break;
        case MMapAdvice::WILLNEED:   posix_advice = MADV_WILLNEED;   break;
    }
    // madvise return value is non-critical — it's just a hint
    ::madvise(const_cast<void*>(static_cast<const void*>(data_)),
              size_, posix_advice);
#endif
}

// ── Close / unmap ──────────────────────────────────────────────────────────
void MMapReader::close() {
#ifdef _WIN32
    if (data_ != nullptr) {
        UnmapViewOfFile(data_);
        data_ = nullptr;
    }
    if (mapping_handle_ != nullptr) {
        CloseHandle(mapping_handle_);
        mapping_handle_ = nullptr;
    }
    if (file_handle_ != nullptr) {
        CloseHandle(file_handle_);
        file_handle_ = nullptr;
    }
#else
    if (data_ != nullptr) {
        munmap(const_cast<void*>(static_cast<const void*>(data_)), size_);
        data_ = nullptr;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
#endif
    size_ = 0;
}

} // namespace logsearcher
