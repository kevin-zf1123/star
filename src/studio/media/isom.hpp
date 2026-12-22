#pragma once
#include "retas/archive.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>

namespace retas::studio::media::iso {
inline void require(bool ok) {
    if (!ok)
        throw std::runtime_error("media.invalid");
}
inline void supported(bool ok) {
    if (!ok)
        throw std::runtime_error("media.decode");
}
struct Range {
    std::uint64_t offset{}, size{};
    Range slice(std::uint64_t pos, std::uint64_t n) const {
        require(pos <= size && n <= size - pos);
        return {offset + pos, n};
    }
    Range skip(std::uint64_t n) const {
        require(n <= size);
        return {offset + n, size - n};
    }
};
struct Box : Range {
    std::string type;
};
class File {
    std::ifstream stream;
    Range extent;

public:
    explicit File(const std::filesystem::path& file)
        : stream(file, std::ios::binary), extent{0, std::filesystem::file_size(file)} {
        require(bool(stream) && extent.size <= std::uint64_t(std::numeric_limits<std::streamoff>::max()));
    }
    Range all() const { return extent; }
    Bytes read(Range span) {
        extent.slice(span.offset, span.size);
        require(span.size <= std::numeric_limits<std::streamsize>::max());
        Bytes data(std::size_t(span.size), 0);
        stream.seekg(std::streamoff(span.offset));
        require(bool(stream.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()))));
        return data;
    }
    Box next(Range& area) {
        auto header = read(area.slice(0, 8));
        Reader r(header);
        std::uint64_t size = r.u32(), head = 8;
        auto tag = r.take(4);
        if (!size)
            size = area.size;
        else if (size == 1) {
            auto expanded = read(area.slice(8, 8));
            size = Reader(expanded).u64();
            head = 16;
        }
        require(size >= head && size <= area.size);
        Box out{area.slice(head, size - head), std::string(tag.begin(), tag.end())};
        area = area.skip(size);
        return out;
    }
    Box find(Range parent, std::string_view name, bool needed = true) {
        while (parent.size) {
            auto b = next(parent);
            if (b.type == name)
                return b;
        }
        require(!needed);
        return {};
    }
};
inline void annex_b(Bytes& dest, std::span<const std::uint8_t> payload, unsigned length_bytes) {
    require(length_bytes >= 1 && length_bytes <= 4);
    Reader input(payload);
    while (input.remaining()) {
        auto n = input.integer(length_bytes);
        require(n > 0);
        auto bytes = input.take(n);
        dest.insert(dest.end(), {0, 0, 0, 1});
        dest.insert(dest.end(), bytes.begin(), bytes.end());
    }
}
struct Sample {
    Range data;
    std::int64_t pts{};
    std::uint32_t duration{};
    std::size_t key{};
};
struct Track {
    std::string coding;
    std::uint32_t timescale{};
    std::vector<Sample> samples;
    std::vector<std::size_t> order;
    std::int64_t skip{};
    double begin{}, seconds{};
    unsigned width{}, height{}, rotation{}, length_size{}, matrix{};
    bool full_range{};
    Bytes config;
    bool video() const { return coding == "avc1" || coding == "avc3"; }
    std::size_t locate(double time) const;
    double time(std::size_t i) const { return begin + (double(samples[i].pts) - double(skip)) / timescale; }
};
struct Movie {
    Track video, audio;
    double duration{};
    explicit Movie(File&);
};
}  // namespace retas::studio::media::iso
