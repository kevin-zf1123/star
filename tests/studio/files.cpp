#include "../project/files.hpp"
#include "../project/file_rename.hpp"
#include "../project/local_files.hpp"
#include "../media/image.hpp"
#include "retas/cel_folder.hpp"
#include "retas/brush/archive.hpp"
#include "retas/studio/session.hpp"
#include "retas/studio/motion.hpp"
#include "retas/png.hpp"
#include "retas/tga.hpp"
#include "retas/vector_color_metadata.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto bank = ScoreBank::Derived;
using Choice = ProjectFiles::Choice;
using Change = ProjectFiles::Change;
using Receipt = ProjectFiles::Receipt;
Receipt change(Project& p, Change what) {
    auto r = ProjectFiles::write(p, what).get();
    if (!r.conflict)
        ProjectFiles::finish(p, r);
    return r;
}
void empty_cuts(const fs::path& root) {
    CutSpec spec;
    spec.frames = 72;
    spec.tracks = 7;
    spec.drawings = 0;
    spec.width = 234;
    spec.height = 290;
    spec.dpi = 200;
    spec.hold = 3;
    auto check = [&](const Project& cut) {
        require(cut.sheet() && cut.timeline_tracks() == 7 && cut.frame_count() == 72 && !cut.active_id() &&
                    cut.drawings().empty() && cut.exposure_report().missing.empty(),
                "a zero-cel cut lost its timeline or acquired artwork");
        auto* base = cut.drawing_base();
        require(base && base->width() == 234 && base->height() == 290 && base->dpi == 200,
                "empty cut lost the requested paper size or resolution");
        for (auto side : {bank, ScoreBank::Primary})
            for (const auto& track : layers(cut.sheet()->data(), side))
                for (const auto& cell : track.cells)
                    require(!(cell.marker & 1), "an empty track contains a drawing designation");
    };
    for (const auto* name : {"empty-cut", "empty.star", "empty.zip", "empty.clip"}) {
        const auto path = root / name;
        const bool clip = path.extension() == ".clip";
        auto cut = Project::create_cut(spec);
        check(cut);
        cut.finish_cut((clip ? cut.publish_clip(path, bank, true) : cut.publish_cut(path, bank, true)).get());
        check(cut);
        auto opened = Project::open(path);
        check(opened);
        const auto id = opened.add_drawing(bank, 6, 12, "7", true);
        const auto& image = opened.drawing(id).document->data;
        require(image.dga && image.base.width() == 234 && image.base.height() == 290 && image.base.dpi == 200 &&
                    opened.resolve(bank, 6, 12) == id && !opened.resolve(bank, 6, 11) && !opened.resolve(bank, 0, 0),
                "first drawing on an empty track used the wrong paper or timing");
        if (clip)
            opened.finish_cut(opened.publish_clip(path, bank, true).get());
        else if (opened.packed())
            opened.finish_cut(opened.publish_cut(path, bank, true).get());
        else {
            opened.save(id, opened.root() / "Inbetween/G/G7.dga");
            opened.save_sheet(opened.sheet_path());
        }
        auto saved = Project::open(path);
        require(saved.drawings().size() == 1 && saved.seek(bank, 6, 12) && saved.active().number == "7" &&
                    !saved.resolve(bank, 6, 11) && !saved.resolve(bank, 0, 0),
                "first drawing or its exposure did not persist");
    }
    spec.drawings = -1;
    refused([&] { (void)Project::create_cut(spec); }, "accepted a negative drawing count");
}
void local_files(const fs::path& root) {
    using Action = ProjectFiles::Action;
    const auto a = root / "left", b = root / "right";
    fs::create_directories(a / "cut");
    fs::create_directories(b);
    auto empty = Project::open(b, OpenOptions{.allow_empty_folder = true});
    require(empty.can_add_timeline() && !empty.active_id() && !empty.sheet() && fs::is_empty(b),
            "opening an empty project created a file or required an existing drawing");
    empty.add_timeline("Timing", 60, 24, false, bank);
    require(empty.sheet() && empty.first_sheet_pending(), "first timing page in a blank folder");
    empty.finish_cut(empty.publish_cut(b, bank, true).get());
    auto from_disk = Project::open(b);
    require(from_disk.timeline_count() == 1 && from_disk.frame_count() == 60 && !from_disk.active_id(),
            "a new Xsheet did not persist in a previously empty directory");
    write_file_atomic(a / "C_0001.txt", ascii("one"));
    write_file_atomic(a / "C_0002.txt", ascii("two"));
    write_file_atomic(a / "cut/line.sxf", ascii("timing"));
    auto rows = LocalFiles::list(a).get();
    require(rows.size() == 3 && rows[0].folder, "native folder scan");
    RenameRules rules;
    rules.numbers = RenameRules::Numbers::Offset;
    rules.start = "1";
    auto shift = preview_rename(rows, {"C_0001.txt", "C_0002.txt"}, rules, true).request(a);
    auto moved = LocalFiles::write(shift, {}, true).get();
    require(read_file(a / "C_0002.txt") == ascii("one") && read_file(a / "C_0003.txt") == ascii("two"),
            "overlapping batch rename lost a file");
    LocalFiles::replay(*moved.local_history, {});
    require(read_file(a / "C_0001.txt") == ascii("one") && read_file(a / "C_0002.txt") == ascii("two"),
            "overlapping batch undo");
    write_file_atomic(a / "C_0003.txt", ascii("later"));
    refused([&] { LocalFiles::replay(*moved.local_history, {}); }, "redo overwrote another writer");
    require(read_file(a / "C_0001.txt") == ascii("one") && read_file(a / "C_0002.txt") == ascii("two") &&
                read_file(a / "C_0003.txt") == ascii("later"),
            "redo failed to roll back the first move");
    Change c;
    c.action = Action::Copy;
    c.directory = b;
    c.items.push_back({a / "cut", {}, rows.front()});
    auto copy = LocalFiles::write(c, {}, true).get();
    require(read_file(b / "cut/line.sxf") == ascii("timing"), "directory copied without its sheet");
    LocalFiles::replay(*copy.local_history, {});
    require(!fs::exists(b / "cut") && fs::exists(a / "cut/line.sxf"), "copy undo removed the original");
    LocalFiles::replay(*copy.local_history, {});
    write_file_atomic(b / "cut/new", ascii("new"));
    refused([&] { LocalFiles::replay(*copy.local_history, {}); }, "copy undo discarded a later file");
    auto conflict = LocalFiles::write(c, {}, false).get();
    require(conflict.conflict && !conflict.conflict->replaceable, "silent external overwrite");
    c.choice = Choice::KeepBoth;
    auto extra = LocalFiles::write(c, {}, false).get();
    require(extra.relative == b / "cut (2)" && read_file(b / "cut/new") == ascii("new"), "keep both");
    c.action = Action::Move;
    refused([&] { (void)LocalFiles::write(c, {a / "cut/line.sxf"}, true).get(); }, "moved an open cut's parent");
    auto transfer = LocalFiles::write(c, {}, true).get();
    require(transfer.relative == b / "cut (3)" && !fs::exists(a / "cut"), "external folder move");
    LocalFiles::replay(*transfer.local_history, {});
    c.action = Action::Trash;
    c.directory.clear();
    c.item = a / "cut";
    auto removed = LocalFiles::write(c, {}, true).get();
    require(!fs::exists(a / "cut"), "external trash");
    LocalFiles::replay(*removed.local_history, {});
    require(read_file(a / "cut/line.sxf") == ascii("timing"), "restore from session trash");
    LocalFiles::replay(*removed.local_history, {});
    Change create;
    create.directory = a;
    create.folder = "Box";
    auto box = LocalFiles::write(create, {}, true).get();
    auto add = Change{};
    add.directory = a / "Box";
    add.source = a / "C_0001.txt";
    auto inside = LocalFiles::write(add, {}, true).get();
    LocalFiles::replay(*inside.local_history, {});
    LocalFiles::replay(*box.local_history, {});
    require(!fs::exists(a / "Box"), "undo create folder");
    LocalFiles::replay(*box.local_history, {});
    require(fs::is_directory(a / "Box"), "redo create folder");
    LocalFiles::replay(*inside.local_history, {});
    require(read_file(a / "Box/C_0001.txt") == ascii("one"), "redo file in a restored parent");
    create.folder = "../bad";
    refused([&] { (void)LocalFiles::write(create, {}, false).get(); }, "traversal through a folder name");
    create.folder = "unwanted";
    create.directory = root / "left" / ".." / "right";
    refused([&] { (void)LocalFiles::write(create, {}, false).get(); }, "noncanonical folder request");
    write_file_atomic(a / "C_0001.txt", ascii("user edited it"));
    refused([&] { (void)LocalFiles::write(shift, {}, true).get(); }, "renamed a replaced entry");
    Change trash;
    trash.action = Action::Trash;
    trash.item = a / "Box/C_0001.txt";
    trash.items.push_back({trash.item, {}, LocalFiles::list(a / "Box").get().at(0)});
    auto recovery = LocalFiles::write(trash, {}, false).get().recovery;
    require(recovery.parent_path().parent_path() == a / "Box/.STAR-Trash" && read_file(recovery) == ascii("one"),
            "missing system trash discarded the only recoverable item");
}
void disconnect(const fs::path& dest) {
    using Action = ProjectFiles::Action;
    CutSpec spec;
    spec.tracks = 2;
    spec.frames = 24;
    spec.drawings = 3;
    spec.hold = 2;
    spec.width = 84;
    spec.height = 64;
    auto p = Project::create_cut(spec);
    const auto one = *p.resolve(bank, 0, 0), two = *p.resolve(bank, 0, 2);
    const auto primary = ScoreBank::Primary;
    set_exposure(*p.sheet(), bank, 0, 8, {Mark::Drawing, "1"}, p.encoding());
    set_exposure(*p.sheet(), bank, 0, 10, {Mark::Drawing, "0001"}, p.encoding());
    p.mark_blank(bank, 0, 12);
    require(p.place_exposure(primary, 1, 3, one, "K") && p.place_exposure(primary, 0, 3, two, "2X"),
            "cross-bank fixture");
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto sheet = read_file(p.sheet_path());
    const fs::path a = "Inbetween/A", first = a / "A1.dga";
    const auto art = read_file(p.root() / first);
    const auto index = read_file(p.root() / a / "cfinfo.cf6");
    const auto original = p.drawing(one).document;
    auto unlink = [&](const fs::path& what) {
        Change item;
        item.action = Action::Unlink;
        item.item = what;
        item.links = ProjectFiles::sheet_links(p, what);
        return item;
    };
    auto request = unlink(first);
    require(request.links->films == 1 && request.links->numbers.size() == 3 && request.links->exposures == 4,
            "missing repeated exposure, number alias or manual link");
    p.lock_track(primary, 1, true);
    refused([&] { change(p, request); }, "partial unlink of a locked number group");
    require(p.resolve(bank, 0, 0) == one && p.resolve(primary, 1, 3) == one, "locked group changed");
    p.lock_track(primary, 1, false);
    refused([&] { change(p, request); }, "stale unlink approval accepted");
    auto rev = p.mapping_revision();
    change(p, unlink(first));
    require(p.mapping_revision() > rev && !p.resolve(bank, 0, 0) && !p.resolve(bank, 0, 1) && !p.resolve(bank, 0, 9) &&
                !p.resolve(bank, 0, 11) && !p.resolve(primary, 1, 5) && p.unlinked(bank, 0, 0) &&
                !p.manual_mapping(primary, 1, 3) && p.resolve(primary, 0, 4) == two && p.resolve(bank, 0, 2) == two,
            "unlink affected another film or retained a held link");
    require(held_label(p.sheet()->data(), bank, 0, 1, p.encoding()) == "1" &&
                held_label(p.sheet()->data(), bank, 0, 11, p.encoding()) == "0001" &&
                held_label(p.sheet()->data(), primary, 1, 5, p.encoding()) == "K" && !p.sheet()->modified() &&
                read_file(p.sheet_path()) == sheet && p.drawing(one).document == original &&
                p.drawing(one).number == "1" && read_file(p.root() / first) == art &&
                read_file(p.root() / a / "cfinfo.cf6") == index,
            "unlink altered native data or replaced the drawing");
    auto verify = [&](const Project& q) {
        require(!q.resolve(bank, 0, 0) && !q.resolve(bank, 0, 9) && !q.resolve(bank, 0, 10) &&
                    !q.resolve(primary, 1, 6) && q.resolve(bank, 0, 3) &&
                    q.resolve(primary, 0, 3) == q.resolve(bank, 0, 3) && q.unlinked(bank, 0, 11) &&
                    q.drawings().size() == 3,
                "reopening reconnected the disabled number");
    };
    verify(Project::open(dest));
    const MotionTrack row[]{{bank, 0}};
    for (auto mode : {MotionSource::Authored, MotionSource::Display}) {
        auto clip = MotionPlan::capture(p, row, 0, 4, false, mode).result;
        const auto& missing = clip.unique.at(clip.frames[1]);
        require(missing.missing && missing.drawings.empty() &&
                    clip.unique.at(clip.frames[2]).drawings == std::vector<DrawingId>{two},
                "an unlinked held frame still rendered its old drawing");
    }
    const auto session = dest.parent_path() / ("recover-" + utf8(dest.filename()) + ".msgpack");
    auto save = SessionArchive::save(p, {}, session, false).get();
    require(save.error.empty(), "disconnected sheet recovery failed");
    verify(SessionArchive::read(session).project);
    const auto copy = dest.parent_path() / ("copy-" + utf8(dest.filename()) + ".star");
    const auto exported = p.publish_cut(copy, bank).get();
    require(exported.drawing_count == 3, "export dropped a disconnected drawing");
    verify(Project::open(copy));
    require(p.place_exposure(bank, 0, 1, one) && p.resolve(bank, 0, 0) == one && p.resolve(bank, 0, 8) == one &&
                !p.resolve(bank, 0, 10) && !(p.sheet()->data().derived_layers[0].cells[1].marker & 1),
            "explicit relink split a hold or affected an unrelated number");
    require(p.replay_timing(false) && p.unlinked(bank, 0, 8) && !p.resolve(bank, 0, 8) && p.replay_timing(true) &&
                p.resolve(bank, 0, 8) == one,
            "relink history lost the disabled state");
    p.map_exposure(bank, 0, 10, one);
    require(p.resolve(bank, 0, 11) == one && !p.unlinked(bank, 0, 10), "manual relink was ignored");
    auto all = unlink(a);
    require(all.links->films == 3 && all.links->exposures == 6, "folder did not collect descendants");
    change(p, all);
    auto q = Project::open(dest);
    require(!q.resolve(bank, 0, 2) && !q.resolve(primary, 0, 3) && q.drawings().size() == 3 &&
                read_file(q.sheet_path()) == sheet,
            "folder unlink changed timing or failed to persist");
    require(!p.seek_display(bank, 0, 0), "disconnected film still on the canvas");
    Change move;
    move.action = Action::Move;
    move.item = first;
    move.directory = "Layout";
    change(p, move);
    require(!p.resolve(bank, 0, 0) && fs::exists(p.root() / "Layout/A1.dga"),
            "a retired manual link blocked a later move");
    Change trash;
    trash.action = Action::Trash;
    trash.item = "Layout/A1.dga";
    auto removed = change(p, trash);
    require(read_file(removed.recovery) == art && !p.resolve(bank, 0, 0) && p.drawings().size() == 2 &&
                p.active_id() != one,
            "an unlinked, hidden film could not be removed safely");
    auto disk = Project::open(dest);
    require(disk.drawings().size() == 2 && !disk.resolve(bank, 0, 0) && disk.unlinked(bank, 0, 0) &&
                read_file(disk.sheet_path()) == sheet,
            "removal changed the sheet or resurrected an old link");
}
void unlink_conflict(const fs::path& dest) {
    CutSpec spec;
    spec.width = 80;
    spec.height = 60;
    auto p = Project::create_cut(spec);
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto original = p.resolve(bank, 0, 0);
    Change request;
    request.item = "Inbetween/A/A1.dga";
    request.action = ProjectFiles::Action::Unlink;
    request.links = ProjectFiles::sheet_links(p, request.item);
    require(!request.links->numbers.empty(), "conflict fixture lacks a link");
    auto target = p.packed() ? dest : p.sheet_path();
    if (!p.packed())
        target += ".retas.msgpack";
    auto edited = read_file(target);
    edited.push_back(0);
    write_file_atomic(target, edited);
    refused([&] { change(p, request); }, "unlink overwrote a concurrent project edit");
    require(read_file(target) == edited && p.resolve(bank, 0, 0) == original && !p.unlinked(bank, 0, 0),
            "failed unlink left a partial disk or live change");
}
void organize(const fs::path& base, const fs::path& dest) {
    using Action = ProjectFiles::Action;
    CutSpec spec;
    spec.frames = 16;
    spec.drawings = 2;
    spec.width = 80;
    spec.height = 60;
    auto p = Project::create_cut(spec);
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto root = p.root();
    const auto timing = encode_score(p.sheet()->data());
    const auto first = p.active_id();
    auto make_folder = [&](const fs::path& path) {
        Change c;
        c.folder = utf8(path.filename());
        c.directory = path.parent_path();
        change(p, c);
    };
    auto put = [&](const fs::path& path, const fs::path& parent) {
        Change c;
        c.directory = parent;
        c.source = base / "source" / path;
        return change(p, c);
    };
    auto edit = [&](const fs::path& path, Action action, const fs::path& parent = {}) {
        Change c;
        c.item = path;
        c.directory = parent;
        c.action = action;
        return change(p, c);
    };
    const auto child = path_of("子目录");
    const auto nested = "Ref" / child;
    make_folder("Ref");
    make_folder(nested);
    make_folder("Ref/empty");
    make_folder("Ref2");
    make_folder("Other");
    put("notes.txt", nested);
    put("notes.txt", "Ref2");
    put("_sheet01.tga", {});
    require(p.sheet_images().size() == 1, "test page missing");
    refused([&] { edit("Ref", Action::Move, nested); }, "moved a folder into its own child");
    refused([&] { edit("../source", Action::Trash); }, "deleted above project root");
    refused([&] { edit(root / "Ref", Action::Trash); }, "accepted absolute path");
    refused([&] { edit("Ref", Action::Move, "../source"); }, "moved outside project");
    refused([&] { edit(p.sheet_path().filename(), Action::Trash); }, "removed current sheet");
    refused([&] { edit("Inbetween/A/A1.dga", Action::Trash); }, "removed exposed drawing");
    refused([&] { edit("Inbetween", Action::Trash); }, "removed exposed films recursively");
    refused([&] { edit(nested / "notes.txt", Action::Move, "Ref2"); }, "overwrote a destination");
    require(fs::is_regular_file(root / nested / "notes.txt") && read_file(root / "Ref2/notes.txt") == ascii("original"),
            "refusal lost a file");
    edit("_sheet01.tga", Action::Move, nested);
    require(p.sheet_images().size() == 1 && p.image_files().size() == 1 &&
                p.image_files()[0] == root / nested / "_sheet01.tga" && p.sheet_images()[0].file == p.image_files()[0],
            "index did not follow a loose picture");
    edit("Ref", Action::Move, "Other");
    require(!fs::exists(root / "Ref") && fs::is_directory(root / "Other/Ref/empty") &&
                p.image_files()[0] == root / "Other" / nested / "_sheet01.tga" && fs::exists(root / "Ref2/notes.txt"),
            "recursive move lost a child or confused a shared prefix");
    auto moved = Project::open(dest);
    require(!fs::exists(moved.root() / "Ref") && fs::is_directory(moved.root() / "Other/Ref/empty") &&
                fs::exists(moved.root() / "Other" / nested / "notes.txt") &&
                fs::exists(moved.root() / "Ref2/notes.txt"),
            "archive did not preserve folder relocation");
    auto removed = edit("Other/Ref", Action::Trash);
    require(!fs::exists(root / "Other/Ref") && read_file(removed.recovery / child / "notes.txt") == ascii("original") &&
                p.image_files().empty() && fs::exists(root / "Ref2/notes.txt"),
            "deleted directory not recoverable");
    auto file = edit("Ref2/notes.txt", Action::Trash);
    require(!fs::exists(root / "Ref2/notes.txt") && read_file(file.recovery) == ascii("original"),
            "file not recoverable");
    // Keep the same document while moving an unexposed registered drawing.
    const fs::path key = "Key Animation/A", layer = "Inbetween/A";
    auto pic = put("1.png", key);
    const auto with_ink = base / "source" / "A1.dga";
    auto raw = Project::open(with_ink);
    const auto ink = brush::encode_ink(raw.active().document->data, true);
    write_file_atomic(brush::ink_path(with_ink), ink);
    auto art = put("A1.dga", key);
    fs::remove(brush::ink_path(with_ink));
    auto id = art.added->id;
    auto original = p.drawing(id).document;
    require(p.drawing(id).registration == 1, "second registration did not follow the first");
    edit(key / "1.png", Action::Move, layer);
    require(p.drawing(pic.added->id).document->path == root / layer / "1.png" &&
                p.drawing(pic.added->id).bank == bank && p.drawing(pic.added->id).registration == 2 &&
                p.drawing(id).registration == 0 && p.drawing(id).document == original && p.resolve(bank, 0, 0) == first,
            "CF06 move did not repair slots, name collision or document identity");
    edit(key / "A1.dga", Action::Move, "Other");
    require(p.drawing(id).document == original && original->path == root / "Other/A1.dga" &&
                !fs::exists(brush::ink_path(root / key / "A1.dga")) &&
                read_file(brush::ink_path(original->path)) == ink && p.drawing(id).track == "Other" &&
                !p.drawing(id).bank,
            "DGA move replaced a document or kept a stale path");
    auto reopen = Project::open(dest);
    require(reopen.drawings().size() == 4 && fs::exists(reopen.root() / "Other/A1.dga") &&
                !fs::exists(reopen.root() / "Other/Ref") && fs::is_directory(reopen.root() / "Ref2") &&
                !fs::exists(reopen.root() / "Ref2/notes.txt") && encode_score(reopen.sheet()->data()) == timing,
            "reopen lost catalog or revived the removed subtree");
    edit(layer / "1.png", Action::Trash);
    auto trash = edit("Other", Action::Trash);
    require(read_file(brush::ink_path(trash.recovery / "A1.dga")) == ink, "folder removal orphaned the ink sidecar");
    require(p.drawings().size() == 2 && p.image_files().empty() && p.active_id() == first &&
                decode_cel_folder_metadata(read_file(root / layer / "cfinfo.cf6")).records.size() == 2 &&
                encode_score(p.sheet()->data()) == timing,
            "retired files left stale registrations or changed timing");
    auto last = Project::open(dest);
    require(last.drawings().size() == 2, "deleted film was rediscovered");
    require(!fs::exists(last.root() / "Other"), "deleted folder was recreated");
    require(last.image_files().size() == 2 &&
                std::ranges::all_of(last.image_files(),
                                    [&](const auto& item) {
                                        return item.parent_path() == last.root() / layer && item.extension() == ".dga";
                                    }),
            "deleted image was rediscovered");
    require(encode_score(last.sheet()->data()) == timing && last.resolve(bank, 0, 0),
            "deletion changed persisted timing");
    make_folder("Loose");
    put("1.png", "Loose");
    edit("Loose", Action::Move, "Key Animation");
    require(p.drawings().size() == 3 && p.drawings().back().track == "Loose" &&
                p.drawings().back().bank == ScoreBank::Primary,
            "entering a film bank did not discover a loose picture");
    const auto picture = p.drawings().back().id;
    edit("Key Animation/Loose", Action::Move, "Ref2");
    require(p.drawing(picture).registration && !p.drawing(picture).bank &&
                p.drawing(picture).document->path == root / "Ref2/Loose/1.png",
            "moving out of a bank lost the image");
    auto again = Project::open(dest);
    require(again.drawings().size() == 3 && std::ranges::any_of(again.drawings(),
                                                                [&](const auto& d) {
                                                                    return d.reference_only &&
                                                                           d.document->path ==
                                                                               again.root() / "Ref2/Loose/1.png";
                                                                }),
            "a loose film was lost on reopen");
    edit("Ref2/Loose", Action::Trash);
    auto guest = put("1.png", key);
    require(guest.added && guest.added->number == "1", "expected a key cel with the same number as A1");
    refused([&] { edit(key, Action::Move, "Ref2"); }, "folder move shadowed the A1 exposure in the other bank");
    edit(key / "1.png", Action::Move, {});
    require(p.resolve(bank, 0, 0) == first && p.drawing(guest.added->id).number != "1" &&
                p.drawing(guest.added->id).number != "2",
            "root registration shadowed an existing animation cel");
    auto moved_to_root = Project::open(dest);
    auto active = moved_to_root.resolve(bank, 0, 0);
    require(active && moved_to_root.drawing(*active).name == "A1.dga", "root move redirected the saved exposure");
    edit("1.png", Action::Trash);
    if (!p.packed()) {
        put("notes.txt", "Ref2");
        Change stale;
        stale.action = Action::Trash;
        stale.item = "Ref2/notes.txt";
        stale.expected = ProjectFiles::list(p, "Ref2").get().front();
        write_file_atomic(root / stale.item, ascii("updated while the dialog was open"));
        refused([&] { change(p, stale); }, "removed a changed file");
        std::error_code ec;
        fs::create_directory_symlink(base / "source", root / "Ref2/Link", ec);
        if (!ec) {
            refused([&] { edit("Ref2", Action::Trash); }, "removed a directory with a symlink");
            refused([&] { edit("Ref2/Link/notes.txt", Action::Trash); }, "followed a directory link");
            require(read_file(base / "source/notes.txt") == ascii("original"), "changed link target");
        }
    } else {
        auto prior = read_file(dest);
        auto external = prior;
        external.push_back(0);
        write_file_atomic(dest, external);
        refused([&] { edit("Ref2", Action::Trash); }, "overwrote externally modified archive");
        require(read_file(dest) == external && fs::is_directory(root / "Ref2"),
                "failed publish damaged the working tree");
    }
}
void move_linked_media(const fs::path& dest) {
    CutSpec spec;
    spec.width = 104;
    spec.height = 80;
    auto p = Project::create_cut(spec);
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    auto before = p.root() / "Footage", after = p.root() / "Refs";
    fs::create_directory(before);
    write_file_atomic(before / "take.mov", ascii("video"));
    write_file_atomic(before / "voice.wav", ascii("audio"));
    MediaClip video;
    video.file = before / "take.mov";
    video.info = {3., 64, 48, true};
    video.start = 3;
    auto clip = p.media().add(video);
    MediaClip sound;
    sound.file = before / "voice.wav";
    sound.name = "Dialogue";
    sound.info = {5., 0, 0, true};
    sound.timeline = 1;
    p.media().add(sound);
    p.media().finish(p.media().save(p.sheet_path()));
    auto current = *p.media().find(clip);
    current.start = 7;
    p.media().update(current);
    const auto revision = p.media().revision();
    Change move;
    move.action = ProjectFiles::Action::Rename;
    move.items.push_back({"Footage", "Refs"});
    change(p, move);
    require(p.media().revision() != revision && p.media().modified() &&
                p.media().find(clip)->file == after / "take.mov" && p.media().find(clip)->start == 7 &&
                p.media().all_tracks()[1].file == after / "voice.wav",
            "open media or the inactive sheet still points at the former folder");
    auto disk = MediaTimeline::read(p.sheet_path());
    require(disk.find(clip) && disk.find(clip)->file == after / "take.mov" && disk.find(clip)->start == 3 &&
                disk.all_tracks()[1].name == "Dialogue" && disk.all_tracks()[1].file == after / "voice.wav",
            "relocation lost a saved media link, title or trim");
    Change rename;
    rename.action = ProjectFiles::Action::Rename;
    rename.directory = "Refs";
    rename.items.push_back({"Refs/take.mov", "Refs/new.mov"});
    change(p, rename);
    require(p.media().find(clip)->file == after / "new.mov" && p.media().find(clip)->name == "new.mov",
            "active clip name did not follow its source");
    p.media().finish(p.media().save(p.sheet_path()));
    auto reopened = Project::open(dest);
    require(reopened.media().find(clip) && reopened.media().find(clip)->start == 7 &&
                read_file(reopened.media().find(clip)->file) == ascii("video"),
            "media save reverted a moved link");
    auto manifest = p.sheet_path();
    manifest += ".media.msgpack";
    write_file_atomic(manifest, ascii("changed externally"));
    rename.items = {{"Refs/new.mov", "Refs/conflict.mov"}};
    refused([&] { change(p, rename); }, "overwrote an externally changed manifest");
    require(fs::exists(after / "new.mov") && !fs::exists(after / "conflict.mov") &&
                p.media().find(clip)->file == after / "new.mov" && read_file(manifest) == ascii("changed externally"),
            "failed media move changed live or stored files");
}
void move_assigned_folders(const fs::path& dest) {
    CutSpec spec;
    spec.width = 104;
    spec.height = 80;
    spec.frames = 10;
    spec.tracks = 2;
    spec.drawings = 2;
    spec.hold = 3;
    auto p = Project::create_cut(spec);
    const auto key = ScoreBank::Primary;
    const FilmTrack src{key, "B"}, dst{bank, "A"};
    const FilmTrack moved{key, "Checks"}, renamed{bank, "Cover"};
    p.add_drawing(key, 1, 0, "2", true);
    p.add_drawing(key, 1, 4, "1", true);
    p.assign_track(src, TrackRole{FilmStage::Supervisor, dst});
    p.assign_track(dst, TrackRole{FilmStage::Cover});
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto original = read_file(p.sheet_path());
    p.assign_track(src, TrackRole{FilmStage::Chief, dst});
    auto rename = [&](const fs::path& parent, const std::string& from, const std::string& to) {
        Change operation;
        operation.action = ProjectFiles::Action::Rename;
        operation.directory = parent;
        operation.items.push_back({parent / from, parent / to});
        change(p, operation);
    };
    rename("Key Animation", "B", "Checks");
    rename("Inbetween", "A", "Cover");
    auto verify = [&](const Project& project, FilmStage stage) {
        require(project.film_track(key, 1) == moved && project.film_track(bank, 0) == renamed &&
                    project.track_roles().at(moved).target == renamed &&
                    project.track_roles().at(renamed).stage == FilmStage::Cover &&
                    read_file(project.sheet_path()) == original,
                "relocation rewrote the sheet or detached a track");
        for (auto i : {0u, 3u, 4u}) {
            const auto owner = *project.resolve(bank, 0, i), other = *project.resolve(key, 1, i);
            const auto refs = project.related_films(owner, i);
            require(refs.size() == 1 && refs[0] == std::pair{stage, other} &&
                        project.track_stage(project.drawing(other)) == stage &&
                        project.drawing(other).track == "Checks",
                    "renaming assigned folders lost a held exposure or saved a pending edit");
        }
    };
    verify(p, FilmStage::Chief);
    verify(Project::open(dest), FilmStage::Supervisor);
    if (p.packed())
        p.finish_cut(p.publish_cut(dest, bank, true).get());
    else
        p.save_mappings();
    verify(Project::open(dest), FilmStage::Chief);
    rename("Key Animation", "Checks", "B");
    rename("Inbetween", "Cover", "A");
    auto q = Project::open(dest);
    require(q.track_roles().at(src) == TrackRole{FilmStage::Chief, dst} &&
                q.track_roles().at(dst) == TrackRole{FilmStage::Cover},
            "restoring the folder names lost the assignment");
}
void history_files(const fs::path& base, const fs::path& dest) {
    using Action = ProjectFiles::Action;
    CutSpec spec;
    spec.width = 160;
    spec.height = 100;
    auto p = Project::create_cut(spec);
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto root = p.root();
    auto remember = [&](Change c) {
        c.history = ProjectFiles::start_history(p);
        require(!change(p, c).conflict, "unexpected conflict");
        ProjectFiles::seal_history(*c.history, p);
        return c.history;
    };
    auto replay = [&](auto& entry) { ProjectFiles::replay(*entry, p); };
    Change dir;
    dir.folder = "Ref";
    auto folder = remember(dir);
    replay(folder);
    require(!fs::exists(root / "Ref"), "undo folder creation");
    replay(folder);
    Change import;
    import.source = base / "source" / "notes.txt";
    import.directory = "Ref";
    auto file = remember(import);
    auto from = root / "Ref" / "notes.txt";
    require(read_file(from) == ascii("original"), "import before undo");
    replay(file);
    require(!fs::exists(from), "undo import");
    replay(file);
    Change copy;
    copy.action = Action::Copy;
    copy.item = "Ref/notes.txt";
    auto duplicate = remember(copy);
    require(fs::exists(root / "notes.txt"), "copy missing");
    replay(duplicate);
    require(!fs::exists(root / "notes.txt") && fs::exists(from), "undo copy removed source");
    replay(duplicate);
    Change rename;
    rename.action = Action::Rename;
    rename.items = {{"Ref/notes.txt", "Ref/changed.txt"}};
    rename.directory = "Ref";
    auto names = remember(rename);
    auto after = root / "Ref" / "changed.txt";
    replay(names);
    require(!fs::exists(after) && fs::exists(from), "undo rename");
    replay(names);
    require(!fs::exists(from) && read_file(after) == ascii("original"), "redo rename");
    Change erase;
    erase.action = Action::Trash;
    erase.item = "Ref";
    auto deleted = remember(erase);
    require(!fs::exists(after), "delete did not move folder to private trash");
    fs::create_directory(root / "Ref");
    write_file_atomic(from, ascii("different"));
    refused([&] { replay(deleted); }, "undo overwrote a new external file");
    require(read_file(from) == ascii("different"), "foreign file corrupted");
    fs::remove(from);
    fs::remove(root / "Ref");
    replay(deleted);
    require(read_file(after) == ascii("original"), "deleted directory did not return");
    replay(deleted);
    require(!fs::exists(after) && fs::exists(root / "notes.txt"), "redo delete modified sibling");
    replay(deleted);
    auto reopened = Project::open(dest);
    require(read_file(reopened.root() / "Ref" / "changed.txt") == ascii("original"), "restored package missing folder");
}
void move_open_film(const fs::path& dest) {
    using Action = ProjectFiles::Action;
    CutSpec spec;
    spec.width = 110;
    spec.height = 80;
    spec.frames = 24;
    spec.drawings = 3;
    spec.tracks = 2;
    spec.hold = 3;
    auto p = Project::create_cut(spec);
    const auto a = *p.resolve(bank, 0, 0), b = *p.resolve(bank, 0, 3);
    auto doc = p.drawing(a).document;
    p.activate(b);
    p.reference(std::span(&a, 1), ReferenceScope::Drawing);
    p.activate(a);
    p.reference(std::span(&b, 1), ReferenceScope::Shared);
    auto link = p.bind_film(b, a, FilmStage::Chief);
    auto reverse = p.bind_film(a, b, FilmStage::Supervisor);
    require(p.place_exposure(ScoreBank::Primary, 1, 9, a, "K"), "manual mapping");
    p.add_timeline("Second", 36, 30, true, bank);
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto root = p.root();
    const auto old_sheet = read_file(p.sheet_path());
    const auto old_image = read_file(doc->path);
    const auto lines = vector_line_plane_references(*doc->data.active_plane());
    const std::array<VectorBrushStrokeSample, 3> stroke{{{{3, 4}, .3}, {{20, 6}, .6}, {{56, 43}, .9}}};
    p.activate(a);
    require(p.stroke(p.key(a), {}, 0xffff000000000000ull, stroke) && doc->can_undo(), "unsaved ink");
    const auto generation = p.key(a);
    const auto drawing = fs::path("Inbetween/A/A1.dga");
    const auto target = fs::path("Key Animation/B");
    Change move;
    move.action = Action::Move;
    move.item = drawing;
    move.directory = target;
    move.history = ProjectFiles::start_history(p);
    change(p, move);
    ProjectFiles::seal_history(*move.history, p);
    ProjectFiles::replay(*move.history, p);
    require(p.current(generation) && doc->path == root / drawing && fs::exists(doc->path) && doc->modified() &&
                p.drawing(a).track == "A" && p.resolve(bank, 0, 0) == a,
            "undo lost live drawing, pending edits, path, track or exposure");
    ProjectFiles::replay(*move.history, p);
    require(p.active_id() == a && p.drawing(a).document == doc && p.current(generation) && doc->can_undo() &&
                doc->modified() && doc->path == root / target / "A1.dga" && !fs::exists(root / drawing) &&
                read_file(doc->path) == old_image && read_file(p.sheet_path()) == old_sheet,
            "moving an open drawing lost or prematurely saved working ink");
    auto check = [&](Project& q) {
        require(q.timeline_count() == 2, "missing sheets");
        for (auto i : {0u, 1u}) {
            q.select_timeline(i);
            auto first = q.resolve(bank, 0, 1), second = q.resolve(bank, 0, 3);
            require(first && second && first == q.resolve(ScoreBank::Primary, 1, 9) &&
                        q.drawing(*first).name == "A1.dga" && q.film_version(link) && q.film_version(reverse) &&
                        q.film_version(link)->image == *first && q.film_version(reverse)->owner == *first,
                    "moving the film changed its exposure, manual link or correction");
            q.activate(*second);
            auto local = q.references(ReferenceScope::Drawing);
            require(local.size() == 1 && local[0].id == *first, "moved reference lost from local table");
            q.activate(*first);
            require(q.references(ReferenceScope::Shared).front().id == *second, "shared table lost");
        }
    };
    check(p);
    auto disk = Project::open(dest);
    check(disk);
    Change rename;
    rename.action = Action::Rename;
    rename.directory = target.parent_path();
    rename.items.push_back({target, target.parent_path() / "Revised"});
    change(p, rename);
    const auto next = root / "Key Animation/Revised/A1.dga";
    require(doc->path == next && p.drawing(a).track == "Revised" && doc->modified(), "open folder rename");
    doc->undo();
    require(doc->can_redo() && vector_line_plane_references(*doc->data.active_plane()) == lines && doc->path == next,
            "undo lost the saved artwork or restored an obsolete path");
    doc->redo();
    require(doc->modified() && vector_line_plane_references(*doc->data.active_plane()).size() == lines.size() + 1,
            "redo did not restore the unsaved ink");
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    auto reopened = Project::open(dest);
    check(reopened);
    auto& saved = *reopened.drawing(*reopened.resolve(bank, 0, 0)).document;
    require(saved.path.parent_path().filename() == "Revised" && !fs::exists(reopened.root() / drawing) &&
                !fs::exists(reopened.root() / target / "A1.dga") &&
                vector_line_plane_references(*saved.data.active_plane()).size() == 1,
            "next save recreated the old location or omitted the stroke");
}
void batch_names() {
    std::vector<ProjectFiles::Entry> rows;
    std::set<fs::path> selected;
    auto padded = [](int n) { return std::to_string(10000 + n).substr(1); };
    for (int i = 1; i <= 96; ++i) {
        auto name = "C_" + padded(i) + ".dga";
        rows.push_back({name});
        selected.insert(name);
    }
    rows.push_back({"cfinfo.cf6"});
    selected.insert(rows.back().name);
    RenameRules rules;
    rules.match = "C_";
    rules.text = "Cr_";
    rules.numbers = RenameRules::Numbers::Offset;
    rules.start = "+4";
    auto plan = preview_rename(rows, selected, rules);
    require(plan.ready() && plan.changed == 96 && plan.protected_count == 1, "combined rename count");
    for (int i = 0; i < 96; ++i)
        require(plan.rows[i].name == "Cr_" + padded(i + 5) + ".dga", "lost index width or file extension");
    rules.text.clear();
    rules.match.clear();
    rules.lower = "0010";
    rules.upper = "0030";
    require(!preview_rename(rows, selected, rules).ready(), "overwriting an excluded number was allowed");
    rules.numbers = RenameRules::Numbers::Replace;
    rules.start = "142";
    rules.lower = "0072";
    rules.upper = "72";
    auto one = preview_rename(rows, selected, rules);
    require(one.ready() && one.changed == 1 && one.rows[71].name == "C_0142.dga", "selective numeric replacement");
    rules.mode = RenameRules::Mode::Format;
    rules.text = "图_";
    rules.start = "5";
    rules.step = "2";
    rules.digits = "4";
    auto titles = preview_rename(rows, selected, rules);
    require(titles.ready() && titles.rows.front().name == path_of("图_0005.dga") &&
                titles.rows.back().name == path_of("图_0195.dga"),
            "indexed format");
    rules.start = "9223372036854775806";
    require(!preview_rename(rows, selected, rules).ready(), "unchecked index addition");
    rules = {};
    rules.mode = RenameRules::Mode::Add;
    rules.before = true;
    rules.first_run = true;
    rules.text = "v2_";
    rules.numbers = RenameRules::Numbers::Offset;
    rules.start = "-2";
    rows = {{"c004-002.png"}, {"group.02", true}};
    auto added = preview_rename(rows, {"c004-002.png", "group.02"}, rules);
    require(added.ready() && added.rows[0].name == "v2_c002-002.png" && added.rows[1].name == "v2_group.00",
            "prefix or folder extension");
    rules.text = "../";
    require(!preview_rename(rows, {"c004-002.png"}, rules).ready(), "rename escaped parent");
}
void batch_files(const fs::path& base, const fs::path& dest) {
    using Action = ProjectFiles::Action;
    CutSpec spec;
    spec.frames = 24;
    spec.width = 80;
    spec.height = 60;
    spec.drawings = 3;
    spec.hold = 2;
    auto p = Project::create_cut(spec);
    const auto a = *p.resolve(bank, 0, 0), b = *p.resolve(bank, 0, 2);
    require(p.place_exposure(ScoreBank::Primary, 0, 3, a, "C3"), "cross-bank setup");
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const fs::path layer = "Inbetween/A";
    const auto root = p.root();
    auto old = p.drawing(a).document;
    const auto score = read_file(p.sheet_path());
    auto rename = [&](const fs::path& dir, std::vector<std::pair<fs::path, fs::path>> names) {
        Change r;
        r.action = Action::Rename;
        r.directory = dir;
        for (auto& [from, to] : names)
            r.items.push_back({dir / from, dir / to, {}});
        return r;
    };
    const auto swap = rename(layer, {{"A1.dga", "A2.dga"}, {"A2.dga", "A1.dga"}});
    change(p, swap);
    require(p.drawing(a).document == old && p.drawing(a).name == "A2.dga" && p.drawing(b).name == "A1.dga" &&
                p.resolve(bank, 0, 0) == a && p.resolve(ScoreBank::Primary, 0, 3) == a && p.drawing(a).number == "1",
            "rename swapped identities or sheet numbers");
    auto check = [&] {
        auto q = Project::open(dest);
        auto id = q.resolve(bank, 0, 0);
        require(id && q.drawing(*id).name == "A2.dga" && q.resolve(ScoreBank::Primary, 0, 3) == id &&
                    read_file(q.sheet_path()) == score,
                "rename broke persisted binding");
    };
    check();
    auto index = read_file(root / layer / "cfinfo.cf6");
    refused([&] { change(p, rename(layer, {{"A1.dga", "B1.dga"}, {"A2.dga", "A3.dga"}})); }, "partial collision");
    require(!fs::exists(root / layer / "B1.dga") && read_file(root / layer / "cfinfo.cf6") == index,
            "collision changed the catalog");
    for (auto name : {"One", "Two", "Target"}) {
        Change c;
        c.folder = name;
        change(p, c);
    }
    Change c;
    c.source = base / "source/notes.txt";
    c.directory = "One";
    change(p, c);
    c.source = base / "source/other/notes.txt";
    c.directory = "Two";
    change(p, c);
    c.source = base / "source/notes.txt";
    c.directory.clear();
    change(p, c);
    change(p, rename({}, {{"One", "Two"}, {"Two", "One"}}));
    require(read_file(root / "One/notes.txt") == ascii("changed") &&
                read_file(root / "Two/notes.txt") == ascii("original"),
            "folder cycle lost its contents");
    Change copy;
    copy.action = Action::Copy;
    copy.directory = "Target";
    copy.items = {{{"One"}}, {{"notes.txt"}}};
    change(p, copy);
    require(fs::exists(root / "notes.txt") && fs::exists(root / "One/notes.txt") &&
                read_file(root / "Target/One/notes.txt") == ascii("changed") &&
                read_file(root / "Target/notes.txt") == ascii("original"),
            "mixed copy removed or replaced originals");
    auto duplicate = change(p, copy);
    require(duplicate.items[0].to == "Target/One (2)" && duplicate.items[1].to == "Target/notes (2).txt",
            "copy collision");
    auto again = Project::open(dest);
    require(read_file(again.root() / "Target/One/notes.txt") == ascii("changed") &&
                fs::exists(again.root() / "Target/notes (2).txt"),
            "reopen batch copy");
    c = {};
    c.folder = "Other";
    change(p, c);
    copy.action = Action::Move;
    copy.directory = "Other";
    change(p, copy);
    require(!fs::exists(root / "notes.txt") && !fs::exists(root / "One") && fs::exists(root / "Other/One/notes.txt") &&
                fs::exists(root / "Other/notes.txt"),
            "mixed move");
    Change drop;
    drop.action = Action::Trash;
    drop.items = {{{"Other/One"}}, {{"Other/notes.txt"}}};
    auto erased = change(p, drop);
    require(fs::exists(erased.recovery / "One/notes.txt") && fs::exists(erased.recovery / "notes.txt") &&
                fs::is_empty(root / "Other"),
            "recoverable batch trash");
    Change art;
    art.action = Action::Copy;
    art.directory = layer;
    art.items = {{layer / "A1.dga"}, {layer / "A2.dga"}};
    auto made = change(p, art);
    require(made.discovered.size() == 2 && p.drawings().size() == 5 && p.drawing(a).document == old &&
                p.resolve(bank, 0, 0) == a,
            "same-folder film copy");
    require(made.discovered[0].number != made.discovered[1].number &&
                made.discovered[0].document != p.drawing(b).document,
            "independent copy");
    Change move;
    move.directory = "Other";
    move.action = Action::Move;
    for (auto& item : made.items)
        move.items.push_back({item.to});
    change(p, move);
    require(decode_cel_folder_metadata(read_file(root / layer / "cfinfo.cf6")).records.size() == 3 &&
                decode_cel_folder_metadata(read_file(root / "Other/cfinfo.cf6")).records.size() == 2,
            "catalog batch did not remove and append exactly once");
    check();
    if (!p.packed()) {
        auto stem = [](int i) { return "C_" + std::to_string(10000 + i).substr(1) + ".txt"; };
        Change create;
        create.folder = "Sequence";
        change(p, create);
        std::set<fs::path> names;
        for (int i = 1; i <= 96; ++i) {
            write_file_atomic(root / "Sequence" / stem(i), ascii(std::to_string(i)));
            names.insert(stem(i));
        }
        RenameRules rules;
        rules.numbers = RenameRules::Numbers::Offset;
        rules.start = "4";
        auto preview = preview_rename(ProjectFiles::list(p, "Sequence").get(), names, rules);
        require(preview.ready() && preview.changed == 96, "offset preview");
        auto ready = preview.request("Sequence");
        auto stale = ready;
        stale.items.back().expected->bytes++;
        refused([&] { change(p, stale); }, "stale operation accepted");
        require(fs::exists(root / "Sequence" / stem(1)) && !fs::exists(root / "Sequence" / stem(100)),
                "partial stale operation");
        change(p, ready);
        for (int i = 1; i <= 96; ++i)
            require(read_file(root / "Sequence" / stem(i + 4)) == ascii(std::to_string(i)), "shift overwrote a source");
    }
}
void save_and_reopen(const fs::path& root, const fs::path& project_path) {
    auto dest = root / project_path;
    CutSpec layout;
    layout.width = 64;
    layout.height = 48;
    layout.frames = 18;
    layout.drawings = 2;
    auto p = Project::create_cut(layout);
    p.finish_cut(p.publish_cut(dest, bank, true).get());
    const auto initial = p.active_id();
    auto& doc = *p.active().document;
    const auto bytes = read_file(p.sheet_path());
    const auto timing = encode_score(p.sheet()->data());
    auto layer = p.root() / "Inbetween" / "A";
    auto key = p.root() / "Key Animation" / "A";
    auto first = read_file(layer / "A1.dga");
    auto before = decode_cel_folder_metadata(read_file(layer / "cfinfo.cf6"));
    const std::array<VectorBrushStrokeSample, 3> samples{{{{2, 4}, .1}, {{14, 19}, .9}, {{41, 18}, .7}}};
    require(p.stroke(p.key(initial), {}, 0xffff000000000000ull, samples), "ink before import");
    const auto generation = p.key(initial);
    auto entries = ProjectFiles::list(p, {}).get();
    require(std::ranges::any_of(entries, [](auto& f) { return f.folder && f.name == "Inbetween"; }), "list root");
    Change fresh;
    fresh.folder = "参考 1";
    auto receipt = change(p, fresh);
    auto refs = receipt.relative;
    require(receipt.folder && fs::is_directory(p.root() / refs), "new reference directory");
    auto src = root / "source";
    Change add;
    add.directory = refs;
    add.source = src / "notes.txt";
    auto result = change(p, add);
    require(result.relative == refs / "notes.txt" && read_file(p.root() / result.relative) == ascii("original"),
            "file copied to wrong directory");
    auto conflict = change(p, add);
    require(conflict.conflict && conflict.conflict->replaceable && conflict.conflict->alternative == "notes (2).txt",
            "conflict needs approval");
    add.choice = Choice::KeepBoth;
    add.conflict = conflict.conflict;
    require(change(p, add).relative == refs / "notes (2).txt", "keep both lost suggested name");
    add.choice = Choice::Replace;
    add.source = src / "other" / "notes.txt";
    require(change(p, add).replaced && read_file(p.root() / refs / "notes.txt") == ascii("changed") &&
                read_file(src / "notes.txt") == ascii("original"),
            "explicit replacement changed the source");
    Change paper;
    paper.source = src / "_sheet01.tga";
    change(p, paper);
    require(p.sheet_images().size() == 1 && p.sheet_images()[0].file == p.root() / "_sheet01.tga",
            "root scan not indexed immediately");
    const auto n = p.drawings().size();
    Change film;
    film.directory = fs::path("Key Animation") / "A";
    film.source = src / "1.png";
    auto picture = change(p, film);
    require(picture.added && picture.added->reference_only && picture.added->registration == 0 &&
                picture.added->number == "1" && picture.added->bank == ScoreBank::Primary,
            "PNG was not registered");
    Change edit;
    edit.drawing = picture.added->id;
    edit.number = "a0.5";
    change(p, edit);
    require(p.drawing(edit.drawing).number == edit.number && p.drawing(edit.drawing).name == "1.png" &&
                read_file(key / "1.png") == read_file(src / "1.png"),
            "registration renamed picture");
    edit.number = "123456789";
    refused([&] { change(p, edit); }, "long SXF label");
    film.source = src / "A1.dga";
    film.directory = fs::path("Inbetween") / "A";
    write_file_atomic(film.source, first);
    auto duplicate = change(p, film);
    require(duplicate.conflict && !duplicate.conflict->replaceable, "live drawing offered unsafe replacement");
    film.conflict = duplicate.conflict;
    film.choice = Choice::KeepBoth;
    auto new_film = change(p, film);
    require(new_film.added && new_film.added->name == "A1 (2).dga" && new_film.added->registration == 2 &&
                new_film.added->number != "1" && new_film.added->number != "2",
            "new cel or registration lost");
    auto after = decode_cel_folder_metadata(read_file(layer / "cfinfo.cf6"));
    require(after.records.size() == 3 && after.records.back().filename == ascii("A1 (2).dga"), "catalog append");
    after.records.pop_back();
    require(after == before, "import rewrote existing records");
    require(p.key(initial) == generation && doc.can_undo() && doc.modified() && p.active_id() == initial &&
                encode_score(p.sheet()->data()) == timing && read_file(p.sheet_path()) == bytes &&
                p.drawings().size() == n + 2,
            "import or renumber disturbed drawing or timing");
    Change escape;
    escape.directory = "..";
    escape.source = src / "notes.txt";
    refused([&] { change(p, escape); }, "accepted parent path");
    escape.directory = fs::absolute(root);
    refused([&] { change(p, escape); }, "accepted absolute path");
    Change bad;
    bad.directory = film.directory;
    bad.source = src / "corrupt.dga";
    refused([&] { change(p, bad); }, "corrupt native film accepted");
    require(!fs::exists(layer / "corrupt.dga"), "invalid film left a file");
    auto q = Project::open(dest);
    require(q.sheet_images().size() == 1 && q.drawings().size() == n + 2 &&
                read_file(q.root() / refs / "notes.txt") == ascii("changed") &&
                read_file(q.root() / refs / "notes (2).txt") == ascii("original"),
            "import missing on reopen");
    auto pic = std::ranges::find(q.drawings(), std::string("1.png"), &Drawing::name);
    require(pic != q.drawings().end() && pic->number == "a0.5" && pic->registration == 0, "lost edited number");
    require(encode_score(q.sheet()->data()) == timing && !q.sheet()->modified(), "exposure cells changed");
    q.place_exposure(ScoreBank::Primary, 0, 0, pic->id);
    require(q.resolve(ScoreBank::Primary, 0, 0) == pic->id &&
                held_label(q.sheet()->data(), ScoreBank::Primary, 0, 0, q.encoding()) == "a0.5",
            "new exposure used filename instead of registration");
    // Editing the registration for an already exposed cel must leave the
    // original label and all of its held frames in the actual sheet.
    auto link = q.resolve(bank, 0, 0);
    require(link.has_value(), "fixture has no first exposure");
    auto old_timing = encode_score(q.sheet()->data());
    auto old_page = read_file(q.sheet_path());
    auto previous = q.drawing(*link);
    edit.drawing = *link;
    edit.number = "A0.5";
    change(q, edit);
    require(!q.resolve(bank, 0, 0) && encode_score(q.sheet()->data()) == old_timing &&
                read_file(q.sheet_path()) == old_page && q.drawing(*link).name == previous.name &&
                q.drawing(*link).document == previous.document,
            "renumbering retimed an existing exposure or replaced the drawing");
    auto check = Project::open(dest);
    require(!check.resolve(bank, 0, 0) && encode_score(check.sheet()->data()) == timing &&
                read_file(check.root() / "Inbetween/A/A1.dga") == first,
            "renumbering changed the saved drawing or Xsheet");
    Change unavailable;
    unavailable.source = src / "notes.txt";
    unavailable.directory = refs;
    auto question = change(q, unavailable);
    require(question.conflict.has_value(), "missing retry guard");
    unavailable.conflict = question.conflict;
    unavailable.choice = Choice::Replace;
    write_file_atomic(q.root() / refs / "notes.txt", ascii("newer contents"));
    require(change(q, unavailable).conflict.has_value() &&
                read_file(q.root() / refs / "notes.txt") == ascii("newer contents"),
            "destination changed while confirmation was open");
}
}  // namespace
int main() try {
    Temporary tmp;
    auto source = tmp.path / "source";
    fs::create_directories(source / "other");
    write_file_atomic(source / "notes.txt", ascii("original"));
    write_file_atomic(source / "other" / "notes.txt", ascii("changed"));
    Raster image(32, 24);
    image.set_pixel(1, 3, Pixel::rgba8(12, 41, 32));
    write_file_atomic(source / "1.png", encode_png(image));
    write_file_atomic(source / "_sheet01.tga", encode_tga(image));
    write_file_atomic(source / "corrupt.dga", ascii("invalid"));
    batch_names();
    empty_cuts(fs::canonical(tmp.path));
    local_files(fs::canonical(tmp.path) / "local");
    move_linked_media(tmp.path / "movie-links");
    for (auto name : {"native", "working.star", "direct.zip"}) {
        history_files(tmp.path, tmp.path / ("undo-" + std::string(name)));
        save_and_reopen(tmp.path, name);
        organize(tmp.path, tmp.path / ("organize-" + std::string(name)));
        move_open_film(tmp.path / ("open-" + std::string(name)));
        move_assigned_folders(tmp.path / ("roles-" + std::string(name)));
        disconnect(tmp.path / ("disconnect-" + std::string(name)));
        batch_files(tmp.path, tmp.path / ("batch-" + std::string(name)));
    }
    auto single = Project::open(source / "A1.dga");
    unlink_conflict(tmp.path / "conflict");
    unlink_conflict(tmp.path / "conflict.star");
    Change isolated;
    isolated.drawing = single.active_id();
    isolated.number = "a0.5";
    refused([&] { change(single, isolated); }, "created a catalog next to an isolated drawing");
    require(!fs::exists(source / "cfinfo.cf6"), "single-file edit polluted the source folder");
    auto folder = tmp.path / "native/Inbetween/A";
    // A case-only rename can be a no-op on a case-insensitive volume.
    fs::rename(folder / "cfinfo.cf6", folder / "rename.tmp");
    fs::rename(folder / "rename.tmp", folder / "CFINFO.CF6");
    auto native = Project::open(tmp.path / "native");
    auto cel = std::ranges::find(native.drawings(), std::string("A1.dga"), &Drawing::name);
    require(cel != native.drawings().end(), "catalog fixture drawing missing");
    isolated.drawing = cel->id;
    change(native, isolated);
    require(decode_cel_folder_metadata(read_file(folder / "CFINFO.CF6")).records.front().number == ascii("a0.5") &&
                std::ranges::any_of(fs::directory_iterator(folder),
                                    [](const auto& item) { return item.path().filename() == "CFINFO.CF6"; }),
            "registration did not preserve the original catalog name");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
