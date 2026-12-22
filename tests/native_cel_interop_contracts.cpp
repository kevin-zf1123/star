#include "retas/document.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F operation, const char* message) {
    try {
        operation();
    } catch (const std::exception&) {
        ++checks;
        return;
    }
    throw std::runtime_error(message);
}
struct PreviewSpec {
    std::uint16_t kind;
    int width, height;
};
void check_preview(const retas::Bytes& encoded, std::initializer_list<PreviewSpec> expected, bool dga = false) {
    retas::Reader file(encoded);
    check(file.bytes(4) == retas::ascii(dga ? "CDGA" : "CCEL"), "native preview magic");
    check(file.u16() == 0x0100, "native preview version");
    auto preview = file.section();
    for (const auto& item : expected) {
        check(preview.u16() == item.kind, "native preview discriminator order");
        auto image = retas::decode_offscreen(preview);
        check(image.width == item.width && image.height == item.height, "native preview fitted geometry");
        check(image.depth == 32 && image.color_order == 3, "native preview pixel format");
        check(image.pixel(0, 0) == retas::Pixel::rgba8(255, 255, 255) &&
                  image.pixel(image.width - 1, image.height - 1) == retas::Pixel::rgba8(255, 255, 255),
              "blank native preview has an opaque white canvas");
    }
    check(preview.remaining() == 0, "native preview has no unmodeled records");
}
void check_ordinals(const retas::DocumentData& document) {
    for (std::size_t layer_index = 0; layer_index < document.layers.size(); ++layer_index) {
        const auto& layer = document.layers[layer_index];
        if (layer.opaque)
            continue;
        check(layer.common.field_14 == static_cast<int>(layer_index) + 1, "layer one-based ordinal");
        for (std::size_t plane_index = 0; plane_index < layer.planes.size(); ++plane_index) {
            const auto& plane = layer.planes[plane_index];
            if (!plane.opaque)
                check(plane.common.field_14 == static_cast<int>(plane_index) + 1, "plane one-based ordinal");
        }
    }
}
}  // namespace

int main() {
    using namespace retas;
    try {
        auto document = make_document(2200, 1300);
        document.layers.front().common.field_14 = -71;
        document.layers.front().planes.front().common.field_14 = -72;
        auto second = document.layers.front();
        second.common.name = ascii("Layer 2");
        second.common.field_14 = -81;
        second.planes.front().common.field_14 = -82;
        second.planes.push_back(second.planes.front());
        second.planes.back().common.name = ascii("Plane 2");
        second.planes.back().common.field_14 = -83;
        document.layers.push_back(std::move(second));
        document.current_layer = 1;
        document.layers[1].current_plane = 1;

        const auto canonical = encode_cel(document);
        check_ordinals(decode_cel(canonical));
        check(document.layers[0].common.field_14 == -71 && document.layers[0].planes[0].common.field_14 == -72 &&
                  document.layers[1].common.field_14 == -81 && document.layers[1].planes[0].common.field_14 == -82 &&
                  document.layers[1].planes[1].common.field_14 == -83,
              "canonical write does not mutate live ordinal state");
        check_preview(canonical, {{1, 128, 76}, {2, 64, 38}, {4, 160, 94}});

        auto replay = decode_cel(canonical);
        replay.layers[0].common.field_14 = -9;
        check(encode_cel(replay, SavePolicy::ExactRaw, true) == canonical, "ExactRaw bypasses ordinal normalization");
        auto dga = document;
        dga.dga = true;
        check_preview(encode_cel(dga), {{1, 128, 76}, {2, 64, 38}}, true);
        auto small_compat = make_document(16, 12);
        for (const auto compression : {0, 6}) {
            const auto bytes = encode_cel(small_compat, SavePolicy::LegacyCanonical, false, compression, true);
            check_preview(bytes, {{8, 16, 12}, {1, 128, 96}, {2, 64, 48}, {4, 160, 120}});
            check(decode_cel(bytes).base.width() == 16, "v5 reader still finds ordinary base section");
            auto compatible_dga = small_compat;
            compatible_dga.dga = true;
            check_preview(encode_cel(compatible_dga, SavePolicy::LegacyCanonical, false, compression, true),
                          {{8, 16, 12}, {1, 128, 96}, {2, 64, 48}}, true);
            check(encode_cel(decode_cel(bytes), SavePolicy::ExactRaw, true, 99, true) == bytes,
                  "ExactRaw ignores compatibility and compression options");
        }
        check_preview(encode_cel(make_document(2340, 1654)), {{1, 128, 90}, {2, 64, 46}, {4, 160, 114}});

        auto averaging = make_document(256, 1);
        for (int x = 0; x < 256; ++x)
            averaging.active_plane()->raster->set_pixel(x, 0,
                                                        x % 2 ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(0, 0, 0));
        const auto average_bytes = encode_cel(averaging);
        Reader average_file(average_bytes);
        average_file.take(6);
        auto average_preview = average_file.section();
        check(average_preview.u16() == 1, "averaging preview discriminator");
        const auto averaged = decode_offscreen(average_preview).pixel(0, 0);
        check(averaged.r == 127 * 257 && averaged.g == 127 * 257 && averaged.b == 127 * 257 && averaged.a == 65535,
              "native preview uses an integer footprint average instead of nearest neighbor");

        auto blocked = make_document(8, 8);
        blocked.unrestored_external_content = true;
        rejects([&] { (void)encode_cel(blocked); }, "unrestored external plane must block canonical write");

        if (const char* path = std::getenv("PAINTMAN_NATIVE_INTEROP_GOLDEN"); path && *path) {
            const auto bytes = read_file(std::filesystem::path(path));
            auto golden = decode_cel(bytes);
            check_ordinals(golden);
            auto rewritten = decode_cel(encode_cel(golden));
            check_ordinals(rewritten);
            check(rewritten.base.width() == golden.base.width() && rewritten.base.height() == golden.base.height(),
                  "external native golden geometry survives canonical rewrite");
            check(rewritten.layers.size() == golden.layers.size(),
                  "external native golden layer count survives canonical rewrite");
            for (std::size_t layer = 0; layer < golden.layers.size(); ++layer) {
                check(rewritten.layers[layer].planes.size() == golden.layers[layer].planes.size(),
                      "external native golden plane count survives canonical rewrite");
                for (std::size_t plane = 0; plane < golden.layers[layer].planes.size(); ++plane)
                    check(rewritten.layers[layer].planes[plane].specific == golden.layers[layer].planes[plane].specific,
                          "unchanged external native plane payload remains exact");
            }
            std::cout << "external native golden: " << path << '\n';
        }
        std::cout << "PASS " << checks << " native CEL interop checks\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
