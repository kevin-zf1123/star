#include "clip_look.hpp"
#include "clip_layout.hpp"
#include "clip_store.hpp"

namespace retas::studio::media::clip_detail {
namespace {
// Native visibility and opacity stay on the actual layer. This optional
// external resource stores only STAR display controls (per-hold eyes, tint,
// and the split between the source opacity and the track multiplier).
constexpr std::string_view key = "extrnlid53544152545241434B4C4F4F4B000001";
static_assert(key.size() == 40);
constexpr std::size_t max_bytes = 32u * 1024 * 1024;
struct Entry {
    std::string uuid;
    unsigned base{}, applied{};
    StageLook look;
};
using Bindings = std::map<std::pair<Id, Id>, Entry>;
Bindings decode(Chunks& chunks) {
    auto it = chunks.items.find(key);
    if (it == chunks.items.end())
        return {};
    check(it->second.size <= max_bytes);
    auto bytes = chunks.read(it->second);
    Reader in(bytes);
    check(in.bytes(8) == ascii("STARLOOK") && in.u32() == 1);
    const auto count = in.i32();
    in.require_count(count, 33, 262144);
    Bindings out;
    unsigned remaining = 1'000'000;
    for (int i = 0; i < count; ++i) {
        auto page = in.u64(), layer = in.u64();
        check(page && page <= INT64_MAX && layer && layer <= INT64_MAX);
        auto [entry, added] = out.try_emplace({Id(page), Id(layer)});
        check(added);
        auto& value = entry->second;
        auto uuid = in.string();
        check(uuid.size() <= 128);
        value.uuid.assign(uuid.begin(), uuid.end());
        value.base = in.u16();
        value.applied = in.u16();
        auto& look = value.look;
        look.opacity = in.u8();
        auto eye = in.u8();
        look.mode = PreviewReferenceMode(in.u8());
        auto tint = in.u32();
        check(value.base <= 256 && value.applied <= 256 && look.opacity <= 100 && eye <= 2 &&
              look.mode <= PreviewReferenceMode::Halftone && (tint <= 0xffffff || tint == UINT32_MAX));
        check((value.base * look.opacity + 50) / 100 == value.applied);
        if (eye)
            look.visible = eye == 2;
        if (tint != UINT32_MAX)
            look.tint = tint;
        const int changes = in.i32();
        in.require_count(changes, 5, remaining);
        remaining -= changes;
        for (int j = 0; j < changes; ++j) {
            const auto frame = in.u32();
            const int flag = int(in.u8()) - 1;
            check(frame <= INT32_MAX && flag <= 1 && look.changes.emplace(frame, flag).second);
        }
    }
    check(!in.remaining());
    return out;
}
void encode(Writer& out, Id page, Id id, const Entry& entry) {
    out.u64(page);
    out.u64(id);
    out.string(entry.uuid);
    out.u16(entry.base);
    out.u16(entry.applied);
    const auto& look = entry.look;
    out.u8(look.opacity);
    out.u8(look.visible ? (*look.visible ? 2 : 1) : 0);
    out.u8(unsigned(look.mode));
    out.u32(look.tint.value_or(UINT32_MAX));
    out.u32(std::uint32_t(look.changes.size()));
    for (auto [at, eye] : look.changes) {
        out.u32(at);
        out.u8(eye + 1);
    }
}
}  // namespace

TrackLooks read_track_looks(ReaderState& file) {
    Bindings entries;
    try {
        entries = decode(file.chunks);
    } catch (const std::runtime_error&) {
        // A damaged optional resource must not prevent opening native art.
        return {};
    }
    TrackLooks result;
    std::map<Id, unsigned> restore;
    for (auto& [address, entry] : entries) {
        auto it = file.nodes.find(address.second);
        if (it == file.nodes.end() || it->second.uuid != entry.uuid)
            continue;
        const auto& native = it->second;
        // CSP may have changed these since the last export.
        if (entry.look.visible)
            entry.look.visible = native.visible;
        if (entry.applied == native.opacity)
            restore.emplace(address.second, entry.base);
        else
            entry.look.opacity = 100;
        result.emplace(address, std::move(entry.look));
    }
    for (auto [layer, base] : restore)
        file.nodes.at(layer).opacity = base;
    return result;
}

bool write_track_looks(ClipStore& file, const ClipLayout& layout, Chunks* original) {
    const bool previous = original && original->items.contains(key);
    if (layout.stages.empty() && !previous)
        return false;
    Bindings before;
    if (previous) {
        try {
            before = decode(*original);
        } catch (const std::runtime_error&) {
            // Never replace an unknown version or another producer's data.
            if (std::ranges::any_of(layout.stages, [](const auto& stage) {
                    return std::ranges::any_of(stage.nodes, [](const auto& n) { return n.look != StageLook{}; });
                }))
                throw CopyRequired();
            return false;
        }
    }
    std::map<Id, Entry> bases;
    for (auto& [address, entry] : before)
        bases.try_emplace(address.second, std::move(entry));
    std::map<Id, Entry> native;
    Writer body;
    unsigned count = 0, remaining = 1'000'000;
    bool changed = false;
    for (std::size_t i = 0; i < layout.stages.size(); ++i) {
        const auto page = layout.pages.at(i);
        for (const auto& node : layout.stages[i].nodes) {
            const auto id = node.source;
            if (node.group() || !id || (node.look == StageLook{} && !bases.contains(id)))
                continue;
            auto [it, first] = native.try_emplace(id);
            auto& entry = it->second;
            if (first) {
                Query row(file.db(), "SELECT LayerOpacity,LayerVisibility,LayerUuid FROM Layer WHERE MainId=?");
                row.bind(1, id);
                supports(row.step());
                entry.uuid = row.text("LayerUuid");
                entry.base = unsigned(row.integer("LayerOpacity", 256));
                const auto current = entry.base;
                const bool visible = row.integer("LayerVisibility", 1) & 1;
                supports(!row.step() && current <= 256 && entry.uuid.size() <= 128);
                auto pri = bases.find(id);
                if (pri != bases.end() && pri->second.uuid == entry.uuid && pri->second.applied == current)
                    entry.base = pri->second.base;
                entry.applied = (entry.base * node.look.opacity + 50) / 100;
                if (entry.applied != current) {
                    supports(file.change("UPDATE Layer SET LayerOpacity=? WHERE MainId=?", entry.applied, id) == 1);
                    changed = true;
                }
                if (node.look.visible && *node.look.visible != visible) {
                    supports(file.change("UPDATE Layer SET LayerVisibility=(LayerVisibility & ~1) | ? WHERE MainId=?",
                                         int(*node.look.visible), id) == 1);
                    changed = true;
                }
            }
            if (node.look == StageLook{})
                continue;
            entry.look = node.look;
            supports(page > 0 && id > 0 && ++count <= 262144 && entry.look.changes.size() <= remaining);
            remaining -= unsigned(entry.look.changes.size());
            encode(body, page, id, entry);
            supports(body.data.size() <= max_bytes - 16);
        }
    }
    if (count) {
        Writer out;
        out.raw(ascii("STARLOOK"));
        out.u32(1);
        out.u32(count);
        out.raw(body.data);
        file.replace_external(key, out.data);
    } else if (previous)
        file.replace_external(key, {});
    return changed;
}
}  // namespace retas::studio::media::clip_detail
