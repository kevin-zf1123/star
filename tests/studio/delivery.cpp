#include "retas/studio/project.hpp"
#include "retas/cut_folder_root.hpp"
#include "retas/vector_color_metadata.hpp"
#include "support.hpp"
#include "../../src/studio/paths.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto front = ScoreBank::Primary, back = ScoreBank::Derived;
auto strokes(const Project& p) {
    return vector_line_plane_references(*p.active().document->data.active_plane());
}
void ink(Project& p, double y) {
    StylosPenSettings tool;
    tool.sampling = false;
    tool.width_px = 3;
    const std::array<VectorBrushStrokeSample, 5> path{
        {{{5, y}, .3}, {{5, y}, .7}, {{12, y}, 1}, {{30, y}, .8}, {{43, y}, .25}}};
    require(p.stroke(p.key(p.active_id()), tool, 0xffff000000000000ull, path), "pen failed");
}
CutSpec sample() {
    CutSpec spec;
    spec.width = 64;
    spec.height = 54;
    spec.fps = 25;
    spec.frames = 36;
    spec.scene = "27";
    spec.name = "动画-015A";
    spec.cut = "015a";
    spec.drawings = 3;
    spec.hold = 3;
    spec.tracks = 2;
    return spec;
}
void track_names(const fs::path& tmp) {
    for (auto file : {"tracks", "tracks.zip"}) {
        auto p = Project::create_cut(sample());
        const auto first = p.resolve(back, 0, 0).value();
        const auto key = p.add_drawing(front, 0, 0, "5", true);
        p.seek(back, 0, 0);
        auto dest = tmp / file;
        p.finish_cut(p.publish_cut(dest, back, true).get());
        const auto old = p.root() / "Inbetween" / "A";
        const auto title = std::string("角色 修正 01");
        const auto folder = old.parent_path() / path_of(title);
        const auto original = read_file(old / "A1.dga");
        const auto catalog = read_file(old / "cfinfo.cf6");
        write_file_atomic(old / "notes.dat", ascii("keep with the film"));
        set_exposure(*p.sheet(), back, 0, 3, {Mark::Drawing, "99"}, p.encoding());
        p.map_exposure(back, 0, 3, first);
        for (auto bad : {"", "   ", "bad/name", "A:", "COM1", "trail.", "b"})
            refused([&] { p.rename_track(back, 0, bad); }, "invalid or duplicate track accepted");
        require(p.track_title(back, 0) == "A" && !p.pending_relocations(), "rejected name changed a track");
        p.lock_track(front, 0, true);
        refused([&] { p.rename_track(back, 0, title); }, "renamed a protected paired track");
        p.lock_track(front, 0, false);
        require(p.rename_track(back, 0, title) && p.pending_relocations() && p.resolve(back, 0, 0) == first &&
                    p.resolve(front, 0, 0) == key && p.manual_mapping(back, 0, 3) == first &&
                    p.drawing(first).track == title && p.drawing(first).document->path == old / "A1.dga",
                "renaming lost film bindings or touched disk before saving");
        require(p.replay_timing(false) && p.track_title(back, 0) == "A" && !p.pending_relocations() &&
                    p.manual_mapping(back, 0, 3) == first && p.replay_timing(true),
                "undo/redo failed to follow the original track");
        require(p.rename_track(front, 0, "中间名称") && p.replay_timing(false) && p.track_title(back, 0) == title &&
                    p.manual_mapping(back, 0, 3) == first,
                "chained names lost the pending folder source");
        if (!p.packed()) {
            fs::create_directory(folder);
            write_file_atomic(folder / "later", ascii("other writer"));
            refused([&] { (void)p.publish_cut(dest, back, true).get(); }, "overwrote a conflicting folder");
            require(read_file(folder / "later") == ascii("other writer") && read_file(old / "A1.dga") == original,
                    "conflicting save changed a film");
            fs::remove(folder / "later");
            fs::remove(folder);
        }
        p.finish_cut(p.publish_cut(dest, back, true).get());
        require(!p.pending_relocations() && !fs::exists(old) && read_file(folder / "A1.dga") == original &&
                    read_file(folder / "cfinfo.cf6") == catalog &&
                    read_file(folder / "notes.dat") == ascii("keep with the film") &&
                    p.drawing(first).document->path == folder / "A1.dga" &&
                    p.drawing(key).document->path.parent_path().filename() == path_of(title),
                "published track folder did not preserve filenames, catalog or sidecars");
        {
            auto reopened = Project::open(dest);
            auto id = reopened.resolve(back, 0, 0);
            require(id && reopened.manual_mapping(back, 0, 3) == id && reopened.track_title(front, 0) == title &&
                        reopened.drawing(*id).track == title && reopened.resolve(front, 0, 0) &&
                        read_file(reopened.root() / "Inbetween" / path_of(title) / "notes.dat") ==
                            ascii("keep with the film"),
                    "opening the renamed folder lost exposures or foreign members");
        }
        require(p.replay_timing(false) && p.track_title(back, 0) == "A", "undo after saving a rename failed");
        p.finish_cut(p.publish_cut(dest, back, true).get());
        require(fs::is_directory(old) && !fs::exists(folder), "undo did not restore the published folder name");
        auto row = p.add_track(back, title);
        require(row == 2 && !p.resolve(back, row, 0) && p.track_title(front, row) == title && p.replay_timing(false) &&
                    p.timeline_tracks() == 2 && !p.pending_relocations() && p.replay_timing(true),
                "new empty track did not undo and redo with both banks");
        p.finish_cut(p.publish_cut(dest, back, true).get());
        auto reopened = Project::open(dest);
        require(reopened.timeline_tracks() == 3 && reopened.track_title(back, row) == title &&
                    reopened.catalog_folder({back, title}) && !reopened.resolve(back, row, 0),
                "empty named track did not survive saving and reopening");
        reopened.rename_track(back, row, "FX");
        reopened.rename_track(back, row, "Color");
        reopened.finish_cut(reopened.publish_cut(dest, back, true).get());
        require(!fs::exists(reopened.root() / "Inbetween" / "FX") &&
                    !fs::exists(reopened.root() / "Inbetween" / path_of(title)) &&
                    fs::exists(reopened.root() / "Inbetween" / "Color" / "cfinfo.cf6"),
                "renaming twice did not move the original empty folder directly");
        reopened.rename_track(back, row, "color");
        reopened.finish_cut(reopened.publish_cut(dest, back, true).get());
        auto lower = Project::open(dest);
        require(lower.track_title(back, row) == "color" && lower.catalog_folder({back, "color"})->filename() == "color",
                "case-only track rename did not reach disk");
    }
}
void create_to_delivery(const fs::path& tmp) {
    auto spec = sample();
    auto p = Project::create_cut(spec);
    auto* s = p.sheet();
    auto a = p.drawings().front().id, b = p.drawings()[1].id;
    require(!p.resolve(front, 0, 0) && p.resolve(back, 0, 0) == a && p.resolve(back, 0, 2) == a &&
                p.resolve(back, 0, 3) == b,
            "initial exposure spacing");
    ink(p, 8);
    p.seek(back, 0, 4);
    ink(p, 12);
    p.seek(back, 0, 1);
    p.active().document->undo();
    require(strokes(p).empty() && p.drawing(b).document->can_undo(), "per-drawing history");
    p.active().document->redo();
    auto expected = strokes(p);
    set_exposure(*s, back, 0, 9, {Mark::Blank, {}}, p.encoding());
    auto id = p.add_drawing(back, 1, 4, "7A", true);
    ink(p, 28);
    require(p.active_id() == id && p.active().name == "B7A.dga", "second track");
    p.add_drawing(front, 1, 0, "1", false);
    set_exposure(*s, back, 1, 9, {Mark::Drawing, "98"}, p.encoding());
    p.map_exposure(back, 1, 9, id);
    s->set_cursor(0, 0);
    const auto working = tmp / fs::path(u8"卡 15");
    p.add_work_time(106'425'123);
    auto job = p.publish_cut(working, back, true);
    p.add_work_time(156);
    p.seek(back, 0, 1);
    ink(p, 31);
    set_exposure(*s, back, 1, 19, {Mark::Blank, {}}, p.encoding());
    p.finish_cut(job.get());
    require(p.working_cut() && p.modified() && s->modified() && p.active().document->modified(),
            "newer revisions lost during working save");
    require(p.root() == fs::canonical(working) &&
                p.drawing(a).document->path == p.root() / "Inbetween" / "A" / "A1.dga",
            "attach canonical drawing path");
    {
        auto saved = Project::open(working);
        require(saved.work_time_ms() == 106'425'123 && p.work_time_ms() == 106'425'279, "work time snapshot");
        require(saved.seek(back, 0, 1) && strokes(saved) == expected, "working snapshot");
        require(saved.manual_mapping(back, 1, 12) == saved.resolve(back, 1, 4), "persist mapping by file");
        require(saved.sheet()->data().derived_layers[1].cells[19].marker == 0, "captured newer timing");
    }
    p.save(a, p.drawing_destination(a));
    require(Project::open(working).work_time_ms() == 106'425'279, "member save lost the project clock");
    p.add_work_time(11);
    p.save_sheet(p.sheet_path());
    require(Project::open(working).work_time_ms() == 106'425'290, "sheet save lost work time");
    require(!p.modified() && s->can_undo() && p.drawing(a).document->can_undo(), "saved histories lost");
    auto extra = p.add_drawing(back, 1, 22, "11", true);
    p.save(extra, p.drawing_destination(extra));
    p.save_registrations();
    p.save_sheet(p.sheet_path());
    p.save_mappings();
    auto more = Project::open(working);
    require(more.seek(back, 1, 22) && more.active().registration == 1, "new drawing missing from CF06");
    p.seek(back, 0, 0);
    p.active().document->undo();
    require(strokes(p) == expected, "undo after first save");
    const auto target = tmp / "delivery";
    const auto original = read_file(p.drawing(a).document->path);
    auto complete = p.publish_cut(target, back).get();
    require(p.modified() && read_file(p.drawing(a).document->path) == original, "delivery changed working drawing");
    require(complete.drawing_count == 6 && !complete.missing_labels, "incomplete delivery");
    auto native = Project::open(target / "delivery.mn6");
    require(native.work_time_ms() == p.work_time_ms(), "work time lost on folder delivery");
    require(native.drawings().size() == 6 && native.seek(back, 0, 1) && strokes(native) == expected,
            "native drawing reopen after delivery");
    require(native.resolve(back, 1, 9) == native.resolve(back, 1, 4) && native.manual_mapping(back, 1, 9).has_value(),
            "relocated mapping");
    require(native.seek(front, 1, 0) && !native.active().document->data.dga, "CEL bank");
    require(!native.resolve(back, 0, 10) && native.sheet()->data().general.fps == 25, "blank and rate");
    const auto catalog = load_native_cel_folder_index(read_file(target / "Inbetween" / "B" / "cfinfo.cf6"));
    require(catalog.entries.size() == 2 && catalog.entries[0].number == "7A" &&
                catalog.entries[1].filename == "B11.dga",
            "CF06 order / registration");
    CutFolderRootLoadSettings settings;
    settings.model_root = R"(C:\StudioTest)";
    settings.read_only = true;
    auto root = CutFolderRoot::load(target / "delivery.mn6", settings);
    root.expand_children();
    require(root.child_failures().empty() && root.child_count() >= 4 && root.archive().info.kind == 1,
            "native cut folder reader rejected published bank");
    const auto& base = root.archive().info.base;
    require(std::bit_cast<double>(base.lengths[4].value_bits) == spec.width &&
                std::bit_cast<double>(base.lengths[5].value_bits) == spec.height,
            "MN6 paper");
    auto xdts = read_file(complete.xdts);
    auto sep = std::find(xdts.begin(), xdts.end(), 10);
    require(std::string(xdts.begin(), sep) == "exchangeDigitalTimeSheet Save Data", "XDTS signature");
    auto json = nlohmann::json::parse(sep, xdts.end());
    auto& sheet = json.at("timeTables").at(0);
    require(json["header"]["cut"] == "15A" && json["header"]["scene"] == "27" && sheet.at("duration") == 36,
            "XDTS cut, scene and duration");
    auto& rows = sheet.at("fields")[0]["tracks"];
    require(rows.size() == 2 && rows[0]["frames"][1]["frame"] == 3 &&
                rows[0]["frames"][1]["data"][0]["values"][0] == "2" &&
                rows[0]["frames"][3]["data"][0]["values"][0] == "SYMBOL_NULL_CELL",
            "XDTS holds and blanks");
    auto exchange = Project::open(complete.xdts);
    require(exchange.seek(back, 0, 4) && exchange.active().number == "2", "XDTS adjacent banks");
    refused([&] { (void)p.publish_cut(target, front).get(); }, "existing output overwritten");
    require(read_file(complete.xdts) == xdts, "failed export modified published cut");
    auto fault = tmp / "broken";
    s->transact("Unsupported XDTS marker", [](ScoreData& d) { d.derived_layers[0].cells[1].marker = 3; });
    refused([&] { (void)p.publish_cut(fault, back).get(); }, "lossy export accepted");
    require(!fs::exists(fault) &&
                std::ranges::none_of(fs::directory_iterator(tmp),
                                     [](auto& e) { return e.path().filename().u8string().starts_with(u8".retas-"); }),
            "partial delivery visible");
}
void build_from_sheet(const fs::path& tmp) {
    auto source = Project::create_cut(sample());
    const auto file = tmp / "sheet.xdts";
    auto& doc = *source.sheet();
    set_exposure(doc, back, 1, 2, {Mark::Drawing, "7B"}, source.encoding());
    set_exposure(doc, back, 1, 5, {Mark::Drawing, "7B"}, source.encoding());
    source.export_sheet(file, back);
    auto expected = read_file(file);
    auto fresh = Project::open(file);
    require(!fresh.active_id(), "sheet-only import unexpectedly owns artwork");
    auto range = DrawingRange{back, 0, 0, 2, 36};
    require(fresh.missing_in(range).size() == 4, "count each unmatched label only once");
    auto created = fresh.prepare_drawings(range, sample()).get();
    require(fresh.attach_drawings(std::move(created)) == 4 && fresh.modified(), "attach blanks");
    require(fresh.seek(back, 1, 5) && fresh.active().number == "7B", "held sheet references new drawing");
    ink(fresh, 9);
    auto working = tmp / "from-sheet";
    fresh.finish_cut(fresh.publish_cut(working, back, true).get());
    require(!fresh.modified() && read_file(file) == expected, "working save overwrote source XDTS");
    auto result = Project::open(working);
    require(result.seek(back, 1, 3) && strokes(result).size() == 1 && result.missing_in(range).empty(),
            "register sheet-based blank drawings");
    set_exposure(*result.sheet(), back, 0, 13, {Mark::Drawing, "55"}, result.encoding());
    auto pending = result.prepare_drawings(range, sample());
    set_exposure(*result.sheet(), back, 0, 13, {Mark::Drawing, "59"}, result.encoding());
    refused([&] { result.attach_drawings(pending.get()); }, "stale drawing list attached");
    require(result.drawings().size() == 4 && !result.resolve(back, 0, 13), "stale drafts mutated the project");
}
void selected_delivery(const fs::path& tmp) {
    auto spec = sample();
    spec.tracks = 4;
    auto project = Project::create_cut(spec);
    auto& sheet = *project.sheet();
    require(sheet.rename_layer(2, ascii("Bup")) && sheet.rename_layer(3, ascii("B_go")), "similar track names");
    auto bd = project.add_drawing(back, 1, 0, "1", true);
    project.add_drawing(back, 1, 4, "2", false);
    project.add_drawing(front, 1, 0, "1", true);
    project.add_drawing(back, 2, 0, "1", true);
    project.add_drawing(back, 3, 0, "1", true);
    // The second cel stays registered even when there is no exposure for it.
    set_exposure(sheet, back, 1, 4, {Mark::Blank, {}}, project.encoding());
    set_exposure(sheet, back, 1, 6, {Mark::Drawing, "99"}, project.encoding());
    project.map_exposure(back, 1, 6, bd);
    set_exposure(sheet, back, 0, 9, {Mark::Drawing, "98"}, project.encoding());
    project.map_exposure(back, 0, 9, project.drawings()[0].id);
    auto root = tmp / "track-source";
    project.finish_cut(project.publish_cut(root, back, true).get());
    WorkEdits change;
    change.person = Person{Production::new_id(), "Mina", "#1457CB"};
    project.finish_production(project.save_production_async(change).get());
    auto all = project.production()->tasks(sheet.data(), project.encoding());
    require(!all.empty(), "assignment fixture");
    WorkEdits jobs;
    jobs.assignee = change.person->id;
    jobs.complete = true;
    jobs.drawings = {all.front().drawing.id};
    project.finish_production(project.save_production_async(jobs).get());
    auto ats = read_file(project.production_path());
    auto disk = read_file(project.sheet_path());
    project.seek(back, 1, 0);
    ink(project, 29);
    auto original = project.key(bd);
    set_exposure(sheet, back, 3, 12, {Mark::Blank, {}}, project.encoding());
    const auto timing = sheet.data();
    const auto handoff = tmp / "B-only.star";
    FilmSelection selection{{back, "B"}};
    auto custom = project.export_paths(&selection);
    require(custom.size() == 2, "delivery filename selection");
    auto source = project.active().name;
    custom[0].replace_filename("Ink_0005.dga");
    custom[1].replace_filename("Ink_0006.cel");
    const auto path = tmp / "names.zip";
    (void)project.export_tracks(path, back, selection, {}, {}, custom).get();
    auto renamed = Project::open(path);
    require(renamed.drawings().size() == 2 && renamed.drawings()[0].name.starts_with("Ink_") &&
                renamed.resolve(back, 1, 0) && renamed.manual_mapping(back, 1, 6) == renamed.resolve(back, 1, 0) &&
                renamed.sheet()->data() == timing && project.active().name == source,
            "detached filename mapping lost the original exposure or changed the source");
    custom[0] = "../wrong.dga";
    refused([&] { (void)project.export_tracks(tmp / "bad-name", back, selection, {}, {}, custom).get(); },
            "filename moved exported artwork out of its track folder");
    auto writing = project.export_tracks(handoff, back, selection);
    selection.clear();
    auto result = writing.get();
    require(!result.working && result.drawing_count == 2, "partial cut was attached or included extra artwork");
    require(project.active_id() == bd && project.current(original) && project.modified() &&
                project.active().document->can_undo() && read_file(project.sheet_path()) == disk &&
                read_file(project.production_path()) == ats,
            "partial export touched the source");
    auto reopened = Project::open(handoff);
    require(reopened.packed() && reopened.drawings().size() == 2 && reopened.sheet()->data() == timing &&
                reopened.production() && reopened.production()->original() == ats,
            "timing or assignments trimmed");
    require(std::ranges::all_of(reopened.drawings(), [](const auto& d) { return d.bank == back && d.track == "B"; }) &&
                !reopened.resolve(front, 1, 0) && !reopened.resolve(back, 2, 0) && !reopened.resolve(back, 3, 0),
            "track matching used a prefix or ignored the bank");
    require(reopened.manual_mapping(back, 1, 6) == reopened.resolve(back, 1, 0) &&
                !reopened.manual_mapping(back, 0, 9) && reopened.seek(back, 1, 6) && strokes(reopened).size() == 1,
            "mapping or unsaved drawing not carried into subset");
    const auto paired = tmp / "B-pair";
    auto pair = project.export_tracks(paired, front, {{back, "B"}, {front, "B"}}).get();
    require(pair.drawing_count == 3 && fs::is_regular_file(pair.xdts) && !fs::exists(paired / "Inbetween" / "Bup") &&
                !fs::exists(paired / "Inbetween" / "A") && !fs::exists(paired / "Key Animation" / "B_go"),
            "created an omitted track catalog");
    auto folder = Project::open(paired);
    require(folder.drawings().size() == 3 && folder.sheet()->data() == timing && folder.production() &&
                folder.production()->original() == ats && folder.resolve(front, 1, 0) && folder.resolve(back, 1, 0),
            "paired native delivery lost a bank, exposures or ATS");
    const auto zip = tmp / "key.zip";
    (void)project.export_tracks(zip, back, {{front, "B"}}).get();
    auto key_only = Project::open(zip);
    require(key_only.drawings().size() == 1 && key_only.resolve(front, 1, 0) && !key_only.resolve(back, 1, 0) &&
                key_only.production()->original() == ats && key_only.sheet()->data() == timing,
            "a key-only ZIP should keep all derived timing");
    refused([&] { (void)project.export_tracks(tmp / "zero.star", back, {}).get(); },
            "empty selection published the full project");
    refused([&] { (void)project.export_tracks(tmp / "typo.star", back, {{back, "B"}, {front, "Bup"}}).get(); },
            "a missing track produced an incomplete copy");
    refused([&] { (void)project.export_tracks(handoff, back, {{front, "B"}}).get(); },
            "selection overwrote an earlier delivery");
    require(!fs::exists(tmp / "zero.star") && !fs::exists(tmp / "typo.star"), "invalid track left a project behind");
}
void invariants(const fs::path& tmp) {
    auto bad = sample();
    bad.name = "../test";
    refused([&] { Project::create_cut(bad); }, "cut traversed directory");
    bad = sample();
    bad.hold = 20;
    refused([&] { Project::create_cut(bad); }, "initial drawings outside cut");
    auto spec = sample();
    spec.bank = front;
    auto p = Project::create_cut(spec);
    refused([&] { p.add_drawing(front, 0, 5, "1", true); }, "duplicate drawing number");
    refused([&] { p.add_drawing(front, 0, 5, "../x", true); }, "nonlocal drawing number");
    refused([&] { p.add_drawing(front, 0, 5, "012345678", true); }, "label overflow");
    const auto file = tmp / "front";
    auto a = p.publish_cut(file, front);
    std::future<CutDelivery> b;
    try {
        b = p.publish_cut(file, front);
    } catch (const std::exception&) {
    }
    int commits = 0;
    for (auto* j : {&a, &b})
        if (j->valid())
            try {
                (void)j->get();
                ++commits;
            } catch (const std::exception&) {
            }
    require(commits == 1 && Project::open(file).drawings().size() == 3, "writers raced on same directory");
    const auto path = tmp / "directory";
    fs::create_directory(path);
    refused([&] { (void)p.publish_cut(path, front).get(); }, "empty directory replaced");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc >= 3) {
            OpenOptions o;
            if (argc > 3)
                o.encoding.code_page = std::stoul(argv[3]);
            auto p = Project::open(argv[1], o);
            if (argc == 6) {
                const std::string_view group = argv[4];
                require(group == "key" || group == "animation", "choose key or animation");
                const auto chosen = group == "key" ? front : back;
                const std::string track = argv[5];
                const auto match = [&](const Drawing& d) { return !d.pinned && d.bank == chosen && d.track == track; };
                const auto n = std::ranges::count_if(p.drawings(), match);
                const auto timing = p.sheet()->data();
                auto summary = p.export_tracks(argv[2], chosen, {{chosen, track}}).get();
                auto copy = Project::open(summary.project_file, o);
                require(n > 0 && std::size_t(n) == summary.drawing_count &&
                            summary.drawing_count == copy.drawings().size() &&
                            std::ranges::all_of(copy.drawings(), match) && timing == copy.sheet()->data() &&
                            timing == p.sheet()->data(),
                        "track subset or full Xsheet mismatch");
                if (p.production())
                    require(copy.production() && p.production()->original() == copy.production()->original(),
                            "ATS sidecar changed on track export");
                std::cout << "Reopened " << track << ": " << n << " of " << p.drawings().size() << " drawings, "
                          << timing.general.frame_count << " frames and " << timing.general.layer_count
                          << " sheet columns, ATS=" << bool(copy.production()) << "\n";
                return 0;
            }
            auto result = p.publish_cut(argv[2], back).get();
            auto restored = Project::open(result.directory, o);
            const auto before = p.exposure_report(), after = restored.exposure_report();
            require(result.drawing_count == restored.drawings().size() &&
                        restored.sheet()->data() == p.sheet()->data() && before.numbered == after.numbered &&
                        before.resolved == after.resolved,
                    "delivered cut mismatch");
            std::cout << "Reopened " << result.drawing_count << " drawings, " << after.resolved << "/" << after.numbered
                      << " exposed\n";
        } else {
            Temporary tmp;
            track_names(tmp.path);
            create_to_delivery(tmp.path);
            invariants(tmp.path);
            selected_delivery(tmp.path);
            build_from_sheet(tmp.path);
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
