#include "media/clip_media.hpp"
#include "clip_layout.hpp"
#include "media/clip_timing.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <utility>

namespace retas::studio::media::clip_detail {
namespace {
struct Item {
    Id id{}, bank{}, binary{};
    std::string caption, extension, method;
    Bytes path;
    bool audio{};
};
struct Object {
    std::string item, name;
    bool visible{};
};
using ObjectKey = std::pair<Id, std::string>;
std::string key(std::string id) {
    std::erase(id, '-');
    return ascii_lower(id);
}
std::string decode_path(const Bytes& data) {
    supports(!data.empty() && data.size() <= 65536);
    // CanvasItem stores big-endian UTF-16 path units with an AA byte
    // mask. Accept ordinary UTF-16 and text fields from other producers.
    const bool masked = data.size() % 2 == 0 && data[0] == 0xaa;
    if (!masked && data[0] != 0 && data[0] != 0xfe && data[0] != 0xff) {
        std::string text(data.begin(), data.end());
        if (text.back() == '\0')
            text.pop_back();
        return text;
    }
    supports(data.size() % 2 == 0);
    const bool little = data[0] == 0xff && data[1] == 0xfe;
    std::u16string path;
    for (std::size_t i = 0; i < data.size(); i += 2) {
        auto c = char16_t((unsigned(data[i + little]) << 8) | data[i + !little]);
        if (masked)
            c ^= 0xaaaa;
        if (i == 0 && c == 0xfeff)
            continue;
        if (c || i + 2 != data.size())
            path.push_back(c);
    }
    return utf8(fs::path(path));
}
fs::path linked_file(const fs::path& parent, const Bytes& field) {
    auto text = decode_path(field);
    std::replace(text.begin(), text.end(), '\\', '/');
    supports(!text.empty() && text.find('\0') == text.npos && !text.starts_with("//") && text.find("://") == text.npos);
    const bool drive = text.size() > 2 && text[1] == ':' && text[2] == '/' &&
                       ((text[0] >= 'A' && text[0] <= 'Z') || (text[0] >= 'a' && text[0] <= 'z'));
    supports(text.find(':', drive ? 2 : 0) == text.npos);
    auto file = path_of(text).lexically_normal();
    supports(media_extension(file) && !file.filename().empty());
    if (!drive && !text.starts_with('/'))
        file = (parent / file).lexically_normal();
    // A moved project may have its media beside it. Never search other
    // directories or launch a network request for a missing reference.
    auto local = [](const fs::path& p) {
        std::error_code ec;
        return p.is_absolute() && fs::is_regular_file(p, ec);
    };
    if (!local(file)) {
        auto sibling = parent / file.filename();
        if (local(sibling))
            return sibling;
    }
    return file;
}
void place(ReaderState& source, const Layer& layer, MediaClip& clip) {
    if (layer.embedded) {
        try {
            const auto grid = source.raster(layer.embedded, true);
            clip.info.width = grid.width;
            clip.info.height = grid.height;
        } catch (const Unsupported&) {
            // A relinkable movie need not have its poster cached.
        }
    }
    if (layer.placement.size() >= 184) {
        Reader r(std::span{layer.placement}.subspan(120));
        std::array<double, 8> p;
        for (auto& x : p) {
            x = r.f64();
            supports(std::isfinite(x) && std::abs(x) <= capacity::extent);
        }
        auto [left, right] = std::minmax({p[0], p[2], p[4], p[6]});
        auto [top, bottom] = std::minmax({p[1], p[3], p[5], p[7]});
        if (right > left && bottom > top) {
            clip.x = left + layer.offset_x;
            clip.y = top + layer.offset_y;
            clip.width = right - left;
            clip.height = bottom - top;
            if (p != std::array<double, 8>{left, top, right, top, left, bottom, right, bottom}) {
                const auto bounds = Homography::translate(clip.x, clip.y) * Homography::scale(clip.width, clip.height);
                clip.transform = layer.image_placement() * bounds.inverse();
            }
        }
    }
    if (!clip.info.video()) {
        clip.info.width = clip.width ? unsigned(std::max(1., std::round(clip.width))) : source.w;
        clip.info.height = clip.height ? unsigned(std::max(1., std::round(clip.height))) : source.h;
    }
}
struct Bank {
    ReaderState& source;
    const fs::path& path;
    std::map<std::string, Item> items;
    std::map<ObjectKey, Object> objects;
    std::map<Id, MediaClip> resources;
    std::map<std::pair<std::uint64_t, std::string>, MediaClip> payloads;

