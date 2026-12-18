#include "retas/retas_resources.hpp"
#include "retas/tga.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

int checks{};

void check(bool value, const char* label) {
    ++checks;
    if (!value) throw std::runtime_error(label);
}

template<class Function>
void rejects(Function&& function, const char* label) {
    bool failed = false;
    try {
        function();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, label);
}

void put_u16le(retas::Bytes& bytes, std::size_t offset, std::uint16_t value) {
    bytes.at(offset) = static_cast<std::uint8_t>(value);
    bytes.at(offset + 1) = static_cast<std::uint8_t>(value >> 8);
}

void put_u32le(retas::Bytes& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        bytes.at(offset + i) = static_cast<std::uint8_t>(value >> (i * 8));
}

void put_u32be(retas::Bytes& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        bytes.at(offset + i) = static_cast<std::uint8_t>(value >> ((3 - i) * 8));
}

std::uint32_t get_u32be(const retas::Bytes& bytes, std::size_t offset) {
    return (std::uint32_t(bytes.at(offset)) << 24) |
           (std::uint32_t(bytes.at(offset + 1)) << 16) |
           (std::uint32_t(bytes.at(offset + 2)) << 8) |
           std::uint32_t(bytes.at(offset + 3));
}

bool contains(const std::vector<std::uint16_t>& values, std::uint16_t value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

std::size_t set_bits(const retas::Bytes& bytes) {
    std::size_t result = 0;
    for (auto byte : bytes) result += std::popcount(byte);
    return result;
}

bool raster_contains(const retas::Raster& raster, retas::Pixel pixel) {
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x)
            if (raster.pixel(x, y) == pixel) return true;
    return false;
}

