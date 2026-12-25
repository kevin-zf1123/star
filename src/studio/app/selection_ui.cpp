#include "app.hpp"
#include "../project/movement.hpp"
#include "../../tools/vector/vector_sweep.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/guide_tool.hpp"
#include "retas/floating_transform.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace retas::studio {
namespace {
struct Drag {
    double dx, dy, sx, sy;
    int degrees;
    FloatingTransformPoint center;
};
Drag transform_drag(Rect r, ui::Point a, ui::Point b) {
    const double cx = r.x + r.width * .5, cy = r.y + r.height * .5;
    const double dx = std::round(b.x - a.x), dy = std::round(b.y - a.y);
    const double x = std::max(1., r.width + 2 * (a.x < cx ? -dx : dx)),
                 y = std::max(1., r.height + 2 * (a.y < cy ? -dy : dy));
    auto angle = std::atan2(b.y - cy, b.x - cx) - std::atan2(a.y - cy, a.x - cx);
    return {dx,
            dy,
            x / std::max(1, r.width),
            y / std::max(1, r.height),
            int(std::lround(std::remainder(angle, 2 * std::numbers::pi) * 180 / std::numbers::pi)),
            {cx, cy}};
}
void require_transform(Document& doc, FloatingTransformOperation op) {
    if (doc.begin_floating_transform(op) != FloatingTransformBegin::Started)
        throw std::invalid_argument(tr("selection.require_raster"));
}
}  // namespace
bool App::has_edit_area() const {
    return project.editable() &&
           (whole_transform || preferences_.implicit_canvas || project.active().document->region_selection.active());
}
RegionSelection App::transform_area() const {
    const auto& doc = *project.active().document;
    if (whole_transform || (preferences_.implicit_canvas && !doc.region_selection.active()))
        return full_selection(doc.data.base.width(), doc.data.base.height());
    auto area = doc.region_selection;
    if (doc.data.dga)
        area.vector_flags = preferences_.line_selection;
    return area;
}
namespace {
void apply_to_art(App& app, Document& doc, const RegionSelection& area, const Homography& matrix) {
    auto targets = selected_art(doc.data, app.checked_art(), ArtUse::Transform);
    auto result = transform_checked_art(doc.data, area, doc.region_selection, matrix, targets,
                                        app.whole_transform || !doc.region_selection.active());
    publish_transform(doc, std::move(result), tool_name(Tool::Transform));
}
Homography scale_about(double x, double y, double sx, double sy) {
    return Homography::translate(x, y) * Homography::scale(sx, sy) * Homography::translate(-x, -y);
}
}  // namespace
void App::transform_selection(ui::Point a, ui::Point b) {
    auto& target = *project.active().document;
    const auto area = transform_area();
    if (!area.active())
        throw std::invalid_argument(tr("selection.first"));
    if (keys.transform_mode == 4) {
        begin_transform(false);
        return;
    }
    auto delta = transform_drag(area.document_bounds(), a, b);
    if (!keys.transform_mode) {
        const auto targets = selected_art(target.data, checked_art(), ArtUse::Transform);
        const auto pitch = movement::pitch(target.data, targets);
        if (pitch > 1) {
            delta.dx = movement::snap(b.x - a.x, pitch);
            delta.dy = movement::snap(b.y - a.y, pitch);
            if (delta.dx || delta.dy)
                apply_to_art(*this, target, area, Homography::translate(delta.dx, delta.dy));
            return;
        }
    }
    if (keys.transform_mode == 3) {
        if (!target.region_selection.active())
            return;
        if (delta.dx || delta.dy)
            select_region(move_selection(target.region_selection, target.data.base.width(), target.data.base.height(),
                                         int(delta.dx), int(delta.dy)),
                          tr("selection.move_only"));
        return;
    }
    if (!delta.dx && !delta.dy)
        return;
    if (!checked_art().empty() || whole_transform || !target.region_selection.active() ||
        (target.data.active_plane() && !target.data.active_plane()->raster)) {
        const auto pivot = ContinuousViewPoint{delta.center.x, delta.center.y};
        auto matrix = keys.transform_mode == 2   ? Homography::rotate(delta.degrees * std::numbers::pi / 180., pivot)
                      : keys.transform_mode == 1 ? scale_about(pivot.x, pivot.y, delta.sx, delta.sy)
                                                 : Homography::translate(delta.dx, delta.dy);
        apply_to_art(*this, target, area, matrix);
        return;
    }
    // An unsupported floating payload must leave pixels, selection and both
    // history directions intact. Only publish the accepted working copy.
    auto updated = target;
    const bool rotate = keys.transform_mode == 2;
    require_transform(updated, rotate ? FloatingTransformOperation::Rotate : FloatingTransformOperation::Scale);
    auto packet = updated.floating_transform()->state().packet;
    if (rotate) {
        packet = floating_transform_rotate_packet(packet, delta.degrees, delta.center);
        updated.release_floating_transform_rotate(packet, delta.degrees);
    } else if (keys.transform_mode == 1) {
        packet = floating_transform_scale_packet(packet, delta.sx, delta.sy, delta.center);
        updated.release_floating_transform_scale(packet);
    } else
        updated.position_floating_transform(int(delta.dx), int(delta.dy));
    if (updated.accept_floating_transform(tool_name(Tool::Transform)).accepted)
        std::swap(target, updated);
}
void App::flip_selection(bool vertical) {
    if (!project.editable() || gesture || helper_drag || motion)
        return;
    auto& target = *project.active().document;
    const auto area = transform_area();
    if (!area.active())
        throw std::invalid_argument(tr("selection.first"));
    cancel_transform();
    if (!checked_art().empty() || whole_transform || !target.region_selection.active() ||
        (target.data.active_plane() && !target.data.active_plane()->raster)) {
        const auto r = area.document_bounds();
        apply_to_art(*this, target, area,
                     scale_about(r.x + .5 * r.width, r.y + .5 * r.height, vertical ? 1 : -1, vertical ? -1 : 1));
        refresh();
        return;
    }
    auto updated = target;
    require_transform(updated, FloatingTransformOperation::Scale);
    updated.reverse_floating_transform(vertical);
    if (updated.accept_floating_transform(tool_name(Tool::Transform)).accepted) {
        std::swap(target, updated);
        refresh();
    }
}
void App::edit_guide(ui::Point p) {
    auto& doc = *project.active().document;
    if (!doc.guide.enabled)
        return;
    auto& records = doc.guide.records;
    bool vertical = guide_hit ? bool(records.at(*guide_hit).orientation) : keys.vertical_guide;
    auto point = truncate_view_point(p.x, p.y);
    Length at{double(vertical ? point.x : point.y), 0, doc.data.base.dpi};
    bool outside = vertical ? p.x < 0 || p.x >= doc.data.base.width() : p.y < 0 || p.y >= doc.data.base.height();
    if (!guide_hit) {
        if (outside)
            return;
        records.push_back({at, int(vertical), 0});
        try {
            doc.commit_guide_created(records.size() - 1, tr("selection.add_guide"));
        } catch (...) {
            records.pop_back();
            throw;
        }
        return;
    }
    auto index = *guide_hit;
    auto before = records.at(index);
    if (!outside && guide_coordinate(doc.guide, before) == int(at.value))
        return;
    std::vector<GuideSnapshot> history{{index, before}};
    if (outside) {
        doc.commit_guide_edit(history, GuideEditMode::Removed, tr("selection.remove_guide"));
        records.erase(records.begin() + index);
    } else {
        records[index].position = at;
        try {
            doc.commit_guide_edit(history, GuideEditMode::Modified, tr("selection.move_guide"));
        } catch (...) {
            records[index] = before;
            throw;
        }
    }
}
void App::paint_selection_tools(ui::Painter& p) {
    paint_guides(p);
    paint_line_highlight(p);
    const auto& doc = *project.active().document;
    const auto width = doc.data.base.width(), height = doc.data.base.height();
    const auto scale = paper.w / width;
    auto project_point = [&](double x, double y) {
        return paper_transform.map({float(paper.x + x * scale), float(paper.y + y * scale)});
    };
    auto guide = [&](bool vertical, float at, bool hot) {
        p.line(vertical ? project_point(at, 0) : project_point(0, at),
               vertical ? project_point(at, height) : project_point(width, at),
               ui::Color::rgb(hot ? 0xf57845 : 0x239ed6, hot ? 1.f : .85f), hot ? 1.5f : 1.f);
    };
    if (doc.guide.enabled) {
        bool live = effective_tool == Tool::Object && helper_drag && !helper.empty();
        for (std::size_t i = 0; i < doc.guide.records.size(); ++i) {
            auto& item = doc.guide.records[i];
            if (!live || guide_hit != i)
                guide(item.orientation, float(guide_coordinate(doc.guide, item)), false);
        }
        if (live) {
            auto vertical = guide_hit ? bool(doc.guide.records.at(*guide_hit).orientation) : keys.vertical_guide;
            guide(vertical, vertical ? helper.back().x : helper.back().y, true);
        }
    }
    if (!helper_drag || effective_tool != Tool::Transform || helper.empty() || !has_edit_area())
        return;
    auto r = transform_area().document_bounds();
    auto d = transform_drag(r, helper.front(), helper.back());
    auto angle = keys.transform_mode == 2 ? d.degrees * std::numbers::pi / 180. : 0.;
    const bool move = keys.transform_mode == 0 || keys.transform_mode == 3;
    auto point = [&](double u, double v) {
        auto x = u * r.width * (keys.transform_mode == 1 ? d.sx : 1.);
        auto y = v * r.height * (keys.transform_mode == 1 ? d.sy : 1.);
        return project_point(d.center.x + std::cos(angle) * x - std::sin(angle) * y + (move ? d.dx : 0),
                             d.center.y + std::sin(angle) * x + std::cos(angle) * y + (move ? d.dy : 0));
    };
    const ui::Point q[] = {point(-.5, -.5), point(.5, -.5), point(.5, .5), point(-.5, .5)};
    const auto color = ui::Color::rgb(0x2477d0);
    for (int i = 0; i < 4; ++i) {
        p.line(q[i], q[(i + 1) % 4], color, 1.2f);
        p.box({q[i].x - 3, q[i].y - 3, 6, 6}, ui::Color::rgb(0xffffff), 1, color, 1);
    }
}
struct App::LineHighlight {
    DrawingKey key;
    std::uint64_t revision{};
    unsigned mode{};
    ArtTargets targets;
    std::vector<std::array<ui::Point, 2>> segments;

