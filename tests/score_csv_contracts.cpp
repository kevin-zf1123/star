#include "retas/score_csv.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_test {
bool large{};
std::size_t requested{};
}  // namespace allocation_test
void* operator new(std::size_t n) {
    if (allocation_test::large && n > 1024 * 1024) {
        allocation_test::requested = n;
        throw std::bad_alloc();
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    ::operator delete(p);
}
namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F&& f, const char* message) {
    bool rejected = false;
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
Bytes hex(std::string_view text) {
    Bytes out;
    auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text[i + 1])));
    return out;
}
ScoreData make(int frames = 4, int layers = 1) {
    ScoreData s;
    s.general.frame_count = frames;
    s.general.layer_count = layers;
    s.general.fps = 24;
    s.general.settings = {1, 4, 8, 2, 16, 0};
    s.general.visibility.resize(7);
    s.objects.resize(8);
    for (int i = 0; i < layers; ++i) {
        ScoreLayer p;
        p.name = {std::uint8_t('A' + i % 26)};
        p.cells.resize(std::size_t(frames));
        auto d = p;
        d.name = {std::uint8_t('a' + i % 26)};
        s.primary_layers.push_back(std::move(p));
        s.derived_layers.push_back(std::move(d));
    }
    s.voice.resize(std::size_t(frames), Bytes(6));
    return s;
}
ScoreData oracle_input() {
    auto s = make();
    const std::array<std::uint16_t, 4> primary{6, 4, 8, 0}, derived{1, 8, 2, 0};
    for (std::size_t i = 0; i < 4; ++i) {
        s.primary_layers[0].cells[i].marker = primary[i];
        s.derived_layers[0].cells[i].marker = derived[i];
    }
    s.primary_layers[0].cells[3].label = {'o', 'l', 'd'};
    s.derived_layers[0].cells[0].label = {'7'};
    s.derived_layers[0].cells[2].label = {'R'};
    s.voice[0] = {'H', 'i', '"', '!', 0, 'x'};
    s.voice[2] = {'A', 'B', 'C', 'D', 'E', 'F'};
    return s;
}
// Independent source-translated oracle:4FAA60 ASM407884–408500 plus shipped
// share.sys resources427D/427E/427F/42E0/42E1/42E2. Not native runtime output.
Bytes golden() {
    return hex(
        "224672616d65222c22d4adbbad222c22cca8b4ca222c22b6afbbad222c0d0a22222c2241222c22222c2261220d0a2231222c22a1f0222c224869222221222c2237220d0a2232222c22a1f1222c22222c22a1c1220d0a2233222c22a1c1222c22414243444546222c2252220d0a2234222c226f6c64222c22222c22220d0a");
}
}  // namespace
int main() {
    try {
        auto s = oracle_input();
        const auto before = s;
        const auto expected = golden();
        check(expected.size() == 126 && encode_score_csv(s) == expected,
              "complete independent126-byte Chinese native CSV oracle");
        check(s == before, "CSV encoding changes no Score field or raw buffer");
        auto resources = native_score_csv_resources();
        check(resources.primary_header == hex("d4adbbad") && resources.derived_header == hex("b6afbbad") &&
                  resources.voice_header == hex("cca8b4ca") && resources.open_circle == hex("a1f0") &&
                  resources.filled_circle == hex("a1f1") && resources.cross == hex("a1c1"),
              "six exact shipped Chinese resource byte values");
        check(encode_score_csv(s, resources) == expected,
              "explicit resource profile matches allocation-free default profile");
        for (auto* bank : {&s.primary_layers, &s.derived_layers})
            for (auto& layer : *bank)
                layer.field = 0;
        s.general.visibility.assign(7, 0);
        s.general.frame_display = 65535;
        s.general.current_frame = 3;
        check(encode_score_csv(s) == expected,
              "all frames/banks ignore field visibility display mode and current cursor");
        {
            auto multi = make(4, 2);
            multi.primary_layers[0].cells[0].marker = 1;
            multi.primary_layers[0].cells[0].label = {'A', '"', 'Q'};
            multi.primary_layers[1].cells[0].marker = 2;
            multi.derived_layers[0].cells[0].label = {'5'};
            multi.derived_layers[1].cells[0].label = {'Z'};
            multi.voice[0] = {'H', 'i', '"', '!', 0, 'x'};
            auto output = hex(
                "224672616d65222c22d4adbbad222c22222c22cca8b4ca222c22b6afbbad222c22220d0a22222c2241222c2242222c22222c2261222c2262220d0a2231222c22412251222c22a1f0222c224869222221222c2235222c225a220d0a");
            for (auto row : {"\"2\",\"\",\"\",\"\",\"\",\"\"\r\n", "\"3\",\"\",\"\",\"\",\"\",\"\"\r\n",
                             "\"4\",\"\",\"\",\"\",\"\",\"\"\r\n"}) {
                const auto bytes = ascii(row);
                output.insert(output.end(), bytes.begin(), bytes.end());
            }
            check(encode_score_csv(multi) == output,
                  "complete L2 matrix uses native raw label quotes and no trailing header comma");
        }
        {
            auto extended = oracle_input();
            extended.voice_stride = 9;
            for (auto& record : extended.voice)
                record.insert(record.end(), {0x22, 0x0d, 'Z'});
            for (auto* bank : {&extended.primary_layers, &extended.derived_layers})
                for (auto& layer : *bank) {
                    layer.cell_stride = 13;
                    for (auto& c : layer.cells)
                        c.suffix = {0x22, 0x0d, 'Q'};
                    layer.suffix = {0x11, 0x22};
                }
            extended.direction = {0x0d, 0x81, 0x22};
            extended.direction_mode = 7;
            extended.direction_suffix = {0xaa};
            extended.sound_reference = ascii(":sound:ignored");
            extended.sound_suffix = {0xfe};
            check(encode_score_csv(extended) == expected,
                  "voice consumes only first6 and cell/direction/sound/suffix extensions remain inactive");
        }
        {
            auto custom = make();
            custom.primary_layers[0].name = {'N', '"', ',', 'Q', 0, 0x0d, 'x'};
            custom.derived_layers[0].name = {0, 0x0d};
            custom.primary_layers[0].cells[0].label = {'1', '2', '3', '4', '5', '6', '7', '8'};
            custom.derived_layers[0].cells[0].label = {'X', 0, 'Y'};
            custom.voice[0] = {'"', '"', '"', '"', '"', '"'};
            auto labels = native_score_csv_resources();
            labels.primary_header = ascii("P");
            labels.derived_header = ascii("D");
            labels.voice_header = ascii("V");
            const auto literal = ascii(
                "\"Frame\",\"P\",\"V\",\"D\",\r\n\"\",\"N\",Q\",\"\",\"\"\r\n\"1\",\"12345678\",\"\"\"\"\"\"\"\"\"\"\"\"\"\",\"X\"\r\n\"2\",\"\",\"\",\"\"\r\n\"3\",\"\",\"\",\"\"\r\n\"4\",\"\",\"\",\"\"\r\n");
            check(encode_score_csv(custom, labels) == literal,
                  "empty/NUL names and8/6 non-NUL fixed buffers use bounded native string projection");
        }
        {
            auto raw = make();
            raw.primary_layers[0].cells[0].label = {'a', 0x0d, 'b'};
            raw.voice[0] = {'x', 0x0d, 'y', 0, 0x22, 0x22};
            auto labels = native_score_csv_resources();
            labels.primary_header = ascii("P");
            labels.derived_header = ascii("D");
            labels.voice_header = ascii("V");
            const auto literal = ascii(
                "\"Frame\",\"P\",\"V\",\"D\",\r\n\"\",\"A\",\"\",\"a\"\r\n\"1\",\"a\rb\",\"x\ry\",\"\"\r\n\"2\",\"\",\"\",\"\"\r\n\"3\",\"\",\"\",\"\"\r\n\"4\",\"\",\"\",\"\"\r\n");
            check(encode_score_csv(raw, labels) == literal,
                  "fixed cell and Voice rawCR bypass RCString wire newline conversion");
        }
        for (std::size_t bank = 0; bank < 2; ++bank) {
            auto cr = make();
            (bank ? cr.derived_layers : cr.primary_layers)[0].name = {'A', 0x0d, 'B'};
            rejects([&] { (void)encode_score_csv(cr); },
                    "consumed raw name CR rejects the unclosed ACP-dependent projection");
        }
        {
            auto bad = make();
            bad.primary_layers[0].name.assign(65536, 'A');
            rejects([&] { (void)encode_score_csv(bad); }, "Score name wire length exceeds65535");
            bad = make();
            bad.voice[0].resize(5);
            rejects([&] { (void)encode_score_csv(bad); }, "truncated Voice record rejects before fixed6 read");
            bad = make();
            bad.derived_layers[0].cells.pop_back();
            rejects([&] { (void)encode_score_csv(bad); }, "bank/frame matrix mismatch rejects before indexed access");
            bad = make();
            bad.primary_layers[0].cell_stride = 11;
            rejects([&] { (void)encode_score_csv(bad); }, "cell stride/suffix mismatch rejects before export");
            bad = make();
            bad.general.frame_count = -1;
            rejects([&] { (void)encode_score_csv(bad); }, "negative frame geometry rejects before unsigned iteration");
            bad = make();
            bad.objects = {0};
            rejects([&] { (void)encode_score_csv(bad); },
                    "malformed inactive raw object framing still rejects invalid Score input");
        }
        {
            auto matrix = make(17);
            auto labels = native_score_csv_resources();
            labels.primary_header = ascii("P");
            labels.derived_header = ascii("D");
            labels.voice_header = ascii("V");
            labels.open_circle = ascii("O");
            labels.filled_circle = ascii("F");
            labels.cross = ascii("X");
            const std::array<char, 17> p{'p', 'p', 'O', 'O', 'F', 'F', 'O', 'O', 'X',
                                         'X', 'O', 'O', 'F', 'F', 'O', 'O', 'p'},
                d{'d', 'd', 'd', 'd', 'd', 'd', 'd', 'd', 'X', 'X', 'X', 'X', 'X', 'X', 'X', 'X', 'd'};
            Bytes literal = hex("224672616d65222c2250222c2256222c2244222c0d0a22222c2241222c22222c2261220d0a");
            for (std::size_t i = 0; i < 17; ++i) {
                auto& a = matrix.primary_layers[0].cells[i];
                auto& b = matrix.derived_layers[0].cells[i];
                a.marker = b.marker = std::uint16_t(i < 16 ? i : 0xff00);
                a.label = {'p'};
                b.label = {'d'};
                Bytes row{'"'};
                const auto decimal = ascii(std::to_string(i + 1));
                row.insert(row.end(), decimal.begin(), decimal.end());
                row.insert(row.end(), {'"', ',', '"', std::uint8_t(p[i]), '"', ',', '"', '"', ',', '"',
                                       std::uint8_t(d[i]), '"', '\r', '\n'});
                literal.insert(literal.end(), row.begin(), row.end());
            }
            check(encode_score_csv(matrix, labels) == literal,
                  "complete marker0..15/highbyte matrix preserves Primary2-4-8 priority and Derived8-only semantics");
        }
        {
            auto sheet = make(11, 100);
            for (auto* bank : {&sheet.primary_layers, &sheet.derived_layers})
                for (auto& layer : *bank)
                    for (auto& c : layer.cells)
                        c.marker = 8;
            const auto original = sheet;
            auto labels = native_score_csv_resources();
            for (std::size_t symbol_bytes : {61004, 65535}) {
                labels.cross.assign(symbol_bytes, 'X');
                allocation_test::large = true;
                allocation_test::requested = 0;
                bool failed = false;
                try {
                    (void)encode_score_csv(sheet, labels);
                } catch (const std::bad_alloc&) {
                    failed = true;
                }
                allocation_test::large = false;
                // Header and quoted names use 1,431 bytes. Frame syntax and
                // separators use 6,690 bytes for these eleven frames.
                check(failed && allocation_test::requested == 1431 + 6690 + 2200 * symbol_bytes && sheet == original,
                      "CSV sizes every symbol and leaves the source intact on allocation failure");
            }
            check(!encode_score_csv(sheet).empty(), "retry using the normal labels succeeds");
        }
        {
            auto maximum = make();
            maximum.primary_layers[0].name.assign(65535, 'A');
            const auto output = encode_score_csv(maximum);
            const auto prefix = hex("224672616d65222c22d4adbbad222c22cca8b4ca222c22b6afbbad222c0d0a22222c22");
            check(std::equal(prefix.begin(), prefix.end(), output.begin()) &&
                      std::all_of(output.begin() + std::ptrdiff_t(prefix.size()),
                                  output.begin() + std::ptrdiff_t(prefix.size() + 65535),
                                  [](std::uint8_t c) { return c == 'A'; }) &&
                      output[prefix.size() + 65535] == '"',
                  "maximum65535-byte wire name is emitted without truncation or text conversion");
        }
        {
            auto opaque = oracle_input();
            opaque.objects.push_back(0xee);
            opaque.general.suffix = {0x0d, 0x22};
            opaque.primary_suffix = {0x11};
            opaque.derived_suffix = {0x22};
            opaque.voice_suffix = {0x33};
            opaque.trailing = {0x44};
            check(encode_score_csv(opaque) == expected,
                  "valid opaque object/section/file suffixes are admitted yet contribute no CSV columns");
            auto labels = native_score_csv_resources();
            labels.cross.resize(65536, 'X');
            rejects([&] { (void)encode_score_csv(opaque, labels); },
                    "custom runtime resource profile over65535 bytes rejects before output planning");
        }
        std::cout << checks << " Score CSV checks passed\n";
    } catch (const std::exception& e) {
        allocation_test::large = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
