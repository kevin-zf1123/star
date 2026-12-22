#pragma once

#include "retas/archive.hpp"
#include <algorithm>
#include <array>
#include <zlib.h>

namespace retas::image_codec_detail {
// Grow only as data arrives. zlib's uInt buffers and Windows' 32-bit uLong
// totals cannot describe a complete large image in a single call.
inline Bytes inflate_exact(std::span<const std::uint8_t> input, std::size_t expected, std::size_t offset,
                           const char* message) {
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK)
        throw std::runtime_error("Cannot initialize zlib");
    struct Cleanup {
        z_stream& stream;
        ~Cleanup() { inflateEnd(&stream); }
    } cleanup{stream};
    std::array<Bytef, 65536> block;
    Bytes output;
    for (;;) {
        if (!stream.avail_in && !input.empty()) {
            const auto n = std::min<std::size_t>(input.size(), UINT_MAX);
            stream.next_in = const_cast<Bytef*>(input.data());
            stream.avail_in = static_cast<uInt>(n);
            input = input.subspan(n);
        }
        stream.next_out = block.data();
        stream.avail_out = static_cast<uInt>(block.size());
        const int status = inflate(&stream, Z_NO_FLUSH);
        const auto produced = block.size() - stream.avail_out;
        if (status == Z_MEM_ERROR)
            throw std::bad_alloc();
        if ((status != Z_OK && status != Z_STREAM_END) || produced > expected - output.size())
            throw FormatError(offset, message);
        output.insert(output.end(), block.begin(), block.begin() + produced);
        if (status == Z_STREAM_END) {
            if (output.size() != expected || stream.avail_in || !input.empty())
                throw FormatError(offset, message);
            return output;
        }
    }
}
}  // namespace retas::image_codec_detail
