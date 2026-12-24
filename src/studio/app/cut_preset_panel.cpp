#include "app.hpp"
#include "../../document/layer_groups.hpp"
#include "../project/cut_io.hpp"
#include <algorithm>
#include <charconv>
#include <iomanip>
#include <sstream>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Rect;
using ui::Input;
using ui::Kind;
using ui::Widget;
using Editor = CutPresetForm::Editor;
using namespace std::chrono_literals;

std::string precise(double n) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(17) << n;
    return text.str();
}
unsigned count_tracks(const TimelineStage& stage) {
    return unsigned(std::ranges::count(stage.nodes, StageKind::Artwork, &StageNode::kind));
}
std::string full_name(const TimelineStage& stage, const StageNode& n) {
    auto path = stage.path(n.id);
    return path.empty() ? n.title : path + " / " + n.title;
}

void check_layout(CutStructure& structure) {
    cut_presets::normalize(structure);
    if (!structure.drawing)
        throw std::invalid_argument("cutPreset.needTrack");
    for (auto& node : structure.stage.nodes)
        if (node.title.empty() || !folders::valid_name(node.title))
            throw std::invalid_argument("cutPreset.badName");
}

void use_layout(CutWindow& cut, std::shared_ptr<const CutStructure> result, std::string title) {
    auto& model = *cut.preset;
    model.structure = std::move(result);
    model.title = std::move(title);
    cut.fields[8] = std::to_string(count_tracks(model.structure->stage));
    model.draft.reset();
    cut.error.clear();
}
void apply(CutWindow& cut, cut_presets::Preset item) {
    auto& spec = item.spec;
    cut.bank = spec.bank;
    cut.vector = spec.vector;
    cut.films.format = item.format;
    cut.preset->paper = std::move(spec.paper);
    cut.frames_on_paper = spec.frames_on_paper;
    cut.fields[3] = std::to_string(cut.frames_on_paper ? std::lround(cut.frames_on_paper->width) : spec.width);
    cut.fields[4] = std::to_string(cut.frames_on_paper ? std::lround(cut.frames_on_paper->height) : spec.height);
    cut.fields[5] = precise(spec.dpi);
    cut.fields[6] = std::to_string(spec.fps);
    cut.fields[7] = std::to_string(spec.frames);
    cut.seconds_frames = false;
    cut.fields[9] = std::to_string(spec.drawings);
    cut.fields[10] = std::to_string(spec.hold);
    use_layout(cut, std::move(spec.structure), std::move(item.title));
}
template <class F> void preset_action(App& app, F&& fn) {
    try {
        app.cut.error.clear();
        fn();
    } catch (const std::exception& e) {
        app.cut.error = tr(e.what());
    }
    app.rebuild = true;
}

template <class F> void begin_preset_job(CutWindow& cut, CutPresetJob::Type type, const fs::path& local, F fn) {
    if (cut.preset_job.pending.valid())
        throw std::runtime_error("cutPreset.busy");
    cut.preset_job = {type, cut.preset, local, std::async(std::launch::async, std::move(fn))};
    cut.preset->busy = true;
}

std::string new_title(const TimelineStage& stage, StageId parent, StageKind kind) {
    const auto base = kind == StageKind::Artwork
                          ? std::string{}
                          : tr(kind == StageKind::Folder ? "layers.folder_name" : "stage.newCamera") + " ";
    for (unsigned i = 1;; ++i) {
        auto name = base + std::to_string(i);
        if (kind == StageKind::Artwork) {
            name.clear();
            for (unsigned n = i; n; n = (n - 1) / 26)
                name.insert(name.begin(), char('A' + (n - 1) % 26));
        }
        if (!std::ranges::any_of(stage.nodes, [&](const auto& n) { return n.parent == parent && n.title == name; }))
            return name;
    }
}
bool has_camera(const TimelineStage& stage, StageId parent) {
    for (auto* node = stage.find(parent); node; node = stage.find(node->parent))
        if (node->kind == StageKind::Camera)
            return true;
    return false;
}
void pick_target(App& app, Id id, Id parent, Rect area, const CutStructure& t, bool editor) {
    std::vector<StageId> ids;
    std::vector<std::string> names;
    std::size_t selected = 0;
    for (const auto& n : t.stage.nodes)
        if (n.kind == StageKind::Artwork && !t.fixed.contains(n.id)) {
            if (n.id == t.drawing)
                selected = ids.size();
            ids.push_back(n.id);
            names.push_back(full_name(t.stage, n));
        }
    if (ids.empty()) {
        app.label(id, parent, area, tr("cutPreset.needTrack"), 12);
        return;
    }
    app.dropdown(id, parent, area, std::move(names), selected, [&app, ids = std::move(ids), editor](std::size_t index) {
        auto& form = *app.cut.preset;
        if (editor)
            form.draft->layout.drawing = ids.at(index);
        else {
            auto result = std::make_shared<CutStructure>(*form.structure);
            result->drawing = ids.at(index);
            form.structure = std::move(result);
        }
        app.rebuild = true;
    });
}
}  // namespace