    void append(const BaseInfo& base, const Layer& layer, const std::vector<std::size_t>& planes,
                const RegionSelection& area, std::shared_ptr<const drawing_edit::Index> index,
                const ProjectedStrokes* plotted = nullptr) {
        const auto start = segments.size();
        try {
            if (!plotted && !index)
                index = std::make_shared<drawing_edit::Index>(layer);
            const auto whole = (mode & 1u) == 0;
            const auto marked =
                whole ? indicated_lines(marked_drawing(base, layer, planes, area)) : std::set<int>{};
            for (auto j : planes) {
                if (layer.planes[j].raster)
                    continue;
                for (int id : vector_line_plane_references(layer.planes[j])) {
                    if (whole && !marked.contains(id))
                        continue;
                    const auto& stroke = plotted ? plotted->at(id) : index->at(id).stroke;
                    for (const auto& span : stroke.spans) {
                        auto draw = [&](double start, double end) {
                            auto at = [&](double t) {
                                auto coordinate = [&](double a, double c, double b) {
                                    return (span.linear ? std::lerp(a, b, t)
                                                        : std::lerp(std::lerp(a, c, t), std::lerp(c, b, t), t)) /
                                           16;
                                };
                                return ui::Point{
                                    float(layer.common.x + coordinate(span.start.x, span.control.x, span.end.x)),
                                    float(layer.common.y + coordinate(span.start.y, span.control.y, span.end.y))};
                            };
                            auto a = at(start);
                            const auto mid = at((start + end) * .5), b = at(end);
                            const float bend = std::hypot(a.x + b.x - 2 * mid.x, a.y + b.y - 2 * mid.y);
                            const int steps = std::clamp(int(std::ceil(std::sqrt(2 * bend))), 1, 128);
                            for (int k = 1; k <= steps; ++k) {
                                auto next = at(std::lerp(start, end, double(k) / steps));
                                segments.push_back({a, next});
                                a = next;
                            }
                        };
                        if (whole)
                            draw(0, 1);
                        else
                            for (auto part : drawing_edit::selected_parts(span, layer, area))
                                draw(part.first, part.last);
                    }
                }
            }
        } catch (const std::exception&) {
            // Optional geometry cannot invalidate the selection. Drop the
            // incomplete owner while keeping the other highlights and mask.
            segments.resize(start);
        }
    }
};

