#include "app.hpp"
#include "../media/preview_image.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../io/cel/edit_source.hpp"
#include "../../vector/vector_byte_sink.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/layer_plane.hpp"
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
    // The sheets turn down toward the artist. The lowest gap in the
    // fan is the first row of the unturned light-table list.
    float v = std::clamp(((p.y - r.y) / r.h - .13f) / .72f, 0.f, 1.f);
    return count - std::min(count, std::size_t(std::floor(v * (count + 1))));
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
    const auto page = project.working_sheet();
    auto place = [&](std::size_t gap) {
        result.visual_gap = gap;
        result.above = result.scope == local && gap <= page.above;
        result.gap = gap - (result.scope == local && !result.above);
    };
    auto expand = [&] {
        result.fan = true;
        const auto count = project.light_rows(local).size();
        const auto index = slot_at(result.area, at, count + project.references(shared).size());
        if (index > count) {
            result.scope = shared;
            result.gap = index - count;
            result.visual_gap = index;
        } else
            place(index);
    };
    if (hit == Canvas && !file_view.open && !xview.open) {
        result.on_canvas = true;
        result.area = scene().bounds(Canvas);
        expand();
        return result;
    }
    for (auto id = hit; id; id = scene().get(id).parent) {
        if (auto it = light_drop_targets.find(id); it != light_drop_targets.end()) {
            result.scope = it->second.second;
            result.area = scene().bounds(id);
            if (auto pos = table_gaps.find(id); pos != table_gaps.end())
                place(pos->second(at));
            else
                place(result.scope == local ? page.above + 1 : project.references(shared).size());
            return result;
        }
        for (auto& [view, panel] : panels.layout.panels) {
            if (panel.kind != Panel::Layers && panel.kind != Panel::LightTable)
                continue;
            auto body = panels.control(view, PanelScroll);
            if (!body || !scene().contains(*body))
                continue;
            // A panel's empty space hits its backing panel instead of the
            // non-scrolling content group. Keep that space a drop target.
            const auto port = panels.control(view, 27201);
            if (id != *body && id != port && id != scene().get(*body).parent)
                continue;
            result.area = scene().bounds(id == port ? id : *body);
            if (!result.area.contains(at))
                continue;
            if (panel.kind == Panel::Layers)
                expand();
            else
                place(page.above + 1);
            return result;
        }
    }
    return {};
}
void App::insert_film(const LightSlot& slot, ReferenceKey row, std::optional<ReferenceScope> from) {
    const auto id = row.drawing;
    if (!id || slot.owner != project.active_id())
        return;
    if (id == slot.owner && slot.scope == local) {
        message(tr("light.same"));
        return;
    }
    if (from) {
        project.move_reference(row, *from, slot.scope, slot.gap, slot.above);
        if (checked_lights.erase({*from, row}))
            checked_lights.insert({slot.scope, row});
        if (light_anchor == LightKey{*from, row})
            light_anchor = LightKey{slot.scope, row};
    } else {
        row = project.reference(std::array{id}, slot.scope).front().key();
        forget_light_checks();
        if (preferences_.table.automatic)
            project.set_reference_opacity(row, preferences_.table.initial, slot.scope);
        project.move_reference(row, slot.scope, slot.scope, slot.gap, slot.above);
    }
    light_hidden = false;
    reference_to_move = row;
    selected_light = slot.scope;
    request(id, true);
    composition.clear();
    refresh_light();
}
void App::drop_picture(LightSlot slot, const BrowserItem& item, ui::Picture shown, std::shared_ptr<void> lease) {
    std::shared_ptr<DocumentData> snapshot;
    if (item.drawing && !shown) {
        if (!item.serial || item.serial == project_serial) {
            insert_film(slot, item.drawing, {});
            return;
        }
        auto* source = session(item.serial);
        if (!source)
            return;
        // A cross-project registration owns the edit at drop time, including
        // ink that has never been saved to the source file.
        snapshot = std::make_shared<DocumentData>(source->project.drawing(item.drawing).document->data);
    }
    auto* record = item.record ? gallery.library.find(item.record) : nullptr;
    auto token = record ? record->locator : Bytes{};
    auto asset = utf8(item.file);
    if (snapshot)
        asset = "drawing/" + std::to_string(item.serial) + "/" + std::to_string(item.drawing);
    if (shown)
        asset += "#view";
    image_pins.push_back({project_serial, slot, item.name,
                          [file = item.file, token = std::move(token), asset = std::move(asset),
                           lease = std::move(lease), shown = std::move(shown), snapshot = std::move(snapshot)] {
                              DocumentData data;
                              if (snapshot)
                                  data = std::move(*snapshot);
                              else if (shown)
                                  data = media::reference_pixels(*shown);
                              else {
                                  auto access = media::resolve(file, token);
                                  auto extension = ascii_lower(utf8(access.file.extension()));
                                  if (extension == ".cel" || extension == ".dga")
                                      data = decode_cel(read_file(access.file));
                                  else
                                      data = media::reference_document(access.file);
                              }
                              storage_detail::optimize(data);
                              auto bytes = std::make_shared<const Bytes>(storage_detail::encode_edit_source(data));
                              return ImagePin{Version{asset, 1, std::move(bytes)}, std::move(data)};
                          }});
    message(tr("reference.loading"));
}
bool App::drag_reference(const ui::Event& event, bool release, ReferenceKey row, const BrowserItem* external,
                         ui::Picture shown, std::optional<ReferenceScope> origin, std::shared_ptr<void> lease) {
    auto drawing = row.drawing;
    auto [surface, at] = drop_position(event);
    auto target = light_slot(at, surface);
    if (!target) {
        close_deck();
        return false;
    }
    ui::Picture foreign;
    if (external && external->serial && external->serial != project_serial) {
        auto* source = session(external->serial);
        if (!source)
            return false;
        if (source->project.packed())
            lease = source->project.package_lease();
        if (auto it = source->cache.find(drawing); it != source->cache.end())
            foreign = it->second.picture ? it->second.picture : it->second.thumb;
        drawing = 0;
    }
    const auto& slot = *target;
    if (!paper_deck || paper_deck->serial != project_serial || paper_deck->slot.owner != slot.owner ||
        paper_deck->slot.surface != slot.surface || paper_deck->slot.on_canvas != slot.on_canvas ||
        paper_deck->slot.fan != slot.fan || paper_deck->moving != drawing || paper_deck->ended != Clock::time_point{}) {
        if (paper_deck) {
            auto previous = deck_surfaces.find(paper_deck->slot.surface);
            if (previous != deck_surfaces.end() && scene().contains(previous->second))
                scene().set_bounds(previous->second, {});
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
            paper_deck.reset();
            page_faces.clear();
        }
        auto& hint = paper_deck.emplace(PaperDeck{});
        hint.started = Clock::now();
        hint.serial = project_serial;
        hint.original = paper;
        hint.transform = paper_transform;
        hint.origin = origin;
        hint.moving = drawing;
        hint.image = shown ? shown : foreign;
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
    hint.pages.clear();
    if (slot.fan) {
        for (auto scope : {local, shared})
            for (auto& item : project.light_rows(scope))
                hint.pages.push_back(item.id);
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
    }
    if (auto i = deck_surfaces.find(surface); i != deck_surfaces.end() && scene().contains(i->second)) {
        scene().set_bounds(i->second, slot.on_canvas ? Rect{} : slot.area);
        scene().invalidate(i->second);
    }
    if (release) {
        close_deck(true);
        if (external)
            drop_picture(slot, *external, shown, std::move(lease));
        else
            insert_film(slot, row, origin);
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
    auto [surface, point] = drop_position(e);
    auto target = light_slot(point, surface);
    // OS drops on the main view open a document. Internal gallery/film
    // drags still go through drag_reference and may open the paper stack.
    if (!target || target->on_canvas) {
        close_deck();
        return false;
    }
    BrowserItem item{utf8(file.filename()), {}, file};
    const bool hover = dropped.phase == Phase::Hover;
    if (target->fan && !hover) {
        close_deck(true);
        if (!project.editable()) {
            message(tr("picture.needLayer"));
            return true;
        }
        image_pins.push_back(
            {project_serial, *target, item.name,
             [file, lease = dropped.temporary] { return ImagePin{{}, media::reference_document(file)}; }, true});
        message(tr("reference.loading"));
        return true;
    }
    bool handled = drag_reference(e, !hover, 0, hover ? nullptr : &item, {}, {}, dropped.temporary);
    return hover || handled;
}
void App::deck_overlay(Id surface) {
    ui::Widget w{dynamic_id++, 0, ui::Kind::Group, {}, 505};
    w.surface = surface;
    deck_surfaces[surface] = w.id;
    if (paper_deck && !paper_deck->slot.on_canvas && paper_deck->slot.surface == surface)
        w.bounds = paper_deck->slot.area;
    w.hit_test = [](auto, auto) { return false; };
    w.paint = [this, surface](auto& p, Rect rect) {
        if (paper_deck && paper_deck->slot.surface == surface && paper_deck->serial == project_serial &&
            !paper_deck->slot.on_canvas && paper_deck->ended == Clock::time_point{}) {
            // Dragging over the light-table panel is a list insertion only.
            auto accent = ui::palette(scene().theme()).accent;
            const auto y = std::clamp(paper_deck->slot.cursor.y, rect.y, rect.y + rect.h);
            p.box(rect.inset(1), Color::rgb(0x639ef2, .08f), 7, accent, 1.3f);
            p.line({rect.x + 5, y}, {rect.x + rect.w - 5, y}, accent, 2.5f);
        }
    };
    put(std::move(w));
}
void App::close_deck(bool settle) {
    if (!paper_deck || paper_deck->ended != Clock::time_point{})
        return;
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    if (paper_deck->slot.fan && !preferences_.liquid.reduce_motion) {
        auto& hint = *paper_deck;
        hint.ended = Clock::now();
        hint.release_progress =
            std::clamp(std::chrono::duration<float, std::milli>(hint.ended - hint.started).count() / 365.f, 0.f, 1.f);
        hint.settled = settle;
        if (hint.release_progress > .01f)
            return;
    }
    auto id = deck_surfaces.find(paper_deck->slot.surface);
    if (id != deck_surfaces.end() && scene().contains(id->second))
        scene().set_bounds(id->second, {});
    paper_deck.reset();
    page_faces.clear();
}
void App::paint_deck(ui::Painter& p, Rect host) {
    const auto& hint = *paper_deck;
    const auto& slot = hint.slot;
    const auto original = hint.original.empty() ? paper : hint.original;
    const auto transform = hint.original.empty() ? paper_transform : hint.transform;
    const auto stage = slot.on_canvas ? slot.area : host;
    if (stage.w < 80 || stage.h < 72 || original.empty() || hint.pages.empty()) {
        p.transformed_image(paper, assembled, paper_transform);
        return;
    }
    const auto now = Clock::now();
    const bool closing = hint.ended != Clock::time_point{};
    const auto smooth = [](float x) {
        x = std::clamp(x, 0.f, 1.f);
        return x * x * (3 - 2 * x);
    };
    const float elapsed = std::chrono::duration<float, std::milli>(now - (closing ? hint.ended : hint.started)).count();
    const float t = preferences_.liquid.reduce_motion ? 1.f
                    : closing                         ? hint.release_progress - elapsed / 300.f
                                                      : elapsed / 365.f;
    const float shrink = smooth(t / .43f);
    const float fan = smooth((t - .43f) / .57f);
    const auto n = hint.pages.size();
    const auto gap = std::min(n, slot.visual_gap);
    const auto count = std::min(n, max_fanned);
    const auto first = std::min(gap > count / 2 ? gap - count / 2 : 0, n - count);
    const auto zone = stage.inset(std::min(12.f, stage.w * .04f));
    const float rail = std::min(148.f, zone.w * .29f);
    const float shift = std::min(zone.h * .25f, float(count - 1) * 56.f);
    const float opening = std::min(36.f, zone.h * .085f);
    const auto card = fit({zone.x + rail + 8, zone.y + zone.h * .16f, zone.w - rail - 16, zone.h * .68f - shift * .42f},
                          assembled->width, assembled->height);
    // Animate the canvas image itself. Keep the view's logical scale, center
    // and handedness unchanged, including when a drag is cancelled mid-fold.
    const auto origin = transform.map({original.x + original.w * .5f, original.y + original.h * .5f});
    const Point center{std::lerp(origin.x, card.x + card.w * .5f, shrink),
                       std::lerp(origin.y, card.y + card.h * .5f, shrink)};
    const float w = std::lerp(original.w, card.w, shrink), h = std::lerp(original.h, card.h, shrink);
    const float sign = transform.x.x * transform.y.y - transform.x.y * transform.y.x < 0 ? -1.f : 1.f;
    const float rotation = std::atan2(transform.x.y * sign, transform.x.x * sign) * (1 - shrink);
    const float cs = std::cos(rotation), sn = std::sin(rotation);
    ui::Affine pose{{cs * sign, sn * sign}, {-sn, cs}, {}};
    const auto pivot = pose.map(center);
    pose.offset = {center.x - pivot.x, center.y - pivot.y};
    const Rect base{center.x - w * .5f, center.y - h * .5f, w, h};
    const auto colors = ui::palette(scene().theme());
    if (shrink > 0)
        p.box(stage, Color::rgb(0x101825, .21f * shrink));
    if (fan < 1)
        p.transformed_image(base, assembled, pose, {1, 1, 1, 1 - smooth(fan * 3)}, ui::Sampling::Linear);
    if (fan <= 0)
        return;
    auto paint = p.clipped(stage);
    static const auto stock = std::make_shared<ui::Image>(1, 1);
    const float step = count > 1 ? shift / float(count - 1) : 0;
    auto position = [&](std::size_t i) {
        const float depth = float(i - first) - float(count - 1) * .5f;
        const float separate = i >= gap ? .5f : -.5f;
        return Rect{base.x + fan * depth * std::min(4.f, w * .012f), base.y - fan * (depth * step + separate * opening),
                    w, h};
    };
    // The first row is closest to the artist. Paint from back to front
    // and use the exact same gap index as the final insertion operation.
    for (std::size_t j = count; j-- > 0;) {
        const auto i = first + j;
        const auto id = hint.pages[i];
        auto sheet = position(i);
        const float depth = float(j) / float(std::max<std::size_t>(1, count - 1));
        const float bend = fan * (.045f + .075f * (1 - depth) + (i < gap ? .055f : 0));
        const float radius = .026f + .01f * depth;
        const float visible = j == 0 ? smooth(fan * 3) : fan;
        ui::Picture front, back;
        if (auto it = page_faces.find(id); it != page_faces.end() && project.current(it->second.key)) {
            front = it->second.front;
            back = it->second.back;
        }
        if (!front)
            if (auto it = cache.find(id); it != cache.end())
                front = it->second.picture ? it->second.picture : it->second.thumb;
        if (!front && id == slot.owner)
            front = assembled;
        const ui::Affine page_pose{{sign, 0}, {0, 1}, {sign < 0 ? 2 * sheet.x + sheet.w : 0, 0}};
        auto draw = [&](const ui::Picture& image, ui::PaperFace face, float alpha) {
            paint.paper(sheet, image ? image : stock, page_pose, bend, radius, .025f * fan, face, visible * alpha);
        };
        paint.box({sheet.x + 1, sheet.y + sheet.h - 1, sheet.w, 4}, Color::rgb(0x0b1020, .28f * fan), 1.5f);
        draw(front, ui::PaperFace::Front, 1);
        if (back)
            draw(back, ui::PaperFace::Through, .31f);
        draw(back, ui::PaperFace::Back, 1);
    }
    auto name = [&](std::size_t index) {
        if (index == n)
            return tr("light.afterLast");
        const auto id = hint.pages[index];
        if (id == slot.owner)
            return tr("light.working");
        const auto found = std::ranges::find(project.drawings(), id, &Drawing::id);
        return found == project.drawings().end() ? std::string{} : found->name;
    };
    // Labels, the opening and hit testing all mirror the same physical gap.
    const float pitch = stage.h * .72f / float(n + 1);
    const float height = std::min(30.f, std::max(16.f, pitch - 3));
    const auto layout_y = [&](std::size_t index) { return stage.y + stage.h * .13f + pitch * (float(n - index) + .5f); };
    auto accent = colors.accent;
    accent.a *= fan;
    if (hint.settled)
        accent = Color::rgb(0x43b884, fan);
    const float spacing = std::max(pitch, height + 3);
    const auto anchor = std::clamp(layout_y(gap), zone.y + height * .5f, zone.y + zone.h - height * .5f);
    for (std::size_t i = first; i <= first + count; ++i) {
        const float y = anchor + (float(gap) - float(i)) * spacing;
        if (y < zone.y + height * .5f || y > zone.y + zone.h - height * .5f)
            continue;
        const bool active = i == gap;
        const auto label = i == 0   ? tr("light.front")
                           : i == n ? tr("light.afterLast")
                                    : name(i - 1) + "  /  " + name(i);
        Rect band{zone.x, y - height * .5f, rail, height};
        paint.box(band, active ? accent : Color::rgb(0x1c2431, .86f * fan), 6);
        auto ink = active ? colors.on_accent : Color::rgb(0xffffff);
        ink.a *= fan;
        paint.text(band.inset(3), label, ink, 11, ui::Align::Center);
    }
    const auto front = position(first), back = position(first + count - 1);
    const float insert = gap == first           ? front.y + front.h + 5
                         : gap == first + count ? back.y - 5
                                                : (position(gap - 1).y + position(gap).y) * .5f;
    auto x = gap == first ? front.x : position(gap - 1).x;
    paint.line({zone.x + rail, anchor}, {x, insert}, accent, 1.4f);
    paint.line({x, insert}, {x + w, insert}, accent, 2.6f);
    const float badge_w = std::min(w, 160.f);
    const float badge_h = std::min(24.f, opening);
    Rect badge{x + (w - badge_w) * .5f, insert - badge_h * .5f, badge_w, badge_h};
    paint.box(badge, accent, 6);
    auto ink = colors.on_accent;
    ink.a *= fan;
    ui::Picture incoming = hint.image;
    if (!incoming)
        if (auto it = cache.find(hint.moving); it != cache.end())
            incoming = it->second.thumb;
    if (incoming && badge.w > 65) {
        Rect sample{badge.x + 3, badge.y + 2, 28, badge.h - 4};
        paint.image(fit(sample, incoming->width, incoming->height), incoming, fan);
        badge.x += 31;
        badge.w -= 31;
    }
    paint.text(badge.inset(2), hint.title, ink, 11, ui::Align::Center);
}
void App::pick_layer_images() {
    if (!project.editable() || motion)
        return;
    choose_image(PickContent::Images, [this, owner = project.active_id()](fs::path file, auto lease, bool) {
        if (project.active_id() != owner || !project.editable())
            return;
        image_pins.push_back({project_serial, LightSlot{owner}, utf8(file.filename()),
                              [file = std::move(file), lease = std::move(lease)] {
                                  return ImagePin{{}, media::reference_document(file)};
                              },
                              true});
        message(tr("reference.loading"));
    });
}
void App::insert_picture_layer(DrawingId owner, const std::string& name, const DocumentData& data) {
    if (project.active_id() != owner || !project.editable() || !data.active_plane() || !data.active_plane()->raster)
        throw std::invalid_argument("picture.needLayer");
    auto& doc = *project.active().document;
    auto& page = doc.data.base;
    auto raster = *data.active_plane()->raster;
    raster.resolution = page.dpi;
    auto dimensions = make_document(raster.width, raster.height, 32, page.dpi);
    LayerCreateOptions settings;
    try {
        settings.name = encode_native_preference_text(utf8(path_of(name).stem()), project.encoding());
    } catch (const std::exception&) {
    }
    if (settings.name.empty() || settings.name.size() > 255)
        settings.name = ascii("Image");
    auto layer = make_layer(dimensions.base, settings);
    const auto offset = paper_offset(project.paper_alignment().image, page.width(), page.height(), raster.width,
                                     raster.height);
    layer.common.x = offset[0];
    layer.common.y = offset[1];
    layer.planes.front().raster = std::move(raster);
    layer.planes.front().pixels_changed = true;
    const auto index = std::size_t(doc.data.current_layer);
    layer.appearance.group = doc.data.layers.at(index).appearance.group;
    doc.insert_layer(index + 1, std::move(layer), tr("picture.addLayer"));
    resolve_tool();
    refresh();
    message(tr("picture.addLayer") + " · " + name);
}
void App::update_deck() {
    if (pinning.valid() && pinning.wait_for(0s) == std::future_status::ready && !gesture && !helper_drag && !dragging) {
        auto job = std::move(image_pins.front());
        image_pins.pop_front();
        try {
            auto ready = pinning.get();
            if (job.layer && job.serial == project_serial)
                insert_picture_layer(job.slot.owner, job.title, ready.data);
            else if (job.serial == project_serial &&
                     std::ranges::find(project.drawings(), job.slot.owner, &Drawing::id) != project.drawings().end()) {
                auto id = project.insert_reference(
                    std::move(ready.version), std::move(ready.data), job.title, job.slot.owner, job.slot.scope,
                    job.slot.gap, preferences_.table.automatic ? preferences_.table.initial : 100, job.slot.above);
                if (project.active_id() == job.slot.owner || job.slot.scope == shared) {
                    forget_light_checks();
                    reference_to_move = project.references(job.slot.scope).at(job.slot.gap).key();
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
        (closing &&
         std::chrono::duration<float, std::milli>(now - hint.ended).count() >= hint.release_progress * 300.f)) {
        if (valid)
            scene().set_bounds(surface->second, {});
        paper_deck.reset();
        page_faces.clear();
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
        return;
    }
    if (!hint.slot.fan || hint.pages.empty())
        return;
    if (!preferences_.liquid.reduce_motion && !loading_face.valid() && !closing) {
        const auto n = hint.pages.size(), count = std::min(n, max_fanned);
        auto index = std::min(n, hint.slot.visual_gap);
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
    if (changed || ((closing || now - hint.started < 390ms) && now - hint.last >= 8ms)) {
        hint.last = now;
        scene().invalidate(surface->second);
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
    }
}
}  // namespace retas::studio
