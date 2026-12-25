#include "clip_light.hpp"
#include "clip_tiles.hpp"
#include "clip_layout.hpp"
#include "projected_image.hpp"
#include "retas/operations.hpp"
#include <numbers>
#include <charconv>

namespace retas::studio::media::clip_detail {
namespace {
constexpr std::size_t max_registrations = 65536;
constexpr std::size_t max_info = 32 * 1024 * 1024;
constexpr double degree = std::numbers::pi / 180;

// LightTableInfo consists of a typed dictionary followed by an array of
// length-prefixed 'I' records. Counts carry their own big-endian byte width.
std::size_t count(Reader& r, std::size_t limit) {
    const auto n = r.u8();
    check(n <= 8);
    const auto value = r.integer(n);
    check(value <= limit);
    return std::size_t(value);
}
void count(Writer& w, std::size_t value) {
    const unsigned n = value == 0 ? 0 : value <= 255 ? 1 : value <= 65535 ? 2 : 4;
    w.u8(n);
    w.integer(value, n);
}
std::string string(Reader& r, std::size_t limit) {
    auto data = r.take(count(r, limit));
    return {data.begin(), data.end()};
}
void string(Writer& w, std::string_view text) {
    count(w, text.size());
    w.raw(ascii(text));
}
struct Fields {
    std::map<std::string, Bytes, std::less<>> entries;
    static Fields read(Reader& r) {
        Fields result;
        const auto n = count(r, 256);
        for (std::size_t i = 0; i < n; ++i) {
            auto key = string(r, 256);
            const auto type = r.u8();
            check(type == 6 || type == 17 || type == 19 || type == 21);
            const auto size = type == 6 ? count(r, max_info) : std::size_t(r.u8());
            check(type == 6 || size <= 8);
            auto bytes = r.take(size);
            Writer value;
            value.u8(type);
            if (type == 6)
                count(value, size);
            else
                value.u8(std::uint8_t(size));
            value.raw(bytes);
            check(result.entries.emplace(key, std::move(value.data)).second);
        }
        return result;
    }
    void write(Writer& w) const {
        count(w, entries.size());
        for (const auto& [name, value] : entries) {
            string(w, name);
            w.raw(value);
        }
    }
    std::string text(std::string_view name) const {
        auto it = entries.find(name);
        if (it == entries.end())
            return {};
        Reader r(it->second);
        check(r.u8() == 6);
        return string(r, max_info);
    }
    std::uint64_t integer(std::string_view name, std::uint64_t fallback = 0) const {
        auto it = entries.find(name);
        if (it == entries.end())
            return fallback;
        Reader r(it->second);
        auto kind = r.u8();
        check(kind == 17 || kind == 19);
        return r.integer(r.u8());
    }
    double real(std::string_view name, double fallback = 0) const {
        auto it = entries.find(name);
        if (it == entries.end())
            return fallback;
        Reader r(it->second);
        check(r.u8() == 21 && r.u8() == 8);
        auto x = r.f64();
        check(std::isfinite(x));
        return x;
    }
    void set(std::string name, std::string_view value) {
        Writer w;
        w.u8(6);
        string(w, value);
        entries[std::move(name)] = std::move(w.data);
    }
    void flag(std::string name, bool value) { entries[std::move(name)] = {17, 1, std::uint8_t(value)}; }
    void number(std::string name, std::uint64_t value) {
        Writer w;
        w.u8(19);
        count(w, value);
        entries[std::move(name)] = std::move(w.data);
    }
    void scalar(std::string name, double value) {
        if (!std::isfinite(value))
            throw std::invalid_argument("light.invalid");
        Writer w;
        w.u8(21);
        w.u8(8);
        w.f64(value);
        entries[std::move(name)] = std::move(w.data);
    }
};
struct Table {
    Fields header;
    std::vector<Fields> rows;
    Table() { header.set("typename", ""); }
    explicit Table(const Bytes& bytes) {
        check(bytes.size() <= max_info);
        Reader r(bytes);
        header = Fields::read(r);
        auto n = count(r, max_registrations);
        r.require_count(int(n), 6);
        for (std::size_t i = 0; i < n; ++i) {
            check(r.u8() == 'I');
            auto body = r.section();
            (void)Fields::read(body);
            rows.push_back(Fields::read(body));
            check(!body.remaining());
        }
        check(!r.remaining());
    }
    Bytes encode() const {
        Writer w;
        header.write(w);
        count(w, rows.size());
        Fields type;
        type.set("typename", "");
        for (auto i = rows.rbegin(); i != rows.rend(); ++i) {
            Writer body;
            type.write(body);
            i->write(body);
            w.u8('I');
            w.section(body.data);
        }
        if (w.data.size() > max_info || rows.size() > max_registrations)
            throw std::invalid_argument("light.invalid");
        return std::move(w.data);
    }
};
unsigned percent(std::uint64_t native) {
    return unsigned((std::min<std::uint64_t>(native, 256) * 100 + 128) / 256);
}
unsigned density(unsigned value) {
    return (std::min(100u, value) * 256 + 50) / 100;
}
Reference registration(const Fields& f, double cx, double cy) {
    Reference ref;
    ref.opacity = percent(f.integer("opacity", 256));
    if (auto slot = f.integer("starregistration"); slot < 0x80000000u)
        ref.registration = std::uint32_t(slot);
    ref.visible = f.integer("visible", 1);
    ref.tracked = f.integer("startracked");
    ref.follow_opacity_override = f.integer("starcustomopacity");
    if (f.entries.contains("starmultiply"))
        ref.multiply = bool(f.integer("starmultiply"));
    ref.tint = unsigned((f.integer("maincolorred") >> 24) << 16 | (f.integer("maincolorgreen") >> 24) << 8 |
                        (f.integer("maincolorblue") >> 24)) &
               0xffffff;
    ref.mode = f.integer("halfcolor")      ? PreviewReferenceMode::Halftone
               : f.integer("usedrawcolor") ? PreviewReferenceMode::Monotone
                                           : PreviewReferenceMode::Color;
    const auto sx = f.real("scalex", 100) / 100, sy = f.real("scaley", 100) / 100;
    check(std::abs(sx) >= 1e-6 && std::abs(sx) < 1e6 && std::abs(sy) >= 1e-6 && std::abs(sy) < 1e6);
    ref.flip_x = sx < 0;
    ref.flip_y = sy < 0;
    auto angle = f.real("rotation") * degree;
    auto a = std::abs(sx) * std::cos(angle), b = std::abs(sx) * std::sin(angle);
    auto x = f.real("centerx", cx), y = f.real("centery", cy);
    check(std::abs(x) < 1e10 && std::abs(y) < 1e10);
    ref.pose = {a, b, x - a * cx + b * cy, y - b * cx - a * cy};
    if (f.entries.contains("starwarp0")) {
        for (std::size_t i = 0; i < 9; ++i)
            ref.warp.m[i] = f.real("starwarp" + std::to_string(i));
    } else if (std::abs(sx) != std::abs(sy)) {
        auto scale = std::abs(sy / sx);
        ref.warp = {{1, 0, 0, 0, scale, cy * (1 - scale), 0, 0, 1}};
    }
    (void)ref.matrix().inverse();
    return ref;
}
void extras(const Fields& f, LightSnapshot& target) {
    auto& d = target.version.display;
    target.following = f.integer("starfollow");
    d.show_all = f.integer("starall");
    d.onion = f.integer("staronion", d.onion);
    d.color_onion = f.integer("starcoloronion", d.color_onion);
    d.earlier = unsigned(f.integer("starearlier", d.earlier)) & 0xffffff;
    d.later = unsigned(f.integer("starlater", d.later)) & 0xffffff;
    if (f.entries.contains("starsteps")) {
        auto steps = f.text("starsteps");
        std::string_view rest = steps;
        d.steps.clear();
        while (!rest.empty() && d.steps.size() < 2048) {
            int value = 0;
            auto result = std::from_chars(rest.data(), rest.data() + rest.size(), value);
            if (result.ec != std::errc{} || result.ptr == rest.data() + rest.size() || *result.ptr != ',')
                break;
            if (value != 0 && value >= -1000000 && value <= 1000000)
                d.steps.insert(value);
            rest.remove_prefix(result.ptr - rest.data() + 1);
        }
    }
}
void extras(Fields& f, const LightSnapshot& source) {
    const auto& d = source.version.display;
    const LightDisplay base;
    if (source.following)
        f.flag("starfollow", true);
    if (d.show_all)
        f.flag("starall", true);
    if (d.onion != base.onion)
        f.flag("staronion", d.onion);
    if (d.color_onion != base.color_onion)
        f.flag("starcoloronion", d.color_onion);
    if (d.earlier != base.earlier)
        f.number("starearlier", d.earlier);
    if (d.later != base.later)
        f.number("starlater", d.later);
    if (d.steps != base.steps) {
        std::string list;
        for (auto step : d.steps)
            list += std::to_string(step) + ",";
        f.set("starsteps", list);
    }
}
}  // namespace
void read_light_table(ReaderState& state, ImportedAnimation& out) {
    Query canvas(state.db, "SELECT * FROM Canvas WHERE MainId=?");
    canvas.bind(1, state.canvas_id);
    if (!canvas.step())
        return;
    LightSnapshot view;
    view.opacity = percent(canvas.integer("LightTableReferCommonOpacity", 256));
    view.version.display.hidden = !canvas.integer("LightTableEnableWhenSave", 1);
    bool stored =
        canvas.integer("LightTableEnableWhenSave", -1) >= 0 || canvas.integer("LightTableReferCommonOpacity", -1) >= 0;
    std::map<std::string, Id> proxies;
    std::set<std::string> targets;
    for (const auto& track : out.tracks)
        for (const auto& film : track.films)
            if (!film.light_key.empty())
                targets.insert(film.light_key);
    for (const auto& [id, l] : state.nodes)
        if ((l.light_table || l.type == 10016) && !l.uuid.empty())
            proxies.emplace(l.uuid, id);
    std::map<std::string, std::pair<double, double>> pins;
    auto budget = max_canvas_pixels;
    auto total = max_info;
    Query columns(state.db, "SELECT * FROM Layer LIMIT 0");
    if (columns.index("LightTableInfo") >= 0) {
        Query q(state.db, "SELECT MainId,LightTableInfo FROM Layer WHERE CanvasId=? AND LightTableInfo IS NOT NULL");
        q.bind(1, state.canvas_id);
        while (q.step()) {
            const auto id = q.integer("MainId");
            auto layer = state.nodes.find(id);
            if (layer == state.nodes.end())
                continue;
            const bool common = id == state.root;
            if (!common && !targets.contains(layer->second.uuid))
                continue;
            try {
                const auto blob = q.data("LightTableInfo");
                if (blob.size() <= 15)
                    continue;
                if (blob.size() > total)
                    break;
                total -= blob.size();
                const Table table(blob);
                stored = true;
                if (common)
                    extras(table.header, view);
                std::size_t above = 0;
                for (auto it = table.rows.rbegin(); it != table.rows.rend(); ++it) {
                    const auto& f = *it;
                    const bool local_still = common && out.still && f.integer("starlocal");
                    std::string owner = local_still ? "film/still" : common ? "" : layer->second.uuid;
                    if (f.integer("isselfmirror")) {
                        if (!owner.empty())
                            view.working[owner] = {above, percent(f.integer("opacity", 256)),
                                                   bool(f.integer("visible", 1)), bool(f.integer("halfcolor"))};
                        continue;
                    }
                    auto target = f.text("linklayerid");
                    auto ref = f.text("referlayerid");
                    double cx = state.w * .5, cy = state.h * .5;
                    if (!targets.contains(target)) {
                        // Only dereference an embedded snapshot in this CLIP. A
                        // linkfilepath in an untrusted file never grants file access.
                        auto hit = proxies.find(ref);
                        if (hit == proxies.end())
                            continue;
                        const auto& proxy = state.nodes.at(hit->second);
                        if (targets.contains(proxy.link))
                            target = proxy.link;
                        else {
                            target = "pin/" + ref;
                            if (!pins.contains(target)) {
                                auto grid = state.raster(proxy.embedded ? proxy.embedded : proxy.raster);
                                auto size = std::uint64_t(grid.width) * grid.height;
                                if (size > budget)
                                    continue;
                                budget -= size;
                                spiderui::Image image(grid.width, grid.height);
                                state.tiles(grid, 0, 0, 256, &image);
                                auto material = make_document(int(grid.width), int(grid.height), 32, state.dpi);
                                auto& plane = *material.active_plane();
                                plane.raster = *material_raster(image, state.dpi);
                                plane.pixels_changed = true;
                                auto bytes = std::make_shared<const Bytes>(encode_cel(material));
                                view.pinned.push_back({target, proxy.name.empty() ? "Reference" : proxy.name,
                                                       Version{"clip-light/" + ref, 1, std::move(bytes)}});
                                pins[target] = {grid.width * .5, grid.height * .5};
                            }
                            std::tie(cx, cy) = pins.at(target);
                        }
                    }
                    if (target == owner)
                        continue;
                    auto row = registration(f, cx, cy);
                    row.scope = owner.empty() ? ReferenceScope::Shared : ReferenceScope::Drawing;
                    view.items.push_back({owner, target, row});
                    if (!owner.empty())
                        ++above;
                }
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const Unsupported&) {
            } catch (const std::exception&) {
                // Unknown optional field types cannot invalidate the drawing.
            }
        }
    }
    if (stored)
        out.light_table = std::move(view);
}
namespace {
Fields record(const Reference& ref, std::string_view link, std::string_view proxy, double cx, double cy,
              bool self = false) {
    Fields f;
    f.set("linklayerid", link);
    f.set("referlayerid", proxy);
    f.set("linkfilepath", "");
    f.flag("isselfmirror", self);
    f.flag("clearonregist", self);
    f.flag("visible", ref.visible);
    f.flag("halfcolor", ref.mode == PreviewReferenceMode::Halftone);
    f.flag("usedrawcolor", ref.mode == PreviewReferenceMode::Monotone);
    f.number("opacity", density(ref.opacity));
    f.scalar("rotation", std::atan2(ref.pose.b, ref.pose.a) / degree);
    double scale = 100 * std::hypot(ref.pose.a, ref.pose.b);
    f.scalar("scalex", ref.flip_x ? -scale : scale);
    f.scalar("scaley", ref.flip_y ? -scale : scale);
    auto center = ref.pose.map({cx, cy});
    f.scalar("rotatecenterx", center.x);
    f.scalar("rotatecentery", center.y);
    f.scalar("centerx", center.x);
    f.scalar("centery", center.y);
    if (!self) {
        if (ref.registration)
            f.number("starregistration", ref.registration);
        f.number("maincolorred", ((ref.tint >> 16) & 255) * 0x01010101u);
        f.number("maincolorgreen", ((ref.tint >> 8) & 255) * 0x01010101u);
        f.number("maincolorblue", (ref.tint & 255) * 0x01010101u);
        f.number("subcolorred", UINT32_MAX);
        f.number("subcolorgreen", UINT32_MAX);
        f.number("subcolorblue", UINT32_MAX);
        if (ref.multiply)
            f.flag("starmultiply", *ref.multiply);
        if (ref.tracked)
            f.flag("startracked", true);
        if (ref.follow_opacity_override)
            f.flag("starcustomopacity", true);
        if (ref.warp != Homography{})
            for (std::size_t i = 0; i < 9; ++i)
                f.scalar("starwarp" + std::to_string(i), ref.warp.m[i]);
    }
    return f;
}
auto key(const Fields& f) {
    const auto link = f.text("linklayerid");
    return std::tuple{bool(f.integer("starlocal")), bool(f.integer("isselfmirror")),
                      link.empty() ? f.text("referlayerid") : link};
}
bool equivalent(const Table& original, const Table& next, double cx, double cy) {
    if (original.header.entries != next.header.entries)
        return false;
    std::size_t row = 0;
    for (auto it = original.rows.rbegin(); it != original.rows.rend(); ++it) {
        const auto id = key(*it);
        if (next.rows.empty() && std::get<1>(id) && it->integer("visible", 1) && it->integer("opacity", 256) == 256 &&
            !it->integer("halfcolor"))
            continue;
        if (row >= next.rows.size() || key(next.rows[row]) != id)
            return false;
        auto a = registration(*it, cx, cy);
        auto b = registration(next.rows[row++], cx, cy);
        if (std::get<1>(id)) {
            if (a.visible != b.visible || a.opacity != b.opacity || a.mode != b.mode)
                return false;
            continue;
        }
        if (std::abs(a.pose.a - b.pose.a) > 1e-10 || std::abs(a.pose.b - b.pose.b) > 1e-10 ||
            std::abs(a.pose.x - b.pose.x) > 1e-7 || std::abs(a.pose.y - b.pose.y) > 1e-7)
            return false;
        a.pose = b.pose;
        // A native list can predate STAR's placement keys. Merely loading
        // it must not make an otherwise unchanged native blob dirty.
        if (!a.registration)
            a.registration = b.registration;
        if (a != b)
            return false;
    }
    return row == next.rows.size();
}
void retain_native_fields(const Table& original, Table& next) {
    for (const auto& [k, v] : original.header.entries)
        if (!k.starts_with("star"))
            next.header.entries.try_emplace(k, v);

    // Preserve each native proxy and pivot at most once. Untagged CSP rows
    // are matched in panel order. Removed placements must not be resurrected.
    using Key = decltype(key(original.header));
    std::map<std::pair<Key, std::uint64_t>, const Fields*> tagged;
    std::map<Key, std::vector<const Fields*>> native;
    for (auto& old : original.rows)
        if (auto id = old.integer("starregistration"))
            tagged.try_emplace(std::pair{key(old), id}, &old);
        else
            native[key(old)].push_back(&old);
    for (auto& row : next.rows) {
        const auto k = key(row);
        const Fields* prior{};
        if (auto hit = tagged.find({k, row.integer("starregistration")}); hit != tagged.end()) {
            prior = hit->second;
            tagged.erase(hit);
        } else if (auto it = native.find(k); it != native.end() && !it->second.empty()) {
            prior = it->second.back();
            it->second.pop_back();
        }
        if (!prior)
            continue;
        for (auto& [name, value] : prior->entries) {
            if (name.starts_with("star"))
                continue;
            if (name == "referlayerid" || name == "linkfilepath" || name == "clearonregist" ||
                name == "rotatecenterx" || name == "rotatecentery")
                row.entries.insert_or_assign(name, value);
            else
                row.entries.try_emplace(name, value);
        }
    }
}
struct Target {
    std::string uuid, proxy;
    double cx{}, cy{};
};
struct LightWriter {
    ClipStore& file;
    ClipTiles& tiles;
    const ImportedAnimation& book;
    const LightTargets& targets;
    int w, h;
    ClipLayout* layout;
    Id root{}, tail{};
    std::map<Id, std::string> ids;
    std::map<std::string, Target> sources;
    std::map<std::string, Id> mirrors;
    std::map<std::string, std::string> cached;
    std::map<std::string, Table> tables;
    void proxy(Target& target, const DocumentData& data, const std::string& name) {
        auto id = file.allocate("Layer");
        auto mip = file.allocate("Mipmap");
        target.proxy = layer_uuid(make_uuid());
        if (!tail) {
            Query root_node(file.db(), "SELECT LayerFirstChildIndex FROM Layer WHERE MainId=?");
            root_node.bind(1, root);
            check(root_node.step());
            tail = root;
            Id next = root_node.integer("LayerFirstChildIndex");
            std::size_t steps = 0;
            while (next) {
                check(++steps <= ids.size() + mirrors.size() + 1);
                tail = next;
                Query node(file.db(), "SELECT LayerNextIndex FROM Layer WHERE MainId=?");
                node.bind(1, tail);
                check(node.step());
                next = node.integer("LayerNextIndex");
            }
        }
        file.row("Layer(MainId,CanvasId,LayerName,LayerType,LayerOpacity,LayerVisibility,LayerNextIndex,LayerUuid,"
                 "LightTableReferCell,LinkLayerUUID,ResizableOriginalMipmap,DrawToRenderOffscreenType,"
                 "DrawToRenderMipmapType,MoveOffsetAndExpandType,FixOffsetAndExpandType,RenderBoundForLayerMoveType,"
                 "SetRenderThumbnailInfoType,LayerColorTypeBlackChecked,LayerColorTypeWhiteChecked)",
                 id, 1, name, 10016, 256, 1, 0, target.proxy, 1, target.uuid, mip, 20, 20, 10, 10, 10, 10, 1, 1);
        if (tail == root)
            file.change("UPDATE Layer SET LayerFirstChildIndex=? WHERE MainId=?", id, tail);
        else
            file.change("UPDATE Layer SET LayerNextIndex=? WHERE MainId=?", id, tail);
        tail = id;
        tiles.layer(int(id), nullptr, 0, true);
        PreviewOptions opt;
        opt.drawing_plane_inks = true;
        const TileSource snapshot = PreviewScene(data, nullptr, nullptr, opt);
        tiles.mipmap(int(mip), int(id), data.base.width(), data.base.height(), &snapshot, 0);
        mirrors.emplace(target.proxy, id);
    }
    Target& source(const std::string& key) {
        if (auto it = sources.find(key); it != sources.end())
            return it->second;
        const auto& light = *book.light_table;
        auto pin = std::ranges::find(light.pinned, key, &LightSnapshot::Pin::key);
        if (pin == light.pinned.end() || !pin->frozen.drawing)
            throw std::invalid_argument("light.invalid");
        auto drawing = decode_cel(*pin->frozen.drawing);
        auto& item = sources[key];
        item.cx = drawing.base.width() * .5;
        item.cy = drawing.base.height() * .5;
        auto asset = std::string_view(pin->frozen.asset);
        if (asset.starts_with("clip-light/") && mirrors.contains(std::string(asset.substr(11))))
            item.proxy = asset.substr(11);
        if (layout) {
            auto saved = layout->light_pins.find(pin->frozen.drawing);
            if (saved != layout->light_pins.end() && mirrors.contains(saved->second))
                item.proxy = saved->second;
        }
        if (item.proxy.empty())
            proxy(item, drawing, pin->name);
        if (layout)
            layout->light_pins[pin->frozen.drawing] = item.proxy;
        return item;
    }
    void write();
};
}  // namespace
void LightWriter::write() {
    const auto& light = *book.light_table;
    file.ensure("Canvas", {"LightTableRotateCenterX", "LightTableRotateCenterY", "LightTableEnableWhenSave",
                           "LightTableReferCommonOpacity"});
    file.ensure("Layer", {"LightTableInfo", "LightTableReferCell", "LinkLayerUUID", "ResizableOriginalMipmap",
                          "DrawToRenderOffscreenType", "DrawToRenderMipmapType", "MoveOffsetAndExpandType",
                          "FixOffsetAndExpandType", "RenderBoundForLayerMoveType", "SetRenderThumbnailInfoType",
                          "LayerColorTypeBlackChecked", "LayerColorTypeWhiteChecked"});
    {
        Query node(file.db(), "SELECT CanvasRootFolder FROM Canvas WHERE MainId=1");
        check(node.step());
        root = node.integer("CanvasRootFolder");
        Query rows(file.db(), "SELECT MainId,LayerUuid,LayerType,LinkLayerUUID FROM Layer WHERE CanvasId=1");
        while (rows.step()) {
            auto id = rows.integer("MainId");
            auto uuid = rows.text("LayerUuid");
            ids.emplace(id, uuid);
            if (rows.integer("LayerType") == 10016 && !uuid.empty()) {
                mirrors.emplace(uuid, id);
                if (auto link = rows.text("LinkLayerUUID"); !link.empty())
                    cached.emplace(link, uuid);
            }
        }
    }
    check(ids.contains(root));
    auto register_source = [&](std::string key, Id id) {
        auto& uid = ids.at(id);
        if (uid.empty()) {
            uid = layer_uuid(make_uuid());
            file.change("UPDATE Layer SET LayerUuid=? WHERE MainId=?", uid, id);
        }
        sources.try_emplace(key, Target{uid, cached[uid], w * .5, h * .5});
    };
    for (const auto& [key, id] : targets)
        register_source(key, id);
    if (book.still)
        register_source("film/still", root);
    file.change("UPDATE Canvas SET LightTableEnableWhenSave=?,LightTableReferCommonOpacity=? WHERE MainId=1",
                int(!light.version.display.hidden), density(light.opacity));
    file.change("UPDATE Canvas SET LightTableRotateCenterX=? WHERE MainId=1 AND LightTableRotateCenterX IS NULL",
                w * .5);
    file.change("UPDATE Canvas SET LightTableRotateCenterY=? WHERE MainId=1 AND LightTableRotateCenterY IS NULL",
                h * .5);
    extras(tables[""].header, light);
    for (const auto& row : light.items) {
        auto& item = source(row.file);
        if (item.proxy.empty()) {
            // A reference common to every cel also has a native snapshot
            // sibling. Cel-local records resolve live content by linklayerid.
            if (row.owner.empty() && !item.uuid.empty()) {
                for (const auto& lane : book.tracks) {
                    auto film = std::ranges::find(lane.films, row.file, &ImportedFilm::light_key);
                    if (film != lane.films.end()) {
                        proxy(item, film->drawing, film->name);
                        break;
                    }
                }
            }
        }
        if (item.proxy.empty())
            item.proxy = layer_uuid(make_uuid());
        auto& table = tables[row.owner];
        table.rows.push_back(record(row.reference, item.uuid, item.proxy, item.cx, item.cy));
        if (book.still && !row.owner.empty())
            table.rows.back().flag("starlocal", true);
    }
    auto save = [&](Id owner, Table& table) {
        // CSP permits additional registrations of one cel with independent
        // transforms. Do not rewrite untouched lists when changing e.g. the
        // master opacity or the light table belonging to another cel.
        if (file.editing()) {
            Query prior(file.db(), "SELECT LightTableInfo FROM Layer WHERE MainId=?");
            prior.bind(1, owner);
            check(prior.step());
            auto bytes = prior.data("LightTableInfo");
            if (bytes.size() <= 15 && table.rows.empty() && table.header.entries.size() == 1)
                return;
            if (bytes.size() > 15) {
                try {
                    const Table original(bytes);
                    if (equivalent(original, table, w * .5, h * .5))
                        return;
                    retain_native_fields(original, table);
                } catch (const std::bad_alloc&) {
                    throw;
                } catch (const std::exception&) {
                    // Unrecognized native records stay owned by CSP.
                    if (table.rows.empty())
                        return;
                    throw CopyRequired();
                }
            }
        }
        const auto encoded = table.encode();
        if (file.change("UPDATE Layer SET LightTableInfo=? WHERE MainId=?", encoded, owner) != 1)
            throw std::invalid_argument("clip.saveCopy");
    };
    auto local = [&](const std::string& key, Id owner) {
        auto& table = tables[key];
        auto it = light.working.find(key);
        if (!table.rows.empty() || it != light.working.end()) {
            const auto page = it == light.working.end() ? WorkingSheet{} : it->second;
            Reference self;
            self.visible = page.visible;
            self.opacity = page.opacity;
            if (page.half)
                self.mode = PreviewReferenceMode::Halftone;
            auto& item = source(key);
            auto row = record(self, item.uuid, item.proxy, item.cx, item.cy, true);
            if (book.still)
                row.flag("starlocal", true);
            table.rows.insert(table.rows.begin() + std::min(page.above, table.rows.size()), std::move(row));
        }
        if (book.still) {
            auto& common = tables.at("").rows;
            common.insert(common.end(), table.rows.begin(), table.rows.end());
        } else
            save(owner, table);
    };
    for (const auto& [key, id] : targets)
        local(key, id);
    if (book.still)
        local("film/still", root);
    save(root, tables.at(""));
}
void write_light_table(ClipStore& file, ClipTiles& tiles, const ImportedAnimation& book, const LightTargets& targets,
                       int width, int height, ClipLayout* layout) {
    LightWriter{file, tiles, book, targets, width, height, layout}.write();
}
}  // namespace retas::studio::media::clip_detail
