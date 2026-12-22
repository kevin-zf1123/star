#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "vector_raw_fixture.hpp"
#include "vector_load_expectations.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_width_region_fixture.hpp"
#include "vector_line_color_cut_fixture.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_extension_archive.hpp"
#include <bit>
#include <iostream>
#include <zlib.h>
namespace {
using namespace retas;
using namespace retas_test;
int checks{};
void check(bool v, const char* text) {
    ++checks;
    if (!v)
        throw std::runtime_error(text);
}
std::filesystem::path native(const std::string& p) {
    return test_cli::path(p);
}
std::string path(const std::filesystem::path& p) {
    return test_cli::utf8(p);
}
struct Run {
    int code;
    std::string out, error;
};
Run run(const std::string& exe, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args);
    return {p.code, p.out, p.error};
}
nlohmann::json success(const std::string& exe, const std::filesystem::path& input, const std::filesystem::path& output,
                       const std::string& op, const test_cli::Arguments& args) {
    auto r = run(exe, test_cli::Arguments{path(input), path(output), op} + args);
    if (r.code)
        throw std::runtime_error(r.error);
    auto json = nlohmann::json::parse(r.out);
    check(json.is_object() && r.error.empty(), "CLI publishes one success JSON and no stderr");
    auto o = json;
    check(o.at("geometry_changed").get<bool>() && o.at("modified_before_save").get<bool>() &&
              o.at("history_added").get<int>() == 0,
          "CLI native vector geometry reports dirty state and cleared history");
    return o;
}
Pixel png_sample(const Bytes& bytes, int depth, int x, int y, int width = 64, int height = 32) {
    Reader r(bytes);
    check(r.bytes(8) == Bytes{137, 80, 78, 71, 13, 10, 26, 10}, "mixed output CLI emits literal PNG signature");
    Bytes compressed;
    while (r.remaining()) {
        const auto n = r.u32();
        const auto name = r.bytes(4);
        auto data = r.bytes(n);
        r.u32();
        if (name == ascii("IHDR")) {
            Reader h(data);
            check(h.u32() == unsigned(width) && h.u32() == unsigned(height) && h.u8() == (depth == 64 ? 16 : 8) &&
                      h.u8() == 6,
                  "mixed output CLI emits correct RGBA8/16 dimensions");
        }
        if (name == ascii("IDAT"))
            compressed.insert(compressed.end(), data.begin(), data.end());
    }
    const auto stride = std::size_t(width * depth / 8 + 1);
    Bytes rows(stride * height);
    uLongf size = rows.size();
    uLong consumed = compressed.size();
    check(uncompress2(rows.data(), &size, compressed.data(), &consumed) == Z_OK && size == rows.size() &&
              consumed == compressed.size(),
          "mixed output PNG independently inflates its full payload");
    const auto row = std::size_t(y) * stride;
    check(rows[row] == 0, "mixed output PNG sample uses unfiltered row");
    const auto at = row + 1 + std::size_t(x) * depth / 8;
    if (depth == 32)
        return Pixel::rgba8(rows[at], rows[at + 1], rows[at + 2], rows[at + 3]);
    const auto word = [&](std::size_t n) { return std::uint16_t(unsigned(rows[at + n]) * 256 + rows[at + n + 1]); };
    return {word(0), word(2), word(4), word(6)};
}
void vector_png(const Bytes& bytes, int depth, bool shape = false, bool gradient = false, bool texture = false,
                int curve_row = 0, bool closed = false, bool corner = false, bool profile = false, int trimmed = 0,
                bool ruler_profile = false, bool stored_line = false, bool native_background = false) {
    Reader r(bytes);
    check(r.bytes(8) == Bytes{137, 80, 78, 71, 13, 10, 26, 10}, "actual vector CLI emits PNG signature");
    Bytes compressed;
    while (r.remaining()) {
        const auto n = r.u32();
        const auto name = r.bytes(4);
        auto data = r.bytes(n);
        r.u32();
        if (name == ascii("IHDR")) {
            Reader h(data);
            check(h.u32() == (shape ? 32 : 64) && h.u32() == 32 && h.u8() == (depth == 64 ? 16 : 8) && h.u8() == 6,
                  "actual vector CLI emits literal RGBA8/16 extent");
        }
        if (name == ascii("IDAT"))
            compressed.insert(compressed.end(), data.begin(), data.end());
    }
    const auto stride = std::size_t((shape ? 32 : 64) * depth / 8 + 1);
    Bytes rows(stride * 32);
    uLongf size = rows.size();
    uLong consumed = compressed.size();
    check(uncompress2(rows.data(), &size, compressed.data(), &consumed) == Z_OK && size == rows.size() &&
              consumed == compressed.size(),
          "actual vector CLI IDAT independently inflates completely");
    for (int y = 0; y < 32; ++y)
        check(rows[std::size_t(y) * stride] == 0, "explicit no-filter PNG keeps independent literal sample addressing");
    if (stored_line) {
        for (const auto& [x, y] : std::array{std::pair{5, 8}, std::pair{26, 8}, std::pair{16, 8}, std::pair{32, 16}}) {
            const bool empty = y == 16;
            const Bytes literal = depth == 64
                                      ? (empty ? (native_background ? Bytes{0, 0, 0, 0, 0, 0, 255, 255}
                                                                    : Bytes{255, 255, 255, 255, 255, 255, 0, 0})
                                               : Bytes{0, 0, 0, 0, 255, 255, 255, 255})
                                      : (empty ? (native_background ? Bytes{0, 0, 0, 255} : Bytes{255, 255, 255, 0})
                                               : Bytes{0, 0, 255, 255});
            const auto at = std::size_t(y) * stride + 1 + std::size_t(x) * (depth / 8);
            check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
                  "actual stored-Line PNG keeps descriptor extensions and native background family pixels");
        }
        return;
    }
    if (ruler_profile) {
        for (const auto& [x, y] : std::array{std::pair{5, 8}, std::pair{26, 8}, std::pair{48, 16}, std::pair{32, 16}}) {
            const bool red = x == 32;
            const Bytes literal =
                depth == 64 ? (red ? Bytes{255, 255, 0, 0, 0, 0, 255, 255} : Bytes{0, 0, 0, 0, 255, 255, 255, 255})
                            : (red ? Bytes{255, 0, 0, 255} : Bytes{0, 0, 255, 255});
            const auto at = std::size_t(y) * stride + 1 + std::size_t(x) * (depth / 8);
            check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
                  "actual Ruler PNG emits saved endpoint extensions and inherited circle color");
        }
        return;
    }
    if (trimmed) {
        for (int y : {8, 12}) {
            const bool red = y == 12 || trimmed > 0;
            const Bytes literal =
                depth == 64 ? (red ? Bytes{255, 255, 0, 0, 0, 0, 255, 255} : Bytes{255, 255, 255, 255, 255, 255, 0, 0})
                            : (red ? Bytes{255, 0, 0, 255} : Bytes{255, 255, 255, 0});
            const auto at = std::size_t(y) * stride + 1 + 16 * (depth / 8);
            check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
                  "actual CLI PNG distinguishes independent original forward/reverse body sample windows");
        }
        return;
    }
    if (profile) {
        for (const auto& [x, y] : std::array{std::pair{5, 16}, std::pair{26, 16}, std::pair{16, 12}}) {
            const bool red = y == 16;
            const Bytes literal =
                depth == 64 ? (red ? Bytes{255, 255, 0, 0, 0, 0, 255, 255} : Bytes{0, 0, 0, 0, 255, 255, 255, 255})
                            : (red ? Bytes{255, 0, 0, 255} : Bytes{0, 0, 255, 255});
            const auto at = std::size_t(y) * stride + 1 + std::size_t(x) * (depth / 8);
            check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
                  "actual PNG samples reach both stored quadratic endpoint overrides and blue Face");
        }
        return;
    }
    if (corner) {
        for (const auto& [x, y] : std::array{std::pair{8, 8}, std::pair{16, 8}, std::pair{16, 16}}) {
            const bool red = y == 8;
            const Bytes literal =
                depth == 64 ? (red ? Bytes{255, 255, 0, 0, 0, 0, 255, 255} : Bytes{255, 255, 255, 255, 255, 255, 0, 0})
                            : (red ? Bytes{255, 0, 0, 255} : Bytes{255, 255, 255, 0});
            const auto at = std::size_t(y) * stride + 1 + std::size_t(x) * (depth / 8);
            check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
                  "actual CLI renders stored NULL folded seam and transparent rectangle interior");
        }
        return;
    }
    const std::array samples = shape ? (closed ? std::array{std::pair{12, 4}, std::pair{12, 12}, std::pair{20, 12}}
                                               : std::array{std::pair{16, 16}, std::pair{16, 12}, std::pair{20, 12}})
                                     : std::array{std::pair{32, 16}, std::pair{12, 8}, std::pair{48, 16}};
    for (auto p : samples) {
        const bool red = shape ? (closed ? (p.second == 4 || p.first == 20) : p.second == 16) : p.first == 32;
        Bytes literal = depth == 64
                            ? (red ? Bytes{255, 255, 0, 0, 0, 0, 255, 255} : Bytes{0, 0, 0, 0, 255, 255, 255, 255})
                            : (red ? Bytes{255, 0, 0, 255} : Bytes{0, 0, 255, 255});
        if (gradient && !red) {
            if (depth == 32)
                literal = {std::uint8_t(p.first == 16 ? 123 : 59), 0, std::uint8_t(p.first == 16 ? 131 : 195), 255};
            else
                literal = {std::uint8_t(p.first == 16 ? 123 : 59),  255, 0,   0,
                           std::uint8_t(p.first == 16 ? 131 : 195), 255, 255, 255};
        }
        if (texture && !red)
            literal = depth == 64 ? Bytes{0, 0, 255, 255, 0, 0, 255, 255} : Bytes{0, 255, 0, 255};
        const auto at = std::size_t(p.second) * stride + 1 + std::size_t(p.first) * (depth / 8);
        check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
              "actual vector CLI PNG samples match independent primitive color literals");
    }
    if (curve_row) {
        const Bytes literal = depth == 64 ? Bytes{0, 0, 0, 0, 255, 255, 255, 255} : Bytes{0, 0, 255, 255};
        const auto at = std::size_t(curve_row) * stride + 1 + 16 * (depth / 8);
        check(std::equal(literal.begin(), literal.end(), rows.begin() + at),
              "actual CLI retains quadratic bulge/lens pixel absent from endpoint chord polygon");
    }
}

}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "production CLI executable supplied");
        test_cli::TemporaryDirectory dir;
        const std::string exe = test_cli::executable(argv[1]);
        auto file = [&](const std::string& name) { return native(dir.path() + "/" + name); };
        for (int depth : {32, 64})
            for (int kind : {0, 1, 2, 4}) {
                const auto input = file(std::format("lcol-{0}-{1}.cel", depth, kind)),
                           output = file(std::format("lcol-out-{0}-{1}.cel", depth, kind)),
                           png = file(std::format("lcol-{0}-{1}.png", depth, kind));
                Bytes leaf;
                if (kind == 2) {
                    auto g = decode_vector_gradation(vector_gradient_leaf());
                    g.faces = {0};
                    leaf = encode_vector_gradation(g);
                }
                if (kind == 4) {
                    auto t = decode_vector_texture(vector_texture_leaf(64));
                    t.faces = {0};
                    leaf = encode_vector_texture(t);
                }
                const auto source =
                    kind ? vector_paint_fixture(depth, 0x21200000, 0, 0, kind, leaf,
                                                kind == 2 ? vector_material_nodes() : std::vector<Bytes>{})
                         : vector_line_fixture(depth, 0x22100000, 0x21120001);
                write_file_atomic(input, source);
                auto expected = decode_cel(source);
                if (!kind) {
                    auto a = decode_vector_line_archive(expected.layers[0]);
                    a.lines[0].value.color = 0xffff0123456789abull;
                    expected.layers[0].specific = encode_vector_line_archive(a);
                } else {
                    auto a = decode_vector_paint_archive(expected.layers[0]);
                    a.faces[0].value.flags = 0x12340001;
                    a.faces[0].value.color = 0xffff0123456789abull;
                    a.faces[0].value.material = -1;
                    if (kind != 1) {
                        Writer lists;
                        vector_refs(lists, {0});
                        vector_refs(lists, {});
                        vector_refs(lists, {});
                        lists.u8(0xbe);
                        expected.layers[0].planes[0].specific = lists.data;
                        if (kind == 2) {
                            a.gradnodes.clear();
                            a.gradations.clear();
                            a.face_high_water[3] = 1;
                            a.face_high_water[4] = -1;
                        } else {
                            a.textures.clear();
                            a.face_high_water[5] = -1;
                        }
                    }
                    expected.layers[0].specific = encode_vector_paint_archive(a);
                }
                const auto r = run(exe, {path(input), path(output), "line-color", "--color64", "12340123456789ab",
                                         "--whole-vector", "1", "--color-rect", "15", "7", "1", "3"});
                const auto json = nlohmann::json::parse(r.out);
                check(
                    r.code == 0 && r.error.empty() && json.at("performed").get<bool>() &&
                        json.at("storage_changed").get<bool>() && json.at("history_recorded").get<bool>() &&
                        json.at("changed_records").get<int>() == 1 && read_file(output) == encode_cel(expected) &&
                        read_file(input) == source,
                    "actual LCOL process recolors Line/solid/gradient/texture with exact complete CEL, history and protected source bytes");
                test_cli::Arguments render{
                    path(output), path(png), "render", "--png-filter", "none", "--depth", test_cli::number(depth)};
                if (depth == 64)
                    render << "--png16";
                const auto rendered = run(exe, render);
                check(
                    rendered.code == 0 && rendered.error.empty() &&
                        png_sample(read_file(png), depth, 16, kind ? 12 : 8, 32, 24) ==
                            (depth == 64 ? Pixel{0x89ab, 0x4567, 0x0123, 0xffff} : Pixel::rgba8(0x89, 0x45, 0x01)),
                    "actual PNG8/16 consumer reaches full lowRGB precision after persistent vector recolor and material detachment");
                const auto same = run(exe, {path(output), path(output), "line-color", "--color64", "00000123456789ab"});
                const auto same_json = nlohmann::json::parse(same.out);
                check(
                    same.code == 0 && same.error.empty() && same_json.at("performed").get<bool>() &&
                        same_json.at("history_recorded").get<bool>() && !same_json.at("storage_changed").get<bool>() &&
                        read_file(output) == retas_test::load_expectation::file(encode_cel(expected)),
                    "actual same-path equal-color LCOL saves safely and reports accepted no-op history independently of storage change");
                const Bytes protected_bytes{7, 5, 3};
                for (const test_cli::Arguments options :
                     {test_cli::Arguments{}, test_cli::Arguments{"--color64", "badhex"},
                      test_cli::Arguments{"--color64", "ffff00000000ffff", "--whole-vector", "2"},
                      test_cli::Arguments{"--color64", "ffff00000000ffff", "--color-rect", "2147483647", "0", "1",
                                          "1"}}) {
                    write_file_atomic(output, protected_bytes);
                    const auto rejected =
                        run(exe, test_cli::Arguments{path(input), path(output), "line-color"} + options);
                    check(rejected.code != 0 && !rejected.error.empty() && read_file(output) == protected_bytes &&
                              read_file(input) == source,
                          "invalid LCOL public packet protects existing destination and source files");
                }
            }
        const test_cli::Arguments resolution{"--resolution-pixels",
                                             "48",
                                             "48",
                                             "--resolution-dpi",
                                             "288",
                                             "--image-width",
                                             "48",
                                             "0",
                                             "288",
                                             "--image-height",
                                             "48",
                                             "0",
                                             "288"};
        for (int depth : {32, 64})
            for (const auto& c : retas_test::width_region::cases) {
                const std::string name = c.name;
                if (!name.starts_with("five_") && name != "duplicate_original_right" && name != "curve_refine")
                    continue;
                const auto input = file(std::format("partial-width-{0}-{1}.cel", depth, c.name)),
                           output = file(std::format("partial-width-result-{0}-{1}.cel", depth, c.name));
                const auto source = retas_test::width_region::fixture(depth, c, false),
                           expected = encode_cel(decode_cel(retas_test::width_region::fixture(depth, c, true)));
                write_file_atomic(input, source);
                const std::array<std::string, 5> mode{"add", "sub", "mult", "div", "const"};
                test_cli::Arguments args{path(input), path(output),   "line-width", "--width-whole",
                                         "0",         "--width-type", mode[c.type], "--width-rect"};
                for (auto n : c.roi)
                    args << test_cli::number(n);
                if (c.type == 2 || c.type == 3)
                    args << "--width-factor" << (c.type == 2 ? "1.25" : "0.5");
                else
                    args << "--px" << test_cli::number(c.amount);
                const auto edited = run(exe, args);
                check(
                    edited.code == 0 && edited.error.empty() &&
                        nlohmann::json::parse(edited.out).at("history_recorded").get<bool>() &&
                        read_file(output) == expected && read_file(input) == source,
                    "actual scoped CLI stores complete independent partial width CEL literals for five modes, repeated nodes and refined curves");
                if (name == "duplicate_original_right") {
                    const auto png = file(std::format("partial-duplicate-{0}.png", depth));
                    test_cli::Arguments render{
                        path(output), path(png), "render", "--png-filter", "none", "--depth", test_cli::number(depth)};
                    if (depth == 64)
                        render << "--png16";
                    const auto rendered = run(exe, render);
                    check(rendered.code == 0 && rendered.error.empty() &&
                              png_sample(read_file(png), depth, 72, 8, 128, 48) == Pixel::rgba8(0, 0, 255),
                          "actual saved duplicate-width consumer reaches a literal blue PNG8/16 pixel");
                }
            }
        for (int depth : {32, 64}) {
            const auto& c = retas_test::width_region::cases[3];
            const auto source = retas_test::width_region::fixture(depth, c, false),
                       expected = encode_cel(decode_cel(retas_test::width_region::fixture(depth, c, true)));
            const auto input = file(std::format("menu-width-{0}.cel", depth)),
                       output = file(std::format("menu-width-result-{0}.cel", depth));
            write_file_atomic(input, source);
            const auto menu = run(exe, {path(input), path(output), "line-width", "--width-whole", "0", "--px", "1",
                                        "--selection", "1", "8", "31", "1", "--width-menu-flags", "1"});
            check(menu.code == 0 && menu.error.empty() &&
                      nlohmann::json::parse(menu.out).at("history_recorded").get<bool>() &&
                      read_file(output) == expected,
                  "actual native menu CLI routes saved rectangle selection into partial width history and exact CEL");
            auto moved = decode_cel(source);
            moved.layers[0].common.x = 20;
            moved.layers[0].common.y = -4;
            write_file_atomic(input, encode_cel(moved));
            auto moved_expected = decode_cel(expected);
            moved_expected.layers[0].common = moved.layers[0].common;
            const auto owner_rect = run(exe, {path(input), path(output), "line-width", "--width-whole", "0", "--px",
                                              "1", "--width-rect", "1", "8", "31", "1", "--width-menu-flags", "1"});
            check(
                owner_rect.code == 0 && owner_rect.error.empty() && read_file(output) == encode_cel(moved_expected),
                "actual native menu CLI owner-pixel rectangle binds an explicit reference origin for moved target owners");
            write_file_atomic(input, source);
            const auto disabled = run(exe, {path(input), path(output), "line-width", "--width-whole", "0", "--px", "1",
                                            "--selection", "1", "8", "31", "1", "--width-menu-flags", "0"});
            check(disabled.code == 0 && disabled.error.empty() &&
                      !nlohmann::json::parse(disabled.out).at("performed").get<bool>() &&
                      read_file(output) == encode_cel(decode_cel(source)),
                  "actual native menu CLI flag0 without vector indication preserves source artwork");
            auto marked = decode_cel(source);
            auto a = decode_vector_line_archive(marked.layers[0]);
            a.models[0].value.flags |= 0x10000;
            a.models[0].value.scalars[0] = a.models[0].value.scalars[1] = -1;
            a.models[0].value.scalars[2] = a.models[0].value.scalars[3] = 1;
            marked.layers[0].specific = encode_vector_line_archive(a);
            const auto marked_bytes = retas_test::raw_vector_fixture::wire(marked);
            write_file_atomic(input, marked_bytes);
            for (auto& n : a.scales)
                n.value.scale_bits = 0x3fc00000;
            a.models[0].value.scalars = {0, 128, 513, 129, -24, 104, 537, 153};
            a.lines[0].value.archived_bounds = {-24, 104, 537, 153};
            auto wanted = marked;
            wanted.layers[0].specific = encode_vector_line_archive(a);
            const auto indicated = run(exe, {path(input), path(output), "line-width", "--width-whole", "1", "--px", "1",
                                             "--width-menu-flags", "0", "--width-vector-indication", "1"});
            check(
                indicated.code == 0 && indicated.error.empty() &&
                    nlohmann::json::parse(indicated.out).at("history_recorded").get<bool>() &&
                    read_file(output) == encode_cel(wanted) && read_file(input) == marked_bytes,
                "actual native menu CLI indication chooses marked zero-bbox region rewrite independently of WholeLine and preserves source file");
            marked.layers[0].common.flags[3] = 1;
            wanted.layers[0].common.flags[3] = 1;
            const auto persisted_bytes = retas_test::raw_vector_fixture::wire(marked);
            write_file_atomic(input, persisted_bytes);
            const auto persisted = run(exe, {path(input), path(output), "line-width", "--width-whole", "1", "--px", "1",
                                             "--width-menu-flags", "0"});
            check(
                persisted.code == 0 && persisted.error.empty() && read_file(output) == encode_cel(wanted) &&
                    read_file(input) == persisted_bytes,
                "actual native menu CLI reads persisted owner indication when no latch snapshot override is supplied");
            write_file_atomic(input, marked_bytes);
            const Bytes protected_bytes{9, 8, 7};
            for (const test_cli::Arguments flags :
                 {test_cli::Arguments{"--width-vector-indication", "2"},
                  test_cli::Arguments{"--width-menu-flags", "-1"},
                  test_cli::Arguments{"--width-rect", "1", "8", "31", "1", "--selection", "1", "8", "31", "1"}}) {
                write_file_atomic(output, protected_bytes);
                const auto rejected = run(exe, test_cli::Arguments{path(input), path(output), "line-width"} + flags);
                check(rejected.code != 0 && !rejected.error.empty() && read_file(output) == protected_bytes &&
                          read_file(input) == marked_bytes,
                      "invalid native menu CLI context protects existing input and output files");
            }
        }
        for (int depth : {32, 64})
            for (int selector : {0, 1}) {
                const auto input = file(std::format("partial-lcol-{0}-{1}.cel", depth, selector)),
                           output = file(std::format("partial-lcol-result-{0}-{1}.cel", depth, selector)),
                           png = file(std::format("partial-lcol-{0}-{1}.png", depth, selector));
                const auto source = lcol_oracle::fixture(depth, selector, false),
                           wanted = encode_cel(decode_cel(lcol_oracle::fixture(depth, selector, true)));
                write_file_atomic(input, source);
                const auto r = run(exe, {path(input), path(output), "line-color", "--color64", "123456789abcdef0",
                                         "--whole-vector", "0", "--color-rect", "8", "7", "8", "2"});
                const auto json = nlohmann::json::parse(r.out);
                check(
                    r.code == 0 && r.error.empty() && json.at("performed").get<bool>() &&
                        json.at("storage_changed").get<bool>() && json.at("history_recorded").get<bool>() &&
                        read_file(output) == wanted && read_file(input) == source,
                    "actual partial LCOL CLI persists complete independent sparse topology/profile/CP CEL and protects source");
                test_cli::Arguments render{
                    path(output), path(png), "render", "--png-filter", "none", "--depth", test_cli::number(depth)};
                if (depth == 64)
                    render << "--png16";
                const auto rendered = run(exe, render);
                check(
                    rendered.code == 0 && rendered.error.empty() && read_file(png).size() > 100,
                    "actual partial LCOL native stored descriptors remain consumable by PNG8/16 rendering after CEL reopen");
            }
        for (int depth : {32, 64}) {
            auto source = vector_paint_line_fixture(depth);
            auto a = decode_vector_paint_archive(source.layers[0]);
            a.base.models[0].value.line = 0;
            a.base.lines[0].value.members.insert(a.base.lines[0].value.members.begin(), {0, 1});
            a.base.lines[0].value.color = 0xffff00000000ffffull;
            source.layers[0].specific = encode_vector_paint_archive(a);
            const auto input = file(std::format("mixed-fill-{0}.cel", depth)),
                       output = file(std::format("mixed-fill-result-{0}.cel", depth)),
                       png = file(std::format("mixed-fill-{0}.png", depth));
            const auto wire = encode_cel(source);
            write_file_atomic(input, wire);
            const auto fill = run(exe, {path(input), path(output), "consecutive-fill", "--fill-row", "ffff0000ffff0000",
                                        "16", "16", "1", "--include-fill", "1", "--whole-vector", "1"});
            check(fill.code == 0 && fill.error.empty(), "actual BFIL CLI saves linked nonempty Line and Face changes");
            const auto saved = decode_cel(read_file(output));
            const auto graph = decode_vector_paint_archive(saved.layers[0]);
            check(graph.faces[0].value.color == 0xffff0000ffff0000ull &&
                      graph.base.lines[0].value.color == 0xffff0000ffff0000ull && !saved.has_unrendered_content(),
                  "actual BFIL CLI persists both material updates and fully rendered content");
            test_cli::Arguments args{path(output),           path(png), "render", "--png-filter", "none", "--depth",
                                     test_cli::number(depth)};
            if (depth == 64)
                args << "--png16";
            const auto rendered = run(exe, args);
            check(rendered.code == 0 && rendered.error.empty() &&
                      png_sample(read_file(png), depth, 16, 7, 32, 24) == Pixel::rgba8(0, 255, 0) &&
                      png_sample(read_file(png), depth, 16, 12, 32, 24) == Pixel::rgba8(0, 255, 0),
                  "actual mixed BFIL result reaches literal green Line and Face pixels in PNG8/16");
            check(read_file(input) == wire, "actual mixed fill/export leaves source CEL intact");
        }
        for (int depth : {32, 64}) {
            const auto source = vector_joined_width_fixture(depth);
            const auto input = file(std::format("joined-width-{0}.cel", depth)),
                       output = file(std::format("joined-width-result-{0}.cel", depth)),
                       png = file(std::format("joined-width-{0}.png", depth));
            const auto bytes = encode_cel(source);
            write_file_atomic(input, bytes);
            const auto r = run(exe, {path(input), path(output), "line-width", "--width-type", "const", "--px", "4"});
            check(r.code == 0 && r.error.empty() && nlohmann::json::parse(r.out).at("history_recorded").get<bool>(),
                  "actual shared-Vertex Const CLI rebuilds endpoint CP and visits later newly eligible Line");
            auto a = decode_vector_line_archive(source.layers[0]);
            for (auto& l : a.lines)
                l.value.half_width_bits = 0x42000000;
            a.models[0].value.scalars = {256, 256, 385, 257, 223, 223, 418, 290};
            a.models[1].value.scalars = {256, 128, 257, 257, 224, 96, 289, 289};
            a.lines[0].value.archived_bounds = {223, 223, 418, 290};
            a.lines[1].value.archived_bounds = {224, 96, 289, 289};
            a.models[0].value.crosspoints[0] = 0;
            a.models[1].value.crosspoints[0] = 1;
            a.crosspoints = {{0, {{3, 0, 0, 0, 224, 287, 0, 0, 0, 0, 0, 0, 255, 224}}, {}},
                             {1, {{0, 3, 0, 0, 287, 255, 0, 0, 0, 0, 0, 0, 224, 287}}, {}}};
            a.high_water[4] = 1;
            auto expected = source;
            expected.layers[0].specific = encode_vector_line_archive(a);
            check(read_file(output) == encode_cel(expected) && read_file(input) == bytes,
                  "actual shared-Vertex CLI stores independent native CP/cache literals and protects source bytes");
            test_cli::Arguments render{path(output),           path(png), "render", "--png-filter", "none", "--depth",
                                       test_cli::number(depth)};
            if (depth == 64)
                render << "--png16";
            const auto rendered = run(exe, render);
            check(
                rendered.code == 0 && rendered.error.empty() &&
                    png_sample(read_file(png), depth, 20, 16, 32, 24) == Pixel::rgba8(0, 0, 255),
                "actual PNG8/16 consumer renders edited shared-Vertex Lines using saved descriptors and raw low-bit drawing flags");
        }
        for (auto family : {0x22100000u, 0x20000200u})
            for (int depth : {32, 64})
                for (int type = 0; type < 5; ++type) {
                    const auto input = file(std::format("width-source-{0}-{1}-{2}.cel", family, depth, type)),
                               output = file(std::format("width-output-{0}-{1}-{2}.cel", family, depth, type));
                    const auto source = vector_line_fixture(depth, family);
                    write_file_atomic(input, source);
                    const std::array<std::string, 5> names{"add", "sub", "mult", "div", "const"};
                    test_cli::Arguments args{path(input), path(output), "line-width", "--width-type", names[type]};
                    if (type <= 1 || type == 4)
                        args << "--px" << (type == 4 ? "3" : "1");
                    else
                        args << "--width-factor" << (type == 2 ? "1.25" : "0.5");
                    const auto r = run(exe, args);
                    check(r.code == 0 && r.error.empty() &&
                              nlohmann::json::parse(r.out).at("history_recorded").get<bool>(),
                          "actual five-mode width command reaches complete Document history");
                    const auto saved = decode_cel(read_file(output)), original = decode_cel(source);
                    auto expected = decode_vector_line_archive(original.layers[0]);
                    const int half = type == 0 || type == 4 ? 24 : type == 2 ? 20 : 8;
                    expected.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(float(half));
                    expected.lines[0].value.archived_bounds = {128 - half, 128 - half, 385 + half, 129 + half};
                    expected.models[0].value.scalars = {128,        128,        385,        129,
                                                        128 - half, 128 - half, 385 + half, 129 + half};
                    check(
                        saved.layers[0].specific == encode_vector_line_archive(expected) &&
                            saved.layers[0].planes[0].specific == original.layers[0].planes[0].specific &&
                            read_file(input) == source,
                        "actual CLI width save/reopen preserves every independent source field except exact width/caches");
                    const auto png = file(std::format("width-render-{0}-{1}.png", depth, type));
                    const auto render = run(exe, {path(output), path(png), "render"});
                    check(render.code == 0 && render.error.empty() && read_file(png).size() > 100,
                          "actual edited vector document remains consumable by production rendering");
                }
        for (auto family : {0x21200000u, 0x20800000u})
            for (int depth : {32, 64})
                for (int type = 0; type < 5; ++type) {
                    const auto input = file(std::format("paint-width-{0}-{1}-{2}.cel", family, depth, type)),
                               output = file(std::format("paint-width-result-{0}-{1}-{2}.cel", family, depth, type));
                    const auto source = vector_paint_line_fixture(depth, family, 0x21220001);
                    const auto bytes = encode_cel(source);
                    write_file_atomic(input, bytes);
                    const std::array<std::string, 5> names{"add", "sub", "mult", "div", "const"};
                    test_cli::Arguments args{path(input), path(output), "line-width", "--width-type", names[type]};
                    if (type <= 1 || type == 4)
                        args << "--px" << (type == 4 ? "3" : "1");
                    else
                        args << "--width-factor" << (type == 2 ? "1.25" : "0.5");
                    const auto r = run(exe, args);
                    auto expected = source;
                    expected.layers[0].planes[0].common.flags[2] = 0;
                    auto a = decode_vector_paint_archive(source.layers[0]);
                    const int width = type == 0 || type == 4 ? 24 : type == 2 ? 20 : 8;
                    a.base.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(float(width));
                    a.base.lines[0].value.archived_bounds = {128 - width, 128 - width, 385 + width, 129 + width};
                    a.base.models[1].value.scalars = {128,         128,         385,         129,
                                                      128 - width, 128 - width, 385 + width, 129 + width};
                    expected.layers[0].specific = encode_vector_paint_archive(a);
                    check(
                        r.code == 0 && r.error.empty() &&
                            nlohmann::json::parse(r.out).at("history_recorded").get<bool>() &&
                            read_file(output) == encode_cel(expected) && read_file(input) == bytes,
                        "actual Paint/Select width CLI edits all five modes with explicit target selection and preserved Face/material bytes");
                }
        {
            const auto input = file("width-protected-source.cel"), output = file("width-protected.cel");
            const auto source = vector_line_fixture();
            const Bytes protected_bytes{1, 2, 3};
            write_file_atomic(input, source);
            for (const test_cli::Arguments options :
                 {test_cli::Arguments{"--width-type", "div", "--px", "2"}, test_cli::Arguments{"--width-type", "bogus"},
                  test_cli::Arguments{"--width-type", "const", "--width-factor", "2"},
                  test_cli::Arguments{"--width-type", "mult", "--width-factor", "-1"},
                  test_cli::Arguments{"--width-whole", "2"},
                  test_cli::Arguments{"--width-whole", "0", "--width-rect", "0", "0", "-1", "2"},
                  test_cli::Arguments{"--width-whole", "0", "--width-rect", "2147483647", "0", "1", "1"}}) {
                write_file_atomic(output, protected_bytes);
                const auto r = run(exe, test_cli::Arguments{path(input), path(output), "line-width"} + options);
                check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes &&
                          read_file(input) == source,
                      "invalid width packet protects complete existing source/output files");
            }
        }
        for (std::uint32_t family : {0x20000200u, 0x22100000u, 0x24400000u})
            for (int depth : {32, 64})
                for (bool variable : {false, true}) {
                    const auto input = file(std::format("stored-line{0}-{1}-{2}.cel", family, depth, variable)),
                               output = file(std::format("stored-line{0}-{1}-{2}.png", family, depth, variable));
                    const auto bytes = vector_stored_line_fixture(depth, 2, variable, false, true, family);
                    write_file_atomic(input, bytes);
                    test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                             "--depth",   test_cli::number(depth)};
                    if (depth == 64)
                        args << "--png16";
                    const auto r = run(exe, args);
                    check(r.code == 0 && r.error.empty(),
                          "actual CLI renders stored fixed/variable ordinary Line profiles");
                    vector_png(read_file(output), depth, false, false, false, 0, false, false, false, 0, false, true,
                               family == 0x24400000);
                    check(read_file(input) == bytes,
                          "temporary Line CLI preserves raw profile/node/flag archive words");
                }
        for (std::uint32_t family : {0x10008000u, 0x10040000u, 0x22100000u}) {
            auto d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, 0x22100000));
            auto excluded = d.layers[0];
            excluded.family = family;
            auto& p = excluded.planes[0];
            p.family = 0x77777777;
            p.opaque = true;
            p.opaque_record = {1, 2, 3, 4};
            d.layers.push_back(excluded);
            const auto bytes = encode_cel(d);
            const auto input = file(std::format("opaque-output{0}.cel", family)),
                       output = file(std::format("opaque-output{0}.png", family));
            const Bytes protected_bytes{5, 4, 3};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            check(decode_cel(bytes).has_unrendered_content(),
                  "actual CLI fixture retains unknown opaque plane before request filtering");
            const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none"});
            if (family == 0x22100000)
                check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes,
                      "actual CLI rejects non-excluded opaque content before replacing output");
            else {
                check(r.code == 0 && r.error.empty(),
                      "actual CLI excludes opaque selection and shadow before native output admission");
                vector_png(read_file(output), 32, false, false, false, 0, false, false, false, 0, false, true);
            }
            check(read_file(input) == bytes, "actual CLI filtered output preserves native source bytes");
        }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto d = decode_cel(vector_stored_line_fixture(target_depth, 2, false, false, true, 0x22100000));
                auto raster = make_document(64, 32, source_depth).layers[0];
                raster.planes[0].raster->set_pixel(
                    5, 8, source_depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 0x8080});
                d.layers.push_back(raster);
                const auto input = file(std::format("mixed-source{0}-target{1}.cel", source_depth, target_depth)),
                           output = file(std::format("mixed-source{0}-target{1}.png", source_depth, target_depth));
                const auto bytes = encode_cel(d);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input),
                                         path(output),
                                         "render",
                                         "--png-filter",
                                         "none",
                                         "--depth",
                                         test_cli::number(target_depth)};
                if (target_depth == 64)
                    args << "--png16";
                const auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(), "actual CLI exports mixed native General and Line owners");
                const auto expected = target_depth == 32   ? Pixel::rgba8(128, 0, 127)
                                      : source_depth == 32 ? Pixel{32768, 0, 32767, 65535}
                                                           : Pixel{32896, 0, 32639, 65535};
                check(png_sample(read_file(output), target_depth, 5, 8) == expected,
                      "actual mixed PNG8/16 retains native raster alpha conversion and per-owner composition");
                check(read_file(input) == bytes, "actual mixed export preserves source CEL bytes");
            }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64})
                for (int mode : {1, 5})
                    for (bool fixed : {false, true}) {
                        auto d = make_document(64, 32, source_depth);
                        d.layers[0].common.opacity = 50;
                        d.layers[0].planes[0].common.opacity_mode = mode;
                        d.layers[0].planes[0].common.flags[4] = fixed;
                        d.layers[0].planes[0].common.color = 0x800000000000ffffull;
                        d.layers[0].planes[0].raster->set_pixel(
                            5, 8,
                            source_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{0x11ff, 0x22ab, 0x3377, 0x8080});
                        const auto input = file(std::format("density-source{0}-target{1}-mode{2}-fixed{3}.cel",
                                                            source_depth, target_depth, mode, fixed)),
                                   output = file(std::format("density-source{0}-target{1}-mode{2}-fixed{3}.png",
                                                             source_depth, target_depth, mode, fixed));
                        const auto bytes = encode_cel(d);
                        write_file_atomic(input, bytes);
                        test_cli::Arguments args{path(input),
                                                 path(output),
                                                 "render",
                                                 "--png-filter",
                                                 "none",
                                                 "--depth",
                                                 test_cli::number(target_depth)};
                        if (target_depth == 64)
                            args << "--png16";
                        const auto r = run(exe, args);
                        check(r.code == 0 && r.error.empty(),
                              "actual CLI exports native owner density and white-key mode");
                        const auto expected =
                            target_depth == 32   ? Pixel::rgba8(17, 34, 51, source_depth == 32 ? 64 : 63)
                            : source_depth == 32 ? Pixel{4369, 8738, 13107,
                                                         std::uint16_t(fixed ? (mode == 5 ? 32896 : 32768)
                                                                             : (mode == 5 ? 16448 : 16384))}
                                                 : Pixel{4607, 8875, 13175, std::uint16_t(fixed ? 32896 : 16448)};
                        check(png_sample(read_file(output), target_depth, 5, 8) == expected,
                              "actual PNG8/16 uses typed density, white-key alpha and fixed word-alpha OR");
                        check(read_file(input) == bytes, "actual density export preserves source archive bytes");
                    }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64})
                for (bool hidden : {false, true}) {
                    auto d = make_document(64, 32, source_depth);
                    auto& l = d.layers[0];
                    l.common.opacity_mode = 2;
                    l.common.opacity = 0;
                    l.planes[0].common.opacity_mode = 5;
                    l.planes[0].raster->set_pixel(
                        5, 8, source_depth == 32 ? Pixel::rgba8(17, 34, 51, 0) : Pixel{0x11ff, 0x22ab, 0x3377, 0});
                    l.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255, 1));
                    if (hidden) {
                        auto empty = l.planes[0];
                        empty.common.flags[1] = 0;
                        empty.raster->tiles.clear();
                        l.planes.push_back(empty);
                    }
                    const auto input = file(std::format("opaque-source{0}-target{1}-hidden{2}.cel", source_depth,
                                                        target_depth, hidden)),
                               output = file(std::format("opaque-source{0}-target{1}-hidden{2}.png", source_depth,
                                                         target_depth, hidden));
                    const auto bytes = encode_cel(d);
                    write_file_atomic(input, bytes);
                    test_cli::Arguments args{path(input),
                                             path(output),
                                             "render",
                                             "--png-filter",
                                             "none",
                                             "--depth",
                                             test_cli::number(target_depth)};
                    if (target_depth == 64)
                        args << "--png16";
                    const auto r = run(exe, args);
                    check(r.code == 0 && r.error.empty(),
                          "actual CLI exports opaque General ignoring source alpha and child mode5");
                    const auto expected = target_depth == 32   ? Pixel::rgba8(17, 34, 51)
                                          : hidden             ? Pixel{0, 0, 0, 255}
                                          : source_depth == 32 ? Pixel{4369, 8738, 13107, 255}
                                                               : Pixel{4607, 8875, 13175, 255};
                    check(png_sample(read_file(output), target_depth, 5, 8) == expected,
                          "actual opaque PNG8/16 preserves native word-alpha and root fast-normal distinctions");
                    check(read_file(input) == bytes, "actual opaque export preserves source archive bytes");
                }
        for (int source_depth : {1, 8})
            for (bool fixed : {false, true})
                for (bool hidden : {false, true})
                    for (int mode : {1, 5}) {
                        auto d = make_document(64, 32, source_depth);
                        auto& l = d.layers[0];
                        auto& p = l.planes[0];
                        l.common.opacity = 50;
                        p.common.flags[4] = fixed;
                        p.common.color = 0x1234337722ab11ffull;
                        p.common.opacity = 0;
                        p.common.opacity_mode = mode;
                        mask_sample(*p.raster, 5, 8, source_depth == 1 ? 1 : 128);
                        if (hidden) {
                            auto empty = p;
                            empty.common.flags[1] = 0;
                            empty.raster->tiles.clear();
                            l.planes.push_back(empty);
                        }
                        d.preview = ascii("stale low-depth preview");
                        const auto input = file(std::format("mask{0}-fixed{1}-hidden{2}-mode{3}.cel", source_depth,
                                                            fixed, hidden, mode)),
                                   output = file(std::format("mask{0}-fixed{1}-hidden{2}-mode{3}.png", source_depth,
                                                             fixed, hidden, mode));
                        const auto bytes = encode_cel(d);
                        write_file_atomic(input, bytes);
                        const auto reopened = decode_cel(bytes);
                        check(reopened.layers[0].common.depth == source_depth && reopened.preview != d.preview,
                              "actual low-depth CEL save preserves source depth and refreshes stale native preview");
                        const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none"});
                        check(r.code == 0 && r.error.empty(),
                              "actual CLI exports normal low-depth masks through native document output");
                        const auto expected =
                            source_depth == 1
                                ? (fixed ? (hidden ? Pixel::rgba8(18, 34, 52, 127) : Pixel::rgba8(137, 145, 154, 127))
                                         : (hidden ? Pixel::rgba8(0, 0, 0, 127) : Pixel::rgba8(128, 128, 128, 127)))
                                : (fixed ? (hidden ? Pixel::rgba8(19, 35, 51, 64) : Pixel::rgba8(196, 200, 204, 64))
                                         : (hidden ? Pixel::rgba8(0, 0, 0, 64) : Pixel::rgba8(191, 191, 191, 64)));
                        Reader preview(reopened.preview);
                        check(preview.u16() == 1, "saved mask thumbnail retains native small-preview tag");
                        const auto small = decode_offscreen(preview);
                        const auto raw = source_depth == 1
                                             ? (fixed ? Pixel::rgba8(137, 145, 154) : Pixel::rgba8(128, 128, 128))
                                             : (fixed ? Pixel::rgba8(196, 200, 204) : Pixel::rgba8(191, 191, 191));
                        check(small.pixel(10, 16) == raw,
                              "actual saved mask thumbnail contains white-resolved material and density RGB");
                        check(png_sample(read_file(output), 32, 5, 8) == expected,
                              "actual mask PNG preserves native white-cache fast RGB and saved-plane normalization");
                        check(png_sample(read_file(output), 32, 6, 8) == Pixel{},
                              "actual mask PNG keeps zero samples transparent white");
                        check(read_file(input) == bytes, "actual mask export preserves packed native source bytes");
                    }
        for (int source_depth : {1, 8})
            for (bool hidden : {false, true}) {
                auto d = make_document(64, 32, source_depth);
                auto& l = d.layers[0];
                l.common.opacity_mode = 2;
                l.common.opacity = 0;
                l.planes[0].common.flags[4] = 1;
                l.planes[0].common.color = 0x0000337722ab11ffull;
                l.planes[0].common.opacity_mode = 5;
                mask_sample(*l.planes[0].raster, 5, 8, source_depth == 1 ? 1 : 128);
                if (hidden) {
                    auto empty = l.planes[0];
                    empty.common.flags[1] = 0;
                    empty.raster->tiles.clear();
                    l.planes.push_back(empty);
                }
                const auto input = file(std::format("opaque-mask{0}-hidden{1}.cel", source_depth, hidden)),
                           output = file(std::format("opaque-mask{0}-hidden{1}.png", source_depth, hidden));
                const auto bytes = encode_cel(d);
                write_file_atomic(input, bytes);
                const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none"});
                check(r.code == 0 && r.error.empty(),
                      "actual CLI exports opaque low sources with forced density and mask coverage");
                const auto expected = source_depth == 1
                                          ? Pixel::rgba8(17, 34, 51)
                                          : (hidden ? Pixel::rgba8(17, 35, 51, 128) : Pixel::rgba8(136, 145, 153, 128));
                check(png_sample(read_file(output), 32, 5, 8) == expected &&
                          png_sample(read_file(output), 32, 6, 8) == Pixel{},
                      "actual opaque mask PNG distinguishes coverage from allocated zero samples");
                check(read_file(input) == bytes, "actual opaque mask export preserves packed CEL source bytes");
            }
        for (const auto [source_depth, target_depth] :
             std::array{std::pair{1, 64}, std::pair{2, 32}, std::pair{2, 64}, std::pair{8, 64}, std::pair{16, 32},
                        std::pair{16, 64}, std::pair{24, 64}}) {
            auto d = make_document(64, 32, source_depth);
            d.layers[0].planes[0].raster->tiles[{0, 0}] =
                std::make_shared<Bytes>(d.layers[0].planes[0].raster->tile_bytes(), 0xab);
            const auto input = file(std::format("default-source{0}-target{1}.cel", source_depth, target_depth)),
                       output = file(std::format("default-source{0}-target{1}.png", source_depth, target_depth));
            const auto bytes = encode_cel(d);
            write_file_atomic(input, bytes);
            test_cli::Arguments args{
                path(input), path(output), "render", "--png-filter", "none", "--depth", test_cli::number(target_depth)};
            if (target_depth == 64)
                args << "--png16";
            const auto r = run(exe, args);
            check(r.code == 0 && r.error.empty(), "actual CLI exports native default-depth pixel skips");
            check(png_sample(read_file(output), target_depth, 5, 8) == Pixel{},
                  "actual PNG8/16 preserves transparent white for present default sources");
            check(read_file(input) == bytes, "actual default-depth export preserves packed source CEL bytes");
        }
        for (int opacity : {0, 50, 100})
            for (int mode : {1, 2}) {
                auto d = make_document(64, 32, 24);
                auto& l = d.layers[0];
                l.common.opacity = opacity;
                l.common.opacity_mode = mode;
                l.planes[0].common.flags[4] = 1;
                l.planes[0].common.color = 0xffff0000ffff0000ull;
                l.planes[0].common.opacity_mode = 5;
                rgb24_sample(*l.planes[0].raster, 5, 8, Pixel::rgba8(17, 34, 51), 128);
                auto front = make_document(64, 32).layers[0];
                front.planes[0].raster->set_pixel(5, 8, Pixel::rgba8(255, 0, 0, 128));
                d.layers.push_back(front);
                const auto input = file(std::format("rgb24-density{0}-mode{1}.cel", opacity, mode)),
                           output = file(std::format("rgb24-density{0}-mode{1}.png", opacity, mode));
                const auto bytes = encode_cel(d);
                write_file_atomic(input, bytes);
                const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none"});
                check(r.code == 0 && r.error.empty(), "actual CLI exports owned RGB24 physical-lookahead output");
                const auto expected = mode == 2 || opacity == 100 ? Pixel::rgba8(177, 13, 18, 192)
                                      : opacity == 50             ? Pixel::rgba8(210, 9, 12, 160)
                                                                  : Pixel::rgba8(255, 0, 0, 128);
                check(png_sample(read_file(output), 32, 5, 8) == expected,
                      "actual RGB24 PNG preserves current BGR, next-byte alpha and root PC53 rounding");
                check(read_file(input) == bytes, "actual RGB24 export preserves packed CEL source and padding bytes");
            }
        {
            auto d = make_document(256, 256, 24);
            rgb24_sample(*d.layers[0].planes[0].raster, 255, 255, Pixel::rgba8(17, 34, 51), 0);
            auto front = make_document(256, 256).layers[0];
            front.planes[0].raster->set_pixel(255, 255, Pixel::rgba8(255, 0, 0, 128));
            d.layers.push_back(front);
            d.preview = ascii("retain unsafe RGB24 source preview");
            const auto input = file("unowned-rgb24.cel"), output = file("unowned-rgb24.png");
            const auto bytes = encode_cel(d);
            const Bytes protected_bytes{9, 6, 3};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            const auto r = run(exe, {path(input), path(output), "render"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "actual unowned RGB24 coverage fails before publishing PNG and preserves both existing files");
        }
        for (bool child_fixed : {false, true}) {
            auto d = make_document(64, 32);
            auto& l = d.layers[0];
            l.common.flags[4] = -1;
            l.common.color = 0xffff0000ffff0000ull;
            l.common.opacity = 50;
            l.planes[0].common.flags[4] = child_fixed;
            l.planes[0].common.color = 0x800000000000ffffull;
            l.planes[0].raster->set_pixel(5, 8, Pixel::rgba8(17, 34, 51, 128));
            const auto input = file(std::format("parent-fixed-child{0}.cel", child_fixed)),
                       output = file(std::format("parent-fixed-child{0}.png", child_fixed));
            const auto bytes = encode_cel(d);
            write_file_atomic(input, bytes);
            const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none", "--png16"});
            check(r.code == 0 && r.error.empty(),
                  "actual CLI exports General parent fixed metadata through native output");
            check(png_sample(read_file(output), 64, 5, 8) ==
                      Pixel{4369, 8738, 13107, std::uint16_t(child_fixed ? 32768 : 16384)},
                  "actual PNG16 density OR uses child saved alpha rather than parent fixed alpha");
            check(read_file(input) == bytes, "actual parent-fixed export preserves source CEL metadata and bytes");
        }
        for (int scale : {2, 4, 8})
            for (int mode : {1, 2})
                for (bool hidden : {false, true}) {
                    auto d = scaled_bitmap_document(scale, 64 * scale, 32 * scale);
                    auto& l = d.layers[0];
                    l.common.opacity_mode = mode;
                    l.planes[0].common.opacity_mode = 5;
                    l.planes[0].common.opacity = 0;
                    l.planes[0].common.flags[4] = 1;
                    l.planes[0].common.color = 0x0000337722ab11ffull;
                    bitmap_cell(*l.planes[0].raster, scale, 5, 8, 1);
                    if (hidden) {
                        auto empty = l.planes[0];
                        empty.common.flags[1] = 0;
                        empty.raster->tiles.clear();
                        l.planes.push_back(empty);
                    }
                    const auto input = file(std::format("scaled-bitmap{0}-mode{1}-hidden{2}.cel", scale, mode, hidden)),
                               output =
                                   file(std::format("scaled-bitmap{0}-mode{1}-hidden{2}.png", scale, mode, hidden));
                    const auto bytes = encode_cel(d);
                    write_file_atomic(input, bytes);
                    const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none"});
                    check(r.code == 0 && r.error.empty(),
                          "actual CLI exports high DPI1bit source through native document output");
                    const auto expected = hidden ? (scale == 2   ? Pixel::rgba8(20, 36, 52, 63)
                                                    : scale == 4 ? Pixel::rgba8(17, 34, 51, 15)
                                                                 : Pixel::rgba8(85, 85, 85, 3))
                                                 : (scale == 2   ? Pixel::rgba8(197, 201, 205, 63)
                                                    : scale == 4 ? Pixel::rgba8(241, 242, 243, 15)
                                                                 : Pixel::rgba8(253, 253, 253, 3));
                    check(png_sample(read_file(output), 32, 5, 8) == expected &&
                              png_sample(read_file(output), 32, 6, 8) == Pixel{},
                          "actual scaled PNG preserves native cache/normalized RGB and transparent zero cells");
                    check(read_file(input) == bytes,
                          "actual scaled bitmap export preserves packed CEL bytes and source DPI");
                }
        for (int scale : {2, 4, 8}) {
            auto d = scaled_bitmap_document(scale, 64 * scale, 32 * scale);
            auto& l = d.layers[0];
            l.common.opacity = 0;
            l.common.opacity_mode = 2;
            l.planes[0].common.flags[4] = 1;
            l.planes[0].common.color = 0x8000337722ab11ffull;
            bitmap_cell(*l.planes[0].raster, scale, 5, 8, 1);
            const auto input = file(std::format("scaled-fixed-alpha{0}.cel", scale)),
                       output = file(std::format("scaled-fixed-alpha{0}.png", scale));
            const auto bytes = encode_cel(d);
            write_file_atomic(input, bytes);
            const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none"});
            check(r.code == 0 && r.error.empty(), "actual CLI retains scaled mode2 density and child alpha packet");
            check(png_sample(read_file(output), 32, 5, 8) == (scale == 2   ? Pixel::rgba8(227, 229, 231, 31)
                                                              : scale == 4 ? Pixel::rgba8(249, 249, 250, 7)
                                                                           : Pixel{}),
                  "actual PNG distinguishes2x/4x alpha OR from8x overwrite");
            check(read_file(input) == bytes, "actual scaled alpha export preserves source bytes");
        }
        {
            auto d = decode_cel(vector_stored_line_fixture());
            auto a = decode_vector_line_archive(d.layers[0]);
            a.crosspoints[0].value.words[0] = 99;
            d.layers[0].specific = encode_vector_line_archive(a);
            const auto input = file("invalid-stored-line.cel"), output = file("invalid-stored-line.png");
            const auto bytes = encode_cel(d);
            const Bytes protected_bytes{6, 2, 4};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            const auto r = run(exe, {path(input), path(output), "render"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "invalid temporary stored-Line export preserves existing output and input");
        }
        {
            auto d = decode_cel(vector_ruler_profile_fixture());
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.crosspoints[0].value.words[0] = 99;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            const auto input = file("invalid-ruler-profile.cel"), output = file("invalid-ruler-profile.png");
            const auto bytes = encode_cel(d);
            const Bytes protected_bytes{9, 4, 2};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            const auto r = run(exe, {path(input), path(output), "render"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "actual unsupported Ruler CP export rejects before replacing a protected output");
        }
        for (int depth : {32, 64})
            for (bool variable : {false, true}) {
                const auto input = file(std::format("ruler-profile{0}-{1}.cel", depth, variable)),
                           output = file(std::format("ruler-profile{0}-{1}.png", depth, variable));
                const auto bytes = vector_ruler_profile_fixture(depth, 2, variable, false, true);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                const auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(),
                      "actual CLI renders stored fixed/variable quadratic Ruler profiles");
                vector_png(read_file(output), depth, false, false, false, 0, false, false, false, 0, true);
                check(read_file(input) == bytes,
                      "actual Ruler profile export preserves source descriptor and node words");
            }
        for (int depth : {32, 64})
            for (bool quadratic : {false, true}) {
                const auto input = file(std::format("variable-profile{0}-{1}.cel", depth, quadratic)),
                           output = file(std::format("variable-profile{0}-{1}.png", depth, quadratic));
                const auto bytes = vector_shape_variable_profile_fixture(depth, 2, false, quadratic, 0x30);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(),
                      "actual CLI renders saved variable linear/quadratic endpoints and Face");
                vector_png(read_file(output), depth, true, false, false, 0, false, false, true);
                check(read_file(input) == bytes,
                      "variable CLI preserves original node NaNs, retention flags and CP records");
            }
        {
            auto d = decode_cel(vector_shape_variable_profile_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.scales[22].value.scale_bits = 0x7fc12345;
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto input = file("invalid-variable.cel"), output = file("invalid-variable.png");
            const auto bytes = encode_cel(d);
            const Bytes protected_bytes{7, 3, 1};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            const auto r = run(exe, {path(input), path(output), "render"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "invalid variable CLI rejects before replacing existing output");
        }
        for (int depth : {32, 64})
            for (bool paint : {false, true}) {
                const auto input = file(std::format("矢量{0}-{1}.cel", depth, paint)),
                           output = file(std::format("分辨率{0}-{1}.dga", depth, paint));
                const auto bytes = paint ? vector_paint_fixture(depth, 0x21200000, 3, -2)
                                         : vector_line_fixture(depth, 0x22100000, 0x21210001, 3, -2);
                write_file_atomic(input, bytes);
                const auto o = success(exe, input, output, "image-resolution", resolution);
                auto doc = decode_cel(read_file(output));
                check(doc.dga && doc.base.width() == 48 && doc.base.height() == 48 && doc.base.dpi == 288 &&
                          o.at("metadata_changed").get<bool>(),
                      "actual CEL to DGA reopens vector worker page and DPI");
                check(read_file(input) == bytes && !doc.has_unrendered_content() && !doc.layers[0].planes[0].raster,
                      "CLI source bytes unchanged, output native vector is renderable");
                if (paint) {
                    const auto a = decode_vector_paint_archive(doc.layers[0]);
                    check(a.regions[0].value.outer.archived_bounds == VectorBounds{264, 192, 649, 705} &&
                              a.border.common.resolution == 2304 && a.border.common.width == 384,
                          "actual Paint CLI saves loop bounds and new-root-DPI border semantics");
                    check(doc.composite_pixel(28, 20) == Pixel::rgba8(255, 0, 0),
                          "CLI Paint output reaches exact solid pixel");
                } else {
                    const auto a = decode_vector_line_archive(doc.layers[0]);
                    check(a.lines[0].value.half_width_bits == 0x41c00000 &&
                              a.lines[0].value.archived_bounds == VectorBounds{240, 168, 673, 217},
                          "actual Vert-Line CLI persists F32 width and native bound literals");
                    check(doc.composite_pixel(28, 12) == Pixel::rgba8(0, 0, 255),
                          "CLI Vert-Line output reaches exact blue pixel");
                }
                const auto crop = file(std::format("trim{0}-{1}.cel", depth, paint));
                success(exe, input, crop, "trim", {"--trim-rect", "3", "2", "24", "18"});
                doc = decode_cel(read_file(crop));
                check(doc.base.width() == 24 && doc.base.height() == 18 && !doc.has_unrendered_content(),
                      "actual Trim CLI resizes renderable native vector");
                if (paint)
                    check(decode_vector_paint_archive(doc.layers[0]).loops[0].value.archived_bounds ==
                              VectorBounds{80, 96, 337, 353},
                          "actual Trim CLI offsets Paint loop cached bounds");
                else
                    check(decode_vector_line_archive(doc.layers[0]).lines[0].value.archived_bounds ==
                              VectorBounds{64, 80, 353, 113},
                          "actual Trim CLI offsets Vert-Line cached bounds");
                check(doc.layers[0].planes[0].specific == decode_cel(bytes).layers[0].planes[0].specific,
                      "actual CLI preserves all plane topology and suffix bytes");
            }
        for (int depth : {32, 64})
            for (bool texture : {false, true}) {
                const auto input = file(std::format("material{0}-{1}.cel", depth, texture)),
                           output = file(std::format("material-out{0}-{1}.dga", depth, texture));
                const auto bytes = vector_paint_fixture(depth, 0x21200000, 3, -2, texture ? 4 : 2,
                                                        texture ? vector_texture_leaf(depth) : vector_gradient_leaf(),
                                                        vector_material_nodes());
                write_file_atomic(input, bytes);
                success(exe, input, output, "image-resolution", resolution);
                const auto doc = decode_cel(read_file(output));
                auto a = decode_vector_paint_archive(doc.layers[0]);
                check(!doc.has_unrendered_content() && doc.composite_pixel(28, 20) == Pixel::rgba8(0, 0, 255) &&
                          read_file(input) == bytes,
                      "actual material CLI transforms, saves and reopens directly renderable native gradient/texture");
                if (texture) {
                    const auto old = decode_vector_texture(
                                   decode_vector_paint_archive(decode_cel(bytes).layers[0]).textures[0].value),
                               t = decode_vector_texture(a.textures[0].value);
                    check(t.origin_x == 264 && t.origin_y == 192 && t.scale_x_bits == 0x41c00000 &&
                              t.scale_y_bits == 0x42000000 && t.offscreen == old.offscreen &&
                              t.metadata == old.metadata,
                          "actual material CLI retains exact embedded raw image while persisting transformed basis");
                } else {
                    const auto g = decode_vector_gradation(a.gradations[0].value);
                    check(g.start_x == 72 && g.start_y == -64 && g.end_x == 79 && g.end_y == -59 &&
                              g.minor_ratio_bits == 0x7fc12345,
                          "actual gradient CLI persists normal-projected endpoint and unused NaN bits");
                }
            }
        for (bool shape : {false, true})
            for (int depth : {32, 64}) {
                const auto input = file(std::format("extension{0}-{1}.cel", shape, depth)),
                           output = file(std::format("extension-out{0}-{1}.dga", shape, depth));
                const auto bytes = vector_extension_fixture(shape, depth);
                write_file_atomic(input, bytes);
                success(exe, input, output, "image-resolution", resolution);
                auto doc = decode_cel(read_file(output));
                check(doc.dga && doc.base.width() == 48 && doc.base.height() == 48 && read_file(input) == bytes &&
                          !doc.layers[0].planes[0].raster,
                      "actual extension CLI saves DGA and preserves native source without raster substitution");
                if (shape) {
                    const auto a = decode_vector_shape_archive(doc.layers[0]);
                    check(a.shapes[0].value.x == -4 && a.shapes[0].value.y == 10 && a.shapes[0].value.length_24 == 10 &&
                              a.shapes[0].value.length_28 == -13 && a.paint.border.common.width == 384,
                          "actual Shape CLI persists anisotropic xy, SX lengths and Border");
                } else {
                    const auto a = decode_vector_ruler_archive(doc.layers[0]);
                    check(a.rulers[0].value.x == -4 && a.rulers[0].value.y == 10 && a.rulers[0].value.length_20 == 10 &&
                              a.rulers[0].value.length_30 == 16 && a.rulers[0].value.length_34 == -19,
                          "actual vector CLI persists F32 primary and F64 extra lengths");
                }
                const auto crop = file(std::format("extension-trim{0}-{1}.cel", shape, depth));
                success(exe, input, crop, "trim", {"--trim-rect", "2", "-1", "24", "18", "--trim-origin", "0", "1"});
                doc = decode_cel(read_file(crop));
                check(doc.base.width() == 24 && doc.base.height() == 18 &&
                          doc.layers[0].planes[0].specific == decode_cel(bytes).layers[0].planes[0].specific,
                      "actual extension Trim CLI preserves combined topology and resizes page");
                const int px = shape ? decode_vector_shape_archive(doc.layers[0]).shapes[0].value.x
                                     : decode_vector_ruler_archive(doc.layers[0]).rulers[0].value.x;
                check(px == -35, "actual extension Trim reaches all-live extra xy worker");
            }
        for (int depth : {32, 64}) {
            const auto input = file(std::format("ruler-render{0}.cel", depth)),
                       output = file(std::format("ruler-render{0}.png", depth));
            const auto bytes = vector_ruler_render_fixture(depth);
            write_file_atomic(input, bytes);
            test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                     "--depth",   test_cli::number(depth)};
            if (depth == 64)
                args << "--png16";
            auto r = run(exe, args);
            check(r.code == 0 && r.error.empty(),
                  "actual production CLI renders native mixed Ruler owner successfully");
            const auto json = nlohmann::json::parse(r.out);
            check(json.at("operation").get<std::string>() == "render" && json.at("depth").get<int>() == depth,
                  "actual Ruler render CLI reports output depth");
            vector_png(read_file(output), depth);
            check(read_file(input) == bytes, "actual Ruler render CLI leaves native source unchanged");
        }
        for (int depth : {32, 64}) {
            const auto input = file(std::format("shape-render{0}.cel", depth)),
                       output = file(std::format("shape-render{0}.png", depth));
            const auto bytes = vector_shape_render_fixture(depth);
            write_file_atomic(input, bytes);
            test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                     "--depth",   test_cli::number(depth)};
            if (depth == 64)
                args << "--png16";
            auto r = run(exe, args);
            check(r.code == 0 && r.error.empty(),
                  "actual production CLI renders native mixed Shape owner successfully");
            const auto json = nlohmann::json::parse(r.out);
            check(json.at("operation").get<std::string>() == "render" && json.at("depth").get<int>() == depth,
                  "actual Shape render CLI reports output depth");
            vector_png(read_file(output), depth, true);
            check(read_file(input) == bytes, "actual Shape render CLI leaves native source unchanged");
        }
        for (int depth : {32, 64}) {
            const auto input = file(std::format("shape-gradation{0}.cel", depth)),
                       output = file(std::format("shape-gradation{0}.png", depth));
            const auto bytes = vector_shape_gradation_fixture(depth);
            write_file_atomic(input, bytes);
            test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                     "--depth",   test_cli::number(depth)};
            if (depth == 64)
                args << "--png16";
            auto r = run(exe, args);
            check(r.code == 0 && r.error.empty(), "actual CLI renders Shape with borrowed gradient source");
            vector_png(read_file(output), depth, true, true);
            check(read_file(input) == bytes, "actual Shape gradient CLI preserves native input bytes");
        }
        for (int depth : {32, 64})
            for (bool compressed : {false, true}) {
                const auto input = file(std::format("shape-texture{0}-{1}.cel", depth, compressed)),
                           output = file(std::format("shape-texture{0}-{1}.png", depth, compressed));
                const auto bytes = vector_shape_texture_fixture(depth, depth, compressed);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(), "actual CLI renders Shape embedded texture");
                vector_png(read_file(output), depth, true, false, true);
                check(read_file(input) == bytes, "actual Shape texture CLI preserves native input bytes");
            }
        {
            auto d = decode_cel(vector_shape_texture_fixture(32, 32, true));
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto leaf = decode_vector_texture(a.paint.textures[0].value);
            Reader r(leaf.offscreen);
            auto image = r.section();
            image.section();
            image.section();
            auto blocks = image.section();
            blocks.u8();
            blocks.u32();
            blocks.u32();
            leaf.offscreen[blocks.offset()] = 0;
            a.paint.textures[0].value = encode_vector_texture(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto input = file("invalid-texture.cel"), output = file("invalid-texture.png");
            const auto bytes = encode_cel(d);
            const Bytes protected_bytes{7, 8, 9};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            auto rcli = run(exe, {path(input), path(output), "render"});
            check(rcli.code != 0 && !rcli.error.empty() && read_file(output) == protected_bytes &&
                      read_file(input) == bytes,
                  "actual bad-zlib Texture CLI rejects before replacing output or modifying source");
        }
        for (int depth : {32, 64})
            for (bool lens : {false, true}) {
                const auto input = file(std::format("quadratic{0}-{1}.cel", depth, lens)),
                           output = file(std::format("quadratic{0}-{1}.png", depth, lens));
                const auto bytes = vector_shape_curve_fixture(depth, lens);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(), "actual CLI renders native quadratic Shape");
                vector_png(read_file(output), depth, true, false, false, lens ? 10 : 6);
                check(read_file(input) == bytes, "quadratic CLI leaves original control/flags/suffix bytes unchanged");
            }
        for (int depth : {32, 64}) {
            const auto input = file(std::format("closed-outline{0}.cel", depth)),
                       output = file(std::format("closed-outline{0}.png", depth));
            const auto bytes = vector_shape_closed_outline_fixture(depth);
            write_file_atomic(input, bytes);
            test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                     "--depth",   test_cli::number(depth)};
            if (depth == 64)
                args << "--png16";
            auto r = run(exe, args);
            check(r.code == 0 && r.error.empty(), "actual CLI renders native closed ellipse outline");
            vector_png(read_file(output), depth, true, false, false, 0, true);
            check(read_file(input) == bytes, "closed outline CLI leaves native source unchanged");
        }
        for (int depth : {32, 64}) {
            const auto input = file(std::format("null-corner{0}.cel", depth)),
                       output = file(std::format("null-corner{0}.png", depth));
            const auto bytes = vector_shape_null_corner_fixture(depth);
            write_file_atomic(input, bytes);
            test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                     "--depth",   test_cli::number(depth)};
            if (depth == 64)
                args << "--png16";
            auto r = run(exe, args);
            check(r.code == 0 && r.error.empty(), "actual CLI renders stored NULL ninety-degree closed Line");
            vector_png(read_file(output), depth, true, false, false, 0, false, true);
            check(read_file(input) == bytes,
                  "stored NULL corner CLI preserves original descriptor fields and source bytes");
        }
        for (int depth : {32, 64})
            for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
                const auto input = file(std::format("stored-profile{0}-{1}.cel", depth, kind)),
                           output = file(std::format("stored-profile{0}-{1}.png", depth, kind));
                const auto bytes = vector_shape_profile_fixture(depth, kind);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(), "actual CLI renders persisted non-NULL quadratic descriptors");
                vector_png(read_file(output), depth, true, false, false, 0, false, false,
                           kind == 1 || kind == 2 || kind == 4);
                check(read_file(input) == bytes,
                      "stored profile CLI preserves raw NaN trims, points and descriptor suffixes");
            }
        for (int depth : {32, 64})
            for (bool forward : {false, true}) {
                const auto input = file(std::format("sample-trim{0}-{1}.cel", depth, forward)),
                           output = file(std::format("sample-trim{0}-{1}.png", depth, forward));
                const auto bytes = vector_shape_trim_profile_fixture(depth, forward);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(),
                      "actual CLI renders original kind1 body samples under independent side windows");
                vector_png(read_file(output), depth, true, false, false, 0, false, false, false, forward ? 1 : -1);
                check(read_file(input) == bytes,
                      "actual trim CLI preserves active F32 trim bits and original body controls");
            }
        for (int depth : {32, 64})
            for (std::uint32_t retained : {0x10u, 0x20u, 0x30u}) {
                const auto input = file(std::format("retained-profile{0}-{1}.cel", depth, retained)),
                           output = file(std::format("retained-profile{0}-{1}.png", depth, retained));
                const auto bytes = vector_shape_profile_fixture(depth, 1, false, 1, retained);
                write_file_atomic(input, bytes);
                test_cli::Arguments args{path(input), path(output),           "render", "--png-filter", "none",
                                         "--depth",   test_cli::number(depth)};
                if (depth == 64)
                    args << "--png16";
                auto r = run(exe, args);
                check(r.code == 0 && r.error.empty(),
                      "actual CLI renders retained Line and Face from saved flags/descriptors");
                vector_png(read_file(output), depth, true, false, false, 0, false, false, true);
                check(read_file(input) == bytes,
                      "retained profile CLI preserves source flag DWORDs and descriptor bytes");
            }
        {
            const auto input = file("non-finite-active-trim.cel"), output = file("non-finite-active-trim.png");
            const auto bytes = vector_shape_trim_profile_fixture(32, true, std::numeric_limits<float>::quiet_NaN());
            const Bytes protected_bytes{3, 2, 1};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            auto r = run(exe, {path(input), path(output), "render"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "actual non-finite active trim CLI rejects before output replacement");
        }
        {
            const auto input = file("unknown-profile-kind.cel"), output = file("unknown-profile-kind.png");
            const auto bytes = vector_shape_profile_fixture(32, 99);
            const Bytes protected_bytes{9, 8, 7};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            auto r = run(exe, {path(input), path(output), "render"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "actual unknown descriptor kind CLI rejects before replacing protected output");
        }
        const auto input = file("image-size.cel"), output = file("image-size-out.cel");
        write_file_atomic(input, vector_line_fixture(32, 0x22100000, 0x21220001, 0, 0, 100, 100));
        success(exe, input, output, "image-size",
                {"--image-width", "64", "0", "144", "--image-height", "64", "0", "144", "--image-placement", "9"});
        auto doc = decode_cel(read_file(output));
        check(decode_vector_line_archive(doc.layers[0]).vertices[0].value.x == -160 &&
                  doc.layers[0].planes[0].common.width == 1024,
              "actual ImageSize CLI dispatches vector crop to centered target");
        auto invalid = decode_cel(vector_line_fixture());
        invalid.layers[0].planes.push_back(invalid.layers[0].planes[0]);
        invalid.layers[0].planes.back().common.flags[1] = 0;
        write_file_atomic(input, encode_cel(invalid));
        const Bytes protected_bytes{7, 8, 9};
        write_file_atomic(output, protected_bytes);
        auto r = run(exe, test_cli::Arguments{path(input), path(output), "image-resolution"} + resolution);
        check(r.code != 0 && r.error.contains("vector plane owner reference") && read_file(output) == protected_bytes,
              "complete CLI packet reaches hidden ownership rejection before replacing existing output");
        write_file_atomic(input, vector_line_fixture());
        success(exe, input, input, "image-resolution", resolution);
        check(decode_cel(read_file(input)).base.width() == 48,
              "actual vector geometry CLI safely replaces same-path native source");
        for (int scale : {2, 4, 8})
            for (int source_depth : {1, 2, 8, 16, 24, 32, 64})
                for (int target_depth : {32, 64}) {
                    if (source_depth == 1 && (target_depth == 32 || scale == 8))
                        continue;
                    auto d = make_document(64, 32, source_depth);
                    auto& l = d.layers[0];
                    auto& p = l.planes[0];
                    l.common.opacity_mode = 2;
                    l.common.opacity = 0;
                    l.common.x = 5 - 256 / scale;
                    p.common.width = std::max(512, 64 * scale);
                    p.common.height = 32 * scale;
                    p.common.resolution = d.base.dpi * scale;
                    p.common.flags[4] = 1;
                    p.common.color = 0xffff00000000ffffull;
                    p.common.opacity_mode = 5;
                    p.raster.emplace(p.common.width, p.common.height, source_depth, p.common.resolution);
                    p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(p.raster->tile_bytes(), 0xab);
                    const auto input = file(std::format("scaled-default{0}-source{1}-target{2}.cel", scale,
                                                        source_depth, target_depth)),
                               output = file(std::format("scaled-default{0}-source{1}-target{2}.png", scale,
                                                         source_depth, target_depth));
                    const auto bytes = encode_cel(d);
                    write_file_atomic(input, bytes);
                    test_cli::Arguments args{path(input),
                                             path(output),
                                             "render",
                                             "--png-filter",
                                             "none",
                                             "--depth",
                                             test_cli::number(target_depth)};
                    if (target_depth == 64)
                        args << "--png16";
                    const auto r = run(exe, args);
                    check(r.code == 0 && r.error.empty(),
                          "actual CLI renders high DPI default source/target dispatch without raster conversion");
                    check(png_sample(read_file(output), target_depth, 0, 8) == Pixel{} &&
                              png_sample(read_file(output), target_depth, 5, 8) == Pixel{} &&
                              png_sample(read_file(output), target_depth, 63, 31) == Pixel{},
                          "actual default high DPI PNG8/16 stays transparent in present and missing cells");
                    check(read_file(input) == bytes,
                          "actual default high DPI CLI keeps native source metadata and bytes");
                }
        for (unsigned count : {1u, 32u, 63u, 64u}) {
            auto d = scaled_bitmap_document(8, 512, 256);
            auto& l = d.layers[0];
            l.common.opacity = 0;
            l.common.opacity_mode = 2;
            l.planes[0].common.flags[4] = 1;
            l.planes[0].common.color = 0xffffffffffffffffull;
            l.planes[0].common.opacity_mode = 5;
            bitmap_cell(*l.planes[0].raster, 8, 5, 8, count);
            const auto input = file(std::format("word-bitmap-count{0}.cel", count)),
                       output = file(std::format("word-bitmap-count{0}.png", count));
            const auto bytes = encode_cel(d);
            write_file_atomic(input, bytes);
            const auto r = run(exe, {path(input), path(output), "render", "--png-filter", "none", "--png16"});
            check(r.code == 0 && r.error.empty(),
                  "actual CLI exports owned8x WORD bitmap with fixed packet and double physical row stride");
            const auto expected = count == 64   ? Pixel{0, 0, 0, 65535}
                                  : count == 63 ? Pixel{65284, 65284, 65284, 251}
                                  : count == 32 ? Pixel{65408, 65408, 65408, 127}
                                                : Pixel{65532, 65532, 65532, 3};
            check(png_sample(read_file(output), 64, 5, 16) == expected &&
                      png_sample(read_file(output), 64, 5, 8) == Pixel{},
                  "actual PNG16 retains BYTE-sized WORD alpha and doubled target placement");
            check(read_file(input) == bytes, "actual WORD bitmap CLI preserves source CEL bits and metadata");
        }
        {
            auto d = scaled_bitmap_document(8, 8, 256, 64, 300);
            d.layers[0].common.y = 194;
            bitmap_cell(*d.layers[0].planes[0].raster, 8, 0, 0, 64);
            const auto input = file("unowned-word-bitmap.cel"), output = file("unowned-word-bitmap.png");
            const auto bytes = encode_cel(d);
            const Bytes protected_bytes{8, 6, 4};
            write_file_atomic(input, bytes);
            write_file_atomic(output, protected_bytes);
            const auto r = run(exe, {path(input), path(output), "render", "--png16"});
            check(r.code != 0 && !r.error.empty() && read_file(output) == protected_bytes && read_file(input) == bytes,
                  "actual WORD bitmap CLI refuses unowned target footprint before replacing either file");
        }
        std::cout << checks << " vector geometry process CLI contract checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
