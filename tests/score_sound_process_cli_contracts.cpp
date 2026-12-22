#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/score.hpp"
#include "retas/document.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
std::string context;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(context + ": " + why);
}
Bytes text(std::string_view s) {
    return {s.begin(), s.end()};
}
Bytes hex(std::string_view s) {
    Bytes b;
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw std::runtime_error("bad literal hex");
    };
    if (s.size() % 2)
        throw std::runtime_error("odd literal hex");
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t(16 * digit(s[i]) + digit(s[i + 1])));
    return b;
}
Path native(const std::string& s) {
    return test_cli::path(s);
}
std::string qpath(const Path& p) {
    return test_cli::utf8(p);
}
void put(const Path& p, const Bytes& b) {
    std::filesystem::create_directories(p.parent_path());
    write_file_atomic(p, b);
}
// Independent BE positional WBSC/SXF framing. Neither encode_score nor any
// sound path/metadata/sample producer constructs these fixtures or expectations.
struct Wire {
    Bytes b;
    void number(std::uint64_t n, unsigned width) {
        for (int shift = int(width * 8) - 8; shift >= 0; shift -= 8)
            b.push_back(std::uint8_t(n >> shift));
    }
    void u16(std::uint16_t n) { number(n, 2); }
    void u32(std::uint32_t n) { number(n, 4); }
    void i32(std::int32_t n) { u32(std::uint32_t(n)); }
    void raw(const Bytes& v) { b.insert(b.end(), v.begin(), v.end()); }
    void string(const Bytes& v) {
        if (v.size() > 65535)
            throw std::runtime_error("test string overflow");
        u16(std::uint16_t(v.size()));
        raw(v);
    }
    void section(const Bytes& v) {
        u32(std::uint32_t(v.size()));
        raw(v);
    }
};
Bytes bank(bool derived) {
    Wire bank;
    for (int layer = 0; layer < 2; ++layer) {
        Wire row;
        row.string(derived ? hex(layer ? "628241" : "618140") : hex(layer ? "428241" : "418140"));
        row.i32(layer ? 0 : 1);
        row.u32(13);
        for (int frame = 0; frame < 6; ++frame) {
            row.u16(std::uint16_t((frame + layer) % 9));
            row.raw(Bytes{std::uint8_t('A' + frame), 0, 0x0d, 0x81, 0x40, 0x55, 0xaa, std::uint8_t(layer)});
            row.raw(hex("b10db2"));
        }
        row.raw(hex("c1c2"));
        bank.section(row.b);
    }
    bank.raw(hex("d1d2"));
    return bank.b;
}
Bytes sxf(const Bytes& reference = {}, int sound_visible = 0) {
    Wire g;
    g.u16(7);
    g.i32(6);
    g.i32(2);
    g.u16(24);
    g.raw(hex("00000007a1a2a3a400000009b1b2b3b4"));
    g.i32(5);
    g.i32(1);
    g.u16(65535);
    g.u16(6);
    g.u16(144);
    g.u16(6);
    for (auto n : {1, 4, 8, 2, 16, 0xbeef})
        g.u16(std::uint16_t(n));
    for (int n : {1, 0, 1, sound_visible, 1, 0, 1})
        g.i32(n);
    g.raw(hex("e1e2"));
    Wire direction;
    direction.string(hex("4481400d22"));
    direction.i32(-7);
    direction.raw(hex("e3e4"));
    Wire voice;
    voice.u32(8);
    for (int frame = 0; frame < 6; ++frame)
        voice.raw(Bytes{std::uint8_t('a' + frame), 0, 13, 0x81, 0x40, 0xff, 0xf1, 0xf2});
    voice.raw(hex("e5"));
    Wire sound;
    sound.string(reference);
    sound.raw(hex("e6e7"));
    Wire objects;
    objects.i32(1);
    objects.u16(0x2004);
    auto opaque = Bytes(40, 0xff);
    opaque.push_back(0xab);
    objects.section(opaque);
    objects.i32(0);
    objects.raw(hex("e8e9"));
    const std::array<Bytes, 7> payloads{g.b, direction.b, bank(false), bank(true), voice.b, sound.b, objects.b};
    Wire out;
    out.u32(0x57425343);
    out.u16(0x100);
    out.u16(7);
    for (std::size_t i = 0; i < payloads.size(); ++i) {
        out.u16(std::uint16_t(0xff01 + i));
        out.section(payloads[i]);
    }
    out.raw(hex("fafb"));
    return out.b;
}
using Sample = std::pair<int, int>;
struct Media {
    const char* name;
    const char* format;
    Bytes bytes;
    int channels, bits, offset, data;
    std::array<Sample, 4> samples;
};
// Independent source packet: DLL GetSampleData D126217..126537; signed16
// /256 truncates toward zero. Classic AIFF bytes follow the standard container,
// while its historical subtract255 waveform rule is independently source-derived.
const std::array<Media, 4> media{
    {{"mono.WAV",
      "wav",
      hex("524946462800000057415645666d742010000000010001005802000058020000010008006461746104000000004080ff"),
      1,
      8,
      44,
      4,
      {{{0, 128}, {64, 128}, {128, 128}, {255, 128}}}},
     {"stereo.WAV",
      "wav",
      hex("524946463400000057415645666d7420100000000100020058020000600900000400100064617461100000000080ff7ffffe01ffffff000000010101"),
      2,
      16,
      44,
      16,
      {{{0, 255}, {127, 128}, {128, 128}, {129, 129}}}},
     {"junk.WaV",
      "wav",
      hex("5249464632000000574156454a554e4b020000000102666d742010000000010001005802000058020000010008006461746104000000004080ff"),
      1,
      8,
      54,
      4,
      {{{0, 128}, {64, 128}, {128, 128}, {255, 128}}}},
     {"classic.AiFf",
      "aiff",
      hex("464f524d0000003241494646434f4d4d0000001200010000000400084008960000000000000053534e440000000c0000000000000000007f80ff"),
      1,
      8,
      54,
      4,
      {{{128, 128}, {255, 128}, {1, 128}, {128, 128}}}}}};