void archive_contracts() {
    using namespace retas;
    const Bytes base{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    check(!decode_retas_resource_archive(base), "plain image must have no archive");
    check(rewrite_retas_resource_archive(base, {}).size() == base.size(),
          "empty rewrite must not append an empty archive");

    std::vector<RetasResourceUpdate> updates{
        {retas_resource_mainline_mask, {0xff, 0x06, 0xaa, 0xbb, 0xcc}},
        {retas_resource_document_data, {4, 3, 2, 1}}};
    const auto encoded = rewrite_retas_resource_archive(base, updates);
    const auto archive = decode_retas_resource_archive(encoded);
    check(archive.has_value(), "written archive must parse");
    check(archive->directory_offset == base.size() + 2 + 5 + 2 + 4,
          "directory follows native resource records");
    check(archive->resources.size() == 2, "live resource count");
    check(archive->resources[0].directory_index == 0 &&
              archive->resources[1].directory_index == 1,
          "resource directory order");
    check(archive->find(retas_resource_mainline_mask)->payload == updates[0].payload,
          "ff01 payload roundtrip");
    check(archive->find(retas_resource_document_data)->payload == updates[1].payload,
          "ff06 payload roundtrip");
    check(rewrite_retas_resource_archive(encoded, {}) == encoded,
          "unchanged canonical archive must remain byte-identical");

    const auto old_directory = archive->directory_offset;
    std::array replacement{RetasResourceUpdate{retas_resource_mainline_mask, {9, 8, 7}}};
    const auto replaced = rewrite_retas_resource_archive(encoded, replacement);
    const auto reparsed = decode_retas_resource_archive(replaced);
    check(reparsed->find(retas_resource_mainline_mask)->payload == replacement[0].payload,
          "replacement payload selected");
    check(reparsed->find(retas_resource_document_data)->payload == updates[1].payload,
          "unknown sibling resource retained");
    check(reparsed->find(retas_resource_mainline_mask)->directory_index == 0,
          "replacement retains first matching slot");
    check(reparsed->find(retas_resource_mainline_mask)->record_offset == old_directory,
          "replacement appends where old directory started");
    check(std::equal(encoded.begin(), encoded.begin() + static_cast<std::ptrdiff_t>(old_directory),
                     replaced.begin()),
          "replacement retains all pre-directory bytes including old records");

    rejects([&] {
        std::array duplicate{updates[0], updates[0]};
        (void)rewrite_retas_resource_archive(base, duplicate);
    }, "duplicate updates must reject");
    rejects([&] {
        std::array invalid{RetasResourceUpdate{0, {1}}};
        (void)rewrite_retas_resource_archive(base, invalid);
    }, "resource id zero must reject");
    rejects([&] {
        std::array update{RetasResourceUpdate{retas_resource_mainline_mask, {1}}};
        (void)rewrite_retas_resource_archive(Bytes{}, update);
    }, "resource writer requires an encoded image prefix");
    rejects([&] {
        std::array update{RetasResourceUpdate{retas_resource_mainline_mask, {1}}};
        (void)rewrite_retas_resource_archive(Bytes(7, 0), update);
    }, "resource writer rejects a seven-byte image prefix");
    {
        std::array update{RetasResourceUpdate{retas_resource_mainline_mask, {1}}};
        const auto shortest = rewrite_retas_resource_archive(Bytes(8, 0), update);
        check(decode_retas_resource_archive(shortest).has_value(),
              "eight-byte image prefix roundtrip");
    }
    Bytes directory_only(retas_resource_directory_size, 0);
    std::copy_n(std::array<std::uint8_t, 8>{'R', 'E', 'T', 'A', 'S', 0, 1, 0}.begin(),
                8, directory_only.begin());
    rejects([&] { (void)decode_retas_resource_archive(directory_only); },
            "directory without an encoded image prefix must reject");

    auto malformed = encoded;
    const auto directory = malformed.size() - retas_resource_directory_size;
    malformed[directory + 6] = 2;
    rejects([&] { (void)decode_retas_resource_archive(malformed); },
            "noncanonical version must reject");

    malformed = encoded;
    malformed[directory + 8 + 2 * 10 + 2] = 1;
    rejects([&] { (void)decode_retas_resource_archive(malformed); },
            "dirty free entry must reject");

    malformed = encoded;
    const auto ff01_offset = archive->find(retas_resource_mainline_mask)->record_offset;
    malformed[ff01_offset] = 0;
    rejects([&] { (void)decode_retas_resource_archive(malformed); },
            "record prefix mismatch must reject");

    malformed = encoded;
    put_u32le(malformed, directory + 8 + 6,
              static_cast<std::uint32_t>(directory - 1));
    rejects([&] { (void)decode_retas_resource_archive(malformed); },
            "out-of-bounds record must reject");

    malformed = encoded;
    put_u16le(malformed, directory + 8 + 10, retas_resource_mainline_mask);
    rejects([&] { (void)decode_retas_resource_archive(malformed); },
            "duplicate resource ids must reject");

    malformed = encoded;
    put_u32le(malformed, directory + 8 + 10 + 2, 1);
    put_u32le(malformed, directory + 8 + 10 + 6, ff01_offset + 2);
    rejects([&] { (void)decode_retas_resource_archive(malformed); },
            "overlapping resource spans must reject");
}

void mask_and_restoration_contracts() {
    using namespace retas;
    Raster source(9, 2, 32, 144);
    const auto black = Pixel::rgba8(0, 0, 0);
    const auto red = Pixel::rgba8(255, 0, 0);
    const auto brown = Pixel::rgba8(52, 26, 10);
    source.set_pixel(0, 0, black);
    source.set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
    source.set_pixel(2, 0, Pixel::rgba8(255, 0, 0, 0));
    source.set_pixel(7, 1, brown);
    source.set_pixel(8, 1, red);

    Raster explicit_mainline(9, 2, 32, 144);
    explicit_mainline.set_pixel(0, 0, black);
    explicit_mainline.set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
    explicit_mainline.set_pixel(2, 0, Pixel::rgba8(255, 0, 0, 0));
    explicit_mainline.set_pixel(8, 1, red);
    const auto generated_mask = encode_retas_nonwhite_mask(explicit_mainline);
    check(generated_mask == Bytes({0x80, 0x00, 0x00, 0x80}),
          "ff01 uses row-major MSB-first opaque nonwhite predicate");

    Bytes split_mask(4, 0);
    split_mask[0] = 0x80;
    split_mask[2] = 0x01;
    Raster preview(2, 1, 32, 144);
    preview.set_pixel(0, 0, red);
    const auto preview_tga = encode_tga(preview, {true, 32});
    Raster shadow(9, 2, 32, 144);
    shadow.set_pixel(4, 0, Pixel::rgba8(0, 254, 233));
    shadow.set_pixel(5, 1, Pixel::rgba8(255, 128, 255));
    const auto ff06_payload = encode_retas_ff06_raster(shadow);
    check(get_u32be(ff06_payload, 48) == 0x00e9fe00,
          "ff06 color records use PaintMan's zero-high-byte BBGGRR field");
    const auto decoded_ff06 = decode_retas_ff06_raster(ff06_payload, 9, 2, 144);
    check(!decoded_ff06.has_unrestored_mark_records &&
              decoded_ff06.raster.same_pixels(shadow),
          "ff06 colored-mask semantic roundtrip");
    const Bytes base(24, 0x42);
    std::vector<RetasResourceUpdate> updates{
        {retas_resource_preview_small, preview_tga},
        {retas_resource_mainline_mask, split_mask},
        {retas_resource_document_data, ff06_payload},
        {0xff07, {9, 9, 9}}};
    const auto file = rewrite_retas_resource_archive(base, updates);
    const auto archive = decode_retas_resource_archive(file);
    auto decoded = decode_retas_image_resources(*archive, source.width, source.height);
    check(decoded.auxiliary_rasters.at(retas_resource_preview_small).pixel(0, 0) == red,
          "proven auxiliary TGA resource decode");
    check(decoded.mainline_mask == split_mask, "main-line mask decode");
    check(decoded.opaque_document_data == ff06_payload,
          "ff06 bytes retained without interpretation");
    check(decoded.document_raster && decoded.document_raster->same_pixels(shadow),
          "ff06 colored masks decode to the document raster");
    check(!contains(decoded.unrestored_resource_ids, retas_resource_document_data) &&
              contains(decoded.unrestored_resource_ids, 0xff07),
          "decoded ff06 is complete while unknown records stay explicit");

    const auto imported = restore_retas_raster_document(source, *archive, ascii("A0013"));
    check(imported.mainline_separated, "ff01 selects binary-color restoration");
    check(imported.document.layers.size() == 2 &&
              imported.document.layers[1].family == 0x11000800,
          "binary-color layer family");
    const auto& planes = imported.document.layers[1].planes;
    check(planes.size() == 2 && planes[0].family == 0x12100001 &&
              planes[1].family == 0x11110002,
          "color then binary main-line plane topology");
    check(planes[1].raster->pixel(0, 0) == black,
          "set mask bit routes source RGB to main line");
    check(planes[1].raster->pixel(7, 1) == brown,
          "ff01 preserves colored main-line membership without thresholding");
    check(planes[0].raster->pixel(8, 1) == red,
          "clear mask bit routes nonwhite RGB to color plane");
    check(planes[0].raster->pixel(1, 0).a == 0 &&
              planes[1].raster->pixel(1, 0).a == 0,
          "host import skips white source pixels");
    check(planes[0].raster->pixel(2, 0) == red,
          "host import forces nonwhite source pixels opaque");
    check(imported.document_raster_restored &&
              imported.document.layers[0].family == 0x10040000 &&
              imported.document.layers[0].common.opacity == 50 &&
              imported.document.layers[0].planes.size() == 2 &&
              imported.document.layers[0].planes[0].family == 0x12400001 &&
              imported.document.layers[0].planes[1].family == 0x11410001 &&
              imported.document.layers[0].planes[0].common.opacity == 100 &&
              imported.document.layers[0].planes[1].common.opacity == 100 &&
              imported.document.layers[0].planes[0].raster->same_pixels(shadow),
          "ff06 restores the paired shadow planes and native opacity defaults");

    const auto prepared = prepare_retas_image_resources(imported.document, &*archive);
    check(prepared.has_unrendered_document_content &&
              !prepared.previews_match_native_pixels,
          "incomplete resource graph never claims generated preview identity");
    check(!prepared.can_write_compatible() &&
              contains(prepared.unsupported_existing_ids, 0xff07),
          "unknown image-dependent resource blocks compatible rewrite");
    check(prepared.updates.empty(),
          "unrestored document never fabricates a partial resource set");
    rejects([&] { (void)encode_cel(imported.document); },
            "direct native save must reject unrestored external resources");

    auto preview_document = make_document(512, 256, 32, 144);
    preview_document.active_plane()->raster->set_pixel(0, 0, black);
    const auto preview_prepared = prepare_retas_image_resources(preview_document);
    const auto native_small = decode_tga(preview_prepared.updates[0].payload);
    check(preview_prepared.previews_match_native_pixels &&
              native_small.pixel(0, 7).a == 0 &&
              native_small.pixel(0, 8) == Pixel::rgba8(251, 251, 251) &&
              native_small.pixel(1, 8) == Pixel::rgba8(255, 255, 255) &&
              native_small.pixel(0, 39) == Pixel::rgba8(255, 255, 255) &&
              native_small.pixel(0, 40).a == 0,
          "preview uses the host block-average buckets and fitted opaque-white area");

    auto block_boundary_document = make_document(768, 512, 32, 144);
    block_boundary_document.active_plane()->raster->set_pixel(240, 0, black);
    const auto block_boundary_prepared = prepare_retas_image_resources(block_boundary_document);
    const auto block_boundary_preview = decode_tga(block_boundary_prepared.updates[0].payload);
    check(block_boundary_prepared.previews_match_native_pixels &&
              block_boundary_preview.pixel(19, 3) == Pixel::rgba8(253, 253, 253) &&
              block_boundary_preview.pixel(20, 3) == Pixel::rgba8(255, 255, 255),
          "preview partitions source footprints independently at 256-pixel block boundaries");

    updates.pop_back();
    const auto modeled_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, updates));
    const auto modeled_import = restore_retas_raster_document(source, *modeled_archive);

    auto tagged_updates = updates;
    auto tagged_update = std::find_if(
        tagged_updates.begin(), tagged_updates.end(), [](const auto& update) {
            return update.id == retas_resource_document_data;
        });
    check(tagged_update != tagged_updates.end() && tagged_update->payload.size() > 48,
          "synthetic ff06 exposes its first color field");
    tagged_update->payload[48] = 0xa5;
    const auto tagged_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, tagged_updates));
    const auto tagged_import = restore_retas_raster_document(source, *tagged_archive);
    const auto tagged_prepared =
        prepare_retas_image_resources(tagged_import.document, &*tagged_archive);
    const auto tagged_output = std::find_if(
        tagged_prepared.updates.begin(), tagged_prepared.updates.end(),
        [](const auto& update) { return update.id == retas_resource_document_data; });
    check(tagged_output != tagged_prepared.updates.end() &&
              tagged_output->payload == tagged_update->payload,
          "unchanged ff06 retains host-opaque color high bytes exactly");

    auto hidden_binary = modeled_import.document;
    auto& hidden_layer = hidden_binary.layers[hidden_binary.current_layer];
    hidden_layer.common.flags[1] = 0;
    hidden_layer.common.opacity = 25;
    for (auto& plane : hidden_layer.planes) plane.common.flags[1] = 0;
    auto hidden_shadow = std::find_if(hidden_binary.layers.begin(),
                                      hidden_binary.layers.end(), [](const auto& layer) {
                                          return layer.family == 0x10040000;
                                      });
    check(hidden_shadow != hidden_binary.layers.end(),
          "modeled document has a shadow resource layer");
    hidden_shadow->common.flags[1] = 0;
    hidden_shadow->common.opacity = 12;
    for (auto& plane : hidden_shadow->planes) {
        plane.common.flags[1] = 0;
        plane.common.opacity = 33;
    }
    Layer selection = hidden_layer;
    selection.family = 0x10008000;
    selection.common.flags[1] = 1;
    selection.common.opacity = 100;
    selection.planes.resize(1);
    selection.planes[0].common.flags[1] = 1;
    selection.planes[0].raster.emplace(9, 2, 32, 144);
    selection.planes[0].raster->set_pixel(3, 0, Pixel::rgba8(0, 255, 0));
    hidden_binary.layers.push_back(std::move(selection));
    const auto base_pixels = render_retas_image_base(hidden_binary);
    check(base_pixels.pixel(0, 0) == black &&
              base_pixels.pixel(2, 0) == red &&
              base_pixels.pixel(7, 1) == brown &&
              base_pixels.pixel(8, 1) == red,
          "0x322 base render forces binary-color layer and planes visible at 100 percent");
    check(base_pixels.pixel(3, 0).a == 0 &&
              base_pixels.pixel(4, 0).a == 0 &&
              base_pixels.pixel(5, 1).a == 0,
          "0x322 base render excludes selection and ff06 shadow helper layers");
    const auto preserved_binary = std::find_if(
        hidden_binary.layers.begin(), hidden_binary.layers.end(), [](const auto& layer) {
            return layer.family == 0x11000800;
        });
    const auto preserved_shadow = std::find_if(
        hidden_binary.layers.begin(), hidden_binary.layers.end(), [](const auto& layer) {
            return layer.family == 0x10040000;
        });
    check(preserved_binary != hidden_binary.layers.end() &&
              preserved_binary->common.flags[1] == 0 &&
              preserved_binary->common.opacity == 25 &&
              std::all_of(preserved_binary->planes.begin(), preserved_binary->planes.end(),
                          [](const auto& plane) { return plane.common.flags[1] == 0; }) &&
              preserved_shadow != hidden_binary.layers.end() &&
              preserved_shadow->common.flags[1] == 0 &&
              preserved_shadow->common.opacity == 12 &&
              std::all_of(preserved_shadow->planes.begin(), preserved_shadow->planes.end(),
                          [](const auto& plane) {
                              return plane.common.flags[1] == 0 &&
                                     plane.common.opacity == 33;
                          }),
          "0x322 base render leaves source display metadata unchanged");
    const auto hidden_prepared =
        prepare_retas_image_resources(hidden_binary, &*modeled_archive);
    const auto hidden_mask = std::find_if(
        hidden_prepared.updates.begin(), hidden_prepared.updates.end(),
        [](const auto& update) { return update.id == retas_resource_mainline_mask; });
    const auto hidden_ff06 = std::find_if(
        hidden_prepared.updates.begin(), hidden_prepared.updates.end(),
        [](const auto& update) { return update.id == retas_resource_document_data; });
    check(hidden_prepared.can_write_compatible() &&
              hidden_prepared.updates.size() == 4 &&
              hidden_mask != hidden_prepared.updates.end() &&
              hidden_mask->payload == split_mask &&
              hidden_ff06 != hidden_prepared.updates.end() &&
              hidden_ff06->payload == ff06_payload,
          "resource preparation normalizes display state without losing resource identity");

    auto edited_shadow = modeled_import.document;
    auto edited_shadow_layer = std::find_if(
        edited_shadow.layers.begin(), edited_shadow.layers.end(), [](const auto& layer) {
            return layer.family == 0x10040000;
        });
    check(edited_shadow_layer != edited_shadow.layers.end(),
          "modeled document exposes editable shadow data");
    auto edited_shadow_plane = std::find_if(
        edited_shadow_layer->planes.begin(), edited_shadow_layer->planes.end(),
        [](const auto& plane) { return plane.family == 0x12400001; });
    check(edited_shadow_plane != edited_shadow_layer->planes.end() &&
              edited_shadow_plane->raster.has_value(),
          "modeled shadow data has a raster plane");
    edited_shadow_plane->raster->set_pixel(6, 1, Pixel::rgba8(10, 20, 30));
    const auto edited_prepared =
        prepare_retas_image_resources(edited_shadow, &*modeled_archive);
    const auto edited_ff06 = std::find_if(
        edited_prepared.updates.begin(), edited_prepared.updates.end(),
        [](const auto& update) { return update.id == retas_resource_document_data; });
    check(edited_ff06 != edited_prepared.updates.end() &&
              edited_ff06->payload != ff06_payload &&
              decode_retas_ff06_raster(edited_ff06->payload, 9, 2).raster.same_pixels(
                  *edited_shadow_plane->raster),
          "changed shadow data regenerates ff06 instead of retaining stale bytes");
    const auto modeled_prepared =
        prepare_retas_image_resources(modeled_import.document, &*modeled_archive);
    check(modeled_prepared.can_write_compatible() &&
              !modeled_prepared.previews_match_native_pixels &&
              modeled_prepared.updates.size() == 4 &&
              modeled_prepared.updates[0].id == retas_resource_preview_small &&
              modeled_prepared.updates[1].id == retas_resource_preview_large &&
              modeled_prepared.updates[2].id == retas_resource_mainline_mask &&
              modeled_prepared.updates[3].id == retas_resource_document_data,
          "native resource producer order");
    const auto small_preview = decode_tga(modeled_prepared.updates[0].payload);
    check(small_preview.pixel(0, 16).a == 0 &&
              small_preview.pixel(0, 17) == black &&
              small_preview.pixel(7, 17) == black &&
              small_preview.pixel(8, 17) == Pixel::rgba8(255, 255, 255) &&
              small_preview.pixel(50, 24) == brown &&
              small_preview.pixel(63, 30) == red &&
              small_preview.pixel(0, 31).a == 0,
          "enlarged preview uses its bounded fallback without claiming native pixel identity");
    check(!raster_contains(small_preview, Pixel::rgba8(0, 254, 233)) &&
              !raster_contains(small_preview, Pixel::rgba8(255, 128, 255)),
          "RETAS previews are generated from the shadow-free standard image base");
    const auto rebuilt_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, modeled_prepared.updates));
    const auto rebuilt = restore_retas_raster_document(source, *rebuilt_archive);
    check(rebuilt.mainline_separated && rebuilt.document_raster_restored &&
              rebuilt.document.layers[0].planes[0].raster->same_pixels(shadow),
          "prepared ff01 and ff06 restore their explicit document planes");

    auto shifted = modeled_import.document;
    auto main_layer = std::find_if(shifted.layers.begin(), shifted.layers.end(),
                                   [](const auto& layer) {
                                       return layer.family == 0x11000800;
                                   });
    auto shadow_layer = std::find_if(shifted.layers.begin(), shifted.layers.end(),
                                     [](const auto& layer) {
                                         return layer.family == 0x10040000;
                                     });
    check(main_layer != shifted.layers.end() && shadow_layer != shifted.layers.end(),
          "modeled document exposes both resource plane families");
    auto line_plane = std::find_if(main_layer->planes.begin(), main_layer->planes.end(),
                                   [](const auto& plane) {
                                       return plane.family == 0x11110002;
                                   });
    auto shadow_plane = std::find_if(shadow_layer->planes.begin(),
                                     shadow_layer->planes.end(), [](const auto& plane) {
                                         return plane.family == 0x12400001;
                                     });
    check(line_plane != main_layer->planes.end() &&
              shadow_plane != shadow_layer->planes.end(),
          "modeled document exposes both resource planes");
    line_plane->common.x = 1;
    shadow_plane->common.y = 1;
    const auto shifted_prepared =
        prepare_retas_image_resources(shifted, &*modeled_archive);
    check(!shifted_prepared.can_write_compatible() &&
              contains(shifted_prepared.unsupported_existing_ids,
                       retas_resource_mainline_mask) &&
              contains(shifted_prepared.unsupported_existing_ids,
                       retas_resource_document_data),
          "shifted resource planes block a coordinate-inconsistent save");
    check(std::none_of(shifted_prepared.updates.begin(), shifted_prepared.updates.end(),
                       [](const auto& update) {
                           return update.id == retas_resource_mainline_mask ||
                                  update.id == retas_resource_document_data;
                       }),
          "shifted resource planes are never encoded in local coordinates");

    std::vector<RetasResourceUpdate> no_mask{{retas_resource_preview_small, preview_tga}};
    const auto plain_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, no_mask));
    const auto plain = restore_retas_raster_document(source, *plain_archive);
    check(!plain.mainline_separated && plain.document.layers[0].family == 0x10000100 &&
              plain.document.layers[0].planes.size() == 1,
          "missing ff01 retains ordinary raster topology");
    check(plain.document.layers[0].planes[0].raster->pixel(8, 1) == red,
          "ordinary import retains source raster");

    auto bad_mask = split_mask;
    bad_mask.back() = 1;
    std::array bad_update{RetasResourceUpdate{retas_resource_mainline_mask, bad_mask}};
    const auto bad_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, bad_update));
    rejects([&] { (void)decode_retas_image_resources(*bad_archive, 9, 2); },
            "set ff01 row-padding bits must reject");

    bad_mask.pop_back();
    bad_update[0].payload = bad_mask;
    const auto short_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, bad_update));
    rejects([&] { (void)restore_retas_raster_document(source, *short_archive); },
            "ff01 size must match source geometry");

    auto malformed_ff06 = ff06_payload;
    malformed_ff06.pop_back();
    rejects([&] { (void)decode_retas_ff06_raster(malformed_ff06, 9, 2); },
            "truncated ff06 PackBits data must reject");
    malformed_ff06 = ff06_payload;
    put_u32le(malformed_ff06, 4, 0);
    rejects([&] { (void)decode_retas_ff06_raster(malformed_ff06, 9, 2); },
            "inconsistent ff06 mirrored count must reject");

    Bytes marker_ff06(36, 0);
    put_u32be(marker_ff06, 0, 24);
    put_u32be(marker_ff06, 12, 1);
    put_u32be(marker_ff06, 16, 9);
    put_u32be(marker_ff06, 20, 2);
    put_u32be(marker_ff06, 24, 12);
    put_u32be(marker_ff06, 28, 4);
    put_u32be(marker_ff06, 32, 1);
    check(decode_retas_ff06_raster(marker_ff06, 9, 2).has_unrestored_mark_records,
          "ff06 marker variant parses but remains explicitly unrestored");
    const auto valid_marker_ff06 = marker_ff06;
    auto extended_marker = marker_ff06;
    extended_marker.resize(40, 0x5a);
    put_u32be(extended_marker, 24, 16);
    check(decode_retas_ff06_raster(extended_marker, 9, 2)
              .has_unrestored_mark_records,
          "ff06 extended marker record advances by its declared size");
    marker_ff06[27] = 8;
    rejects([&] { (void)decode_retas_ff06_raster(marker_ff06, 9, 2); },
            "short ff06 marker record size must reject");
    put_u32be(marker_ff06, 24, 0);
    rejects([&] { (void)decode_retas_ff06_raster(marker_ff06, 9, 2); },
            "zero ff06 marker record size must reject");
    put_u32be(marker_ff06, 24, 64);
    rejects([&] { (void)decode_retas_ff06_raster(marker_ff06, 9, 2); },
            "out-of-bounds ff06 marker record must reject");

    auto marker_updates = updates;
    auto marker_update = std::find_if(
        marker_updates.begin(), marker_updates.end(), [](const auto& update) {
            return update.id == retas_resource_document_data;
        });
    check(marker_update != marker_updates.end(),
          "synthetic archive exposes ff06 for marker safety test");
    marker_update->payload = valid_marker_ff06;
    const auto marker_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, marker_updates));
    auto marker_bypass = modeled_import.document;
    marker_bypass.unrestored_external_content = false;
    const auto marker_prepared =
        prepare_retas_image_resources(marker_bypass, &*marker_archive);
    check(!marker_prepared.can_write_compatible() &&
              contains(marker_prepared.unsupported_existing_ids,
                       retas_resource_document_data) &&
              std::none_of(marker_prepared.updates.begin(),
                           marker_prepared.updates.end(), [](const auto& update) {
                               return update.id == retas_resource_document_data;
                           }),
          "ff06 mark records block destructive regeneration even if caller state is wrong");

    Raster color_limit(400, 250, 32, 144);
    for (std::uint32_t value = 0; value < 100000; ++value) {
        color_limit.set_pixel(static_cast<int>(value % 400),
                              static_cast<int>(value / 400),
                              Pixel::rgba8(value & 0xff, (value >> 8) & 0xff,
                                           (value >> 16) & 0xff));
    }
    const auto limit_ff06 = encode_retas_ff06_raster(color_limit);
    check(get_u32be(limit_ff06, 8) == 100000 &&
              decode_retas_ff06_raster(limit_ff06, 400, 250).raster.same_pixels(
                  color_limit),
          "ff06 encoder and decoder accept the shared color-record limit");
    Raster too_many_colors(401, 250, 32, 144);
    for (std::uint32_t value = 0; value < 100001; ++value) {
        too_many_colors.set_pixel(static_cast<int>(value % 401),
                                  static_cast<int>(value / 401),
                                  Pixel::rgba8(value & 0xff, (value >> 8) & 0xff,
                                               (value >> 16) & 0xff));
    }
    rejects([&] { (void)encode_retas_ff06_raster(too_many_colors); },
            "ff06 encoder rejects files its decoder record limit cannot read");

    std::vector<RetasResourceUpdate> grad_updates{
        {retas_resource_mainline_mask, split_mask},
        {retas_resource_grad_auxiliary_a, preview_tga},
        {retas_resource_grad_auxiliary_b, preview_tga}};
    const auto grad_archive = decode_retas_resource_archive(
        rewrite_retas_resource_archive(base, grad_updates));
    const auto grad = restore_retas_raster_document(source, *grad_archive);
    check(!grad.mainline_separated &&
              contains(grad.resources.unrestored_resource_ids,
                       retas_resource_mainline_mask),
          "unimplemented ff03/ff04 branch must not be mis-restored as binary color");
    check(grad.document.unrestored_external_content,
          "unrestored resource state propagates into DocumentData");
    rejects([&] { (void)encode_cel(grad.document); },
            "canonical CEL save must reject an unrestored resource graph");
}

