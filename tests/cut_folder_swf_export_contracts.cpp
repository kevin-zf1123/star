#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder_swf_export.hpp"
#include "retas/score.hpp"
#include "retas/tsf.hpp"
#include "retas/management_file.hpp"
#include "../src/io/swf_movie.hpp"
#include "swf_export_fixture.hpp"
#include <iostream>
#include <bit>
using namespace retas;
namespace {
namespace f = swf_fixture;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void reject(F fn, const char* why) {
    bool failed{};
    try {
        fn();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
DocumentData frame(DocumentData d = f::line_source()) {
    d.base.lengths[2] = {16, 0, 144};
    d.base.lengths[3] = {12, 0, 144};
    d.base.lengths[4] = {32, 0, 144};
    d.base.lengths[5] = {24, 0, 144};
    return d;
}
void append(Bytes& out, const Bytes& bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}
Bytes shape(unsigned id = 1, Bytes literal = f::line_expected()) {
    const auto n = unsigned(literal.at(26)) & 63;
    Bytes b(literal.begin() + 26, literal.begin() + 28 + n);
    b[2] = std::uint8_t(id);
    b[3] = std::uint8_t(id >> 8);
    return b;
}
Bytes place(unsigned id) {
    return {0x85, 6, 2, 1, 0, std::uint8_t(id), std::uint8_t(id >> 8)};
}
Bytes remove() {
    return {2, 7, 1, 0};
}
Bytes tags(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const auto& p : parts)
        append(out, p);
    return out;
}
Bytes expected(const std::vector<Bytes>& frames) {
    auto b = f::line_expected();
    b.resize(26);
    b[19] = std::uint8_t(frames.size());
    b[20] = std::uint8_t(frames.size() >> 8);
    for (const auto& tags : frames) {
        append(b, tags);
        append(b, {0x40, 0});
    }
    append(b, {0, 0});
    const auto n = b.size();
    for (unsigned i = 0; i < 4; ++i)
        b[4 + i] = std::uint8_t(n >> (8 * i));
    return b;
}
swf_detail::SequenceMovie sequence(std::size_t count, const swf_detail::CelLoader& loader) {
    swf_detail::Budget budget{};
    return swf_detail::encode_sequence(count, loader, budget);
}
void encoding() {
    auto blank = frame();
    blank.active_plane()->common.flags[1] = 0;
    std::vector<std::size_t> calls;
    const auto movie = sequence(6, [&](auto at) -> std::optional<DocumentData> {
        calls.push_back(at);
        if (at == 0 || at == 3)
            return {};
        if (at == 1)
            return make_document(2, 2);
        return at == 5 ? blank : frame();
    });
    check(
        movie.frames == 3 &&
            movie.bytes == expected({tags({shape(), place(1)}), tags({remove(), shape(2), place(2)}), remove()}),
        "complete literal sequence skips missing/non-vector entries and redefines repeated CEL, then shows valid blank frame");
    check(calls == std::vector<std::size_t>{0, 1, 2, 3, 4, 5},
          "sequence visits every entry in supplied order with no cel cache");
    auto later = frame();
    later.layers[0].common.resolution = 180;
    later.base.lengths[4].value = 64;
    later.base.lengths[5].value = 48;
    later.base.lengths[2].value = 32;
    later.base.lengths[3].value = 24;
    check(sequence(2, [&](auto at) { return at ? later : frame(); }).bytes ==
              expected({tags({shape(), place(1)}),
                        tags({remove(), f::hex("150802003806000c00000110004080c0ff012427518000"), place(2)})}),
          "sequence fixes first Frame stage and applies later owner DPI independently");
    const auto holes = frame(f::hole_source());
    check(sequence(2, [&](auto) { return holes; }).bytes ==
              expected({tags({shape(2), place(2)}), tags({remove(), shape(4), place(4)})}),
          "each sequence frame preserves consumed ID holes and places its newly emitted ID");
    check(sequence(2, [&](auto) { return blank; }).bytes == expected({{}, {}}),
          "eligible empty roots form a two-frame white movie");
    check(sequence(2, [](auto) -> std::optional<DocumentData> { return {}; }).bytes.empty() &&
              sequence(0, [](auto) { return frame(); }).frames == 0,
          "all missing or empty sequence has no movie");
    int called{};
    reject(
        [&] {
            sequence(std::size_t(INT32_MAX) + 1, [&](auto) {
                ++called;
                return frame();
            });
        },
        "sequence count limit rejects");
    check(called == 0, "count rejected before loader callback");
    swf_detail::Budget b{};
    b.work = UINT64_MAX;
    reject([&] { swf_detail::encode_sequence(1, [&](auto) { return frame(); }, b); },
           "shared sequence work limit enforced");
    b = {};
    b.output = std::uint64_t(PTRDIFF_MAX);
    reject([&] { swf_detail::encode_sequence(1, [&](auto) { return frame(); }, b); },
           "shared sequence output limit enforced");
}
CutFolderNewSettings settings(std::string name, unsigned kind = 1) {
    CutFolderNewSettings s;
    s.name = std::move(name);
    s.kind = std::uint16_t(kind);
    s.layout.layer_count = 2;
    for (int i = 0; i < 9; ++i)
        s.category_names[std::size_t(i)] = ascii("Category" + std::to_string(i));
    return s;
}
void source(const std::filesystem::path& dir, std::string file, std::string number, DocumentData data = frame(),
            int position = 0) {
    write_file_atomic(dir / file, encode_cel(data));
    CelFolderIndex index;
    if (std::filesystem::exists(dir / "cfinfo.cf6"))
        index = load_native_cel_folder_index(read_file(dir / "cfinfo.cf6"));
    index.entries.push_back({file, number, position});
    write_file_atomic(dir / "cfinfo.cf6", save_native_cel_folder_index(index));
}
const CutFolderSwfResult& find(const std::vector<CutFolderSwfResult>& r, unsigned channel, std::string name) {
    const auto i = std::ranges::find_if(
        r, [&](const auto& x) { return x.channel == channel && x.source_folder.filename() == name; });
    if (i == r.end())
        throw std::runtime_error("Missing result group");
    return *i;
}
void filesystem(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, settings("CUT"));
    const auto dir = root->directory(), a = dir / "Key Animation/A", b = dir / "Key Animation/B";
    source(dir / "Layout", "lo.cel", "garbage");
    source(dir / "BG", "bg.cel", "0", frame(f::paint_source()));
    source(a, "z.cel", "999", frame(), 900);
    source(a, "a.cel", "1", frame(f::paint_source()), -9);
    auto index = load_native_cel_folder_index(read_file(a / "cfinfo.cf6"));
    index.entries.push_back({"z.cel", "duplicate", 0});
    write_file_atomic(a / "cfinfo.cf6", save_native_cel_folder_index(index));
    source(b, "blank.cel", "1", make_document(2, 2));
    source(dir / "Inbetween/A", "in.cel", "2147483648");
    root->expand_children();
    const auto old = read_file(a / "cfinfo.cf6"), metadata = read_file(root->archive_path());
    const auto out = parent / "OUT";
    std::filesystem::create_directories(out / "CUT");
    write_file_atomic(out / "CUT/keep", ascii("keep"));
    const auto result = export_cut_folder_swf(*root, out, 15);
    check(result.size() == 6 && result[0].channel == 1 && result[1].channel == 2 && result[2].channel == 4 &&
              result[4].channel == 8,
          "four channels process groups in native channel1/2/4/8 order");
    const auto& lo = find(result, 1, "Layout");
    const auto& bg = find(result, 2, "BG");
    const auto& key = find(result, 4, "A");
    const auto& in = find(result, 8, "A");
    check(lo.path == out / "CUT/-LO/Layout.swf" && bg.path == out / "CUT/-BG/BG.swf" &&
              key.path == out / "CUT/-Key/A/A.swf" && in.path == out / "CUT/A/A.swf",
          "native suffixes are path components and raw group basename stays unchanged");
    check(key.frames == 3 && read_file(key.path) == expected({tags({shape(), place(1)}),
                                                              tags({remove(), shape(2, f::paint_expected()), place(2)}),
                                                              tags({remove(), shape(3), place(3)})}),
          "CF06 stored order includes duplicate filename, independent of number/position/name sort");
    check(in.generated && read_file(in.path) == expected({tags({shape(), place(1)})}),
          "Inbetween sequence ignores number parsing overflow and resets completed movie IDs");
    check(!find(result, 4, "B").generated && !std::filesystem::exists(out / "CUT/-Key/B"),
          "non-vector group leaves no movie or empty output directory");
    check(read_file(out / "CUT/keep") == ascii("keep") && read_file(a / "cfinfo.cf6") == old &&
              read_file(root->archive_path()) == metadata,
          "export preserves source CF06/metadata and unrelated output files");
    const auto only = export_cut_folder_swf(*root, parent / "ONLY", 4);
    check(only.size() == 2 && only[0].channel == 4, "explicit mask selects only requested channel");
    check(export_cut_folder_swf(*root, parent / "ZERO", 0).empty() && !std::filesystem::exists(parent / "ZERO"),
          "kind1 zero mask produces no output");
    reject([&] { export_cut_folder_swf(*root, parent / "BADMASK", 16); }, "unknown mask bits reject");
    auto kind2 = CutFolderRoot::create(parent, settings("KIND2", 2));
    source(kind2->directory() / "A", "a.cel", "1");
    kind2->expand_children();
    const auto second = export_cut_folder_swf(*kind2, parent / "K2", 0);
    check(find(second, 8, "A").generated && std::ranges::all_of(second, [](const auto& r) { return r.channel == 8; }),
          "kind2 forces channel8 even when accepted mask is0");
    // A missing file after expansion is skipped; all missing leaves prior movie.
    const auto source_file = dir / "Layout/lo.cel", park = dir / "Layout/park.cel";
    std::filesystem::rename(source_file, park);
    write_file_atomic(lo.path, ascii("prior"));
    check(!export_cut_folder_swf(*root, out, 1)[0].generated && read_file(lo.path) == ascii("prior"),
          "missing indexed source leaves existing movie untouched");
    std::filesystem::rename(park, source_file);
    const auto alias = parent / "ALIAS/CUT/-LO/Layout.swf";
    std::filesystem::create_directories(alias.parent_path());
    std::filesystem::create_hard_link(dir / "Inbetween/A/in.cel", alias);
    const auto protected_bytes = read_file(alias);
    reject([&] { export_cut_folder_swf(*root, parent / "ALIAS", 1); },
           "output cannot hardlink a source in an unselected later channel");
    check(read_file(alias) == protected_bytes, "rejected alias preserves source/output bytes");
    std::filesystem::create_directory(parent / "real");
    std::filesystem::create_directory_symlink(parent / "real", parent / "link");
    reject([&] { export_cut_folder_swf(*root, parent / "link", 15); }, "output ancestor symlink rejects");
    auto codecs = default_batch_image_codecs();
    const auto decode = codecs.find("cel")->decode;
    int calls{};
    for (auto& c : codecs.formats)
        if (std::ranges::find(c.extensions, "cel") != c.extensions.end())
            c.decode = [&](auto ext, auto bytes, auto token) {
                if (++calls == 2)
                    throw std::runtime_error("second source failure");
                return decode(ext, bytes, token);
            };
    reject([&] { export_cut_folder_swf(*root, parent / "PARTIAL", 15, codecs); }, "later decoder error stops safely");
    check(std::filesystem::exists(parent / "PARTIAL/CUT/-LO/Layout.swf") &&
              !std::filesystem::exists(parent / "PARTIAL/CUT/-BG/BG.swf"),
          "later group failure preserves completed output prefix");
    write_file_atomic(out / "CUT/-Key/A/A.swf", ascii("old movie"));
    calls = 0;
    reject([&] { export_cut_folder_swf(*root, out, 4, codecs); },
           "second frame decode failure aborts complete group generation");
    check(read_file(out / "CUT/-Key/A/A.swf") == ascii("old movie"),
          "failure inside group preserves prior complete movie");
    auto malformed = default_batch_image_codecs();
    const auto decode_bad = malformed.find("cel")->decode;
    int bad_calls{};
    for (auto& c : malformed.formats)
        if (std::ranges::find(c.extensions, "cel") != c.extensions.end())
            c.decode = [&](auto ext, auto bytes, auto token) {
                auto image = decode_bad(ext, bytes, token);
                if (++bad_calls == 2)
                    image.data = frame(f::line_source(7));
                return image;
            };
    reject([&] { export_cut_folder_swf(*root, out, 4, malformed); },
           "second frame geometry error aborts after private tags were accumulated");
    check(read_file(out / "CUT/-Key/A/A.swf") == ascii("old movie"),
          "serializer failure leaves prior movie byte-identical");
    std::stop_source stop;
    stop.request_stop();
    reject([&] { export_cut_folder_swf(*root, parent / "STOP", 15, {}, stop.get_token()); },
           "pre-cancellation prevents output");
    check(!std::filesystem::exists(parent / "STOP"), "cancelled export leaves destination absent");
    root->close();
    kind2->close();
}
nlohmann::json run(const std::string& exe, const test_cli::Arguments& args, bool success = true) {
    const auto p = test_cli::invoke(exe, args);
    if ((p.code == 0) != success)
        throw std::runtime_error(p.error);
    check(true, "actual CLI status");
    if (!success)
        return {};
    const auto doc = nlohmann::json::parse(p.out);
    check(doc.is_object(), "actual CLI JSON");
    return doc;
}
ScoreData score_source() {
    ScoreGeneral g;
    g.frame_count = 4;
    g.layer_count = 1;
    g.fps = 30;
    g.settings.resize(6);
    g.visibility.resize(7);
    auto s = ScoreDocument::create(g).data();
    s.direction = ascii("first\rnext");
    s.derived_layers[0].name = {0x81, 0x40, 'X'};
    s.derived_layers[0].cells[0].marker = 9;
    s.derived_layers[0].cells[0].label = {'1', '2', 'a', 'b', 0, 0, 0, 0};
    s.derived_layers[0].cells[2].marker = 8;
    s.sound_reference = ascii("missing.wav");
    s.trailing = {0x12, 0x34};
    return s;
}
void package(const std::string& exe, const std::filesystem::path& parent) {
    auto created = CutFolderRoot::create(parent, settings("PACK"));
    const auto input = created->archive_path(), dir = created->directory();
    source(dir / "Layout", "lo.cel", "1");
    source(dir / "Inbetween/A", "a.cel", "1");
    source(dir / "Inbetween/B", "blank.cel", "1", make_document(2, 2));
    created->close();
    created.reset();
    auto raw = decode_mn6_archive(read_file(input));
    raw.info.text_04 = ascii("Title");
    raw.info.text_10 = ascii("Episode");
    raw.info.field_34 = 31;
    raw.info.field_38 = 27;
    raw.info.field_54 = 77;
    raw.selected_model = 3;
    raw.info.base.dpi_bits = std::bit_cast<std::uint64_t>(90.5);
    raw.info.base.lengths[4] = {std::bit_cast<std::uint64_t>(721.0), 0, std::bit_cast<std::uint64_t>(90.5)};
    raw.info.base.lengths[5] = {std::bit_cast<std::uint64_t>(545.0), 0, std::bit_cast<std::uint64_t>(90.5)};
    for (int i = 6; i < 10; ++i)
        raw.info.base.lengths[std::size_t(i)] = {std::bit_cast<std::uint64_t>(double(i)), 3,
                                                 std::bit_cast<std::uint64_t>(100.0 + i)};
    raw.categories[1][0].name = ascii("Retain category");
    raw.categories[1][0].children.push_back({ascii("child"), 17, ascii("second"), 19, {}});
    raw.pencil_groups[0].strokes.push_back({13, 0x123456, 4, {{-3, 5}, {65537, 2}}, {}});
    for (const auto& p : {"C:\\Source\\A\\A.swf", "C:\\Source\\Layout\\lo.dat", "D:\\Other\\model.dat", "C:\\Source"}) {
        Mn6Model model;
        model.text_54 = ascii("model");
        model.field_84 = 42;
        model.image_path = ascii(p);
        raw.models.push_back(model);
    }
    write_file_atomic(input, encode_mn6_archive(raw));
    CutFolderRootLoadSettings load;
    load.model_root = "C:\\Source";
    for (auto& label : load.category_names)
        label = ascii("Category");
    load.model_locations = {{"C:\\Source\\Layout\\lo.dat", dir / "Layout/lo.cel"},
                            {"C:\\Source\\A\\A.swf", dir / "Inbetween/A/a.cel"},
                            {"D:\\Other\\model.dat", dir / "Layout/lo.cel"}};
    auto root = CutFolderRoot::load(input, load);
    root.expand_children();
    const auto before = read_file(input), score = encode_score(score_source());
    write_file_atomic(dir / "First.SXF", score);
    write_file_atomic(dir / "bad.sxf", ascii("bad Score"));
    write_file_atomic(dir / ".hidden.sxf", score);
    std::filesystem::create_directories(dir / "nested");
    write_file_atomic(dir / "nested/other.sxf", score);
    std::filesystem::create_directories(dir / "folder.sxf");
    CutFolderSwfPackageOptions options{15, false, true, false, "C:\\Output\\PACK"};
    const auto out = parent / "PACKAGE";
    const auto result = export_cut_folder_swf_package(root, out, options);
    check(result.scores.size() == 2 && result.movies.size() == 6,
          "package discovers direct visible case-insensitive SXFs and all channel groups");
    check(read_file(result.directory / "First.SXF") == score &&
              read_file(result.directory / "bad.sxf") == ascii("bad Score") &&
              !std::filesystem::exists(result.directory / ".hidden.sxf") &&
              !std::filesystem::exists(result.directory / "other.sxf"),
          "all discovered SXF bytes copied verbatim including malformed source and opaque trailing/sound bytes");
    const auto success = std::ranges::find_if(result.scores,
                                              [](const auto& r) { return r.source.filename() == "First.SXF"; }),
               failure =
                   std::ranges::find_if(result.scores, [](const auto& r) { return r.source.filename() == "bad.sxf"; });
    check(success != result.scores.end() && failure != result.scores.end() && !success->tsf_path.empty() &&
              failure->tsf_path.empty() && !failure->load_error.empty(),
          "only successful Score decode gets same-basename sibling TSF and malformed input reports error");
    const auto archive = decode_mn6_archive(read_file(result.archive_path));
    check(archive.version == 0x100 && archive.info.kind == 2 && archive.info.field_34 == 31 &&
              archive.info.field_38 == 27 && archive.info.field_54 == 1 && archive.selected_model == 0,
          "clone retains timing fields, sets native output kind/default field54/selected-model instead of SWF FPS");
    check(archive.categories == root.archive().categories && archive.pencil_groups == raw.pencil_groups,
          "all category records/children and pencil data retain native save profile");
    check(
        archive.models.size() == 4 && archive.models[0].image_path == ascii("A:A.swf") &&
            archive.models[0].relative_path_flag == 1 && archive.models[1].image_path.empty() &&
            archive.models[1].text_54 == ascii("model") &&
            archive.models[2].image_path == ascii("D:\\Other\\model.dat") && archive.models[3].image_path.empty() &&
            archive.models[3].relative_path_flag == 1,
        "model clone rebinds existing generated movie/root, clears missing internal payload and preserves external model metadata");
    for (int i = 6; i < 10; ++i) {
        const auto& l = archive.info.base.lengths[std::size_t(i)];
        check(l.value_bits == 0 && l.unit == 1 && l.dpi_bits == raw.info.base.lengths[std::size_t(i)].dpi_bits,
              "ExportWhole false clears only margin value/unit, retaining reference DPI bits");
    }
    std::int32_t width{}, height{}, dpi{}, rate{};
    const auto mng = read_file(result.management_path);
    management_integer(mng, 1, width);
    management_integer(mng, 2, height);
    management_integer(mng, 3, dpi);
    management_integer(mng, 4, rate);
    check(width == 721 && height == 545 && dpi == 90 && rate == 27 && management_string(mng, 5) == "Title" &&
              management_string(mng, 6) == "Episode",
          "management fields derive from cloned Frame/base DPI and source rate");
    const auto tsf = decode_tsf(read_file(success->tsf_path));
    check(tsf.main.width == 721 && tsf.main.height == 545 && tsf.main.dpi == 90 && tsf.main.fps == 30 &&
              tsf.main.strings[0] == ascii("Title") && tsf.main.strings[1] == ascii("Episode"),
          "associated TSF uses output root geometry/title and original Score FPS");
    check(tsf.main.item_count == 3 && tsf.items[1].name == ascii("B") && tsf.items[2].name == ascii("B") &&
              tsf.items[1].children.empty() && tsf.items[1].path.empty() && tsf.folder == TsfFolder{},
          "sorted output groups A/B remain empty and overwrite only item1, with no invented SWF dimensions");
    check(tsf.main.comment == ascii("first\r\nnext") && tsf.pages[1].name == Bytes({0x81, 0x40, 'X'}) &&
              tsf.pages[1].cells[0].exposure == 0xc4241 && tsf.pages[1].cells[1].exposure == 0xc4241 &&
              tsf.pages[1].cells[2].exposure == 0,
          "sidecar projects native strings and Derived marker-bit holds directly from raw Score");
    const auto empty = f::hex("4346303601000000000c0000000a0000000000000001");
    for (const auto& name : {"-LO", "-BG", "A", "B"})
        check(read_file(result.directory / name / "cfinfo.cf6") == empty,
              "associated output expansion creates independent literal empty CF06");
    check(!std::filesystem::exists(result.directory / "-Key/A/cfinfo.cf6") &&
              !std::filesystem::exists(result.directory / "Layout/lo.cel") && read_file(input) == before &&
              read_file(dir / "First.SXF") == score,
          "exact-Key excluded from output expansion; no model payload copy or input metadata/SXF mutation");
    reject([&] { export_cut_folder_swf_package(root, out, options); },
           "existing output CUT rejects without replacement");
    check(read_file(result.directory / "First.SXF") == score, "fresh-destination rejection preserves previous package");
    options.export_whole = true;
    options.core_retas_score = false;
    options.no_create_no_image_folder = true;
    const auto plain = export_cut_folder_swf_package(root, parent / "PLAIN", options);
    const auto whole = decode_mn6_archive(read_file(plain.archive_path));
    check(whole.info.base.lengths == raw.info.base.lengths, "ExportWhole true retains every paper length bit");
    check(
        !std::filesystem::exists(plain.directory / "First.tsf") &&
            !std::filesystem::exists(plain.directory / "A/cfinfo.cf6") &&
            !std::filesystem::exists(plain.directory / "-Key") && std::filesystem::is_directory(plain.directory / "B"),
        "sidecar off creates no output CF06; raw-count policy omits zero-count groups but retains nonvector group directory");
    auto callbacks = default_batch_image_codecs();
    const auto decode = callbacks.find("cel")->decode;
    int calls{};
    for (auto& codec : callbacks.formats)
        if (std::ranges::find(codec.extensions, "cel") != codec.extensions.end())
            codec.decode = [&](auto ext, auto bytes, auto stop) {
                if (++calls == 1) {
                    write_file_atomic(dir / "First.SXF", ascii("changed after snapshot"));
                    auto changed = project_cut_folder_new_metadata(root.archive().info);
                    changed.text_04 = ascii("changed root");
                    root.set_metadata(changed);
                }
                return decode(ext, bytes, stop);
            };
    options.core_retas_score = true;
    const auto frozen = export_cut_folder_swf_package(root, parent / "FROZEN", options, callbacks);
    check(read_file(frozen.directory / "First.SXF") == score &&
              decode_tsf(read_file(frozen.directory / "First.tsf")).main.strings[0] == ascii("Title"),
          "source Score and root metadata snapshots survive reentrant decoder edits");
    write_file_atomic(dir / "First.SXF", score);
    root.set_metadata(project_cut_folder_new_metadata(raw.info));
    auto edited = project_cut_folder_new_metadata(raw.info);
    edited.text_04 = ascii("A\rBC");
    root.set_metadata(edited);
    const auto normalized = export_cut_folder_swf_package(root, parent / "NORMALIZED", options);
    check(decode_mn6_archive(read_file(normalized.archive_path)).info.text_04 == ascii("A\rC") &&
              decode_tsf(read_file(normalized.directory / "First.tsf")).main.strings[0] == ascii("A\r\n"),
          "associated title passes through output MN6 Save/reload string projection after live metadata edits");
    root.set_metadata(project_cut_folder_new_metadata(raw.info));
    std::filesystem::rename(dir / "First.SXF", dir / "First.park");
    const auto no_scores = export_cut_folder_swf_package(root, parent / "NO_SCORES", options);
    check(no_scores.scores.size() == 1 && !no_scores.scores[0].load_error.empty() &&
              !std::filesystem::exists(no_scores.directory / "A/cfinfo.cf6") &&
              !std::filesystem::exists(no_scores.directory / "bad.tsf"),
          "CoreRETAS gate with no successfully loaded Score performs no output CF06 expansion");
    std::filesystem::rename(dir / "First.park", dir / "First.SXF");
    auto failing = default_batch_image_codecs();
    for (auto& codec : failing.formats)
        if (std::ranges::find(codec.extensions, "cel") != codec.extensions.end())
            codec.decode = [](auto, auto, auto) -> BatchDecodedImage { throw std::runtime_error("codec fails"); };
    reject([&] { export_cut_folder_swf_package(root, parent / "FAIL_PACKAGE", options, failing); },
           "package codec failure rejects");
    check(!std::filesystem::exists(parent / "FAIL_PACKAGE"),
          "full package preparation fails before directory creation");
    std::stop_source stopped;
    stopped.request_stop();
    reject([&] { export_cut_folder_swf_package(root, parent / "STOP_PACKAGE", options, {}, stopped.get_token()); },
           "cancelled package rejects without publication");
    auto oversized = options;
    oversized.output_model_root.assign(1024 * 1024, 'X');
    reject([&] { export_cut_folder_swf_package(root, parent / "LARGE_ROOT", oversized); },
           "oversized native output root rejects before owning snapshot");
    // Register conflicting file/directory names and native case aliases before
    // any movie decoder can run, even on a case-sensitive portable filesystem.
    std::filesystem::create_directories(dir / "Inbetween/Clash.sxf");
    root.expand_children();
    write_file_atomic(dir / "Clash.sxf", score);
    reject([&] { export_cut_folder_swf_package(root, parent / "COLLIDE_PACKAGE", options); },
           "SXF cannot shadow a planned movie group directory");
    check(!std::filesystem::exists(parent / "COLLIDE_PACKAGE"), "manifest collision leaves destination absent");
    std::filesystem::remove(dir / "Clash.sxf");
    std::filesystem::create_directories(dir / "Inbetween/-lo");
    root.expand_children();
    options.no_create_no_image_folder = false;
    reject([&] { export_cut_folder_swf_package(root, parent / "CASE_PACKAGE", options); },
           "case-folded-LO directory alias rejects");
    check(!std::filesystem::exists(parent / "CASE_PACKAGE"), "native directory alias rejects before first publication");
    root.clear_children();
    std::filesystem::remove_all(dir / "Inbetween/-lo");
    root.close();
    if (!exe.empty()) {
        test_cli::Arguments args{std::string(input.string()),
                                 std::string((parent / "CLI_PACKAGE").string()),
                                 "cut-export-swf-package",
                                 "--swf-channels",
                                 "8",
                                 "--model-root",
                                 "C:\\Source",
                                 "--output-model-root",
                                 "C:\\Output\\PACK",
                                 "--export-whole",
                                 "0",
                                 "--core-retas-score",
                                 "1",
                                 "--no-create-no-image-folder",
                                 "1"};
        for (int i = 0; i < 9; ++i)
            args << "--mn6-label-hex" << "41";
        const auto actual = run(exe, args);
        check(actual["operation"] == "cut-export-swf-package" && actual["scores"].size() == 2 &&
                  std::filesystem::exists(parent / "CLI_PACKAGE/PACK/First.tsf"),
              "production package CLI creates full metadata/SXF/TSF and JSON report");
        run(exe, args, false);
        auto bad = args;
        bad[10] = "2";
        bad[1] = std::string((parent / "CLI_PACKAGE_BAD").string());
        run(exe, bad, false);
        bad = args;
        bad.erase(bad.begin() + 14);
        bad.erase(bad.begin() + 13);
        run(exe, bad, false);
    }
}
void filtering(const std::string& exe, const std::filesystem::path& parent) {
    auto created = CutFolderRoot::create(parent, settings("FILTER"));
    const auto metadata = created->archive_path(), dir = created->directory();
    source(dir / "Layout", "lo.cel", "unlisted");
    source(dir / "BG", "bg.cel", "unlisted");
    const std::array<std::string, 8> numbers{"1", "001", "aBc", "12345678", "Q\r\nXX", "", "9", "1234567800"};
    for (const auto& group : {dir / "Key Animation/A", dir / "Inbetween/A"})
        for (std::size_t i = 0; i < numbers.size(); ++i)
            source(group, "n" + std::to_string(i) + ".cel", numbers[i]);
    source(dir / "Key Animation/B", "x.cel", "x");
    source(dir / "Inbetween/B", "x.cel", "x");
    created->close();
    created.reset();
    CutFolderRootLoadSettings settings;
    settings.model_root = "C:\\Filters";
    auto root = CutFolderRoot::load(metadata, settings);
    root.expand_children();
    ScoreGeneral general;
    general.frame_count = 4;
    general.layer_count = 3;
    general.fps = 24;
    general.settings.resize(6);
    general.visibility.resize(7);
    auto first = ScoreDocument::create(general).data();
    for (auto* bank : {&first.primary_layers, &first.derived_layers}) {
        (*bank)[0].name = ascii("A");
        (*bank)[1].name = ascii("a");
        (*bank)[2].name = ascii("B");
        for (auto& row : *bank) {
            row.cell_stride = 12;
            for (auto& cell : row.cells)
                cell.suffix = ascii("00");
        }
        const std::array<Bytes, 4> labels{ascii("001"), ascii("AbC"), ascii("12345678"), ascii("Q\rXX")};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            auto& c = (*bank)[0].cells[i];
            c.marker = std::array<std::uint16_t, 4>{0, 8, 2, 1}[i];
            std::copy(labels[i].begin(), labels[i].end(), c.label.begin());
        }
        (*bank)[1].cells[0].label = {'9', 0, '1', '2', '3', '4', '5', '6'};
    }
    first.primary_layers[0].field = 0;
    first.primary_layers[1].field = 1;
    first.primary_layers[2].field = 1;
    first.derived_layers[0].field = 1;
    first.derived_layers[1].field = 0;
    first.derived_layers[2].field = 0;
    write_file_atomic(dir / "first.sxf", encode_score(first));
    CutFolderSwfPackageOptions options{15, false, false, true, "C:\\Output\\FILTER"};
    const auto four = expected({tags({shape(), place(1)}), tags({remove(), shape(2), place(2)}),
                                tags({remove(), shape(3), place(3)}), tags({remove(), shape(4), place(4)})});
    for (unsigned mode = 0; mode < 4; ++mode) {
        options.registed_score = bool(mode & 1);
        options.enable_score_layer = bool(mode & 2);
        auto codecs = default_batch_image_codecs();
        const auto decode = codecs.find("cel")->decode;
        int decoded{};
        for (auto& c : codecs.formats)
            if (std::ranges::find(c.extensions, "cel") != c.extensions.end())
                c.decode = [&](auto ext, auto data, auto stop) {
                    ++decoded;
                    return decode(ext, data, stop);
                };
        const auto r =
            export_cut_folder_swf_package(root, parent / ("FILTER_" + std::to_string(mode)), options, codecs);
        const auto& key = find(r.movies, 4, "A");
        const auto& in = find(r.movies, 8, "A");
        check(find(r.movies, 1, "Layout").frames == 1 && find(r.movies, 2, "BG").frames == 1,
              "Layout and BG never consume Score whitelist predicates");
        check(!std::filesystem::exists(r.directory / "first.tsf") &&
                  !std::filesystem::exists(r.directory / "A/cfinfo.cf6"),
              "filter source preparation does not enable CoreRETAS sidecars");
        if (mode == 0)
            check(key.frames == 8 && in.frames == 8 && decoded == 20, "both filters off preserve every CF06 entry");
        if (mode == 1) {
            check(
                key.frames == 4 && in.frames == 4 && read_file(key.path) == four && read_file(in.path) == four &&
                    decoded == 10,
                "raw-label whitelist ignores markers/fields, uses all duplicate rows, literal leading zeros/case/full8 and excludes extension suffix/CR mismatch");
            check(!find(r.movies, 4, "B").generated && std::filesystem::is_directory(r.directory / "-Key/B"),
                  "all entries filtered retains directory from original positive entry count");
        }
        if (mode == 2)
            check(key.filtered && !key.generated && !std::filesystem::exists(r.directory / "-Key/A") &&
                      in.frames == 8 && find(r.movies, 4, "B").generated && find(r.movies, 8, "B").filtered &&
                      decoded == 11,
                  "enable filter uses each Score's first same-name row and separate bank, before mkdir/decoder");
        if (mode == 3)
            check(key.filtered && in.frames == 4 && decoded == 6,
                  "both independent predicates apply without changing registration or bank semantics");
    }
    auto second = first;
    for (auto* bank : {&second.primary_layers, &second.derived_layers})
        for (auto& row : *bank) {
            row.name = ascii("other");
            row.field = 0;
            for (auto& cell : row.cells)
                cell.label.fill(0);
        }
    second.primary_layers[0].name = ascii("a");
    second.primary_layers[0].field = 1;
    write_file_atomic(dir / "second.sxf", encode_score(second));
    const auto cross = export_cut_folder_swf_package(root, parent / "CROSS_SCORE", options);
    check(find(cross.movies, 4, "A").frames == 4 && read_file(find(cross.movies, 4, "A").path) == four,
          "enabled row and registered cels can come from different Scores");
    std::filesystem::rename(dir / "first.sxf", dir / "first.park");
    std::filesystem::rename(dir / "second.sxf", dir / "second.park");
    const auto none = export_cut_folder_swf_package(root, parent / "NO_FILTER_SCORE", options);
    check(find(none.movies, 4, "A").frames == 8 && !find(none.movies, 8, "B").filtered,
          "no Scores bypass both filters");
    write_file_atomic(dir / "broken.sxf", ascii("invalid"));
    const auto bad = export_cut_folder_swf_package(root, parent / "BAD_FILTER_SCORE", options);
    check(bad.scores.size() == 1 && !bad.scores[0].load_error.empty() && find(bad.movies, 4, "A").frames == 8,
          "all Score loads failing also bypass both filters");
    std::filesystem::rename(dir / "first.park", dir / "first.sxf");
    std::filesystem::rename(dir / "second.park", dir / "second.sxf");
    auto core = options;
    core.core_retas_score = true;
    const auto sidecars = export_cut_folder_swf_package(root, parent / "FILTER_SIDECARS", core);
    check(decode_tsf(read_file(sidecars.directory / "first.tsf")).items[1].name == ascii("A") &&
              std::filesystem::exists(sidecars.directory / "A/cfinfo.cf6") &&
              !std::filesystem::exists(sidecars.directory / "B"),
          "sidecar association sees only directories that survive the group filter");
    auto frozen_codecs = default_batch_image_codecs();
    const auto decode = frozen_codecs.find("cel")->decode;
    int called{};
    for (auto& c : frozen_codecs.formats)
        if (std::ranges::find(c.extensions, "cel") != c.extensions.end())
            c.decode = [&](auto ext, auto data, auto stop) {
                if (++called == 1) {
                    write_file_atomic(dir / "first.sxf", ascii("changed"));
                    write_file_atomic(dir / "second.sxf", ascii("changed"));
                }
                return decode(ext, data, stop);
            };
    const auto frozen = export_cut_folder_swf_package(root, parent / "FROZEN_FILTER", options, frozen_codecs);
    check(find(frozen.movies, 4, "A").frames == 4 && read_file(frozen.directory / "first.sxf") == encode_score(first),
          "all filter Score content and raw SXF copies are frozen before first image decoder");
    write_file_atomic(dir / "first.sxf", encode_score(first));
    write_file_atomic(dir / "second.sxf", encode_score(second));
    root.close();
    auto k2 = CutFolderRoot::create(parent, ::settings("FILTER_KIND2", 2));
    std::filesystem::create_directories(k2->directory() / "-LO");
    source(k2->directory() / "-LO", "one.cel", "001");
    const auto k2path = k2->archive_path(), k2dir = k2->directory();
    k2->close();
    k2.reset();
    auto kind2 = CutFolderRoot::load(k2path, settings);
    kind2.expand_children();
    auto kscore = first;
    for (auto& row : kscore.derived_layers) {
        row.name = ascii("other");
        row.field = 0;
    }
    kscore.derived_layers[0].name = ascii("-LO");
    kscore.derived_layers[0].field = 1;
    write_file_atomic(k2dir / "kind2.sxf", encode_score(kscore));
    auto forced = options;
    forced.channels = 0;
    forced.output_model_root = "C:\\Output\\FILTER_KIND2";
    const auto kresult = export_cut_folder_swf_package(kind2, parent / "KIND2_FILTER", forced);
    check(find(kresult.movies, 8, "-LO").frames == 1 &&
              std::ranges::all_of(kresult.movies, [](const auto& r) { return r.channel == 8; }),
          "kind2 forces Derived/channel8 and does not inherit TSF reserved-name exclusions for filtering");
    kind2.close();
    if (!exe.empty()) {
        test_cli::Arguments args{std::string(metadata.string()),
                                 std::string((parent / "CLI_FILTER").string()),
                                 "cut-export-swf-package",
                                 "--swf-channels",
                                 "15",
                                 "--model-root",
                                 "C:\\Filters",
                                 "--output-model-root",
                                 "C:\\Output\\FILTER",
                                 "--export-whole",
                                 "0",
                                 "--core-retas-score",
                                 "0",
                                 "--no-create-no-image-folder",
                                 "1",
                                 "--registed-score",
                                 "1",
                                 "--enable-score-layer",
                                 "1"};
        for (int i = 0; i < 9; ++i)
            args << "--mn6-label-hex" << "41";
        const auto r = run(exe, args);
        check(read_file(parent / "CLI_FILTER/FILTER/-Key/A/A.swf") == four && r["movies"].size() == 6,
              "production CLI applies both Score filters and reports planned groups");
        auto bad_args = args;
        bad_args[1] = std::string((parent / "CLI_FILTER_BAD").string());
        bad_args[16] = "2";
        run(exe, bad_args, false);
        bad_args = args;
        bad_args << "--registed-score" << "1";
        run(exe, bad_args, false);
    }
}
void cli(const std::string& exe, const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, settings("CLI"));
    const auto metadata = root->archive_path(), dir = root->directory();
    source(dir / "Layout", "lo.cel", "1");
    source(dir / "Key Animation/A", "one.cel", "1");
    source(dir / "Key Animation/A", "two.cel", "2");
    root->close();
    const auto input = std::string(metadata.string()), out = std::string((parent / "CLI_OUT\nline").string());
    test_cli::Arguments args{input, out, "cut-export-swf", "--swf-channels", "15", "--model-root", "C:\\ScoreCut"};
    for (int i = 0; i < 9; ++i)
        args << "--mn6-label-hex" << "41";
    const auto result = run(exe, args);
    const auto movies = result["movies"];
    check(movies.size() == 6 && movies[0]["generated"].get<bool>(), "actual CLI processes all channel groups");
    const auto file = parent / "CLI_OUT\nline/CLI/-Key/A/A.swf";
    check(read_file(file) == expected({tags({shape(), place(1)}), tags({remove(), shape(2), place(2)})}),
          "actual CLI emits two-frame native 12FPS movie and valid escaped path JSON");
    auto bad = args;
    bad[4] = "16";
    run(exe, bad, false);
    bad = args;
    bad << "--swf-channels" << "1";
    run(exe, bad, false);
    bad = args;
    bad << "--steps" << "1";
    run(exe, bad, false);
    bad = args;
    bad[1] = "-";
    run(exe, bad, false);
    run(exe, {input, out, "cut-export-swf", "--swf-channels", "1"}, false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        encoding();
        filesystem(temp.path());
        if (argc > 1)
            cli(test_cli::executable(argv[1]), temp.path());
        package(argc > 1 ? test_cli::executable(argv[1]) : std::string{}, temp.path());
        filtering(argc > 1 ? test_cli::executable(argv[1]) : std::string{}, temp.path());
        std::cout << checks << " CutFolder SWF core/CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "CutFolder SWF after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
