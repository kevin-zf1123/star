#include "support.hpp"
#include "../media/preview_image.hpp"
#include "config_comparison.hpp"
#include "home.hpp"
#include "retas/studio/content_id.hpp"
#include <algorithm>
#include <iostream>
#include <zip.h>

using namespace retas;
using namespace retas::studio;
using namespace retas::studio::config;
namespace {
void recent_paths(const fs::path& tmp) {
    const auto base = tmp / "history", old = base / "in" / fs::path(u8"工程.目录");
    const auto dest = base / "out" / fs::path(u8"移動後");
    auto settings = base / "prefs.json";
    fs::create_directories(old);
    fs::create_directories(dest.parent_path());
    write_file_atomic(old / "page.clip", ascii("first"));
    Home before;
    before.start(settings, {});
    before.remember({old, "cut"});
    before.remember({old / "page.clip", "page"});
    before.flush();
    fs::rename(old, dest);
    fs::rename(dest / "page.clip", dest / "new.clip");
    fs::create_directory(old);
    write_file_atomic(old / "page.clip", ascii("other"));
    Home after;
    after.start(settings, {});
    after.flush();
    require(!after.read_error && after.recent.size() == 2, "failed to reload recent file identities");
    auto file = locate_recent(after.recent[0], {}), folder = locate_recent(after.recent[1], {});
    require(!file.file.empty() && !folder.file.empty() && fs::equivalent(file.file, dest / "new.clip") &&
                fs::equivalent(folder.file, dest) && read_file(file.file) == ascii("first"),
            "a new occupant at the old path hijacked a moved recent file or folder");
    fs::remove(dest / "new.clip");
    require(locate_recent(after.recent[0], {}).file.empty(), "a deleted recent resolved to a different file");
}
void size_locks() {
    StrokeOptions state;
    auto input = InputProfile::read({}, state);
    for (const auto tool : {Tool::Pen, Tool::Pencil, Tool::Brush, Tool::Eraser, Tool::Liquify, Tool::Line,
                            Tool::Curve, Tool::Polyline, Tool::Join, Tool::Smooth, Tool::Push, Tool::Dust}) {
        state.tool = tool;
        require(!input.size_locked(tool), "a tool without a size lock preference started locked");
        auto field = tool_size(tool, state, input);
        require(bool(field), "missing size control");
        const double before = field.value();
        const double next = before == field.maximum() ? field.step() : field.maximum();
        input.set_size_locked(tool, true);
        auto locked = tool_size(tool, state, input);
        locked.set(next);
        require(locked.locked && locked.value() == before && locked.at_dpi(144) == field.at_dpi(144),
                "locked tool resized or lost its configured size");
        input.set_size_locked(tool, false);
        auto restored = tool_size(tool, state, input);
        restored.set(next);
        require(!restored.locked && restored.value() == next, "unlock did not enable size edits");
        restored.set(before);
    }
    state.tool = Tool::Pen;
    input.select("pen/pressure", state);
    require(state.pen.pressure, "pressure fixture has no pressure");
    input.set_size_locked(Tool::Pen, true);
    input.select("pen/normal", state);
    require(!input.size_locked(Tool::Pen), "size lock followed the tool class");
    input.set_size_locked(Tool::Liquify, true);
    input.set_size_locked(Tool::Curve, true);
    StrokeOptions restored;
    auto profile = InputProfile::decode(input.encoded(state), restored);
    require(profile.size_locked(Tool::Pen, "pen/pressure") && !profile.size_locked(Tool::Pen, "pen/normal") &&
                profile.size_locked(Tool::Curve) && profile.size_locked(Tool::Liquify),
            "size locks did not survive a profile round trip");
    profile.select("pen/pressure", restored);
    require(restored.pen.pressure, "size lock disabled the pressure driver");
    profile.set_size_locked(Tool::Pen, false);
    profile.set_size_locked(Tool::Curve, false);
    auto unlocked = InputProfile::decode(profile.encoded(restored), state);
    require(!unlocked.size_locked(Tool::Curve) && !unlocked.size_locked(Tool::Pen, "pen/pressure") &&
                unlocked.size_locked(Tool::Liquify),
            "an unlocked size reappeared in a saved profile");
}
void alignment_defaults() {
    Preferences settings;
    require(settings.paper_alignment.track == PaperAnchor::Center, "mixed drawing sizes should start centered");
    settings.paper_alignment = {PaperAnchor::Left, PaperAnchor::Top, PaperAnchor::BottomRight, PaperAnchor::TopLeft};
    auto json = encode_preferences(settings);
    auto other = decode_preferences(json);
    require(other.paper_alignment == settings.paper_alignment, "independent paper alignments changed when reopened");
    json["paperAlignment"]["image"] = 9;
    json["paperAlignment"]["light"] = -1;
    auto safe = decode_preferences(json);
    require(safe.paper_alignment.image == PaperAnchor::Center && safe.paper_alignment.light == PaperAnchor::Center &&
                safe.paper_alignment.video == PaperAnchor::Top && safe.paper_alignment.track == PaperAnchor::TopLeft,
            "invalid anchor affected the other paper defaults");
    other.restore(SettingsArea::Environment, Preferences{});
    require(other.paper_alignment == PaperAlignment{}, "discarding alignment preferences left a changed anchor");
}
void tool_units() {
    StrokeOptions state;
    auto input = InputProfile::read({}, state);
    auto* item = input.edit_slot(input.current(Tool::Liquify));
    require(item != nullptr, "no liquify preset");
    state.tool = item->tool;
    const auto id = item->id;
    item->size_metric = true;
    auto size = tool_size(state.tool, state, input);
    require(size && size.metric, "liquify ignored unit override");
    size.set(2.54);
    auto pixels = *size.pixels;
    require(std::abs(size.at_dpi(254) - 25.4) < .01, "liquify millimetres ignored owner resolution");
    require(size.text() == "2.54 mm", "fractional millimetres hidden in tool properties");
    for (Tool tool : {Tool::Eraser, Tool::Line, Tool::Curve, Tool::Shape, Tool::Polyline, Tool::Brush, Tool::Push,
                      Tool::Join, Tool::Width, Tool::Smooth, Tool::Trace, Tool::Dust}) {
        StrokeOptions local;
        auto prefs = InputProfile::read({}, local);
        local.tool = tool;
        local.physical_width = true;
        auto field = tool_size(tool, local, prefs);
        require(field && field.metric, "physical tool width unavailable");
        const int was = *field.pixels;
        field.set(.07);
        require(field.text() == "0.07 mm" && std::abs(field.at_dpi(254) - .7) < 1.e-6,
                "physical width rounded to tenths");
        field.set(field.value() + field.step());
        require(field.text() == "0.08 mm" && *field.pixels == was, "fine adjustment modified the pixel width");
    }
    auto other = input.duplicate_tool(id, "Small tip");
    input.edit_slot(other)->size_metric = false;
    input.select(other, state);
    auto second = tool_size(state.tool, state, input);
    require(second && !second.metric, "unit shared by independent tools");
    second.set(31);
    input.assign({0, 0, input.modifiers(ui::Alt), SelectToggle});
    input.assign({tool_tag(Tool::Trace), 0, input.modifiers(ui::Shift | ui::Alt), SelectIntersect});
    input.native_units[Tool::Join] = true;
    StrokeOptions loaded;
    auto q = InputProfile::decode(input.encoded(state), loaded);
    require(q.size_unit(Tool::Join) == true && q.size_unit(Tool::Liquify, id) == true &&
                q.size_unit(Tool::Liquify, other) == false && q.slot(id)->options.process.diameter == pixels &&
                std::abs(q.slot(id)->options.process.millimeters - 2.54) < 1e-7 &&
                q.slot(other)->options.process.diameter == 31,
            "exported subtool sizes or units changed");
    q.contact(id, loaded);
    require(loaded.physical_width, "temporary contact did not resolve its own unit");
    const auto alt = q.modifiers(ui::Alt);
    auto selection = [&](Tool group, unsigned mode, unsigned chord) {
        auto* rule = q.resolve(tool_tag(group), 0x22100000, chord, q.current(group));
        return q.selection_mode(q.target(group), mode, rule ? rule->action : Native);
    };
    require(selection(Tool::SelectRegion, 1, alt) == 2 && selection(Tool::Rectangle, 2, alt) == 1 &&
                selection(Tool::Pen, 1, alt) == 1 && selection(Tool::SelectRegion, 1, 0) == 1,
            "selection modifier leaked to another output or base mode");
    require(selection(Tool::Trace, 0, q.modifiers(ui::Shift | ui::Alt)) == 3, "selection intersect chord");
    auto* routed = q.edit_slot(other);
    routed->configure(*recipe("studio/selectRegion/lasso"), Form::Lasso);
    q.assign({tool_tag(routed->tool), 0x22100000, alt, SelectAdd, other});
    auto* local = q.resolve(tool_tag(routed->tool), 0x22100000, alt, other);
    require(local && local->action == SelectAdd && q.selection_mode(routed->target(), 3, local->action) == 1,
            "routed selection ignored a layer-specific subtool override");
    q.inherit(tool_tag(routed->tool), 0x22100000, alt, other);
    auto* fallback = q.resolve(tool_tag(routed->tool), 0x22100000, alt, other);
    require(fallback && fallback->action == SelectToggle, "selection rule did not restore inherited behavior");
}
void preview_filters() {
    auto img = std::make_shared<ui::Image>(9, 9);
    img->rgba[0] = 255;
    img->rgba[3] = 255;
    auto tiny = media::fit_image(img, 1);
    require(tiny->rgba[0] == 255 && tiny->rgba[3] == 3, "thumbnail dropped a fine line or darkened a translucent edge");
    auto detail = media::fit_image(img, 20, true);
    require(detail->width == 2 && detail->height == 2 && detail->rgba[0] == 255,
            "content crop skipped the last nonempty pixel");
    auto blurred = media::blur_image(img, 50);
    require(blurred->rgba[7] > 0 && blurred->rgba[4] == 255 && img->rgba[7] == 0,
            "blur modified the source or lost edge chroma");
}
Values factory() {
    Values v;
    v.keys = InputProfile::read({}, v.tools);
    v.preferences = encode_preferences(Preferences{});
    for (const auto& brush : brush::builtins())
        v.keys.add_brush(brush, v.tools);
    capture_brushes(v);
    return v;
}
Bytes native_keys() {
    Writer data(Endian::Little), marker(Endian::Little), list(Endian::Little), entry(Endian::Little);
    data.u32(0x43524143);
    data.u16(0x100);
    marker.u32(0x53544c53);
    data.section(marker.data);
    list.u32(1);
    entry.string("FILE_SAVE");
    entry.u16('c');
    entry.u16(1);
    list.section(entry.data);
    data.section(list.data);
    list.data.clear();
    list.u32(0);
    data.section(list.data);
    return data.data;
}
Bytes modifier_archive() {
    Writer body(Endian::Little), header(Endian::Little);
    for (unsigned n : {2u, 20u, 1u, tool_tag(Tool::Pen), 0x22100000u, 6u, tool_tag(Tool::Eraser)})
        body.u32(n);
    header.u32(0x31444f4d);
    header.u32(std::uint32_t(body.data.size()));
    header.u32(crc32(0, body.data.data(), uInt(body.data.size())));
    header.u64(133000000000000000ull);
    header.raw(body.data);
    return header.data;
}
std::string identifier(const Bytes& b) {
    const char digits[] = "0123456789abcdef";
    std::string result;
    for (auto n : content_id(b)) {
        result.push_back(digits[n / 16]);
        result.push_back(digits[n % 16]);
    }
    return result;
}
Bytes archive(const fs::path& file, const char* name, const Json& info, const char* payload, const Bytes& data) {
    auto out = zipOpen64(file.string().c_str(), APPEND_STATUS_CREATE);
    require(out, "cannot create ZIP fixture");
    auto put = [&](const char* filename, const Bytes& bytes) {
        require(zipOpenNewFileInZip(out, filename, nullptr, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, 6) == ZIP_OK &&
                    zipWriteInFileInZip(out, bytes.data(), unsigned(bytes.size())) == ZIP_OK &&
                    zipCloseFileInZip(out) == ZIP_OK,
                "cannot create ZIP entry");
    };
    put(payload, data);
    put(name, ascii(info.dump()));
    require(zipClose(out, nullptr) == ZIP_OK, "cannot finish ZIP fixture");
    return read_file(file);
}
void legacy_profiles(const fs::path& dir) {
    auto v = factory();
    auto original = v.keys.menu;
    const auto data = native_keys();
    config::Version meta;
    auto keys = archive(dir / "keys.skeys", "version.json",
                        {{"format", "retas.shortcuts/1"}, {"hash", identifier(data)}}, "shortcut.rac", data);
    const auto current = describe_version(dir / "keys.skeys");
    fs::last_write_time(dir / "keys.skeys", current.modified - std::chrono::hours(48));
    const auto earlier = describe_version(dir / "keys.skeys");
    require(current.error.empty() && earlier.error.empty() && current.kind == Kind::Shortcuts &&
                !earlier.created.empty() && earlier.created < current.created,
            "legacy backup dates did not follow file modification times");
    auto wrapped = [&](const Bytes& payload, const char* type) {
        archive(dir / "mixed.rbackup", "config.json",
                {{"format", "retas.config/1"}, {"provider", type}, {"digest", identifier(payload)}}, "payload",
                payload);
        read_version(v, meta, dir / "mixed.rbackup");
    };
    wrapped(keys, "shortcut-backup");
    require(meta.kind == Kind::Shortcuts &&
                std::ranges::count_if(v.keys.menu,
                                      [](auto& b) { return b.key == 'C' && b.modifiers == 1 && b.scope.empty(); }) == 2,
            "import lost the conflicting assignment before it could be reviewed");
    auto modifiers = modifier_archive();
    wrapped(modifiers, "modifier-manager");
    auto* r = v.keys.resolve(tool_tag(Tool::Pen), 0x22100000, 6);
    require(meta.kind == Kind::Modifiers && r && r->action == tool_tag(Tool::Eraser),
            "nested modifier rule is missing");
    wrapped(ascii("[\"sample\"]"), "environment-backup");
    require(meta.kind == Kind::Extensions && v.extensions.at("sample"), "plugin state was lost");
    refused([&] { wrapped(keys, "other-provider"); }, "unsupported provider was accepted");
    modifiers.back() ^= 1;
    refused([&] { wrapped(modifiers, "modifier-manager"); }, "bad inner modifier checksum was accepted");
    archive(dir / "bad.skeys", "version.json", {{"format", "retas.shortcuts/1"}, {"hash", "bad"}}, "shortcut.rac",
            data);
    refused([&] { read_version(v, meta, dir / "bad.skeys"); }, "wrong shortcut payload accepted");
    auto import = factory();
    auto stats = import.keys.import_stylos(data, false);
    require(stats.conflicts && import.keys.menu == original, "direct import changed existing conflicts");
}
void roundtrip(const fs::path& dir, Values values) {
    values.preferences["motionExport"]["bookmark"] = std::vector<unsigned>{11, 22};
    values.preferences["backupFolder"] = "/private/example";
    values.preferences["trackpad"]["pan"] = false;
    values.image_name = "wave.png";
    auto picture = std::make_shared<ui::Image>(12, 7);
    for (unsigned i = 0; i < picture->rgba.size(); ++i)
        picture->rgba[i] = std::uint8_t(19 * i);
    values.wallpaper = picture;
    values.extensions["sample"] = true;
    for (auto kind : {Kind::All, Kind::Environment, Kind::Shortcuts, Kind::Modifiers, Kind::Tools, Kind::Extensions}) {
        auto file = dir / (std::to_string(int(kind)) + ".starbackup");
        create_version(file, values, kind);
        auto entry = describe_version(file);
        auto restored = factory();
        read_version(restored, entry, file);
        require(entry.kind == kind && !entry.created.empty() && entry.error.empty(), "archive catalog fields");
        if (kind == Kind::All || kind == Kind::Environment) {
            auto prefs = decode_preferences(restored.preferences);
            require(!prefs.trackpad_pan && prefs.video_export.bookmark.empty() && prefs.backup_folder.empty() &&
                        restored.image_name == "wave.png" && restored.wallpaper &&
                        restored.wallpaper->rgba == picture->rgba,
                    "backup leaked folder access or lost the background");
        } else
            require(!restored.wallpaper, "input-only archive contained the background");
        if (kind == Kind::All || kind == Kind::Shortcuts)
            require(restored.keys.menu == values.keys.menu, "menu binding or scope lost");
        if (kind == Kind::All || kind == Kind::Shortcuts || kind == Kind::Tools)
            require(restored.keys.tools == values.keys.tools, "tool binding or cycle order lost");
        if (kind == Kind::Tools || kind == Kind::All) {
            require(restored.complete_groups && restored.keys.selected == values.keys.selected &&
                        restored.keys.removed_defaults == values.keys.removed_defaults &&
                        restored.brushes == values.brushes,
                    "selected tools, defaults or brush parameters lost");
            for (auto field : group_fields)
                require(restored.preferences.at("liquid").at(field) == values.preferences.at("liquid").at(field),
                        "group order or cycle preferences lost");
        }
        if (kind == Kind::All || kind == Kind::Modifiers)
            require(restored.keys.rules == values.keys.rules, "modifier rules did not round trip");
        if (kind == Kind::All || kind == Kind::Extensions)
            require(restored.extensions == values.extensions, "extension state did not round trip");
        refused([&] { create_version(file, values, kind); }, "backup name collision replaced an archive");
    }
}
void tool_groups(const fs::path& dir) {
    auto source = factory();
    auto& profile = source.keys;
    auto tip = std::make_shared<brush::Mask>();
    tip->width = 3;
    tip->height = 2;
    tip->pixels = {10, 30, 60, 120, 180, 240};
    tip->tones = {190, 69, 120, 77, 214, 0};
    auto texture = std::make_shared<brush::Mask>(*tip);
    texture->tones.clear();
    texture->pixels.front() = 98;
    auto style = std::make_shared<brush::Style>();
    style->tips = {tip, texture};
    style->paper = texture;
    auto dual = std::make_shared<brush::Style>();
    dual->size = 7.25;
    dual->tips = {tip};
    style->dual = dual;
    style->dual_enabled = true;
    style->size = 12.5;
    const std::string id = "custom/texture";
    profile.add_brush({id, "Textured", style, false, Form::Curve}, source.tools);
    profile.select(id, source.tools);
    auto* brush = profile.edit_slot(id);
    brush->quick["pressure"] = false;
    brush->toolbox = Tool::Brush;
    auto copy = profile.duplicate_tool("pen/thin", "Routed copy");
    auto* routed = profile.edit_slot(copy);
    routed->configure(*direct_output(Tool::Ink), Form::Brush);
    routed->bind_material(*brush);
    routed->scale_material(23.);
    profile.select(copy, source.tools);
    EraserSurface surface;
    surface.tip = surface.paper = id;
    profile.edit_slot("eraser/part")->options.process.eraser_surface = surface;
    auto& bindings = profile.tools;
    auto chord = std::ranges::find(bindings, id, &Binding::subtool);
    chord->key = native_key(ui::Key::F9);
    chord->modifiers = 5;
    const Binding brush_key = *chord;
    profile.assign({tool_tag(Tool::Pen), 0, 3, tool_tag(Tool::Ink), copy, id});
    profile.assign({0, 0, 2, Disable});
    profile.menu.push_back({"STUDIO_SAVE_ALL", native_key(ui::Key::F12), 5});
    require(profile.remove_subtool("studio/figures/bezier"), "could not remove built-in tool");
    auto& group = source.preferences["liquid"];
    group["groupOrder"] = Json::array({"brush", "pen", "fill"});
    group["childOrder"]["brush"] = Json::array({"preset/" + id, "tool/BRSH"});
    group["subtools"] = true;
    group["tools"] = Json::array({"CSPB", "ERAS"});
    group["presets"] = Json::array({copy, id, "ink-pen"});
    group["rotate"] = false;
    source.preferences["lineSelection"] = 0x324;
    source.preferences["slideFill"]["margin"] = 49;
    source.preferences["normalizeSutMultiply"] = false;
    capture_brushes(source);
    auto file = dir / "groups.starbackup";
    create_version(file, source, Kind::Tools);
    auto info = describe_version(file);
    auto d = std::make_shared<Comparison>();
    d->left = d->right = d->saved = factory();
    read_version(d->left, info, file);
    require(d->left.keys.tools == profile.tools && d->left.keys.selected == profile.selected &&
                d->left.keys.removed_defaults == profile.removed_defaults &&
                d->left.preferences.at("liquid").at("rotate") == d->right.preferences.at("liquid").at("rotate"),
            "group-only backup lost tool state or replaced a gesture");
    require(std::ranges::none_of(d->left.keys.rules, [](auto& r) { return !r.tool; }) &&
                std::ranges::none_of(d->left.keys.menu, [](auto& b) { return b.key; }),
            "tool backup included unrelated global commands or modifiers");
    d->input(Kind::Tools);
    d->brush_options();
    config::Manager m;
    m.comparison = d;
    m.rows = std::move(d->rows);
    m.choose(Side::Left);
    require(m.ready() && std::ranges::none_of(m.rows, [](const auto& r) { return r.different && !r.available; }),
            "a missing local brush blocked restoring the archive");
    auto result = d->right, disk = d->saved;
    d->project(m, result, disk);
    merge_brushes(result, d->right);
    validate_keys(result);
    auto* restored = result.keys.slot(id);
    require(restored && restored->shelf() == Tool::Brush && !restored->quick.at("pressure") &&
                restored->initial_form() == Form::Curve && result.keys.current(Tool::Ink) == id &&
                result.keys.current(Tool::Pen) == copy && !result.keys.slot("studio/figures/bezier"),
            "group restore lost selected, registered, moved or removed tools");
    const auto& asset = *restored->options.ink_style;
    require(asset.tips.size() == 2 && asset.tips[0]->pixels == tip->pixels && asset.tips[0]->tones == tip->tones &&
                asset.paper == asset.tips[1] && asset.paper->pixels == texture->pixels && asset.dual &&
                asset.dual->size == 7.25 && asset.dual->tips.at(0) == asset.tips.front(),
            "portable masks, color, paper, dual brush or shared material identity lost");
    auto* linked = result.keys.slot(copy);
    require(linked && linked->material == id && linked->options.ink_style && linked->options.ink_style->size == 23 &&
                linked->options.ink_style->tips == asset.tips && result.keys.menu == d->right.keys.menu,
            "routed output lost the selected material or its independent size");
    require(result.keys.slot("eraser/part")->options.process.eraser_surface == surface,
            "the eraser's paper and tip references were lost");
    auto* rule = result.keys.resolve(tool_tag(Tool::Pen), 0, 3, copy);
    require(rule && rule->target == id && std::ranges::find(result.keys.tools, brush_key) != result.keys.tools.end(),
            "a scoped modifier or shortcut to an imported tool was lost");
    for (auto field : group_fields)
        require(result.preferences.at("liquid").at(field) == group.at(field), "group settings not projected");
    for (auto field : tool_preference_fields)
        require(result.preferences.at(field) == source.preferences.at(field), "tool properties not projected");
    check_materials(result.keys);
    Comparison again;
    again.left = d->left;
    again.right = again.saved = result;
    again.input(Kind::Tools);
    again.brush_options();
    for (const auto& row : again.rows)
        if (row.different)
            throw std::runtime_error("group restore left a difference in " + row.section + " / " + row.title);

    // A v1 input/output backup predates the grouping and material sections.
    // Loading it must not treat its missing palette or bindings as an empty one.
    const auto old_file = dir / "routes.starbackup";
    Writer old;
    old.u64(0x5354415243464701ull);
    old.u8(unsigned(Kind::Tools));
    old.u64(1750000000);
    auto input = exchange::parse(result.keys.encoded(result.tools));
    input["tools"] = input["commands"] = input["modifierManager"]["rules"] = Json::array();
    old.section(ascii(Json{{"input", input}, {"brushes", result.brushes}}.dump()));
    old.section({});
    old.u32(crc32(0, old.data.data(), uInt(old.data.size())));
    write_file_atomic(old_file, old.data);
    config::Version legacy;
    Comparison routes;
    routes.left = routes.right = routes.saved = result;
    read_version(routes.left, legacy, old_file);
    routes.input(Kind::Tools);
    routes.brush_options();
    require(!routes.left.complete_groups && std::ranges::none_of(routes.rows, [](auto& r) { return r.different; }),
            "legacy input/output backup tried to reset tool groups or materials");

    // Select just the changed source image. Identical dimensions do not
    // imply identical pixels, and an independent size must remain untouched.
    auto materials = std::make_shared<Comparison>();
    materials->left = materials->right = materials->saved = result;
    auto local = restored->as_preset();
    auto changed = std::make_shared<brush::Style>(*local.style);
    auto replacement = std::make_shared<brush::Mask>(*changed->tips.at(0));
    replacement->pixels[2] = 222;
    replacement->compressed.clear();
    changed->tips[0] = replacement;
    changed->size = 46;
    local.style = changed;
    materials->right.keys.add_brush(local, materials->right.tools);
    capture_brushes(materials->right);
    materials->saved = materials->right;
    materials->brush_options();
    auto preview = std::ranges::find(materials->rows, tr("backup.tips"), &config::Row::title);
    require(preview != materials->rows.end() && preview->different, "different pixels were hidden");
    const auto preview_index = std::size_t(preview - materials->rows.begin());
    m.comparison = materials;
    m.rows = std::move(materials->rows);
    m.choose(Side::Left, preview_index);
    auto chosen = materials->right;
    auto durable = materials->saved;
    materials->project(m, chosen, durable);
    merge_brushes(chosen, materials->right);
    validate_keys(chosen);
    const auto& merged = *chosen.keys.slot(id)->options.ink_style;
    require(merged.size == 46 && merged.tips[0]->pixels == tip->pixels && merged.paper == changed->paper &&
                merged.dual == changed->dual && chosen.keys.slot(copy)->options.ink_style->size == 23,
            "restoring a tip replaced the unrelated size, texture, secondary brush or bound size");
    require(materials->right.keys.slot(id)->options.ink_style->tips[0]->pixels[2] == 222,
            "staging a brush mutated the current material");

    auto damaged = [&](auto edit) {
        const auto bytes = read_file(file);
        Reader in(bytes);
        Writer out;
        out.raw(in.take(17));
        auto payload = in.bytes(in.u32());
        auto json = exchange::parse(std::string(payload.begin(), payload.end()));
        edit(json);
        out.section(ascii(json.dump()));
        out.raw(in.take(in.remaining() - 4));
        out.u32(crc32(0, out.data.data(), uInt(out.data.size())));
        const auto path = dir / "invalid-groups.starbackup";
        write_file_atomic(path, out.data);
        auto target = factory();
        config::Version bad;
        refused([&] { read_version(target, bad, path); }, "invalid material with a correct checksum was accepted");
    };
    damaged([](Json& root) { root["brushLibrary"]["assets"][0]["width"] = 0xffffffffu; });
    damaged([](Json& root) { root["brushLibrary"]["presets"].erase(0); });
    damaged([](Json& root) { root["toolGroups"]["childOrder"]["pen"] = 3; });

    // A portable brush can collide with a global command on the destination.
    // The choice must identify the missing-by-default preset by its own name.
    auto conflict = std::make_shared<Comparison>();
    conflict->left = d->left;
    conflict->right = factory();
    conflict->right.keys.menu.push_back({"FILE_SAVE", brush_key.key, brush_key.modifiers});
    conflict->saved = conflict->right;
    conflict->input(Kind::Tools);
    m.comparison = conflict;
    m.rows = std::move(conflict->rows);
    m.choose(Side::Left);
    require(!m.ready() && m.conflicts.size() == 1 && m.conflicts.front().caption.find("Textured") != std::string::npos,
            "the new brush's shortcut conflict did not identify its owner");
    m.resolve(1);
    require(m.ready() && !conflict->right.keys.slot(id), "choosing a solution published the brush too soon");
    m.choose(Side::Right);
    require(m.conflicts.empty(), "keeping local bindings retained the import conflict");
}
void staged_tools() {
    config::Manager manager;
    auto diff = std::make_shared<Comparison>();
    manager.comparison = diff;
    diff->right = factory();
    diff->saved = diff->left = diff->right;
    auto& tools = diff->left.keys.tools;
    auto target = std::ranges::find(tools, tool_code(Tool::Eraser), &Binding::name);
    target->key = 'X';
    diff->input(Kind::Shortcuts);
    manager.rows = std::move(diff->rows);
    manager.choose(Side::Left);
    require(!manager.ready() && manager.conflicts.size() == 1 && manager.conflicts.front().solutions.size() == 4,
            "compatible tools lack a cycle option");
    manager.resolve(3);
    require(manager.ready() && diff->right.keys.match_tools(ui::Key('X'), 0).size() == 1,
            "staging changed current tools");
    manager.choose(Side::Right);
    require(manager.ready() && manager.conflicts.empty(), "changing side retained a stale solution");
    manager.choose(Side::Left);
    require(!manager.ready(), "cleared solution was silently re-used");
    manager.resolve(4);
    require(!manager.ready() && !manager.picked, "skipping a conflict left an action pending");
    auto cycle = std::make_shared<Comparison>();
    cycle->right = factory();
    auto& list = cycle->right.keys.tools;
    auto one = std::ranges::find(list, "pen/thin", &Binding::subtool);
    auto two = std::ranges::find(list, "eraser/part", &Binding::subtool);
    one->key = two->key = native_key(ui::Key::F9);
    one->modifiers = two->modifiers = 0;
    cycle->left = cycle->saved = cycle->right;
    auto& incoming = cycle->left.keys.tools;
    std::iter_swap(incoming.begin() + (one - list.begin()), incoming.begin() + (two - list.begin()));
    cycle->input(Kind::Tools);
    manager.comparison = cycle;
    manager.rows = std::move(cycle->rows);
    manager.choose(Side::Left);
    require(manager.ready() && manager.picked == 1, "an order-only change must not create a binding conflict");
    auto live = cycle->right, disk = cycle->saved;
    cycle->project(manager, live, disk);
    require(live.keys.match_tools(ui::Key::F9, 0) == cycle->left.keys.match_tools(ui::Key::F9, 0) &&
                disk.keys.match_tools(ui::Key::F9, 0) != cycle->right.keys.match_tools(ui::Key::F9, 0),
            "shared shortcut cycle order was not restored");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        Temporary tmp;
        recent_paths(tmp.path);
        tool_units();
        size_locks();
        alignment_defaults();
        preview_filters();
        auto values = factory();
        if (argc == 4) {
            values.preferences = encode_preferences(Preferences::read(argv[1]));
            values.keys = InputProfile::read(argv[2], values.tools);
            for (auto& preset : brush::builtins())
                if (!values.keys.removed_defaults.contains(preset.id))
                    values.keys.add_brush(preset, values.tools);
            auto library = fs::path(argv[1]).replace_extension(".brushes.msgpack");
            if (fs::exists(library))
                for (auto& preset : brush::read_library(library))
                    values.keys.add_brush(preset, values.tools);
            capture_brushes(values);
            auto input = values;
            config::Version info;
            read_version(input, info, argv[3]);
            require(info.kind == Kind::Shortcuts, "expected a shortcut archive");
            std::cout << "Checked profile with " << values.keys.menu.size() << " commands, " << values.keys.tools.size()
                      << " tool assignments and " << values.keys.rules.size() << " modifier rules.\n";
        }
        legacy_profiles(tmp.path);
        tool_groups(tmp.path);
        staged_tools();
        roundtrip(tmp.path, std::move(values));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