void inspect_real_sample(const std::filesystem::path& path) {
    using namespace retas;
    const auto bytes = read_file(path);
    const auto archive = decode_retas_resource_archive(bytes);
    check(archive.has_value(), "production sample must contain RETAS resources");
    const auto source = decode_tga(bytes);
    const auto imported = restore_retas_raster_document(source, *archive,
                                                        ascii(path.stem().string()));
    check(imported.mainline_separated, "production sample ff01 restoration");
    const auto& main_layer = imported.document.layers[imported.document.current_layer];
    const auto& line = *main_layer.planes[1].raster;
    const auto mask_bits = set_bits(*imported.resources.mainline_mask);
    std::size_t line_pixels = 0;
    for (int y = 0; y < line.height; ++y)
        for (int x = 0; x < line.width; ++x)
            line_pixels += line.pixel(x, y).a != 0;
    check(line_pixels == mask_bits, "every production ff01 bit restores one line pixel");
    if (archive->find(retas_resource_document_data)) {
        check(imported.resources.opaque_document_data.has_value() &&
                  imported.document_raster_restored &&
                  !contains(imported.resources.unrestored_resource_ids,
                            retas_resource_document_data),
              "production ff06 restores while retaining original bytes");
        const auto rebuilt_ff06 = encode_retas_ff06_raster(
            *imported.resources.document_raster);
        check(decode_retas_ff06_raster(rebuilt_ff06, source.width, source.height,
                                       source.resolution).raster.same_pixels(
                  *imported.resources.document_raster),
              "production ff06 semantic re-encode");
    }
    const auto prepared = prepare_retas_image_resources(imported.document, &*archive);
    if (prepared.unsupported_existing_ids.empty()) {
        check(prepared.can_write_compatible(),
              "modeled production resources permit compatible save");
        const auto mask = std::find_if(prepared.updates.begin(), prepared.updates.end(),
                                       [](const auto& update) {
                                           return update.id == retas_resource_mainline_mask;
                                       });
        check(mask != prepared.updates.end() &&
                  mask->payload == *imported.resources.mainline_mask,
              "production ff01 regeneration preserves plane membership");
        if (const auto* original_ff06 =
                archive->find(retas_resource_document_data)) {
            const auto ff06 = std::find_if(
                prepared.updates.begin(), prepared.updates.end(), [](const auto& update) {
                    return update.id == retas_resource_document_data;
                });
            check(ff06 != prepared.updates.end() &&
                      ff06->payload == original_ff06->payload,
                  "unchanged production ff06 remains byte-identical");
        }
    }
    std::cout << path.filename().string() << ": " << source.width << 'x'
              << source.height << ", resources=" << archive->resources.size()
              << ", mainline_bits=" << mask_bits << '\n';
}

