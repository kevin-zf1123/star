#include "retas/studio/session.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../../src/studio/paths.hpp"
#include "../../src/studio/project/save_location.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto bank = ScoreBank::Derived;
Project create() {
    CutSpec spec;
    spec.width = 140;
    spec.height = 95;
    spec.drawings = 3;
    spec.tracks = 2;
    spec.frames = 36;
    spec.hold = 2;
    return Project::create_cut(spec);
}
void draw(Project& p, double y) {
    const VectorBrushStrokeSample pts[]{{{5, y}, .4}, {{24, y}, 1}, {{110, y}, .2}};
    require(p.stroke(p.key(p.active_id()), {}, 0xffff000000000000ull, pts), "draw");
}
std::size_t count(const Drawing& d) {
    return vector_line_plane_references(*d.document->data.active_plane()).size();
}
void mark(Project& p, int frame) {
    require(set_exposure(*p.sheet(), bank, 0, frame, {Mark::Blank, {}}, p.encoding()), "write exposure");
}
void recovery(const fs::path& file) {
    auto p = create();
    draw(p, 22);
    mark(p, 13);
    SessionView view;
    view.playback[2] = PlaybackPreset{2, 17, {{ScoreBank::Primary, 0}, {ScoreBank::Derived, 1}}, false};
    view.playback[7] = PlaybackPreset{1, 5, {{ScoreBank::Derived, 0}}, true};
    view.closed.insert(p.active_id());
    p.activate(p.drawings()[1].id);
    view.frame = 2;
    view.track = 0;
    view.angle = 31;
    view.zoom = 2.5;
    view.x = 27;
    view.y = -14;
    view.flip_y = true;
    view.tool = "PEN ";
    view.subtool = "one";
    draw(p, 38);
    auto r = SessionArchive::save(p, view, file, true).get();
    require(r.error.empty() && r.published && r.recovered && r.drawings.empty() && !r.sheet,
            "new cut should recover locally");
    require(SessionArchive::finish(p, r) && p.modified() && p.root().empty() && p.active().document->path.empty(),
            "recovery adopted as an original");
    auto restored = SessionArchive::read(file);
    auto& q = restored.project;
    require(restored.recovered && restored.active == q.drawings()[1].id && q.modified() && q.root().empty() &&
                q.sheet_path().empty() && q.sheet()->modified() && count(q.drawings()[0]) == 1 &&
                count(q.drawings()[1]) == 1 && !q.drawings()[1].document->can_undo() && !q.sheet()->can_undo(),
            "recovered the wrong documents/history");
    view.closed = {q.drawings().front().id};
    require(restored.view == view, "lost pose or remapped wrong tab");
    require(q.resolve(bank, 0, 2) == restored.active && q.sheet()->data().derived_layers[0].cells[13].marker == 8,
            "recovered wrong timing");
    q.finish_cut(q.publish_cut(file.parent_path() / "recovered", bank, true).get());
    require(!q.modified() && count(Project::open(q.root()).drawings()[0]) == 1, "recovered cut cannot be saved");
}
void project_clock(const fs::path& dir) {
    auto p = create();
    const auto file = dir / "timer.msgpack", root = dir / "timed";
    p.finish_cut(p.publish_cut(root, bank, true).get());
    const auto sheet = read_file(p.sheet_path());
    p.add_work_time(1015);
    auto local = SessionArchive::save(p, {}, file, false).get();
    require(local.published && local.error.empty() && SessionArchive::finish(p, local) &&
                Project::open(root).work_time_ms() == 0 && SessionArchive::read(file).project.work_time_ms() == 1015,
            "local clock recovery altered the working cut");
    auto first = SessionArchive::save(p, {}, file, true).get();
    require(first.error.empty() && !first.light && first.clock_metadata && SessionArchive::finish(p, first) &&
                Project::open(root).work_time_ms() == 1015 && read_file(p.sheet_path()) == sheet,
            "clock-only checkpoint changed the sheet");
    p.add_work_time(400);
    auto older = p.save_async(p.active_id(), p.active().document->path);
    p.add_work_time(800);
    auto newer = p.save_sheet_async(p.sheet_path());
    auto latest = newer.get();
    auto previous = older.get();
    p.finish_sheet(std::move(latest));
    p.finish_save(std::move(previous));
    require(p.work_time_ms() == 2215 && Project::open(root).work_time_ms() == 2215,
            "finishing a late drawing save rolled back the clock");
    p.add_work_time(5);
    p.save_mappings();
    require(Project::open(root).work_time_ms() == 2220, "clock did not advance after overlapping saves");
}
void edits(const fs::path& file, const fs::path& root) {
    auto p = create();
    p.finish_cut(p.publish_cut(root, bank, true).get());
    auto first = p.active_id();
    auto second = p.drawings()[1].id;
    draw(p, 18);
    mark(p, 14);
    auto task = SessionArchive::save(p, {}, file, true);
    p.active().document->undo();
    p.sheet()->undo();
    auto saved = task.get();
    require(saved.published && saved.drawings.size() == 1 && saved.sheet && saved.error.empty() &&
                !SessionArchive::finish(p, saved),
            "stale save should not mark a newer revision clean");
    auto prior = Project::open(root);
    require(count(prior.active()) == 1 && prior.sheet()->data().derived_layers[0].cells[14].marker == 8 && p.modified(),
            "snapshot or current edits lost");
    auto second_save = SessionArchive::save(p, {}, file, true).get();
    require(second_save.error.empty() && SessionArchive::finish(p, second_save) && !p.modified(),
            "latest revision did not write back");
    auto on_disk = SessionArchive::read(file);
    require(count(on_disk.project.active()) == 0 &&
                on_disk.project.sheet()->data().derived_layers[0].cells[14].marker == 0,
            "undo during save was not written to original");
    p.active().document->redo();
    p.sheet()->redo();
    p.activate(second);
    draw(p, 43);
    p.activate(first);
    draw(p, 42);
    auto current = SessionArchive::save(p, {}, file, true).get();
    require(current.error.empty() && SessionArchive::finish(p, current) && !p.modified(), "named changes not saved");
    auto unmodified = SessionArchive::save(p, {}, file, true).get();
    require(unmodified.drawings.empty() && !unmodified.sheet, "unchanged documents rewritten");
    SessionHistory history;
    auto other = create();
    history.replace(p, other);
    auto again = Project::open(root);
    history.replace(other, again);
    require(again.sheet()->can_undo() && count(again.active()) == 2, "sheet history did not survive reopening");
    again.active().document->undo();
    again.activate(again.drawings()[1].id);
    again.active().document->undo();
    require(count(again.active()) == 0 && count(again.drawings()[0]) == 1, "drawing undo stacks crossed");
    again.sheet()->undo();
    require(count(again.drawings()[0]) == 1 && again.sheet()->data().derived_layers[0].cells[14].marker == 0,
            "sheet undo affected artwork");
    auto local = SessionArchive::save(again, {}, file, false).get();
    auto review = SessionArchive::read(file);
    require(local.error.empty() && local.recovered && review.project.modified() &&
                count(review.project.drawings()[0]) == 1 && count(Project::open(root).drawings()[0]) == 2,
            "local-only save replaced the original");
}
void closed_documents(const fs::path& cut) {
    SessionHistory history;
    std::weak_ptr<Document> pristine, changed;
    {
        auto p = create();
        p.finish_cut(p.publish_cut(cut, bank, true).get());
        pristine = p.drawings()[1].document;
        draw(p, 32);
        p.save(p.active_id(), p.active().document->path);
        changed = p.active().document;
        Project empty;
        history.replace(p, empty);
    }
    require(pristine.expired() && !changed.expired(),
            "closed project kept a document with no history or dropped an edited one");
    auto reopened = Project::open(cut);
    Project empty;
    history.replace(empty, reopened);
    require(reopened.active().document == changed.lock() && reopened.active().document->can_undo(),
            "saved undo stack did not survive project close");
}
void competing_edit(const fs::path& file, const fs::path& root) {
    auto local = Project::open(root), remote = Project::open(root);
    draw(local, 65);
    draw(remote, 71);
    draw(remote, 80);
    mark(local, 18);
    mark(remote, 20);
    remote.save(remote.active_id(), remote.active().document->path);
    remote.save_sheet(remote.sheet_path());
    auto disk = read_file(remote.active().document->path), sheet = read_file(remote.sheet_path());
    auto conflict = SessionArchive::save(local, {}, file, true).get();
    require(conflict.published && conflict.recovered && !conflict.error.empty() && conflict.drawings.empty() &&
                !conflict.sheet,
            "conflict did not preserve a local recovery");
    require(disk == read_file(remote.active().document->path) && sheet == read_file(remote.sheet_path()),
            "external edit overwritten");
    auto restore = SessionArchive::read(file);
    require(restore.external_change && restore.recovered && restore.project.sheet_path().empty() &&
                restore.project.drawing(restore.active).document->path.empty() &&
                count(restore.project.drawing(restore.active)) == 3,
            "conflicted recovery would overwrite someone else's work");
}
void mount_policy(const fs::path& root) {
    volume_detail::SaveLocations disks;
    disks.mounts = {{root, false}, {root / "Share", true}, {root / "Share" / "local", false}};
    require(disks.remote(root / "Share" / "sc" / "A0001.dga") && !disks.remote(root / "Shares" / "B.star") &&
                !disks.remote(root / "Share" / "local" / "working.clip") &&
                !disks.remote(root / "Share" / ".." / "cut.sxf") && disks.remote("smb://studio/share/card.zip"),
            "autosave chose the wrong mount");
#ifdef _WIN32
    require(disks.remote(LR"(\\server\volume\A.clip)") && disks.remote(LR"(\\?\UNC\server\volume\B.clip)"),
            "autosave accepted a UNC mount");
#endif
}
void project_paper(const fs::path& dir) {
    for (auto leaf : {"paper-folder", "paper.zip", "paper.star"}) {
        auto path = dir / leaf;
        auto p = create();
        p.finish_cut(p.publish_cut(path, bank, true).get());
        const auto before = encode_cel(p.active().document->data);
        require(p.set_paper_color(0xaba282) && !p.set_paper_color(0xaba282) && p.modified() &&
                    !p.active().document->modified() && !p.sheet()->modified(),
                "paper edit dirtied the drawing or timing");
        p.finish_cut(p.publish_cut(path, bank, true).get());
        auto copy = Project::open(path);
        require(!p.modified() && copy.paper_color() == 0xaba282 && before == encode_cel(p.active().document->data),
                "paper did not round-trip as project metadata");
    }
}
void project_lights(const fs::path& dir) {
    for (auto leaf : {"light-native", "light-packed.star", "light-plain.zip"}) {
        auto original = create();
        auto& p = original;
        auto owner = p.active_id(), a = p.drawings()[1].id, b = p.drawings()[2].id;
        p.reference(std::array{a}, ReferenceScope::Drawing);
        p.reference(std::array{b});
        auto first = p.reference_info(a).value(), second = p.reference_info(b).value();
        first.opacity = 23;
        first.pose = {0, 2, 21, 13};
        first.flip_y = true;
        first.mode = PreviewReferenceMode::Monotone;
        first.tint = 0xc50e49;
        second.opacity = 47;
        second.pose = {.5, 0, 18, -9};
        second.flip_x = true;
        require(p.configure_references(std::array{first, second}), "custom light table");
        p.table_opacity(67);
        auto& v = p.light_display();
        v.hidden = false;
        v.show_all = true;
        v.onion = false;
        v.steps = {-23, -1, 2, 51};
        v.later = 0x883457;
        auto expected = v;
        auto name = p.active().name, ref = p.drawing(a).name;
        p.activate(a);
        auto background = p.paging_references(owner, 40);
        require(background.size() == 2 && background[0].id == b && background[1].id == owner &&
                    background[0].opacity == 47 && background[1].opacity == 40,
                "foreground included in through stack");
        auto back = background[1].matrix().map({21, 13});
        require(back.x == 0 && back.y == p.active().document->data.base.height(),
                "foreground registration or flip applied twice");
        p.activate(owner);
        p.finish_cut(p.publish_cut(dir / leaf, bank, true).get());
        require(!p.light_modified(), "first save left registration dirty");
        auto lookup = [](const Project& cut, std::string name) {
            auto it = std::ranges::find(cut.drawings(), name, &Drawing::name);
            if (it == cut.drawings().end())
                throw std::runtime_error("missing light test drawing");
            return it->id;
        };
        auto q = Project::open(dir / leaf);
        q.activate(lookup(q, name));
        auto rows = q.references();
        first.id = lookup(q, ref);
        second.id = lookup(q, p.drawing(b).name);
        require(q.light_display() == expected && q.table_opacity() == 67 &&
                    rows == std::vector<Reference>{first, second} && !q.light_modified(),
                "saved light registration changed after reopening on a new set of IDs");
        const auto durable = q.light_display();
        q.light_display().show_all = !durable.show_all;
        q.light_display().earlier ^= 0xffffff;
        q.light_display().steps = {-8, 6};
        q.preview_light_display(durable);
        require(!q.light_modified() && q.light_version().display == durable && q.light_display() != durable,
                "a temporary onion or paging choice dirtied the project");
        q.light_display().hidden = !durable.hidden;
        auto view_change = durable;
        view_change.hidden = !durable.hidden;
        const auto preview_record = dir / "display.session";
        auto preview = SessionArchive::save(q, {}, preview_record, true).get();
        require(preview.error.empty() && SessionArchive::finish(q, preview) &&
                    Project::open(dir / leaf).light_display() == view_change &&
                    SessionArchive::read(preview_record).project.light_display() == view_change,
                "session-only settings leaked into a file save or hid a separate light-table edit");
        q.light_display() = durable;
        q.preview_light_display(durable);
        q.activate(first.id);
        require(q.references().size() == 1 && q.references()[0].id == second.id,
                "local reference leaked to another drawing");
        q.activate(lookup(q, name));
        q.set_reference_visible(second.id, false, ReferenceScope::Shared);
        q.light_display().hidden = true;
        const auto record = dir / "light.session";
        auto job = SessionArchive::save(q, {}, record, true);
        q.light_display().onion = true;
        auto r = job.get();
        require(r.error.empty() && !SessionArchive::finish(q, r) && q.light_modified(),
                "later view change lost during save");
        auto old = Project::open(dir / leaf);
        require(old.light_display().hidden && !old.light_display().onion &&
                    !old.references(ReferenceScope::Shared)[0].visible,
                "light-only writeback omitted");
        auto final = SessionArchive::save(q, {}, record, true).get();
        require(final.error.empty() && SessionArchive::finish(q, final) && !q.light_modified(),
                "second light checkpoint");
        auto restored = SessionArchive::read(record);
        require(restored.project.light_display() == q.light_display() &&
                    restored.project.references().size() == q.references().size(),
                "session view did not restore");
        if (!q.packed()) {
            auto concurrent = Project::open(dir / leaf);
            q.light_display().show_all = false;
            q.save_mappings();
            concurrent.light_display().steps = {1, 4};
            refused([&] { concurrent.save_mappings(); }, "another editor's reference metadata was overwritten");
            require(!Project::open(dir / leaf).light_display().show_all, "concurrent save lost flip preference");
        }
    }
}
void packaged(const fs::path& session, const fs::path& dir) {
    const auto file = dir / path_of("星図·09.star");
    auto p = create();
    auto root = p.publish_cut(file, bank, true).get();
    p.finish_cut(std::move(root));
    auto source = fs::canonical(file);
    require(p.packed() && p.source_path() == source && p.sheet_path().filename() == path_of("星図·09.sxf"),
            "package association");
    auto zip = read_file(file);
    require(zip.size() > 4 && zip[0] == 'P' && zip[1] == 'K' && zip[2] == 3 && zip[3] == 4, "not a ZIP");
    draw(p, 21);
    mark(p, 14);
    auto first = SessionArchive::save(p, {}, session, true);
    draw(p, 34);
    auto r = first.get();
    require(r.published && r.package && r.error.empty() && !SessionArchive::finish(p, r) && p.modified(),
            "archive save ignored a newer stroke");
    auto previous = Project::open(file);
    require(count(previous.active()) == 1 && count(p.active()) == 2 &&
                previous.sheet()->data().derived_layers[0].cells[14].marker == 8,
            "wrong archived revision");
    auto c = SessionArchive::save(p, {}, session, true).get();
    require(c.error.empty() && c.published && SessionArchive::finish(p, c) && !p.modified(), "second ZIP autosave");
    auto opened = SessionArchive::read(session);
    require(!opened.external_change && !opened.recovered && opened.project.packed() &&
                opened.project.root() != p.root() && count(opened.project.active()) == 2,
            "session pointed into stale extraction");
    p.active().document->undo();
    require(count(p.active()) == 1, "saved packaged drawing lost undo");
    auto local = SessionArchive::save(p, {}, session, false).get();
    require(local.recovered && SessionArchive::finish(p, local) && p.modified(), "local-only package recovery");
    auto unsaved = SessionArchive::read(session);
    require(unsaved.recovered && count(unsaved.project.active()) == 1 && count(Project::open(file).active()) == 2,
            "package recovery overwrote original");
    draw(opened.project, 39);
    opened.project.save(opened.project.active_id(), opened.project.active().document->path);
    require(count(Project::open(file).active()) == 3, "per-cel save omitted package publication");
    auto external = read_file(file);
    auto clash = SessionArchive::save(p, {}, session, true).get();
    require(clash.published && !clash.error.empty() && clash.recovered && read_file(file) == external,
            "concurrent archive writer overwrote external edits");
    auto rescue = SessionArchive::read(session);
    require(rescue.external_change && rescue.recovered && count(rescue.project.drawing(rescue.active)) == 1,
            "missing local changes after ZIP conflict");
    require(rescue.project.requires_package_copy(), "recovered package can overwrite a competing edit");
    auto q = Project::open(file);
    auto cel = q.active().document->path;
    auto sheet = q.sheet_path();
    q.save(q.active_id(), dir / "copy.dga");
    q.save_sheet(dir / "copy.sxf");
    require(q.active().document->path == cel && q.sheet_path() == sheet, "detached export changed the live package");
    auto new_id = q.add_drawing(bank, 0, 8, "9", true);
    q.activate(new_id);
    draw(q, 48);
    auto save = SessionArchive::save(q, {}, session, true).get();
    require(save.error.empty() && SessionArchive::finish(q, save), "new member writeback");
    auto after = SessionArchive::read(session);
    require(after.project.drawings().size() == 4 && after.project.resolve(bank, 0, 8) == after.active &&
                count(after.project.drawing(after.active)) == 1,
            "added file or timing omitted");
    SessionHistory history;
    auto old_path = q.active().document->path;
    auto live_document = q.active().document;
    auto fresh = Project::open(file);
    history.replace(q, fresh);
    auto where = std::ranges::find_if(fresh.drawings(), [&](auto& d) { return d.document == live_document; });
    require(where != fresh.drawings().end() && live_document->path != old_path && live_document->can_undo(),
            "reopening the same ZIP did not reattach live undo history");
    q = std::move(fresh);
    auto delivery = dir / "packed-export";
    (void)q.publish_cut(delivery, bank).get();
    require(fs::is_regular_file(delivery / "packed-export.xdts") && Project::open(delivery).drawings().size() == 4,
            "native delivery from packaged source");
}
}  // namespace
int main() {
    try {
        Temporary tmp;
        const auto file = tmp.path / "last.msgpack", root = tmp.path / "named";
        mount_policy(tmp.path);
        project_clock(tmp.path);
        project_paper(tmp.path);
        project_lights(tmp.path);
        packaged(file, tmp.path);
        closed_documents(tmp.path / "release-unused");
        recovery(file);
        edits(file, root);
        competing_edit(file, root);
        std::cout << "Session recovery, async writeback, independent history and conflicts passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
