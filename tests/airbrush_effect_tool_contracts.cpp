#include "retas/airbrush_effect_tool.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#include <unistd.h>

namespace {
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::DocumentData fixture(int depth = 32, double dpi = 144) {
    auto data = retas::make_document(5, 3, depth, dpi);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    auto& raster = *data.active_plane()->raster;
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 5; ++x)
            raster.set_pixel(x, y,
                             x < 2   ? retas::Pixel::rgba8(255, 0, 0)
                             : x < 4 ? retas::Pixel::rgba8(0, 0, 255)
                                     : retas::Pixel::rgba8(0, 255, 0));
    data.active_plane()->pixels_changed = false;
    return data;
}
// Independent scalar oracle against an explicitly expected solved mask. It
// does not invoke either the shared flood solver or the effect mean helper.
retas::Raster mean(const retas::Raster& source, const retas::BinaryMask& bits, int radius) {
    auto result = source;
    for (int y = 0; y < source.height; ++y)
        for (int x = 0; x < source.width; ++x) {
            if (!bits.test(x, y))
                continue;
            std::uint64_t t{}, p{}, a{}, r{}, g{}, b{};
            for (int yy = std::max(0, y - radius); yy < std::min(source.height, y + radius + 1); ++yy)
                for (int xx = std::max(0, x - radius); xx < std::min(source.width, x + radius + 1); ++xx) {
                    if (!bits.test(xx, yy))
                        continue;
                    auto value = source.pixel(xx, yy);
                    ++t;
                    a += value.a;
                    if (value.a) {
                        ++p;
                        r += value.r;
                        g += value.g;
                        b += value.b;
                    }
                }
            retas::Pixel value{std::uint16_t(p ? r / p : 65535), std::uint16_t(p ? g / p : 65535),
                               std::uint16_t(p ? b / p : 65535), std::uint16_t(t ? a / t : 0)};
            if (source.depth == 32)
                value = retas::Pixel::rgba8(value.r / 256, value.g / 256, value.b / 256, value.a / 256);
            result.set_pixel(x, y, value);
        }
    return result;
}
retas::BinaryMask stripes() {
    retas::BinaryMask bits(5, 3);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 4; ++x)
            bits.set(x, y);
    return bits;
}
retas::AirbrushEffectSettings settings() {
    retas::AirbrushEffectSettings s;
    s.effect_size_px = 1;
    return s;
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after >= 0 && fail_after-- == 0)
        throw std::bad_alloc();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