void wide_base_render_contracts(){
    using namespace retas;
    const Pixel binary_color{0x1234,0x5678,0x9abc,0xabcd},gradation_color{0xbcde,0x789a,0x3456,0x9876};
    auto data=make_document(4,3,64);auto& binary=data.layers[0];binary.family=0x11000800;
    binary.common.flags[1]=0;binary.common.opacity=12;binary.planes[0].common.flags[1]=0;binary.planes[0].common.opacity=37;
    binary.planes[0].raster->set_pixel(0,0,binary_color);
    auto gradation=make_document(4,3,64).layers[0];gradation.family=0x11001000;gradation.common.flags[1]=0;gradation.common.opacity=9;
    gradation.planes[0].common.flags[1]=0;gradation.planes[0].common.opacity=63;gradation.planes[0].raster->set_pixel(1,0,gradation_color);data.layers.push_back(gradation);
    for(auto family:{0x10008000u,0x10040000u}){auto helper=make_document(4,3,64).layers[0];helper.family=family;
        for(int x=0;x<4;++x)helper.planes[0].raster->set_pixel(x,0,Pixel::rgba8(255,0,0));data.layers.push_back(helper);}
    auto hidden=make_document(4,3,64).layers[0];hidden.common.flags[1]=0;hidden.planes[0].raster->set_pixel(2,0,binary_color);data.layers.push_back(hidden);
    const auto before=data;const auto wide=render_retas_image_base(data,64),normal=render_retas_image_base(data);
    const auto binary_expected=over(Pixel{},binary_color,std::uint16_t(37*65535ull/100));
    const auto gradation_expected=over(Pixel{},gradation_color,std::uint16_t(63*65535ull/100));
    check(wide.depth==64&&wide.pixel(0,0)==binary_expected&&wide.pixel(1,0)==gradation_expected,
        "wide base render forces binary/gradation layer opacity and visibility but retains plane opacity and low channel bytes");
    check(!wide.pixel(2,0).a&&!wide.pixel(3,0).a,"wide base render excludes both selection/shadow helpers and retains ordinary hidden-layer policy");
    check(normal.depth==32&&normal.same_pixels(render_retas_image_base(data,32)),"default RETAS base render remains the explicit 32-bit wrapper");
    auto staged=data;std::erase_if(staged.layers,[](const Layer& layer){return layer.family==0x10008000||layer.family==0x10040000;});
    for(auto& layer:staged.layers)if(layer.family==0x11000800||layer.family==0x11001000){layer.common.flags[1]=1;layer.common.opacity=100;for(auto& plane:layer.planes)plane.common.flags[1]=1;}
    check(normal.same_pixels(staged.composite())&&wide.same_pixels(staged.composite(64)),"both base precisions use the same established layer selection policy");
    for(int depth:{0,8,16,24,48})rejects([&]{(void)render_retas_image_base(data,depth);},"base render rejects unsupported output depth");
    bool unchanged=data.layers.size()==before.layers.size();for(std::size_t i=0;i<data.layers.size();++i){
        unchanged&=data.layers[i].common.flags==before.layers[i].common.flags&&data.layers[i].common.opacity==before.layers[i].common.opacity;
        const auto& a=data.layers[i].planes[0];const auto& b=before.layers[i].planes[0];unchanged&=a.common.flags==b.common.flags&&a.common.opacity==b.common.opacity&&a.raster->tiles==b.raster->tiles;
    }
    check(unchanged,"wide and rejected base rendering preserve source flags, opacity and shared pixel storage");
}

} // namespace

int main(int argc, char** argv) {
    try {
        wide_base_render_contracts();
        archive_contracts();
        mask_and_restoration_contracts();
        for (int i = 1; i < argc; ++i) inspect_real_sample(argv[i]);
        std::cout << checks << " RETAS resource contract checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "RETAS resource contract failure: " << error.what() << '\n';
        return 1;
    }
}
