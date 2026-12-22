#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <new>

namespace hooks {
long fail = -1, count{};
bool counting{};
void (*action)(void*){};
void* context{};
void visit() {
    if (counting)
        ++count;
    if (action) {
        const auto fn = action;
        action = nullptr;
        fn(context);
    }
    if (fail == 0) {
        fail = -1;
        throw std::bad_alloc();
    }
    if (fail > 0)
        --fail;
}
}  // namespace hooks
void* operator new(std::size_t n) {
    hooks::visit();
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

using namespace retas;
namespace {
int checks{};
constexpr auto kind = FilterKind::ToneCurve;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
DocumentData source(int depth = 32, int width = 7, int height = 7) {
    auto data = make_document(width, height, depth, 100);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
ToneCurveSettings constants() {
    ToneCurveSettings s;
    s.interpolation = 1;
    for (int c = 1; c < 4; ++c)
        s.curves[c].points = {{0, c * 11}, {255, c * 11}};
    return s;
}
void seed(DocumentData& data, int x = 3, int y = 3) {
    data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(100, 120, 140));
}
void spline_storage_policy() {
    ToneCurveSettings settings;
    settings.curves[1].points = {{0, 0}, {1, 1}, {14, 14}, {49, 49}};
    for (int depth : {32, 64}) {
        auto data = source(depth, 1, 1);
        data.active_plane()->raster->set_pixel(0, 0, {std::uint16_t(128 * (depth == 64 ? 256 : 257)), 0, 0, 65535});
        Document d(data);
        check(d.apply_tone_curve_filter(settings).applied() && d.data.active_plane()->raster->pixel(0, 0).r == 0,
              "unwritten Spline index128 uses the explicit rebuild zero policy, not a native pixel oracle");
    }
    Raster adapter(1, 1, 32);
    adapter.set_pixel(0, 0, Pixel::rgba8(128, 0, 0));
    check(apply_filter(adapter, kind, settings).modified() && adapter.pixel(0, 0).r == 0,
          "standalone BYTE Spline shares deterministic unwritten-slot initialization");
    auto& points = settings.curves[1].points;
    points.clear();
    for (int i = 0; i < 31; ++i)
        points.push_back({8 * i, 8 * i});
    points.push_back({255, 255});
    for (int depth : {32, 64})
        for (const auto fixture :
             {std::array{128, 128}, std::array{129, 128}, std::array{254, 252}, std::array{255, 253}}) {
            auto data = source(depth, 1, 1);
            const int scale = depth == 64 ? 256 : 257;
            data.active_plane()->raster->set_pixel(0, 0, {std::uint16_t(fixture[0] * scale), 0, 0, 65535});
            Document d(data);
            check(d.apply_tone_curve_filter(settings).applied() &&
                      d.data.active_plane()->raster->pixel(0, 0).r == fixture[1] * scale,
                  "maximum32-point Spline preserves independently derived local-grid and default-master endpoints");
        }
    Raster word(1, 1, 64);
    word.set_pixel(0, 0, {65535, 0, 0, 65535});
    check(apply_filter(word, kind, settings).modified() && word.pixel(0, 0).r == 65024,
          "maximum32-point WORD Spline preserves scaled endpoint and default-master composition");
}
void loaded_bezier_records() {
    struct Fixture {
        std::vector<ToneCurvePoint> points;
        std::vector<std::array<int, 2>> samples;
    };
    const Fixture fixtures[]{
        {{{12, 18}, {48, 220}, {106, 35}, {190, 238}, {244, 61}},
         {{0, 18},
          {11, 18},
          {12, 20},
          {13, 26},
          {32, 89},
          {64, 122},
          {96, 130},
          {128, 135},
          {160, 138},
          {192, 135},
          {224, 106},
          {243, 63},
          {244, 61},
          {255, 61}}},
        {{{7, 230}, {24, 15}, {43, 210}, {67, 40}, {93, 190}, {121, 20}, {151, 225}, {180, 55}, {216, 205}, {249, 12}},
         {{0, 230},
          {6, 230},
          {7, 224},
          {8, 214},
          {32, 123},
          {64, 117},
          {96, 117},
          {128, 121},
          {160, 126},
          {192, 123},
          {224, 96},
          {248, 15},
          {249, 12},
          {255, 12}}}};
    for (const auto& fixture : fixtures) {
        ToneCurveSettings settings;
        settings.interpolation = 1;
        for (int c = 1; c < 4; ++c)
            settings.curves[c].points = fixture.points;
        for (int depth : {24, 32, 64}) {
            auto data = source(depth, int(fixture.samples.size()), 1);
            auto& image = *data.active_plane()->raster;
            if (depth == 24) {
                auto bytes = std::make_shared<Bytes>(image.tile_bytes(), 255);
                for (std::size_t i = 0; i < fixture.samples.size(); ++i)
                    std::fill_n(bytes->begin() + 3 * i, 3, fixture.samples[i][0]);
                image.tiles[{0, 0}] = bytes;
            } else
                for (std::size_t i = 0; i < fixture.samples.size(); ++i) {
                    const auto value = std::uint16_t(fixture.samples[i][0] * (depth == 64 ? 256 : 257));
                    image.set_pixel(int(i), 0, {value, value, value, 65535});
                }
            const auto original = image;
            Document d(data);
            check(d.apply_tone_curve_filter(settings).applied(),
                  "ordinary BYTE table binding accepts loaded5/10-point Bezier at24/32/64 target depths");
            for (std::size_t i = 0; i < fixture.samples.size(); ++i) {
                const auto value = std::uint16_t(fixture.samples[i][1] * (depth == 64 ? 256 : 257));
                check(d.data.active_plane()->raster->pixel(int(i), 0) == Pixel{value, value, value, 65535},
                      "loaded Bezier preserves independent1024-sample last writes, prefix and tail literals");
            }
            d.undo();
            check(d.data.active_plane()->raster->same_pixels(original),
                  "loaded Bezier typed Undo restores the exact source");
            d.redo();
            check(d.data.active_plane()->raster->pixel(0, 0).r == fixture.samples[0][1] * (depth == 64 ? 256 : 257),
                  "loaded Bezier typed Redo restores its mapped result");
            if (depth != 64) {
                auto adapter = original;
                check(apply_filter(adapter, kind, settings).modified(),
                      "standalone BYTE and RGB24 adapters accept the loaded Bezier profile");
                for (std::size_t i = 0; i < fixture.samples.size(); ++i)
                    check(adapter.pixel(int(i), 0).r == fixture.samples[i][1] * 257,
                          "standalone loaded Bezier adapter matches independent BYTE literals");
            } else {
                auto adapter = original;
                const auto backing = adapter.tiles.at({0, 0});
                check(apply_filter(adapter, kind, settings).rejected() && adapter.tiles.at({0, 0}) == backing &&
                          adapter.same_pixels(original),
                      "standalone WORD refuses loaded5/10-point records before publishing or replacing backing");
            }
        }
        auto data = source(32, 1, 1);
        data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(96, 96, 96));
        check(apply_filter(data, kind, settings).modified() &&
                  data.active_plane()->raster->pixel(0, 0).r == (fixture.points.size() == 5 ? 130 : 117) * 257,
              "DocumentData BYTE adapter executes loaded records");
        data = source(64, 1, 1);
        seed(data, 0, 0);
        const auto before = encode_cel(data);
        check(apply_filter(data, kind, settings).rejected() && encode_cel(data) == before,
              "DocumentData full-WORD adapter rejects the unsafe loaded-count profile atomically");
    }
    ToneCurveSettings safe_word;
    safe_word.interpolation = 1;
    safe_word.curves[1].points = {{0, 0}, {85, 85}, {170, 170}, {255, 255}};
    for (const auto fixture : {std::array{32767, 65534}, std::array{32768, 32768}}) {
        Raster word(1, 1, 64);
        word.set_pixel(0, 0, {std::uint16_t(fixture[0]), 0, 0, 65535});
        check(!apply_filter(word, kind, safe_word).rejected() && word.pixel(0, 0).r == fixture[1],
              "safe four-point WORD Bezier retains signed16 x narrowing and its last overwrite");
    }
    for (int channel = 0; channel < 4; ++channel) {
        auto invalid = safe_word;
        invalid.curves[channel].points.clear();
        for (int i = 0; i < 11; ++i)
            invalid.curves[channel].points.push_back({25 * i, 25 * i});
        auto data = source(32, 1, 1);
        seed(data, 0, 0);
        Document d(data);
        const auto original = encode_cel(data);
        check(d.apply_tone_curve_filter(invalid).rejected() && encode_cel(d.data) == original && !d.modified() &&
                  !d.can_undo(),
              "eleven ordered controls in any record reject before Document binding");
        auto raster = *data.active_plane()->raster;
        const auto backing = raster.tiles.at({0, 0});
        check(apply_filter(raster, kind, invalid).rejected() && raster.tiles.at({0, 0}) == backing,
              "eleven ordered controls reject the standalone evaluator without modifying backing");
    }
}
void byte_tables_and_arithmetic() {
    const auto fixed = constants();
    for (int depth : {24, 32, 64}) {
        auto data = source(depth, 1, 1);
        auto& image = *data.active_plane()->raster;
        if (depth == 24) {
            auto bytes = std::make_shared<Bytes>(image.tile_bytes(), 0);
            (*bytes)[0] = 140;
            (*bytes)[1] = 120;
            (*bytes)[2] = 100;
            (*bytes)[3] = 1;
            image.tiles[{0, 0}] = bytes;
        } else
            seed(data, 0, 0);
        Document d(data);
        const auto before = image;
        const int scale = depth == 64 ? 256 : 257;
        check(d.apply_tone_curve_filter(fixed).changed_pixels == 1 &&
                  d.data.active_plane()->raster->pixel(0, 0) ==
                      Pixel{std::uint16_t(11 * scale), std::uint16_t(22 * scale), std::uint16_t(33 * scale), 65535},
              "ToneCurve composes independent channel BYTE tables through master at every accepted depth");
        d.undo();
        check(d.data.active_plane()->raster->same_pixels(before) && d.modified(),
              "Tone typed Undo restores source while retaining native dirty");
        d.redo();
        check(d.data.active_plane()->raster->pixel(0, 0).r == 11 * scale, "Tone typed Redo restores output");
        Document empty(source(depth, 1, 1));
        const auto r = empty.apply_tone_curve_filter(fixed);
        check(r.applied() && r.storage_changed && empty.data.active_plane()->raster->tiles.size() == 1,
              "Tone success retains entry00 backing");
        if (depth == 24)
            check(empty.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(11, 22, 33),
                  "RGB24 entry00 is scanned after native white clear");
    }
    struct Fixture {
        int interpolation, input, expected;
        std::vector<ToneCurvePoint> points;
        bool all;
    };
    const Fixture fixtures[]{{0, 144, 58, {{0, 0}, {3, 104}}, false},
                             {0, 129, 129, {{0, 0}, {128, 128}, {255, 255}}, true},
                             {0, 255, 253, {{0, 0}, {128, 128}, {255, 255}}, true},
                             {0, 64, 96, {{0, 0}, {128, 255}, {255, 0}}, false},
                             {0, 255, 2, {{0, 0}, {128, 255}, {255, 0}}, false},
                             {0, 10, 34, {{0, 0}, {64, 255}, {255, 255}}, false},
                             {0, 255, 252, {{0, 0}, {64, 220}, {128, 20}, {255, 255}}, false},
                             {1, 32, 97, {{0, 0}, {64, 255}, {128, 0}}, false},
                             {1, 64, 112, {{0, 0}, {85, 255}, {170, 0}, {255, 255}}, false}};
    for (const auto& f : fixtures) {
        ToneCurveSettings settings;
        settings.interpolation = f.interpolation;
        if (f.all)
            for (auto& curve : settings.curves)
                curve.points = f.points;
        else
            settings.curves[1].points = f.points;
        for (int depth : {32, 64}) {
            auto data = source(depth, 1, 1);
            data.active_plane()->raster->set_pixel(
                0, 0,
                {std::uint16_t(f.input * (depth == 64 ? 256 : 257)), 0, 0, std::uint16_t(depth == 64 ? 1 : 65535)});
            Document d(data);
            check(d.apply_tone_curve_filter(settings).applied() &&
                      d.data.active_plane()->raster->pixel(0, 0).r == f.expected * (depth == 64 ? 256 : 257),
                  "literal spline and Bezier samples retain native local grids, arithmetic order and final overwrites");
        }
        Raster adapter(1, 1, 32);
        adapter.set_pixel(0, 0, Pixel::rgba8(f.input, 0, 0));
        check(!apply_filter(adapter, kind, settings).rejected() && adapter.pixel(0, 0).r == f.expected * 257,
              "standalone BYTE adapter consumes the same corrected numerical table");
    }
    auto data = source(64, 1, 1);
    data.active_plane()->raster->set_pixel(0, 0, {0xffff, 0xffff, 0xffff, 1});
    Document d(data);
    check(d.apply_tone_curve_filter({}).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{253 * 256, 253 * 256, 253 * 256, 1},
          "default Spline master and channel endpoint undersampling stays BYTE at64 bits with full WORD alpha gate");
    ToneCurveSettings bezier;
    bezier.interpolation = 1;
    data.active_plane()->raster->set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 1});
    d = Document(data);
    check(d.apply_tone_curve_filter(bezier).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0x1200, 0x5600, 0x9a00, 1},
          "Bezier identity still clears low RGB bytes at64 bits");
    data.active_plane()->common.opacity_mode = 4;
    data.active_plane()->raster->set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 0x2801});
    d = Document(data);
    check(d.apply_tone_curve_filter(fixed).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0x1234, 0x5678, 0x9abc, 11 * 256},
          "Tone mode4 maps alpha high byte with composed red table and retains RGB");
    ToneCurveSettings word_settings;
    word_settings.curves[1].points = {{0, 0}, {128, 128}, {255, 255}};
    Raster word(1, 1, 64);
    word.set_pixel(0, 0, {65535, 0, 0, 65535});
    check(apply_filter(word, kind, word_settings).modified() && word.pixel(0, 0).r == 65024,
          "standalone WORD Spline uses scaled controls and native streaming endpoint before master composition");
}
void physical_storage_and_driver() {
    const auto settings = constants();
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(can_apply_document_filter(data, kind) &&
                  document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
              "Tone separates A5 query and P4 raster execution");
    }
    for (int depth : {1, 2, 8, 16}) {
        auto data = source(depth);
        auto bytes = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
        data.active_plane()->raster->tiles[{0, 0}] = bytes;
        Document d(data);
        check(d.apply_tone_curve_filter(settings).status == FilterDriverStatus::WorkerFailed &&
                  d.data.active_plane()->raster->tiles.at({0, 0}) == bytes && d.modified() && !d.can_undo(),
              "low-depth normal false restores exact backing and keeps only prebind dirtiness");
    }
    for (int depth : {24, 32, 64}) {
        auto data = source(depth, 257, 1);
        data.active_plane()->common.opacity_mode = 4;
        Document d(data);
        check(d.apply_tone_curve_filter(settings).applied() && d.data.active_plane()->raster->tiles.size() == 2 &&
                  d.data.active_plane()->raster->pixel(256, 0) ==
                      (depth == 24 ? Pixel::rgba8(255, 255, 255)
                                   : Pixel{65535, 65535, 65535, std::uint16_t(depth == 64 ? 11 * 256 : 11 * 257)}),
              "mode4 missing RectFill uses composed red zero entry and white RGB");
    }
    auto data = source(24, 2, 1);
    auto bytes = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
    const Bytes prefix{10, 20, 30, 40, 50, 60, 70};
    std::copy(prefix.begin(), prefix.end(), bytes->begin());
    data.active_plane()->raster->tiles[{0, 0}] = bytes;
    data.active_plane()->common.opacity_mode = 4;
    Document d(data);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    check(d.apply_tone_curve_filter(settings).applied(), "RGB24 selected Tone mode4 succeeds");
    const auto& output = *d.data.active_plane()->raster->tiles.at({0, 0});
    check(Bytes(output.begin(), output.begin() + 7) == Bytes{10, 20, 30, 11, 50, 60, 70} && output.back() == 0x79,
          "Tone physical fourth-byte write changes unselected neighbor B and preserves padding");
    d.undo();
    check((*d.data.active_plane()->raster->tiles.at({0, 0}))[3] == 11,
          "typed ROI replay preserves neighbor outside its window");
    data = source(24, 256, 256);
    data.active_plane()->raster->tiles[{0, 0}] =
        std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
    d = Document(data);
    const auto raw = d.data.active_plane()->raster->tiles.at({0, 0});
    const auto before = *raw;
    check(d.apply_tone_curve_filter(settings).rejected() && d.data.active_plane()->raster->tiles.at({0, 0}) == raw &&
              *raw == before && !d.can_undo() && !d.modified(),
          "Tone admitted physical tail refuses all earlier private writes atomically");
    data = source();
    seed(data);
    data.layers[0].planes.push_back(source(8).layers[0].planes[0]);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    d = Document(data);
    d.transact("future", [](DocumentData& value) { value.layers[0].common.name = {9}; });
    d.undo();
    check(d.apply_tone_curve_filter(settings).status == FilterDriverStatus::WorkerFailed &&
              d.data.active_plane()->raster->pixel(3, 3).r == 11 * 257 &&
              d.data.layers[0].planes[2].raster->pixel(3, 3).r == 100 * 257 && d.can_redo() && !d.can_undo(),
          "normal later failure retains preceding Tone writes and Redo, stopping later siblings");
    d = Document(data);
    auto preview = d.capture_filter_preview(kind);
    check(preview.run(settings).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
              d.data.active_plane()->raster->pixel(3, 3).r == 100 * 257,
          "cached false stays private and ready");
    auto alias = preview;
    check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready() &&
              alias.run(settings).rejected(),
          "cached false accepts1219 and consumes token aliases");
    d.undo();
    check(d.data.active_plane()->raster->pixel(3, 3).r == 100 * 257, "cached typed history restores source");
    d = Document(data);
    preview = d.capture_filter_preview(kind);
    preview.run(settings, false);
    check(d.commit_filter_preview(preview).status == FilterDriverStatus::WorkerFailed && !d.can_undo(),
          "preview-disabled Tone retains ordinary false status/history");
}
void selection_and_refusal() {
    for (long failure = 0; failure < 4; ++failure) {
        bool caught{};
        hooks::fail = failure;
        try {
            ToneCurveSettings defaults;
            (void)defaults;
        } catch (const std::bad_alloc&) {
            caught = true;
        }
        hooks::fail = -1;
        check(caught, "allocation refusal while constructing any default Tone record propagates as an exception");
    }
    const auto settings = constants();
    auto data = source(32, 32, 32);
    data.active_plane()->common.resolution = 200;
    data.active_plane()->raster->resolution = 50;
    for (int x : {5, 6, 7, 8})
        seed(data, x, 4);
    for (double dpi : {25., 400.}) {
        Document d(data);
        auto bits = std::make_shared<BinaryMask>(32, 32);
        bits->set(1, 2);
        d.region_selection = {SelectionLayerState::VectorIndicated, {0, 2, 3, 1}, {2, 0}, bits, {32, 32}};
        d.region_selection.carrier_dpi = dpi;
        check(d.apply_tone_curve_filter(settings).changed_pixels == 2 &&
                  d.data.active_plane()->raster->pixel(6, 4).r == 11 * 257 &&
                  d.data.active_plane()->raster->pixel(7, 4).r == 11 * 257 &&
                  d.data.active_plane()->raster->pixel(5, 4).r == 100 * 257,
              "Tone inverse Common-DPI mask predicate is independent of raster and carrier DPI");
    }
    data = source();
    seed(data);
    Document base(data);
    const auto original = encode_cel(base.data);
    for (int fixture = 0; fixture < 8; ++fixture) {
        auto invalid = settings;
        switch (fixture) {
        case 0:
            invalid.interpolation = 2;
            break;
        case 1:
            invalid.curves[3].points.clear();
            break;
        case 2:
            invalid.curves[3].points = {{0, 0}};
            break;
        case 3:
            invalid.curves[3].points.resize(11);
            break;
        case 4:
            invalid.curves[3].points = {{0, 0}, {0, 255}};
            break;
        case 5:
            invalid.curves[3].points = {{0, -1}, {255, 0}};
            break;
        case 6:
            invalid.curves[3].points = {{0, 0}, {256, 255}};
            break;
        case 7:
            invalid.interpolation = 0;
            invalid.curves[3].points.resize(33);
            break;
        }
        auto d = base;
        check(d.apply_tone_curve_filter(invalid).rejected() && encode_cel(d.data) == original && !d.modified() &&
                  !d.can_undo(),
              "invalid Tone control records reject before binding/publication");
    }
    auto d = base;
    auto request = settings;
    for (int c = 1; c < 4; ++c) {
        request.curves[c].points.clear();
        for (int i = 0; i < 10; ++i)
            request.curves[c].points.push_back({28 * i, c * 11});
    }
    hooks::context = &request;
    hooks::action = +[](void* value) {
        for (auto& curve : static_cast<ToneCurveSettings*>(value)->curves)
            curve.points.clear();
    };
    check(d.apply_tone_curve_filter(request).applied() && request.curves[3].points.empty() &&
              d.data.active_plane()->raster->pixel(3, 3).r == 11 * 257,
          "Tone freezes every caller point before the first allocating copy can clear its vectors");
    ToneCurveSettings loaded = settings;
    for (int c = 1; c < 4; ++c) {
        loaded.curves[c].points.clear();
        for (int i = 0; i < 10; ++i)
            loaded.curves[c].points.push_back({28 * i, c * 11});
    }
    d = base;
    auto preview = d.capture_filter_preview(kind);
    FilterSettings variant = loaded;
    hooks::context = &variant;
    hooks::action = +[](void* value) {
        for (auto& curve : std::get<ToneCurveSettings>(*static_cast<FilterSettings*>(value)).curves)
            curve.points.clear();
    };
    check(preview.run(variant).applied() && preview.ready() &&
              std::get<ToneCurveSettings>(variant).curves[0].points.empty(),
          "preview run also freezes external variant point records before allocation reentry");
    check(d.commit_filter_preview(preview).applied() && d.data.active_plane()->raster->pixel(3, 3).r == 11 * 257,
          "ready Tone capture retains the frozen settings result");
    d = base;
    preview = d.capture_filter_preview(kind);
    preview.run(settings);
    d.set_region_selection(d.region_selection);
    check(d.commit_filter_preview(preview).rejected() && encode_cel(d.data) == original && !d.can_undo(),
          "equal-value selection generation drift rejects stale Tone acceptance");
    std::stop_source stop;
    stop.request_stop();
    d = base;
    check(d.apply_tone_curve_filter(settings, stop.get_token()).cancelled() && encode_cel(d.data) == original &&
              !d.modified(),
          "pre-cancel Tone preserves live bytes/history");
    ToneCurveSettings simple;
    for (const auto& attempted : {simple, loaded}) {
        long allocations{};
        {
            d = base;
            hooks::count = 0;
            hooks::counting = true;
            d.apply_tone_curve_filter(attempted);
            hooks::counting = false;
            allocations = hooks::count;
        }
        for (long i = 0; i < allocations; ++i) {
            d = base;
            hooks::fail = i;
            const auto result = d.apply_tone_curve_filter(attempted);
            hooks::fail = -1;
            check(result.rejected() && encode_cel(d.data) == original && !d.modified() && !d.can_undo(),
                  "allocation refusal across simple/loaded Tone snapshot, computation and history is atomic");
        }
    }
    d = base;
    d.data.layers[0].planes.push_back(source(32, 8192, 8192).layers[0].planes[0]);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    preview = d.capture_filter_preview(kind);
    const auto snapshot = encode_cel(d.data);
    check(preview.run(settings).applied() && preview.ready() && encode_cel(d.data) == snapshot && !d.modified() &&
              !d.can_undo(),
          "a one-pixel preview on large sparse siblings stays private until commit");
}
}  // namespace
int main() {
    try {
        spline_storage_policy();
        loaded_bezier_records();
        byte_tables_and_arithmetic();
        physical_storage_and_driver();
        selection_and_refusal();
        std::cout << checks << " ToneCurve Document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::action = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
