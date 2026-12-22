#include "retas/vector_geometry.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/png.hpp"
#include <bit>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
std::uint64_t packed(Pixel p) {
    return std::uint64_t(p.a) << 48 | std::uint64_t(p.b) << 32 | std::uint64_t(p.g) << 16 | p.r;
}
DocumentData line_document(int depth, bool two_planes = false) {
    auto data = make_document(32, 24, depth);
    auto& layer = data.layers[0];
    layer.family = 0x22100000;
    layer.planes.clear();
    VectorLineArchive archive;
    archive.high_water.fill(-1);
    for (int i = 0; i < (two_planes ? 2 : 1); ++i) {
        archive.vertices.push_back({2 * i, {128, 128, {i}}, Bytes{0xa1}});
        archive.vertices.push_back({2 * i + 1, {384, 128, {i}}, Bytes{0xa2}});
        archive.subcurves.push_back({i, {2 * i, 2 * i + 1, 128, 128, i, {}}, Bytes{0xb1}});
        VectorModelCurve model;
        model.subcurves = {i};
        model.flags = 3;
        model.line = i;
        model.scalars[4] = 96;
        model.scalars[5] = 96;
        model.scalars[6] = 417;
        model.scalars[7] = 161;
        model.targets = {-1, -1};
        model.crosspoints = {-1, -1};
        archive.models.push_back({i, model, Bytes{0xc1}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(16.0f);
        line.color = packed(i ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(0, 0, 255));
        line.archived_bounds = {96, 96, 417, 161};
        archive.lines.push_back({i, line, Bytes{0xd1}});
        Plane plane;
        plane.family = 0x21110001;
        plane.common = layer.common;
        plane.common.flags[2] = i == 0;
        plane.common.color = line.color;
        Writer refs;
        refs.i32(1);
        refs.i32(i);
        refs.u8(0xe1);
        plane.specific = std::move(refs.data);
        layer.planes.push_back(std::move(plane));
    }
    archive.high_water[0] = int(archive.vertices.size()) - 1;
    archive.high_water[2] = archive.high_water[3] = archive.high_water[5] = int(archive.lines.size()) - 1;
    archive.header_suffix = {0xf1};
    archive.body_suffix = {0xf2};
    archive.layer_suffix = {0xf3};
    layer.specific = encode_vector_line_archive(archive);
    return data;
}
void samples_match(const DocumentData& data) {
    const auto full = data.composite();
    for (const auto [x, y] : {std::pair{0, 0}, {8, 8}, {12, 8}, {24, 8}, {12, 5}, {31, 23}})
        check(full.pixel(x, y) == data.composite_pixel(x, y),
              "incremental vector sampling uses the same owner batch as full rendering");
}
void unchanged_archive(const DocumentData& data, const Bytes& specific, const Bytes& plane) {
    check(data.layers[0].specific == specific && data.layers[0].planes[0].specific == plane,
          "derived rendering preserves all raw pool bits, geometry bounds and archive suffixes");
    check(!data.layers[0].planes[0].raster && !data.layers[0].planes[0].pixels_changed,
          "derived vector pixels never replace an archived plane raster or its persistence state");
}
}  // namespace
int main() {
    try {
        for (const int depth : {32, 64}) {
            auto data = line_document(depth);
            const auto specific = data.layers[0].specific, plane = data.layers[0].planes[0].specific;
            check(!data.has_unrendered_content(), "ordinary isolated vector line is admitted by the document renderer");
            const auto full = data.composite(depth);
            check(full.pixel(12, 8) == Pixel::rgba8(0, 0, 255) && !full.pixel(12, 5).a,
                  "native vector geometry produces literal blue center and transparent exterior pixels");
            samples_match(data);
            unchanged_archive(data, specific, plane);
            const auto png = encode_png(full, {PngFilter::Paeth, depth == 64});
            check(png.size() > 33 && png[24] == (depth == 64 ? 16 : 8) && png[25] == 6,
                  "derived vector surface exports actual RGBA8 or RGBA16 PNG");
            const auto saved = encode_cel(data);
            const auto reopened = decode_cel(saved);
            check(!reopened.has_unrendered_content() && !reopened.preview.empty(),
                  "supported native vector CEL receives a current document preview");
            check(reopened.layers[0].specific == specific && reopened.layers[0].planes[0].specific == plane &&
                      !reopened.active_plane()->raster,
                  "CEL write and reopen retain native vector records instead of serializing transient pixels");
            check(reopened.composite(depth).same_pixels(full),
                  "reopened native vector geometry renders the same pixels");
            auto& common = data.layers[0].planes[0].common;
            common.width = common.height = 1;
            common.resolution = 27;
            common.opacity = 0;
            common.opacity_mode = 5;
            common.x = std::numeric_limits<int>::max();
            common.y = std::numeric_limits<int>::min();
            check(
                !data.has_unrendered_content() && data.composite(depth).same_pixels(full),
                "pure line cache uses owner dimensions and material color independently of plane Common raster fields");
            data.layers[0].common.x = 3;
            data.layers[0].common.y = -2;
            check(data.composite_pixel(15, 6) == Pixel::rgba8(0, 0, 255) && !data.composite_pixel(12, 8).a,
                  "root composition translates the owner-local vector surface exactly once");
            samples_match(data);
            unchanged_archive(data, specific, plane);
            data.layers[0].common.x = std::numeric_limits<int>::min();
            data.layers[0].common.y = std::numeric_limits<int>::max();
            check(!data.composite(depth).pixel(12, 8).a && !data.composite_pixel(12, 8).a,
                  "extreme vector owner translation clips in wide arithmetic without wrapping");
        }
        auto planes = line_document(32, true);
        check(planes.composite_pixel(12, 8) == Pixel::rgba8(255, 0, 0),
              "shared owner cache retains the higher vector plane at an opaque overlap");
        planes.layers[0].planes[1].common.flags[1] = 0;
        check(planes.composite_pixel(12, 8) == Pixel::rgba8(0, 0, 255),
              "hidden vector plane is omitted from the shared cache");
        planes.layers[0].common.flags[1] = 0;
        check(!planes.composite_pixel(12, 8).a, "hidden vector owner contributes no root pixels");
        auto precise = line_document(64);
        auto precise_archive = decode_vector_line_archive(precise.layers[0]);
        const Pixel precise_color{0x0100, 0x1234, 0xfedc, 65535};
        precise_archive.lines[0].value.color = packed(precise_color);
        precise.layers[0].specific = encode_vector_line_archive(precise_archive);
        check(precise.composite(64).pixel(12, 8) == precise_color,
              "64-bit vector document composition retains the native material's low channel bits");
        check(precise.composite_pixel(12, 8) == Pixel::rgba8(1, 0x12, 0xfe) &&
                  precise.composite().pixel(12, 8) == Pixel::rgba8(1, 0x12, 0xfe),
              "32-bit vector display uses native Color64 high bytes before root composition");
        auto editable = line_document(32);
        Document document(editable);
        document.transact("Line color", [](auto& candidate) {
            set_vector_plane_line_color(candidate.layers[0], 0, packed(Pixel::rgba8(0, 255, 0)));
        });
        check(document.can_undo(), "native vector pool color transaction creates document history");
        check(document.data.composite_pixel(12, 8) == Pixel::rgba8(0, 255, 0),
              "vector color edit updates the derived document pixels");
        document.undo();
        check(document.data.composite_pixel(12, 8) == Pixel::rgba8(0, 0, 255),
              "vector color Undo restores rendered geometry color");
        document.redo();
        check(document.data.composite_pixel(12, 8) == Pixel::rgba8(0, 255, 0),
              "vector color Redo refreshes the rendered result");
        document.transact("Line width", [](auto& candidate) {
            auto archive = decode_vector_line_archive(candidate.layers[0]);
            archive.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(64.0f);
            candidate.layers[0].specific = encode_vector_line_archive(archive);
        });
        check(document.data.composite_pixel(12, 5) == Pixel::rgba8(0, 255, 0),
              "committed native half-width edit expands the real vector outline");
        document.undo();
        check(!document.data.composite_pixel(12, 5).a, "width Undo restores exterior transparency");
        document.redo();
        check(document.data.composite_pixel(12, 5) == Pixel::rgba8(0, 255, 0), "width Redo restores expanded pixels");
        check(decode_cel(encode_cel(document.data)).composite().same_pixels(document.data.composite()),
              "width and color edits persist through native CEL reopening");
        for (const int depth : {32, 64}) {
            auto fallback = line_document(depth);
            auto archive = decode_vector_line_archive(fallback.layers[0]);
            archive.vertices[0].value.x = 1024;
            archive.vertices[0].value.y = -2048;
            archive.vertices[1].value.x = 1024;
            archive.vertices[1].value.y = 2048;
            archive.subcurves[0].value.control_x = 2048;
            archive.subcurves[0].value.control_y = 192;
            archive.models[0].value.flags = 0;
            archive.high_water[1] = 3;
            archive.subcurves[0].value.scales = {0, 1, 2, 3};
            for (int i = 0; i < 4; ++i) {
                const auto t = std::array{0.0f, 0.25f, 0.75f, 1.0f}[i];
                archive.scales.push_back(
                    {i,
                     {std::bit_cast<std::uint32_t>(i == 0 || i == 3 ? 1.0f : 0.5f), std::bit_cast<std::uint32_t>(t)},
                     {}});
            }
            archive.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(4096.0f);
            const auto color = depth == 64 ? Pixel{0x1234, 0xabcd, 0x5678, 65535} : Pixel::rgba8(19, 171, 86);
            archive.lines[0].value.color = packed(color);
            fallback.layers[0].specific = encode_vector_line_archive(archive);
            const auto specific = fallback.layers[0].specific, plane = fallback.layers[0].planes[0].specific;
            check(!fallback.has_unrendered_content(),
                  "native analytic full-block fallback is admitted through the document owner");
            const auto full = fallback.composite(depth);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    check(full.pixel(x, y) == color,
                          "native sampled nearest point and width profile fill every owner pixel");
            samples_match(fallback);
            unchanged_archive(fallback, specific, plane);
            const auto reopened = decode_cel(encode_cel(fallback));
            check(!reopened.preview.empty() && !reopened.has_unrendered_content() &&
                      reopened.composite(depth).same_pixels(full),
                  "CEL save and reopen derive a current preview and full-block surface from unchanged native records");
            unchanged_archive(reopened, specific, plane);
            archive.scales[1].value.scale_bits = archive.scales[2].value.scale_bits =
                std::bit_cast<std::uint32_t>(0.125f);
            fallback.layers[0].specific = encode_vector_line_archive(archive);
            check(!fallback.has_unrendered_content(),
                  "a rejected native profile hit is supported and produces an empty surface");
            const auto empty = fallback.composite(depth);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    check(!empty.pixel(x, y).a,
                          "changing only the interior native width profile clears the full-block fallback");
            samples_match(fallback);
        }
        {
            auto density = line_document(32);
            density.layers[0].common.opacity = 50;
            density.preview = ascii("stale density preview");
            const auto reopened = decode_cel(encode_cel(density));
            check(reopened.preview != density.preview && reopened.layers[0].specific == density.layers[0].specific,
                  "native output can refresh half-density Line preview while preserving raw geometry");
            Reader preview(reopened.preview);
            check(preview.u16() == 1, "half-density Line CEL thumbnail tag");
            check(decode_offscreen(preview).pixel(48, 32) == Pixel::rgba8(128, 128, 255),
                  "saved Line preview scales density once before native opaque white background");
        }
        {
            auto mixed = line_document(32);
            mixed.layers[0].common.resolution = 72;
            check(!mixed.has_unrendered_content(),
                  "native image admits finite positive mixed owner DPI independently of print certificates");
        }
        for (int kind = 0; kind < 7; ++kind) {
            auto unsupported = line_document(32);
            unsupported.preview = ascii("retained native preview");
            if (kind == 0)
                unsupported.layers[0].common.resolution = 0;
            if (kind == 1)
                unsupported.layers[0].common.opacity = 101;
            if (kind == 2)
                unsupported.layers[0].common.opacity_mode = 2;
            if (kind == 3)
                unsupported.layers[0].planes[0].family = 0x21210001;
            if (kind == 4)
                unsupported.layers[0].specific = {1, 2, 3};
            if (kind == 5) {
                auto archive = decode_vector_line_archive(unsupported.layers[0]);
                archive.lines[0].value.half_width_bits = 0x7f800000u;
                unsupported.layers[0].specific = encode_vector_line_archive(archive);
            }
            if (kind == 6)
                unsupported.layers[0].common.depth = 8;
            check(unsupported.has_unrendered_content(),
                  "unclosed vector profile or owner contract remains unsupported");
            const auto reopened = decode_cel(encode_cel(unsupported));
            check(reopened.preview == unsupported.preview &&
                      reopened.layers[0].specific == unsupported.layers[0].specific,
                  "unsupported vector archive preserves its original preview and raw records on save");
        }
        std::cout << checks << " vector document behavior checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
