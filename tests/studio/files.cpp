#include "../project/files.hpp"
#include "../media/image.hpp"
#include "retas/cel_folder.hpp"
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
    for (auto name : {"native", "working.star", "direct.zip"})
        save_and_reopen(tmp.path, name);
    auto single = Project::open(source / "A1.dga");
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
