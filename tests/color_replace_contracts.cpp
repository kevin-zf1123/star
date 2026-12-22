#include "retas/color_replace.hpp"
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
std::uint64_t native_color(retas::Pixel color) {
    return (std::uint64_t(color.a) << 48) | (std::uint64_t(color.b) << 32) | (std::uint64_t(color.g) << 16) | color.r;
}
retas::Bytes vector_specific_with_curve(retas::Pixel color) {
    retas::Writer base_headers, face_headers, base_bodies, face_bodies;
    for (int index = 0; index < 6; ++index)
        base_headers.i32(index == 5 ? 0 : -1);
    for (int index = 0; index < 6; ++index)
        face_headers.i32(-1);
    retas::Writer curve_payload, curve_pool;
    curve_payload.i32(0);
    curve_payload.u32(0);
    curve_payload.u64(native_color(color));
    for (int index = 0; index < 4; ++index)
        curve_payload.i32(0);
    curve_pool.i32(0);
    curve_pool.section(curve_payload.data);
    for (int index = 0; index < 6; ++index)
        base_bodies.section(index == 5 ? curve_pool.data : retas::Bytes{});
    for (int index = 0; index < 6; ++index)
        face_bodies.section(retas::Bytes{});
    retas::Writer envelope, result;
    envelope.section(base_headers.data);
    envelope.section(face_headers.data);
    envelope.section(base_bodies.data);
    envelope.section(face_bodies.data);
    result.section(envelope.data);
    return std::move(result.data);
}
}  // namespace
int main() {
    using namespace retas;
    try {
        auto defaults = default_color_replace_rules();
        check(defaults.size() == 7 && defaults[0].source == Pixel{65535, 65535, 65535, 65535} && !defaults[0].done,
              "seven disabled opaque-white defaults");
        ColorReplaceRules rules{{{0x1234, 0x5678, 0x9abc, 0x1234}, {0xabcd, 0xef01, 0x2345, 0x3456}, 0x1234}};
        auto bytes = encode_color_replace(rules);
        auto expected = ascii("PaintManColorReplaceFile");
        const Bytes record{2, 1, 0x12, 0x34, 0x12, 0x56, 0x9a, 0xab, 0xef, 0x23};
        expected.insert(expected.end(), record.begin(), record.end());
        check(bytes == expected, "V2 independent exact byte vector (no NUL or struct padding)");
        const auto decoded = decode_color_replace(bytes);
        check(decoded.size() == 7 && decoded[0].source == Pixel{0x1200, 0x5600, 0x9a00, 65535},
              "V2 imports high bytes, restores opaque alpha and appends defaults");
        check(decoded[0].done == 0x1234 && decoded[1] == defaults[0],
              "Done is big-endian and defaults are opaque white");
        auto tailed_crf = bytes;
        tailed_crf.push_back(0xa5);
        tailed_crf.push_back(0x5a);
        check(decode_color_replace_crf(tailed_crf)[0] == decoded[0],
              "V2 .crf ignores a compatibility tail after its counted rows");
        auto src = encode_color_replace_src(rules);
        Bytes expected_src{'W',  'B',  'R',  'C',  0x01, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x01, 0x00, 0x00,
                           0x00, 0x18, 0x00, 0x00, 0x00, 0x14, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0x12, 0x34,
                           0xab, 0xcd, 0xef, 0x01, 0x23, 0x45, 0x34, 0x56, 0x00, 0x00, 0x12, 0x34};
        check(src == expected_src, "native .src exact sectioned 16-bit RGBA vector");
        auto src_decoded = decode_color_replace(src);
        check(src_decoded.size() == 7 && src_decoded[0] == rules[0] && src_decoded[1] == defaults[0],
              "native .src auto-detect preserves all rule fields and pads seven rows");
        for (std::size_t i = 0; i < expected_src.size(); ++i)
            rejects([&] { decode_color_replace_src(std::span(expected_src).first(i)); },
                    "truncated native .src accepted");
        auto bad_src_version = expected_src;
        bad_src_version[4] = 2;
        rejects([&] { decode_color_replace_src(bad_src_version); }, "future native .src version accepted");
        auto compatible_src_version = expected_src;
        compatible_src_version[5] = 0x7f;
        check(decode_color_replace_src(compatible_src_version)[0] == rules[0],
              "native .src matches the host's major-byte-only version gate");
        src.push_back(0xa5);
        src.push_back(0x5a);
        check(decode_color_replace_src(src)[0] == rules[0], "native .src ignores exact top-level compatibility tail");
        Writer tailed, count_section, rows_section, row;
        tailed.u32(0x57425243);
        tailed.u16(0x0100);
        count_section.u16(1);
        count_section.u8(0xa5);
        tailed.section(count_section.data);
        for (auto channel :
             {rules[0].source.r, rules[0].source.g, rules[0].source.b, rules[0].source.a, rules[0].destination.r,
              rules[0].destination.g, rules[0].destination.b, rules[0].destination.a})
            row.u16(channel);
        row.i32(rules[0].done);
        row.u16(0xbeef);
        rows_section.section(row.data);
        rows_section.u8(0x5a);
        tailed.section(rows_section.data);
        tailed.u8(0x11);
        check(decode_color_replace_src(tailed.data)[0] == rules[0],
              "native .src skips count, row, rows-section, and file tails");
        ColorReplaceRules wide_src(256);
        wide_src.back() = rules[0];
        const auto encoded_wide_src = encode_color_replace_src(wide_src);
        check(encoded_wide_src.size() == 16 + 24 * 256 && encoded_wide_src[10] == 1 && encoded_wide_src[11] == 0,
              "native .src writes its full unsigned 16-bit row count independently of the UI limit");
        const auto decoded_wide_src = decode_color_replace_src(encoded_wide_src);
        check(decoded_wide_src.size() == 256 && decoded_wide_src.back() == rules[0],
              "native .src reads more than 255 rows without truncation");
        rejects([&] { encode_color_replace_src(ColorReplaceRules(65536)); },
                "native .src accepts a row count beyond its unsigned 16-bit field");
        rejects([&] { decode_color_replace(Bytes{'C', 'R', 'B', 'W', 0, 1, 0, 0}); },
                "ReplaceColor.re6 .src must not masquerade as PaintMan batch rules");
        auto signed_done = bytes;
        signed_done[26] = 0x80;
        signed_done[27] = 0x01;
        const auto signed_rules = decode_color_replace(signed_done);
        check(signed_rules[0].done == -32767, "V2 Done is a sign-extended big-endian short");
        check(encode_color_replace(std::span(signed_rules).first(1))[26] == 0x80,
              "signed Done exports its original low word");
        for (std::size_t i = 0; i < bytes.size(); ++i)
            rejects([&] { decode_color_replace(std::span(bytes).first(i)); }, "truncated V2 accepted");
        auto bad = bytes;
        bad[24] = 3;
        rejects([&] { decode_color_replace(bad); }, "unknown modern version accepted");
        rejects([&] { encode_color_replace(ColorReplaceRules(256)); }, "unrepresentable count accepted");
        Bytes legacy{0, 0x64};
        for (int i = 0; i < 7; ++i) {
            const Bytes row{std::uint8_t(i + 1), 1, 2, 3, 4, 5, 6, 0xa5};
            legacy.insert(legacy.end(), row.begin(), row.end());
        }
        auto old = decode_color_replace(legacy);
        check(old.size() == 7 && old[6].done == 7 && old[0].source.r == 256, "legacy fixed seven compact records");
        legacy[0] = 1;
        legacy[1] = 2;
        old = decode_color_replace(legacy);
        check(old.size() == 2 && old[1].done == 2,
              "legacy counted branch consumes seven but stores only allocated rows");
        legacy[1] = 8;
        rejects([&] { decode_color_replace(legacy); }, "uncharacterized legacy tail is not fabricated");
        legacy[1] = 2;
        legacy.pop_back();
        rejects([&] { decode_color_replace(legacy); },
                "legacy short count does not permit truncated seven-record payload");
        const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), green = Pixel::rgba8(0, 255, 0);
        for (int depth : {32, 64}) {
            Raster raster(513, 257, depth);
            raster.set_pixel(255, 0, red);
            raster.set_pixel(512, 256, red);
            const auto before = raster;
            rules = {{red, blue, 0}, {red, green, 2}, {red, blue, 1}, {green, blue, 1}};
            const auto result = replace_colors(raster, rules);
            check(result.changed_pixels == 2 && !result.cancelled, "two sparse edge pixels replaced");
            check(raster.pixel(255, 0) == green && raster.pixel(512, 256) == green,
                  "earliest enabled row wins, replacement does not cascade");
            check(before.pixel(255, 0) == red, "replacement preserves COW snapshots");
            check(raster.tiles.size() == 2 && !raster.pixel(300, 200).a, "no empty rule preserves sparse holes");
            check(!replace_colors(raster, ColorReplaceRules{{red, blue, 1}}).changed_pixels,
                  "no-match reports no modification");
            std::stop_source stop;
            stop.request_stop();
            check(replace_colors(raster, rules, ColorReplaceMode::Normal, stop.get_token()).cancelled &&
                      raster.pixel(255, 0) == green,
                  "pre-cancel leaves pixels unchanged");
            Raster empty(257, 1, depth);
            const auto replaced =
                replace_colors(empty, ColorReplaceRules{{{12, 23, 34, 0}, red, 1}, {Pixel{}, blue, 1}});
            check(replaced.changed_pixels == 257 && empty.pixel(256, 0) == red && empty.tiles.size() == 2,
                  "normalized empty rule precedence and sparse materialization");
            check(empty.pixel(256, 0) == red, "partial edge tiles stay addressable");
            const auto& last = *empty.tiles.at({1, 0});
            const auto stride = depth / 8;
            check(last.at(stride * 2 - 1) == 0, "padding outside image extent not recolored");
            Raster white(2, 1, depth);
            white.set_pixel(0, 0, Pixel{65535, 65535, 65535, 65535});
            white.set_pixel(1, 0, red);
            replace_colors(white,
                           ColorReplaceRules{{Pixel{65535, 65535, 65535, 65535}, green, 1},
                                             {red, Pixel{65535, 65535, 65535, 65535}, 1}},
                           ColorReplaceMode::WhiteIsEmpty);
            check(white.pixel(0, 0) == green && white.pixel(1, 0) == Pixel{},
                  "special mode normalizes white source and destination");
            Raster sentinel(257, 1, depth);
            const auto materialized = replace_colors(sentinel, ColorReplaceRules{{Pixel{}, Pixel{}, 1}});
            check(materialized.changed_pixels == 0 && materialized.materialized_tiles == 2 &&
                      sentinel.tiles.size() == 2,
                  "transparent-white destination materializes missing tiles without changing pixels");
            Raster zero(257, 1, depth);
            zero.set_pixel(0, 0, Pixel{12345, 23456, 34567, 0});
            const auto unchanged = zero;
            check(!replace_colors(zero, ColorReplaceRules{{Pixel{}, Pixel{0, 0, 0, 0}, 1}}).modified() &&
                      zero.same_pixels(unchanged),
                  "zero sentinel replacement skips existing transparent pixels and missing tiles");
            zero.set_pixel(0, 0, red);
            replace_colors(zero, ColorReplaceRules{{red, Pixel{0, 0, 0, 0}, 1}});
            check(zero.pixel(0, 0) == Pixel{0, 0, 0, 0}, "exact visible key can write all-zero destination");
            Raster malformed(1, 1, depth);
            malformed.tiles[{0, 0}] = std::make_shared<Bytes>(1);
            rejects([&] { replace_colors(malformed, ColorReplaceRules{{red, blue, 1}}); },
                    "malformed tile must be bounded");
        }
        Raster byte(3, 1);
        byte.set_pixel(0, 0, Pixel::rgba8(17, 33, 65, 101));
        byte.set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
        rules = {{{0x1100, 0x2100, 0x4100, 0xffff}, {0x2200, 0x3300, 0x4400, 0x1200}, 1}, {Pixel{}, red, 1}};
        replace_colors(byte, rules, ColorReplaceMode::RgbKeepAlpha);
        check(byte.pixel(0, 0) == Pixel::rgba8(34, 51, 68, 101),
              "RGB24 high-byte keys ignore source alpha and preserve pixel alpha");
        check(byte.pixel(1, 0) == Pixel::rgba8(255, 255, 255) && !byte.pixel(2, 0).a, "RGB24 skips white and empty");
        Raster nonwhite(2, 1);
        nonwhite.set_pixel(0, 0, red);
        nonwhite.set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
        replace_colors(nonwhite, ColorReplaceRules{{red, blue, 1}, {Pixel::rgba8(255, 255, 255), green, 1}},
                       ColorReplaceMode::Nonwhite);
        check(nonwhite.pixel(0, 0) == blue && nonwhite.pixel(1, 0) == Pixel::rgba8(255, 255, 255),
              "nonwhite mode skips white pixels");
        Raster source(4, 1), destination(4, 1);
        source.set_pixel(1, 0, red);
        source.set_pixel(2, 0, red);
        source.set_pixel(3, 0, green);
        destination.set_pixel(0, 0, blue);
        destination.set_pixel(1, 0, green);
        destination.set_pixel(2, 0, blue);
        destination.set_pixel(3, 0, green);
        const auto generated = generate_color_replace_rules(source, destination);
        check(generated.size() == 2 && generated[0] == ColorReplaceRule{Pixel::rgba8(255, 255, 255, 0), blue, 1},
              "generator normalizes transparent input to the byte white sentinel");
        check(generated[1] == ColorReplaceRule{red, green, 1},
              "generator keeps the first destination seen for a repeated source color");
        Raster ordered_source(2, 1), ordered_destination(2, 1);
        ordered_source.set_pixel(0, 0, blue);
        ordered_source.set_pixel(1, 0, red);
        ordered_destination.set_pixel(0, 0, green);
        ordered_destination.set_pixel(1, 0, Pixel::rgba8(255, 255, 0));
        const auto ordered = generate_color_replace_rules(ordered_source, ordered_destination);
        check(ordered.size() == 2 && ordered[0].source == red && ordered[1].source == blue,
              "generator sorts unsigned native AABBGGRR keys with red before blue");
        Raster disjoint_source(512, 1), disjoint_destination(512, 1);
        disjoint_source.set_pixel(0, 0, red);
        disjoint_destination.set_pixel(256, 0, blue);
        const auto implicit_background = generate_color_replace_rules(disjoint_source, disjoint_destination);
        check(implicit_background.size() == 2 && implicit_background[0].source == Pixel::rgba8(255, 255, 255, 0) &&
                  implicit_background[1].source == red,
              "generator scans implicit background like the native fully materialized flatten outputs");
        disjoint_destination.set_pixel(0, 0, green);
        disjoint_destination.set_pixel(1, 0, blue);
        const auto common_block = generate_color_replace_rules(disjoint_source, disjoint_destination);
        check(common_block.size() == 2 && common_block[0].source == Pixel::rgba8(255, 255, 255, 0) &&
                  common_block[1].source == red,
              "generator compares transparent pixels inside a mutually backed block");
        Raster block_source(512, 512), block_destination(512, 512);
        block_source.set_pixel(256, 0, red);
        block_source.set_pixel(0, 256, red);
        block_destination.set_pixel(256, 0, green);
        block_destination.set_pixel(0, 256, blue);
        const auto block_order = generate_color_replace_rules(block_source, block_destination);
        check(block_order.size() == 1 && block_order[0].destination == green,
              "generator preserves native y-major block order when selecting the first destination");
        Raster horizontal_source(512, 2), horizontal_destination(512, 2);
        horizontal_source.set_pixel(0, 1, red);
        horizontal_source.set_pixel(256, 0, red);
        horizontal_destination.set_pixel(0, 1, blue);
        horizontal_destination.set_pixel(256, 0, green);
        const auto horizontal_order = generate_color_replace_rules(horizontal_source, horizontal_destination);
        check(horizontal_order.size() == 1 && horizontal_order[0].destination == blue,
              "generator scans all pixels in the left block before the next horizontal block");
        Raster malformed_source(1, 1), malformed_destination(1, 1);
        malformed_source.set_pixel(0, 0, red);
        malformed_destination.set_pixel(0, 0, blue);
        malformed_source.tiles.at({0, 0}) = std::make_shared<Bytes>(1);
        rejects([&] { generate_color_replace_rules(malformed_source, malformed_destination); },
                "generator accepts a malformed mutually backed tile");
        Raster wrong_size(5, 1);
        rejects([&] { generate_color_replace_rules(source, wrong_size); }, "generator accepts mismatched dimensions");
        Raster word_source(4, 1, 64), word_destination(4, 1, 64);
        rejects([&] { generate_color_replace_rules(word_source, word_destination); },
                "generator accepts a non-flattened word image");
        Raster many_source(256, 1), many_destination(256, 1);
        for (int x = 0; x < 256; ++x) {
            many_source.set_pixel(x, 0, Pixel::rgba8(x, 17, 23));
            many_destination.set_pixel(x, 0, Pixel::rgba8(x ^ 1, 17, 23));
        }
        const auto limited = generate_color_replace_rules(many_source, many_destination);
        check(limited.size() == max_generated_color_replace_rules && limited.back().source.r == 254 * 257,
              "generator stops successfully after the first 255 source colors");
        auto data = make_document(4, 4);
        data.active_plane()->raster->set_pixel(0, 0, red);
        data.layers.push_back(data.layers[0]);
        data.layers[1].common.flags[1] = 0;
        Document document(data);
        document.transact("replace", [&](DocumentData& d) {
            check(replace_colors(d, ColorReplaceRules{{red, blue, 1}}).changed_pixels == 2,
                  "all raster layers including hidden layers replaced");
        });
        check(document.modified() && document.data.layers[1].planes[0].raster->pixel(0, 0) == blue,
              "hidden layer participates");
        document.undo();
        check(!document.modified() && document.data.active_plane()->raster->pixel(0, 0) == red,
              "compound undo restores pixels and dirty state");
        document.redo();
        auto reopened = decode_cel(encode_cel(document.data));
        check(reopened.active_plane()->raster->pixel(0, 0) == blue, "replacement survives native save and reopen");
        data.layers[1].family = 0x21200000;
        data.layers[1].specific = vector_specific_with_curve(red);
        const auto vector_result = replace_colors(data, ColorReplaceRules{{red, blue, 1}});
        check(vector_result.changed_pixels == 2 && vector_result.metadata_records_changed == 1 &&
                  vector_result.modified(),
              "vector-paint target replaces raster and typed line-color metadata in one transaction");
        const auto vector_reopened = decode_cel(encode_cel(data));
        check(vector_reopened.layers[1].specific == data.layers[1].specific,
              "vector metadata replacement survives native Cel save and reopen");

        auto mixed32 = make_document(2, 1);
        mixed32.active_plane()->raster->set_pixel(0, 0, red);
        auto later32 = mixed32.layers[0].planes[0];
        later32.raster = Raster(2, 1);
        later32.raster->set_pixel(1, 0, red);
        Plane nonraster;
        nonraster.family = 0x1000f00d;
        mixed32.layers[0].planes = {mixed32.layers[0].planes[0], nonraster, later32};
        const auto mixed32_result = replace_colors(mixed32, ColorReplaceRules{{red, blue, 1}});
        check(mixed32_result.changed_pixels == 2 && mixed32.layers[0].planes[0].raster->pixel(0, 0) == blue &&
                  mixed32.layers[0].planes[2].raster->pixel(1, 0) == blue,
              "32-bit traversal continues after a failed raster-plane cast");

        auto mixed64 = make_document(2, 1, 64);
        mixed64.layers[0].family = 0x21200000;
        mixed64.layers[0].specific = vector_specific_with_curve(red);
        mixed64.active_plane()->raster->set_pixel(0, 0, red);
        auto later64 = mixed64.layers[0].planes[0];
        later64.raster = Raster(2, 1, 64);
        later64.raster->set_pixel(1, 0, red);
        mixed64.layers[0].planes = {mixed64.layers[0].planes[0], nonraster, later64};
        const auto mixed64_result = replace_colors(mixed64, ColorReplaceRules{{red, blue, 1}});
        check(mixed64_result.changed_pixels == 1 && mixed64_result.metadata_records_changed == 1 &&
                  mixed64.layers[0].planes[0].raster->pixel(0, 0) == blue &&
                  mixed64.layers[0].planes[2].raster->pixel(1, 0) == red,
              "64-bit traversal stops at the first failed cast but still runs vector metadata");

        auto malformed_depth = mixed32;
        malformed_depth.layers[0].planes[0].raster->depth = 64;
        const auto malformed_before = malformed_depth;
        rejects([&] { replace_colors(malformed_depth, ColorReplaceRules{{red, blue, 1}}); },
                "plane depth mismatch accepted by safe document traversal");
        check(malformed_depth.layers[0].planes[0].raster->same_pixels(*malformed_before.layers[0].planes[0].raster),
              "depth mismatch rolls back the complete document");
        std::cout << checks << " color replacement checks passed (synthetic specification contracts).\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
