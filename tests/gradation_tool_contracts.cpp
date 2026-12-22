#include "retas/gradation_tool.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>
using namespace retas;
namespace {
int checks{};
void check(bool b, const char* m) {
    ++checks;
    if (!b)
        throw std::runtime_error(m);
}
template <class F> void rejects(F f, const char* m) {
    bool b = false;
    try {
        f();
    } catch (const std::exception&) {
        b = true;
    }
    check(b, m);
}
std::uint64_t color(Pixel p) {
    return std::uint64_t(p.r) | (std::uint64_t(p.g) << 16) | (std::uint64_t(p.b) << 32) | (std::uint64_t(p.a) << 48);
}
DocumentData target(int w = 5, int h = 1, int depth = 32) {
    auto d = make_document(w, h, depth);
    d.layers[0].common.flags[2] = 1;
    d.active_plane()->common.flags[2] = 1;
    return d;
}
GradationToolSettings direct() {
    GradationToolSettings s;
    s.add = 0;
    return s;
}
Pixel gray(unsigned value) {
    return {std::uint16_t(value), std::uint16_t(value), std::uint16_t(value), 65535};
}
}  // namespace
int main() {
    try {
        const GradationAxisPacket axis{0, 0, 64, 0, 1};
        const auto settings = direct();
        // Independent source literals:59A530 integer65536 weight, Color64 words,
        // 59A640 F32 parameter and647FC0 high-byte write, no renderer oracle.
        const std::array<unsigned, 5> values{0, 16383, 32767, 49151, 65535};
        for (int depth : {32, 64}) {
            auto d = target(5, 1, depth);
            const auto result = apply_gradation(d, settings, axis);
            check(result.performed && result.accepted && result.dirty == Rect{0, 0, 5, 1},
                  "native nonempty gradient dirties full admitted rectangle");
            for (int x = 0; x < 5; ++x) {
                const auto expected = depth == 64
                                          ? gray(values[std::size_t(x)])
                                          : Pixel::rgba8(values[std::size_t(x)] >> 8, values[std::size_t(x)] >> 8,
                                                         values[std::size_t(x)] >> 8);
                check(d.active_plane()->raster->pixel(x, 0) == expected,
                      "five-pixel independent literal gradient lanes");
                check(gradation_tool_pixel(settings, axis, x * 16, 0, depth) == expected,
                      "public native raw16 sampler is callable");
            }
            check(d.active_plane()->pixels_changed, "native valid draw marks raster changed");
        }
        auto single = settings;
        single.stops = {{0x0100030002000100ull, 9}};
        check(gradation_tool_pixel(single, axis, 0, 0, 32) == Pixel::rgba8(1, 2, 3, 1),
              "single stop32 takes high bytes rather than dividing257");
        check(gradation_tool_pixel(single, axis, 1000, -1000, 64) == Pixel{256, 512, 768, 256},
              "single stop64 preserves all lanes outside parameter range");
        const Pixel lo{1001, 2002, 3003, 4004}, hi{60000, 45000, 30000, 65535};
        auto mixed = settings;
        mixed.stops = {{color(lo), 0}, {color(hi), 1}};
        for (auto [x, expected] : std::array<std::pair<int, Pixel>, 3>{{{16, {15750, 12751, 9752, 19386}},
                                                                        {32, {30500, 23501, 16501, 34769}},
                                                                        {48, {45250, 34250, 23250, 50152}}}})
            check(gradation_tool_pixel(mixed, axis, x, 0, 64) == expected,
                  "literal65536 interpolation retains exact16bit alpha/color");
        const auto red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0), blue = Pixel::rgba8(0, 0, 255);
        auto duplicates = settings;
        duplicates.stops = {{color(red), 0}, {color(green), .5}, {color(blue), .5}, {color(hi), 1}};
        check(gradation_tool_pixel(duplicates, axis, 32, 0, 64) == green,
              "equal internal parameter chooses first upper node without deduplication");
        duplicates.stops = {{color(red), 0}, {color(green), 0}, {color(blue), 1}, {color(hi), 1}};
        check(gradation_tool_pixel(duplicates, axis, 0, 0, 64) == red &&
                  gradation_tool_pixel(duplicates, axis, 64, 0, 64) == hi,
              "first and last clamp ordering preserves duplicate endpoint colors");
        auto extended = settings;
        extended.stops = {{color(red), -2}, {color(blue), 2}};
        check(gradation_tool_pixel(extended, axis, 0, 0, 64) == Pixel{32767, 0, 32767, 65535},
              "finite stop positions outside0..1 remain active");
        auto radial = settings;
        radial.type = 2;
        const GradationAxisPacket ellipse{0, 0, 64, 0, .5};
        const std::array<unsigned, 9> radial16{0, 16383, 32767, 32767, 36635, 46340, 65535, 65535, 65535};
        for (int depth : {32, 64}) {
            auto d = target(3, 3, depth);
            check(apply_gradation(d, radial, ellipse).performed, "Type2 elliptic radial applies");
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x) {
                    const auto value = radial16[std::size_t(y * 3 + x)];
                    const auto expected = depth == 64 ? gray(value) : Pixel::rgba8(value >> 8, value >> 8, value >> 8);
                    check(d.active_plane()->raster->pixel(x, y) == expected,
                          "corrected x87-stack independent3x3 elliptic literal");
                }
        }
        auto saturated = settings;
        saturated.stops[1].position = 4;
        check(gradation_tool_pixel(saturated, {0, 0, 30000, 0, 1}, 80000, 0, 64) == gray(39093),
              "native saturated numerator differs from ideal dot projection");
        check(gradation_tool_pixel(settings, {0, 0, 50000, 0, 1}, 16000, 0, 64) == gray(20971),
              "saturated denominator uses full binary64 dot/L2 fallback");
        check(gradation_tool_pixel(settings, {0, 0, 0, 0, 1}, 16, 16, 64) == gray(0),
              "collapsed Type1 axis has native parameter0");
        const GradationAxisPacket phase{-32, 0, 32, 0, 1};
        const std::array<unsigned, 3> noise0{32601, 32102, 30271}, noise1{49153, 49157, 49171};
        for (int choice = 1; choice <= 3; ++choice) {
            auto s = settings;
            s.dither_choice = choice;
            check(gradation_tool_pixel(s, phase, 0, 0, 64) == gray(noise0[std::size_t(choice - 1)]),
                  "literal static dither byte0 F32 coefficient and t store");
            check(gradation_tool_pixel(s, phase, 16, 0, 64) == gray(noise1[std::size_t(choice - 1)]),
                  "literal static dither byte128 F32 coefficient and t store");
            const GradationAxisPacket shifted{-32 + 256, -256, 32 + 256, -256, 1};
            check(gradation_tool_pixel(s, phase, 0, 0, 64) == gradation_tool_pixel(s, shifted, 256, -256, 64),
                  "native signed dither phase repeats every16pixels including negatives");
        }
        // Independently computed from actual ASM db/dd bytes and F32 noise;
        // all256 table phases, with no product helper constructing expected values.
        const std::array<unsigned, 256> dither_gray{
            {30271, 32787, 30900, 33416, 30428, 32944, 31057, 33574, 30310, 32826, 30939, 33456, 30467, 32984, 31096,
             33613, 34045, 31529, 34675, 32158, 34203, 31686, 34832, 32315, 34085, 31568, 34714, 32197, 34242, 31725,
             34871, 32355, 31214, 33731, 30585, 33102, 31372, 33888, 30742, 33259, 31254, 33770, 30624, 33141, 31411,
             33927, 30782, 33298, 34989, 32473, 34360, 31843, 35146, 32630, 34517, 32001, 35028, 32512, 34399, 31883,
             35186, 32669, 34557, 32040, 30507, 33023, 31136, 33652, 30349, 32866, 30978, 33495, 30546, 33062, 31175,
             33692, 30389, 32905, 31018, 33534, 34281, 31765, 34911, 32394, 34124, 31608, 34753, 32237, 34321, 31804,
             34950, 32433, 34163, 31647, 34793, 32276, 31450, 33967, 30821, 33338, 31293, 33810, 30664, 33180, 31490,
             34006, 30860, 33377, 31332, 33849, 30703, 33220, 35225, 32709, 34596, 32079, 35068, 32551, 34439, 31922,
             35264, 32748, 34635, 32119, 35107, 32591, 34478, 31961, 30330, 32846, 30959, 33475, 30487, 33003, 31116,
             33633, 30290, 32807, 30919, 33436, 30448, 32964, 31077, 33593, 34104, 31588, 34734, 32217, 34262, 31745,
             34891, 32374, 34065, 31549, 34694, 32178, 34222, 31706, 34852, 32335, 31273, 33790, 30644, 33161, 31431,
             33947, 30801, 33318, 31234, 33751, 30605, 33121, 31391, 33908, 30762, 33279, 35048, 32532, 34419, 31902,
             35205, 32689, 34576, 32060, 35009, 32492, 34380, 31863, 35166, 32650, 34537, 32020, 30565, 33082, 31195,
             33711, 30408, 32925, 31037, 33554, 30526, 33043, 31155, 33672, 30369, 32885, 30998, 33515, 34340, 31824,
             34970, 32453, 34183, 31666, 34812, 32296, 34301, 31784, 34930, 32414, 34144, 31627, 34773, 32256, 31509,
             34026, 30880, 33397, 31352, 33869, 30723, 33239, 31470, 33986, 30841, 33357, 31313, 33829, 30683, 33200,
             35284, 32767, 34655, 32138, 35127, 32610, 34498, 31981, 35245, 32728, 34616, 32099, 35087, 32571, 34458,
             31942}};
        auto all_noise = settings;
        all_noise.dither_choice = 3;
        all_noise.stops[0].position = -.5;
        all_noise.stops[1].position = .5;
        for (int depth : {32, 64})
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x) {
                    const auto value = dither_gray[std::size_t(y * 16 + x)];
                    const auto expected = depth == 64 ? gray(value) : Pixel::rgba8(value >> 8, value >> 8, value >> 8);
                    check(gradation_tool_pixel(all_noise, {0, 0, 0, 0, 1}, x * 16, y * 16, depth) == expected,
                          "all256 native dither phases match independent gray literals");
                    check(gradation_tool_pixel(all_noise, {0, 0, 0, 0, 1}, (x - 16) * 16, (y - 16) * 16, depth) ==
                              expected,
                          "all256 negative dither phases use arithmetic shift low bits");
                }
        check(gradation_add_pixel(Pixel::rgba8(20, 40, 60, 192), Pixel::rgba8(100, 130, 200, 128), 32) ==
                  Pixel::rgba8(68, 93, 142, 224),
              "independent Add32 negative-space composition literal");
        check(gradation_add_pixel(Pixel::rgba8(40, 50, 60, 1), Pixel::rgba8(10, 20, 30, 1), 32) ==
                  Pixel::rgba8(255, 255, 255, 2),
              "low alpha Add32 follows native integer floor and reciprocal");
        check(gradation_add_pixel({45678, 56789, 61234, 49152}, {12345, 23456, 34567, 32768}, 64) ==
                  Pixel{26631, 37743, 45997, 57344},
              "independent Add64 unsigned numerator literal");
        check(gradation_add_pixel({234, 567, 891, 1}, {123, 456, 789, 1}, 64) == Pixel{65535, 65535, 65535, 2},
              "low alpha Add64 exact native words");
        for (int depth : {32, 64}) {
            const auto old = depth == 32 ? Pixel::rgba8(100, 110, 120, 128) : Pixel{100, 110, 120, 32768};
            const auto bright = depth == 32 ? Pixel::rgba8(101, 111, 121, 128) : Pixel{101, 111, 121, 32768};
            check(gradation_add_pixel(old, Pixel{}, depth) == bright,
                  "alpha-zero gradient quantizes old semi-alpha by one native lane");
            check(gradation_add_pixel(red, Pixel{}, depth) == red,
                  "zero gradient over opaque target is exact identity");
            check(gradation_add_pixel(Pixel{1, 2, 3, 0}, Pixel{}, 64) == Pixel{},
                  "blank scratch overwrites transparent latent RGB with native white");
            auto d = target(3, 1, depth);
            auto& raster = *d.active_plane()->raster;
            raster.set_pixel(0, 0, old);
            raster.set_pixel(1, 0, old);
            raster.set_pixel(2, 0, old);
            const auto backing = raster.tiles.at({0, 0});
            const auto source = raster;
            auto mask = std::make_shared<BinaryMask>(3, 1);
            mask->set(1, 0);
            RegionSelection region;
            region.state = SelectionLayerState::Mask;
            region.bounds = {0, 0, 3, 1};
            region.mask = mask;
            region.carrier_size = {3, 1};
            const auto coverage = project_selection(region, {}, 3, 1);
            auto solid = settings;
            solid.stops = {{color(red), 0}};
            const auto direct_result = apply_gradation(d, solid, axis, coverage);
            check(direct_result.performed && raster.pixel(0, 0) == old && raster.pixel(1, 0) == red &&
                      raster.pixel(2, 0) == old,
                  "Add0 mask-off pixels stay unchanged");
            check(source.tiles.at({0, 0}) == backing && source.pixel(1, 0) == old && raster.tiles.at({0, 0}) != backing,
                  "GRAD source tile is preserved by COW");
            d = target(3, 1, depth);
            for (int x = 0; x < 3; ++x)
                d.active_plane()->raster->set_pixel(x, 0, old);
            solid.add = 1;
            const auto add_result = apply_gradation(d, solid, axis, coverage);
            check(add_result.performed && add_result.dirty == Rect{0, 0, 3, 1} &&
                      d.active_plane()->raster->pixel(0, 0) == bright && d.active_plane()->raster->pixel(1, 0) == red &&
                      d.active_plane()->raster->pixel(2, 0) == bright,
                  "Add1 composes mask-off scratch across entire stored bounds");
            mask->set(1, 0, false);
            d = target(3, 1, depth);
            for (int x = 0; x < 3; ++x)
                d.active_plane()->raster->set_pixel(x, 0, old);
            check(apply_gradation(d, solid, axis, coverage).changed_pixels == 3,
                  "empty selected extent cannot suppress whole-rectangle Add1 rounding");
            RegionSelection outside = region;
            outside.mask = std::make_shared<BinaryMask>(1, 1);
            outside.carrier_size = {1, 1};
            const auto outside_selection = project_selection(outside, {}, 3, 1);
            d = target(3, 1, depth);
            solid.add = 0;
            const auto outside_result = apply_gradation(d, solid, axis, outside_selection);
            check(outside_result.performed && outside_result.changed_pixels == 0 &&
                      d.active_plane()->raster->pixel(2, 0) == Pixel{},
                  "mask bits outside physical carrier are false unlike Thin survivors");
            check(d.active_plane()->raster->tiles.size() == 1,
                  "native write admission retains materialized blank physical tile even no mask bits");
            auto transparent = settings;
            transparent.stops = {{0x00009abc56781234ull, 0}};
            d = target(1, 1, depth);
            check(apply_gradation(d, transparent, axis).performed, "alpha0 direct overwrite is admitted");
            const auto hidden = depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0) : Pixel{0x1234, 0x5678, 0x9abc, 0};
            check(d.active_plane()->raster->pixel(0, 0) == hidden && !d.active_plane()->raster->tiles.empty(),
                  "alpha0 direct overwrite retains packed hidden RGB physical storage");
        }
        // Press Type/Dither/Angle capture; release Stops/Add live. Preferences
        // are a separate owner, so Undo/Redo replay the fixed raster snapshot.
        for (int depth : {32, 64}) {
            Document doc(target(5, 1, depth));
            const auto original = *doc.data.active_plane()->raster;
            GradationToolSession session(doc, settings);
            check(session.update(axis).accepted && !doc.can_undo() &&
                      doc.data.active_plane()->raster->same_pixels(original),
                  "session geometry update paints no pixels/history");
            auto release = settings;
            release.type = 2;
            release.angle_lock = 90;
            release.dither_choice = 3;
            release.stops = {{color(blue), 0}};
            release.add = 0;
            const auto result = session.finish(release);
            check(result.performed && result.dirty == Rect{0, 0, 5, 1} && result.document_damage == Rect{0, 0, 5, 1} &&
                      doc.can_undo() && session.finished(),
                  "finish publishes one captured-type live-provider history item");
            for (int x = 0; x < 5; ++x)
                check(doc.data.active_plane()->raster->pixel(x, 0) == blue,
                      "release colors and Add are live despite captured other material");
            doc.undo();
            check(doc.data.active_plane()->raster->same_pixels(original) && doc.can_redo(),
                  "Undo restores exact pre-mutation source");
            doc.redo();
            check(doc.data.active_plane()->raster->pixel(4, 0) == blue && !doc.can_redo(),
                  "Redo keeps release snapshot without reading provider again");
            Document noop(target(2, 1, depth));
            for (int x = 0; x < 2; ++x)
                noop.data.active_plane()->raster->set_pixel(x, 0, red);
            auto solid = settings;
            solid.stops = {{color(red), 0}};
            GradationToolSession equal(noop, solid);
            check(equal.update(axis).accepted, "equal-result session admits draft");
            const auto same = equal.finish();
            check(same.performed && same.changed_pixels == 0 && same.dirty == Rect{0, 0, 2, 1} && noop.can_undo() &&
                      noop.modified(),
                  "native equal-pixel valid rectangle still owns one content history item");
            noop.undo();
            check(!noop.can_undo() && noop.can_redo(), "one operation produces exactly one undo record");
        }
        {
            auto captured = settings;
            captured.dither_choice = 1;
            Document doc(target(5, 1, 64));
            GradationToolSession session(doc, captured);
            check(session.update(phase).accepted, "captured dither session draft admits");
            auto release = captured;
            release.dither_choice = 3;
            release.type = 2;
            check(session.finish(release).performed && doc.data.active_plane()->raster->pixel(0, 0) == gray(32601),
                  "release cannot replace captured dither choice");
        }
        {
            Document doc(target(5, 1, 64));
            GradationToolSession session(doc, settings);
            check(session.update({32, 0, 64, 0, 1}).accepted, "captured type negative-parameter draft admits");
            auto release = settings;
            release.type = 2;
            check(session.finish(release).performed && doc.data.active_plane()->raster->pixel(0, 0) == gray(0),
                  "release cannot replace captured Type1 with radial geometry");
        }
        {
            auto at_press = settings;
            at_press.stops.clear();
            at_press.add = 7;
            Document doc(target());
            GradationToolSession session(doc, at_press);
            check(session.update(axis).accepted && session.finish(settings).performed,
                  "Stops/Add are validated at release after captured invalid live provider changes");
        }
        // Selection states0/1/2 intentionally differ from SHAP full-state bypass.
        auto solid = settings;
        solid.stops = {{color(red), 0}};
        for (auto state : {SelectionLayerState::FullPlane, SelectionLayerState::Rectangle}) {
            Document doc(target(5, 1));
            RegionSelection selection;
            selection.state = state;
            selection.bounds = {1, 0, 2, 1};
            selection.mask = std::make_shared<BinaryMask>(5, 1);
            selection.carrier_size = {5, 1};
            doc.set_region_selection(selection);
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted && session.finish().performed,
                  "state1/2 stored rectangle session applies");
            for (int x = 0; x < 5; ++x)
                check(doc.data.active_plane()->raster->pixel(x, 0) == (x >= 1 && x < 3 ? red : Pixel{}),
                      "state1/2 ignore attached mask and preserve stored clip");
        }
        {
            Document doc(target(5, 1));
            doc.set_region_selection(cleared_selection({1, 0}, {2, 1}));
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted && session.finish().dirty == Rect{1, 0, 2, 1},
                  "state0 uses physical carrier rectangle translated by selection owner");
            for (int x = 0; x < 5; ++x)
                check(doc.data.active_plane()->raster->pixel(x, 0) == (x >= 1 && x < 3 ? red : Pixel{}),
                      "state0 does not bypass physical carrier bounds");
        }
        {
            Document doc(target(5, 1));
            doc.data.layers[0].common.x = 2;
            doc.set_region_selection(cleared_selection({1, 0}, {3, 1}));
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted, "translated owner session draft admits");
            const auto result = session.finish();
            check(result.dirty == Rect{0, 0, 2, 1} && result.document_damage == Rect{2, 0, 2, 1},
                  "selection owner-origin minus raster-owner mapping precedes target clip");
        }
        {
            Document doc(target(5, 1));
            doc.set_region_selection(rectangle_selection({6, 0, 1, 1}));
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted && !session.finish().performed && !doc.can_undo(),
                  "stored bounds miss exits without content history");
        }
        {
            Document doc(target());
            GradationToolSession session(doc, settings);
            check(session.update(axis).accepted, "stale session captures draft");
            doc.set_region_selection(rectangle_selection({0, 0, 1, 1}));
            const auto result = session.finish();
            check(result.stale && !doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "changed selection generation invalidates publication");
        }
        {
            Document doc(target());
            GradationToolSession session(doc, settings);
            check(session.update(axis).accepted, "target mutation draft captures");
            doc.data.active_plane()->raster->set_pixel(0, 0, red);
            const auto result = session.finish();
            check(result.stale && !doc.can_undo() && doc.data.active_plane()->raster->pixel(0, 0) == red,
                  "direct tile replacement invalidates captured target");
        }
        {
            Document doc(target());
            GradationToolSession session(doc, settings);
            check(session.update(axis).accepted, "cancel session draft captures");
            std::stop_source stop;
            stop.request_stop();
            check(session.finish(stop.get_token()).cancelled && !doc.can_undo() &&
                      doc.data.active_plane()->raster->tiles.empty(),
                  "cancelled finish leaves raster/history atomic");
        }
        {
            Document doc(target());
            GradationToolSession session(doc, settings);
            session.cancel();
            check(session.finished() && !session.update(axis).accepted && !doc.can_undo(),
                  "explicit cancellation ends transient session");
        }
        for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
            Document doc(target(3, 1, 64));
            for (int x = 0; x < 3; ++x)
                doc.data.active_plane()->raster->set_pixel(x, 0, {100, 110, 120, 32768});
            RegionSelection selection;
            selection.state = state;
            selection.bounds = {0, 0, 3, 1};
            selection.carrier_size = {1, 1};
            selection.mask = std::make_shared<BinaryMask>(1, 1);
            doc.set_region_selection(selection);
            auto add = solid;
            add.add = 1;
            GradationToolSession session(doc, add);
            check(session.update(axis).accepted && session.finish().changed_pixels == 3,
                  "state3/4 all-zero and outside-carrier bits still compose full Add1 rectangle");
            for (int x = 0; x < 3; ++x)
                check(doc.data.active_plane()->raster->pixel(x, 0) == Pixel{101, 111, 121, 32768},
                      "state3/4 outside physical carrier is transparent-white scratch");
        }
        {
            Document doc(target(2, 1, 64));
            doc.data.active_plane()->raster->set_pixel(0, 0, {1234, 5678, 9012, 0});
            RegionSelection selection;
            selection.state = SelectionLayerState::Mask;
            selection.bounds = {0, 0, 1, 1};
            selection.carrier_size = {2, 1};
            selection.mask = std::make_shared<BinaryMask>(2, 1);
            doc.set_region_selection(selection);
            auto add = solid;
            add.add = 1;
            GradationToolSession session(doc, add);
            check(session.update(axis).accepted && session.finish().performed &&
                      doc.data.active_plane()->raster->pixel(0, 0) == Pixel{} &&
                      doc.data.active_plane()->raster->tiles.size() == 1,
                  "mask-off Add1 replaces latent transparent RGB with native white and retains physical block");
        }
        {
            Document doc(target());
            RegionSelection selection;
            selection.state = SelectionLayerState::Mask;
            selection.bounds = {0, 0, 1, 1};
            selection.carrier_size = {5, 1};
            doc.set_region_selection(selection);
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted, "missing masked carrier draft admits transient geometry");
            const auto result = session.finish();
            check(!result.error.empty() && !doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "missing materialized carrier fails atomic publication");
        }
        {
            Document doc(target());
            GradationToolSession session(doc, settings);
            check(session.update(axis).accepted, "release-invalid provider draft captures");
            auto empty = settings;
            empty.stops.clear();
            const auto result = session.finish(empty);
            check(!result.error.empty() && !doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "invalid release stops cannot publish captured provider fallback");
        }
        {
            Document doc(target());
            RegionSelection selection;
            selection.state = SelectionLayerState::Mask;
            selection.bounds = {0, 0, 1, 1};
            selection.carrier_size = {2, 1};
            selection.mask = std::make_shared<BinaryMask>(1, 1);
            doc.set_region_selection(selection);
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted, "inconsistent carrier snapshot can retain transient draft");
            check(!session.finish().error.empty() && !doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "masked carrier metadata mismatch cannot publish native projection");
        }
        // Inactive retained Length fields are not draw material. Their raw bits
        // still belong to the captured identity and must support exact stale checks.
        for (int depth : {32, 64}) {
            const auto nan_a = std::bit_cast<double>(std::uint64_t(0x7ff800000000042a));
            const auto nan_b = std::bit_cast<double>(std::uint64_t(0x7ff800000000042b));
            auto metadata = target(5, 1, depth);
            metadata.base.lengths[15].value = nan_a;
            metadata.base.lengths[15].reference = nan_b;
            metadata.layers[0].common.position[0].value = nan_a;
            metadata.active_plane()->common.position[1].reference = nan_b;
            Document doc(metadata);
            doc.set_region_selection(cleared_selection({}, {5, 1}));
            const auto original = *doc.data.active_plane()->raster;
            GradationToolSession session(doc, solid);
            check(session.update(axis).accepted, "unchanged inactive NaN Length bits admit session update");
            check(session.finish().performed && doc.data.active_plane()->raster->pixel(4, 0) == red && doc.can_undo(),
                  "unchanged inactive NaN metadata cannot suppress atomic gradient history");
            doc.undo();
            check(doc.data.active_plane()->raster->same_pixels(original) &&
                      std::bit_cast<std::uint64_t>(doc.data.base.lengths[15].value) == 0x7ff800000000042aull &&
                      std::bit_cast<std::uint64_t>(doc.data.layers[0].common.position[0].value) ==
                          0x7ff800000000042aull &&
                      std::bit_cast<std::uint64_t>(doc.data.active_plane()->common.position[1].reference) ==
                          0x7ff800000000042bull,
                  "Undo preserves inactive NaN payloads alongside original pixels");
            for (int field : {0, 1, 2, 3}) {
                Document changed(metadata);
                changed.set_region_selection(cleared_selection({}, {5, 1}));
                GradationToolSession pending(changed, solid);
                check(pending.update(axis).accepted, "raw NaN payload-change session captures draft");
                if (field == 0)
                    changed.data.base.lengths[15].value = nan_b;
                if (field == 1)
                    changed.data.base.lengths[15].reference = nan_a;
                if (field == 2)
                    changed.data.layers[0].common.position[0].value = nan_b;
                if (field == 3)
                    changed.data.active_plane()->common.position[1].reference = nan_a;
                const auto result = pending.finish();
                check(result.stale && !changed.can_undo() && changed.data.active_plane()->raster->tiles.empty(),
                      "inactive NaN value/reference payload change invalidates base or common metadata capture");
            }
            for (int field : {0, 1, 2}) {
                Document zeros(target(5, 1, depth));
                zeros.set_region_selection(cleared_selection({}, {5, 1}));
                if (field == 0)
                    zeros.data.base.lengths[15].value = -0.0;
                if (field == 1)
                    zeros.data.layers[0].common.position[0].reference = -0.0;
                if (field == 2)
                    zeros.data.active_plane()->common.position[1].value = -0.0;
                GradationToolSession stable(zeros, solid);
                check(stable.update(axis).accepted, "same-bit negative-zero inactive metadata admits update");
                if (field == 0)
                    zeros.data.base.lengths[15].value = 0.0;
                if (field == 1)
                    zeros.data.layers[0].common.position[0].reference = 0.0;
                if (field == 2)
                    zeros.data.active_plane()->common.position[1].value = 0.0;
                check(stable.finish().stale && !zeros.can_undo() && zeros.data.active_plane()->raster->tiles.empty(),
                      "signed-zero metadata bit change invalidates pending capture");
            }
        }
        auto bad = settings;
        bad.stops.clear();
        rejects([&] { gradation_tool_pixel(bad, axis, 0, 0, 64); },
                "runtime empty stop list rejects rather than using unwritten color");
        bad = settings;
        bad.stops[0].position = std::numeric_limits<float>::quiet_NaN();
        rejects([&] { gradation_tool_pixel(bad, axis, 0, 0, 64); }, "runtime nonfinite stop rejects");
        bad = settings;
        std::reverse(bad.stops.begin(), bad.stops.end());
        rejects([&] { gradation_tool_pixel(bad, axis, 0, 0, 64); }, "runtime descending stops reject without sorting");
        for (int type : {0, 3}) {
            bad = settings;
            bad.type = unsigned(type);
            rejects([&] { gradation_tool_pixel(bad, axis, 0, 0, 64); }, "modern typed Type domain is explicit");
        }
        bad = settings;
        bad.angle_lock = 45;
        rejects([&] { gradation_tool_pixel(bad, axis, 0, 0, 64); },
                "angle-lock cannot be silently ignored by normalized geometry adapter");
        bad = settings;
        bad.dither_choice = 4;
        rejects([&] { gradation_tool_pixel(bad, axis, 0, 0, 64); },
                "modern typed dither domain rejects unknown choice");
        bad = settings;
        bad.add = 2;
        auto bad_target = target();
        check(!apply_gradation(bad_target, bad, axis).error.empty() && bad_target.active_plane()->raster->tiles.empty(),
              "invalid live Add rejects atomically");
        rejects([&] { gradation_tool_pixel(radial, {0, 0, 0, 0, 1}, 0, 0, 64); },
                "radial collapsed axis rejects undefined inverse");
        rejects([&] { gradation_tool_pixel(radial, {0, 0, 64, 0, 0}, 0, 0, 64); }, "radial zero minor ratio rejects");
        check(gradation_tool_pixel(settings, {0, 0, 64, 0, std::numeric_limits<float>::quiet_NaN()}, 16, 0, 64) ==
                  gray(16383),
              "Type1 ignores inactive scalar including rawNaN");
        rejects(
            [&] {
                gradation_tool_pixel(
                    settings, {std::numeric_limits<int>::min(), 0, std::numeric_limits<int>::max(), 0, 1}, 0, 0, 64);
            },
            "native DWORD difference overflow is a modern explicit reject");
        rejects([&] { gradation_tool_pixel(settings, {0, 0, 64, 0, 1}, std::numeric_limits<int>::min(), 0, 64); },
                "INTMIN absolute-value corner is excluded explicitly");
        rejects([&] { gradation_add_pixel({1, 0, 0, 65535}, red, 32); }, "noncanonical32 helper inputs reject");
        for (int field : {0, 1, 2}) {
            auto d = target();
            d.active_plane()->common.flags[std::size_t(field)] = field == 0 ? 1 : 0;
            check(!can_apply_gradation(d), "busy hidden or unmarked raster admission rejects");
        }
        auto mismatch = target();
        mismatch.active_plane()->raster->resolution = 72;
        check(!can_apply_gradation(mismatch), "scaled target DPI needs external adapter");
        auto malformed = target();
        malformed.active_plane()->raster->tiles[{0, 0}] = std::make_shared<Bytes>(1);
        check(!can_apply_gradation(malformed), "malformed physical tile rejects");
        for (int n : {2047, 2048, 2049}) {
            auto d = target(16640, 8192);
            const auto bytes = std::make_shared<Bytes>(d.active_plane()->raster->tile_bytes());
            for (int i = 0; i < n; ++i)
                d.active_plane()->raster->tiles[{i % 65, i / 65}] = bytes;
            const auto before = d.active_plane()->raster->tiles;
            const auto result = apply_gradation(d, solid, axis, RasterSelection({0, 0, 1, 1}));
            check(result.performed && d.active_plane()->raster->tiles.at({0, 0}) != bytes,
                  "a selected pixel detaches its touched tile from the shared backing");
            for (const auto& [at, storage] : before)
                if (at.x || at.y)
                    check(d.active_plane()->raster->tiles.at(at) == storage,
                          "unselected gradation tiles retain their aliases");
        }
        auto huge = target(20000, 10000);
        const auto huge_before = huge.active_plane()->raster->tiles;
        const auto limited = apply_gradation(huge, solid, axis, RasterSelection({0, 0, 1, 1}));
        check(limited.performed && huge_before.empty() && huge.active_plane()->raster->tiles.size() == 1,
              "tiny selection on a large page commits only its touched tile");
        // Timed interruption only requests stop; it never mutates document input.
        {
            Document doc(target(4096, 4096));
            GradationToolSession session(doc, settings);
            check(session.update(axis).accepted, "mid-flight cancellation draft admits");
            std::stop_source stop;
            std::jthread stopper([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                stop.request_stop();
            });
            const auto result = session.finish(stop.get_token());
            check(result.cancelled && !doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "mid-flight stop discards candidate pixels and pending history");
        }
        std::cout << "Gradation tool contracts passed (" << checks << " checks)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
