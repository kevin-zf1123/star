#include "retas/palette.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
template<class Function>
void rejects(Function action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}

retas::Bytes short_scs(std::uint16_t count, std::span<const retas::Pixel> colors,
                       std::span<const std::uint8_t> color_suffix = {}) {
    retas::Writer writer;
    writer.u32(0x57424350);
    writer.u16(0x0100);
    retas::Writer count_section;
    count_section.u16(count);
    writer.section(count_section.data);
    retas::Writer color_section;
    for (const auto color : colors) {
        color_section.u16(color.r);
        color_section.u16(color.g);
        color_section.u16(color.b);
        color_section.u16(color.a);
    }
    color_section.raw(color_suffix);
    writer.section(color_section.data);
    return std::move(writer.data);
}

retas::Bytes short_cpf(std::uint16_t count, std::span<const retas::Pixel> colors,
                       std::span<const std::uint8_t> suffix = {}) {
    retas::Writer writer;
    writer.raw(retas::ascii("PaintManColorPaletteFile"));
    writer.u16(count);
    for (const auto color : colors) {
        writer.u8(static_cast<std::uint8_t>(color.r / 257U));
        writer.u8(static_cast<std::uint8_t>(color.g / 257U));
        writer.u8(static_cast<std::uint8_t>(color.b / 257U));
    }
    writer.raw(suffix);
    return std::move(writer.data);
}
}

