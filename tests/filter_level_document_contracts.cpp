#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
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
constexpr auto kind = FilterKind::Level;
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
LevelSettings mapping() {
    LevelSettings s;
    s.channels[0].output_low = 10;
    s.channels[0].output_high = 110;
    s.channels[1].output_low = 255;
    s.channels[1].output_high = 0;
    s.channels[2].output_low = s.channels[2].output_high = 64;
    return s;
}
void seed(DocumentData& data) {
    data.active_plane()->raster->set_pixel(3, 3, Pixel::rgba8(40, 80, 120));
}
void byte_tables_and_storage() {
    const auto sample = [](DocumentData& data, int red, int green, int blue) {
        auto& image = *data.active_plane()->raster;
        if (image.depth == 24) {
            auto bytes = std::make_shared<Bytes>(image.tile_bytes(), 0);
            (*bytes)[0] = std::uint8_t(blue);
            (*bytes)[1] = std::uint8_t(green);
            (*bytes)[2] = std::uint8_t(red);
            (*bytes)[3] = 1;
            image.tiles[{0, 0}] = std::move(bytes);
        } else
            image.set_pixel(0, 0, Pixel::rgba8(red, green, blue));
    };
    for (int depth : {24, 32, 64}) {
        auto data = source(depth, 1, 1);
        sample(data, 40, 80, 120);
        Document d(data);
        const auto before = *d.data.active_plane()->raster;
        const auto r = d.apply_level_filter(mapping());
        const auto scale = depth == 64 ? 256 : 257;
        check(r.applied() && r.changed_pixels == 1 &&
                  d.data.active_plane()->raster->pixel(0, 0) ==
                      Pixel{std::uint16_t(94 * scale), std::uint16_t(35 * scale), std::uint16_t(57 * scale), 65535},
              "Level uses master[channel[input]] BYTE order at every accepted depth");
        d.undo();
        check(d.data.active_plane()->raster->same_pixels(before) && d.modified(),
              "Level typed Undo restores source and keeps native dirty latch");
        d.redo();
        check(d.data.active_plane()->raster->pixel(0, 0).r == 94 * scale, "Level typed Redo restores mapped output");
        data = source(depth, 1, 1);
        Document empty(data);
        check(empty.apply_level_filter(mapping()).applied() && empty.data.active_plane()->raster->tiles.size() == 1,
              "Level source-empty success retains write-lock00");
        if (depth == 24)
            check(empty.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(10, 35, 110),
                  "new RGB24 entry white is scanned through the channel and master tables");
        else
            check(!empty.data.active_plane()->raster->pixel(0, 0).a,
                  "new RGBA entry transparent RGB stays white under normal alpha gate");
        LevelSettings gamma;
        gamma.channels[1] = {4, 0, 2, 0, 2};
        data = source(depth, 1, 1);
        sample(data, 3, 0, 0);
        d = Document(data);
        check(d.apply_level_filter(gamma).applied() && d.data.active_plane()->raster->pixel(0, 0).r == 15 * scale,
              "Level truncates linear stage before gamma and uses BYTE input at64 bits");
        for (const auto fixture : {std::array{14, 0, 58, 0, 7, 28}, std::array{15, 1, 59, 1, 1, 0}}) {
            LevelSettings anchored;
            anchored.channels[1] = {fixture[0], fixture[1], fixture[2], fixture[3], 1};
            data = source(depth, 1, 1);
            sample(data, fixture[4], 0, 0);
            d = Document(data);
            check(d.apply_level_filter(anchored).applied() &&
                      d.data.active_plane()->raster->pixel(0, 0).r == fixture[5] * scale,
                  "Level uses high-anchored linear arithmetic and evaluates its nonzero low endpoint");
        }
        LevelSettings reciprocal;
        reciprocal.channels[1].gamma = 0.42176297553891157;
        data = source(depth, 1, 1);
        sample(data, 33, 0, 0);
        d = Document(data);
        check(d.apply_level_filter(reciprocal).applied() && d.data.active_plane()->raster->pixel(0, 0).r == scale,
              "Level gamma multiplies the stored binary64 reciprocal before pow");
    }
    auto data = source(64, 1, 1);
    data.active_plane()->raster->set_pixel(0, 0, {0x2834, 0x50ab, 0x78ff, 1});
    Document d(data);
    check(d.apply_level_filter(mapping()).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{94 * 256, 35 * 256, 57 * 256, 1},
          "Level normal full alpha WORD gate admits alpha1 and ignores RGB low bytes");
    data.active_plane()->raster->set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 1});
    d = Document(data);
    check(d.apply_level_filter({}).changed_pixels == 1 &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0x1200, 0x5600, 0x9a00, 1},
          "Level identity clears RGB low bytes at64 bits");
    data.active_plane()->common.opacity_mode = 4;
    data.active_plane()->raster->set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 0x2801});
    d = Document(data);
    check(d.apply_level_filter(mapping()).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0x1234, 0x5678, 0x9abc, 94 * 256},
          "Level mode4 uses the composed red table on alpha high BYTE and retains RGB");
    data.active_plane()->common.opacity_mode = 5;
    data.active_plane()->raster->set_pixel(0, 0, {65535, 65535, 65535, 1});
    d = Document(data);
    check(d.apply_level_filter({}).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0xff00, 0xff00, 0xff00, 1},
          "Level mode5 adds no white-key exclusion");
    for (int depth : {24, 32, 64}) {
        data = source(depth, 257, 1);
        data.active_plane()->common.opacity_mode = 4;
        d = Document(data);
        check(d.apply_level_filter(mapping()).applied() && d.data.active_plane()->raster->tiles.size() == 2,
              "mode4 fills other missing blocks when composed red table maps zero above zero");
        check(d.data.active_plane()->raster->pixel(256, 0) ==
                  (depth == 24 ? Pixel::rgba8(255, 255, 255)
                               : Pixel{65535, 65535, 65535, std::uint16_t(depth == 64 ? 110 * 256 : 110 * 257)}),
              "missing mode4 RectFill keeps white RGB and uses red zero entry with typed alpha");
    }
    data = source(32, 257, 1);
    d = Document(data);
    check(d.apply_level_filter(mapping()).applied() && d.data.active_plane()->raster->tiles.size() == 1,
          "normal mode skips missing blocks other than entry00");
    data.active_plane()->common.opacity_mode = 4;
    d = Document(data);
    d.region_selection = {SelectionLayerState::Mask, {0, 0, 1, 1}, {}, std::make_shared<BinaryMask>(257, 1), {257, 1}};
    check(d.apply_level_filter(mapping()).applied() && d.data.active_plane()->raster->tiles.size() == 2 &&
              !d.data.active_plane()->raster->pixel(256, 0).a,
          "selected mode4 materializes every block before zero-mask rejection");
    for (const auto f : {std::array{14, 0, 58, 0, 7, 28}, std::array{14, 0, 58, 0, 0x0707, 7452},
                         std::array{15, 1, 59, 1, 0x0101, 256}}) {
        LevelSettings settings;
        settings.channels[1] = {f[0], f[1], f[2], f[3], 1};
        Raster word(1, 1, 64);
        word.set_pixel(0, 0, {std::uint16_t(f[4]), 0, 0, 65535});
        check(apply_filter(word, kind, settings).modified() && word.pixel(0, 0).r == f[5],
              "standalone WORD adapter retains full indices with the shared high-anchor builder");
    }
}
void physical_rgb24() {
    auto data = source(24, 2, 1);
    auto bytes = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
    const Bytes prefix{120, 80, 40, 70, 60, 50, 90};
    std::copy(prefix.begin(), prefix.end(), bytes->begin());
    data.active_plane()->raster->tiles[{0, 0}] = bytes;
    data.active_plane()->common.opacity_mode = 4;
    Document d(data);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    check(d.apply_level_filter(mapping()).applied(), "RGB24 selected Level mode4 succeeds");
    const auto& output = *d.data.active_plane()->raster->tiles.at({0, 0});
    check(Bytes(output.begin(), output.begin() + 7) == Bytes{120, 80, 40, 82, 60, 50, 90} && output.back() == 0x79,
          "RGB24 red table writes next B physically and preserves unrelated padding");
    d.undo();
    check((*d.data.active_plane()->raster->tiles.at({0, 0}))[3] == 82,
          "typed one-pixel ROI replay retains the neighboring B outside its window");
    data = source(24, 256, 256);
    data.active_plane()->raster->tiles[{0, 0}] =
        std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
    d = Document(data);
    const auto raw = d.data.active_plane()->raster->tiles.at({0, 0});
    const auto before = *raw;
    check(d.apply_level_filter(mapping()).rejected() && *d.data.active_plane()->raster->tiles.at({0, 0}) == before &&
              d.data.active_plane()->raster->tiles.at({0, 0}) == raw && !d.can_undo() && !d.modified(),
          "admitted RGB24 physical tail rejects all earlier private writes atomically");
    auto bits = std::make_shared<BinaryMask>(256, 256);
    bits->set(0, 0);
    d.region_selection = {SelectionLayerState::Mask, {0, 0, 256, 256}, {}, bits, {256, 256}};
    check(d.apply_level_filter(mapping()).applied(), "mask excludes unowned RGB24 tail before fourth-byte access");
}
void admission_and_normal_failure() {
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(can_apply_document_filter(data, kind) &&
                  document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
              "Level keeps A5 query and P4 raster execution distinct");
        if (family == 0x10000400) {
            Document d(data);
            check(d.apply_level_filter({}).rejected() && !d.modified() && !d.can_undo(),
                  "settings-only owner rejects raster API without publication");
        }
    }
    for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(!can_apply_document_filter(data, kind), "Level does not admit secondary Dust families");
    }
    for (int depth : {1, 2, 8, 16}) {
        auto data = source(depth);
        auto bytes = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
        data.active_plane()->raster->tiles[{0, 0}] = bytes;
        Document d(data);
        check(d.apply_level_filter({}).status == FilterDriverStatus::WorkerFailed &&
                  d.data.active_plane()->raster->tiles.at({0, 0}) == bytes && *bytes == Bytes(bytes->size(), 0x79) &&
                  d.modified() && !d.can_undo(),
              "normal low-depth false preserves exact present backing and padding with prebind dirtiness");
    }
    auto data = source();
    seed(data);
    data.layers[0].planes.push_back(source(8).layers[0].planes[0]);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    Document d(data);
    d.transact("future", [](DocumentData& value) { value.layers[0].common.name = {9}; });
    d.undo();
    check(d.apply_level_filter(mapping()).status == FilterDriverStatus::WorkerFailed &&
              d.data.active_plane()->raster->pixel(3, 3).r == 94 * 257 &&
              d.data.layers[0].planes[2].raster->pixel(3, 3).r == 40 * 257 && d.can_redo() && !d.can_undo(),
          "later normal false keeps first completed child, skips later siblings and retains Redo");
    d = Document(data);
    auto preview = d.capture_filter_preview(kind);
    check(preview.run(mapping()).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
              d.data.active_plane()->raster->pixel(3, 3).r == 40 * 257,
          "cached normal false remains private and ready");
    auto alias = preview;
    check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready() &&
              alias.run(mapping()).rejected(),
          "cached normal false accepts1219 and consumes all token aliases");
    d.undo();
    check(d.data.active_plane()->raster->pixel(3, 3).r == 40 * 257, "cached typed history restores baseline");
    d = Document(data);
    preview = d.capture_filter_preview(kind);
    preview.run(mapping(), false);
    check(d.commit_filter_preview(preview).status == FilterDriverStatus::WorkerFailed && !d.can_undo(),
          "uncached Level preserves normal false history policy");
    data.layers[0].common.flags[2] = 0;
    d = Document(data);
    check(d.apply_level_filter({}).status == FilterDriverStatus::Skipped && d.modified() && !d.can_undo(),
          "unmarked owner still retains all-child prebinding dirty state");
}
void selection_and_guards() {
    auto data = source(32, 32, 32);
    data.active_plane()->common.resolution = 200;
    data.active_plane()->raster->resolution = 50;
    for (int x : {3, 4, 5, 6, 7, 8})
        data.active_plane()->raster->set_pixel(x, 4, Pixel::rgba8(40, 80, 120));
    for (double dpi : {25., 400.}) {
        Document d(data);
        auto bits = std::make_shared<BinaryMask>(32, 32);
        bits->set(1, 2);
        d.region_selection = {SelectionLayerState::VectorIndicated, {0, 2, 3, 1}, {2, 0}, bits, {32, 32}};
        d.region_selection.carrier_dpi = dpi;
        check(d.apply_level_filter(mapping()).changed_pixels == 2 &&
                  d.data.active_plane()->raster->pixel(6, 4).r == 94 * 257 &&
                  d.data.active_plane()->raster->pixel(7, 4).r == 94 * 257 &&
                  d.data.active_plane()->raster->pixel(5, 4).r == 40 * 257,
              "Level inverse Common-DPI predicate samples q-delta independently of raster and carrier DPI");
    }
    Document d(data);
    d.region_selection = {SelectionLayerState::FullPlane, {1000, 1000, 0, 0}, {1000, 1000}, {}, {32, 32}};
    check(d.apply_level_filter(mapping()).applied() && d.can_undo() &&
              d.data.active_plane()->raster->pixel(4, 4).r == 94 * 257,
          "state1 ignores bbox in worker and records an empty typed history item");
    d.undo();
    check(d.data.active_plane()->raster->pixel(4, 4).r == 94 * 257,
          "empty native binding item leaves out-of-window worker output on Undo");
    d = Document(source());
    d.region_selection = rectangle_selection({100, 100, 1, 1});
    check(d.apply_level_filter({}).status == FilterDriverStatus::WorkerFailed &&
              d.data.active_plane()->raster->tiles.empty() && !d.modified(),
          "empty early ROI restores entry00 and empty prebind stays clean");
    data = source();
    seed(data);
    Document base(data);
    const auto original = encode_cel(base.data);
    for (int field = 0; field < 9; ++field) {
        auto settings = mapping();
        auto& channel = settings.channels[3];
        switch (field) {
        case 0:
            channel.low = -1;
            break;
        case 1:
            channel.high = 256;
            break;
        case 2:
            channel.low = 254;
            break;
        case 3:
            channel.output_low = -1;
            break;
        case 4:
            channel.output_high = 256;
            break;
        case 5:
            channel.gamma = .09;
            break;
        case 6:
            channel.gamma = 10;
            break;
        case 7:
            channel.gamma = std::numeric_limits<double>::quiet_NaN();
            break;
        case 8:
            channel.gamma = std::numeric_limits<double>::infinity();
            break;
        }
        d = base;
        check(d.apply_level_filter(settings).rejected() && encode_cel(d.data) == original && !d.modified() &&
                  !d.can_undo(),
              "invalid Level channel rejects before prebinding and publication");
    }
    d = base;
    auto request = mapping();
    hooks::context = &request;
    hooks::action = +[](void* value) { *static_cast<LevelSettings*>(value) = LevelSettings{}; };
    check(d.apply_level_filter(request).applied() && request == LevelSettings{} &&
              d.data.active_plane()->raster->pixel(3, 3).r == 94 * 257,
          "Level freezes all channels before capture allocation reentry");
    d = base;
    auto preview = d.capture_filter_preview(kind);
    check(preview.run(ContrastSettings{}).rejected() && !preview.ready(),
          "preview rejects a mismatched settings variant");
    preview.run(mapping());
    d.set_region_selection(d.region_selection);
    check(d.commit_filter_preview(preview).rejected() && encode_cel(d.data) == original && !d.can_undo(),
          "equal-value selection generation change rejects a stale Level candidate");
    d = base;
    std::stop_source stopped;
    stopped.request_stop();
    check(d.apply_level_filter(mapping(), stopped.get_token()).cancelled() && encode_cel(d.data) == original &&
              !d.modified(),
          "pre-cancel Level preserves live bytes and history");
    long allocations{};
    {
        d = base;
        hooks::count = 0;
        hooks::counting = true;
        d.apply_level_filter(mapping());
        hooks::counting = false;
        allocations = hooks::count;
    }
    for (long i = 0; i < allocations; ++i) {
        d = base;
        hooks::fail = i;
        const auto result = d.apply_level_filter(mapping());
        hooks::fail = -1;
        check(result.rejected() && encode_cel(d.data) == original && !d.modified() && !d.can_undo(),
              "allocation refusal across Level capture tables worker and history is atomic");
    }
    d = base;
    d.data.layers[0].planes.push_back(source(32, 8192, 8192).layers[0].planes[0]);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    preview = d.capture_filter_preview(kind);
    const auto snapshot = encode_cel(d.data);
    check(preview.run(mapping()).applied() && preview.ready() && encode_cel(d.data) == snapshot && !d.modified() &&
              !d.can_undo(),
          "a one-pixel preview on large sparse siblings stays private until commit");
}
}  // namespace
int main() {
    try {
        byte_tables_and_storage();
        physical_rgb24();
        admission_and_normal_failure();
        selection_and_guards();
        std::cout << checks << " Level Document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::action = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
