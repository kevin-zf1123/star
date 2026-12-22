#include "isom.hpp"
#include <cmath>
#include <numeric>

namespace retas::studio::media::iso {
namespace {
struct Clock {
    unsigned scale;
    std::uint64_t duration;
    explicit Clock(const Bytes& data) {
        Reader r(data);
        const auto version = r.u8();
        supported(version <= 1);
        r.take(version ? 19 : 11);
        scale = r.u32();
        duration = r.integer(version ? 8 : 4);
        require(scale);
    }
};
void edits(Track& t, const Bytes& data, const Clock& movie) {
    Reader r(data);
    auto v = r.u8();
    supported(v <= 1);
    r.take(3);
    const auto n = r.u32();
    supported(n > 0 && n <= 2);
    for (unsigned i = 0; i < n; ++i) {
        auto length = double(r.integer(v ? 8 : 4)) / movie.scale;
        auto start = v ? std::bit_cast<std::int64_t>(r.u64()) : std::int64_t(r.i32());
        supported(r.u32() == 65536u);
        if (i + 1 < n) {
            supported(start == -1);
            t.begin = length;
        } else {
            supported(start >= 0);
            t.skip = start;
            if (length > 0)
                t.seconds = length;
        }
    }
}
std::span<const std::uint8_t> descriptor(Reader& r, unsigned expected) {
    supported(r.u8() == expected);
    unsigned size{};
    for (unsigned i = 0; i < 4; ++i) {
        auto byte = r.u8();
        size = (size << 7) | (byte & 127);
        if (!(byte & 128))
            return r.take(size);
    }
    throw std::runtime_error("media.invalid");
}
void setup_aac(Track& t, const Bytes& bytes) {
    Reader root(bytes);
    root.take(4);
    Reader es(descriptor(root, 3));
    es.take(2);
    const auto flags = es.u8();
    if (flags & 128)
        es.take(2);
    if (flags & 64)
        es.take(es.u8());
    if (flags & 32)
        es.take(2);
    Reader decoder(descriptor(es, 4));
    const auto object = decoder.u8();
    supported(object == 0x40 || object == 0x66 || object == 0x67 || object == 0x68);
    decoder.take(12);
    auto asc = descriptor(decoder, 5);
    require(!asc.empty());
    t.config.assign(asc.begin(), asc.end());
}
void setup_video(Track& t, const Bytes& bytes) {
    Reader r(bytes);
    supported(r.u8() == 1);
    r.take(3);
    t.length_size = (r.u8() & 3) + 1;
    for (int i = 0; i < 2; ++i) {
        auto n = r.u8() & (i ? 255 : 31);
        for (int j = 0; j < n; ++j) {
            auto data = r.take(r.u16());
            t.config.insert(t.config.end(), {0, 0, 0, 1});
            t.config.insert(t.config.end(), data.begin(), data.end());
        }
    }
    supported(!t.config.empty() || t.coding == "avc3");
}
void description(File& file, Track& t, Box info, Box tkhd) {
    auto children = info.skip(8);
    auto codec = file.next(children);
    supported(children.size == 0);
    t.coding = codec.type;
    if (t.video()) {
        auto size = file.read(codec.slice(24, 4));
        Reader r(size);
        t.width = r.u16();
        t.height = r.u16();
        require(t.width && t.height);
        auto config = codec.skip(78);
        setup_video(t, file.read(file.find(config, "avcC")));
        if (auto color = file.find(config, "colr", false); color.size >= 10) {
            auto bytes = file.read(color.slice(0, std::min<std::uint64_t>(color.size, 11)));
            Reader value(bytes);
            auto tag = value.u32();
            if (tag == 0x6e636c78u || tag == 0x6e636c63u) {
                value.take(4);
                t.matrix = value.u16();
                if (value.remaining() && tag == 0x6e636c78u)
                    t.full_range = (value.u8() & 128) != 0;
            }
        }
        auto header = file.read(tkhd);
        Reader m(header);
        auto version = m.u8();
        m.take(version ? 51 : 39);
        auto a = m.i32(), b = m.i32();
        m.take(4);
        auto c = m.i32(), d = m.i32();
        if (!a && !d && b == 65536 && c == -65536)
            t.rotation = 90;
        else if (a == -65536 && d == -65536 && !b && !c)
            t.rotation = 180;
        else if (!a && !d && b == -65536 && c == 65536)
            t.rotation = 270;
        else
            supported(a == 65536 && d == 65536 && !b && !c);
    } else {
        supported(t.coding == "mp4a");
        auto h = file.read(codec.slice(8, 2));
        auto v = Reader(h).u16();
        supported(v <= 1);
        auto audio = codec.skip(v ? 44 : 28);
        auto params = file.find(audio, "esds", false);
        if (!params.size)
            params = file.find(file.find(audio, "wave"), "esds");
        setup_aac(t, file.read(params));
    }
}
void sizes(File& file, Track& t, Box stbl) {
    auto bytes = file.read(file.find(stbl, "stsz"));
    Reader r(bytes);
    r.take(4);
    const auto size = r.u32(), count = r.u32();
    require(count && (size ? std::uint64_t(size) * count <= file.all().size : count <= r.remaining() / 4));
    t.samples.resize(count);
    for (auto& s : t.samples) {
        s.data.size = size ? size : r.u32();
        require(s.data.size && s.data.size <= std::numeric_limits<int>::max());
    }
}
void offsets(File& file, Track& t, Box stbl, std::span<const Range> payloads) {
    auto offsets = file.find(stbl, "stco", false);
    const int size = offsets.size ? 4 : 8;
    if (!offsets.size)
        offsets = file.find(stbl, "co64");
    auto raw = file.read(offsets);
    Reader r(raw);
    r.take(4);
    auto n = r.u32();
    require(n && n <= r.remaining() / size);
    auto groups = file.read(file.find(stbl, "stsc"));
    Reader runs(groups);
    runs.take(4);
    auto changes = runs.u32();
    require(changes && changes <= runs.remaining() / 12);
    auto next = runs.u32();
    require(next == 1);
    std::size_t i = 0;
    unsigned per = 0;
    for (std::uint64_t k = 1; k <= n; ++k) {
        if (k == next) {
            per = runs.u32();
            require(per && runs.u32() == 1);
            next = --changes ? runs.u32() : 0;
            require(!changes || (next > k && next <= n));
        }
        std::uint64_t offset = r.integer(size);
        require(per <= t.samples.size() - i);
        auto region = std::upper_bound(payloads.begin(), payloads.end(), offset,
                                       [](auto x, auto& span) { return x < span.offset; });
        require(region != payloads.begin());
        auto bound = *std::prev(region);
        for (unsigned j = 0; j < per; ++j) {
            auto& s = t.samples[i++];
            s.data = bound.slice(offset - bound.offset, s.data.size);
            offset += s.data.size;
        }
    }
    require(i == t.samples.size() && !changes);
}
void timestamps(File& file, Track& t, Box table) {
    for (bool composition : {false, true}) {
        auto timing = file.find(table, composition ? "ctts" : "stts", !composition);
        if (!timing.size)
            continue;
        auto run = file.read(timing);
        Reader r(run);
        auto version = r.u8();
        supported(version <= 1);
        r.take(3);
        auto n = r.u32();
        require(n <= r.remaining() / 8);
        std::size_t i = 0;
        std::int64_t decode = 0;
        for (unsigned row = 0; row < n; ++row) {
            auto count = r.u32(), value = r.u32();
            require(count && count <= t.samples.size() - i);
            if (!composition)
                require(value);
            for (unsigned j = 0; j < count; ++j) {
                auto& s = t.samples[i++];
                if (!composition) {
                    s.pts = decode;
                    s.duration = value;
                    require(decode <= INT64_MAX - value);
                    decode += value;
                } else {
                    auto delta = version ? std::int64_t(std::bit_cast<std::int32_t>(value)) : std::int64_t(value);
                    require(delta <= 0 || s.pts <= INT64_MAX - delta);
                    s.pts += delta;
                }
            }
        }
        require(i == t.samples.size());
    }
    t.order.resize(t.samples.size());
    std::iota(t.order.begin(), t.order.end(), std::size_t{});
    std::stable_sort(t.order.begin(), t.order.end(),
                     [&](auto a, auto b) { return t.samples[a].pts < t.samples[b].pts; });
    auto sync = file.find(table, "stss", false);
    if (!sync.size) {
        for (std::size_t i = 0; i < t.samples.size(); ++i)
            t.samples[i].key = i;
    } else {
        auto bytes = file.read(sync);
        Reader r(bytes);
        r.take(4);
        auto n = r.u32();
        require(n && n <= r.remaining() / 4);
        std::size_t last = 0;
        for (unsigned j = 0; j < n; ++j) {
            auto k = r.u32();
            require(k && k <= t.samples.size() && (j ? k - 1 > last : k == 1));
            if (j)
                for (std::size_t i = last; i < k - 1; ++i)
                    t.samples[i].key = last;
            last = k - 1;
        }
        for (std::size_t i = last; i < t.samples.size(); ++i)
            t.samples[i].key = last;
    }
}
}  // namespace
std::size_t Track::locate(double time) const {
    const auto marker = std::round((time - begin) * timescale) + double(skip);
    auto it = std::upper_bound(order.begin(), order.end(), marker,
                               [&](double key, std::size_t index) { return key < double(samples[index].pts); });
    return it == order.begin() ? order.front() : *std::prev(it);
}
Movie::Movie(File& file) {
    auto top = file.all();
    Box main;
    std::vector<Range> payloads;
    while (top.size) {
        auto b = file.next(top);
        if (b.type == "moov")
            main = b;
        if (b.type == "mdat")
            payloads.push_back(b);
        supported(b.type != "moof");
    }
    require(main.size && !payloads.empty());
    Clock clock(file.read(file.find(main, "mvhd")));
    Range inside = main;
    while (inside.size) {
        auto box = file.next(inside);
        if (box.type != "trak")
            continue;
        auto mdia = file.find(box, "mdia");
        auto handler = file.read(file.find(mdia, "hdlr").slice(8, 4));
        auto target = handler == ascii("vide") ? &video : handler == ascii("soun") ? &audio : nullptr;
        if (!target || !target->samples.empty())
            continue;
        auto tkhd = file.find(box, "tkhd");
        if (!(file.read(tkhd.slice(3, 1))[0] & 1))
            continue;
        auto& t = *target;
        Clock media(file.read(file.find(mdia, "mdhd")));
        t.timescale = media.scale;
        t.seconds = double(media.duration) / t.timescale;
        if (auto edts = file.find(box, "edts", false); edts.size) {
            if (auto edit = file.find(edts, "elst", false); edit.size)
                edits(t, file.read(edit), clock);
        }
        auto table = file.find(file.find(mdia, "minf"), "stbl");
        description(file, t, file.find(table, "stsd"), tkhd);
        require(t.video() == (target == &video));
        sizes(file, t, table);
        offsets(file, t, table, payloads);
        timestamps(file, t, table);
        require(t.seconds > 0 && t.seconds < static_cast<double>(INT64_MAX) / 48000 - t.begin);
        duration = std::max(duration, t.begin + t.seconds);
    }
    // Match the picture presentation range. Audio priming and trailing
    // padding can otherwise introduce one more empty timeline cell.
    if (video.video())
        duration = video.begin + video.seconds;
    supported(duration > 0);
}
}  // namespace retas::studio::media::iso
