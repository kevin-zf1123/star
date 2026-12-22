#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder_root.hpp"
#include "retas/document.hpp"
#include "retas/cut_folder.hpp"
#include "retas/retas_resources.hpp"
#include "retas/tga.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_hook {
std::size_t forbidden{}, cancel_size{}, cancel_at{}, seen{};
std::stop_source* stop{};
bool fired{};
}  // namespace allocation_hook
void* operator new(std::size_t n) {
    if (allocation_hook::forbidden && n >= allocation_hook::forbidden) {
        allocation_hook::fired = true;
        throw std::bad_alloc();
    }
    if (allocation_hook::stop && n == allocation_hook::cancel_size &&
        ++allocation_hook::seen == allocation_hook::cancel_at) {
        allocation_hook::fired = true;
        allocation_hook::stop->request_stop();
        allocation_hook::stop = nullptr;
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class E = std::exception, class F> void rejects(F action, const char* why) {
    bool caught{};
    try {
        action();
    } catch (const E&) {
        caught = true;
    }
    check(caught, why);
}
std::uint64_t bits(double value) {
    return std::bit_cast<std::uint64_t>(value);
}
Bytes hex(const char* text) {
    const auto bytes = test_cli::unhex(text);
    return {bytes.begin(), bytes.end()};
}
CutFolderRootLoadSettings settings() {
    CutFolderRootLoadSettings out;
    out.model_root = "C:\\CUT";
    out.image_extensions = {"tga", "bmp"};
    for (std::size_t i = 0; i < 9; ++i)
        out.category_names[i] = ascii("Label" + std::to_string(i));
    return out;
}
Mn6Model model(std::string_view path, std::int32_t flag = 1) {
    Mn6Model out;
    out.image_path = ascii(path);
    out.relative_path_flag = flag;
    return out;
}
Bytes tga() {
    Raster image(2, 2);
    image.set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 68));
    return encode_tga(image, {true, 32});
}
void save(const Path& path, const Mn6Archive& archive) {
    write_file_atomic(path, encode_mn6_archive(archive));
}
Bytes management(std::int32_t dpi = 72) {
    auto bytes = make_management_file();
    for (auto [tag, value] : {std::pair{1u, 320}, std::pair{2u, 240}, std::pair{3u, dpi}, std::pair{4u, 25}})
        set_management_integer(bytes, tag, value);
    for (auto [tag, text] :
         {std::pair{5u, "Project"}, std::pair{6u, "Scene"}, std::pair{8u, "Cut"}, std::pair{7u, "Take"}})
        set_management_string(bytes, tag, text);
    return bytes;
}
void projection(const Path& directory) {
    const auto opts = settings();
    auto raw = make_mn6_archive(1, {});
    raw.version = 0x1fe;
    raw.info.field_34 = 999;
    raw.info.text_04 = Bytes{'A', 0, 'B'};
    raw.info.text_10 = ascii("D\rE");
    raw.info.scalar_suffix = {1};
    raw.info.base.lengths[0] = {bits(123), 0xfffffffeu, bits(0)};
    raw.info.base.dpi_bits = bits(72);
    raw.info.base.lengths[6].dpi_bits = 0x7ff8000000000001ull;
    raw.info.base.suffix = {2};
    raw.tail = {3};
    auto& category = raw.categories[0][0];
    category.name = ascii("wire");
    category.second_text = ascii("S\rT");
    category.children.push_back({ascii("C\rD"), -4, Bytes{'E', 0, 'F'}, 77, {9}});
    category.suffix = {8};
    raw.categories[0][1].kind = 99;
    raw.categories[0][1].name = ascii("Custom");
    raw.pencil_groups.clear();
    const auto path = directory / "project.mn6";
    save(path, raw);
    const auto original = read_file(path);
    auto root = CutFolderRoot::load(path, opts);
    const auto& state = root.archive();
    check(!root.dirty() && root.management_path().empty(), "fresh MN6 root clean andkind1 has no MNG companion");
    check(state.version == 0x100 && state.info.field_34 == 999,
          "runtime projection canonical version preserves read scalar");
    check(state.info.text_04 == ascii("A") && state.info.text_10 == ascii("D\r\n"),
          "independent native C-prefix/CR root strings");
    check(state.info.base.lengths[0] == Mn6Length{bits(123), 0, bits(144)} &&
              state.info.base.lengths[6].dpi_bits == bits(144) && state.info.base.dpi_bits == bits(72),
          "Length reader conditional fields remain independent of later main DPI");
    check(state.categories[0][0].name == ascii("Label0") && state.categories[0][1].name == ascii("Custom"),
          "known kinds get supplied labels, other kinds retain decoded wire name");
    check(state.categories[0][0].second_text == ascii("S\r\n") &&
              state.categories[0][0].children[0].first_text == ascii("C\r\n") &&
              state.categories[0][0].children[0].second_text == ascii("E"),
          "category and child strings project before label replacement");
    check(state.tail.empty() && state.info.scalar_suffix.empty() && state.info.base.suffix.empty() &&
              state.categories[0][0].children[0].suffix.empty(),
          "runtime projection drops raw suffixes");
    check(state.pencil_groups.size() == 1 && state.pencil_groups[0].canvas_width == 640,
          "zero pencil group count creates one empty640x480 group");
    root.close();
    check(read_file(path) == original, "clean Close performs no metadata publication");
    auto canonical = CutFolderRoot::load(path, opts);
    canonical.save();
    const auto wire = decode_mn6_archive(read_file(path));
    check(wire.info.text_10 == ascii("D\r") && wire.categories[0][0].children[0].first_text == ascii("C\r"),
          "Save applies native newline encoding throughout loaded fields");
    raw.pencil_groups.resize(6);
    Mn6Stroke stroke;
    stroke.coordinate_width = 4;
    stroke.points = {{-1, 7}, {65535, 0}};
    raw.pencil_groups[0].canvas_width = 111;
    raw.pencil_groups[0].canvas_height = -9;
    raw.pencil_groups[0].strokes = {stroke};
    stroke.points = {{65536, -1}};
    raw.pencil_groups[1].strokes = {stroke};
    save(path, raw);
    auto pencils = CutFolderRoot::load(path, opts);
    check(pencils.archive().pencil_groups.size() == 6 && pencils.archive().pencil_groups[0].canvas_width == 640,
          "all positive groups retained while stored canvas dimensions ignored");
    pencils.save();
    const auto narrowed = decode_mn6_archive(read_file(path));
    check(narrowed.pencil_groups[0].strokes[0].coordinate_width == 2 &&
              narrowed.pencil_groups[0].strokes[0].points[0] == Mn6Point{65535, 7},
          "native signed <=65535 gate narrows negative wire points");
    check(narrowed.pencil_groups[1].strokes[0].coordinate_width == 4 &&
              narrowed.pencil_groups[1].strokes[0].points[0] == Mn6Point{65536, -1},
          "a coordinate above65535 selects signed32 for entire stroke");
    check(pencils.archive().pencil_groups[0].strokes[0].points[0].x == -1,
          "canonical Save does not mutate live signed coordinates");
}
void mng_and_admission(const Path& directory) {
    const auto opts = settings();
    const auto path = directory / "root.MNG";
    write_file_atomic(path, management());
    const auto raw = read_file(path);
    auto root = CutFolderRoot::load(path, opts);
    const auto& info = root.archive().info;
    const auto& b = info.base;
    check(info.kind == 2 && info.field_34 == 24 && info.field_38 == 25 && info.field_54 == 0 &&
              info.paper_name.empty() && info.text_48.empty(),
          "independent MNG RootInfo defaults");
    check(info.text_04 == ascii("Project") && info.text_10 == ascii("Scene") && info.text_1c == ascii("Cut") &&
              info.text_28 == ascii("Take"),
          "MNG5/6/8/7 order");
    constexpr double values[]{720, 540, 0, 0, 320, 240, 0, 0, 0, 0, 2.2, 1.65, 2.2, 1.65, 720, 540};
    for (std::size_t i = 0; i < 16; ++i)
        check(b.lengths[i] == Mn6Length{bits(values[i]), i >= 6 && i < 14 ? 1u : 0u, bits(i == 4 || i == 5 ? 72 : 144)},
              "independent complete MNG profile2 Length oracle");
    check(b.frame_mode == 1 && b.flags == 0 && b.dpi_bits == bits(72) && b.dialog_dpi_bits == bits(144) &&
              b.scale_bits == bits(100),
          "MNG frame1/flags0/main72/dialog144/scale100");
    check(root.archive_path() == directory / "root.mn6" && !std::filesystem::exists(root.archive_path()) &&
              read_file(path) == raw,
          "MNG load binds companion without creating metadata");
    root.save();
    check(std::filesystem::exists(directory / "root.mn6"), "explicit MNG Save materializes same-stem MN6");
    write_file_atomic(path, management(0));
    auto zero = CutFolderRoot::load(path, opts);
    check(zero.archive().info.base.dpi_bits == bits(0) && zero.archive().info.base.lengths[4].dpi_bits == bits(144),
          "nonpositive MNG DPI retained separately from Length fallback");
    const auto admission_dir = directory / "admit";
    std::filesystem::create_directory(admission_dir);
    write_file_atomic(admission_dir / "broken.mng", ascii("not tags"));
    auto selected = admit_cut_folder_root(admission_dir, opts);
    check(selected.kind == 2 && selected.selected_path.filename() == "broken.mng" && selected.error.empty(),
          "MNG-only admission does not parse selected file");
    write_file_atomic(admission_dir / "bad.mn6", ascii("bad"));
    selected = admit_cut_folder_root(admission_dir, opts);
    check(selected.kind == 0 && selected.selected_path.filename() == "bad.mn6" && !selected.error.empty(),
          "bad selected MN6 blocks MNG fallback and retains selected path");
    auto unusual = make_mn6_archive(7, {});
    save(admission_dir / "bad.mn6", unusual);
    check(admit_cut_folder_root(admission_dir, opts).kind == 7, "admission returns native kind beyond UI1/2 gate");
    save(admission_dir / "other.mn6", make_mn6_archive(2, {}));
    Path last;
    for (const auto& item : std::filesystem::directory_iterator(admission_dir))
        if (item.path().extension() == ".mn6")
            last = item.path();
    selected = admit_cut_folder_root(admission_dir, opts);
    check(selected.selected_path == last, "last visible MN6 in host discovery order wins");
    auto kind2 = CutFolderRoot::load(last, opts);
    Path first;
    for (const auto& item : std::filesystem::directory_iterator(admission_dir))
        if (item.path().extension() == ".mng") {
            first = item.path();
            break;
        }
    check(kind2.management_path() == first, "nonkind1 binds first visible MNG without parsing or stem match");
}
void model_binding(const Path& directory) {
    auto opts = settings();
    auto raw = make_mn6_archive(1, {});
    raw.selected_model = 99;
    const auto ordinary = tga();
    write_file_atomic(directory / "a.tga", ordinary);
    write_file_atomic(directory / "bad.tga", ascii("bad"));
    write_file_atomic(directory / "unknown.zzz", ordinary);
    std::filesystem::create_directory(directory / "folder");
    Raster one(1, 1);
    one.set_pixel(0, 0, Pixel::rgba8(3, 2, 1, 255));
    ModelThumbnail thumbnail{1, 1, 32, one};
    const auto resource = store_model_thumbnail(ascii("bad base bytes"), thumbnail);
    write_file_atomic(directory / "cached.bmp", resource);
    Bytes broken = hex("00000a000000000000000000010001002000");
    const RetasResourceUpdate update{0xff07, broken};
    write_file_atomic(directory / "broken.tga", rewrite_retas_resource_archive(ordinary, {&update, 1}));
    const auto cel = hex(
        "4343454c01000000002500010000001f0000001b010000000001000000010000002040620000000000000000000003000000000000001000000001ffffff85100400006a756e6b");
    check(cel.size() == 71, "independent CEL classification+preview fixture");
    write_file_atomic(directory / "image.cel", cel);
    write_file_atomic(directory / "probe-fail.cel", std::span(cel).first(47));
    auto no_preview = cel;
    no_preview[11] = 2;
    write_file_atomic(directory / "no-preview.cel", no_preview);
    raw.models = {model("a.tga"),          model("missing.tga"),   model("unknown.zzz"), model("folder"),
                  model("bad.tga"),        model("cached.bmp"),    model("broken.tga"),  model("image.cel"),
                  model("probe-fail.cel"), model("no-preview.cel")};
    raw.models[0].text_54 = Bytes{'A', 0, 'B'};
    raw.models[0].text_60 = ascii("D\rE");
    raw.models[0].field_78 = 0x11223344;
    raw.models[0].field_84 = -7;
    const auto path = directory / "models.mn6";
    save(path, raw);
    const auto original_archive = read_file(path);
    auto root = CutFolderRoot::load(path, opts);
    check(root.archive().models.size() == 9 && root.model_bindings().size() == 9 && root.model_failures().size() == 1 &&
              root.model_failures()[0].source_index == 6,
          "malformed FF07 skips only its well-framed model and compacts arrays");
    check(root.archive().selected_model == 99, "selected index is not clamped after skipped model");
    const auto& bindings = root.model_bindings();
    check(bindings[0].native_path == "C:\\CUT\\a.tga" && bindings[0].image && bindings[0].generated &&
              bindings[0].thumbnail && bindings[0].thumbnail->width == 96,
          "actual source generation binds and retains thumbnail");
    check(read_file(directory / "a.tga") != ordinary &&
              read_model_thumbnail(read_file(directory / "a.tga"), ModelThumbnailContainer::Generic).has_value(),
          "load publishes generated source FF07");
    check(read_file(path) == original_archive && !root.dirty(), "source writeback does not publish or dirty MN6");
    check(bindings[1].native_path.empty() && !bindings[1].thumbnail, "missing model clears usable path");
    check(!bindings[2].image && bindings[2].native_path == "C:\\CUT\\unknown.zzz",
          "unknown extension retains binding without image classification");
    check(!bindings[3].image && !bindings[3].native_path.empty(), "ordinary directory retains usable path");
    check(!bindings[4].image && !bindings[4].native_path.empty() && !bindings[4].thumbnail,
          "generic generation failure retains model/path and clears image kind");
    check(bindings[5].image && bindings[5].thumbnail && !bindings[5].generated,
          "registered extension uses FF07 even when base bytes cannot decode");
    check(bindings[6].image && bindings[6].layered && bindings[6].thumbnail && !bindings[6].generated,
          "CEL classifier then first key1 fast reader bypasses corrupt Base/layer body");
    check(!bindings[7].image && !bindings[7].thumbnail && !bindings[7].native_path.empty(),
          "CEL classification failure prevents thumbnail read");
    check(bindings[8].image && !bindings[8].thumbnail, "CEL missing key1 never generates full image");
    check(root.archive().models[0].text_54 == ascii("A") && root.archive().models[0].text_60 == ascii("D\r\n") &&
              root.archive().models[0].field_78 == 0x11223344 && root.archive().models[0].field_84 == -7,
          "model native strings and complete32-bit colors/scalars");
    root.save();
    const auto saved = decode_mn6_archive(read_file(path));
    check(saved.models[0].image_path == ascii("a.tga") && saved.models[0].relative_path_flag == 1 &&
              saved.models[1].image_path.empty() && saved.models[1].relative_path_flag == 0,
          "Save serializes usable binding paths rather than original wire references");
    const auto moved = std::move(root);
    check(moved.model_bindings().size() == 9 && moved.archive().models.size() == 9,
          "move retains aligned bindings and metadata");
    const auto read_only = directory / "readonly.tga";
    write_file_atomic(read_only, ordinary);
    std::filesystem::permissions(read_only, std::filesystem::perms::owner_read);
    raw.models = {model("readonly.tga")};
    save(path, raw);
    auto ro = CutFolderRoot::load(path, opts);
    check(ro.model_bindings()[0].thumbnail && ro.model_bindings()[0].write_suppressed &&
              read_file(read_only) == ordinary,
          "readonly model generates but suppresses source writeback");
    std::filesystem::permissions(read_only, std::filesystem::perms::owner_all);
    const auto zero = directory / "thin.tga";
    write_file_atomic(zero, encode_tga(Raster(1000, 1), {true, 32}));
    raw.models = {model("thin.tga")};
    save(path, raw);
    auto thin = CutFolderRoot::load(path, opts);
    check(thin.model_bindings()[0].thumbnail && !thin.model_bindings()[0].thumbnail->image &&
              thin.model_bindings()[0].write_suppressed,
          "zero thumbnail retained while unsafe source publication suppresses");
    opts.model_root = "C:\\";
    raw.models = {model("C:\\cached.bmp", 0)};
    save(path, raw);
    check(CutFolderRoot::load(path, opts).model_bindings()[0].thumbnail.has_value(),
          "portable mapping accepts a native drive root with its existing delimiter");
    opts = settings();
    opts.model_locations = {{"E:\\external.bmp", directory / "cached.bmp"}, {"C:\\CUT\\a.tga", {}}};
    raw.models = {model("E:\\external.bmp", 0), model("a.tga")};
    save(path, raw);
    auto mapped = CutFolderRoot::load(path, opts);
    check(mapped.model_bindings()[0].native_path == "E:\\external.bmp" && mapped.model_bindings()[0].thumbnail &&
              mapped.model_bindings()[1].native_path.empty(),
          "explicit external mapping and unusable-path override stay separate from classification");
    mapped.save();
    check(decode_mn6_archive(read_file(path)).models[0].image_path == ascii("E:\\external.bmp"),
          "external binding serializes with absolute flag0");
}
void cli(const std::string& executable, const Path& directory) {
    const auto q = [](const Path& p) { return std::string(p.string()); };
    test_cli::Arguments flags{"--model-root", "C:\\CUT"};
    for (int i = 0; i < 9; ++i)
        flags << "--mn6-label-hex" << test_cli::hex("Label" + std::to_string(i));
    const auto run = [&](const Path& input, const std::string& op, test_cli::Arguments extra = {},
                         bool success = true) {
        test_cli::Arguments args{q(input), "-", op};
        args << flags << extra;
        const auto p = test_cli::invoke(executable, args);
        check((p.code == 0) == success, p.error.c_str());
        const auto bytes = p.out;
        if (!success) {
            check(bytes.empty(), "failed root CLI publishes no partial JSON");
            return nlohmann::json{};
        }
        const auto json = nlohmann::json::parse(bytes);
        check(json.is_object(), "root CLI emits complete JSON");
        return json;
    };
    const auto path = directory / "cli.mn6";
    auto raw = make_mn6_archive(1, {});
    raw.models = {model("cli.tga")};
    save(path, raw);
    write_file_atomic(directory / "cli.tga", tga());
    const auto opened = run(path, "cut-root-load", {"--cf6-image-extension", "tga"});
    check(opened["model_bindings"].size() == 1 && opened["model_bindings"][0]["generated"].get<bool>(),
          "actual CLI connects model image generation");
    check(!opened["dirty"].get<bool>(), "CLI load starts clean");
    run(path, "cut-root-save", {"--cf6-image-extension", "tga"});
    check(decode_mn6_archive(read_file(path)).models[0].image_path == ascii("cli.tga"),
          "CLI Save publishes native relative reference");
    check(run(directory, "cut-root-admit")["kind"].get<int>() == 1, "CLI admission loads actual selected MN6");
    run(path, "cut-root-load", {"--mn6-kind", "1"}, false);
    const auto first = directory / "mapped-first.tga", second = directory / "mapped-second.tga";
    write_file_atomic(first, tga());
    write_file_atomic(second, tga());
    raw.models = {model("E:\\first.tga", 0), model("E:\\second.tga", 0), model("cli.tga")};
    const auto mapped_path = directory / "mapped.mn6";
    save(mapped_path, raw);
    test_cli::Arguments mappings{"--cf6-image-extension", "tga",    "--model-location",
                                 "E:\\first.tga",         q(first), "--model-location",
                                 "E:\\second.tga",        q(second)};
    const auto two = run(mapped_path, "cut-root-load", mappings)["model_bindings"];
    check(two.size() == 3 && two[0]["host_path"].get<std::string>() == q(first) &&
              two[1]["host_path"].get<std::string>() == q(second) && two[0]["generated"].get<bool>() &&
              two[1]["generated"].get<bool>(),
          "actual CLI accepts two mappings and generates both source thumbnails");
    mappings << "--model-location" << "e:\\FIRST.tga" << "" << "--model-location" << "C:\\CUT\\cli.tga" << ""
             << "--model-location" << "c:\\cut\\CLI.tga" << q(directory / "cli.tga");
    const auto duplicates = run(mapped_path, "cut-root-save", mappings)["model_bindings"];
    check(duplicates[0]["host_path"].get<std::string>() == q(first) && duplicates[0]["thumbnail"].get<bool>(),
          "case-insensitive duplicate native mappings retain the first usable entry");
    check(duplicates[2]["path"].get<std::string>().empty() && !duplicates[2]["thumbnail"].get<bool>(),
          "first empty-host mapping overrides both later mappings and root fallback");
    const auto mapped_wire = decode_mn6_archive(read_file(mapped_path));
    check(mapped_wire.models[0].image_path == ascii("E:\\first.tga") && mapped_wire.models[0].relative_path_flag == 0 &&
              mapped_wire.models[2].image_path.empty(),
          "actual CLI saves external and unavailable model references from bindings");
    const auto unrelated = test_cli::invoke(
        executable, test_cli::Arguments{q(path), "-", "mn6-info", "--model-location", "E:\\first.tga", q(first)});
    check(unrelated.code != 0 && unrelated.error.contains("Option does not belong"),
          "repeatable location flag remains registered for unrelated-operation rejection");
    check(unrelated.out.empty(), "unrelated command rejects mapping before emitting JSON");
}
void budgets(const Path& directory) {
    auto opts = settings();
    auto raw = make_mn6_archive(1, {});
    for (auto& group : raw.categories)
        group.clear();
    raw.categories[0].resize(8);
    const auto path = directory / "limits.mn6";
    save(path, raw);
    opts.category_names[0] = Bytes(65535, 'L');
    CelFolderBudget memory{0, retas::capacity::bytes - 400000};
    rejects<std::length_error>([&] { CutFolderRoot::load(path, opts, memory); },
                               "repeated long resource labels share cumulative allocation admission");
    opts = settings();
    opts.category_names[0] = Bytes(2 * 1024 * 1024, 0xff);
    opts.category_names[0][0] = 0;
    allocation_hook::fired = false;
    allocation_hook::forbidden = 1024 * 1024;
    auto prefix = CutFolderRoot::load(path, opts);
    allocation_hook::forbidden = 0;
    check(!allocation_hook::fired && prefix.archive().categories[0][0].name.empty(),
          "settings snapshot freezes resource C-prefix without copying unreachable huge suffix");
    opts = settings();
    opts.category_names[0] = Bytes(2 * 1024 * 1024, 'L');
    CelFolderBudget overlong;
    rejects<std::length_error>([&] { CutFolderRoot::load(path, opts, overlong); },
                               "overlong label rejects within a bounded prefix search");
    check(overlong.work == 48 + 65536,
          "label prefix scan admits at most65536 bytes before rejecting a huge non-NUL label");
    opts = settings();
    opts.model_locations.push_back({"D:\\" + std::string(200, 'x'), directory});
    CelFolderBudget work{retas::capacity::counter - 400, 0};
    rejects<std::length_error>([&] { CutFolderRoot::load(path, opts, work); },
                               "native mapping validation consumes shared character work");
    check(work.work == retas::capacity::counter - 400 + 48 + 9 * 19,
          "mapping budget rejects after root and all nine labels, before mapping allocation");
    opts = settings();
    opts.category_names[0] = Bytes(65535, 'L');
    const auto mng = directory / "cancel.mng";
    write_file_atomic(mng, management());
    std::stop_source stop;
    allocation_hook::fired = false;
    allocation_hook::seen = 0;
    allocation_hook::cancel_size = 65535;
    allocation_hook::cancel_at = 4;
    allocation_hook::stop = &stop;
    rejects([&] { CutFolderRoot::load(mng, opts, stop.get_token()); },
            "cancellation during MNG category factory refuses returned owner");
    allocation_hook::stop = nullptr;
    check(allocation_hook::fired && allocation_hook::seen == 4,
          "MNG cancellation hook reaches factory after settings and projected label copies");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const Path parent = temp.path();
        for (const auto name : {"projection", "mng", "models", "cli", "limits"})
            std::filesystem::create_directory(parent / name);
        projection(parent / "projection");
        mng_and_admission(parent / "mng");
        model_binding(parent / "models");
        budgets(parent / "limits");
        if (argc > 1)
            cli(test_cli::executable(argv[1]), parent / "cli");
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { CutFolderRoot::load(parent / "missing", settings(), stop.get_token()); },
                "cancelled load rejects before filesystem access");
        std::cout << checks << " CutFolder root load checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        allocation_hook::stop = nullptr;
        allocation_hook::forbidden = 0;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