struct Tree {
    std::map<Path, Bytes> files;
    std::set<Path> directories;
    bool operator==(const Tree&) const = default;
};
Tree snapshot(const Path& root) {
    Tree t;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        const auto p = entry.path().lexically_relative(root);
        if (entry.is_directory())
            t.directories.insert(p);
        else if (entry.is_regular_file())
            t.files[p] = read_file(entry.path());
        else
            throw std::runtime_error("unexpected test tree member");
    }
    return t;
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& exe, const Path& cwd, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args, cwd);
    return {p.code, p.out, p.error};
}
nlohmann::json json(const Run& r) {
    const auto d = nlohmann::json::parse(r.out);
    if (r.code)
        throw std::runtime_error(context + ": actual CLI failed: " + r.error);
    check(r.error.empty(), "successful Sound CLI has no stderr diagnostic");
    check(d.is_object(), "actual Sound CLI returns one valid JSON object");
    return d;
}
nlohmann::json success(const std::string& exe, const Path& cwd, const Path& input, const Path& output, const char* op,
                       const test_cli::Arguments& options = {}) {
    return json(run(exe, cwd, test_cli::Arguments{qpath(input), qpath(output), op} + options));
}
void state(const nlohmann::json& o, const char* op, bool changed, bool bound, bool modified) {
    check(o.at("operation").get<std::string>() == op && o.at("changed").is_boolean() &&
              o.at("changed").get<bool>() == changed && o.at("bound").is_boolean() &&
              o.at("bound").get<bool>() == bound && o.at("modified_before_save").is_boolean() &&
              o.at("modified_before_save").get<bool>() == modified && o.at("history_added").get<int>() == 0,
          "public JSON reports binding mutation, nonhistory dirty state and zero added history");
}
void metadata(const nlohmann::json& o, const Path& audio, const Media& m) {
    check(o.at("audio_file").get<std::string>() == qpath(std::filesystem::canonical(audio)),
          "JSON reports physically bound absolute path with proper escaping");
    check(o.at("format").get<std::string>() == m.format && o.at("channels").get<int>() == m.channels &&
              o.at("bits_per_sample").get<int>() == m.bits && o.at("sample_rate").get<double>() == 600 &&
              o.at("sample_frames").get<double>() == 4 && o.at("data_offset").get<double>() == m.offset &&
              o.at("data_bytes").get<double>() == m.data,
          "real metadata matches independent media bytes, not Score frame or layer dimensions");
    check(std::abs(o.at("duration_seconds").get<double>() - 1.0 / 150) < 1e-15,
          "metadata serializes its complete binary64 frames/rate duration");
}
void unbound(const nlohmann::json& o) {
    for (const char* key : {"audio_file", "format", "channels", "bits_per_sample", "sample_rate", "duration_seconds",
                            "sample_frames", "data_offset", "data_bytes", "sample"})
        check(o.at(key).is_null(), "unbound info uses explicit null metadata/sample fields");
}
void no_tick(const nlohmann::json& o) {
    check(o.at("tick600").is_null() && o.at("sample").is_null(), "no requested tick yields no streamed sample");
}
void reject(const Run& r) {
    check(r.code != 0 && !r.error.empty(), "invalid Sound request fails with a diagnostic");
}
#ifndef _WIN32
struct Permissions {
    Path path;
    mode_t original{};
    explicit Permissions(Path p) : path(std::move(p)) {
        struct stat s{};
        if (::stat(path.c_str(), &s))
            throw std::runtime_error("stat permission fixture");
        original = mode_t(s.st_mode & 07777);
        if (::chmod(path.c_str(), 0555))
            throw std::runtime_error("chmod permission fixture");
    }
    ~Permissions() { ::chmod(path.c_str(), original); }
};
#else
struct LockedFile {
    HANDLE handle;
    explicit LockedFile(const Path& path)
        : handle(::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr)) {
        if (handle == INVALID_HANDLE_VALUE)
            throw std::system_error(int(::GetLastError()), std::system_category(), "Lock Sound CLI fixture");
    }
    ~LockedFile() { ::CloseHandle(handle); }
};
#endif
}  // namespace
int main(int argc, char** argv) {
    try {
        context = "setup";
        check(argc == 2, "driver receives actual production executable path");
        const auto exe = qpath(std::filesystem::absolute(native(test_cli::executable(argv[1]))));
        test_cli::TemporaryDirectory temp;
        const auto base = std::filesystem::canonical(native(temp.path()));
        const auto p = [&](std::string_view name) { return base / Path(name); };
        const auto original = sxf();
        const auto parsed = decode_score(original);
        check(parsed.general.frame_count == 6 && parsed.general.layer_count == 2 && parsed.sound_reference.empty() &&
                  parsed.sound_suffix == hex("e6e7") && parsed.objects.size() == 57,
              "independently framed rich SXF fixture transports opaque objects and raw suffixes");
        for (const auto& m : media) {
            context = std::string("native media ") + m.name;
            const auto folder = p(std::string("media-") + m.name), audio = folder / m.name,
                       input = folder / "input.sxf", output = folder / "bound.sxf";
            put(audio, m.bytes);
            put(input, original);
            check(m.bytes.size() == std::size_t(m.offset + m.data),
                  "independent complete media literal contains all declared sample bytes");
            auto o = success(exe, base, input, output, "score-sound-bind",
                             {"--sound", qpath(audio), "--sound-mode", "reference"});
            state(o, "score-sound-bind", true, true, true);
            metadata(o, audio, m);
            no_tick(o);
            check(
                read_file(output) == sxf(text(m.name), 1) && read_file(input) == original &&
                    read_file(audio) == m.bytes,
                "bind updates only Sound visibility and FF06 while preserving every native section/suffix and original file");
            for (std::uint32_t tick = 0; tick < 4; ++tick) {
                context = std::string(m.name) + " tick=" + std::to_string(tick);
                const auto before = snapshot(folder);
                o = success(exe, base, output, "-", "score-sound-info", {"--sound-tick600", test_cli::number(tick)});
                state(o, "score-sound-info", false, true, false);
                metadata(o, audio, m);
                const auto sample = o.at("sample");
                check(o.at("tick600").is_number() && o.at("tick600").get<double>() == tick &&
                          sample.at("left").get<int>() == m.samples[tick].first &&
                          sample.at("right").get<int>() == m.samples[tick].second,
                      "streamed one-frame waveform equals independent complete channel oracle");
                check(snapshot(folder) == before && !std::filesystem::exists(base / "-"),
                      "Sound info and waveform sampling do not publish files or mutate inputs");
            }
            for (const auto& tick : {std::string("4"), std::string("4294967295")}) {
                o = success(exe, base, output, "-", "score-sound-info", {"--sound-tick600", tick});
                state(o, "score-sound-info", false, true, false);
                check(o.at("tick600").get<double>() == std::stod(tick) && o.at("sample").is_null(),
                      "out-of-cached-data or far unsigned tick returns null without native wrapped offset reads");
            }
            o = success(exe, base, output, "-", "score-sound-info");
            state(o, "score-sound-info", false, true, false);
            metadata(o, audio, m);
            no_tick(o);
            const auto same = folder / "same.sxf";
            o = success(exe, base, output, same, "score-sound-bind", {"--sound", qpath(audio)});
            state(o, "score-sound-bind", false, true, false);
            check(read_file(same) == sxf(text(m.name), 1) && read_file(audio) == m.bytes,
                  "same physical picked audio is a no-op without a new dirty/history step");
            const auto cleared = folder / "cleared.sxf";
            o = success(exe, base, output, cleared, "score-sound-clear");
            state(o, "score-sound-clear", true, false, true);
            unbound(o);
            check(read_file(cleared) == sxf({}, 1) && read_file(audio) == m.bytes &&
                      read_file(output) == sxf(text(m.name), 1),
                  "reopened binding is unowned: default clear detaches while preserving audio and its prior Score");
        }
        context = "copy and cross-folder save";
        const auto external = p("external"), old = p("old"), new_folder = p("new");
        std::filesystem::create_directories(new_folder);
        const auto old_audio = old / "old.WAV", source = external / "new.WAV", input = old / "input.sxf",
                   output = new_folder / "copied.SXF";
        put(old_audio, media[0].bytes);
        put(source, media[1].bytes);
        const auto bound_original = sxf(text("old.WAV"));
        put(input, bound_original);
        auto o = success(exe, base, input, output, "score-sound-bind", {"--sound", qpath(source)});
        state(o, "score-sound-bind", true, true, true);
        metadata(o, old / "new.WAV", media[1]);
        check(
            read_file(old / "new.WAV") == media[1].bytes && read_file(source) == media[1].bytes &&
                read_file(old_audio) == media[0].bytes && read_file(input) == bound_original &&
                read_file(output) == sxf(text("..:old:new.WAV"), 1),
            "default copy publishes exact PCM bytes in INPUT Score folder; Save recomputes FF06 against NEW folder without deleting original/replaced unowned audio");
        auto info = success(exe, base, output, "-", "score-sound-info", {"--sound-tick600", "1"});
        state(info, "score-sound-info", false, true, false);
        metadata(info, old / "new.WAV", media[1]);
        check(info.at("sample").at("left").get<int>() == 127 && info.at("sample").at("right").get<int>() == 128,
              "reopened relative FF06 resolves to actual copied stereo sample bytes");
        const auto detached = new_folder / "detached.sxf";
        o = success(exe, base, output, detached, "score-sound-clear", {"--sound-delete-file", "0"});
        state(o, "score-sound-clear", true, false, true);
        check(read_file(detached) == sxf({}, 1) && read_file(old / "new.WAV") == media[1].bytes,
              "ownership is not serialized: a reopened copied file survives default safe detach");
        context = "reference cross-folder save";
        const auto reference_input = old / "reference-input.sxf", reference_output = new_folder / "reference.sxf";
        put(reference_input, original);
        o = success(exe, base, reference_input, reference_output, "score-sound-bind",
                    {"--sound", qpath(source), "--sound-mode", "reference"});
        state(o, "score-sound-bind", true, true, true);
        metadata(o, source, media[1]);
        check(read_file(reference_output) == sxf(text("..:external:new.WAV"), 1) &&
                  read_file(reference_input) == original && read_file(source) == media[1].bytes,
              "Reference uses original absolute asset and recomputes relative FF06 without copying or moving it");
        context = "literal quoted audio path";
#ifdef _WIN32
        const std::string quoted_name = "quoted 'tone' ; $(literal).WaV";
#else
        const std::string quoted_name = "quoted \"tone\" ; $(literal).WaV";
#endif
        const auto quoted_audio = external / quoted_name, quoted_input = old / "quoted-input.sxf",
                   quoted_output = old / "quoted-output.sxf";
        put(quoted_audio, media[0].bytes);
        put(quoted_input, original);
        o = success(exe, base, quoted_input, quoted_output, "score-sound-bind",
                    {"--sound", qpath(quoted_audio), "--sound-mode", "reference"});
        state(o, "score-sound-bind", true, true, true);
        metadata(o, quoted_audio, media[0]);
        check(read_file(quoted_output) == sxf(text("..:external:" + quoted_name), 1),
              "ASCII punctuation stays literal in argv, escaped JSON and native FF06 bytes");
        context = "child relative FF06";
        const auto child_input = old / "child-input.sxf", child_audio = old / "audio/tone.wav",
                   child_output = old / "child-output.sxf";
        put(child_audio, media[0].bytes);
        put(child_input, original);
        o = success(exe, base, child_input, child_output, "score-sound-bind",
                    {"--sound", qpath(child_audio), "--sound-mode", "reference"});
        metadata(o, child_audio, media[0]);
        check(read_file(child_output) == sxf(text("audio:tone.wav"), 1),
              "child path uses native colon separators without forced leading colon");
        context = "explicit validated sound deletion";
        const auto delete_folder = p("explicit-delete"), delete_audio = delete_folder / "tone.wav",
                   delete_input = delete_folder / "input.sxf", delete_output = delete_folder / "output.sxf";
        put(delete_audio, media[0].bytes);
        const auto delete_bytes = sxf(text("tone.wav"), 1);
        put(delete_input, delete_bytes);
        o = success(exe, base, delete_input, delete_output, "score-sound-clear", {"--sound-delete-file", "1"});
        state(o, "score-sound-clear", true, false, true);
        unbound(o);
        check(!std::filesystem::exists(delete_audio) && read_file(delete_input) == delete_bytes &&
                  read_file(delete_output) == sxf({}, 1),
              "explicit clear authorizes validated reopened audio unlink and clears only output FF06");
        for (const auto& ref : std::array<Bytes, 4>{Bytes{}, text("absent.wav"), text("bad.wav"), hex("3a81400d")}) {
            context = "unbound opaque reference";
            const auto folder = p("unbound-" + std::to_string(checks)), in = folder / "input.sxf",
                       out_folder = p("cleared-unbound-" + std::to_string(checks)), out = out_folder / "output.sxf";
            put(in, sxf(ref));
            put(folder / "bad.wav", hex("deadbeef"));
            std::filesystem::create_directories(out_folder);
            const auto before = snapshot(folder);
            o = success(exe, base, in, "-", "score-sound-info");
            state(o, "score-sound-info", false, false, false);
            unbound(o);
            no_tick(o);
            check(snapshot(folder) == before,
                  "passive missing/invalid/unsupported FF06 OPEN preserves opaque source bytes and assets");
            o = success(exe, base, in, out, "score-sound-clear");
            state(o, "score-sound-clear", !ref.empty(), false, !ref.empty());
            unbound(o);
            check(
                read_file(out) == sxf({}) && snapshot(folder) == before,
                "explicit clear removes only known dangling FF06, preserves suffix/other fields and invalid originals, and permits cross-folder save");
        }
        const auto protected_output = p("protected.sxf");
        const Bytes sentinel{0x70, 0, 0xff, 0x0d};
        put(protected_output, sentinel);
        const auto rejected = [&](const Path& in, const Path& out, const char* operation,
                                  const test_cli::Arguments& options) {
            const auto before_input = read_file(in);
            const auto physical_output = out.is_absolute() ? out : base / out;
            const bool existed = std::filesystem::exists(physical_output);
            const auto before_output = existed && std::filesystem::is_regular_file(physical_output)
                                           ? std::optional<Bytes>(read_file(physical_output))
                                           : std::nullopt;
            const auto r = run(exe, base, test_cli::Arguments{qpath(in), qpath(out), operation} + options);
            reject(r);
            check(read_file(in) == before_input, "failed command keeps every original Score byte");
            if (before_output)
                check(read_file(physical_output) == *before_output,
                      "failed command preserves previous regular destination bytes");
            else if (!existed)
                check(!std::filesystem::exists(physical_output),
                      "failed command cannot create a missing destination or literal dash file");
        };
        context = "copy collision preflight";
        const auto collision_source = external / "collision.wav", collision_target = old / "collision.wav";
        put(collision_source, media[0].bytes);
        put(collision_target, hex("aabbcc"));
        const auto before_old = snapshot(old);
        rejected(input, protected_output, "score-sound-bind", {"--sound", qpath(collision_source)});
        check(snapshot(old) == before_old && read_file(collision_source) == media[0].bytes &&
                  read_file(old_audio) == media[0].bytes,
              "unrelated destination collision cannot overwrite existing asset or delete prior binding");
        context = "failed audio admission protects originals";
        for (int kind = 0; kind < 9; ++kind) {
            auto bytes = media[0].bytes;
            const auto bad = external / ("bad-" + std::to_string(kind) + (kind == 8 ? ".mp3" : ".wav"));
            if (kind == 0)
                bytes = hex("deadbeef");
            if (kind == 1)
                bytes.pop_back();
            if (kind == 2)
                bytes[20] = 2;
            if (kind == 3)
                bytes[22] = 3;
            if (kind == 4)
                std::fill(bytes.begin() + 24, bytes.begin() + 28, 0);
            if (kind == 5)
                bytes[32] = 2;
            if (kind == 6)
                bytes[34] = 24;
            if (kind == 7)
                bytes.push_back(0);
            put(bad, bytes);
            const auto stable = snapshot(old);
            rejected(input, protected_output, "score-sound-bind", {"--sound", qpath(bad)});
            check(snapshot(old) == stable && read_file(bad) == bytes && read_file(old_audio) == media[0].bytes,
                  "bad header/profile/extension never deletes picked original or replaces old binding asset");
        }
        context = "positive tiny AIFF duration safety";
        auto tiny = media[3].bytes;
        const auto tiny_rate = hex("3bf98000000000000000");
        std::copy(tiny_rate.begin(), tiny_rate.end(), tiny.begin() + 28);
        const auto tiny_audio = external / "tiny.aiff";
        put(tiny_audio, tiny);
        rejected(input, protected_output, "score-sound-bind",
                 {"--sound", qpath(tiny_audio), "--sound-mode", "reference"});
        check(read_file(tiny_audio) == tiny && read_file(old_audio) == media[0].bytes,
              "positive rate with infinite frames/rate duration rejects without original sound deletion");
        context = "missing picked sound";
        rejected(input, protected_output, "score-sound-bind", {"--sound", qpath(external / "missing.wav")});
        check(read_file(old_audio) == media[0].bytes, "missing selected audio cannot remove prior sound");
        context = "explicit deletion invalid output preflight";
        const auto guarded_folder = p("delete-guard"), guarded_audio = guarded_folder / "tone.wav",
                   guarded_input = guarded_folder / "input.sxf", directory_output = guarded_folder / "directory.sxf";
        put(guarded_audio, media[0].bytes);
        put(guarded_input, sxf(text("tone.wav"), 1));
        std::filesystem::create_directories(directory_output);
        put(directory_output / "keep", sentinel);
        rejected(guarded_input, directory_output, "score-sound-clear", {"--sound-delete-file", "1"});
        check(read_file(guarded_audio) == media[0].bytes && read_file(directory_output / "keep") == sentinel,
              "obviously invalid output rejects before explicitly deleting audio");
#ifndef _WIN32
        if (::geteuid() != 0) {
            context = "failed save cleans only new owned copy";
            const auto folder = p("write-denied"), in = folder / "input.sxf", old_sound = folder / "old.wav",
                       selected = external / "cleanup.wav", destination = p("denied-output/output.sxf");
            put(old_sound, media[0].bytes);
            put(in, sxf(text("old.wav")));
            put(selected, media[2].bytes);
            put(destination, sentinel);
            const auto before = snapshot(folder);
            {
                Permissions permissions(destination.parent_path());
                rejected(in, destination, "score-sound-bind", {"--sound", qpath(selected)});
            }
            check(
                snapshot(folder) == before && !std::filesystem::exists(folder / "cleanup.wav") &&
                    read_file(selected) == media[2].bytes && read_file(old_sound) == media[0].bytes,
                "Score save I/O failure removes only its new owned copy and preserves original/replaced audio and old output");
            {
                Permissions permissions(destination.parent_path());
                rejected(in, destination, "score-sound-bind",
                         {"--sound", qpath(selected), "--sound-mode", "reference"});
            }
            check(snapshot(folder) == before && read_file(selected) == media[2].bytes,
                  "failed reference save does not unlink unowned selected audio");
            context = "failed copy staging protects source and old audio";
            const auto clean_output = p("copy-denied-output.sxf");
            put(clean_output, sentinel);
            {
                Permissions permissions(folder);
                rejected(in, clean_output, "score-sound-bind", {"--sound", qpath(selected)});
            }
            check(snapshot(folder) == before && read_file(selected) == media[2].bytes,
                  "copy staging denial preserves prior binding, input folder and picked original");
        }
#else
        {
            context = "Windows locked output rollback";
            const auto folder = p("locked-output"), in = folder / "input.sxf", selected = external / "cleanup.wav",
                       destination = p("locked-output-result/output.sxf");
            put(in, original);
            put(selected, media[2].bytes);
            put(destination, sentinel);
            const auto before = snapshot(folder);
            {
                LockedFile lock(destination);
                rejected(in, destination, "score-sound-bind", {"--sound", qpath(selected)});
                rejected(in, destination, "score-sound-bind",
                         {"--sound", qpath(selected), "--sound-mode", "reference"});
            }
            check(snapshot(folder) == before && read_file(selected) == media[2].bytes &&
                      !std::filesystem::exists(folder / "cleanup.wav"),
                  "Windows output sharing failure cleans owned copy and preserves reference source");
        }
        {
            context = "Windows locked bound file deletion";
            const auto folder = p("locked-delete"), audio = folder / "tone.wav", in = folder / "input.sxf",
                       out = folder / "output.sxf";
            put(audio, media[0].bytes);
            put(in, sxf(text("tone.wav"), 1));
            put(out, sentinel);
            const auto before = snapshot(folder);
            {
                LockedFile lock(audio);
                rejected(in, out, "score-sound-clear", {"--sound-delete-file", "1"});
            }
            check(snapshot(folder) == before,
                  "Windows denied explicit deletion preserves input audio and output bytes");
            o = success(exe, base, in, out, "score-sound-clear", {"--sound-delete-file", "1"});
            state(o, "score-sound-clear", true, false, true);
            check(!std::filesystem::exists(audio) && read_file(out) == sxf({}, 1),
                  "Windows explicit delete and SXF clear succeed after reader closes");
        }
#endif
        context = "raw unresolved cross-folder protection";
        const auto opaque_input = old / "opaque.sxf";
        put(opaque_input, sxf(text("missing.wav")));
        rejected(opaque_input, protected_output, "score-lane", {"--lane", "3", "--visible", "0"});
        context = "fractional classic AIFF metadata boundary";
        auto fractional = media[3].bytes;
        const auto rate = hex("40089620000000000000");
        std::copy(rate.begin(), rate.end(), fractional.begin() + 28);
        const auto fraction_folder = p("fractional"), fraction_audio = fraction_folder / "tone.aif",
                   fraction_input = fraction_folder / "input.sxf";
        put(fraction_audio, fractional);
        put(fraction_input, sxf(text("tone.aif")));
        o = success(exe, base, fraction_input, "-", "score-sound-info");
        state(o, "score-sound-info", false, true, false);
        check(o.at("sample_rate").get<double>() == 600.5 && o.at("data_offset").get<int>() == 54 &&
                  o.at("sample").is_null(),
              "classic AIFF metadata preserves80-bit fractional rate without claiming QuickTime rounding");
        o = success(exe, base, fraction_input, "-", "score-sound-info", {"--sound-tick600", "1"});
        check(o.at("sample").at("left").get<int>() == 255 && read_file(fraction_audio) == fractional,
              "fractional waveform follows native byte-rate truncation and preserves media bytes");
        context = "Sound CLI argument bounds and route admission";
        const std::vector<std::pair<const char*, test_cli::Arguments>> bad_options{
            {"score-sound-bind", {}},
            {"score-sound-bind", {"--sound"}},
            {"score-sound-bind", {"--sound", qpath(source), "--sound-mode"}},
            {"score-sound-bind", {"--sound", qpath(source), "--sound-mode", "invalid"}},
            {"score-sound-bind", {"--sound", qpath(source), "--sound", qpath(source)}},
            {"score-sound-bind", {"--sound", qpath(source), "--sound-tick600", "0"}},
            {"score-sound-bind", {"--sound", qpath(source), "--sound-delete-file", "1"}},
            {"score-sound-clear", {"--sound", qpath(source)}},
            {"score-sound-clear", {"--sound-mode", "reference"}},
            {"score-sound-clear", {"--sound-delete-file", "2"}},
            {"score-sound-clear", {"--sound-delete-file", "-1"}},
            {"score-sound-clear", {"--sound-delete-file"}},
            {"score-sound-clear", {"--sound-delete-file", "0", "--sound-delete-file", "1"}},
            {"score-sound-clear", {"--sound-delete-owned", "1"}},
            {"score-sound-clear", {"--layer", "0"}}};
        for (const auto& [op, options] : bad_options) {
            rejected(input, protected_output, op, options);
            check(read_file(source) == media[1].bytes && read_file(old_audio) == media[0].bytes,
                  "invalid editing option groups cannot modify selected or old audio");
        }
        for (const auto& options : std::vector<test_cli::Arguments>{{"--sound-tick600"},
                                                                    {"--sound-tick600", "-1"},
                                                                    {"--sound-tick600", "4294967296"},
                                                                    {"--sound-tick600", "nan"},
                                                                    {"--sound-tick600", "0", "--sound-tick600", "1"},
                                                                    {"--sound", qpath(source)},
                                                                    {"--sound-mode", "copy"},
                                                                    {"--sound-delete-file", "1"},
                                                                    {"--unknown"}}) {
            rejected(input, Path("-"), "score-sound-info", options);
            check(read_file(old_audio) == media[0].bytes, "invalid info arguments have no audio side effects");
        }
        rejected(input, protected_output, "score-sound-info", {});
        for (const auto& suffix : {"wrong.wav", "wrong.sxf.tmp", "wrong", "-"}) {
            const auto out = p(suffix);
            put(out, sentinel);
            rejected(input, out, "score-sound-bind", {"--sound", qpath(source), "--sound-mode", "reference"});
        }
        const auto missing_output = p("not-existing/output.sxf");
        rejected(input, missing_output, "score-sound-bind", {"--sound", qpath(source)});
        check(!std::filesystem::exists(missing_output) && read_file(source) == media[1].bytes,
              "missing output folder fails without audio copy or source removal");
        context = "malformed Score keeps destination and audio";
        for (int kind = 0; kind < 4; ++kind) {
            auto bytes = original;
            if (kind == 0)
                bytes = hex("deadbeef");
            if (kind == 1)
                bytes.resize(13);
            if (kind == 2)
                bytes.resize(bytes.size() - 3);
            if (kind == 3)
                bytes[4] = 2;
            const auto in = p("bad-score-" + std::to_string(kind) + ".sxf");
            put(in, bytes);
            rejected(in, protected_output, "score-sound-bind", {"--sound", qpath(source)});
            check(read_file(source) == media[1].bytes, "malformed Score rejects before picked audio side effects");
        }
        context = "production help";
        const auto help = run(exe, base, {"--help"});
        check(help.code == 0 && help.out.contains("score-sound-bind") && help.out.contains("score-sound-clear") &&
                  help.out.contains("score-sound-info") && help.out.contains("--sound-tick600") &&
                  help.out.contains("--sound-delete-file"),
              "actual production help documents the three supported Sound routes");
        context = "nonASCII ACP and actual offline playback";
        const auto acp = p("acp"), acp_input = acp / "input.sxf", acp_bound = acp / "bound.sxf",
                   acp_audio = acp / Path(u8"ソ.wav"), rendered = acp / "rendered.wav";
        put(acp_input, original);
        put(acp_audio, media[0].bytes);
        o = success(exe, base, acp_input, acp_bound, "score-sound-bind",
                    {"--sound", qpath(acp_audio), "--sound-mode", "reference", "--sound-code-page", "932"});
        check(o.at("bound").get<bool>() && decode_score(read_file(acp_bound)).sound_reference == hex("835c2e776176"),
              "production binding preserves CP932 backslash trail in FF06");
        o = success(exe, base, acp_bound, "-", "score-sound-info",
                    {"--sound-code-page", "932", "--sound-tick600", "1"});
        check(o.at("sample").at("left").get<int>() == 64, "production nonASCII reopen reads actual bound sample");
        const auto before_acp = read_file(acp_bound), before_audio = read_file(acp_audio);
        o = success(exe, base, acp_bound, rendered, "score-sound-play", {"--sound-code-page", "932"});
        check(o.at("enabled").get<bool>() && o.at("starts").get<int>() == 1 && o.at("pcm_bytes").get<int>() == 4 &&
                  read_file(rendered) == media[0].bytes,
              "production Play routes selected PCM into a byte-exact WAV without opening a device");
        check(read_file(acp_bound) == before_acp && read_file(acp_audio) == before_audio &&
                  o.at("history_added").get<int>() == 0,
              "production playback preserves Score and source media");
        o = success(exe, base, acp_bound, "-", "score-sound-play",
                    {"--sound-code-page", "932", "--sound-command", "41043", "--sound-command", "41042"});
        check(o.at("starts").get<int>() == 2 && o.at("stops").get<int>() == 2,
              "production Play/Stop commands share one process output");
        const auto disabled = acp / "disabled.wav";
        o = success(exe, base, acp_bound, disabled, "score-sound-play",
                    {"--sound-code-page", "932", "--sound-selection-mode", "16"});
        check(!o.at("enabled").get<bool>() && !std::filesystem::exists(disabled),
              "native disabled selection mode consumes without publishing output");
        o = success(exe, base, "-", "-", "score-sound-stop");
        check(!o.at("enabled").get<bool>() && o.at("starts").get<int>() == 0,
              "idle global Stop needs no Score binding");
        const auto fa_render = p("fractional/rendered.wav");
        o = success(exe, base, fraction_input, fa_render, "score-sound-play");
        const auto fm = read_score_sound_metadata(fa_render);
        check(fm.sample_rate == 48000 && fm.sample_frames == 319 && o.at("fixed_rate").get<int>() == 0x02588000,
              "fractional PCM is playable through explicit portable integer-rate WAV adaptation");
        rejected(acp_bound, acp_audio, "score-sound-play", {"--sound-code-page", "932"});
        rejected(acp_bound, rendered, "score-sound-play", {"--sound-code-page", "42"});
        rejected(acp_bound, rendered, "score-sound-play", {"--sound-device", "1", "--sound-code-page", "932"});
        std::cout << checks << " Score Sound process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Score Sound process CLI failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