void App::load_cut_preset(const fs::path& path, bool local) {
    if (!cut.preset || cut.page != CutPage::Create || path.empty())
        return;
    preset_action(*this, [&] {
        begin_preset_job(cut, CutPresetJob::Open, local ? path : fs::path{}, [path, encoding = opts.open.encoding] {
            if (ascii_lower(utf8(path.extension())) == ".clip")
                return cut_presets::from_clip(path, encoding);
            return cut_presets::read(path);
        });
    });
}
void App::poll_cut_preset() {
    auto& job = cut.preset_job;
    if (!job.pending.valid() || job.pending.wait_for(0s) != std::future_status::ready)
        return;
    auto form = job.owner.lock();
    if (!form || form != cut.preset || cut.page != CutPage::Create) {
        job = {};
        return;
    }
    form->busy = false;
    preset_action(*this, [&] {
        auto item = job.pending.get();
        if (job.type == CutPresetJob::Export) {
            message(tr("cutPreset.exported"));
            return;
        }
        form->source = job.local;
        if (job.type == CutPresetJob::Open)
            apply(cut, std::move(item));
        else {
            use_layout(cut, std::move(item.spec.structure), std::move(item.title));
            form->saved = cut_presets::list(opts.settings);
            message(tr("cutPreset.saved"));
        }
    });
    job = {};
}

void App::edit_cut_preset() {
    preset_action(*this, [&] {
        auto& form = *cut.preset;
        Editor edit;
        if (form.structure)
            edit.layout = *form.structure;
        else {
            unsigned count{};
            auto& v = cut.fields[8];
            const auto [end, err] = std::from_chars(v.data(), v.data() + v.size(), count);
            if (err != std::errc{} || end != v.data() + v.size() || !count || count > score_max_layers)
                throw std::invalid_argument("cut.range");
            edit.layout = cut_presets::standard(count);
        }
        edit.title = form.title.empty() ? cut.fields[0] : form.title;
        edit.selected = edit.layout.drawing;
        form.draft = std::move(edit);
    });
}

void App::write_cut_preset(bool external) {
    if (dialog || !cut.preset || !cut.preset->draft)
        return;
    preset_action(*this, [&] {
        auto& model = *cut.preset;
        auto& edit = *model.draft;
        check_layout(edit.layout);
        auto name = cut_io::component(edit.title);
        cut_presets::Preset item{edit.title, cut.creation_spec(std::make_shared<CutStructure>(edit.layout)),
                                 unsigned(cut.films.format)};
        if (!external) {
            auto file = cut_presets::location(opts.settings, item.title);
            if (file != model.source && fs::exists(fs::symlink_status(file)))
                throw std::invalid_argument("paper.name_used");
            begin_preset_job(cut, CutPresetJob::Save, file, [file, item = std::move(item)] {
                fs::create_directories(file.parent_path());
                cut_presets::write(file, item);
                return item;
            });
            return;
        }
        dialog = true;
        window->save_file(utf8(name) + ".starcut",
                          [this, form = cut.preset, item = std::move(item)](std::string value) {
                              dialog = false;
                              if (value.empty() || form != cut.preset || cut.page != CutPage::Create)
                                  return;
                              preset_action(*this, [&] {
                                  auto file = path_of(value);
                                  if (ascii_lower(utf8(file.extension())) != ".starcut")
                                      file += ".starcut";
                                  begin_preset_job(cut, CutPresetJob::Export, {}, [file, item = std::move(item)] {
                                      cut_presets::write(file, item);
                                      return item;
                                  });
                              });
                          });
    });
}