void App::poll_line_highlight() {
    if (!pending_line_highlight.valid() ||
        pending_line_highlight.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    auto result = pending_line_highlight.get();
    if (project.active_id() == result->key.id && project.current(result->key) &&
        project.active().document->region_selection_generation() == result->revision &&
        preferences_.line_selection == result->mode)
        line_highlight = std::move(result);
    // A more recent selection may be waiting for the one worker slot.
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
}

void App::paint_line_highlight(ui::Painter& paint) {
    const auto& doc = *project.active().document;
    if (!show_selection || !doc.data.dga || !doc.region_selection.active() || playing || free_transform) {
        line_highlight.reset();
        return;
    }
    const auto key = project.key(project.active_id());
    const auto revision = doc.region_selection_generation();
    const auto mode = preferences_.line_selection;
    auto targets = selected_art(doc.data, checked_art(), ArtUse::Transform);
    if (!line_highlight || line_highlight->key != key || line_highlight->revision != revision ||
        line_highlight->mode != mode || line_highlight->targets != targets) {
        // A pasted drawing may contain tens of thousands of curves. The
        // boundary is immediate. Build its detailed strokes off the UI thread
        // without letting a rapid sequence of cels queue more snapshots.
        std::size_t bytes{};
        for (auto& [i, _] : targets)
            if (drawing_edit::Index::supported(doc.data.layers[i]))
                bytes += doc.data.layers[i].specific.size();
        const bool warm = applied_transform && applied_transform->after == key;
        const bool background = !warm && bytes >= 256 * 1024;
        if (background && pending_line_highlight.valid())
            return;
        auto result = std::make_shared<LineHighlight>();
        result->key = key;
        result->revision = revision;
        result->targets = std::move(targets);
        result->mode = mode;
        auto area = doc.region_selection;
        area.vector_flags = mode;
        const int active = doc.data.current_layer;
        auto index = strokes.spatial(project);
        if (background) {
            std::map<std::size_t, Layer> selected;
            for (auto& [i, _] : result->targets)
                if (drawing_edit::Index::supported(doc.data.layers[i]))
                    selected.emplace(i, doc.data.layers[i]);
            pending_line_highlight = std::async(std::launch::async,
                [result, area = std::move(area), base = doc.data.base, selected = std::move(selected), active, index] {
                    for (const auto& [i, layer] : selected)
                        result->append(base, layer, result->targets.at(i), area, int(i) == active ? index : nullptr);
                    return result;
                });
            line_highlight.reset();
            return;
        }
        for (const auto& [i, planes] : result->targets) {
            const auto& layer = doc.data.layers[i];
            if (!drawing_edit::Index::supported(layer))
                continue;
            const auto* plotted = warm && applied_transform->strokes.contains(i) ? &applied_transform->strokes.at(i)
                                                                                : nullptr;
            result->append(doc.data.base, layer, planes, area, int(i) == active ? index : nullptr, plotted);
        }
        line_highlight = std::move(result);
    }
    const auto scale = paper.w / doc.data.base.width();
    auto point = [&](ui::Point p) { return paper_transform.map({paper.x + p.x * scale, paper.y + p.y * scale}); };
    auto visible = projected_canvas
                       ? paint.clipped(projected_canvas->view.transform.bounds(projected_canvas->view.paper))
                       : paint;
    for (const auto& segment : line_highlight->segments)
        visible.line(point(segment[0]), point(segment[1]), ui::Color::rgb(0x00afce, .86f), 2.4f);
}

void App::line_selection_options(float w, float& y) {
    constexpr std::array<unsigned, 3> flags{0x321, 0x322, 0x324};
    const auto current = std::ranges::find(flags, preferences_.line_selection) - flags.begin();
    label(21628, PropertyBody, {12, y, w, 23}, tr("selection.vectorLines"), 12);
    dropdown(
        21629, PropertyBody, {12, y + 23, w, 31},
        {tr("selection.clipLine"), tr("selection.touchLine"), tr("selection.insideLine")}, current,
        [this, flags](auto n) {
            if (preferences_.line_selection == flags.at(n))
                return;
            preferences_.line_selection = flags[n];
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
            rebuild = true;
            if (!settings_error && !opts.settings.empty())
                preferences_.save(opts.settings);
        },
        true);
    y += 59;
}

void App::selection_options(Tool tool, float w, float& y) {
    auto choice = [&](ui::Id id, std::initializer_list<const char*> choices, unsigned current, auto change) {
        std::vector<std::string> labels;
        for (auto key : choices)
            labels.push_back(tr(key));
        dropdown(id, PropertyBody, {12, y, w, 30}, labels, current, [this, change](auto n) {
            change(n);
            rebuild = true;
        });
        y += 35;
    };
    auto value = [&](ui::Id id, const char* title, int& field, int lo, int hi) {
        auto caption = tr(title) + "  ";
        label(id, PropertyBody, {12, y, w, 23}, caption + std::to_string(field));
        slider(id + 1, PropertyBody, {12, y + 23, w, 24}, lo, hi, field, [this, id, &field, caption](double v) {
            field = int(std::lround(v));
            sync_text(id, caption + std::to_string(field));
        });
        y += 52;
    };
    if (tool == Tool::Wand || tool == Tool::Trace || tool == Tool::Rectangle || tool == Tool::SelectLine) {
        property_group("shelf.select");
        property_key("selection.combine");
        label(21630, PropertyBody, {12, y, w, 22}, tr("selection.combine"), 12);
        y += 23;
        choice(21600, {"selection.replace", "selection.add", "selection.subtract", "selection.intersect"},
               keys.wand.create_type, [this](auto n) {
                   keys.wand.create_type = int(n);
                   queue_input_settings();
               });
        if (tool == Tool::Rectangle || tool == Tool::SelectLine)
            return;
        if (tool == Tool::Trace) {
            button(
                21601, PropertyBody, {12, y, w, 29}, tr("inspector.pressure"),
                [this] {
                    keys.trace.pressure_on = !keys.trace.pressure_on;
                    rebuild = true;
                },
                keys.trace.pressure_on);
            y += 34;
        } else {
            value(21602, "fill.margin", keys.wand.color_margin, 0, 255);
            button(
                21604, PropertyBody, {12, y, w, 29}, tr("fill.close"),
                [this] {
                    keys.wand.close_gap_on = !keys.wand.close_gap_on;
                    rebuild = true;
                },
                keys.wand.close_gap_on);
            y += 34;
            if (keys.wand.close_gap_on) {
                if (!options.physical_width)
                    value(21605, "fill.gap", keys.wand.close_gap_px, 0, 200);
                else {
                    auto number = [this] {
                        return tr("fill.gap") + ToolSize{&keys.wand.close_gap_px, &keys.wand.close_gap_mm, true}.text();
                    };
                    label(21605, PropertyBody, {12, y, w, 24}, number());
                    slider(21606, PropertyBody, {12, y + 24, w, 24}, 0, 20, keys.wand.close_gap_mm,
                           [this, number](double n) {
                               keys.wand.close_gap_mm = std::round(n * 10) / 10;
                               sync_text(21605, number());
                           });
                    y += 52;
                }
            }
        }
    } else if (tool == Tool::Object) {
        choice(21607, {"selection.horizontal", "selection.vertical"}, keys.vertical_guide,
               [this](auto n) { keys.vertical_guide = bool(n); });
        label(21608, PropertyBody, {12, y, w, 29}, tr("selection.guides"), 11);
        y += 34;
    } else if (tool == Tool::Transform) {
        choice(21627, {"area.inside", "area.full"}, whole_transform, [this](auto n) {
            cancel_transform();
            whole_transform = bool(n);
            if (keys.transform_mode == 4 && has_edit_area())
                begin_transform(false);
            rebuild = true;
        });
        choice(21609,
               {"selection.move_content", "selection.scale", "layout.rotate", "selection.move_only", "transform.free"},
               keys.transform_mode, [this](auto n) {
                   cancel_transform();
                   keys.transform_mode = unsigned(n);
                   if (n == 4)
                       begin_transform(false);
               });
        if (keys.transform_mode == 4) {
            button(
                21624, PropertyBody, {12, y, w, 30}, tr("transform.free"), [this] { begin_transform(false); },
                free_transform && !free_transform->lighting(), has_edit_area(), keys.hint("transform.help"));
            y += 35;
        }
        for (int i = 0; i < 2; ++i)
            icon(
                21610 + i, PropertyBody, {12 + i * (w / 2), y, w / 2 - 2, 30}, i ? Glyph::UpFlip : Glyph::LeftFlip,
                tr(i ? "selection.mirror_y" : "selection.mirror_x"), [this, i] { flip_selection(i != 0); }, false,
                has_edit_area(), 17);
        y += 36;
    } else if (tool == Tool::Dust) {
        choice(21612, {"selection.speck", "selection.hole", "selection.exact"}, keys.dust.dust_type,
               [this](auto n) { keys.dust.dust_type = int(n); });
        ToolSize size{&keys.dust.size_px, &keys.dust.size_mm,
                      keys.size_unit(Tool::Dust).value_or(options.physical_width)};
        auto title = tr("selection.dust_size") + "  ";
        label(21613, PropertyBody, {12, y, w, 23}, title + size.text());
        slider(21614, PropertyBody, {12, y + 23, w, 24}, size.step(), size.maximum(), size.value(),
               [this, size, title](double n) {
                   size.set(n);
                   sync_text(21613, title + size.text());
               });
        y += 53;
        button(21615, PropertyBody, {12, y, w, 30}, tr("selection.whole"), [this] { edit_command("FILTER_DUST"); });
        y += 36;
    }
}
}  // namespace retas::studio
