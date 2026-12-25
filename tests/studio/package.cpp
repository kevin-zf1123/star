#include "retas/studio/project.hpp"
#include "retas/studio/session.hpp"
#include "retas/mn6_archive.hpp"
#include "../../src/studio/project/files.hpp"
#include "retas/cel_folder.hpp"
#include "retas/tga.hpp"
#include "retas/png.hpp"
#include "retas/vector_color_metadata.hpp"
#include "support.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <zip.h>
#ifdef _WIN32
#include <iowin32.h>
#endif

using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto bank = ScoreBank::Derived;
constexpr unsigned utf8_flag = 1u << 11;
const std::string legacy = "take/\xd7\xee\xba\xf3.mn6";

// A producer can store a legacy filename and a separate Unicode path in
// the ZIP directory. Assemble that field independently of STAR's reader.
Bytes extra_for(std::string_view raw, std::string_view path) {
    auto checksum = crc32(0, reinterpret_cast<const Bytef*>(raw.data()), static_cast<uInt>(raw.size()));
    auto size = path.size() + 5;
    Bytes field{0x75, 0x70, std::uint8_t(size), std::uint8_t(size >> 8), 1};
    for (int shift : {0, 8, 16, 24})
        field.push_back(std::uint8_t(checksum >> shift));
    field.insert(field.end(), path.begin(), path.end());
    return field;
}
struct Member {
    std::string name;
    Bytes data, extra;
    unsigned flags{};
};
void write_zip(const fs::path& file, const std::vector<Member>& members) {
#ifdef _WIN32
    zlib_filefunc64_def funcs{};
    fill_win32_filefunc64W(&funcs);
    auto writer = zipOpen2_64(file.c_str(), APPEND_STATUS_CREATE, nullptr, &funcs);
#else
    auto writer = zipOpen64(file.c_str(), APPEND_STATUS_CREATE);
#endif
    require(writer, "create sample package");
    try {
        for (const auto& item : members) {
            zip_fileinfo info{};
            if (item.name.ends_with('/'))
                info.external_fa = 0x10;
            require(zipOpenNewFileInZip4_64(writer, item.name.c_str(), &info, nullptr, 0, item.extra.data(),
                                            unsigned(item.extra.size()), nullptr, 0, 0, 0, -MAX_WBITS, DEF_MEM_LEVEL,
                                            Z_DEFAULT_STRATEGY, nullptr, 0, 0, item.flags, 0) == ZIP_OK,
                    "create member");
            if (!item.data.empty())
                require(zipWriteInFileInZip(writer, item.data.data(), unsigned(item.data.size())) == ZIP_OK,
                        "write member");
            require(zipCloseFileInZip(writer) == ZIP_OK, "finish member");
        }
    } catch (...) {
        zipClose(writer, nullptr);
        throw;
    }
    require(zipClose(writer, nullptr) == ZIP_OK, "finish package");
}
void name_rules(const fs::path& tmp, const Bytes& sheet) {
    const auto file = tmp / "names.star";
    const Member timing{"take/timing.sxf", sheet};
    const Bytes metadata{9, 5, 3};
    auto expect_failure = [&](Member member, std::string_view key) {
        write_zip(file, {timing, member});
        const auto before = read_file(file);
        try {
            (void)Project::open(file);
        } catch (const std::exception& e) {
            if (e.what() != key)
                throw std::runtime_error("Expected " + std::string(key) + ", got " + e.what());
            require(read_file(file) == before, "failed opens must be read-only");
            return;
        }
        throw std::runtime_error("invalid package accepted");
    };
    expect_failure({legacy, metadata}, "star.encoding");
    expect_failure({legacy, metadata, extra_for("stale", "take/wrong.txt")}, "star.encoding");
    expect_failure({legacy, metadata, extra_for(legacy, "take/last.txt"), utf8_flag}, "star.encoding");
    expect_failure({"take/photo.txt", metadata, extra_for("take/photo.txt", "take/\xff.txt")}, "star.encoding");
    expect_failure({"take/page.txt", metadata, extra_for("take/page.txt", "take/TIMING.sxf")}, "star.name");
    expect_failure({"take/page.txt", metadata, extra_for("take/page.txt", "../escape")}, "star.invalid");
    expect_failure({"other/cut.sxf", sheet}, "star.missing");
    expect_failure({"take/second.sxf", sheet}, "star.missing");
    expect_failure({"take/con.txt", metadata}, "star.name");
    expect_failure({"take/.hidden/file.png", metadata}, "star.name");
    expect_failure({"take/.bg.jpg/inside.txt", metadata}, "star.name");
    expect_failure({"take/..bad.jpg", metadata}, "star.name");
    expect_failure({"take/.etc", metadata}, "star.name");
    const std::string label = "take/図.txt";
    write_zip(file, {timing,
                     {label, metadata, extra_for(label, "take/wrong.txt"), utf8_flag},
                     {"take/kept.txt", metadata, extra_for("different", "take/stale.txt")}});
    auto base = Project::open(file);
    require(read_file(base.root() / fs::path(u8"図.txt")) == metadata &&
                read_file(base.root() / "kept.txt") == metadata,
            "UTF-8 flag or invalid filename checksum did not keep original names");
    write_zip(file, {timing, {legacy, metadata}});
    OpenOptions options;
    options.encoding = {936};
    auto explicit_encoding = Project::open(file, options);
    require(read_file(explicit_encoding.root() / fs::path(u8"最后.mn6")) == metadata, "explicit legacy path encoding");
}
Bytes chinese_header() {
    std::array<Bytes, 9> categories{};
    categories[0] = {0xb9, 0xb9, 0xcd, 0xbc};  // 构图 in GBK, independent of the output encoder
    return encode_mn6_archive(make_mn6_archive(1, categories));
}
void legacy_zip(const fs::path& tmp, const fs::path& source, const Bytes& sheet) {
    const std::string legacy_path = "sc_\xca\xb1\xbc\xe4\xd6\xe1 1.clip";
    auto drawing = read_file(source / "Inbetween/A/A1.dga");
    for (bool wrapped : {false, true}) {
        const auto file = tmp / (wrapped ? "take.zip" : "direct.zip");
        const std::string prefix = wrapped ? "take/" : "";
        write_zip(file, {{prefix + "shot.sxf", sheet},
                         {prefix + "shot.mn6", chinese_header()},
                         {prefix + "Inbetween/A/A1.dga", drawing},
                         {prefix + legacy_path, ascii("reference")}});
        auto p = Project::open(file);
        require(p.encoding().code_page == 936 &&
                    read_file(p.root() / fs::path(u8"sc_时间轴 1.clip")) == ascii("reference") &&
                    p.resolve(bank, 0, 0).has_value(),
                "unmarked legacy member or root was not resolved");
        require(set_exposure(*p.sheet(), bank, 0, 4, {Mark::Blank, {}}, p.encoding()),
                "timing change in sample archive");
        p.save_sheet(p.sheet_path());
        auto q = Project::open(file);
        require(q.packed() && (!wrapped || q.root().filename() == "take") &&
                    encode_score(q.sheet()->data()) == encode_score(p.sheet()->data()) &&
                    read_file(q.root() / "Inbetween/A/A1.dga") == drawing &&
                    read_file(q.root() / fs::path(u8"sc_时间轴 1.clip")) == ascii("reference"),
                "saving a legacy ZIP lost the wrapper, link, drawing or edited score");
    }
    const auto file = tmp / "flagged.zip";
    write_zip(file, {{"shot.sxf", sheet}, {"shot.mn6", chinese_header()}, {legacy_path, ascii("x"), {}, utf8_flag}});
    refused([&] { (void)Project::open(file); }, "explicit UTF-8 flag silently reinterpreted via the cut header");
}
void dot_artwork(const fs::path& tmp, const Bytes& sheet) {
    const auto file = tmp / "dot-refs.zip";
    Raster photo(42, 38);
    photo.set_pixel(2, 6, Pixel::rgba8(50, 122, 144));
    const auto bg = encode_tga(photo);
    photo.set_pixel(4, 9, Pixel::rgba8(255, 62, 140));
    const auto lo = encode_tga(photo);
    const auto catalog = [](std::string name) {
        CelFolderIndex index;
        index.entries.push_back({std::move(name), "", 1});
        return save_native_cel_folder_index(index, {}, {65001});
    };
    write_zip(file, {{"take/timing.sxf", sheet},
                     {"take/BG/.bg.tga", bg},
                     {"take/BG/cfinfo.cf6", catalog(".bg.tga")},
                     {"take/Layout/.lo.tga", lo},
                     {"take/Layout/cfinfo.cf6", catalog(".lo.tga")}});
    auto verify = [&](const Project& p) {
        require(p.drawings().size() == 2 && p.image_files().size() == 2 &&
                    std::ranges::all_of(p.drawings(),
                                        [](const Drawing& d) { return d.reference_only && d.registration == 0; }),
                "dot-prefixed background and layout must be registered films");
        require(read_file(p.root() / "BG/.bg.tga") == bg && read_file(p.root() / "Layout/.lo.tga") == lo &&
                    ProjectFiles::list(p, "BG").get().size() == 2,
                "hidden art disappeared from the project");
    };
    auto p = Project::open(file);
    verify(p);
    p.finish_cut(p.publish_cut(file, bank, true).get());
    verify(Project::open(file));
    const auto dest = tmp / "dot-refs.star";
    (void)p.publish_cut(dest, bank).get();
    verify(Project::open(dest));
}
void exposed_scan(const fs::path& tmp, const Bytes& sheet) {
    const auto dir = tmp / "scan-folder", zip = tmp / "scan-archive.zip";
    const fs::path folder = "Inbetween/A", photo = folder / "A1.png", work = folder / "A1.spider";
    fs::create_directories(dir / folder);
    Raster pixels(64, 40);
    pixels.set_pixel(5, 5, Pixel::rgba8(241, 52, 6));
    const auto original = encode_png(pixels);
    CelFolderIndex index;
    index.entries.push_back({"A1.png", "1", 1});
    auto catalog = save_native_cel_folder_index(index, {}, {65001});
    write_file_atomic(dir / photo, original);
    write_file_atomic(dir / folder / "cfinfo.cf6", catalog);
    write_file_atomic(dir / "shot.sxf", sheet);
    write_zip(
        zip,
        {{"take/shot.sxf", sheet}, {"take/Inbetween/A/A1.png", original}, {"take/Inbetween/A/cfinfo.cf6", catalog}});
    for (auto path : {dir, zip}) {
        auto p = Project::open(path);
        const auto id = p.active_id();
        require(p.resolve(bank, 0, 0) == id && p.edit_picture(id) && p.editable() && !p.modified() &&
                    !fs::exists(p.root() / work) && !p.active().document->data.encoded_reference,
                "failed to acquire an editable scan without writing on visit");
        const auto mark = Pixel::rgba8(27, 143, 55);
        const auto paint = [&](Project& project, int x) {
            project.active().document->transact("mark scan", [&](auto& data) {
                data.active_plane()->raster->set_pixel(x, 11, mark);
                data.active_plane()->pixels_changed = true;
            });
        };
        paint(p, 10);
        const auto recovery = tmp / "scan-recovery.msgpack";
        auto result = SessionArchive::save(p, {}, recovery, false).get();
        auto restored = SessionArchive::read(recovery);
        require(result.recovered && restored.project.editable() && restored.project.edited_pictures() &&
                    restored.project.active().document->data.active_plane()->raster->pixel(10, 11) == mark &&
                    !fs::exists(p.root() / work),
                "a local checkpoint lost the unsaved scan or wrote to the project");
        auto saving = p.publish_cut(path, bank, true);
        paint(p, 12);
        p.finish_cut(saving.get());
        require(p.modified() && p.active_id() == id && p.active().document->can_undo() &&
                    p.active().document->data.active_plane()->raster->pixel(12, 11) == mark,
                "a queued scan save cleared a later edit");
        p.finish_cut(p.publish_cut(path, bank, true).get());
        require(!p.modified() && fs::is_regular_file(p.root() / work),
                "working Spider file missing or save remained dirty");
        auto again = Project::open(path);
        auto& data = again.active().document->data;
        require(again.drawings().size() == 1 && again.active().picture && again.editable() &&
                    again.resolve(bank, 0, 0) == again.active_id() && again.active().number == "1" &&
                    data.active_plane()->raster->pixel(5, 5) == pixels.pixel(5, 5) &&
                    data.active_plane()->raster->pixel(10, 11) == mark &&
                    data.active_plane()->raster->pixel(12, 11) == mark && read_file(again.root() / photo) == original &&
                    read_file(again.root() / folder / "cfinfo.cf6") == catalog,
                "edited Spider file did not replace the visible exposure or damaged the original PNG or registration");
        auto standalone = Project::open(again.root() / work);
        require(standalone.spider_file() && standalone.editable() &&
                    standalone.active().document->data.active_plane()->raster->pixel(12, 11) == mark,
                "working image is not an editable Spider file");
        paint(again, 14);
        auto saved = SessionArchive::save(again, {}, recovery, true).get();
        require(saved.error.empty() && saved.package.has_value(), "named checkpoint did not publish the working image");
        auto reread = Project::open(path);
        require(reread.active().document->data.active_plane()->raster->pixel(14, 11) == mark &&
                    read_file(reread.root() / photo) == original,
                "autosave wrote into the original scan");
        const auto renamed = folder / "ink.spider";
        auto rename = [&](const fs::path& from, const fs::path& to) {
            ProjectFiles::Change change;
            change.action = ProjectFiles::Action::Rename;
            change.directory = folder;
            change.items.push_back({from, to});
            ProjectFiles::finish(reread, ProjectFiles::write(reread, std::move(change)).get());
            require(reread.drawings().size() == 1 && reread.active().picture->file == reread.root() / to &&
                        read_file(reread.root() / folder / "cfinfo.cf6") == catalog,
                    "renaming a companion Spider file created an independent cel");
            auto check = Project::open(path);
            require(check.drawings().size() == 1 && check.active().picture &&
                        check.active().picture->file == check.root() / to &&
                        check.active().document->data.active_plane()->raster->pixel(14, 11) == mark &&
                        check.resolve(bank, 0, 0) == check.active_id(),
                    "editing link did not follow the renamed companion Spider file");
        };
        rename(work, renamed);
        rename(renamed, work);
        if (path == dir) {
            const auto reused = tmp / "new-scan";
            fs::copy(dir, reused, fs::copy_options::recursive);
            auto example = Project::open(reused);
            auto change = [&](ProjectFiles::Action action) {
                ProjectFiles::Change request;
                request.action = action;
                request.item = photo;
                ProjectFiles::finish(example, ProjectFiles::write(example, std::move(request)).get());
            };
            change(ProjectFiles::Action::Unlink);
            require(!example.seek_display(bank, 0, 0), "unlinked photo still displayed");
            change(ProjectFiles::Action::Trash);
            write_file_atomic(reused / photo, original);
            auto replaced = Project::open(reused);
            require(replaced.drawings().size() == 1 && !replaced.drawings().front().picture &&
                        fs::is_regular_file(reused / work) && replaced.unlinked(bank, 0, 0),
                    "unrelated scan inherited the deleted photo's Spider file or timing");
            write_file_atomic(dir / work, ascii("external revision"));
            paint(reread, 15);
            refused([&] { (void)reread.publish_cut(path, bank, true).get(); },
                    "replaced a modified working Spider file");
            require(read_file(dir / work) == ascii("external revision") && read_file(dir / photo) == original &&
                        reread.modified(),
                    "a failed Spider save changed the original, the working file, or the dirty bit");
        }
    }
}
void scan_only_zip(const fs::path& tmp) {
    const auto file = tmp / "scanned.zip";
    const std::string outer = "take_\xd7\xee\xba\xf3/", title = "take_最后";
    Raster image(32, 24);
    image.set_pixel(4, 3, Pixel::rgba8(25, 84, 251));
    const auto first = encode_tga(image);
    image.set_pixel(7, 5, Pixel::rgba8(240, 17, 64));
    const auto second = encode_tga(image);
    const auto paper = encode_tga(Raster(24, 56));
    const auto member = [&](std::string path, Bytes bytes) {
        return Member{outer + path, std::move(bytes), extra_for(outer + path, title + "/" + path)};
    };
    write_zip(file, {member("_sheet/SHEET0022.tga", paper), member("A/A0001.tga", first), member("A/A0002.tga", second),
                     member("notes.txt", ascii("retained"))});
    const auto original = read_file(file);
    auto project = Project::open(file);
    require(project.packed() && project.cut_name() == title && project.sheet_images().size() == 1 && !project.sheet() &&
                !project.editable() && project.can_add_timeline() && project.drawings().size() == 2,
            "ZIP without SXF did not separate drawing banks and scanned sheets");
    const auto a = project.drawings().front().id, b = project.drawings().back().id;
    project.add_timeline("Main", 48, 24, false, bank);
    require(project.first_sheet_pending() && !project.resolve(bank, 0, 0) && project.place_exposure(bank, 0, 0, a) &&
                project.place_exposure(bank, 0, 4, b),
            "first editable sheet did not use the existing image bank");
    require(read_file(file) == original, "editing an unsaved sheet modified its source ZIP");
    project.finish_cut(project.publish_cut(file, bank, true).get());
    require(!project.first_sheet_pending() && !project.modified(), "first saved sheet remained pending");
    project.add_timeline("Version", 36, 30, false, bank);
    require(!project.resolve(bank, 0, 0) && project.place_exposure(bank, 0, 0, b), "new sheet not independent");
    project.add_timeline("Copy", 36, 25, true, bank);
    require(project.resolve(bank, 0, 0) == b && project.place_exposure(bank, 0, 2, a), "copied sheet lost exposure");
    project.select_timeline(1);
    project.finish_cut(project.publish_cut(file, bank, true).get());
    auto again = Project::open(file);
    require(again.timeline_count() == 3 && again.current_timeline() == 1 && again.frame_rate() == 30 &&
                again.drawings().size() == 2 && again.resolve(bank, 0, 2) == again.drawings().back().id,
            "active version or independent timing lost at save");
    again.select_timeline(0);
    require(again.timeline_info(0).name == "Main" && again.frame_rate() == 24 &&
                again.resolve(bank, 0, 0) == again.drawings().front().id &&
                again.resolve(bank, 0, 4) == again.drawings().back().id,
            "original timing lost at save");
    again.select_timeline(2);
    require(again.frame_rate() == 25 && again.resolve(bank, 0, 2) == again.drawings().front().id &&
                again.sheet_images().size() == 1 && read_file(again.sheet_images().front().file) == paper &&
                read_file(again.root() / "A/A0001.tga") == first && read_file(again.root() / "A/A0002.tga") == second &&
                read_file(again.root() / "notes.txt") == ascii("retained"),
            "repacking lost a sheet, film or side file");
    write_zip(file, {{"readme.txt", ascii("not a cut")}});
    refused([&] { (void)Project::open(file); }, "unrelated ZIP became an empty project");
}
void extracted_catalog(const fs::path& tmp, const fs::path& source, const Bytes& sheet) {
    auto root = tmp / "extracted", track = root / "Inbetween/A";
    fs::create_directories(track);
    write_file_atomic(root / "shot.mn6", chinese_header());
    write_file_atomic(root / "shot.sxf", sheet);
    auto catalog = decode_cel_folder_metadata(read_file(source / "Inbetween/A/cfinfo.cf6"));
    auto& name = catalog.records.front().filename;
    name = ascii("_\xc9\xe3\xd3\xb0\xd6\xb8\xca\xbe.dga");
    write_file_atomic(track / "cfinfo.cf6", encode_cel_folder_metadata(catalog));
    const auto actual = track / fs::path(u8"_╔ÒË░Í©╩¥.dga");
    const auto bytes = read_file(source / "Inbetween/A/A1.dga");
    write_file_atomic(actual, bytes);
    auto p = Project::open(root);
    require(p.drawings().size() == 1 && p.active().name == "_摄影指示.dga" &&
                p.active().document->path == fs::canonical(actual),
            "catalog did not recover a uniquely identified OEM extraction");
    ProjectFiles::Change rename;
    rename.drawing = p.active_id();
    rename.number = "a0.5";
    auto receipt = ProjectFiles::write(p, rename).get();
    ProjectFiles::finish(p, receipt);
    auto stored = decode_cel_folder_metadata(read_file(track / "cfinfo.cf6"));
    require(stored.records.front().filename == name && stored.records.front().number == ascii("a0.5") &&
                read_file(actual) == bytes && read_file(root / "shot.sxf") == sheet,
            "registration edit rewrote a legacy filename, source drawing or timing");
}
// Explicitly exercise a caller's archive using a fresh, private output copy.
void check_received(const fs::path& source, const fs::path& target) {
    if (!fs::copy_file(source, target))
        throw std::runtime_error("Unable to create test copy");
    auto p = Project::open(target);
    require(p.sheet() && p.packed(), "no timing in input archive");
    auto& row = layers(p.sheet()->data(), bank).at(0);
    auto chosen = exposure(row.cells[0], p.encoding()).mark == Mark::Blank ? Exposure{Mark::Drawing, "1"}
                                                                           : Exposure{Mark::Blank, {}};
    require(set_exposure(*p.sheet(), bank, 0, 0, chosen, p.encoding()), "edit on private copy");
    p.save_sheet(p.sheet_path());
    auto q = Project::open(target);
    require(q.drawings().size() == p.drawings().size() &&
                encode_score(q.sheet()->data()) == encode_score(p.sheet()->data()),
            "edited package did not reopen");
    std::cout << q.drawings().size() << " drawings, " << q.sheet()->data().general.frame_count << " frames, CP"
              << q.encoding().code_page
              << ", Bup=" << std::ranges::count(q.drawings(), std::string("Bup"), &Drawing::track) << "\n";
}
void zip_autosave(const fs::path& tmp, const fs::path& source, const Bytes& sheet) {
    const auto file = tmp / "received.zip", session = tmp / "zip-session.msgpack";
    const Bytes keep{9, 2, 0, 5};
    write_zip(
        file,
        {{"shot.sxf", sheet}, {"Inbetween/A/A1.dga", read_file(source / "Inbetween/A/A1.dga")}, {"notes.txt", keep}});
    const auto original = read_file(file);
    auto p = Project::open(file);
    require(p.packed() && p.source_path() == fs::canonical(file) && read_file(file) == original,
            "opening a ZIP should attach to the original without changing it");
    require(!p.work_time_ms(), "old ZIP should start at zero");
    p.add_work_time(4'367'145);
    require(set_exposure(*p.sheet(), bank, 0, 4, {Mark::Blank, {}}, p.encoding()), "change exposure in ZIP");
    auto save = SessionArchive::save(p, {}, session, true).get();
    require(save.published && save.package && save.error.empty() && SessionArchive::finish(p, save), "ZIP autosave");
    auto restored = SessionArchive::read(session);
    require(Project::open(file).work_time_ms() == 4'367'145 && restored.project.work_time_ms() == 4'367'145,
            "ZIP time was lost or counted twice on recovery");
    require(!restored.external_change && restored.project.source_path() == fs::canonical(file) &&
                encode_score(restored.project.sheet()->data()) == encode_score(p.sheet()->data()) &&
                read_file(restored.project.root() / "notes.txt") == keep && !fs::exists(tmp / "received.star"),
            "session did not restore the edited ZIP in place");
    const auto ordinary = tmp / "ordinary.zip";
    write_zip(ordinary, {{"only.txt", keep}});
    const auto before = read_file(ordinary);
    refused([&] { (void)Project::open(ordinary); }, "ordinary ZIP treated as a cut");
    require(read_file(ordinary) == before, "opening a non-project ZIP rewrote it");
}
void round_trip(const fs::path& tmp, const fs::path& source, const Bytes& sheet) {
    const auto path = tmp / "saved.ZIP", track = fs::path("Inbetween") / "A";
    const auto management = read_file(source / "source.mn6");
    auto data = decode_cel_folder_metadata(read_file(source / track / "cfinfo.cf6"));
    data.field_70 = 27;
    data.records.at(0).suffix = {63, 62};
    data.body_suffix = {4, 2};
    data.file_suffix = {8, 7, 1};
    const auto original = encode_cel_folder_metadata(data);
    const Bytes extra{9, 4, 7, 3};
    write_zip(path, {{"take/"},
                     {"take/shot.sxf", sheet},
                     {legacy, management, extra_for(legacy, "take/最后.mn6")},
                     {"take/Inbetween/A/A1.dga", read_file(source / track / "A1.dga")},
                     {"take/Inbetween/A/cfinfo.cf6", original},
                     {"take/notes/keep.bin", extra}});
    auto validate = [&](const Project& p) {
        auto dir = p.root();
        require(p.packed() && dir.filename() == "take" && p.sheet_path() == dir / "shot.sxf",
                "lost enclosing directory or original sheet location");
        require(read_file(dir / fs::path(u8"最后.mn6")) == management && !fs::exists(dir / "shot.mn6"),
                "changed original MN6");
        require(read_file(dir / "notes" / "keep.bin") == extra, "unrelated content changed");
        require(!fs::exists(dir / "Key Animation"), "save inserted unused drawing banks");
    };
    auto p = Project::open(path);
    validate(p);
    require(p.seek(bank, 0, 0), "unresolved original drawing");
    const std::array<VectorBrushStrokeSample, 3> samples{{{{4, 5}, .3}, {{13, 15}, 1}, {{38, 17}, .7}}};
    require(p.stroke(p.key(p.active_id()), {}, 0xffff000000000000ull, samples), "draw in imported project");
    p.add_work_time(1'237);
    p.save(p.active_id(), p.active().document->path);
    auto saved = Project::open(path);
    require(saved.work_time_ms() == 1'237, "nested ZIP member save lost time");
    validate(saved);
    require(saved.seek(bank, 0, 0) &&
                vector_line_plane_references(*saved.active().document->data.active_plane()).size() == 1,
            "stroke lost after single-cel publication");
    require(p.active().document->can_undo(), "save discarded history");
    p.active().document->undo();
    require(set_exposure(*p.sheet(), bank, 0, 5, {Mark::Blank, {}}, p.encoding()), "edit Xsheet");
    p.finish_cut(p.publish_cut(path, bank, true).get());
    auto reopened = Project::open(path);
    validate(reopened);
    require(reopened.seek(bank, 0, 0) &&
                vector_line_plane_references(*reopened.active().document->data.active_plane()).empty() &&
                encode_score(reopened.sheet()->data()) == encode_score(p.sheet()->data()),
            "lost undo or timing");
    require(read_file(reopened.root() / track / "cfinfo.cf6") == original, "unrelated catalog record was rewritten");
    auto id = p.add_drawing(bank, 0, 7, "2", true);
    p.save(id, p.drawing_destination(id));
    p.save_registrations();
    p.save_sheet(p.sheet_path());
    auto added = Project::open(path);
    validate(added);
    require(added.seek(bank, 0, 7) && added.active().number == "2" && added.active().registration == 1,
            "new member was not registered");
    auto after = decode_cel_folder_metadata(read_file(added.root() / track / "cfinfo.cf6"));
    require(after.records.size() == 2, "duplicate or missing registration");
    after.records.pop_back();
    require(after == data, "appending a record changed existing catalog metadata");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string_view(argv[1]) == "--check-copy") {
            check_received(argv[2], argv[3]);
            return 0;
        }
        Temporary tmp;
        CutSpec spec;
        spec.width = 64;
        spec.height = 40;
        auto p = Project::create_cut(spec);
        const auto source = tmp.path / "source";
        p.finish_cut(p.publish_cut(source, bank, true).get());
        auto sheet = read_file(p.sheet_path());
        p.add_work_time(10'800'999);
        const auto star = tmp.path / "clock.star";
        p.publish_cut(star, bank).get();
        auto packed = Project::open(star);
        require(packed.work_time_ms() == 10'800'999, "working time did not travel with the STAR delivery");
        packed.add_work_time(17);
        packed.finish_cut(packed.publish_cut(star, bank, true).get());
        require(Project::open(star).work_time_ms() == 10'801'016, "STAR overwrite lost time");
        name_rules(tmp.path, sheet);
        dot_artwork(tmp.path, sheet);
        legacy_zip(tmp.path, source, sheet);
        scan_only_zip(tmp.path);
        exposed_scan(tmp.path, sheet);
        extracted_catalog(tmp.path, source, sheet);
        zip_autosave(tmp.path, source, sheet);
        round_trip(tmp.path, source, sheet);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