void App::cut_preset_controls(Id parent, float width) {
    auto& form = *cut.preset;
    const auto slim = width < 430;
    const auto edit = slim ? 75.f : 108.f, from = slim ? 79.f : 128.f;
    std::vector<std::string> items{tr("paper.custom")};
    std::size_t selected = 0;
    for (auto& path : form.saved) {
        if (path == form.source)
            selected = items.size();
        items.push_back(utf8(path.stem()));
    }
    if (form.structure && !selected) {
        selected = items.size();
        items.push_back(form.title.empty() ? tr("cutPreset.structure") : form.title);
    }
    dropdown(39700, parent, {0, 44, width - edit - from - 51, 35}, std::move(items), selected, [this](auto i) {
        auto& f = *cut.preset;
        if (i == 0) {
            f.source.clear();
            f.title.clear();
            f.structure.reset();
            f.paper = {};
            cut.error.clear();
            rebuild = true;
        } else if (i <= f.saved.size())
            load_cut_preset(f.saved[i - 1], true);
    });
    button(39701, parent, {width - edit - from - 46, 44, edit, 35}, tr("cutPreset.edit"),
           [this] { edit_cut_preset(); });
    auto pick = [this] {
        if (dialog)
            return;
        dialog = true;
        window->open_file([this, form = cut.preset](std::string value) {
            dialog = false;
            if (!value.empty() && cut.preset == form)
                load_cut_preset(path_of(value), false);
        });
    };
    button(39702, parent, {width - from - 41, 44, from, 35}, slim ? "CLIP…" : tr("cutPreset.fromClip"), pick, false,
           true, tr("cutPreset.templateTip"));
    icon(39703, parent, {width - 36, 44, 36, 35}, Glyph::ImportIn, tr("cutPreset.import"), pick);
}
void App::cut_preset_target(Id parent, float width) {
    if (auto structure = cut.preset->structure) {
        const auto name = std::min(110.f, width * .28f);
        label(15909, parent, {0, 392, name - 3, 35}, tr("cutPreset.target"));
        pick_target(*this, 39704, parent, {name, 392, width - name, 35}, *structure, false);
    } else
        label(15909, parent, {0, 392, width, 35}, tr("cut.last_hold"), 12);
}