    Bank(ReaderState& s, const fs::path& file) : source(s), path(file) {
        Query q(source.db, "SELECT * FROM CanvasItem");
        while (q.step()) {
            const auto type = q.text("ItemType");
            if (type != "Audio" && type != "Movie")
                continue;
            auto uuid = key(q.text("ItemUuid"));
            if (uuid.empty())
                continue;
            Item item;
            item.id = q.integer("MainId");
            item.bank = q.integer("BankId");
            item.binary = q.integer("ItemBinaryMainIndex");
            item.audio = type == "Audio";
            item.caption = q.text("ItemCaption");
            item.extension = ascii_lower(q.text("ItemFileExtension"));
            if (!item.extension.starts_with('.'))
                item.extension.insert(0, ".");
            item.method = q.text("ItemDataHoldMethod");
            item.path = q.data("ItemExternalFilePath");
            supports(items.emplace(uuid, std::move(item)).second);
        }
        try {
            Query o(source.db, "SELECT * FROM LayerObject WHERE CanvasId=?");
            o.bind(1, source.canvas_id);
            while (o.step()) {
                if (!o.integer("IsAudio", 1))
                    continue;
                auto id = ObjectKey{o.integer("LayerId"), key(o.text("ObjectUuid"))};
                objects.emplace(id, Object{key(o.text("BankItemUuid")), o.text("ObjectName"),
                                           o.integer("ObjectVisibility", 1) != 0});
            }
        } catch (const Unsupported&) {
            // Movie-only documents may not define a LayerObject table.
        }
    }
    MediaClip resource(const Item& item) {
        if (auto found = resources.find(item.id); found != resources.end())
            return found->second;
        MediaClip clip;
        if (item.method == "ExternalFilePath") {
            clip.file = linked_file(path.parent_path(), item.path);
        } else {
            supports(item.method == "InternalFilePath" && item.binary > 0);
            Query q(source.db, "SELECT * FROM CanvasItemBinary WHERE MainId=?");
            q.bind(1, item.binary);
            supports(q.step() && q.integer("ItemId") == item.id && q.integer("BankId", item.bank) == item.bank);
            auto found = source.chunks.items.find(q.text("ItemBinaryData"));
            supports(found != source.chunks.items.end() && found->second.size &&
                     found->second.size <= 512ull * 1024 * 1024);
            const auto payload = std::pair{found->second.pos, item.extension};
            if (auto cached = payloads.find(payload); cached != payloads.end()) {
                clip = cached->second;
            } else {
                clip.set_payload(item.extension, source.chunks.read(found->second));
                payloads.emplace(payload, clip);
            }
        }
        return resources.emplace(item.id, std::move(clip)).first->second;
    }
    void append(ImportedAnimation& out, const MediaTrack& track, const MediaSpan& span) {
        const auto& page = out.timelines.at(track.page);
        const auto& layer = source.nodes.at(track.layer);
        const auto look = source.appearance(track.layer);
        auto uuid = key(layer.item);
        auto name = layer.name;
        bool visible = look.visible;
        if (track.audio && !span.object.empty()) {
            auto it = objects.find({track.layer, key(span.object)});
            if (it != objects.end()) {
                uuid = it->second.item;
                name = it->second.name;
                visible &= it->second.visible;
            } else {
                supports(objects.empty());
            }
        }
        const auto it = items.find(uuid);
        supports(it != items.end() && it->second.audio == track.audio);
        const auto& item = it->second;
        // Use the first project sample inside the half-open clip. A movie
        // beginning before the page and an audio clip with a positive
        // MotionClip.Start must land at the same source sample.
        const auto first = std::ceil(span.first * page.fps - page.first - 1e-8);
        // Keep a clip moved wholly before the playback range available
        // for editing, even though none of its samples are currently shown.
        const double f = span.end * page.fps <= page.first ? first : std::max(0., first);
        const double tick = (page.first + f) / page.fps;
        if (tick >= span.end)
            return;
        const double sample = std::max(0., (span.source + tick - span.first) * page.fps);
        if (sample >= span.length * page.fps)
            return;
        supports(f >= INT_MIN && f <= INT_MAX && sample <= INT_MAX && span.end - tick <= INT_MAX &&
                 span.length <= INT_MAX);
        auto clip = resource(item);
        clip.timeline = track.page;
        clip.start = static_cast<int>(f);
        const double trim = std::abs(std::round(sample) - sample) < 1e-7 ? std::round(sample) : sample;
        clip.trim = static_cast<int>(trim);
        clip.trim_fraction = trim - clip.trim;
        clip.duration = span.end - tick;
        clip.info.seconds = span.length;
        // The movie track is visual. CSP's sound lives on a separate
        // audio object, even when the linked MP4 contains its own audio.
        clip.info.audio = track.audio;
        clip.visible = visible;
        clip.locked = layer.locked;
        clip.muted = track.audio && !visible;
        clip.opacity = look.opacity / 256.;
        clip.gain = span.gain;
        if (!track.audio)
            place(source, layer, clip);
        clip.name = name.empty() ? item.caption : name;
        if (clip.name.empty())
            clip.name = utf8(clip.file.stem());
        supports(clip.name.find('\0') == clip.name.npos);
        const auto ext = utf8(clip.file.extension());
        if (!ascii_lower(clip.name).ends_with(ascii_lower(ext)))
            clip.name += ext;
        if (out.source_layout)
            out.source_layout->media.push_back({track.layer, track.id, item.id, span.object});
        out.media.push_back(std::move(clip));
    }
};
}  // namespace
void read_media(ReaderState& source, ImportedAnimation& out, std::span<const MediaTrack> tracks) {
    // An unreadable media item must not make the drawing or its other
    // tracks inaccessible. Keep the source protected for Save As.
    try {
        Bank bank(source, out.source);
        for (const auto& track : tracks) {
            if (!track.layer || !track.mixer.size || track.mixer.size > 64 * 1024 * 1024) {
                out.incomplete_media = true;
                continue;
            }
            try {
                for (const auto& span : media_spans(source.chunks.read(track.mixer))) {
                    try {
                        bank.append(out, track, span);
                    } catch (const Unsupported&) {
                        out.incomplete_media = true;
                    } catch (const std::runtime_error&) {
                        out.incomplete_media = true;
                    } catch (const std::invalid_argument&) {
                        out.incomplete_media = true;
                    }
                }
            } catch (const std::runtime_error&) {
                out.incomplete_media = true;
            }
        }
    } catch (const Unsupported&) {
        out.incomplete_media = true;
    } catch (const std::runtime_error&) {
        out.incomplete_media = true;
    }
}
}  // namespace retas::studio::media::clip_detail