int main() {
    using namespace retas;
    try {
        const auto defaults = default_palette();
        check(defaults.current_sample == 0 && defaults.color_mode == 0x0036,
              "default palette selection and mode");
        check(defaults.entries[0] == Pixel{0, 0, 0, 0xffff} &&
                  defaults.entries[1] == Pixel{0xffff, 0, 0, 0xffff} &&
                  defaults.entries[6] == Pixel{0, 0xffff, 0xffff, 0xffff},
              "first seven PaintMan defaults");
        check(defaults.entries[7] == Pixel{0xffff, 0xffff, 0xffff, 0xffff} &&
                  defaults.entries[79] == defaults.entries[7],
              "remaining entries are opaque white, not empty sentinels");

        auto palette = defaults;
        palette.entries[0] = {0x1234, 0xe, 0xabcd, 0x6789};
        const auto scs = encode_palette(palette, PaletteFormat::Scs,
                                        PaletteSavePolicy::SafeCanonical);
        const Bytes scs_header{0x57, 0x42, 0x43, 0x50, 0x01, 0x00,
                               0x00, 0x00, 0x00, 0x02, 0x00, 0x50,
                               0x00, 0x00, 0x02, 0x80};
        check(scs.size() == 656 && std::equal(scs_header.begin(), scs_header.end(), scs.begin()),
              "SCS canonical framing and size");
        const Bytes first_color{0x12, 0x34, 0x00, 0x0e, 0xab, 0xcd, 0x67, 0x89};
        check(std::equal(first_color.begin(), first_color.end(), scs.begin() + 16),
              "SCS channel order is big-endian RGBA");
        const auto decoded_scs = decode_palette(scs, PaletteFormat::Scs);
        check(decoded_scs.palette.entries == palette.entries && !decoded_scs.has_unknown_data,
              "SCS preserves all 16-bit RGBA entries");
        for (std::size_t length = 0; length < scs.size(); ++length)
            rejects([&] { decode_palette(std::span(scs).first(length), PaletteFormat::Scs); },
                    "truncated canonical SCS accepted");

        const std::array two_colors{Pixel{1, 2, 3, 4}, Pixel{5, 6, 7, 8}};
        const auto zero = decode_palette(short_scs(0, {}), PaletteFormat::Scs);
        check(zero.palette.entries[0] == Pixel{0xffff, 0xffff, 0xffff, 0xffff},
              "SCS zero count pads every destination entry");
        const auto two = decode_palette(short_scs(2, two_colors), PaletteFormat::Scs);
        check(two.palette.entries[0] == two_colors[0] && two.palette.entries[1] == two_colors[1] &&
                  two.palette.entries[2] == Pixel{0xffff, 0xffff, 0xffff, 0xffff},
              "SCS short count pads opaque white");
        std::array<Pixel, palette_entry_count> eighty{};
        eighty.fill(Pixel{1, 2, 3, 4});
        const auto seventy_nine = decode_palette(
            short_scs(79, std::span<const Pixel>(eighty).first(79)), PaletteFormat::Scs);
        check(seventy_nine.palette.entries[78] == eighty[78] &&
                  seventy_nine.palette.entries[79] == Pixel{0xffff, 0xffff, 0xffff, 0xffff},
              "SCS count 79 pads only the final entry");
        const auto declared_extra = decode_palette(short_scs(81, eighty), PaletteFormat::Scs);
        check(declared_extra.has_unknown_data && declared_extra.palette.entries[79] == eighty[79],
              "SCS count beyond 80 is bounded and marked unknown");
        const Bytes suffix{0xca, 0xfe};
        auto tailed = decode_palette(short_scs(80, eighty, suffix), PaletteFormat::Scs);
        check(tailed.has_unknown_data, "SCS section suffix is reported as unknown data");
        check(encode_palette(tailed, PaletteFormat::Scs, PaletteSavePolicy::ExactRaw) ==
                  tailed.original_bytes,
              "ExactRaw retains unchanged SCS suffix bytes");
        rejects([&] { encode_palette(tailed, PaletteFormat::Scs, PaletteSavePolicy::SafeCanonical); },
                "safe canonicalization silently discarded an SCS suffix");
        tailed.palette.entries[0].r++;
        rejects([&] { encode_palette(tailed, PaletteFormat::Scs, PaletteSavePolicy::ExactRaw); },
                "ExactRaw accepted changed entries");
        rejects([&] { encode_palette(decoded_scs, PaletteFormat::Cpf, PaletteSavePolicy::ExactRaw); },
                "ExactRaw accepted a format conversion");
        auto top_tailed_scs = scs;
        top_tailed_scs.push_back(0x42);
        check(decode_palette(top_tailed_scs, PaletteFormat::Scs).has_unknown_data,
              "SCS top-level tail is reported as unknown data");

        auto bad_magic = scs;
        bad_magic[0] = 0;
        rejects([&] { decode_palette(bad_magic, PaletteFormat::Scs); }, "bad SCS magic accepted");
        auto future = scs;
        future[4] = 2;
        rejects([&] { decode_palette(future, PaletteFormat::Scs); }, "future SCS major accepted");

        palette = defaults;
        palette.entries[0] = {0x1234, 0x5678, 0x9abc, 0x1357};
        auto loss = palette_export_loss(palette, PaletteFormat::Cpf);
        check(has_loss(loss, PaletteExportLoss::RgbPrecision) && has_loss(loss, PaletteExportLoss::Alpha),
              "CPF loss assessment reports precision and alpha independently");
        rejects([&] { encode_palette(palette, PaletteFormat::Cpf, PaletteSavePolicy::SafeCanonical); },
                "safe CPF export accepted lossy channels");
        const auto cpf = encode_palette(palette, PaletteFormat::Cpf,
                                        PaletteSavePolicy::NativeCanonical);
        const auto cpf_magic = ascii("PaintManColorPaletteFile");
        check(cpf.size() == 266 &&
                  std::equal(cpf_magic.begin(), cpf_magic.end(), cpf.begin()) &&
                  cpf[24] == 0 && cpf[25] == 80,
              "CPF canonical signature, count and size");
        check(cpf[26] == 0x12 && cpf[27] == 0x56 && cpf[28] == 0x9a,
              "CPF native export floors channels by 257");
        const auto decoded_cpf = decode_palette(cpf, PaletteFormat::Cpf);
        check(decoded_cpf.palette.entries[0] == Pixel{0x1212, 0x5656, 0x9a9a, 0xffff},
              "CPF imports 8-bit RGB and restores opaque alpha");
        check(palette_export_loss(decoded_cpf.palette, PaletteFormat::Cpf) == PaletteExportLoss::None,
              "decoded CPF can be safely canonicalized");
        for (std::size_t length = 0; length < cpf.size(); ++length)
            rejects([&] { decode_palette(std::span(cpf).first(length), PaletteFormat::Cpf); },
                    "truncated canonical CPF accepted");
        auto bad_cpf = cpf;
        bad_cpf[0] ^= 0xff;
        rejects([&] { decode_palette(bad_cpf, PaletteFormat::Cpf); }, "bad CPF signature accepted");
        auto cpf_tail = cpf;
        cpf_tail.push_back(0x55);
        const auto tailed_cpf = decode_palette(cpf_tail, PaletteFormat::Cpf);
        check(tailed_cpf.has_unknown_data &&
                  encode_palette(tailed_cpf, PaletteFormat::Cpf, PaletteSavePolicy::ExactRaw) == cpf_tail,
              "CPF unknown tail is visible and exactly retainable");

        const auto zero_cpf = decode_palette(short_cpf(0, {}), PaletteFormat::Cpf);
        check(zero_cpf.palette.entries[0] == Pixel{0xffff, 0xffff, 0xffff, 0xffff},
              "CPF zero count pads every destination entry");
        std::array<Pixel, 81> cpf_rows{};
        for (std::size_t index = 0; index < cpf_rows.size(); ++index)
            cpf_rows[index] = Pixel::rgba8(static_cast<unsigned>(index), 2, 3);
        const auto cpf_79 = decode_palette(short_cpf(79, std::span<const Pixel>(cpf_rows).first(79)),
                                           PaletteFormat::Cpf);
        check(cpf_79.palette.entries[78] == cpf_rows[78] &&
                  cpf_79.palette.entries[79] == Pixel{0xffff, 0xffff, 0xffff, 0xffff},
              "CPF count 79 pads only the final entry");
        const auto cpf_81 = decode_palette(short_cpf(81, cpf_rows), PaletteFormat::Cpf);
        check(cpf_81.has_unknown_data && cpf_81.palette.entries[79] == cpf_rows[79],
              "CPF count 81 materializes only 80 rows and marks the extra row unknown");

        check(palette_format_from_extension("SCS") == PaletteFormat::Scs &&
                  palette_format_from_extension(".CpF") == PaletteFormat::Cpf,
              "palette extension matching is case insensitive");
        rejects([&] { palette_format_from_extension("png"); }, "unsupported extension accepted");
        rejects([&] { encode_palette(defaults, PaletteFormat::Scs, PaletteSavePolicy::ExactRaw); },
                "ExactRaw without source bytes accepted");

        std::cout << checks << " palette checks passed (synthetic specification contracts).\n";
    } catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
