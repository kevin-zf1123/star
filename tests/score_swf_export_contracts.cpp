#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/score_swf_export.hpp"
#include "retas/score_workflow.hpp"
#include "../src/io/swf_movie.hpp"
#include "swf_export_fixture.hpp"
#include <iostream>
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
ScoreCell cell(unsigned marker, std::string text = {}) {
    ScoreCell c;
    c.marker = std::uint16_t(marker);
    std::copy_n(text.begin(), std::min<std::size_t>(8, text.size()), c.label.begin());
    return c;
}
ScoreDocument score(int frames = 4, int layers = 1) {
    ScoreGeneral g;
    g.frame_count = frames;
    g.layer_count = layers;
    g.fps = 24;
    g.settings.resize(6);
    g.visibility.resize(7);
    return ScoreDocument::create(g);
}
Bytes timeline(std::span<const ScoreCell> cells, const swf_detail::CelLoader& loader, unsigned fps = 24) {
    swf_detail::Budget b{};
    return swf_detail::encode_column(cells, std::uint16_t(fps), loader, b);
}
void append(Bytes& out, const Bytes& b) {
    out.insert(out.end(), b.begin(), b.end());
}
Bytes shape(unsigned id = 1, Bytes literal = f::line_expected()) {
    const auto n = unsigned(literal.at(26)) & 63;
    Bytes b(literal.begin() + 26, literal.begin() + 28 + n);
    b[2] = std::uint8_t(id);
    b[3] = std::uint8_t(id >> 8);
    return b;
}
Bytes place(unsigned depth, unsigned id) {
    return {0x85, 6, 2, std::uint8_t(depth), std::uint8_t(depth >> 8), std::uint8_t(id), std::uint8_t(id >> 8)};
}
Bytes remove(unsigned depth) {
    return {2, 7, std::uint8_t(depth), std::uint8_t(depth >> 8)};
}
Bytes expected(const std::vector<Bytes>& frames, unsigned fps = 24) {
    auto b = f::line_expected();
    b.resize(26);
    b[18] = std::uint8_t(fps);
    b[19] = std::uint8_t(frames.size());
    b[20] = std::uint8_t(frames.size() >> 8);
    for (const auto& tags : frames) {
        append(b, tags);
        append(b, {0x40, 0});
    }
    append(b, {0, 0});
    const auto n = b.size();
    for (unsigned i = 0; i < 4; ++i)
        b[4 + i] = std::uint8_t(n >> (i * 8));
    return b;
}
Bytes tags(std::initializer_list<Bytes> parts) {
    Bytes b;
    for (const auto& p : parts)
        append(b, p);
    return b;
}
void encoding() {
    const std::vector cells{cell(1, "1"),       cell(9, "other"), cell(1, "1"),   cell(8),      cell(1, "missing"),
                            cell(1, "missing"), cell(0),          cell(3, "bad"), cell(1, "2"), cell(1, "1")};
    std::vector<std::size_t> calls;
    const auto bytes = timeline(cells, [&](std::size_t i) -> std::optional<DocumentData> {
        calls.push_back(i);
        if (i == 4)
            return {};
        return frame();
    });
    const auto oracle = expected({tags({shape(), place(1, 1)}),
                                  {},
                                  tags({remove(1), place(1, 1)}),
                                  remove(1),
                                  {},
                                  {},
                                  {},
                                  {},
                                  tags({shape(2), place(1, 2)}),
                                  tags({remove(1), place(1, 1)})});
    check(bytes == oracle, "complete literal timeline: exact markers, clear/hold, missing cache and reuse");
    check(calls == std::vector<std::size_t>{0, 4, 8}, "only raw uncached exact marker1 loads a CEL");
    const std::vector raw{cell(1, "1a"), cell(1, "1A"), cell(1, "1a"), cell(1, "0001")};
    int loads{};
    check(timeline(raw,
                   [&](auto) {
                       ++loads;
                       return frame();
                   }) == expected({tags({shape(), place(1, 1)}), tags({remove(1), shape(2), place(1, 2)}),
                                   tags({remove(1), place(1, 1)}), tags({remove(1), shape(3), place(1, 3)})}) &&
              loads == 3,
          "cache uses raw case-sensitive labels rather than normalized numbers");
    auto first = frame(), later = frame();
    later.base.lengths[4].value = 100000;
    later.base.lengths[5].value = 90000;
    later.base.lengths[2].value = 50001;
    later.base.lengths[3].value = 45002;
    later.layers[0].common.x = 2;
    later.layers[0].common.y = -1;
    const std::vector two{cell(1, "a"), cell(1, "b")};
    check(timeline(two, [&](auto i) { return i ? later : first; }) ==
              expected({tags({shape(), place(1, 1)}), tags({remove(1), shape(2, f::stage_expected(0)), place(1, 2)})}),
          "first Frame fixes stage while later CEL origin transforms independently, ignoring later stage extent");
    auto dpi = frame();
    dpi.layers[0].common.resolution = 180;
    dpi.base.lengths[4].value = 64;
    dpi.base.lengths[5].value = 48;
    dpi.base.lengths[2].value = 32;
    dpi.base.lengths[3].value = 24;
    check(timeline(two, [&](auto i) { return i ? dpi : first; }) ==
              expected({tags({shape(), place(1, 1)}),
                        tags({remove(1), f::hex("150802003806000c00000110004080c0ff012427518000"), place(1, 2)})}),
          "later CEL uses its own owner DPI for bounds, width and edge while stage stays fixed");
    auto odd = frame();
    odd.base.lengths[4].value = 33;
    odd.base.lengths[5].value = 25;
    odd.base.lengths[2].value = 16;
    odd.base.lengths[3].value = 12;
    auto oddbytes = timeline(two, [&](auto) { return odd; });
    check(oddbytes[11] == 0x10 && oddbytes[12] == 0x80, "odd Frame half uses signed integer truncation");
    auto blank = frame();
    blank.active_plane()->common.flags[1] = 0;
    check(timeline(two, [&](auto) { return blank; }) == expected({{}, {}}),
          "eligible empty root initializes a blank movie");
    check(timeline(two, [](auto) -> std::optional<DocumentData> { return {}; }).empty(),
          "all missing frames produce no file");
    auto raster = make_document(2, 2);
    check(timeline(two, [&](auto) { return raster; }).empty(), "loaded source without eligible root produces no movie");
    const std::vector absent{cell(1, "m"), cell(1, "m"), cell(0), cell(8), cell(1, "yes")};
    check(timeline(absent,
                   [&](auto i) -> std::optional<DocumentData> {
                       if (i < 4)
                           return {};
                       return frame();
                   }) == expected({{}, {}, {}, {}, tags({shape(), place(1, 1)})}),
          "missing zero-depth replay followed by hold/clear recovers before valid root");
    reject([&] { timeline(two, [&](auto) { return frame(); }, 256); }, "unsafe truncated native FPS rejects");
    reject([&] { timeline({}, [&](auto) { return frame(); }); }, "empty timeline rejects");
    swf_detail::Budget invalid{};
    invalid.output = UINT64_MAX;
    reject([&] { invalid.published(1); }, "aggregate output cannot wrap when given an invalid prior total");
    swf_detail::Budget bounded{};
    bounded.output = std::uint64_t(PTRDIFF_MAX);
    reject([&] { swf_detail::encode_column(two, 24, [&](auto) { return frame(); }, bounded); },
           "columns share aggregate output budget");
    bounded = {};
    bounded.work = UINT64_MAX;
    reject([&] { swf_detail::encode_column(two, 24, [&](auto) { return frame(); }, bounded); },
           "columns share aggregate work budget");
    std::stop_source stop;
    stop.request_stop();
    bounded = {stop.get_token()};
    reject([&] { swf_detail::encode_column(two, 24, [&](auto) { return frame(); }, bounded); },
           "pre-cancelled movie rejects");
    // Two emitting children around a positive-box/no-edge child. Native
    // caches first+count, so replay intentionally references the ID hole2.
    auto holes = frame(f::hole_source());
    auto a = decode_vector_line_archive(holes.layers[0]);
    auto lc = a.lines[0];
    lc.index = 2;
    auto mc = a.models[0];
    mc.index = 1;
    mc.value.line = 2;
    mc.value.subcurves = {1};
    auto sc = a.subcurves[0];
    sc.index = 1;
    sc.value.model = 1;
    for (auto& v : a.vertices)
        v.value.subcurves.push_back(1);
    a.subcurves.push_back(sc);
    a.models.push_back(mc);
    lc.value.members = {{1, 1}};
    a.lines.push_back(lc);
    a.high_water[2] = a.high_water[3] = 1;
    a.high_water[5] = 2;
    holes.layers[0].specific = encode_vector_line_archive(a);
    std::swap(holes.layers[0].planes[0], holes.layers[0].planes[1]);
    auto p = holes.layers[0].planes[0];
    Writer refs;
    retas_test::vector_refs(refs, {2});
    p.specific = refs.data;
    holes.layers[0].planes.push_back(p);
    const std::vector repeat{cell(1, "x"), cell(1, "x")};
    check(timeline(repeat, [&](auto) { return holes; }) ==
              expected({tags({shape(1), place(1, 1), shape(3), place(2, 3)}),
                        tags({remove(1), remove(2), place(1, 1), place(2, 2)})}),
          "cache preserves native continuous-ID replay including an internal ID hole");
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
void source(const std::filesystem::path& dir, std::string filename, std::string number, DocumentData data = frame(),
            int position = 0) {
    write_file_atomic(dir / filename, encode_cel(data));
    CelFolderIndex index;
    if (std::filesystem::exists(dir / "cfinfo.cf6"))
        index = load_native_cel_folder_index(read_file(dir / "cfinfo.cf6"));
    index.entries.push_back({filename, number, position});
    write_file_atomic(dir / "cfinfo.cf6", save_native_cel_folder_index(index));
}
void put(ScoreDocument& d, ScoreBank bank, int column, int at, std::string text) {
    d.set_exposure(bank, std::size_t(column), std::size_t(at), 1, ascii(text));
}
void filesystem(const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, settings("CUT"));
    const auto key = root->directory() / "Key Animation", between = root->directory() / "Inbetween";
    source(key / "A", "wrong999.cel", "1", frame(), 999);
    source(key / "A", "second.cel", "1", frame(f::paint_source()), -3);
    source(key / "A", "case.cel", "1A", frame(f::paint_source()));
    source(key / "B", "b.cel", "1", frame(f::paint_source()));
    source(between / "A", "numeric.cel", "0002b", frame());
    root->expand_children();
    auto d = score(4, 2);
    put(d, ScoreBank::Primary, 0, 0, "1");
    put(d, ScoreBank::Primary, 1, 0, "1");
    put(d, ScoreBank::Derived, 0, 0, "x2B");
    const auto before = encode_score(d.data());
    const auto gen = d.state_generation();
    const auto cf = read_file(key / "A/cfinfo.cf6");
    const auto out = parent / "OUT";
    std::filesystem::create_directories(out / "CUT");
    write_file_atomic(out / "CUT/keep", ascii("keep"));
    const auto result = export_score_swf(d, *root, out, {true, true});
    check(result.size() == 4 && result[0].path == out / "CUT/-Key/A/A.swf" &&
              result[1].path == out / "CUT/-Key/B/B.swf" && result[2].path == out / "CUT/A/A.swf" &&
              !result[3].generated,
          "all columns and both banks use native output names/order");
    check(read_file(result[0].path) == expected({tags({shape(), place(1, 1)}), {}, {}, {}}),
          "first stored CF06 number wins despite filename/position and duplicate row");
    check(read_file(result[2].path) == read_file(result[0].path),
          "numeric Inbetween number lookup ignores case and zero padding");
    check(read_file(out / "CUT/keep") == ascii("keep"), "existing output directory content survives");
    check(encode_score(d.data()) == before && d.state_generation() == gen && read_file(key / "A/cfinfo.cf6") == cf,
          "core export preserves Score/history and CF06 bytes");
    auto exact = d.data();
    exact.primary_layers[0].cells[0] = cell(1, "1a");
    exact.primary_layers[1].field = 0;
    ScoreDocument case_sensitive(exact);
    auto skipped = export_score_swf(case_sensitive, *root, parent / "CASE", {true, false});
    check(!skipped[0].generated && skipped[0].path == parent / "CASE/CUT/-Key/A/A.swf" && skipped[1].path.empty() &&
              !std::filesystem::exists(parent / "CASE"),
          "exact number case mismatch and disabled column create no directories");
    // Common BG wins over a same-named Key child, including its numeric mode.
    std::filesystem::create_directory(key / "BG");
    source(key / "BG", "key.cel", "1", frame(f::paint_source()));
    source(root->directory() / "BG", "common.cel", "1", frame());
    root->clear_children();
    root->expand_children();
    auto common = score();
    common.rename_layer(0, ascii("bG"));
    put(common, ScoreBank::Primary, 0, 0, "1");
    auto bg = export_score_swf(common, *root, parent / "BGOUT", {true, false});
    check(read_file(bg[0].path) == expected({tags({shape(), place(1, 1)}), {}, {}, {}}),
          "common group precedes same-named Key group");
    common.rename_layer(0, ascii("Layout"));
    check(!export_score_swf(common, *root, parent / "LOOUT", {true, false})[0].generated,
          "Layout never participates in source selection");
    auto bg_number = score();
    bg_number.rename_layer(0, ascii("BG"));
    put(bg_number, ScoreBank::Derived, 0, 0, "0001");
    check(!export_score_swf(bg_number, *root, parent / "BGEXACT", {false, true})[0].generated,
          "common BG stays exact even in Derived bank");
    std::filesystem::create_directory(key / "-LO");
    source(key / "-LO", "key.cel", "0001", frame());
    root->clear_children();
    root->expand_children();
    auto special = score();
    special.rename_layer(0, ascii("-LO"));
    put(special, ScoreBank::Primary, 0, 0, "1");
    check(!export_score_swf(special, *root, parent / "KEYSPECIAL", {true, false})[0].generated,
          "special-name Key child stays exact despite its added Layout flag");
    // Parse dots in labels, not as filename extension; kind2's -BG stays numeric.
    auto second = CutFolderRoot::create(parent, settings("KIND2", 2));
    std::filesystem::create_directory(second->directory() / "-BG");
    source(second->directory() / "-BG", "source.cel", "2", frame());
    second->expand_children();
    auto k = score();
    k.rename_layer(0, ascii("-bg"));
    put(k, ScoreBank::Derived, 0, 0, "1.2");
    auto kresult = export_score_swf(k, *second, parent / "K2OUT", {true, false});
    check(kresult.size() == 1 && kresult[0].bank == ScoreBank::Derived && kresult[0].generated &&
              kresult[0].path == parent / "K2OUT/KIND2/-BG/-BG.swf",
          "kind2 forces Derived and numeric -BG, parsing rightmost run in dotted label");
    // Prior output is unchanged when the entire column is missing.
    auto missing = score();
    put(missing, ScoreBank::Primary, 0, 0, "nope");
    write_file_atomic(out / "CUT/-Key/A/A.swf", ascii("old"));
    check(!export_score_swf(missing, *root, out, {true, false})[0].generated &&
              read_file(out / "CUT/-Key/A/A.swf") == ascii("old"),
          "no initialized root leaves prior output byte-identical");
    std::stop_source stop;
    stop.request_stop();
    reject([&] { export_score_swf(d, *root, out, {true, true}, {}, stop.get_token()); },
           "cancelled export rejects without publication");
    // Output aliases are rejected before publishing any earlier column.
    const auto alias = parent / "ALIAS/CUT/-Key/B/B.swf";
    std::filesystem::create_directories(alias.parent_path());
    std::filesystem::create_hard_link(key / "B/b.cel", alias);
    const auto source_before = read_file(key / "B/b.cel");
    reject([&] { export_score_swf(d, *root, parent / "ALIAS", {true, false}); },
           "output hardlink to later source rejects");
    check(!std::filesystem::exists(parent / "ALIAS/CUT/-Key/A/A.swf") && read_file(key / "B/b.cel") == source_before,
          "alias preflight protects later source before first publication");
    std::filesystem::create_directory(parent / "real");
    std::filesystem::create_directory_symlink(parent / "real", parent / "link");
    reject([&] { export_score_swf(d, *root, parent / "link", {true, false}); }, "ancestor output symlink rejects");
    // A second decoder error retains first successful atomic output.
    auto codecs = default_batch_image_codecs();
    const auto original = codecs.find("cel")->decode;
    int calls{};
    for (auto& codec : codecs.formats)
        if (std::ranges::find(codec.extensions, "cel") != codec.extensions.end())
            codec.decode = [&](auto ext, auto bytes, auto token) {
                if (++calls == 2)
                    throw std::runtime_error("injected second decode failure");
                return original(ext, bytes, token);
            };
    reject([&] { export_score_swf(d, *root, parent / "PARTIAL", {true, false}, codecs); },
           "later decoder failure propagates");
    check(std::filesystem::exists(parent / "PARTIAL/CUT/-Key/A/A.swf") &&
              !std::filesystem::exists(parent / "PARTIAL/CUT/-Key/B/B.swf"),
          "later failure retains earlier output only");
    auto io = default_batch_image_codecs();
    const auto io_decode = io.find("cel")->decode;
    int io_calls{};
    for (auto& codec : io.formats)
        if (std::ranges::find(codec.extensions, "cel") != codec.extensions.end())
            codec.decode = [&](auto ext, auto bytes, auto token) {
                if (++io_calls == 2)
                    write_file_atomic(parent / "IOFAIL/CUT/-Key/B", ascii("blocking file"));
                return io_decode(ext, bytes, token);
            };
    reject([&] { export_score_swf(d, *root, parent / "IOFAIL", {true, false}, io); },
           "later directory creation failure propagates");
    check(std::filesystem::exists(parent / "IOFAIL/CUT/-Key/A/A.swf") &&
              read_file(parent / "IOFAIL/CUT/-Key/B") == ascii("blocking file"),
          "actual later I/O failure preserves prior file and unrelated blocking file");
    auto cancelled = default_batch_image_codecs();
    const auto cancel_decode = cancelled.find("cel")->decode;
    std::stop_source midway;
    for (auto& codec : cancelled.formats)
        if (std::ranges::find(codec.extensions, "cel") != codec.extensions.end())
            codec.decode = [&](auto ext, auto bytes, auto token) {
                auto loaded = cancel_decode(ext, bytes, token);
                midway.request_stop();
                return loaded;
            };
    reject([&] { export_score_swf(d, *root, parent / "CANCEL", {true, false}, cancelled, midway.get_token()); },
           "cancellation after decoding prevents publication");
    check(!std::filesystem::exists(parent / "CANCEL"), "cancelled generation creates no output directories");
    const auto victim = key / "A/wrong999.cel", park = key / "A/parked.cel";
    std::filesystem::rename(victim, park);
    std::filesystem::create_symlink(park, victim);
    reject([&] { export_score_swf(d, *root, parent / "SOURCE_LINK", {true, false}); },
           "indexed source symlink rejects before export");
    std::filesystem::remove(victim);
    std::filesystem::rename(park, victim);
    // Source changes during a codec callback cannot redirect snapshotted columns.
    auto mutate = default_batch_image_codecs();
    const auto decode = mutate.find("cel")->decode;
    bool changed{};
    for (auto& codec : mutate.formats)
        if (std::ranges::find(codec.extensions, "cel") != codec.extensions.end())
            codec.decode = [&](auto ext, auto bytes, auto token) {
                if (!changed) {
                    changed = true;
                    d.rename_layer(1, ascii("none"));
                }
                return decode(ext, bytes, token);
            };
    const auto frozen = export_score_swf(d, *root, parent / "SNAPSHOT", {true, false}, mutate);
    check(frozen.size() == 2 && frozen[1].generated, "callbacks cannot redirect snapshotted later columns");
    root->close();
    second->close();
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
void cli(const std::string& exe, const std::filesystem::path& parent) {
    auto root = CutFolderRoot::create(parent, settings("CLI"));
    const auto metadata = root->archive_path(), dir = root->directory();
    source(dir / "Key Animation/A", "source.cel", "1");
    source(dir / "Inbetween/A", "source.cel", "1");
    root->close();
    auto d = score();
    put(d, ScoreBank::Primary, 0, 0, "1");
    put(d, ScoreBank::Derived, 0, 0, "1");
    const auto path = dir / "CLI.sxf";
    d.save(path);
    const auto input = std::string(path.string()), out = std::string((parent / "CLI_OUT").string());
    const auto old = read_file(path);
    auto r = run(exe, {input, out, "score-export-swf", "--swf-key", "1", "--swf-inbetween", "1"});
    const auto columns = r["columns"];
    check(columns.size() == 2 && columns[0]["generated"].get<bool>() && columns[1]["generated"].get<bool>(),
          "actual CLI completes both timeline banks");
    check(read_file(parent / "CLI_OUT/CLI/-Key/A/A.swf") == expected({tags({shape(), place(1, 1)}), {}, {}, {}}) &&
              read_file(path) == old,
          "actual CLI publishes exact timeline and preserves SXF");
    run(exe, {input, out, "score-export-swf", "--swf-key", "1"}, false);
    run(exe, {input, out, "score-export-swf", "--swf-key", "2", "--swf-inbetween", "1"}, false);
    run(exe, {input, out, "score-export-swf", "--swf-key", "1", "--swf-inbetween", "1", "--steps", "1"}, false);
    run(exe, {input, "-", "score-export-swf", "--swf-key", "1", "--swf-inbetween", "1"}, false);
    auto bad = d.data();
    bad.general.fps = 256;
    ScoreDocument fps(bad);
    fps.save(path);
    run(exe, {input, out, "score-export-swf", "--swf-key", "1", "--swf-inbetween", "1"}, false);
    d.save(path);
    std::filesystem::create_directory(parent / "PLAIN");
    d.save(parent / "PLAIN/plain.sxf");
    run(exe,
        {std::string((parent / "PLAIN/plain.sxf").string()), out, "score-export-swf", "--swf-key", "1",
         "--swf-inbetween", "1"},
        false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        encoding();
        filesystem(temp.path());
        if (argc > 1)
            cli(test_cli::executable(argv[1]), temp.path());
        std::cout << checks << " Score SWF core/CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Score SWF after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
