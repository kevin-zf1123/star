#include "retas/document.hpp"
#include "retas/operations.hpp"
#include "retas/profiles.hpp"
#include "retas/legacy_text.hpp"
#include <iostream>
#include <stdexcept>

namespace {
int checks = 0;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F operation, const char* message) {
    bool failed = false;
    try {
        operation();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
}  // namespace
int main() {
    using namespace retas;
    try {
        Writer w;
        w.u32(0x12345678);
        w.i32(-17);
        w.f64(144);
        w.string("Raster");
        Reader r(w.data);
        check(r.u32() == 0x12345678, "big-endian integer");
        check(r.i32() == -17, "signed integer");
        check(r.f64() == 144, "binary64");
        check(r.string() == ascii("Raster"), "RCString");
        rejects([&] { r.u8(); }, "EOF must reject");
        Writer bad;
        bad.u32(100);
        Reader truncated(bad.data);
        rejects([&] { truncated.section(); }, "bounded child");
        for (int depth : {32, 64}) {
            Raster image(513, 257, depth);
            const auto red = Pixel::rgba8(255, 0, 0);
            image.set_pixel(255, 255, red);
            image.set_pixel(256, 256, Pixel::rgba8(10, 80, 230, 110));
            image.set_pixel(512, 0, red);
            auto before = image;
            image.set_pixel(255, 255, Pixel::rgba8(0, 255, 0));
            check(before.pixel(255, 255) == red, "copy-on-write snapshot");
            auto packed = encode_offscreen(image);
            Reader input(packed);
            auto decoded = decode_offscreen(input);
            check(decoded.same_pixels(image), "sparse edge tile roundtrip");
            check(decoded.tiles.size() == 3, "sparse topology");
            auto mirrored = transform_raster(image, 0, true, false);
            check(mirrored.pixel(0, 0) == image.pixel(512, 0), "mirror pixel permutation");
        }
        for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
            Raster a(257, 257, depth), b = a;
            b.tiles[{1, 1}] = std::make_shared<Bytes>(b.tile_bytes(), 0);
            const auto dense_equal = [](const Raster& x, const Raster& y) {
                for (int row = 0; row < x.height; ++row)
                    for (int col = 0; col < x.width; ++col)
                        if (x.pixel(col, row) != y.pixel(col, row))
                            return false;
                return true;
            };
            check(a.same_pixels(b) == dense_equal(a, b) && b.same_pixels(a) == dense_equal(b, a),
                  "sparse equality preserves missing versus allocated pixel semantics at every depth");
            a = b;
            b.tiles[{1, 1}] = std::make_shared<Bytes>(*b.tiles[{1, 1}]);
            b.tiles[{1, 1}]->back() = 255;
            check(a.same_pixels(b), "edge tile padding is not a logical pixel difference");
            (*b.tiles[{1, 1}])[0] = 255;
            check(!a.same_pixels(b), "last logical edge sample differs despite shared surrounding sparsity");
            a = b;
            check(a.same_pixels(b), "shared tiles compare equal");
        }
        {
            Raster empty(8192, 8192), allocated = empty;
            allocated.set_pixel(8190, 8190, {});
            check(empty.same_pixels(allocated) && allocated.same_pixels(empty),
                  "allocated transparent-white high-depth tile equals sparse background");
            allocated.set_pixel(8190, 8190, {0, 0, 0, 0});
            check(!empty.same_pixels(allocated), "transparent hidden RGB remains part of pixel equality");
        }
        auto newdoc = make_document(320, 200);
        auto bytes = encode_cel(newdoc);
        auto loaded = decode_cel(bytes);
        auto composite_doc = make_document(12, 8);
        fill_rectangle(*composite_doc.active_plane()->raster, {0, 0, 12, 8}, Pixel::rgba8(150, 80, 30, 117));
        auto overlay = make_document(12, 8).layers.front();
        fill_rectangle(*overlay.planes.front().raster, {2, 2, 5, 3}, Pixel::rgba8(20, 220, 150, 139));
        overlay.common.opacity = 63;
        composite_doc.layers.push_back(std::move(overlay));
        auto full_composite = composite_doc.composite();
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 12; ++x)
                check(full_composite.pixel(x, y) == composite_doc.composite_pixel(x, y),
                      "regional compositor must preserve per-plane quantization");
        check(composite_doc.composite_pixel(-1, 0) == Pixel{}, "regional compositor clips the document extent");
        composite_doc.layers.front().common.x = std::numeric_limits<int>::min();
        composite_doc.layers.front().planes.front().common.x = std::numeric_limits<int>::min();
        check(composite_doc.composite_pixel(0, 0) == Pixel{},
              "regional compositor handles extreme stored offsets without overflow");
        check(loaded.base.width() == 320 && loaded.base.height() == 200, "new CCEL geometry");
        check(loaded.layers.size() == 1 && loaded.active_plane()->raster.has_value(), "new CCEL layer");
        check(encode_cel(loaded, SavePolicy::ExactRaw, true) == bytes, "ExactRaw byte replay");
        Document editor(std::move(loaded));
        editor.transact("mark", [](DocumentData& d) {
            d.active_plane()->raster->set_pixel(12, 34, Pixel::rgba8(220, 20, 10));
            d.active_plane()->pixels_changed = true;
        });
        check(editor.modified(), "edit dirty");
        editor.undo();
        check(!editor.data.active_plane()->raster->pixel(12, 34).a, "undo");
        editor.redo();
        check(editor.data.active_plane()->raster->pixel(12, 34).r == 220 * 257, "redo");
        auto edited = decode_cel(encode_cel(editor.data));
        check(edited.active_plane()->raster->pixel(12, 34).r == 220 * 257, "edited native reopen");
        rejects([&] { encode_cel(editor.data, SavePolicy::ExactRaw, false); }, "ExactRaw must reject edits");
        Raster flood(16, 16);
        fill_rectangle(flood, {2, 2, 12, 12}, Pixel::rgba8(0, 0, 0));
        fill_rectangle(flood, {3, 3, 10, 10}, {});
        fill_region(flood, 5, 5, Pixel::rgba8(255, 0, 0));
        check(flood.pixel(5, 5) == Pixel::rgba8(255, 0, 0), "flood interior");
        check(!flood.pixel(0, 0).a, "flood barrier");
        check(flood.pixel(2, 2) == Pixel::rgba8(0, 0, 0), "flood preserves boundary");
        ShortcutProfile profile;
        profile.commands = {{20004, 0x53, 1}};
        profile.tools = {{0x42525348, 0x42}};
        auto rac = encode_shortcuts(profile);
        const Bytes expected{0x43, 0x41, 0x52, 0x43, 0,    1,    4,    0,    0,    0,    0x4e, 0x4d, 0x41, 0x50, 0x17,
                             0,    0,    0,    1,    0,    0,    0,    0xf,  0,    0,    0,    9,    0,    0x46, 0x49,
                             0x4c, 0x45, 0x5f, 0x53, 0x41, 0x56, 0x45, 0x53, 0,    1,    0,    0xd,  0,    0,    0,
                             1,    0,    0,    0,    5,    0,    0,    0,    0x48, 0x53, 0x52, 0x42, 0x42};
        check(rac == expected, "documented 58-byte RAC vector");
        auto read = decode_shortcuts(rac);
        check(read.commands.at(0).id == 20004 && read.tools.at(0).tag == 0x42525348, "RAC identity");
        ShortcutProfile corner;
        corner.commands = {{2510, 'K', 2}};
        const auto bound = decode_shortcuts(encode_shortcuts(corner));
        check(bound.commands.size() == 1 && bound.commands[0].id == 2510 && bound.commands[0].key == 'K' &&
                  shortcut_command_name(2510) == "SHORTCUT_TOOLOPTION_TOGGLE_SHARPENCORNER",
              "Stylos corner binding survives RAC roundtrip");
        auto defaults = decode_shortcuts(encode_shortcuts(default_shortcuts()));
        check(defaults.commands.size() == 67 && defaults.tools.size() == 30, "factory profile semantics");
        for (std::size_t i = 0; i < rac.size(); ++i) {
            auto cut = std::span(rac).first(i);
            rejects([&] { decode_shortcuts(cut); }, "truncated RAC accepted");
        }
        check(decode_cp936(encode_cp936("图层测试")) == "图层测试", "Chinese legacy encoding");
        for (const auto& entry : std::filesystem::directory_iterator(
                 std::filesystem::path(reinterpret_cast<const char8_t*>(PAINTMAN_TEST_DATA)))) {
            if (entry.path().extension() != ".cel")
                continue;
            auto original = read_file(entry.path());
            auto native = decode_cel(original);
            check(encode_cel(native, SavePolicy::ExactRaw, true) == original, "native exact roundtrip");
            auto canonical = decode_cel(encode_cel(native));
            check(canonical.base.width() == native.base.width(), "native canonical width");
            for (std::size_t l = 0; l < native.layers.size(); ++l)
                for (std::size_t p = 0; p < native.layers[l].planes.size(); ++p) {
                    auto& first = native.layers[l].planes[p];
                    auto& second = canonical.layers[l].planes[p];
                    if (first.raster)
                        check(first.raster->same_pixels(*second.raster), "native pixel preservation");
                }
            std::cout << "native fixture: " << entry.path().filename().string() << "\n";
        }
        std::cout << "PASS " << checks << " contract checks\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL after " << checks << " checks: " << error.what() << "\n";
        return 1;
    }
}
