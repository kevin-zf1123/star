#include "../../io/brush/sut.hpp"
#include "../project/labels.hpp"
#include "size_steps.hpp"
#include "app.hpp"
#ifdef __ANDROID__
#include "../../platform/android.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace retas::studio {
using namespace std::chrono_literals;
namespace {
void put_preset(brush::Library& library, brush::Preset item) {
    auto it = std::ranges::find(library, item.id, &brush::Preset::id);
    if (it == library.end())
        library.push_back(std::move(item));
    else
        *it = std::move(item);
}
template <class T> bool finished(std::future<T>& job) {
    return job.valid() && job.wait_for(0s) == std::future_status::ready;
}
void remove_slot(InputProfile& profile, std::string_view id) {
    std::erase_if(profile.tools, [&](const Binding& b) { return b.subtool == id; });
    std::erase_if(profile.rules, [&](const ModifierRule& r) { return r.subtool == id || r.target == id; });
    auto* target = profile.slot(id);
    if (!target || !target->owns_tip())
        return;
    const auto family = target->tool;
    if (profile.current(family) == id)
        profile.selected.erase(family);
    std::erase_if(profile.subtools, [&](const Subtool& s) { return s.id == id; });
}
}  // namespace
void BrushBook::start(const fs::path& bundle, const fs::path& settings) {
    installed = brush::sut::installed_catalog();
    factory = brush::builtins();
    if (!settings.empty()) {
        path = settings;
        path.replace_extension(".brushes.msgpack");
    }
    std::error_code error;
    if (bundle.empty() && (path.empty() || (!fs::exists(path, error) && !error))) {
        ready = true;
        return;
    }
    loading = std::async(std::launch::async, [bundle, target = path] {
        InstalledBrushes incoming;
        if (!bundle.empty())
            try {
                incoming.bundled = brush::read_library(bundle);
            } catch (const std::exception&) {
                incoming.failed = true;
            }
        if (!target.empty() && fs::exists(target)) {
            if (fs::is_symlink(target) || !fs::is_regular_file(target))
                throw std::invalid_argument("brush.invalid");
            incoming.edited = brush::read_overrides(target, incoming.bundled);
        }
        return incoming;
    });
}
void BrushBook::save() {
    if (!dirty || saving.valid() || protected_file || path.empty())
        return;
    saving = std::async(std::launch::async, [file = path, snapshot = edited] {
        if (fs::is_symlink(file))
            throw std::invalid_argument("brush.invalid");
        brush::save_library(file, snapshot);
    });
    dirty = false;
}
const brush::Preset* BrushBook::initial(std::string_view id) const {
    auto it = std::ranges::find(factory, id, &brush::Preset::id);
    return it == factory.end() ? nullptr : &*it;
}
void App::start_brushes() {
    brush_book.start(opts.brushes, opts.settings);
    if (!preferences_.csp_tools.empty() || !preferences_.csp_materials.empty())
        brush_book.installed =
            brush::sut::installed_catalog(preferences_.csp_tools, preferences_.csp_materials, preferences_.language);
    if (brush_book.installed && std::ranges::any_of(keys.subtools, [](const auto& s) {
            return s.id.starts_with("csp-") && !s.toolbox && s.shelf_group.empty();
        }))
        list_local_tools();
    for (auto& item : brush_book.factory)
        if (&item == &brush_book.factory.front() || !keys.removed_defaults.contains(item.id))
            keys.add_brush(item, options);
    if (brush_book.ready && !options.ink_style)
        keys.select(brush_book.factory.front().id, options);
}
void App::poll_brushes() {
    auto& shelf = brush_book;
#ifdef __ANDROID__
    if (shelf.selecting_materials) {
        try {
            if (auto path = android::picked_csp_folder()) {
                bool materials = *shelf.selecting_materials;
                shelf.selecting_materials.reset();
                dialog = false;
                if (shelf.picker && *path == "-") {
                    shelf.picker->error = tr("shelf.catalogError");
                    rebuild = true;
                } else if (!path->empty()) {
                    if (materials)
                        use_catalog(preferences_.csp_tools, path_of(*path));
                    else
                        use_catalog(path_of(*path), preferences_.csp_materials);
                }
            }
        } catch (const std::exception& e) {
            shelf.selecting_materials.reset();
            dialog = false;
            message(tr(e.what()));
        }
    }
#endif
    if (finished(shelf.listing)) {
        try {
            shelf.choices = shelf.listing.get();
            // Match already imported tools by node UUID, not translated titles.
            // Leave custom placements and independently copied presets alone.
            std::map<std::string_view, std::string_view> boxes;
            for (const auto& entry : shelf.choices)
                boxes.emplace(entry.id, entry.box);
            for (auto& slot : keys.subtools)
                if (!slot.toolbox && slot.shelf_group.empty())
                    if (auto box = boxes.find(slot.id); box != boxes.end())
                        slot.shelf_group = box->second;
        } catch (const std::exception&) {
            if (shelf.picker)
                shelf.picker->error = tr("shelf.catalogError");
        }
        rebuild = true;
    }
    if (finished(shelf.baking)) {
        auto current = brush_editor && brush_editor->id == shelf.baking_id &&
                       brush_editor->preview_request == shelf.baking_revision;
        try {
            auto baked = shelf.baking.get();
            if (current) {
                brush_editor->style = std::move(baked);
                brush_editor->dirty = true;
                brush_editor->notice = tr("brush.cacheBaked");
                ++brush_editor->preview_request;
            }
        } catch (const std::exception&) {
            if (current)
                brush_editor->notice = tr("brush.cacheFailed");
        }
        shelf.baking_id.clear();
        rebuild = true;
    }
    if (finished(shelf.loading)) {
        try {
            auto incoming = shelf.loading.get();
            for (auto& item : incoming.bundled) {
                if (shelf.initial(item.id))
                    throw std::invalid_argument("brush.duplicate");
                shelf.factory.push_back(std::move(item));
            }
            shelf.edited = std::move(incoming.edited);
            for (auto& item : shelf.factory)
                if (!keys.removed_defaults.contains(item.id))
                    keys.add_brush(item, options);
            for (auto& item : shelf.edited)
                keys.add_brush(item, options);
            if (incoming.failed)
                message(tr("brush.bundle_failed"));
        } catch (const std::exception&) {
            shelf.protected_file = true;
            message(tr("brush.invalid"));
        }
        shelf.ready = true;
        if (!options.ink_style)
            keys.select(shelf.factory.front().id, options);
        if (!shelf.restore.empty()) {
            auto slot = keys.slot(shelf.restore);
            if (slot && slot->options.ink_style && slot->selectable())
                choose_tool(slot->tool, slot->id);
            shelf.restore.clear();
        }
        rebuild = true;
    }
    if (finished(shelf.exporting)) {
        try {
            message(tr("dialogs.exported") + utf8(shelf.exporting.get()));
        } catch (const std::exception& e) {
            message(tr(std::string_view(e.what()).starts_with("brush.") ? e.what() : "brush.sut_write"));
        }
        rebuild = true;
    }
    if (finished(shelf.saving)) {
        try {
            shelf.saving.get();
        } catch (const std::exception&) {
            shelf.protected_file = true;
            shelf.dirty = false;
            shelf.quit = false;
            shelf.notice = tr("brush.write_failed");
            message(shelf.notice);
        }
    }
    if (finished(shelf.importing)) {
        try {
            auto content = shelf.importing.get();
            auto& items = content.brushes;
            if (shelf.protected_file)
                throw std::invalid_argument("brush.invalid");
            if (items.empty() && content.tools.empty())
                throw std::invalid_argument("brush.invalid");
            if (!content.tools.empty() && input_error)
                throw std::invalid_argument("brush.sut_preferences");
            // The picker remembers the box where it was opened. Changing
            // the current tool while a library decodes cannot redirect it.
            auto into_shelf = [&](Subtool& slot) {
                if (shelf.importing_box) {
                    slot.toolbox = shelf.importing_box->owner;
                    slot.shelf_group = shelf.importing_box->name;
                    return;
                }
                slot.shelf_group = shelf.importing_group;
                if (shelf.importing_shelf.empty())
                    return;
                const auto& family = orb_group(shelf.importing_shelf, slot.tool);
                if (orb_group(slot.tool).tag != family.tag)
                    slot.toolbox = family.tools.front();
            };
            // Import as a copy when a stored ID is already bound. Earlier
            // strokes and shortcut destinations keep their preset identities.
            for (auto item : items) {
                if (keys.slot(item.id) || keys.removed_defaults.contains(item.id)) {
                    auto base = item.id;
                    for (std::size_t n = 2; keys.slot(item.id) || keys.removed_defaults.contains(item.id); ++n)
                        item.id = base + "-" + std::to_string(n);
                }
                const auto name = display_title(item.title);
                auto used = [&](std::string_view candidate) {
                    return std::ranges::any_of(keys.subtools, [&](const auto& sub) {
                        return (sub.owns_tip() || (item.eraser_tool && sub.tool == Tool::Eraser)) &&
                               display_title(sub.title) == candidate;
                    });
                };
                if (used(name)) {
                    for (std::size_t n = 2;; ++n) {
                        auto copy = name + " (" + std::to_string(n) + ")";
                        if (!used(copy)) {
                            item.title = std::move(copy);
                            break;
                        }
                    }
                }
                if (!item.initial_style)
                    item.initial_style = item.style;
                keys.add_brush(item, options);
                if (auto* slot = keys.edit_slot(item.id))
                    into_shelf(*slot);
                put_preset(shelf.edited, item);
            }
            if (!items.empty()) {
                auto id = shelf.edited.back().id;
                shelf.dirty = !shelf.path.empty();
                if (!brush_editor || !brush_editor->dirty) {
                    const auto* preset = keys.slot(id);
                    if ((shelf.importing_box || !shelf.importing_shelf.empty()) && preset && preset->selectable() &&
                        !gesture && !helper_drag && !home.visible && !motion && !scene().modal())
                        choose_tool(preset->tool, id);
                    else
                        keys.select(id, options);
                    if (brush_editor) {
                        edit_brush(id);
                        brush_editor->list_offset = float(keys.subtools.size()) * 35.f;
                    }
                }
            }
            for (auto& imported : content.tools) {
                const auto& route = *imported.recipe;
                std::string id = imported.id;
                for (int n = 2; keys.slot(id); ++n)
                    id = imported.id + "-" + std::to_string(n);
                auto used = [&](const std::string& name) {
                    return std::ranges::any_of(keys.subtools, [&](auto& slot) {
                        return slot.tool == route.tool && display_title(slot.title) == name;
                    });
                };
                auto title = imported.title;
                for (int n = 2; used(title); ++n)
                    title = imported.title + " (" + std::to_string(n) + ")";
                auto decode = [](const brush::sut::RegisteredTool& record) {
                    StrokeOptions settings;
                    settings.process = record.settings;
                    std::visit(
                        [&](const auto& spec) {
                            using T = std::remove_cvref_t<decltype(spec)>;
                            if constexpr (std::is_same_v<T, JointLineSettings>)
                                settings.joint = spec;
                            if constexpr (std::is_same_v<T, LineSmoothToolSettings>)
                                settings.smooth = spec;
                            if constexpr (std::is_same_v<T, LineVolumeSettings>)
                                settings.width = spec;
                            if constexpr (std::is_same_v<T, LinePushSettings>)
                                settings.push = spec;
                        },
                        record.correction);
                    return settings;
                };
                auto settings = decode(imported);
                // Register the legacy tool before its first imported copy,
                // so the original remains available in the dropdown.
                if (native_output(route.tool) && route.tool != Tool::Ink && keys.current(route.tool).empty())
                    keys.ensure_slot(route.tool, options);
                keys.subtools.push_back({id, title, route.tool, std::move(settings), std::string(route.id)});
                keys.subtools.back().registered_input = imported.settings.input;
                auto& slot = keys.subtools.back();
                slot.source = imported.source;
                if (imported.initial && imported.initial->recipe->tool == slot.tool) {
                    auto initial = std::make_shared<Subtool>(slot);
                    initial->source.reset();
                    initial->options = decode(*imported.initial);
                    if (imported.initial->recipe != slot.output())
                        initial->route = std::string(imported.initial->recipe->id);
                    slot.registered_input = initial->options.process.input;
                    slot.registered_output = initial->route;
                    slot.defaults = std::move(initial);
                } else
                    slot.register_defaults();
                into_shelf(keys.subtools.back());
                keys.tools.push_back({tool_code(route.tool), 0, 0, {}, id});
            }
            if (!content.tools.empty()) {
                auto& slot = keys.subtools.back();
                auto chosen = slot.id;
                auto group = slot.tool;
                shelf.notice = tr("brush.toolsImported") + std::to_string(content.tools.size() + items.size()) +
                               "  ·  " + tool_name(group) + "  ·  " + display_title(slot.title);
                if (items.empty() && (!brush_editor || !brush_editor->dirty) && !gesture && !helper_drag) {
                    const bool editing = bool(brush_editor);
                    if (editing)
                        close_brushes();
                    if (slot.selectable() && !home.visible && !motion && (editing || !scene().modal()))
                        choose_tool(group, chosen);
                    else
                        keys.select(chosen, options);
                }
            } else
                shelf.notice = tr("brush.imported") + std::to_string(items.size()) + "  ·  " + shelf.importing_name;
            if (!opts.settings.empty() && !input_error) {
                try {
                    write_input_settings(keys, options);
                } catch (const std::exception&) {
                    shelf.notice = tr("brush.keys_unsaved");
                }
            }
        } catch (const std::exception& e) {
            const auto code = std::string_view(e.what());
            const auto reason =
                code.starts_with("brush.sut_") || code == "brush.invalid" ? tr(e.what()) : tr("brush.import_failed");
            shelf.notice = reason + "  ·  " + shelf.importing_name;
        }
        message(shelf.notice);
        shelf.importing_name.clear();
        shelf.importing_shelf.clear();
        shelf.importing_group.clear();
        shelf.importing_box.reset();
        rebuild = true;
    }
    if (shelf.ready && !shelf.importing.valid() && !shelf.imports.empty()) {
        if (shelf.protected_file) {
            shelf.imports.clear();
            message(tr("brush.invalid"));
        } else {
            auto job = std::move(shelf.imports.front());
            shelf.imports.pop_front();
            shelf.importing_box = std::move(job.target);
            shelf.importing_name = utf8(job.file.filename());
            shelf.notice = tr("brush.loading") + "  " + shelf.importing_name;
            try {
                const double dpi = project.active_id() ? owner_dpi() : 200.;
                shelf.importing = std::async(std::launch::async, [job = std::move(job), dpi] {
                    if (job.sut)
                        return brush::sut::read_collection(job.file, job.normalize, dpi);
                    return brush::sut::Collection{brush::read_library(job.file), {}};
                });
            } catch (const std::exception&) {
                shelf.importing_box.reset();
                shelf.notice = tr("brush.import_failed");
                message(shelf.notice);
            }
        }
        rebuild = true;
    }
    if (shelf.dirty && !shelf.saving.valid() && (!window || !scene().captured() || shelf.quit))
        shelf.save();
    if (shelf.quit && !shelf.dirty && !shelf.saving.valid() && !shelf.importer_busy() && !shelf.exporting.valid()) {
        shelf.quit = false;
        if (close_requested())
            window->close();
    }
}
void App::write_brush_override(brush::Preset item) {
    if (!brush_book.ready || brush_book.protected_file)
        throw std::runtime_error("brush.invalid");
    item.style->validate();
    keys.add_brush(item, options);
    if (edits.accepts(EditKind::Tools))
        tool_history_dirty = true;
    if (temporary_brushes.contains(item.id) || (temporary_input && temporary_input->brushes.contains(item.id)))
        return;
    put_preset(brush_book.edited, std::move(item));
    brush_book.dirty = !brush_book.path.empty();
}
const Subtool* App::active_tip() const {
    auto* slot = keys.slot(keys.current(options.tool));
    if (slot && slot->owns_tip())
        return slot;
    return keys.slot(keys.current(Tool::Ink));
}
void App::update_brush(const std::function<void(brush::Style&)>& edit, bool again) {
    const auto* slot = active_tip();
    if (!slot || !slot->options.ink_style)
        throw std::logic_error("brush.no_preset");
    auto style = std::make_shared<brush::Style>(*slot->options.ink_style);
    edit(*style);
    if (slot->size_locked) {
        style->size = slot->options.ink_style->size;
        style->unit = slot->options.ink_style->unit;
    }
    const bool resized = style->size != slot->options.ink_style->size;
    auto item = slot->as_preset();
    item.style = std::move(style);
    write_brush_override(std::move(item));
    if (resized)
        preview_brush_size();
    rebuild |= again;
    cursor_dirty = true;
}
void App::ink_action(std::string_view action) {
    update_brush([&](brush::Style& s) {
        if (action == "OPTION_LARGER" || action == "OPTION_SMALLER") {
            s.size = next_tip_size(s, action == "OPTION_LARGER");
        } else if (action == "OPTION_PRESSURE") {
            auto& d = s.control(brush::Channel::Size);
            d.flags ^= 16;
            if (d.pressure.points.empty())
                d.pressure.points = {{0, 0}, {1, 1}};
        } else if (action == "OPTION_SYNC_SIZE")
            s.fixed_size = !s.fixed_size;
        else if (action == "OPTION_STABILIZE")
            s.stabilization = s.stabilization ? 0 : 1;
        else
            s.opacity = std::clamp(s.opacity + (action == "OPTION_OPACITY_UP" ? .05 : -.05), 0., 1.);
    });
}
void App::queue_brush_import(fs::path file, std::shared_ptr<void> lease, std::optional<ShelfBox> box) {
    if (brush_book.protected_file) {
        message(tr("brush.invalid"));
        return;
    }
    const bool sut = ascii_lower(utf8(file.extension())) == ".sut";
    if (!box && !brush_editor && !home.visible && brush_book.ready && !motion && !scene().modal())
        open_brushes();
    brush_book.imports.push_back(
        {std::move(file), std::move(lease), sut, preferences_.normalize_sut_multiply, std::move(box)});
    rebuild = true;
}
void App::import_brushes(std::optional<ShelfBox> box) {
    if (dialog || brush_book.protected_file)
        return;
    dialog = true;
    window->open_file([this, box = std::move(box)](std::string name) {
        dialog = false;
        if (name.empty())
            return;
        queue_brush_import(path_of(name), {}, box);
    });
}
void App::register_brush(bool clone) {
    if (!brush_editor)
        return;
    auto& edit = *brush_editor;
    auto title = edit.name;
    if (title.empty()) {
        edit.notice = tr("brush.name_needed");
        rebuild = true;
        return;
    }
    if (auto selected = keys.slot(edit.id); selected && !clone && display_title(selected->title) == title)
        title = selected->title;
    auto id = edit.id;
    if (clone) {
        auto root = "custom/" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
        id = root;
        for (int i = 2; keys.slot(id); ++i)
            id = root + "-" + std::to_string(i);
    }
    std::optional<Subtool> source;
    auto* original = keys.slot(edit.id);
    if (!original || !original->owns_tip())
        throw std::invalid_argument("brush.no_preset");
    if (clone)
        source = *original;
    auto preset = original->as_preset();
    preset.id = id;
    preset.title = title;
    if (clone && original->target() == Tool::Ink)
        preset.initial_input = original->options.process.input;
    preset.style = std::make_shared<const brush::Style>(edit.style);
    preset.style->validate();
    if (!clone) {
        temporary_brushes.erase(id);
        if (temporary_brushes.empty())
            temporary_settings.erase(SettingsArea::Brush);
    }
    write_brush_override(std::move(preset));
    if (source)
        if (auto* item = keys.edit_slot(id)) {
            item->toolbox = source->toolbox;
            item->shelf_group = source->shelf_group;
            item->quick = source->quick;
            item->route = source->route;
            item->stored = source->stored;
            item->options.process = source->options.process;
            item->options.width = source->options.width;
            item->options.smooth = source->options.smooth;
            item->options.push = source->options.push;
            item->options.joint = source->options.joint;
            item->registered_output = item->route;
            item->registered_input = item->options.process.input;
            item->registered_points = item->options.process.point_input;
        }
    keys.select(id, options);
    if (auto* slot = keys.slot(id); slot && slot->selectable())
        select_tool(slot->tool);
    if (!opts.settings.empty() && !input_error)
        write_input_settings(keys, options);
    brush_book.save();
    if (clone) {
        edit_brush(id);
        edit.notice = tr("brush.registered");
    } else
        close_brushes();
}
void App::remove_brush() {
    auto& edit = *brush_editor;
    const auto id = edit.id;
    if (brush_book.initial(id) || brush_book.protected_file)
        return;
    if (!edit.confirm_delete) {
        edit.confirm_delete = true;
        edit.notice = tr("brush.delete_tip");
        rebuild = true;
        return;
    }
    if (std::ranges::any_of(keys.subtools, [&](const auto& item) { return item.uses_material(id); })) {
        edit.notice = tr("studioTools.inUse");
        rebuild = true;
        return;
    }
    for (auto& action : keys.actions)
        if (std::ranges::find(action.steps, "BRUSH/" + id) != action.steps.end()) {
            edit.notice = tr("brush.used");
            rebuild = true;
            return;
        }
    auto* owner = keys.slot(id);
    const auto family = owner ? owner->tool : Tool::Ink;
    temporary_brushes.erase(id);
    if (temporary_brushes.empty())
        temporary_settings.erase(SettingsArea::Brush);
    std::erase_if(brush_book.edited, [&](auto& entry) { return entry.id == id; });
    remove_slot(keys, id);
    auto first = brush_book.factory.front().id;
    if (keys.current(family).empty()) {
        auto fallback = std::ranges::find(keys.subtools, family, &Subtool::tool);
        if (fallback != keys.subtools.end())
            keys.select(fallback->id, options);
    }
    if (!opts.settings.empty() && !input_error)
        write_input_settings(keys, options);
    brush_book.dirty = !brush_book.path.empty();
    brush_book.save();
    edit_brush(first);
}
}  // namespace retas::studio
