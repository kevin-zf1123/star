#include "sut_material.hpp"
#include "retas/capacity.hpp"
#include <nlohmann/json.hpp>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <numeric>
#include <optional>
#include <set>

namespace retas::brush::sut {
namespace {
using J = nlohmann::ordered_json;
using Buffer = std::vector<std::uint8_t>;
void check(bool v) {
    if (!v)
        throw std::invalid_argument("brush.sut_material");
}
std::size_t octal(View field) {
    auto* first = reinterpret_cast<const char*>(field.data());
    auto* last = first + field.size();
    while (first != last && *first == ' ')
        ++first;
    std::size_t n{};
    auto [end, error] = std::from_chars(first, last, n, 8);
    check(error == std::errc{} && std::all_of(end, last, [](char c) { return c == ' ' || c == '\0'; }));
    return n;
}
View tar_member(View file, std::string_view name) {
    // Only read the material member. Archive entries never become paths.
    Reader blocks(file);
    while (blocks.remaining() >= 512) {
        auto h = blocks.take(512);
        if (!h.front())
            break;
        std::size_t checksum{};
        for (std::size_t i = 0; i < h.size(); ++i)
            checksum += (i >= 148 && i < 156) ? 32 : h[i];
        check(octal(h.subspan(148, 8)) == checksum);
        const auto size = octal(h.subspan(124, 12));
        auto data = blocks.take(size);
        blocks.take((512 - size % 512) % 512);
        if (h[156] != '0' && h[156] != 0)
            continue;
        std::string_view path(reinterpret_cast<const char*>(h.data()), 100);
        if (auto nul = path.find('\0'); nul != path.npos)
            path = path.substr(0, nul);
        if (path == name)
            return data;
    }
    throw MissingMaterial();
}
View material_pages(View data) {
    constexpr std::uint8_t signature[]{137, 'C', '2', 'F', 13, 10, 26, 10};
    Reader in(data, Endian::Little);
    check(std::ranges::equal(in.take(8), signature));
    std::vector<View> blocks;
    while (in.remaining()) {
        const auto n = in.u32();
        auto tag = in.take(4);
        auto value = in.take(n);
        auto sum = crc32(0, tag.data(), 4);
        check(in.u32() == crc32(sum, value.data(), n));
        if (std::memcmp(tag.data(), "dATA", 4) == 0)
            blocks.push_back(value);
    }
    check(blocks.size() == 2 && blocks[0].size() == 5130 && blocks[1].size() > 2);
    return blocks[1].subspan(2);
}
std::uint64_t varint(Reader& input) {
    std::uint64_t value{};
    for (int i = 0; i < 8; ++i) {
        auto c = input.u8();
        value = (value << 7) | (c & 127);
        if (!(c & 128))
            return value;
    }
    return (value << 8) | input.u8();
}

// The second C2F chunk contains table leaf records and their overflow
// pages. Page numbers are one-based in a space with a 5120-byte prefix.
struct Pages {
    View data;
    std::size_t page_size;
    static constexpr std::size_t prefix = 5120;
    std::size_t count() const { return (prefix + data.size()) / page_size; }
    View page(std::size_t index) const {
        if (!index || index > count())
            return {};
        const auto offset = (index - 1) * page_size;
        if (offset < prefix)
            return {};
        return data.subspan(offset - prefix, page_size);
    }
    std::size_t inline_bytes(std::uint64_t size) const {
        if (size <= page_size - 35)
            return std::size_t(size);
        const auto least = (page_size - 12) * 32 / 255 - 23;
        const auto n = least + (size - least) % (page_size - 4);
        return n <= page_size - 35 ? std::size_t(n) : least;
    }
    // A smaller page can be mistaken for a large one when its address is
    // aligned to both sizes. Check the end of the last cell on each leaf
    // before following any overflow links or choosing a raster resolution.
    std::size_t complete_leaves() const {
        if ((prefix + data.size()) % page_size)
            return 0;
        std::size_t hits = 0;
        for (std::size_t i = 1; i <= count(); ++i) {
            auto leaf = page(i);
            if (leaf.empty() || leaf[0] != 13 || leaf[7] > 60)
                continue;
            Reader directory(leaf.subspan(3));
            const auto cells = directory.u16(), start = directory.u16();
            if (!cells || start < 8 + cells * 2 || start >= page_size)
                continue;
            directory.u8();
            unsigned last = 0;
            for (unsigned k = 0; k < cells; ++k) {
                const auto offset = directory.u16();
                if (offset < start || offset >= page_size - 1) {
                    last = 0;
                    break;
                }
                last = std::max(last, unsigned(offset));
            }
            if (!last)
                continue;
            try {
                Reader cell(leaf.subspan(last));
                auto bytes = varint(cell);
                (void)varint(cell);
                if (!bytes || bytes > data.size())
                    continue;
                auto n = inline_bytes(bytes);
                if (n + (n < bytes ? 4 : 0) == cell.remaining())
                    ++hits;
            } catch (const FormatError&) {
                // A misaligned page header can point inside another record.
            }
        }
        return hits;
    }
    Buffer payload(View cell) const {
        Reader in(cell);
        const auto size = varint(in);
        (void)varint(in);
        if (!size || size > data.size())
            return {};
        const auto local = inline_bytes(size);
        auto start = in.take(local);
        Buffer result(start.begin(), start.end());
        std::set<std::uint32_t> visited;
        while (result.size() < size) {
            auto index = in.u32();
            auto rest = page(index);
            if (rest.empty() || !visited.insert(index).second)
                return {};
            in = Reader(rest);
            auto bytes = rest.subspan(4, std::min<std::size_t>(size - result.size(), page_size - 4));
            result.insert(result.end(), bytes.begin(), bytes.end());
        }
        return result;
    }
    void visit(auto&& accept) const {
        if ((prefix + data.size()) % page_size)
            return;
        for (std::size_t i = 1; i <= count(); ++i) {
            auto leaf = page(i);
            if (leaf.empty() || leaf[0] != 13)
                continue;
            const auto cells = Reader(leaf.subspan(3)).u16();
            if (!cells || cells > (page_size - 8) / 2)
                continue;
            Reader directory(leaf.subspan(8));
            for (unsigned k = 0; k < cells; ++k) {
                const auto offset = directory.u16();
                if (offset < 8 + cells * 2 || offset >= page_size - 1)
                    continue;
                Buffer row;
                try {
                    row = payload(leaf.subspan(offset));
                } catch (const FormatError&) {
                    continue;
                }
                if (!row.empty())
                    accept(View(row));
            }
        }
    }
};
Buffer marker(std::string_view text) {
    Buffer result;
    for (auto c : text) {
        result.push_back(0);
        result.push_back(c);
    }
    return result;
}
View after(View row, const Buffer& tag) {
    auto position = std::search(row.begin(), row.end(), tag.begin(), tag.end());
    if (position == row.end())
        return {};
    return row.subspan(std::size_t(position - row.begin()) + tag.size());
}
constexpr std::size_t side = 256, area = side * side;
struct Tile {
    View compressed;
    unsigned length{};
    unsigned channels() const { return length == 2 * area || length == area / 4 ? 1u : length == 5 * area ? 3u : 0u; }
    Buffer inflate(Buffer& tones, unsigned channels) const {
        check(length == area / 8 || length == area / 4 || length == area || length == 2 * area || length == 5 * area);
        Buffer raw(length);
        uLongf count = length;
        auto consumed = static_cast<uLong>(compressed.size());
        check(uncompress2(raw.data(), &count, compressed.data(), &consumed) == Z_OK && consumed == compressed.size() &&
              count == length);
        if (length == area / 4) {
            Buffer alpha(area);
            if (channels)
                tones.resize(area);
            for (std::size_t i = 0; i < area; ++i) {
                auto bit = 128u >> (i % 8);
                auto a = raw[i / 8] & bit;
                auto color = raw[area / 8 + i / 8] & bit;
                alpha[i] = (a && (channels || !color)) ? 255 : 0;
                if (channels)
                    tones[i] = color ? 255 : 0;
            }
            return alpha;
        }
        if (length == area)
            return raw;
        if (channels) {
            // The ink plane is straight alpha. Gray or BGRx values are
            // independent of it, including the white end of a two-tone tip.
            if (channels == 1) {
                tones.assign(raw.begin() + area, raw.end());
            } else {
                tones.resize(3 * area);
                for (std::size_t i = 0; i < area; ++i) {
                    auto* color = raw.data() + area + 4 * i;
                    tones[3 * i] = color[2];
                    tones[3 * i + 1] = color[1];
                    tones[3 * i + 2] = color[0];
                }
            }
            raw.resize(area);
            return raw;
        }
        Buffer mask(area);
        for (std::size_t i = 0; i < area; ++i) {
            if (length == area / 8)
                mask[i] = raw[i / 8] & (128u >> (i % 8)) ? 255 : 0;
            else if (length == 2 * area)
                mask[i] = raw[i] * (255 - raw[i + area]) / 255;
            else {
                auto* color = raw.data() + area + 4 * i;
                auto tone = (29 * color[0] + 150 * color[1] + 77 * color[2] + 128) >> 8;
                mask[i] = (raw[i] * (255 - tone) + 127) / 255;
            }
        }
        return mask;
    }
};
struct Material {
    unsigned width{}, height{};
    Buffer pixels, tones;
    unsigned channels{};
    void read(View row, bool tip) {
        static const auto parameter = marker("Parameter");
        static const auto begin = marker("BlockDataBeginChunk");
        static const auto end = marker("BlockDataEndChunk");
        auto body = after(row, parameter);
        if (body.size() < 16)
            return;
        Reader in(body);
        auto w = in.u32(), h = in.u32(), cols = in.u32(), rows = in.u32();
        const auto total = std::uint64_t(w) * h;
        if (!w || !h || total <= pixels.size() || w > INT_MAX || h > INT_MAX || (w - 1) / side + 1 != cols ||
            (h - 1) / side + 1 != rows)
            return;
        const auto n = std::uint64_t(rows) * cols;
        if (n > row.size() / (begin.size() + 24 + end.size()))
            return;
        std::vector<Tile> tiles(n);
        std::vector<bool> seen(n);
        unsigned depth{};
        unsigned populated{};
        for (std::size_t k = 0; k < n; ++k) {
            auto header = after(row, begin);
            if (header.empty())
                return;
            Reader block(header);
            const auto index = block.u32(), size = block.u32();
            check(index < n && !seen[index] && block.u32() == side && block.u32() == side);
            seen[index] = true;
            const auto present = block.u32(), bytes = block.u32();
            check(present <= 1);
            if (present) {
                auto length = Reader(block.take(4), Endian::Little).u32();
                check(length && bytes >= 4 && length == bytes - 4);
                tiles[index] = {block.take(length), size};
                block.take(4);
                if (tip) {
                    const auto channels = tiles[index].channels();
                    check(!populated || depth == channels);
                    depth = channels;
                }
                ++populated;
            }
            check(std::ranges::equal(block.take(end.size()), end));
            row = header.subspan(block.offset());
        }
        if (!populated)
            return;
        const auto limit = std::min<std::uint64_t>(capacity::bytes, std::numeric_limits<uInt>::max());
        check(total <= limit / std::max(depth, 1u));
        Buffer result, colors, block_colors;
        // Append rows only after their blocks have actually decoded.
        // Keep partial right/bottom edges and absent blocks distinct.
        for (std::size_t y = 0; y < rows; ++y) {
            const auto lines = std::min<std::size_t>(side, h - y * side);
            const auto pos = result.size();
            for (std::size_t x = 0; x < cols; ++x) {
                auto& tile = tiles[y * cols + x];
                if (tile.compressed.empty())
                    continue;
                const auto raw = tile.inflate(block_colors, depth);
                if (result.size() == pos) {
                    result.resize(pos + lines * w);
                    if (depth)
                        colors.resize(result.size() * depth, 255);
                }
                const auto count = std::min<std::size_t>(side, w - x * side);
                for (std::size_t v = 0; v < lines; ++v) {
                    const auto dest = pos + v * w + x * side;
                    std::copy_n(raw.data() + v * side, count, result.data() + dest);
                    if (depth)
                        std::copy_n(block_colors.data() + v * side * depth, count * depth,
                                    colors.data() + dest * depth);
                }
            }
            result.resize(pos + lines * w);
            if (depth)
                colors.resize(result.size() * depth, 255);
        }
        width = w;
        height = h;
        pixels = std::move(result);
        tones = std::move(colors);
        channels = depth;
    }
};
}  // namespace
std::vector<std::string> links(View input) {
    std::vector<std::string> result;
    if (input.empty())
        return result;
    // Resource arrays mix length fields with UTF-16LE labels. Keep only
    // complete resource tokens, never use a brush-supplied path on disk.
    for (std::size_t i = 0; i + 3 < input.size(); i += 2) {
        if (input[i] != '.' || input[i + 1] || input[i + 2] != ':' || input[i + 3])
            continue;
        std::string path;
        for (i += 4; i + 1 < input.size() && !input[i + 1]; i += 2) {
            const auto c = input[i];
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ':' || c == '-' ||
                c == '_') {
                path += char(c);
            } else if (c == '.' && i + 12 <= input.size() && path.find(":material") != path.npos) {
                constexpr std::uint8_t ending[]{'.', 0, 'l', 0, 'a', 0, 'y', 0, 'e', 0, 'r', 0};
                if (std::ranges::equal(input.subspan(i, 12), ending))
                    result.push_back(path + ".layer");
                break;
            } else
                break;
        }
    }
    if (result.empty())
        throw MissingMaterial();
    return result;
}
Image read_image_blocks(View parameter_and_tiles, bool tip) {
    Material material;
    material.read(parameter_and_tiles, tip);
    if (material.pixels.empty())
        return {};
    auto image = std::make_shared<Mask>();
    image->width = int(material.width);
    image->height = int(material.height);
    image->pixels = std::move(material.pixels);
    image->tones = std::move(material.tones);
    return image;
}
J unpack_material(View archive, std::string_view item, bool tip) {
    auto data = material_pages(tar_member(archive, item));
    Material material;
    std::array<std::pair<std::size_t, unsigned>, 4> layouts{};
    std::size_t index = 0;
    for (auto bytes : {4096u, 1024u, 2048u, 8192u})
        layouts[index++] = {Pages{data, bytes}.complete_leaves(), bytes};
    std::stable_sort(layouts.begin(), layouts.end(), [](auto a, auto b) { return a.first > b.first; });
    for (auto [leaves, page_size] : layouts) {
        if (leaves < layouts.front().first)
            break;
        Pages{data, page_size}.visit([&](View row) { material.read(row, tip); });
        if (!material.pixels.empty())
            break;
    }
    check(!material.pixels.empty());
    auto encode = [](const Buffer& plane) {
        auto size = compressBound(static_cast<uLong>(plane.size()));
        check(size >= plane.size());
        Buffer encoded(size);
        check(compress2(encoded.data(), &size, plane.data(), static_cast<uLong>(plane.size()), Z_DEFAULT_COMPRESSION) ==
              Z_OK);
        encoded.resize(size);
        return J::binary(std::move(encoded));
    };
    J image = {{"width", material.width}, {"height", material.height}, {"pixels", encode(material.pixels)}};
    if (material.channels) {
        image["channels"] = material.channels;
        image["tones"] = encode(material.tones);
    }
    return image;
}
}  // namespace retas::brush::sut
