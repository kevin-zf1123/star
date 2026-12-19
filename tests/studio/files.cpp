#include "../project/files.hpp"
#include "../media/image.hpp"
#include "retas/cel_folder.hpp"
#include "retas/brush/archive.hpp"
#include "retas/studio/session.hpp"
#include "retas/studio/motion.hpp"
#include "retas/png.hpp"
#include "retas/tga.hpp"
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
    const auto exported=p.publish_cut(copy, bank).get();
    require(exported.drawing_count==3,"export dropped a disconnected drawing");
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
void organize(const fs::path& base,const fs::path& dest) {
    using Action=ProjectFiles::Action;
    CutSpec spec;spec.frames=16;spec.drawings=2;spec.width=80;spec.height=60;
    auto p=Project::create_cut(spec);
    p.finish_cut(p.publish_cut(dest,bank,true).get());
    const auto root=p.root();
    const auto timing=encode_score(p.sheet()->data());
    const auto first=p.active_id();
    auto make_folder=[&](const fs::path& path) {
        Change c;c.folder=utf8(path.filename());c.directory=path.parent_path();change(p,c);
    };
    auto put=[&](const fs::path& path,const fs::path& parent) {
        Change c;c.directory=parent;c.source=base/"source"/path;return change(p,c);
    };
    auto edit=[&](const fs::path& path,Action action,const fs::path& parent={}) {
        Change c;c.item=path;c.directory=parent;c.action=action;return change(p,c);
    };
    make_folder("Ref");make_folder("Ref/子目录");make_folder("Ref/empty");make_folder("Ref2");
    make_folder("Other");
    put("notes.txt","Ref/子目录");put("notes.txt","Ref2");
    put("_sheet01.tga",{});
    require(p.sheet_images().size()==1,"test page missing");
    refused([&]{edit("Ref",Action::Move,"Ref/子目录");},"moved a folder into its own child");
    refused([&]{edit("../source",Action::Trash);},"deleted above project root");
    refused([&]{edit(root/"Ref",Action::Trash);},"accepted absolute path");
    refused([&]{edit("Ref",Action::Move,"../source");},"moved outside project");
    refused([&]{edit(p.sheet_path().filename(),Action::Trash);},"removed current sheet");
    refused([&]{edit("Inbetween/A/A1.dga",Action::Move,"Other");},"moved exposed drawing");
    refused([&]{edit("Inbetween",Action::Trash);},"removed exposed films recursively");
    refused([&]{edit("Ref/子目录/notes.txt",Action::Move,"Ref2");},"overwrote a destination");
    require(fs::is_regular_file(root/"Ref/子目录/notes.txt") && read_file(root/"Ref2/notes.txt")==ascii("original"),
            "refusal lost a file");
    edit("_sheet01.tga",Action::Move,"Ref/子目录");
    require(p.sheet_images().size()==1 && p.image_files().size()==1 &&
            p.image_files()[0]==root/"Ref/子目录/_sheet01.tga" && p.sheet_images()[0].file==p.image_files()[0],
            "index did not follow a loose picture");
    edit("Ref",Action::Move,"Other");
    require(!fs::exists(root/"Ref") && fs::is_directory(root/"Other/Ref/empty") &&
            p.image_files()[0]==root/"Other/Ref/子目录/_sheet01.tga" && fs::exists(root/"Ref2/notes.txt"),
            "recursive move lost a child or confused a shared prefix");
    auto moved=Project::open(dest);
    require(!fs::exists(moved.root()/"Ref") && fs::is_directory(moved.root()/"Other/Ref/empty") &&
            fs::exists(moved.root()/"Other/Ref/子目录/notes.txt") && fs::exists(moved.root()/"Ref2/notes.txt"),
            "archive did not preserve folder relocation");
    auto removed=edit("Other/Ref",Action::Trash);
    require(!fs::exists(root/"Other/Ref") && read_file(removed.recovery/"子目录/notes.txt")==ascii("original") &&
            p.image_files().empty() && fs::exists(root/"Ref2/notes.txt"),"deleted directory not recoverable");
    auto file=edit("Ref2/notes.txt",Action::Trash);
    require(!fs::exists(root/"Ref2/notes.txt") && read_file(file.recovery)==ascii("original"),"file not recoverable");
    // Keep the same document while moving an unexposed registered drawing.
    const fs::path key="Key Animation/A",layer="Inbetween/A";
    auto pic=put("1.png",key);
    const auto with_ink=base/"source"/"A1.dga";
    auto raw=Project::open(with_ink);
    const auto ink=brush::encode_ink(raw.active().document->data,true);
    write_file_atomic(brush::ink_path(with_ink),ink);
    auto art=put("A1.dga",key);
    fs::remove(brush::ink_path(with_ink));
    auto id=art.added->id;
    auto original=p.drawing(id).document;
    require(p.drawing(id).registration==1,"second registration did not follow the first");
    edit(key/"1.png",Action::Move,layer);
    require(p.drawing(pic.added->id).document->path==root/layer/"1.png" &&
            p.drawing(pic.added->id).bank==bank && p.drawing(pic.added->id).registration==2 &&
            p.drawing(id).registration==0 && p.drawing(id).document==original && p.resolve(bank,0,0)==first,
            "CF06 move did not repair slots, name collision or document identity");
    edit(key/"A1.dga",Action::Move,"Other");
    require(p.drawing(id).document==original && original->path==root/"Other/A1.dga" &&
            !fs::exists(brush::ink_path(root/key/"A1.dga")) && read_file(brush::ink_path(original->path))==ink &&
            p.drawing(id).track=="Other" && !p.drawing(id).bank,"DGA move replaced a document or kept a stale path");
    auto reopen=Project::open(dest);
    require(reopen.drawings().size()==4 && fs::exists(reopen.root()/"Other/A1.dga") &&
            !fs::exists(reopen.root()/"Other/Ref") && fs::is_directory(reopen.root()/"Ref2") &&
            !fs::exists(reopen.root()/"Ref2/notes.txt") && encode_score(reopen.sheet()->data())==timing,
            "reopen lost catalog or revived the removed subtree");
    edit(layer/"1.png",Action::Trash);
    auto trash=edit("Other",Action::Trash);
    require(read_file(brush::ink_path(trash.recovery/"A1.dga"))==ink,"folder removal orphaned the ink sidecar");
    require(p.drawings().size()==2 && p.image_files().empty() && p.active_id()==first &&
            decode_cel_folder_metadata(read_file(root/layer/"cfinfo.cf6")).records.size()==2 &&
            encode_score(p.sheet()->data())==timing,"retired files left stale registrations or changed timing");
    auto last=Project::open(dest);
    require(last.drawings().size()==2,"deleted film was rediscovered");
    require(!fs::exists(last.root()/"Other"),"deleted folder was recreated");
    require(last.image_files().size()==2 && std::ranges::all_of(last.image_files(),[&](const auto& item){
        return item.parent_path()==last.root()/layer && item.extension()==".dga";
    }),"deleted image was rediscovered");
    require(encode_score(last.sheet()->data())==timing && last.resolve(bank,0,0),"deletion changed persisted timing");
    make_folder("Loose");
    put("1.png","Loose");
    edit("Loose",Action::Move,"Key Animation");
    require(p.drawings().size()==3 && p.drawings().back().track=="Loose" &&
            p.drawings().back().bank==ScoreBank::Primary,"entering a film bank did not discover a loose picture");
    const auto picture=p.drawings().back().id;
    edit("Key Animation/Loose",Action::Move,"Ref2");
    require(p.drawing(picture).registration && !p.drawing(picture).bank &&
            p.drawing(picture).document->path==root/"Ref2/Loose/1.png","moving out of a bank lost the image");
    auto again=Project::open(dest);
    require(again.drawings().size()==3 && std::ranges::any_of(again.drawings(),[&](const auto& d){
        return d.reference_only && d.document->path==again.root()/"Ref2/Loose/1.png";
    }),"a loose film was lost on reopen");
    edit("Ref2/Loose",Action::Trash);
    auto guest=put("1.png",key);
    require(guest.added && guest.added->number=="1","expected a key cel with the same number as A1");
    refused([&]{edit(key,Action::Move,"Ref2");},"folder move shadowed the A1 exposure in the other bank");
    edit(key/"1.png",Action::Move,{});
    require(p.resolve(bank,0,0)==first && p.drawing(guest.added->id).number!="1" &&
            p.drawing(guest.added->id).number!="2","root registration shadowed an existing animation cel");
    auto moved_to_root=Project::open(dest);
    auto active=moved_to_root.resolve(bank,0,0);
    require(active && moved_to_root.drawing(*active).name=="A1.dga","root move redirected the saved exposure");
    edit("1.png",Action::Trash);
    if(!p.packed()) {
        put("notes.txt","Ref2");
        Change stale;stale.action=Action::Trash;stale.item="Ref2/notes.txt";
        stale.expected=ProjectFiles::list(p,"Ref2").get().front();
        write_file_atomic(root/stale.item,ascii("updated while the dialog was open"));
        refused([&]{change(p,stale);},"removed a changed file");
        std::error_code ec;
        fs::create_directory_symlink(base/"source",root/"Ref2/Link",ec);
        if(!ec) {
            refused([&]{edit("Ref2",Action::Trash);},"removed a directory with a symlink");
            refused([&]{edit("Ref2/Link/notes.txt",Action::Trash);},"followed a directory link");
            require(read_file(base/"source/notes.txt")==ascii("original"),"changed link target");
        }
    } else {
        auto prior=read_file(dest);
        auto external=prior;external.push_back(0);
        write_file_atomic(dest,external);
        refused([&]{edit("Ref2",Action::Trash);},"overwrote externally modified archive");
        require(read_file(dest)==external && fs::is_directory(root/"Ref2"),"failed publish damaged the working tree");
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
    require(conflict.conflict && conflict.conflict->replaceable &&
                conflict.conflict->alternative == "notes (2).txt",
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
} // namespace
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
    for (auto name : {"native", "working.star", "direct.zip"}) {
        save_and_reopen(tmp.path, name);
        organize(tmp.path,tmp.path/("organize-"+std::string(name)));
        disconnect(tmp.path/("disconnect-"+std::string(name)));
    }
    auto single = Project::open(source / "A1.dga");
    unlink_conflict(tmp.path/"conflict");
    unlink_conflict(tmp.path/"conflict.star");
    Change isolated;
    isolated.drawing = single.active_id();
    isolated.number = "a0.5";
    refused([&] { change(single, isolated); }, "created a catalog next to an isolated drawing");
    require(!fs::exists(source / "cfinfo.cf6"), "single-file edit polluted the source folder");
    auto folder = tmp.path / "native/Inbetween/A";
    fs::rename(folder / "cfinfo.cf6", folder / "CFINFO.CF6");
    auto native = Project::open(tmp.path / "native");
    auto cel = std::ranges::find(native.drawings(), std::string("A1.dga"), &Drawing::name);
    require(cel != native.drawings().end(), "catalog fixture drawing missing");
    isolated.drawing = cel->id;
    change(native, isolated);
    require(decode_cel_folder_metadata(read_file(folder / "CFINFO.CF6")).records.front().number == ascii("a0.5") &&
                std::ranges::any_of(fs::directory_iterator(folder), [](const auto& item) {
                    return item.path().filename() == "CFINFO.CF6";
                }),
            "registration did not preserve the original catalog name");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