int main() {
    using namespace retas;
    try {
        for (int depth : {32, 64}) {
            {
                Document doc(fixture(depth));
                const auto before = doc.data;
                const auto original = encode_cel(doc.data);
                const auto expected = mean(*doc.data.active_plane()->raster, stripes(), 1);
                AirbrushEffectToolSession session(doc, settings(), false);
                check(session.append({0.9, 1.9}).accepted && session.append({2.1, 1.2}).accepted,
                      "discrete append captures two samples");
                check(session.samples()[0].color == Pixel::rgba8(255, 0, 0) &&
                          session.samples()[1].color == Pixel::rgba8(0, 0, 255),
                      "colors retain click order and native lanes");
                check(session.move({4, 1}).handled && session.samples().size() == 2, "move does not append");
                check(encode_cel(doc.data) == original && !doc.can_undo() && !doc.modified(),
                      "append and move only change transient state");
                const auto output = session.finish();
                check(output.performed && !output.cancelled && output.changed_pixels == 6,
                      "point seeded kernel changes only adjacent admitted regions");
                check(doc.data.active_plane()->raster->same_pixels(expected),
                      "seeded square kernel matches independent expected stripe mask");
                check(doc.data.active_plane()->raster->pixel(4, 1) == Pixel::rgba8(0, 255, 0),
                      "unseeded green region remains unchanged");
                check(output.document_damage ==
                          Rect{output.dirty.x, output.dirty.y, output.dirty.width + 1, output.dirty.height + 1},
                      "active tool damage increments only right and bottom");
                check(session.finished() && !session.active() && session.samples().empty(),
                      "finish releases captured transient state");
                check(doc.modified() && doc.can_undo(), "finish publishes history and dirtiness");
                doc.undo();
                check(!doc.can_undo() && doc.can_redo() &&
                          doc.data.active_plane()->raster->same_pixels(*before.active_plane()->raster),
                      "one Undo restores complete source");
                doc.redo();
                check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(expected),
                      "one Redo restores the complete effect");
                const auto file = std::filesystem::temp_directory_path() /
                                  ("paintman-abef-" + std::to_string(getpid()) + "-" + std::to_string(depth) + ".cel");
                doc.save(file);
                auto reopened = decode_cel(read_file(file));
                std::filesystem::remove(file);
                check(reopened.active_plane()->raster->same_pixels(expected),
                      "CEL save/reopen retains final raster only");
            }
            {
                Document doc(fixture(depth));
                doc.data.layers[0].common.x = 30;
                doc.data.layers[0].common.y = -7;
                doc.data.active_plane()->common.x = 1000;
                doc.data.active_plane()->common.y = 1000;
                auto bits = std::make_shared<BinaryMask>(7, 5);
                for (int y = 1; y < 4; ++y)
                    for (int x = 1; x < 5; ++x)
                        if (!(x == 2 && y == 2))
                            bits->set(x, y);
                doc.set_region_selection({SelectionLayerState::Mask, {1, 1, 4, 3}, {29, -8}, bits, {7, 5}});
                auto expected_bits = stripes();
                expected_bits.set(1, 1, false);
                const auto expected = mean(*doc.data.active_plane()->raster, expected_bits, 1);
                AirbrushEffectToolSession session(doc, settings(), false);
                check(session.append({30.1, -5.9}).accepted && session.append({32.1, -5.9}).accepted,
                      "nonzero owner origin maps document samples to raster");
                const auto result = session.finish();
                check(result.performed && doc.data.active_plane()->raster->same_pixels(expected),
                      "translated mask hole gates both centers and neighborhood after seed solve");
                check(result.document_damage.x == result.dirty.x + 30 && result.document_damage.y == result.dirty.y - 7,
                      "document damage maps captured owner origin");
            }
            {
                Document doc(fixture(depth));
                doc.set_region_selection(full_selection(1, 1, {100, 100}, {1, 1}));
                auto expected = mean(*doc.data.active_plane()->raster, stripes(), 1);
                AirbrushEffectToolSession session(doc, settings(), false);
                session.append({0, 1});
                session.append({2, 1});
                check(session.finish().performed && doc.data.active_plane()->raster->same_pixels(expected),
                      "native state1 bypasses area cleanup");
            }
            {
                Document doc(fixture(depth));
                AirbrushEffectToolSession session(doc, settings(), false);
                session.append({0, 1});
                session.append({2, 1});
                session.append({4, 1});
                check(session.remove_last().handled && session.samples().size() == 2 &&
                          session.samples()[1].color == Pixel::rgba8(0, 0, 255),
                      "remove last pops exactly one typed pair");
                check(session.nudge({1, 0}).handled && session.samples()[0].point.x == 1 &&
                          session.samples()[1].point.x == 3 && session.samples()[0].color == Pixel::rgba8(255, 0, 0),
                      "nudge translates all points and preserves colors");
                check(session.finish().performed, "nudged same-color regions finish");
            }
            {
                // Nudge seeds into a new color while preserving their captured
                // classes. Fast map must not invent the new color as a class.
                Document doc(fixture(depth));
                const auto before = encode_cel(doc.data);
                AirbrushEffectToolSession session(doc, settings(), false);
                session.append({0, 1});
                session.append({1, 1});
                session.nudge({2, 0});
                check(!session.finish().performed && encode_cel(doc.data) == before && !doc.can_undo(),
                      "nudged unmatched region is skipped by explicit captured-color map");
            }
            {
                auto data = fixture(depth);
                auto& image = *data.active_plane()->raster;
                const auto expected = mean(image, stripes(), 1);
                std::vector<AirbrushEffectSamplePair> samples{{{0, 1}, image.pixel(0, 1)}, {{2, 1}, image.pixel(2, 1)}};
                auto a = data;
                std::reverse(samples.begin(), samples.end());
                check(apply_airbrush_effect_points(a, samples, 1).performed &&
                          a.active_plane()->raster->same_pixels(expected),
                      "explicit ordered colors produce equivalent means when click order reverses");
                for (int count : {250, 251}) {
                    auto b = data;
                    std::vector<AirbrushEffectSamplePair> repeated;
                    for (int i = 0; i < count; ++i)
                        repeated.push_back({{i % 2 ? 4.0 : 2.0, 1}, Pixel::rgba8(255, 0, 0)});
                    const auto output = apply_airbrush_effect_points(b, repeated, 1);
                    BinaryMask fallback_bits(5, 3);
                    for (int y = 0; y < 3; ++y)
                        for (int x = 2; x < 5; ++x)
                            fallback_bits.set(x, y);
                    check(output.handled && output.performed == (count == 251),
                          "250/251 supplied pair count chooses captured-class map or direct scratch fallback");
                    check(b.active_plane()->raster->same_pixels(count == 251 ? mean(image, fallback_bits, 1) : image),
                          "direct fallback mean retains solved colors absent from captured class list");
                }
            }
            {
                Document doc(fixture(depth, 254));
                auto s = settings();
                s.effect_size_mm = .1;
                s.effect_size_px = 7;
                const auto expected = mean(*doc.data.active_plane()->raster, stripes(), 1);
                AirbrushEffectToolSession session(doc, s, true);
                session.append({0, 1});
                session.append({2, 1});
                check(session.finish().performed && doc.data.active_plane()->raster->same_pixels(expected),
                      "physical size resolves against captured owner DPI");
                check(s.effect_size_px == 7 && s.effect_size_mm == .1, "provider dual unit fields are not overwritten");
            }
        }
        {
            Document doc(fixture());
            AirbrushEffectToolSession session(doc, settings(), false);
            session.append({0, 1});
            session.append({2, 1});
            auto latest = settings();
            latest.effect_size_px = 2;
            const auto expected = mean(*doc.data.active_plane()->raster, stripes(), 2);
            check(session.finish(latest, false).performed && doc.data.active_plane()->raster->same_pixels(expected),
                  "finish consumes current provider size without recapturing colors");
        }
        for (int count : {0, 1, 2}) {
            Document doc(fixture());
            auto zero = settings();
            if (count == 2)
                zero.effect_size_px = 0;
            const auto bytes = encode_cel(doc.data);
            AirbrushEffectToolSession session(doc, zero, false);
            for (int i = 0; i < count; ++i)
                session.append({double(i * 2), 1});
            const auto result = session.finish();
            check(result.handled && !result.performed && session.finished() && session.samples().empty() &&
                      !doc.can_undo() && encode_cel(doc.data) == bytes,
                  "minimum count and zero effective size no-op cleanly");
        }
        {
            auto data = make_document(5, 3);
            data.layers[0].common.flags[2] = 1;
            data.active_plane()->common.flags[2] = 1;
            auto& raster = *data.active_plane()->raster;
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 5; ++x)
                    raster.set_pixel(x, y, x < 4 ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(0, 0, 255));
            Document doc(data);
            auto selected = std::make_shared<BinaryMask>(5, 3);
            for (int y = 0; y < 3; ++y)
                for (int x : {0, 2, 3, 4})
                    selected->set(x, y);
            doc.set_region_selection({SelectionLayerState::Mask, {0, 0, 5, 3}, {}, selected, {5, 3}});
            const auto expected = mean(raster, *selected, 1);
            AirbrushEffectToolSession session(doc, settings(), false);
            session.append({0, 1});
            session.append({4, 1});
            check(
                session.finish().performed && doc.data.active_plane()->raster->same_pixels(expected),
                "selection hole is cleared after solving and does not prevent seed reaching far same-color component");
        }
        {
            Document doc(fixture());
            AirbrushEffectToolSession session(doc, settings(), false);
            session.append({1, 1});
            check(session.escape().cancelled && session.finished() && session.samples().empty() && !doc.can_undo(),
                  "Escape cancels a sole point");
            AirbrushEffectToolSession second(doc, settings(), false);
            second.append({0, 1});
            second.append({2, 1});
            second.cancel();
            check(second.finished() && second.samples().empty() && !doc.modified(),
                  "explicit cancel clears all transient state");
        }
        for (int mutation = 0; mutation < 5; ++mutation) {
            Document doc(fixture());
            AirbrushEffectToolSession session(doc, settings(), false);
            session.append({0, 1});
            session.append({2, 1});
            switch (mutation) {
            case 0:
                doc.transact("other",
                             [](auto& d) { d.active_plane()->raster->set_pixel(4, 1, Pixel::rgba8(0, 0, 0)); });
                break;
            case 1:
                doc.data.layers[0].common.x = 1;
                break;
            case 2:
                doc.data.active_plane()->raster->set_pixel(4, 1, Pixel::rgba8(0, 0, 0));
                break;
            case 3:
                doc.set_region_selection(rectangle_selection({0, 0, 2, 2}));
                break;
            case 4:
                doc.data.active_plane()->common.opacity_mode = 5;
                break;
            }
            const auto state = encode_cel(doc.data);
            const auto generation = doc.state_generation();
            const auto undo = doc.can_undo();
            const auto result = session.finish();
            check(result.stale && !result.performed && session.finished() && session.samples().empty() &&
                      encode_cel(doc.data) == state && doc.state_generation() == generation && doc.can_undo() == undo,
                  "stale target fails closed without changing newer document");
        }
        {
            Document doc(fixture());
            AirbrushEffectToolSession session(doc, settings(), false);
            session.append({0, 1});
            session.append({2, 1});
            std::stop_source stop;
            stop.request_stop();
            const auto bytes = encode_cel(doc.data);
            const auto result = session.finish(stop.get_token());
            check(result.cancelled && session.finished() && session.samples().empty() &&
                      encode_cel(doc.data) == bytes && !doc.can_undo(),
                  "prepublication cancellation rolls back entire effect");
        }
        {
            bool success{};
            int cancellations{};
            for (long allocation = 0; allocation < 150 && !success; ++allocation) {
                Document doc(fixture());
                AirbrushEffectToolSession session(doc, settings(), false);
                session.append({0, 1});
                session.append({2, 1});
                const auto bytes = encode_cel(doc.data);
                std::stop_source during;
                allocation_stop = &during;
                stop_after = allocation;
                const auto result = session.finish(during.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (during.stop_requested()) {
                    ++cancellations;
                    check(result.cancelled && !result.performed && session.finished() && session.samples().empty() &&
                              encode_cel(doc.data) == bytes && !doc.can_undo() && !doc.modified(),
                          "cancellation through solve, kernel, or history staging preserves the complete ledger");
                } else
                    success = result.performed;
            }
            check(success && cancellations > 15,
                  "cancellation sweep reaches complete publication after all allocation stages");
        }
        {
            int faults{};
            bool successful{};
            for (long allocation = 0; allocation < 150 && !successful; ++allocation) {
                Document doc(fixture());
                AirbrushEffectToolSession session(doc, settings(), false);
                session.append({0, 1});
                session.append({2, 1});
                const auto bytes = encode_cel(doc.data);
                const auto generation = doc.state_generation();
                AirbrushEffectToolResult result;
                fail_after = allocation;
                try {
                    result = session.finish();
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                }
                fail_after = -1;
                successful = result.performed;
                if (!successful) {
                    ++faults;
                    check(!doc.can_undo() && !doc.modified() && doc.state_generation() == generation &&
                              encode_cel(doc.data) == bytes,
                          "allocation failure preserves pixels, CEL, history and dirty ledger");
                }
                check(session.finished() && session.samples().empty(), "every terminal allocation path clears capture");
            }
            check(successful && faults > 15, "finalize allocation sweep reaches one complete publication");
            Document doc(fixture());
            AirbrushEffectToolSession session(doc, settings(), false);
            fail_after = 0;
            auto result = session.append({0, 1});
            fail_after = -1;
            check(!result.accepted && session.finished() && session.samples().empty() && !doc.can_undo(),
                  "paired append allocation fault ends capture atomically");
        }
        for (int invalid = 0; invalid < 4; ++invalid) {
            auto d = fixture();
            switch (invalid) {
            case 0:
                d.active_plane()->common.opacity_mode = 5;
                break;
            case 1:
                d.active_plane()->raster->depth = 8;
                break;
            case 2:
                d.layers[0].family = 0x22100000;
                break;
            case 3:
                d.layers[0].common.resolution = 72;
                break;
            }
            const auto result = apply_airbrush_effect_points(d, {}, 1);
            check(!result.handled && !result.error.empty(), "unimplemented target branches are rejected explicitly");
        }
        for (int lane = 0; lane < 4; ++lane) {
            Document doc(fixture());
            const auto before = encode_cel(doc.data);
            const auto tiles = doc.data.active_plane()->raster->tiles;
            const auto generation = doc.state_generation();
            Pixel color = Pixel::rgba8(255, 0, 0);
            switch (lane) {
            case 0:
                color.r = 1;
                break;
            case 1:
                color.g = 1;
                break;
            case 2:
                color.b = 1;
                break;
            case 3:
                color.a = 1;
                break;
            }
            const std::array<AirbrushEffectSamplePair, 2> pairs{{{{0, 1}, color}, {{2, 1}, Pixel::rgba8(0, 0, 255)}}};
            const auto result = apply_airbrush_effect_points(doc.data, pairs, 1);
            check(!result.handled && !result.performed && !result.error.empty(),
                  "32-bit raw API rejects every noncanonical captured lane");
            check(encode_cel(doc.data) == before && doc.data.active_plane()->raster->tiles == tiles &&
                      !doc.data.active_plane()->pixels_changed && !doc.modified() && !doc.can_undo() &&
                      doc.state_generation() == generation,
                  "noncanonical raw colors leave pixels, ownership, dirty and history state unchanged");
        }
        {
            auto data = fixture(64);
            auto& raster = *data.active_plane()->raster;
            const Pixel red{65534, 2, 3, 5}, blue{6, 7, 65533, 9};
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 4; ++x)
                    raster.set_pixel(x, y, x < 2 ? red : blue);
            const auto expected = mean(raster, stripes(), 1);
            const std::array<AirbrushEffectSamplePair, 2> pairs{{{{0, 1}, red}, {{2, 1}, blue}}};
            const auto result = apply_airbrush_effect_points(data, pairs, 1);
            check(result.handled && result.performed && data.active_plane()->raster->same_pixels(expected),
                  "64-bit raw API admits and preserves genuine noncanonical low-byte sample precision");
        }
        {
            Document doc(fixture());
            AirbrushEffectToolSession session(doc, settings(), false);
            session.append({0, 1});
            check(!session.nudge({std::numeric_limits<double>::infinity(), 0}).handled && session.finished() &&
                      session.samples().empty(),
                  "invalid nudge terminates and clears captured pairs");
            AirbrushEffectToolSession next(doc, settings(), false);
            check(!next.append({std::numeric_limits<double>::quiet_NaN(), 0}).handled && next.finished(),
                  "invalid append terminates capture without history");
        }
        std::cout << checks << " ABEF multisample contracts passed\n";
    } catch (const std::exception& e) {
        fail_after = stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << e.what() << '\n';
        return 1;
    }
}
