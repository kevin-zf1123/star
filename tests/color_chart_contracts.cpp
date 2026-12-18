#include "retas/color_chart.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {

int checks = 0;

void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}

template <class Operation>
void rejects(Operation operation, const char* message) {
    bool rejected = false;
    try {
        operation();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}

retas::Bytes one_item_rcc(std::uint16_t pages, std::uint16_t items,
                          std::span<const std::uint8_t> name = {}) {
    using namespace retas;
    Writer writer(Endian::Little);
    writer.u32(0x57424343);
    writer.u16(0x0100);
    Writer header(Endian::Little);
    header.u16(pages);
    header.u16(items);
    header.u16(2);
    writer.section(header.data);
    Writer body(Endian::Little);
    if (pages && items) {
        Writer record(Endian::Little);
        record.string(name);
        record.u16(1);
        record.u16(2);
        record.u16(3);
        record.u16(4);
        body.section(record.data);
    }
    writer.section(body.data);
    return writer.data;
}

retas::Bytes extended_rcc() {
    using namespace retas;
    Writer writer(Endian::Little);
    writer.u32(0x57424343);
    writer.u16(0x0100);
    Writer header(Endian::Little);
    header.u16(11);
    header.u16(129);
    header.u16(0x1232);
    header.u8(0xa5);
    writer.section(header.data);
    Writer body(Endian::Little);
    for (unsigned page = 0; page < 11; ++page) {
        for (unsigned item = 0; item < 129; ++item) {
            Writer record(Endian::Little);
            if (page == 9 && item == 127) record.string("last-known");
            else if (page == 10 && item == 128) record.string("extra-item");
            else record.string("");
            record.u16(static_cast<std::uint16_t>(page));
            record.u16(static_cast<std::uint16_t>(item));
            record.u16(0x3344);
            record.u16(0x5566);
            record.u8(0x7e);
            body.section(record.data);
        }
    }
    body.u8(0xde);
    body.u8(0xad);
    writer.section(body.data);
    writer.u8(0xfa);
    return writer.data;
}

std::filesystem::path temporary_directory() {
    const auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    auto path = std::filesystem::temp_directory_path() /
                ("paintman-color-chart-" + suffix);
    std::filesystem::create_directory(path);
    return path;
}

// Keep large fixed-size chart fixtures in separate call frames. Windows
// executables retain their normal stack limit; no linker workaround is used.
#if defined(_MSC_VER)
#define PAINTMAN_TEST_NOINLINE __declspec(noinline)
#else
#define PAINTMAN_TEST_NOINLINE __attribute__((noinline))
#endif

PAINTMAN_TEST_NOINLINE void rcc_roundtrip_contracts() {
    using namespace retas;
    ColorChartDocument blank;
    check(blank.data.mode == 2 && !blank.modified() && !blank.can_undo(),
          "new chart state");
    for (const auto& page : blank.data.pages)
        for (const auto& item : page)
            check(item.name.empty() &&
                      item.color == Pixel{65535, 65535, 65535, 65535},
                  "new chart blank item");

    const auto blank_rcc = encode_rcc(blank.data);
    check(blank_rcc.size() == 17940, "canonical blank RCC size");
    check(blank_rcc[0] == 0x43 && blank_rcc[1] == 0x43 &&
              blank_rcc[2] == 0x42 && blank_rcc[3] == 0x57 &&
              blank_rcc[4] == 0x00 && blank_rcc[5] == 0x01,
          "RCC little-endian signature and version");
    check(blank_rcc[6] == 6 && blank_rcc[10] == 10 &&
              blank_rcc[12] == 128 && blank_rcc[14] == 2,
          "RCC canonical header section");

    ColorChartData native;
    native.mode = 0x1232;
    native.at({0, 127}) = {ascii("edge"), {1, 2, 3, 4}};
    native.at({1, 0}) = {encode_color_chart_name("中文"),
                         {0x1020, 0x3040, 0x5060, 0x7080}};
    native.at({1, 1}) = {Bytes{'a', '\r', '\n', 'b'},
                         {0x1111, 0x2222, 0x3333, 0x4444}};
    native.at({1, 2}).name = Bytes(255, 0x81);
    native.at({1, 3}).name = Bytes(15, 0x82);
    const auto native_bytes = encode_rcc(native);
    const auto native_read = decode_rcc(native_bytes);
    check(native_read.mode == native.mode &&
              native_read.at({0, 127}) == native.at({0, 127}) &&
              native_read.at({1, 0}) == native.at({1, 0}) &&
              native_read.at({1, 1}) == native.at({1, 1}) &&
              native_read.at({1, 2}) == native.at({1, 2}) &&
              native_read.at({1, 3}) == native.at({1, 3}),
          "RCC names, page order, and 16-bit RGBA roundtrip");
    check(decode_color_chart_name(native_read.at({1, 0}).name) == "中文",
          "Color Chart CP936 name view");
    check(native_read.original && *native_read.original == native_bytes &&
              native_read.original_format == ColorChartFormat::Rcc,
          "RCC original bytes retained");

    const auto short_chart = decode_rcc(one_item_rcc(1, 1, ascii("one")));
    check(short_chart.at({0, 0}).name == ascii("one") &&
              short_chart.at({0, 0}).color == Pixel{1, 2, 3, 4},
          "RCC declared item materialized");
    check(short_chart.at({9, 127}) == ColorChartItem{},
          "RCC undeclared items remain blank");
    const auto extended_bytes = extended_rcc();
    const auto extended = decode_rcc(extended_bytes);
    check(extended.mode == 0x1232 &&
              extended.at({9, 127}).name == ascii("last-known") &&
              extended.at({9, 127}).color ==
                  Pixel{9, 127, 0x3344, 0x5566},
          "RCC bounds materialize only the first ten by 128 items");
    check(extended.original && *extended.original == extended_bytes,
          "RCC exact source retains section suffixes and top-level tail");
    const auto extended_canonical = encode_rcc(extended);
    check(extended_canonical.size() < extended_bytes.size() &&
              decode_rcc(extended_canonical).at({9, 127}) ==
                  extended.at({9, 127}),
          "RCC canonical save drops extra pages, columns, suffixes, and tail");

    auto bad_signature = blank_rcc;
    bad_signature[0] ^= 1;
    rejects([&] { decode_rcc(bad_signature); }, "RCC bad signature rejected");
    auto future = blank_rcc;
    future[5] = 2;
    rejects([&] { decode_rcc(future); }, "RCC future major rejected");
    auto huge = one_item_rcc(0, 0);
    huge[10] = 0xff;
    huge[11] = 0xff;
    huge[12] = 0xff;
    huge[13] = 0xff;
    rejects([&] { decode_rcc(huge); }, "RCC excessive count product rejected");
    for (std::size_t cut = 0; cut < blank_rcc.size(); ++cut)
        rejects([&] { decode_rcc(std::span(blank_rcc).first(cut)); },
                "every RCC truncation boundary rejected");
}

PAINTMAN_TEST_NOINLINE void rcc_name_contracts() {
    using namespace retas;
    ColorChartData longest_name;
    auto& longest = longest_name.at({0, 0}).name;
    longest.reserve(131070);
    for (std::size_t index = 0; index < 65535; ++index) {
        longest.push_back('\r');
        longest.push_back('\n');
    }
    const auto longest_bytes = encode_rcc(longest_name);
    auto longest_read = decode_rcc(longest_bytes);
    check(longest_read.at({0, 0}).name.size() == 131070,
          "RCC legal 65535-byte wire name expands CR to CRLF");
    ColorChartDocument longest_document(std::move(longest_read));
    check(longest_document.set_color({0, 0}, Pixel::rgba8(1, 2, 3)),
          "color edit accepts an expanded but wire-representable RCC name");
    check(!encode_rcc(longest_document.data).empty(),
          "edited expanded RCC boundary name remains writable");
    ColorChartData excessive_name;
    excessive_name.at({0, 0}).name = Bytes(65536, 'x');
    rejects([&] { encode_rcc(excessive_name); },
            "RCC name above 65535 wire bytes rejected");
    ColorChartData lone_cr;
    lone_cr.at({0, 0}).name = Bytes{'x', '\r'};
    rejects([&] { encode_rcc(lone_cr); },
            "RCC terminal lone CR rejected before native transform hazard");
}

PAINTMAN_TEST_NOINLINE void ccf_channel_contracts() {
    using namespace retas;
    ColorChartData legacy;
    legacy.at({0, 0}) = {ascii("legacy-name"),
                         {0x1234, 0xabcd, 0xffff, 0x0102}};
    legacy.at({0, 1}).name = Bytes(15, 0x81);
    const auto ccf = encode_ccf(legacy);
    check(ccf.size() == 28162 && ccf[0] == 0 && ccf[1] == 0x64,
          "canonical CCF size and header");
    check(ccf[2] == ccf[3] && ccf[4] == ccf[5] &&
              ccf[6] == ccf[7] && ccf[8] == 11,
          "CCF duplicated native channels and name length");
    const auto ccf_read = decode_ccf(ccf);
    const auto expected_ccf = [](std::uint16_t channel) {
        const auto compact = std::uint16_t(channel / 257u);
        const auto duplicated = std::uint16_t(compact | (compact << 8));
        return static_cast<std::uint16_t>(std::uint32_t(duplicated) * 257u);
    };
    check(ccf_read.at({0, 0}).color ==
              Pixel{expected_ccf(0x1234), expected_ccf(0xabcd),
                    expected_ccf(0xffff), 0xffff},
          "CCF native duplicated-byte save/load arithmetic");
    check(ccf_read.at({0, 0}).name == ascii("legacy-name"),
          "CCF name roundtrip");
    check(ccf_read.at({0, 1}).name == Bytes(15, 0x81),
          "CCF preserves the full safe 15-byte name domain");
    rejects([&] {
        encode_ccf(legacy, ColorChartSavePolicy::SafeCanonical);
    }, "safe CCF refuses implicit RGB precision and alpha loss");
    auto safe_legacy = legacy;
    safe_legacy.at({0, 0}).color = Pixel::rgba8(0x12, 0xab, 0xff);
    const auto safe_ccf =
        encode_ccf(safe_legacy, ColorChartSavePolicy::SafeCanonical);
    check(safe_ccf[2] == 0 && safe_ccf[3] == 0x12 && safe_ccf[4] == 0 &&
              safe_ccf[5] == 0xab,
          "safe CCF uses the PaintMan-compatible zero-first channel variant");
    check(decode_ccf(safe_ccf).at({0, 0}).color ==
              Pixel{0x1212, 0xabab, 0xffff, 0xffff},
          "safe CCF reopens with ordinary 8-bit expansion");
    ColorChartData all_channels;
    for (unsigned value = 0; value < 256; ++value)
        all_channels.at({value / 128, value % 128}) = {
            {}, Pixel::rgba8(value, value, value)};
    const auto all_native = decode_ccf(encode_ccf(all_channels));
    const auto all_safe = decode_ccf(
        encode_ccf(all_channels, ColorChartSavePolicy::SafeCanonical));
    for (unsigned value = 0; value < 256; ++value) {
        const ColorChartPosition position{value / 128, value % 128};
        check(all_native.at(position).color.r ==
                  expected_ccf(static_cast<std::uint16_t>(value * 257u)),
              "native CCF channel arithmetic over all byte values");
        check(all_safe.at(position).color.r == value * 257u,
              "safe CCF channel arithmetic over all byte values");
        check(all_native.at(position).color.a == 65535 &&
                  all_safe.at(position).color.a == 65535,
              "CCF load discards alpha over all byte values");
    }

    legacy.at({0, 0}).name = Bytes(16, 'x');
    rejects([&] { encode_ccf(legacy); }, "CCF names above 15 bytes rejected");
}

PAINTMAN_TEST_NOINLINE void ccf_input_contracts() {
    using namespace retas;
    Bytes zero_first(28162);
    zero_first[1] = 0x64;
    for (std::size_t index = 0; index < color_chart_item_count; ++index) {
        const auto offset = 2 + index * 22;
        zero_first[offset + 1] = 0x12;
        zero_first[offset + 3] = 0x34;
        zero_first[offset + 5] = 0x56;
    }
    const auto zero_first_read = decode_ccf(zero_first);
    check(zero_first_read.at({0, 0}).color ==
              Pixel{0x1212, 0x3434, 0x5656, 0xffff},
          "CCF zero-first-byte channel variant");
    ColorChartDocument ccf_view_only(decode_ccf(zero_first));
    check(ccf_view_only.can_save_exact(ColorChartFormat::Ccf) &&
              ccf_view_only.set_large_view(true) &&
              ccf_view_only.can_save_exact(ColorChartFormat::Ccf),
          "CCF view mode change does not invalidate unchanged exact bytes");
    auto invalid_ccf_name = zero_first;
    invalid_ccf_name[8] = 16;
    rejects([&] { decode_ccf(invalid_ccf_name); },
            "CCF overlength wire name rejected");
    invalid_ccf_name[8] = 255;
    rejects([&] { decode_ccf(invalid_ccf_name); },
            "CCF maximum malformed name length rejected");
    auto ccf_lone_cr = zero_first;
    ccf_lone_cr[8] = 2;
    ccf_lone_cr[9] = 'x';
    ccf_lone_cr[10] = '\r';
    ColorChartDocument ccf_lone_cr_document(decode_ccf(ccf_lone_cr));
    check(ccf_lone_cr_document.set_color({0, 0}, Pixel::rgba8(3, 2, 1)),
          "CCF item edits allow a format-valid lone CR name");
    check(encode_ccf(ccf_lone_cr_document.data).size() == 28162,
          "CCF lone CR name remains writable");
    rejects([&] { encode_rcc(ccf_lone_cr_document.data); },
            "RCC save rejects the CCF-only lone CR name safely");
    auto wrong_header = zero_first;
    wrong_header[1] = 99;
    rejects([&] { decode_ccf(wrong_header); }, "CCF wrong header rejected");
    for (std::size_t cut = 0; cut < zero_first.size(); ++cut)
        rejects([&] { decode_ccf(std::span(zero_first).first(cut)); },
                "every CCF truncation boundary rejected");
}

PAINTMAN_TEST_NOINLINE void history_and_save_contracts() {
    using namespace retas;
    {
        ColorChartDocument chart;
        chart.set_history_limit(1);
        chart.rename({0, 0}, ascii("first"));
        chart.rename({0, 0}, ascii("second"));
        chart.set_history_limit(1);
        chart.undo();
        check(!chart.can_undo() && chart.can_redo() && chart.data.at({0, 0}).name == ascii("first"),
              "Chart keeps only the requested depth and preserves it on repeated configuration");
        chart.set_history_limit(0);
        chart.rename({0, 0}, ascii("third"));
        check(!chart.can_undo() && !chart.can_redo() && chart.modified(), "zero history keeps Chart edits");
    }
    ColorChartDocument history;
    check(history.rename({0, 0}, ascii("first")), "rename changes an item");
    check(history.modified_count() == 1 && history.can_undo(),
          "rename creates one dirty history item");
    check(history.set_color({0, 0}, Pixel::rgba8(1, 2, 3)),
          "color assignment changes an item");
    check(history.modified_count() == 2, "color assignment dirty count");
    history.undo();
    check(history.modified_count() == 1 &&
              history.data.at({0, 0}).color == ColorChartItem{}.color,
          "Chart undo restores item snapshot and decrements dirty");
    history.redo();
    check(history.modified_count() == 2 &&
              history.data.at({0, 0}).color == Pixel::rgba8(1, 2, 3),
          "Chart redo restores item snapshot and increments dirty");

    const std::array pasted{ColorChartItem{ascii("a"), Pixel::rgba8(4, 5, 6)},
                            ColorChartItem{ascii("b"), Pixel::rgba8(7, 8, 9)}};
    check(history.paste_items({0, 127}, pasted),
          "paste crosses a page boundary in one transaction");
    check(history.data.at({0, 127}) == pasted[0] &&
              history.data.at({1, 0}) == pasted[1],
          "paste uses page-major ordering");
    const std::array copied_positions{ColorChartPosition{0, 127},
                                      ColorChartPosition{1, 0}};
    check(history.copy_items(copied_positions) ==
              std::vector<ColorChartItem>(pasted.begin(), pasted.end()),
          "copy preserves selected item order");
    history.undo();
    check(history.data.at({0, 127}) == ColorChartItem{} &&
              history.data.at({1, 0}) == ColorChartItem{},
          "paste undo restores both items atomically");

    const auto directory = temporary_directory();
    const auto saved = directory / "colors.rcc";
    const auto exact = directory / "colors-copy.rcc";
    history.save(saved, ColorChartFormat::Rcc);
    check(!history.modified() && history.can_undo(),
          "successful Chart save clears dirty and retains undo");
    auto loaded = load_color_chart(saved);
    check(loaded.path == saved && !loaded.modified() &&
              loaded.data.at({0, 0}) == history.data.at({0, 0}),
          "load binds path with clean history");
    check(loaded.can_save_exact(ColorChartFormat::Rcc),
          "loaded unchanged RCC has an exact-save baseline");
    loaded.save(exact, ColorChartFormat::Rcc,
                ColorChartSavePolicy::ExactRaw);
    check(read_file(exact) == read_file(saved),
          "unchanged same-format ExactRaw save is byte-identical");
    loaded.set_large_view(true);
    check(!loaded.modified() && !loaded.can_save_exact(ColorChartFormat::Rcc),
          "serialized mode change invalidates ExactRaw despite clean dirty count");
    loaded.set_large_view(false);
    check(loaded.can_save_exact(ColorChartFormat::Rcc),
          "restoring serialized mode restores ExactRaw eligibility");
    loaded.rename({0, 0}, ascii("edited"));
    rejects([&] {
        loaded.save(exact, ColorChartFormat::Rcc,
                    ColorChartSavePolicy::ExactRaw);
    }, "edited ExactRaw save rejected");
    history.undo();
    check(!history.modified() && !history.can_save_exact(ColorChartFormat::Rcc),
          "saved undo floors dirty but invalidates the exact byte baseline");
    rejects([&] {
        history.save(exact, ColorChartFormat::Rcc,
                     ColorChartSavePolicy::ExactRaw);
    }, "save then undo cannot replay stale exact bytes");
    history.redo();
    check(history.modified_count() == 1 &&
              history.can_save_exact(ColorChartFormat::Rcc),
          "redo restores baseline content despite legacy dirty increment");
    std::filesystem::remove_all(directory);
}

PAINTMAN_TEST_NOINLINE void view_mode_contracts() {
    using namespace retas;
    ColorChartDocument view;
    check(view.set_large_view(true) && (view.data.mode & 1) &&
              !view.modified() && !view.can_undo(),
          "large mode serializes without dirty history");
    check(!view.set_large_view(true), "repeated large mode is a no-op");
    check(view.set_large_view(false) && (view.data.mode & 2) &&
              !view.modified(),
          "small mode serializes without dirty history");
}

PAINTMAN_TEST_NOINLINE void extraction_contracts() {
    using namespace retas;
    Raster raster(4, 1);
    raster.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    raster.set_pixel(1, 0, Pixel::rgba8(0, 255, 0));
    raster.set_pixel(2, 0, Pixel::rgba8(255, 0, 0));
    raster.set_pixel(3, 0, Pixel::rgba8(0, 0, 255, 0));
    auto extracted = extract_color_chart(raster);
    check(extracted && extracted->modified_count() == 1 &&
              !extracted->can_undo() && extracted->path.empty(),
          "Cel-to-Chart extraction is dirty without undo or path");
    check(extracted->data.at({0, 0}).color == Pixel::rgba8(0, 255, 0) &&
              extracted->data.at({0, 1}).color == Pixel::rgba8(255, 0, 0) &&
              extracted->data.at({0, 2}) == ColorChartItem{},
          "extraction skips alpha zero, deduplicates, and key-sorts colors");
    Raster transparent(2, 2);
    check(!extract_color_chart(transparent),
          "empty extraction creates no Color Chart document");
    Raster capped(1281, 1);
    for (unsigned index = 0; index < 1281; ++index)
        capped.set_pixel(static_cast<int>(index), 0,
                         Pixel::rgba8((index >> 16) & 255,
                                      (index >> 8) & 255, index & 255));
    const auto capped_chart = extract_color_chart(capped);
    check(capped_chart &&
              capped_chart->data.at({9, 127}).color == Pixel::rgba8(0, 4, 255),
          "extraction stops successfully at the first 1280 unique colors");
}

} // namespace

int main() {
    try {
        rcc_roundtrip_contracts();
        rcc_name_contracts();
        ccf_channel_contracts();
        ccf_input_contracts();
        history_and_save_contracts();
        view_mode_contracts();
        extraction_contracts();
        std::cout << "PASS " << checks << " Color Chart contract checks\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "FAIL after " << checks << " checks: " << exception.what()
                  << '\n';
        return 1;
    }
}
