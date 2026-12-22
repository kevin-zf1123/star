#include "app.hpp"
#ifdef __ANDROID__
#include "../../platform/android.hpp"
#endif
#include "../project/labels.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace retas::studio {
namespace {
using namespace ui;
constexpr Id search_field = 26770, category = 26771, viewport = 26772, contents = 26773, confirm = 26774;
constexpr float pitch = 45;
std::pair<std::string, std::string> library_hints() {
#if defined(RETAS_MOBILE)
    return {tr("shelf.mobileCatalog"), tr("shelf.mobileMaterials")};
#elif defined(__APPLE__)
    return {"/Applications/CLIP STUDIO 1.5   ·   ~/Library/CELSYS", "~/Library/CELSYS/CLIPStudioCommon/Material"};
#elif defined(_WIN32)
    return {R"(%ProgramFiles%\CELSYS\CLIP STUDIO 1.5)", R"(%APPDATA%\CELSYSUserData\CELSYS\CLIPStudioCommon\Material)"};
#else
    return {"CELSYS/CLIPStudioPaintVer1_5_0/Tool", "CELSYS/CLIPStudioCommon/Material"};
#endif
}
}  // namespace
void App::open_local_tools(std::string shelf) {
    if (brush_book.importer_busy() || brush_book.protected_file || input_error)
        return;
    if (popup_view && panels.layout.panels.at(popup_view).kind == Panel::Subtools)
        close_popup_panel();
    else if (scene().modal())
        return;
    brush_book.picker.emplace().shelf = std::move(shelf);
    rebuild = true;
    list_local_tools();
}
void App::list_local_tools() {
    auto& book = brush_book;
    if (book.listing.valid())
        return;
    book.choices.clear();
    if (book.installed)
        book.listing = std::async(std::launch::async, [source = *book.installed] { return brush::sut::list(source); });
    rebuild = true;
}
void App::choose_catalog(bool materials) {
    if (!window || dialog || !brush_book.picker || brush_book.listing.valid())
        return;
    dialog = true;
#ifdef __ANDROID__
    try {
        android::choose_csp_folder(materials, preferences_.language);
        brush_book.selecting_materials = materials;
    } catch (const std::exception& e) {
        dialog = false;
        message(tr(e.what()));
    }
#else
    window->open_folder([this, materials](std::string selected) {
        dialog = false;
        if (selected.empty() || !brush_book.picker)
            return;
        if (materials)
            use_catalog(preferences_.csp_tools, path_of(selected));
        else
            use_catalog(path_of(selected), preferences_.csp_materials);
    });
#endif
}
void App::use_catalog(fs::path tools, fs::path materials) {
    auto& book = brush_book;
    if (!book.picker || book.listing.valid())
        return;
    auto& state = *book.picker;
    state.error.clear();
    rebuild = true;
    try {
        auto source = brush::sut::installed_catalog(tools, materials, preferences_.language);
        if (!source && !tools.empty()) {
            state.error = tr("shelf.noCatalog");
            return;
        }
        preferences_.csp_tools = std::move(tools);
        preferences_.csp_materials = std::move(materials);
        book.installed = std::move(source);
        state.group.clear();
        state.chosen.clear();
        state.search.clear();
        list_local_tools();
        if (!opts.settings.empty() && !settings_error)
            preferences_.save(opts.settings);
    } catch (const std::exception& e) {
        state.error = tr(e.what());
    }
}
void App::import_local_tool(std::string id) {
    auto& book = brush_book;
    if (!book.picker || !book.installed || book.importer_busy())
        return;
    auto it = std::ranges::find(book.choices, id, &brush::sut::CatalogEntry::id);
    if (it == book.choices.end())
        return;
    const auto dpi = project.active_id() ? owner_dpi() : 200.;
    book.importing_name = it->title;
    book.importing_group = it->box;
    book.importing_shelf = book.picker->shelf;
    book.importing = std::async(std::launch::async, [source = *book.installed, id = it->id, dpi,
                                                     normalize = preferences_.normalize_sut_multiply] {
        return brush::sut::read_installed(source, id, normalize, dpi);
    });
    book.picker.reset();
    rebuild = true;
}
void App::local_tools(ui::Rect screen) {
    auto& state = *brush_book.picker;
    const auto& choices = brush_book.choices;
    const auto w = std::min(676.f, screen.w - 16), h = std::min(742.f, screen.h - 16);
    auto close = [this] {
        brush_book.picker.reset();
        rebuild = true;
    };
    auto apply = [this] {
        if (auto& view = brush_book.picker; view && !view->chosen.empty())
            import_local_tool(view->chosen);
    };
    Widget dialog{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 32};
    dialog.radius = 14;
    dialog.on_event = [close, apply](auto&, Id, const Event& e) {
        if (e.type == Input::Dismiss || (e.type == Input::KeyDown && e.key == Key::Escape))
            close();
        if (e.type == Input::KeyDown && e.key == Key::Return)
            apply();
    };
    put(std::move(dialog));
    label(dynamic_id++, Dlg, {14, 10, w - 67, 30}, tr("shelf.local"), 17);
    icon(26775, Dlg, {w - 43, 10, 30, 30}, Glyph::Close, tr("dialogs.cancel"), close);
    const bool stack = w < 402 && h >= 400;
    const auto half = (w - 34) * .5f;
    const auto col = stack ? w - 28 : half;
    const bool ready = !brush_book.listing.valid() && !this->dialog;
    const auto [tools_hint, materials_hint] = library_hints();
    const auto step = (w - 40) / 3;
#ifdef __ANDROID__
    const auto tools_path = preferences_.csp_tools.empty() ? std::string{} : android::csp_folder_title(false);
    const auto materials_path = preferences_.csp_materials.empty() ? std::string{} : android::csp_folder_title(true);
#else
    const auto tools_path =
        brush_book.installed ? utf8(brush_book.installed->database.parent_path()) : utf8(preferences_.csp_tools);
    const auto materials_path = !preferences_.csp_materials.empty() ? utf8(preferences_.csp_materials)
                                : brush_book.installed && !brush_book.installed->roots.empty()
                                    ? utf8(brush_book.installed->roots.front())
                                    : std::string{};
#endif
    button(
        26777, Dlg, {14, 46, step, 31}, tr("shelf.chooseCatalog"), [this] { choose_catalog(false); },
        !preferences_.csp_tools.empty(), ready, tools_hint + "\n" + tools_path);
    button(
        26778, Dlg, {20 + step, 46, step, 31}, tr("shelf.chooseMaterials"), [this] { choose_catalog(true); },
        !preferences_.csp_materials.empty(), ready, materials_hint + "\n" + materials_path);
    button(
        26779, Dlg, {26 + 2 * step, 46, step, 31}, tr("shelf.detect"), [this] { use_catalog({}, {}); }, false, ready);
    float top = 84;
    if (h >= 344) {
        auto path = [&](const std::string& hint, const std::string& current, bool manual) {
            const auto text = manual && !current.empty() ? current : hint;
            Widget row{dynamic_id++, Dlg, Kind::Label, {14, top, w - 28, 19}, 0, text};
            row.font_size = 11;
            row.tip = manual ? hint : current;
            put(std::move(row));
            top += 19;
        };
        path(tools_hint, tools_path, !preferences_.csp_tools.empty());
        path(materials_hint, materials_path, !preferences_.csp_materials.empty());
        top += 5;
    }
    const float base = top + (stack ? 77 : 39);
    Widget input{search_field, Dlg, Kind::TextField, {14, top, col, 31}, 0, state.search};
    input.accessible_name = input.tip = tr("shelf.findTool");
    input.on_event = [this, close, apply](auto& s, Id id, const Event& e) {
        if (e.type == Input::Change && brush_book.picker) {
            brush_book.picker->search = s.get(id).text;
            brush_book.picker->focus = true;
            rebuild = true;
        } else if (e.type == Input::KeyDown && e.key == Key::Return)
            apply();
        else if (e.type == Input::KeyDown && e.key == Key::Escape)
            close();
    };
    put(std::move(input));
    std::vector<std::string> groups{""};
    auto rows = std::make_shared<std::vector<std::size_t>>();
    const auto pattern = ascii_lower(state.search);
    bool keep = false;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto& item = choices[i];
        if (std::ranges::find(groups, item.group) == groups.end())
            groups.push_back(item.group);
        if (!state.group.empty() && state.group != item.group)
            continue;
        if (!pattern.empty() && ascii_lower(item.group + " " + item.title).find(pattern) == std::string::npos)
            continue;
        rows->push_back(i);
        keep |= item.id == state.chosen;
    }
    if (!keep)
        state.chosen = rows->empty() ? std::string{} : choices[rows->front()].id;
    auto current = std::ranges::find(groups, state.group);
    auto labels = groups;
    labels[0] = tr("shelf.everyGroup");
    dropdown(
        category, Dlg, {stack ? 14 : 20 + col, stack ? top + 38 : top, col, 31}, std::move(labels),
        current == groups.end() ? 0 : current - groups.begin(),
        [this, groups](std::size_t n) {
            if (!brush_book.picker)
                return;
            brush_book.picker->group = groups.at(n);
            rebuild = true;
        },
        true);
    const float height = std::max(21.f, h - base - 92);
    put({viewport, Dlg, Kind::Group, {13, base, w - 26, height}});
    const auto content = std::max(height, pitch * rows->size());
    scene().set_vertical_scroll(viewport, content, 0, pitch);
    Widget items{contents, viewport, Kind::Canvas, {0, 0, w - 39, content}};
    items.accessible_name = tr("shelf.local");
    items.paint = [this, rows](Painter& painter, ui::Rect b) {
        if (!brush_book.picker)
            return;
        auto box = scene().bounds(viewport);
        const auto c = palette(scene().theme());
        painter.box(b, c.background, 7);
        if (rows->empty()) {
            auto text = brush_book.listing.valid() ? tr("brush.loading")
                        : !brush_book.installed    ? tr("shelf.noCatalog")
                                                   : tr("shelf.noTool");
            painter.text(box, text, c.secondary, 13, Align::Center);
            return;
        }
        for (auto i = std::size_t(std::max(0.f, (box.y - b.y) / pitch)); i < rows->size(); ++i) {
            const float y = b.y + pitch * i;
            if (y > box.y + box.h)
                break;
            const auto& item = brush_book.choices.at(rows->at(i));
            const bool active = brush_book.picker->chosen == item.id;
            if (active || (i & 1))
                painter.box({b.x + 2, y + 1, b.w - 4, pitch - 2}, active ? c.hover : c.panel, 5,
                            active ? c.accent : c.panel, 1);
            auto pos = b.x + active * 24 + 8;
            if (active)
                glyph(painter, {b.x + 5, y, 25, pitch}, Glyph::Check, c.accent, 16);
            painter.text({pos, y + 1, b.w - 44, 23}, item.title, active ? c.accent : c.ink, 14);
            painter.text({pos, y + 23, b.w - 44, 20}, item.group, c.secondary, 11);
        }
    };
    items.on_event = [this, rows](auto& s, Id id, const Event& e) {
        if (e.type != Input::Up || !brush_book.picker)
            return;
        const auto b = s.bounds(id);
        if (!b.contains(e.position))
            return;
        auto n = std::size_t((e.position.y - b.y) / pitch);
        if (n >= rows->size())
            return;
        auto key = brush_book.choices.at(rows->at(n)).id;
        brush_book.picker->chosen = key;
        s.invalidate(id);
        if (e.clicks >= 2)
            import_local_tool(std::move(key));
    };
    put(std::move(items));
    label(dynamic_id++, Dlg, {14, h - 85, w - 28, 25},
          !state.error.empty() ? state.error
                               : std::to_string(rows->size()) + " / " + std::to_string(choices.size()) + "   ·   " +
                                     tr("shelf.localHint"),
          12);
    button(26776, Dlg, {14, h - 49, half, 34}, tr("dialogs.cancel"), close);
    button(confirm, Dlg, {20 + half, h - 49, half, 34}, tr("shelf.import"), apply, true, !rows->empty());
    if (std::exchange(state.focus, false))
        scene().focus(search_field);
}
}  // namespace retas::studio
