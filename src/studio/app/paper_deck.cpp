#include "app.hpp"
#include "../media/preview_image.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../io/cel/edit_source.hpp"
#include "../../vector/vector_byte_sink.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

namespace retas::studio {
namespace {
using ui::Rect;
using ui::Id;
using ui::Color;
using ui::Point;
using namespace std::chrono_literals;
constexpr auto local = ReferenceScope::Drawing;
constexpr auto shared = ReferenceScope::Shared;
constexpr std::size_t max_fanned = 9;
std::size_t slot_at(Rect r, Point p, std::size_t count) {
    if (!count || r.h <= 0)
        return 0;
    // The top and bottom of the fan are easy end targets, even when
    // there are many registrations and only a slice of the fan is visible.
    float v = std::clamp(((p.y - r.y) / r.h - .13f) / .72f, 0.f, 1.f);
    return std::min(count, std::size_t(std::floor(v * (count + 1))));
}
bool paint_back(const Layer& l, NativePreferenceEncoding enc) {
    if (l.family == 0x10040000)
        return true;
    try {
        auto text = decode_native_preference_text(l.common.name, enc);
        return text.find("背涂") != text.npos || text.find("背塗") != text.npos || text.find("裏塗") != text.npos ||
               ascii_lower(text).find("back paint") != text.npos;
    } catch (const std::exception&) {
        return false;
    }
}
ui::Picture raster_page(const DocumentData& page) {
    int w = page.base.width(), h = page.base.height();
    if (w <= 0 || h <= 0)
        return {};
    PreviewOptions options;
    options.drawing_plane_inks = options.drawing_vector_antialias = true;
    PreviewScene scene(page, nullptr, {}, options);
    const int scale = std::max(1, (std::max(w, h) + 799) / 800);
    auto image = std::make_shared<ui::Image>((w + scale - 1) / scale, (h + scale - 1) / scale);
    image->color_space = 1;
    for (int y = 0; y < h;) {
        int next = std::min(h, y + std::max(1, 180 / scale) * scale);
        auto strip = scene.render_layers({0, y, w, next - y});
        for (int a = y; a < next; a += scale)
            for (int b = 0; b < w; b += scale) {
                std::uint64_t sum[4]{}, samples{};
                for (int v = a; v < std::min(a + scale, next); ++v)
                    for (int u = b; u < std::min(b + scale, w); ++u) {
                        auto px = strip.pixels()[std::size_t(v - y) * w + u];
                        ++samples;
                        if (!px.a)
                            continue;
                        auto c = vector_render_detail::byte_sink::straight(Pixel::rgba8(px.r, px.g, px.b, px.a));
                        sum[0] += (c.r >> 8) * px.a;
                        sum[1] += (c.g >> 8) * px.a;
                        sum[2] += (c.b >> 8) * px.a;
                        sum[3] += px.a;
                    }
                auto p = image->rgba.data() + 4 * (std::size_t(a / scale) * image->width + b / scale);
                if (!sum[3])
                    continue;
                for (int c = 0; c < 3; ++c)
                    p[c] = std::uint8_t((sum[c] + sum[3] / 2) / sum[3]);
                p[3] = std::uint8_t((sum[3] + samples / 2) / samples);
            }
        y = next;
    }
    return image;
}
}  // namespace
std::optional<App::LightSlot> App::light_slot(Point at, Id surface) {
    if (!project.active_id() || project.blank() || motion || gesture || home.visible || scene().modal() ||
        opening.valid())
        return {};
    auto hit = scene().hit(at, surface);
    if (!hit)
        return {};
    LightSlot result{project.active_id(), local, 0, surface, {}, at};
    if (hit == Canvas && !file_view.open && !xview.open) {
        result.on_canvas = true;
        result.area = scene().bounds(Canvas);
        auto layers = project.references();
        auto gap = slot_at(result.area, at, layers.size());
        if (!layers.empty()) {
            auto& neighbour = layers[std::min(gap, layers.size() - 1)];
            // A new page just below the working page is a local sheet.
            result.scope = gap ? neighbour.scope : local;
            auto refs = project.references(result.scope);
            if (gap) {
                auto it = std::ranges::find(refs, neighbour.id, &Reference::id);
                if (it != refs.end())
                    result.gap = std::size_t(it - refs.begin()) + (gap == layers.size());
            }
        }
        return result;
    }
    for (auto id = hit; id; id = scene().get(id).parent) {
        if (auto it = light_drop_targets.find(id); it != light_drop_targets.end()) {
            result.scope = it->second.second;
            result.area = scene().bounds(id);
            if (auto pos = table_gaps.find(id); pos != table_gaps.end())
                result.gap = pos->second(at);
            else
                result.gap = project.references(result.scope).size();
            return result;
        }
        for (auto& [view, panel] : panels.layout.panels)
            if (panel.kind == Panel::Layers &&
                (panels.control(view, 27201) == id || panels.control(view, PanelScroll) == id)) {
                result.area = scene().bounds(id);
                result.gap = slot_at(result.area, at, project.references(local).size());
                return result;
            }
    }
    return {};
}
void App::insert_film(const LightSlot& slot, DrawingId id, std::optional<ReferenceScope> from) {
    if (!id || slot.owner != project.active_id())
        return;
    if (id == slot.owner && slot.scope == local) {
        message(tr("light.same"));
        return;
    }
    const bool registered = project.reference_info(id, slot.scope).has_value();
    if (from && *from != slot.scope) {
        project.move_reference(id, *from, slot.scope, slot.gap);
        if (checked_lights.erase({*from, id}))
            checked_lights.insert({slot.scope, id});
    } else {
        project.reference(std::array{id}, slot.scope);
        if (!registered && preferences_.table.automatic)
            project.set_reference_opacity(id, preferences_.table.initial, slot.scope);
        project.move_reference(id, slot.scope, slot.scope, slot.gap);
    }
    light_hidden = false;
    reference_to_move = id;
    selected_light = slot.scope;
    request(id, true);
    composition.clear();
    refresh_light();
}
void App::drop_picture(LightSlot slot, const BrowserItem& item, ui::Picture shown, std::shared_ptr<void> lease) {
    if (item.drawing && !shown) {
        insert_film(slot, item.drawing, {});
        return;
    }
    auto* record = item.record ? gallery.library.find(item.record) : nullptr;
    auto token = record ? record->locator : Bytes{};
    auto asset = utf8(item.file);
    const bool selected_view = bool(shown);
    if (selected_view)
        asset += "#view";
    image_pins.push_back({project_serial, slot, item.name,
                          [file = item.file, token = std::move(token), asset = std::move(asset),
                           lease = std::move(lease), shown = std::move(shown)] {
                              auto access = media::resolve(file, token);
                              auto extension = ascii_lower(utf8(access.file.extension()));
                              DocumentData data;
                              if (shown)
                                  data = media::reference_pixels(*shown);
                              else if (extension == ".cel" || extension == ".dga")
                                  data = decode_cel(read_file(access.file));
                              else
                                  data = media::reference_document(access.file);
                              storage_detail::optimize(data);
                              auto bytes = std::make_shared<const Bytes>(storage_detail::encode_edit_source(data));
                              return ImagePin{Version{asset, 1, std::move(bytes)}, std::move(data)};
                          }});
    message(tr("reference.loading"));
}
bool App::drag_reference(const ui::Event& event, bool release, DrawingId drawing, const BrowserItem* external,
                         ui::Picture shown, std::optional<ReferenceScope> origin, std::shared_ptr<void> lease) {
    auto [surface, at] = drop_position(event);
    auto target = light_slot(at, surface);
    if (!target) {
        close_deck();
        return false;
    }
    if (target->on_canvas && drawing && !origin) {
        if (auto ref = project.reference_info(drawing)) {
            target->scope = ref->scope;
            target->gap = std::min(target->gap, project.references(ref->scope).size());
        }
    }
    const auto& slot = *target;
    if (!paper_deck || paper_deck->serial != project_serial || paper_deck->slot.owner != slot.owner ||
        paper_deck->slot.surface != slot.surface || paper_deck->slot.on_canvas != slot.on_canvas ||
        paper_deck->moving != drawing || paper_deck->ended != Clock::time_point{}) {
        if (paper_deck)
            paper_deck->ended = {};
        close_deck();
        auto& hint = paper_deck.emplace();
        hint.started = Clock::now();
        hint.serial = project_serial;
        hint.origin = origin;
        hint.moving = drawing;
        hint.image = shown;
        hint.title = external ? external->name : drawing ? project.drawing(drawing).name : tr("browser.files");
        if (!hint.image && external)
            for (auto& [key, img] : browser_images.loaded)
                if (key.file == external->file && key.thumbnail && img.picture) {
                    hint.image = img.picture;
                    break;
                }
    }
    auto& hint = *paper_deck;
    hint.slot = slot;
    hint.pages = {slot.owner};
    if (slot.on_canvas) {
        for (auto& item : project.references())
            hint.pages.push_back(item.id);
    } else
        for (auto& item : project.references(slot.scope))
            hint.pages.push_back(item.id);
    if (auto i = deck_surfaces.find(surface); i != deck_surfaces.end() && scene().contains(i->second)) {
        Rect box = slot.area;
        if (!slot.on_canvas && scene().contains(Canvas) && scene().surface_of(Canvas) == surface && !file_view.open &&
            !xview.open)
            box = box.united(scene().bounds(Canvas));
        scene().set_bounds(i->second, box);
        scene().invalidate(i->second);
    }
    if (release) {
        close_deck(true);
        if (external)
            drop_picture(slot, *external, shown, std::move(lease));
        else
            insert_film(slot, drawing, origin);
    }
    return true;
}
bool App::accept_light_drop(const ui::DroppedFile& dropped) {
    using Phase = ui::DroppedFile::Phase;
    if (dropped.phase == Phase::Leave) {
        close_deck();
        return true;
    }
    auto file = path_of(dropped.path);
    if (dropped.phase == Phase::File && !media::image_extension(file)) {
        close_deck();
        return false;
    }
    ui::Event e;
    e.position = dropped.position;
    e.surface = dropped.surface;
    BrowserItem item{utf8(file.filename()), {}, file};
    const bool hover = dropped.phase == Phase::Hover;
    bool handled = drag_reference(e, !hover, 0, hover ? nullptr : &item, {}, {}, dropped.temporary);
    return hover || handled;
}
void App::deck_overlay(Id surface) {
    ui::Widget w{dynamic_id++, 0, ui::Kind::Group, {}, 505};
    w.surface = surface;
    deck_surfaces[surface] = w.id;
    if (paper_deck && paper_deck->slot.surface == surface) {
        w.bounds = paper_deck->slot.area;
        if (!paper_deck->slot.on_canvas && scene().contains(Canvas) && scene().surface_of(Canvas) == surface &&
            !file_view.open && !xview.open)
            w.bounds = w.bounds.united(scene().bounds(Canvas));
    }
    w.hit_test = [](auto, auto) { return false; };
    w.paint = [this, surface](auto& p, Rect rect) {
        if (paper_deck && paper_deck->slot.surface == surface && paper_deck->serial == project_serial)
            paint_deck(p, rect);
    };
    put(std::move(w));
}
void App::close_deck(bool settle) {
    if (!paper_deck || (!settle && paper_deck->ended != Clock::time_point{}))
        return;
    if (settle && !preferences_.liquid.reduce_motion) {
        paper_deck->ended = Clock::now();
        return;
    }
    auto id = deck_surfaces.find(paper_deck->slot.surface);
    if (id != deck_surfaces.end() && scene().contains(id->second))
        scene().set_bounds(id->second, {});
    paper_deck.reset();
    page_faces.clear();
}
void App::paint_deck(ui::Painter& p, Rect host) {
    (void)host;
    const auto& hint = *paper_deck;
    const auto& slot = hint.slot;
    const auto c = ui::palette(scene().theme());
    auto now = Clock::now();
    const auto ease = [](auto duration, float ms) {
        float t = std::clamp(std::chrono::duration<float, std::milli>(duration).count() / ms, 0.f, 1.f);
        return t * t * (3 - 2 * t);
    };
    const bool closing = hint.ended != Clock::time_point{};
    const float alpha = closing ? 1 - ease(now - hint.ended, 220) : 1.f;
    float progress = preferences_.liquid.reduce_motion ? 0.f : (closing ? alpha : ease(now - hint.started, 230));
    const auto pos = slot.cursor;
    if (!slot.on_canvas) {
        p.box(slot.area.inset(1), Color::rgb(0x639ef2, .10f * alpha), 7, c.accent, 1.5f);
        const auto target_y = std::clamp(pos.y, slot.area.y, slot.area.y + slot.area.h);
        p.line({slot.area.x + 6, target_y}, {slot.area.x + slot.area.w - 6, target_y}, c.accent, 3);
    }
    auto stage = slot.area;
    if (!slot.on_canvas && scene().contains(Canvas) && scene().surface_of(Canvas) == slot.surface && !file_view.open &&
        !xview.open)
        stage = scene().bounds(Canvas);
    if (stage.empty() || stage.w < 40 || stage.h < 44 || hint.pages.empty())
        return;
    const auto n = hint.pages.size();
    const auto gap = slot.on_canvas ? slot_at(slot.area, pos, n - 1) : std::min(n - 1, slot.gap);
    const auto count = std::min(n, max_fanned);
    const auto first = std::min(gap > count / 2 ? gap - count / 2 : 0, n - count);
    const auto zone = stage.inset(std::min(12.f, stage.w * .04f));
    auto paint = p.clipped(stage);
    static const auto paper_pixel = std::make_shared<ui::Image>(1, 1);
    if (progress > .005f) {
        paint.box(stage, Color::rgb(0x111924, .33f * progress));
        auto& base = project.active().document->data.base;
        const float scale = std::min(.85f * zone.w / base.width(), .92f * zone.h / base.height());
        const float w = scale * base.width(), h = scale * base.height();
        Rect card{zone.x + (zone.w - w) * .5f, zone.y + (zone.h - h) * .5f, w, h};
        // Extra separation below the chosen sheet makes room for the insertion.
        for (std::size_t j = count; j-- > 0;) {
            auto i = first + j;
            auto d = hint.pages[i];
            const float level = float(count - 1 - j) / float(std::max<std::size_t>(1, count - 1));
            const float bend = (.115f + .395f * level + (i <= gap ? .105f : 0)) * progress;
            Rect sheet = card;
            sheet.x += (level - .5f) * .058f * w * progress;
            sheet.y += (.5f - level) * .04f * h * progress;
            auto entry = page_faces.find(d);
            ui::Picture front, back;
            if (entry != page_faces.end() && project.current(entry->second.key)) {
                front = entry->second.front;
                back = entry->second.back;
            }
            if (!front)
                if (auto it = cache.find(d); it != cache.end())
                    front = it->second.picture ? it->second.picture : it->second.thumb;
            float radius = .057f + .024f * level;
            auto draw = [&](ui::Picture pic, ui::PaperFace face, float value) {
                paint.paper(sheet, pic ? std::move(pic) : paper_pixel, {}, bend, radius, .07f * progress, face,
                            value * progress);
            };
            draw(front, ui::PaperFace::Front, 1);
            if (back)
                draw(back, ui::PaperFace::Through, .31f);
            draw(back, ui::PaperFace::Back, 1);
            if (i == gap) {
                const auto y = sheet.y + std::max(0.f, bend - radius) * sheet.h;
                auto tint = c.accent;
                tint.a *= progress;
                paint.line({sheet.x, y - .035f * h * progress}, {sheet.x + sheet.w, y + .035f * h * progress}, tint,
                           2.5f);
            }
        }
    }
    const auto side = std::min(188.f, zone.w * .58f);
    const float step = zone.h * .72f / count;
    auto strip = paint.clipped(zone);
    for (std::size_t j = 0; j < count; ++j) {
        auto i = j + first;
        const bool active = i == gap;
        auto y = zone.y + zone.h * .13f + step * (j + .5f);
        auto height = std::min(32.f, std::max(14.f, step - 3));
        auto tint = active ? c.accent : Color::rgb(0x1d202a, .8f);
        tint.a *= alpha;
        auto name = [&](std::size_t index) {
            if (index >= n)
                return tr("light.afterLast");
            auto d = hint.pages[index];
            auto found = std::ranges::find(project.drawings(), d, &Drawing::id);
            return found == project.drawings().end() ? std::string{} : found->name;
        };
        Rect band{zone.x, y - height / 2, side, height};
        strip.box(band, tint, 6);
        auto fg = active ? c.on_accent : Color::rgb(0xffffff);
        fg.a *= alpha;
        strip.text(band.inset(3), name(i) + "  ↓  " + name(i + 1), fg, 11, ui::Align::Center);
    }
    const auto maxw = std::min(164.f, zone.w * .6f);
    const auto maxh = std::min(103.f, zone.h * .45f);
    Rect badge{std::clamp(pos.x + 13, zone.x, zone.x + zone.w - maxw),
               std::clamp(pos.y - maxh * .5f, zone.y, zone.y + zone.h - maxh), maxw, maxh};
    strip.box(badge, Color::rgb(0x222937, .88f * alpha), 9, c.accent, 1.4f);
    auto incoming = hint.image;
    if (!incoming)
        if (auto it = cache.find(hint.moving); it != cache.end())
            incoming = it->second.thumb ? it->second.thumb : it->second.picture;
    if (incoming && maxh > 40) {
        Rect inner = badge.inset(5);
        inner.h -= 20;
        strip.image(fit(inner, incoming->width, incoming->height), incoming, alpha);
    }
    strip.text({badge.x + 6, badge.y + badge.h - 23, badge.w - 12, 21}, hint.title, Color::rgb(0xffffff, alpha), 11,
               ui::Align::Center);
}
void App::update_deck() {
    if (pinning.valid() && pinning.wait_for(0s) == std::future_status::ready && !gesture && !helper_drag && !dragging) {
        auto job = std::move(image_pins.front());
        image_pins.pop_front();
        try {
            auto ready = pinning.get();
            if (job.serial == project_serial &&
                std::ranges::find(project.drawings(), job.slot.owner, &Drawing::id) != project.drawings().end()) {
                auto id = project.insert_reference(std::move(ready.version), std::move(ready.data), job.title,
                                                   job.slot.owner, job.slot.scope, job.slot.gap,
                                                   preferences_.table.automatic ? preferences_.table.initial : 100);
                if (project.active_id() == job.slot.owner || job.slot.scope == shared) {
                    reference_to_move = id;
                    selected_light = job.slot.scope;
                    light_hidden = false;
                    request(id, true);
                    refresh_light();
                }
                message(tr("references.external_reference_pinned") + job.title);
            }
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    }
    if (!pinning.valid() && !image_pins.empty()) {
        auto& job = image_pins.front();
        pinning = std::async(std::launch::async, std::move(job.read));
    }
    bool changed = false;
    if (loading_face.valid() && loading_face.wait_for(0s) == std::future_status::ready) {
        try {
            auto image = loading_face.get();
            if (paper_deck && project.current(image.key)) {
                auto id = image.key.id;
                page_faces[id] = std::move(image);
                changed = true;
            }
        } catch (const std::exception&) {
        }
    }
    if (!paper_deck)
        return;
    auto now = Clock::now();
    auto& hint = *paper_deck;
    auto surface = deck_surfaces.find(hint.slot.surface);
    bool valid = surface != deck_surfaces.end() && scene().contains(surface->second);
    const bool closing = hint.ended != Clock::time_point{};
    if (!valid || hint.serial != project_serial || hint.slot.owner != project.active_id() || motion ||
        (closing && now - hint.ended >= 225ms)) {
        if (valid)
            scene().set_bounds(surface->second, {});
        paper_deck.reset();
        page_faces.clear();
        return;
    }
    if (!preferences_.liquid.reduce_motion && !loading_face.valid() && !closing) {
        const auto n = hint.pages.size(), count = std::min(n, max_fanned);
        auto index =
            hint.slot.on_canvas ? slot_at(hint.slot.area, hint.slot.cursor, n - 1) : std::min(n - 1, hint.slot.gap);
        auto start = std::min(index > count / 2 ? index - count / 2 : 0, n - count);
        std::erase_if(page_faces, [&](const auto& p) {
            auto preview = std::span(hint.pages).subspan(start, count);
            return !project.current(p.second.key) || std::ranges::find(preview, p.first) == preview.end();
        });
        for (auto id : std::span(hint.pages).subspan(start, count)) {
            if (page_faces.contains(id))
                continue;
            auto& data = project.drawing(id).document->data;
            auto key = project.key(id);
            page_faces.emplace(id, DeckPage{key});
            auto code = project.encoding();
            if (std::ranges::none_of(data.layers, [&](const auto& l) { return paint_back(l, code); }))
                continue;
            loading_face = std::async(std::launch::async, [data, key, code]() mutable {
                DocumentData back = data;
                for (std::size_t j = 0; j < data.layers.size(); ++j) {
                    if (paint_back(data.layers[j], code)) {
                        data.layers[j].common.flags[1] = 0;
                        if (back.layers[j].family == 0x10040000)
                            for (auto& plane : back.layers[j].planes)
                                if (plane.family != 0x12400001)
                                    plane.common.flags[1] = 0;
                    } else
                        back.layers[j].common.flags[1] = 0;
                }
                return DeckPage{key, raster_page(data), raster_page(back)};
            });
            break;
        }
    }
    if (changed || ((closing || now - hint.started < 245ms) && now - hint.last >= 8ms)) {
        hint.last = now;
        scene().invalidate(surface->second);
    }
}
}  // namespace retas::studio