void App::cut_preset_panel(Rect viewport) {
    if (!liquid.walls.empty())
        viewport = viewport.clipped(liquid.walls);
    auto& model = *cut.preset;
    const auto w = std::min(620.f, viewport.w - 18), h = std::min(model.busy ? 156.f : 648.f, viewport.h - 16);
    const float inner = w - 32;
    const bool slim = w < 450;
    const auto close = [this] {
        if (cut.preset->busy)
            return;
        cut.preset->draft.reset();
        cut.error.clear();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {viewport.x + (viewport.w - w) / 2, viewport.y + (viewport.h - h) / 2, w, h}, 50};
    modal.radius = 20;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == Input::Dismiss)
            close();
    };
    put(std::move(modal));
    label(39710, Dlg, {17, 9, w - 80, 35}, tr("cutPreset.structure"), 19);
    if (model.busy) {
        label(39711, Dlg, {17, 55, inner, 48}, tr("cutPreset.busy"), 14);
        return;
    }
    icon(39711, Dlg, {w - 50, 10, 33, 33}, Glyph::Close, tr("dialogs.cancel"), close);
    auto& e = *model.draft;
    auto& layout = e.layout;
    auto& stage = layout.stage;
    if (!stage.find(e.selected))
        e.selected = layout.drawing;
    auto* active = stage.find(e.selected);
    auto field = [&](Id id, Id parent, Rect box, const std::string& value, std::string name, auto change) {
        Widget input{id, parent, Kind::TextField, box, 0, value};
        input.accessible_name = std::move(name);
        input.on_event = [change](auto& scene, Id id, const auto& ev) {
            if (ev.type == Input::Change)
                change(scene.get(id).text);
            if (ev.type == Input::KeyDown && ev.key == ui::Key::Return)
                scene.focus(0);
        };
        put(std::move(input));
    };
    const Id body = 39712;
    const auto bodyHeight = std::max(100.f, h - 115);
    const auto listHeight = std::max(126.f, bodyHeight - 224);
    const auto caption = slim ? 66.f : 102.f;
    put({body, Dlg, Kind::Group, {14, 50, inner + 11, bodyHeight}});
    scene().set_vertical_scroll(body, listHeight + 221, 0);
    const bool canDelete = !model.source.empty();
    auto remove = canDelete ? (e.remove_pending ? 86.f : 38.f) : 0.f;
    label(39713, body, {0, 0, caption - 2, 34}, tr("paper.name"), 12);
    field(39714, body, {caption, 0, inner - caption - remove - 38, 34}, e.title, tr("paper.name"),
          [this](const auto& v) { cut.preset->draft->title = v; });
    icon(39715, body, {inner - 35 - remove, 0, 35, 34}, Glyph::ExportOut, tr("cutPreset.export"),
         [this] { write_cut_preset(true); });
    if (canDelete) {
        if (e.remove_pending)
            button(39716, body, {inner - remove, 0, remove, 34}, tr("paper.delete_confirm"), [this] {
                preset_action(*this, [&] {
                    auto& f = *cut.preset;
                    if (!f.source.empty() && std::ranges::find(f.saved, f.source) != f.saved.end()) {
                        fs::remove(f.source);
                        f.saved = cut_presets::list(opts.settings);
                        f.source.clear();
                        f.draft->remove_pending = false;
                    }
                });
            });
        else
            icon(39716, body, {inner - 35, 0, 35, 34}, Glyph::Remove, tr("cutPreset.remove"), [this] {
                cut.preset->draft->remove_pending = true;
                rebuild = true;
            });
    }
    const auto add = [this](StageKind kind) {
        preset_action(*this, [&] {
            auto& draft = *cut.preset->draft;
            auto& structure = draft.layout;
            auto next = structure.stage;
            auto* selected = next.find(draft.selected);
            StageNode node;
            node.kind = kind;
            node.parent = selected ? (selected->group() ? selected->id : selected->parent) : 0;
            node.title = new_title(next, node.parent, kind);
            node.row = count_tracks(next);
            if (kind == StageKind::Camera) {
                if (has_camera(next, node.parent))
                    throw std::invalid_argument("stage.nestedCamera");
                auto spec = cut.creation_spec({});
                node.width = spec.width;
                node.height = spec.height;
                node.motion[StageAxis::PivotX].base = node.motion[StageAxis::PositionX].base = spec.width * .5;
                node.motion[StageAxis::PivotY].base = node.motion[StageAxis::PositionY].base = spec.height * .5;
            } else if (kind == StageKind::Artwork && node.row >= score_max_layers)
                throw std::invalid_argument("cut.range");
            auto id = next.add(std::move(node));
            next.validate();
            structure.stage = std::move(next);
            draft.selected = id;
            cut_presets::normalize(structure);
        });
    };
    const float part = (inner - 12) / 3;
    button(39717, body, {0, 43, part, 34}, "+ " + tr("layers.folder_name"), [add] { add(StageKind::Folder); });
    button(39718, body, {part + 6, 43, part, 34}, "+ " + tr("cutPreset.track"), [add] { add(StageKind::Artwork); });
    button(39719, body, {2 * part + 12, 43, part, 34}, "+ " + tr("stage.newCamera"), [add] { add(StageKind::Camera); });
    const Id list = 39720;
    put({list, body, Kind::Group, {0, 85, inner, listHeight}});
    float y = 0;
    Id id = 25000000;
    const auto select = [this](StageId key) {
        cut.preset->draft->selected = key;
        cut.preset->draft->remove_pending = false;
        rebuild = true;
    };
    auto display = [&](auto&& self, StageId parent, unsigned depth) -> void {
        auto children = stage.children(parent);
        for (auto it = children.rbegin(); it != children.rend(); ++it) {
            const auto& n = *stage.find(*it);
            const auto x = std::min(inner * .33f, float(depth) * 17.f);
            const auto name = full_name(stage, n);
            const auto kind = n.kind == StageKind::Camera ? Glyph::Photo : n.group() ? Glyph::Folder : Glyph::Timeline;
            const auto fixed = layout.fixed.contains(n.id);
            const bool visible = n.look.visible.value_or(true);
            const auto info = n.id == layout.drawing ? tr("cutPreset.target")
                              : fixed                ? tr("film.fixed")
                                                     : std::string{};
            const auto tag = info.empty() ? 0.f : std::min(102.f, inner * .27f);
            icon(id++, list, {0, y, 32, 32}, visible ? Glyph::Eye : Glyph::EyeOff,
                 tr(visible ? "mix.hide" : "mix.show"), [this, key = n.id, visible] {
                     auto& tree = cut.preset->draft->layout.stage;
                     if (auto* n = tree.find(key))
                         n->look.visible = !visible;
                     rebuild = true;
                 });
            icon(id++, list, {x + 32, y, 30, 32}, kind, name, [key = n.id, select] { select(key); });
            Widget row{id++, list, Kind::Button, {x + 63, y, inner - 77 - x - tag, 32}};
            row.tip = name;
            row.accessible_name = name;
            row.align = ui::Align::Left;
            row.plain = true;
            row.selected = n.id == e.selected;
            row.paint = [this, selected = row.selected, title = n.title](auto& p, Rect bounds) {
                auto colors = ui::palette(scene().theme());
                p.text(bounds.inset(5), title, selected ? colors.on_accent : colors.ink, 13);
            };
            row.on_event = [select, key = n.id](auto&, Id, const auto& ev) {
                if (ev.type == Input::Action)
                    select(key);
            };
            put(std::move(row));
            if (tag > 0)
                label(id++, list, {inner - tag - 9, y, tag - 4, 32}, info, 11);
            y += 35;
            if (n.group())
                self(self, n.id, depth + 1);
        }
    };
    display(display, 0, 0);
    scene().set_vertical_scroll(list, y, e.scroll, 35);
    y = listHeight + 93;
    if (active) {
        const auto key = active->id;
        const auto siblings = stage.children(active->parent);
        const auto slot = std::size_t(std::ranges::find(siblings, key) - siblings.begin());
        const auto sorted = [this, key, parent = active->parent](StageId before) {
            preset_action(*this, [&] {
                auto& layout = cut.preset->draft->layout;
                layout.stage.move(std::array{key}, parent, before);
                cut_presets::normalize(layout);
            });
        };
        const auto up = slot + 2 < siblings.size() ? siblings[slot + 2] : 0, down = slot ? siblings[slot - 1] : 0;
        label(39721, body, {0, y, caption - 3, 34}, tr("layers.name"), 12);
        field(39722, body, {caption, y, inner - caption - 110, 34}, active->title, tr("layers.name"),
              [this, key](const auto& text) {
                  if (auto* n = cut.preset->draft->layout.stage.find(key))
                      n->title = text;
              });
        icon(
            39723, body, {inner - 106, y, 34, 34}, Glyph::Up, tr("stage.before"), [sorted, up] { sorted(up); }, false,
            slot + 1 < siblings.size());
        icon(
            39724, body, {inner - 70, y, 34, 34}, Glyph::Down, tr("stage.after"), [sorted, down] { sorted(down); },
            false, slot > 0);
        icon(39725, body, {inner - 34, y, 34, 34}, Glyph::Remove,
             tr(active->group() ? "stage.ungroup" : "files.delete"), [this, key] {
                 preset_action(*this, [&] {
                     auto& edit = *cut.preset->draft;
                     auto& tree = edit.layout.stage;
                     if (tree.find(key)->group())
                         tree.dissolve(key);
                     else {
                         std::erase_if(tree.nodes, [&](const auto& n) { return n.id == key; });
                         edit.layout.fixed.erase(key);
                     }
                     cut_presets::normalize(edit.layout);
                     edit.selected = edit.layout.drawing;
                     if (!edit.selected && !tree.nodes.empty())
                         edit.selected = tree.nodes.back().id;
                 });
             });
        y += 42;
        label(39726, body, {0, y, caption - 3, 34}, tr("stage.move"), 12);
        std::vector<std::string> folders{tr("stage.root")};
        std::vector<StageId> parents{0};
        std::size_t selected = 0;
        const bool camera = std::ranges::any_of(stage.nodes, [&](const auto& n) {
            return n.kind == StageKind::Camera && (n.id == key || stage.under(n.id, key));
        });
        for (const auto& n : stage.nodes)
            if (n.group() && n.id != key && !stage.under(n.id, key) && (!camera || !has_camera(stage, n.id))) {
                if (n.id == active->parent)
                    selected = parents.size();
                parents.push_back(n.id);
                folders.push_back(full_name(stage, n));
            }
        dropdown(39727, body, {caption, y, inner - caption, 34}, std::move(folders), selected,
                 [this, parents = std::move(parents), key, selected](auto i) {
                     if (i == selected)
                         return;
                     preset_action(*this, [&] {
                         auto& tree = cut.preset->draft->layout;
                         tree.stage.move(std::array{key}, parents.at(i));
                         cut_presets::normalize(tree);
                     });
                 });
        y += 42;
    }
    label(39728, body, {0, y, caption - 3, 34}, tr("cutPreset.target"), 12);
    pick_target(*this, 39729, body, {caption, y, inner - caption, 34}, layout, true);
    const auto b = h - 48;
    const auto side = std::min(129.f, (inner - 12) / 3);
    label(39730, Dlg, {15, b - 23, inner, 22}, cut.error.empty() ? tr("cutPreset.hint") : cut.error, 11);
    button(39731, Dlg, {15, b, side, 35}, tr("dialogs.cancel"), close);
    button(
        39732, Dlg, {w - 2 * side - 22, b, side, 35}, tr("cutPreset.save"), [this] { write_cut_preset(false); }, false,
        !opts.settings.empty());
    button(
        39733, Dlg, {w - side - 16, b, side, 35}, tr("stage.apply"),
        [this] {
            preset_action(*this, [&] {
                auto& edit = *cut.preset->draft;
                check_layout(edit.layout);
                use_layout(cut, std::make_shared<const CutStructure>(std::move(edit.layout)), std::move(edit.title));
            });
        },
        true);
}
}  // namespace retas::studio
