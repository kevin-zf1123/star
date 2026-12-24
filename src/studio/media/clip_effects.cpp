#include "clip_effects.hpp"
#include "clip_store.hpp"
#include "../../io/cel/attached_effects.hpp"
#include "../../document/layer_groups.hpp"

namespace retas::studio::media::clip_detail {
namespace {
// The layer UUID prevents an effect or live mask binding from moving
// to a different layer when a native editor reuses a numeric ID.
constexpr std::string_view key = "extrnlid535441524658535441434B0000000001";
static_assert(key.size() == 40);
constexpr std::size_t limit = 256 * 1024 * 1024;
bool attached(const DocumentData& d) {
    if (fx::attached(d))
        return true;
    for (auto& l : d.layers)
        if (l.appearance.mask_source || l.appearance.source_id || (l.appearance.mask && l.appearance.mask_inverted))
            return true;
    return std::ranges::any_of(d.groups, [](auto& g) { return g.mask && g.mask_inverted; });
}
struct Record {
    fx::Stack stack;
    std::uint64_t source_id{};
    std::optional<MaskSource> mask;
    bool inverted{};
    bool operator==(const Record&) const = default;
};
MaskSource read_link(Reader& r) {
    MaskSource source{};
    auto kind = r.u8(), channel = r.u8(), bank = r.u8();
    check(kind <= unsigned(MaskSource::Kind::Drawing) && channel <= unsigned(MaskSource::Channel::Blue) && bank <= 2);
    source.kind = MaskSource::Kind(kind);
    source.channel = MaskSource::Channel(channel);
    source.bank = std::int8_t(int(bank) - 1);
    source.id = r.u64();
    auto string = [&] {
        auto bytes = r.string();
        std::string name(bytes.begin(), bytes.end());
        check(folders::valid_name(name));
        return name;
    };
    source.track = string();
    source.drawing = string();
    check(source.kind == MaskSource::Kind::Drawing ? (!source.id && !source.drawing.empty())
                                                   : (source.id && source.drawing.empty() && source.track.empty()));
    return source;
}
}  // namespace
bool has_layer_graphs(const ImportedAnimation& book) {
    if (book.still && attached(*book.still))
        return true;
    for (auto& lane : book.tracks)
        for (auto& cell : lane.films)
            if (attached(cell.drawing))
                return true;
    return std::ranges::any_of(book.loose, [](const auto& f) { return attached(f.film.drawing); });
}
bool stored_layer_graphs(const Chunks& chunks) {
    return chunks.items.contains(key);
}
void read_layer_graphs(ReaderState& input) {
    auto it = input.chunks.items.find(key);
    if (it == input.chunks.items.end())
        return;
    check(it->second.size <= limit);
    auto data = input.chunks.read(it->second);
    Reader r(data);
    auto tag = r.bytes(8);
    bool links = tag == ascii("STARFX02");
    check(links || tag == ascii("STARFX01"));
    const auto count = r.i32();
    r.require_count(count, 16, 262144);
    std::set<Id> visited;
    for (int i = 0; i < count; ++i) {
        const auto id = r.u64();
        auto uid = r.string();
        check(id && id <= INT64_MAX && !uid.empty() && uid.size() <= 128 && visited.insert(Id(id)).second);
        auto source = links ? r.u64() : 0;
        auto flags = links ? r.u8() : 0;
        check(flags <= 3);
        auto mask = flags & 1 ? std::optional(read_link(r)) : std::nullopt;
        auto graph = r.section();
        auto at = input.nodes.find(Id(id));
        if (at == input.nodes.end() || at->second.uuid != std::string(uid.begin(), uid.end()))
            continue;
        auto& node = at->second;
        node.source_id = source;
        if (node.mask) {
            node.mask_source = std::move(mask);
            node.inverted_mask = (flags & 2) != 0;
        }
        node.effects = fx::decode_graph(graph.take(graph.remaining()), id);
    }
    check(!r.remaining());
}
void write_layer_graphs(ClipStore& file, const ClipLayout& layout, Chunks* previous) {
    std::map<Id, Record> records;
    auto bind = [&](Id cel, Id id, Record entry) {
        auto translate = [&](std::optional<MaskSource>& mask) {
            if (!mask || mask->kind != MaskSource::Kind::Group)
                return;
            if (auto group = layout.folders.find({cel, mask->id}); group != layout.folders.end())
                mask->id = group->second.id;
            else
                mask.reset();  // retain its last rendered coverage, never bind by an unrelated ID
        };
        translate(entry.mask);
        for (auto& node : entry.stack.nodes)
            translate(node.mask_source);
        auto [it, added] = records.try_emplace(id, std::move(entry));
        supports(added || entry == it->second);
    };
    for (auto& [_, entry] : layout.art) {
        const auto& a = entry.saved.appearance;
        const bool inverted = a.mask && a.mask_inverted;
        const bool metadata = a.source_id || a.mask_source || inverted;
        if (!metadata && entry.native && a.effects == entry.native->original)
            continue;
        if (metadata || a.effects.adjustment || !a.effects.nodes.empty() ||
            (entry.native && !entry.native->original.nodes.empty()))
            bind(entry.address[1], entry.address[0], {a.effects, a.source_id, a.mask_source, inverted});
    }
    for (auto& [address, entry] : layout.folders) {
        const auto& folder = entry.saved;
        auto inverted = folder.mask && folder.mask_inverted;
        if (!folder.effects.nodes.empty() || inverted)
            bind(address.first, entry.id, {folder.effects, 0, {}, inverted});
    }
    if (records.empty()) {
        if (previous && previous->items.contains(key))
            file.replace_external(key, {});
        return;
    }
    supports(records.size() <= 262144);
    Writer data;
    data.raw(ascii("STARFX02"));
    data.u32(unsigned(records.size()));
    for (const auto& [id, entry] : records) {
        Query row(file.db(), "SELECT LayerUuid FROM Layer WHERE MainId=?");
        row.bind(1, id);
        supports(id > 0 && row.step());
        auto uuid = row.text("LayerUuid");
        supports(!uuid.empty() && uuid.size() <= 128 && !row.step());
        data.u64(id);
        data.string(uuid);
        data.u64(entry.source_id);
        data.u8(unsigned(bool(entry.mask)) | unsigned(entry.inverted) << 1);
        if (entry.mask) {
            auto& m = *entry.mask;
            data.u8(unsigned(m.kind));
            data.u8(unsigned(m.channel));
            data.u8(unsigned(m.bank + 1));
            data.u64(m.id);
            data.string(m.track);
            data.string(m.drawing);
        }
        data.section(fx::encode_graph(entry.stack, id));
        supports(data.data.size() <= limit);
    }
    file.replace_external(key, data.data);
}
}  // namespace retas::studio::media::clip_detail
