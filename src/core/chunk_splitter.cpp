
#include "logsearcher/core/chunk_splitter.hpp"

#include <algorithm>
#include <cstring>

namespace logsearcher {

std::vector<Chunk> ChunkSplitter::split(
    const char* data,
    size_t      total_len,
    const ChunkConfig& config)
{
    std::vector<Chunk> chunks;

    if (data == nullptr || total_len == 0) {
        return chunks;
    }

    // If the file is smaller than min_size, return it as a single chunk
    if (total_len <= config.min_size) {
        Chunk single;
        single.data               = data;
        single.length             = total_len;
        single.chunk_id           = 0;
        single.file_offset        = 0;
        single.preceding_newlines = 0;
        chunks.push_back(single);
        return chunks;
    }

    // Estimate number of chunks for pre-allocation
    size_t estimated_chunks = (total_len / config.target_size) + 1;
    chunks.reserve(estimated_chunks);

    size_t offset            = 0;
    size_t chunk_id          = 0;
    size_t accumulated_lines = 0;

    while (offset < total_len) {
        // Compute tentative end of this chunk
        size_t tentative_end = offset + config.target_size;

        size_t chunk_end;
        if (tentative_end >= total_len) {
            // Last chunk: take everything remaining
            chunk_end = total_len;
        } else {
            // Scan forward from tentative_end to find the next newline.
            // This ensures we never split a line across chunks.
            const char* scan = data + tentative_end;
            const char* file_end = data + total_len;

            while (scan < file_end && *scan != '\n') {
                ++scan;
            }

            // Include the newline character itself in this chunk
            if (scan < file_end) {
                ++scan;  // move past '\n'
            }

            chunk_end = static_cast<size_t>(scan - data);
        }

        Chunk c;
        c.data               = data + offset;
        c.length             = chunk_end - offset;
        c.chunk_id           = chunk_id;
        c.file_offset        = offset;
        c.preceding_newlines = accumulated_lines;
        chunks.push_back(c);

        // Count newlines in this chunk for the next chunk's preceding_newlines
        accumulated_lines += count_newlines(data + offset, data + chunk_end);

        offset = chunk_end;
        ++chunk_id;
    }

    return chunks;
}

size_t ChunkSplitter::count_newlines(const char* start, const char* end) {
    size_t count = 0;

    // Process in bulk using memchr for better cache/branch behavior
    // than a naive byte-by-byte loop. memchr is typically SIMD-optimized
    // in the C standard library.
    const char* pos = start;
    while (pos < end) {
        const void* found = std::memchr(pos, '\n', static_cast<size_t>(end - pos));
        if (found == nullptr) {
            break;
        }
        ++count;
        pos = static_cast<const char*>(found) + 1;
    }

    return count;
}

} // namespace logsearcher
