#include "retas/score_sound.hpp"
#include "retas/score.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F&& f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
Bytes hex(std::string_view s) {
    Bytes b;
    const auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t(digit(s[i]) * 16 + digit(s.at(i + 1))));
    return b;
}
void put(Bytes& b, std::size_t at, const Bytes& value) {
    std::copy(value.begin(), value.end(), b.begin() + std::ptrdiff_t(at));
}
// Source-derived independent RIFF literals. No production decoder/encoder
// generated these metadata/sample bytes. AIFF is independently struct-packed
// against Apple's classic AIFF1.3 COMM/SSND grammar (not QuickTime output).
const auto mono =
    hex("524946462800000057415645666d742010000000010001005802000058020000010008006461746104000000004080ff");
const auto stereo = hex(
    "524946463400000057415645666d7420100000000100020058020000600900000400100064617461100000000080ff7ffffe01ffffff000000010101");
const auto junk = hex(
    "5249464632000000574156454a554e4b020000000102666d742010000000010001005802000058020000010008006461746104000000004080ff");
const auto aiff = hex(
    "464f524d0000003241494646434f4d4d0000001200010000000400084008960000000000000053534e440000000c0000000000000000004080ff");
struct Temp {
    std::filesystem::path path;
    Temp() {
        static std::atomic<unsigned> sequence{};
        const auto base = std::filesystem::temp_directory_path();
        for (unsigned i = 0; i < 100; ++i) {
            path = base /
                   ("paintman-sound-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                    "-" + std::to_string(sequence++));
            if (std::filesystem::create_directory(path))
                return;
        }
        throw std::runtime_error("Cannot make sound test folder");
    }
    ~Temp() {
        std::error_code e;
        std::filesystem::remove_all(path, e);
    }
};
void write(const std::filesystem::path& p, const Bytes& bytes) {
    std::ofstream file(p, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!file)
        throw std::runtime_error("Cannot write sound fixture");
}
Bytes read(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f)
        throw std::runtime_error("Cannot read sound test file");
    Bytes b(std::size_t(f.tellg()));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size())))
        throw std::runtime_error("Cannot finish sound test read");
    return b;
}
retas::ScoreDocument fresh(const std::filesystem::path& p) {
    retas::ScoreGeneral g;
    g.frame_count = 4;
    g.layer_count = 1;
    g.fps = 24;
    g.settings.resize(6);
    g.visibility.resize(7);
    auto d = retas::ScoreDocument::create(g);
    d.save(p);
    return d;
}
std::size_t staged_files(const std::filesystem::path& folder) {
    std::size_t count{};
    for (const auto& e : std::filesystem::directory_iterator(folder))
        if (e.path().filename().string().starts_with(".paintman-sound-"))
            ++count;
    return count;
}
}  // namespace
int main() {
    try {
        using namespace retas;
        const auto m = inspect_score_sound(mono, ScoreSoundFormat::Wave),
                   s = inspect_score_sound(stereo, ScoreSoundFormat::Wave),
                   j = inspect_score_sound(junk, ScoreSoundFormat::Wave),
                   a = inspect_score_sound(aiff, ScoreSoundFormat::Aiff);
        check(m.channels == 1 && m.bits_per_sample == 8 && m.sample_rate == 600 && m.sample_frames == 4 &&
                  m.data_offset == 44 && m.data_bytes == 4 && m.duration_seconds == 1.0 / 150,
              "literal mono8 metadata independent channel/rate/frame/offset/duration");
        check(s.channels == 2 && s.bits_per_sample == 16 && s.sample_rate == 600 && s.sample_frames == 4 &&
                  s.data_offset == 44 && s.data_bytes == 16 && s.duration_seconds == 1.0 / 150,
              "literal stereo16 metadata");
        check(j.channels == 1 && j.sample_frames == 4 && j.data_offset == 54 && j.data_bytes == 4,
              "even unknown JUNK preserved in file and safely skipped in metadata");
        check(a.channels == 1 && a.bits_per_sample == 8 && a.sample_rate == 600 && a.sample_frames == 4 &&
                  a.data_offset == 54 && a.data_bytes == 4 &&
                  a.aiff_rate == std::array<std::uint8_t, 10>{0x40, 8, 0x96, 0, 0, 0, 0, 0, 0, 0},
              "classicAIFF COMM80rate and SSND metadata literal");
        for (auto fixture : {mono, stereo, junk, aiff})
            for (std::size_t n = 0; n < fixture.size(); ++n)
                rejects(
                    [&] {
                        (void)inspect_score_sound(std::span(fixture).first(n),
                                                  fixture == aiff ? ScoreSoundFormat::Aiff : ScoreSoundFormat::Wave);
                    },
                    "every literal sound truncation rejects");
        auto odd = junk;
        put(odd, 4, hex("32000000"));
        put(odd, 16, hex("01000000"));
        odd[21] = 0;
        check(inspect_score_sound(odd, ScoreSoundFormat::Wave).data_offset == 54,
              "odd RIFF JUNK with explicit pad uses standard container boundary");
        auto reordered = aiff;
        reordered.erase(reordered.begin() + 12, reordered.begin() + 38);
        reordered.insert(reordered.end(), aiff.begin() + 12, aiff.begin() + 38);
        check(inspect_score_sound(reordered, ScoreSoundFormat::Aiff).sample_frames == 4 &&
                  inspect_score_sound(reordered, ScoreSoundFormat::Aiff).data_offset == 28,
              "AIFF localchunks may precede COMM without losing SSND offset");
        auto offset = aiff;
        offset.insert(offset.begin() + 54, {0x11, 0x22});
        put(offset, 4, hex("00000034"));
        put(offset, 42, hex("0000000e"));
        put(offset, 46, hex("00000002"));
        check(inspect_score_sound(offset, ScoreSoundFormat::Aiff).data_offset == 56 &&
                  inspect_score_sound(offset, ScoreSoundFormat::Aiff).data_bytes == 4,
              "AIFF SSND nonzero offset skips prefix before PCM without decoding");
        auto fractional = aiff;
        put(fractional, 28, hex("40089620000000000000"));
        check(inspect_score_sound(fractional, ScoreSoundFormat::Aiff).sample_rate == 600.5,
              "AIFF rate stored and interpreted without claiming QuickTime fixed rounding");
        auto tiny = aiff;
        put(tiny, 28, hex("3bcd8000000000000000"));
        rejects([&] { (void)inspect_score_sound(tiny, ScoreSoundFormat::Aiff); },
                "positive binary64subnormal AIFF rate with4frames rejects infinite derivedduration");
        put(tiny, 28, hex("3c178000000000000000"));
        const auto finite_tiny = inspect_score_sound(tiny, ScoreSoundFormat::Aiff);
        check(finite_tiny.sample_rate == std::ldexp(1.0, -1000) &&
                  finite_tiny.duration_seconds == std::ldexp(4.0, 1000),
              "AIFF metadata accepts positive subunitrate when derivedduration remains finite");
        for (int invalid = 0; invalid < 13; ++invalid) {
            auto bad = mono;
            switch (invalid) {
            case 0:
                bad[0] = 0;
                break;
            case 1:
                bad[8] = 0;
                break;
            case 2:
                put(bad, 20, hex("0200"));
                break;
            case 3:
                put(bad, 22, hex("0300"));
                break;
            case 4:
                put(bad, 24, hex("00000000"));
                break;
            case 5:
                put(bad, 24, hex("00000100"));
                break;
            case 6:
                put(bad, 28, hex("01000000"));
                break;
            case 7:
                put(bad, 32, hex("0200"));
                break;
            case 8:
                put(bad, 34, hex("1800"));
                break;
            case 9:
                put(bad, 16, hex("0f000000"));
                break;
            case 10:
                put(bad, 40, hex("ffffffff"));
                break;
            case 11:
                bad.push_back(0);
                break;
            case 12:
                bad.erase(bad.begin() + 44);
                break;
            }
            rejects([&] { (void)inspect_score_sound(bad, ScoreSoundFormat::Wave); },
                    "modernWAV PCM/fullcontainer/rate/alignment/sample-profile invalid input rejects");
        }
        for (int invalid = 0; invalid < 9; ++invalid) {
            auto bad = aiff;
            switch (invalid) {
            case 0:
                put(bad, 8, hex("41494643"));
                break;
            case 1:
                put(bad, 20, hex("0000"));
                break;
            case 2:
                put(bad, 26, hex("0018"));
                break;
            case 3:
                put(bad, 28, hex("c0089600000000000000"));
                break;
            case 4:
                put(bad, 28, hex("7fff8000000000000000"));
                break;
            case 5:
                put(bad, 28, hex("40080000000000000000"));
                break;
            case 6:
                put(bad, 50, hex("00000001"));
                break;
            case 7:
                put(bad, 46, hex("00000005"));
                break;
            case 8:
                put(bad, 22, hex("00000005"));
                break;
            }
            rejects([&] { (void)inspect_score_sound(bad, ScoreSoundFormat::Aiff); },
                    "modernclassicAIFF rate/block/offset/frame-profile invalid input rejects");
        }
        auto duplicate = mono;
        duplicate.insert(duplicate.end(), mono.begin() + 12, mono.begin() + 36);
        put(duplicate, 4, hex("40000000"));
        rejects([&] { (void)inspect_score_sound(duplicate, ScoreSoundFormat::Wave); },
                "duplicateWAVfmt rejects ambiguous metadata");
        duplicate = aiff;
        duplicate.insert(duplicate.end(), aiff.begin() + 12, aiff.begin() + 38);
        put(duplicate, 4, hex("0000004c"));
        rejects([&] { (void)inspect_score_sound(duplicate, ScoreSoundFormat::Aiff); },
                "duplicateAIFFCOMM rejects ambiguous metadata");
        auto many = mono;
        many.resize(12);
        for (std::size_t i = 0; i <= 100000; ++i)
            many.insert(many.end(), {'J', 'U', 'N', 'K', 0, 0, 0, 0});
        const auto n = std::uint32_t(many.size() - 8);
        put(many, 4, Bytes{std::uint8_t(n), std::uint8_t(n >> 8), std::uint8_t(n >> 16), std::uint8_t(n >> 24)});
        rejects([&] { (void)inspect_score_sound(many, ScoreSoundFormat::Wave); },
                "missing format and data chunks reject after scanning metadata");
        Temp temp;
        std::filesystem::create_directories(temp.path / "old/audio");
        std::filesystem::create_directory(temp.path / "new");
        const auto tone = temp.path / "old/tone.WAV", ai = temp.path / "old/tone.AIFF",
                   score = temp.path / "old/input.sxf";
        write(tone, mono);
        write(ai, aiff);
        check(read_score_sound_metadata(tone) == m && read_score_sound_metadata(ai) == a,
              "extension routing accepts nativeASCIIcase-insensitive WAV/AIFF while streaming exact metadata");
        write(temp.path / "unknown.mp3", mono);
        rejects([&] { (void)read_score_sound_metadata(temp.path / "unknown.mp3"); },
                "unsupported extension never masquerades as native accepted sound");
        write(temp.path / "bad.wav", hex("deadbeef"));
        rejects([&] { (void)read_score_sound_metadata(temp.path / "bad.wav"); },
                "actual invalid disk sound rejects without deleting its bytes");
        check(std::filesystem::exists(temp.path / "bad.wav"), "failed metadata inspection does not remove original");
        check(score_sound_relative_reference(score, tone) == ascii("tone.WAV"), "nativeFF06 samefolder barefilename");
        check(score_sound_relative_reference(temp.path / "new/output.sxf", tone) == ascii("..:old:tone.WAV"),
              "nativeFF06 sibling parentrelativecolon path");
        check(score_sound_relative_reference(score, temp.path / "old/audio/tone.wav") == ascii("audio:tone.wav"),
              "nativeFF06 childcolon path without forced leadingcolon");
        check(resolve_score_sound_reference(ascii("..:old:tone.WAV"), temp.path / "new/output.sxf") ==
                  std::filesystem::canonical(tone),
              "relative reference resolves physically to boundaudio");
        std::error_code symlink_error;
        std::filesystem::create_directory_symlink(temp.path / "old", temp.path / "alias", symlink_error);
#ifdef _WIN32
        if (symlink_error == std::errc::function_not_supported || symlink_error.value() == ERROR_CALL_NOT_IMPLEMENTED)
            std::cout << "SKIP: this Windows runtime does not implement directory symlink creation\n";
        else if (symlink_error == std::errc::permission_denied || symlink_error.value() == ERROR_PRIVILEGE_NOT_HELD)
            std::cout << "SKIP: directory symlink fixture requires Windows Developer Mode or privilege\n";
        else
#endif
        {
            if (symlink_error)
                throw std::system_error(symlink_error, "Create sound directory symlink fixture");
            check(score_sound_relative_reference(temp.path / "alias/../old/x.sxf", tone) == ascii("tone.WAV"),
                  "physicalsymlink parent resolved before dotdot comparison");
        }
        for (auto raw : {ascii(":audio:x"), ascii("C::audio:tone.wav"), ascii("a::b"), hex("81ff"), hex("610062"),
                         ascii("a\rb"), ascii("a/b")})
            rejects([&] { (void)resolve_score_sound_reference(raw, score); },
                    "unsafe/ambiguousforeignpath profile failsclosed");
        // RCSound valid-offset waveform oracles are literal source assertions.
        for (std::uint32_t tick = 0; tick < 4; ++tick) {
            const std::array<std::uint8_t, 4> left{0, 64, 128, 255};
            check(sample_score_sound(tone, tick) == ScoreSoundSample{left[tick], 128},
                  "native mono8 waveform ticks600/rightneutral literal");
        }
        const auto st = temp.path / "stereo.wav";
        write(st, stereo);
        const std::array<ScoreSoundSample, 4> expected{{{0, 255}, {127, 128}, {128, 128}, {129, 129}}};
        for (std::uint32_t tick = 0; tick < 4; ++tick)
            check(sample_score_sound(st, tick) == expected[tick],
                  "native stereo16 signeddivisiontowardzero waveform literals");
        check(!sample_score_sound(tone, 4) && !sample_score_sound(st, UINT32_MAX),
              "modern waveform outofdata/hugetick rejects unsafe nativeoffset reads");
        auto mono16 = mono;
        mono16.resize(44);
        put(mono16, 4, hex("32000000"));
        put(mono16, 28, hex("b0040000"));
        put(mono16, 32, hex("0200"));
        put(mono16, 34, hex("1000"));
        put(mono16, 40, hex("0e000000"));
        const auto signed_samples = hex("0080fffe01ffffff00000001ff7f");
        mono16.insert(mono16.end(), signed_samples.begin(), signed_samples.end());
        write(st, mono16);
        const std::array<std::uint8_t, 7> q16{0, 127, 128, 128, 128, 129, 255};
        for (std::uint32_t tick = 0; tick < q16.size(); ++tick)
            check(sample_score_sound(st, tick) == ScoreSoundSample{q16[tick], 128},
                  "native q16 negative sub256 division truncates towardzero rather than arithmeticshift");
        auto ai8 = aiff;
        put(ai8, 54, hex("007f80ff"));
        write(ai, ai8);
        const std::array<std::uint8_t, 4> ai_left{128, 255, 1, 128};
        for (std::uint32_t tick = 0; tick < 4; ++tick)
            check(sample_score_sound(ai, tick) == ScoreSoundSample{ai_left[tick], 128},
                  "AIFF8 historical subtract255 is preserved instead of conventional signedbyte math");
        auto ai16 = aiff;
        ai16.resize(62);
        put(ai16, 4, hex("00000036"));
        put(ai16, 26, hex("0010"));
        put(ai16, 42, hex("00000010"));
        put(ai16, 54, hex("8000feffff010100"));
        write(ai, ai16);
        const std::array<std::uint8_t, 4> ai16_left{0, 127, 128, 129};
        for (std::uint32_t tick = 0; tick < 4; ++tick)
            check(sample_score_sound(ai, tick) == ScoreSoundSample{ai16_left[tick], 128},
                  "AIFF16 BE sample bytes use native truncating waveform quantization");
        write(ai, fractional);
        check(sample_score_sound(ai, 0) == ScoreSoundSample{128, 128},
              "fractionalAIFF waveform uses explicit portable Fixed quantization and native byte-rate ordering");
        ScoreSoundBinding cache{tone, m, false};
        auto changed = mono;
        changed[44] = 77;
        write(tone, changed);
        check(sample_score_sound(cache, 0) == ScoreSoundSample{77, 128},
              "cached binding reads current audio bytes without immutable PCM cache");
        write(tone, mono);
        auto short_file = mono;
        short_file.resize(44);
        write(tone, short_file);
        check(!sample_score_sound(cache, 0),
              "cached metadata cannot read a full sample after physical file truncation");
        write(tone, mono);
        // Metadata routing's uppercase filename must not shadow the later copy
        // target on the usual case-insensitive macOS filesystem.
        std::filesystem::remove(tone);
        std::filesystem::create_directory(temp.path / "media");
        std::filesystem::create_directory(temp.path / "media2");
        write(temp.path / "media/tone.wav", mono);
        write(temp.path / "media2/tone.wav", stereo);
        write(temp.path / "media/next.wav", stereo);
        {
            auto d = fresh(temp.path / "old/bind.sxf");
            const auto original = d.data();
            check(d.bind_sound(temp.path / "media/tone.wav"), "external sound copied into actual saved Scorefolder");
            check(d.sound_binding() && d.sound_binding()->owned_copy &&
                      d.sound_binding()->path == std::filesystem::canonical(temp.path / "old/tone.wav") &&
                      d.sound_binding()->metadata == m,
                  "successful owned copy binds freshly validated metadata/physicalpath");
            check(read(temp.path / "old/tone.wav") == mono && read(temp.path / "media/tone.wav") == mono,
                  "binding publishes byteexact copied audio and preserves selected original");
            check(d.data().sound_reference == ascii("tone.wav") && d.data().general.visibility[3] == 1 &&
                      d.modified() && !d.can_undo() && !d.can_redo(),
                  "binding reveals nativeSoundlane and dirty without Score do-item");
            const auto generation = d.state_generation();
            check(!d.bind_sound(temp.path / "old/tone.wav") && d.state_generation() == generation,
                  "same bound sound acceptance is native noop even if called via copy mode");
            d.save(temp.path / "new/moved.sxf");
            check(d.data().sound_reference == ascii("..:old:tone.wav") && !d.modified() &&
                      read(temp.path / "old/tone.wav") == mono && !std::filesystem::exists(temp.path / "new/tone.wav"),
                  "crossfolder save recomputes FF06 while keeping audio location/cache");
            const auto reopened = ScoreDocument::open(temp.path / "new/moved.sxf");
            check(reopened.sound_binding() && !reopened.sound_binding()->owned_copy &&
                      reopened.sound_binding()->metadata == m &&
                      reopened.data().sound_reference == ascii("..:old:tone.wav"),
                  "native colon FF06 actual save/reopen resolves an unowned live binding");
            auto baseline = d.data();
            baseline.sound_reference.clear();
            baseline.general.visibility = original.general.visibility;
            check(baseline == original,
                  "sound binding/save preserve unrelated Score banks/metadata/objects/voice/rawtails");
            check(d.remove_sound() && d.data().sound_reference.empty() && !d.sound_binding() &&
                      !std::filesystem::exists(temp.path / "old/tone.wav") &&
                      std::filesystem::exists(temp.path / "media/tone.wav"),
                  "safe remove deletes only this operation's owned copied file");
            check(d.modified() && !d.can_undo() && !d.can_redo() && d.data().general.visibility[3] == 1 &&
                      !d.remove_sound(),
                  "sound removal remains dirty noUndo and does not hide lane; repeatclear noop");
        }
        {
            auto d = fresh(temp.path / "old/reference.sxf");
            check(d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::Reference),
                  "explicitReference binds original without a copy");
            const auto path = d.sound_binding()->path;
            d.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("1"));
            d.save(temp.path / "old/reference.sxf");
            d.undo();
            check(d.can_redo(), "exposure Undo supplies preexisting redo before nonhistory sound operation");
            check(d.bind_sound(temp.path / "media/next.wav", ScoreSoundBindMode::Reference) && d.can_redo(),
                  "sound add preserves unrelated redo history");
            const auto reference = d.data().sound_reference;
            d.redo();
            d.undo();
            check(d.data().sound_reference == reference && d.sound_binding()->metadata == s && d.modified(),
                  "wholeScoreSnapshot Undo/Redo preserve current sound/cache and independentdirty");
            d.save(temp.path / "old/reference.sxf");
            check(!d.modified(), "successful save clears independent sounddirty");
            check(d.remove_sound() && std::filesystem::exists(path) &&
                      std::filesystem::exists(temp.path / "media/next.wav"),
                  "safe clear preserves referenced original files");
            d.redo();
            check(!d.sound_binding() && d.data().sound_reference.empty() && d.modified(),
                  "oldSnapshot replay cannot resurrect cleared soundbinding/reference or clear sounddirty");
        }
        {
            auto d = fresh(temp.path / "old/errors.sxf");
            write(temp.path / "old/tone.wav", stereo);
            const auto before = d.data();
            const auto generation = d.state_generation();
            rejects([&] { d.bind_sound(temp.path / "media/tone.wav"); },
                    "unrelated destination collision rejects copied binding");
            check(d.data() == before && !d.modified() && !d.sound_binding() && d.state_generation() == generation &&
                      read(temp.path / "old/tone.wav") == stereo && read(temp.path / "media/tone.wav") == mono,
                  "copycollision failure is atomic and never removes either existing file");
            std::filesystem::remove(temp.path / "old/tone.wav");
            for (unsigned stage = 1; stage <= 2; ++stage) {
                unsigned calls{};
                rejects(
                    [&] {
                        d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::CopyIntoScoreFolder,
                                     [&] { return ++calls == stage; });
                    },
                    "binding cancellation before/after temporarycopy rejects");
                check(d.data() == before && d.state_generation() == generation && !d.modified() &&
                          !std::filesystem::exists(temp.path / "old/tone.wav") && staged_files(temp.path / "old") == 0,
                      "cancel cleanup affects only operationowned stagedcopy and publishes no Scorestate");
            }
            rejects([&] { d.bind_sound(temp.path / "bad.wav"); },
                    "invalid source metadata fails before destructivecopy/binding");
            check(read(temp.path / "bad.wav") == hex("deadbeef") && d.data() == before,
                  "failed soundbinding never deletes selected invalidoriginal");
            rejects(
                [&] {
                    d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::CopyIntoScoreFolder, [&] {
                        d.set_direction(ascii("reentrant"), 0);
                        return false;
                    });
                },
                "cancelcallback cannot reenter a live soundtransaction");
            check(d.data() == before && d.state_generation() == generation,
                  "reentrant failure keeps binding/candidate/history unchanged");
            check(d.bind_sound(temp.path / "media/tone.wav"), "copy succeeds after previous failures");
            check(d.bind_sound(temp.path / "media2/tone.wav") && read(temp.path / "old/tone.wav") == stereo &&
                      read(temp.path / "media/tone.wav") == mono,
                  "owned samefilename replacement publishes validated newcopy without deleting externaloriginal");
            check(d.bind_sound(temp.path / "media/next.wav") && !std::filesystem::exists(temp.path / "old/tone.wav") &&
                      read(temp.path / "old/next.wav") == stereo,
                  "successful replacement removes only previous ownedcopy");
            auto copied = d;
            auto moved = std::move(copied);
            check(moved.sound_binding() == d.sound_binding() && moved.modified() == d.modified(),
                  "copy/move preserve live binding cache and sounddirty");
            auto assigned = fresh(temp.path / "old/assigned.sxf");
            const auto assigned_gen = assigned.state_generation();
            assigned = d;
            check(assigned.sound_binding() == d.sound_binding() && assigned.state_generation() > assigned_gen &&
                      assigned.modified(),
                  "assignment preserves soundbinding while advancing destinationgeneration");
            write(temp.path / "old/replacement.wav", mono);
            std::filesystem::rename(temp.path / "old/replacement.wav", temp.path / "old/next.wav");
            const auto old = d.data();
            const auto oldgen = d.state_generation();
            rejects([&] { d.remove_sound(); },
                    "identity mismatch refuses deletion of independently replaced ownedpathname");
            check(d.data() == old && d.state_generation() == oldgen && d.sound_binding() &&
                      read(temp.path / "old/next.wav") == mono,
                  "failed strict delete preserves binding and foreignreplacement bytes");
            check(d.remove_sound(false) && std::filesystem::exists(temp.path / "old/next.wav"),
                  "explicit detachonly can clear replaced binding without deleting foreignfile");
        }
        {
            auto d = fresh(temp.path / "old/open.sxf");
            d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::Reference);
            d.save(temp.path / "old/open.sxf");
            auto reopened = ScoreDocument::open(temp.path / "old/open.sxf");
            check(reopened.remove_sound() && std::filesystem::exists(temp.path / "media/tone.wav"),
                  "default clear on reopened sound does not own originalaudio");
            reopened = ScoreDocument::open(temp.path / "old/open.sxf");
            check(reopened.remove_sound(ScoreSoundRemoveMode::DeleteBoundFile) &&
                      !std::filesystem::exists(temp.path / "media/tone.wav") && reopened.modified() &&
                      !reopened.can_undo(),
                  "explicit DeleteBoundFile implements real validated originalfile deletion with noUndo");
            write(temp.path / "media/tone.wav", mono);
            auto raw = d.data();
            raw.sound_reference = ascii("missing.wav");
            raw.sound_suffix = hex("cafe");
            write(temp.path / "old/missing.sxf", encode_score(raw));
            auto missing = ScoreDocument::open(temp.path / "old/missing.sxf");
            check(!missing.sound_binding() && !missing.modified() && missing.data() == raw,
                  "missing soundFF06 OPEN remains successful clean rawopaque/no-livebinding");
            rejects([&] { missing.save(temp.path / "new/missing.sxf"); },
                    "unresolved opaque FF06 cannot be safely relocated across folders");
            missing.save(temp.path / "old/missing2.sxf");
            check(decode_score(read(temp.path / "old/missing2.sxf")) == raw,
                  "samefolder opaque unresolvedFF06 andsuffix save byteexact");
            missing.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("99"));
            const auto missing_generation = missing.state_generation();
            check(missing.remove_sound(false) && missing.data().sound_reference.empty() &&
                      missing.data().sound_suffix == hex("cafe") && missing.modified() &&
                      missing.state_generation() == missing_generation + 1,
                  "explicit detach clears danglingFF06 with independentdirty/generation and retainedsuffix");
            const auto cleared_generation = missing.state_generation();
            check(!missing.remove_sound() && !missing.remove_sound(ScoreSoundRemoveMode::DeleteBoundFile) &&
                      missing.state_generation() == cleared_generation,
                  "repeated empty/unboundclear is noop for both removal APIs");
            missing.undo();
            check(missing.data().sound_reference.empty() && missing.data().sound_suffix == hex("cafe") &&
                      !missing.can_undo() && missing.modified(),
                  "wholeSnapshotUndo preserves current explicitdanglingclear without adding soundhistory");
            missing.save(temp.path / "new/cleared.sxf");
            auto cleared = ScoreDocument::open(temp.path / "new/cleared.sxf");
            check(!cleared.sound_binding() && cleared.data().sound_reference.empty() &&
                      cleared.data().sound_suffix == hex("cafe") && !cleared.modified(),
                  "explicitcleared danglingFF06 may relocate/save/reopen clean with preservedextension");
            raw.sound_reference = ascii("bad.wav");
            write(temp.path / "old/bad.wav", hex("deadbeef"));
            write(temp.path / "old/invalid.sxf", encode_score(raw));
            auto invalid = ScoreDocument::open(temp.path / "old/invalid.sxf");
            check(!invalid.sound_binding() && invalid.data() == raw && !invalid.modified(),
                  "invalid actual audio metadata ignored onScoreOPEN whileopaqueFF06 preserved");
            check(invalid.remove_sound(ScoreSoundRemoveMode::DeleteBoundFile) && invalid.modified() &&
                      !invalid.can_undo() && read(temp.path / "old/bad.wav") == hex("deadbeef") &&
                      invalid.data().sound_suffix == hex("cafe"),
                  "explicitdelete mode clears invalidunboundFF06 without touching unvalidatedoriginal");
            invalid.save(temp.path / "new/invalid-cleared.sxf");
            check(ScoreDocument::open(temp.path / "new/invalid-cleared.sxf").data().sound_reference.empty(),
                  "cleared invalidrecord can also relocate and reopen");
            raw.sound_reference = ascii(":audio:x");
            write(temp.path / "old/foreign.sxf", encode_score(raw));
            auto foreign = ScoreDocument::open(temp.path / "old/foreign.sxf");
            check(!foreign.sound_binding(), "unsupported foreignnativepath profile doesnot breakScoreOPEN");
            check(foreign.remove_sound() && foreign.data().sound_reference.empty() && foreign.modified() &&
                      !foreign.can_undo(),
                  "default safe explicitclear handles foreignunboundreference without guessing its filepath");
            std::filesystem::remove(temp.path / "media/tone.wav");
            const auto cached = d.sound_binding();
            d.save(temp.path / "new/gone.sxf");
            check(d.sound_binding() == cached && d.data().sound_reference == ascii("..:media:tone.wav") &&
                      !d.modified(),
                  "Save serializes cachedboundpath after externalfile disappears without revalidating metadata");
            write(temp.path / "media/tone.wav", mono);
            auto unsaved = ScoreDocument::create(raw.general);
            rejects([&] { unsaved.bind_sound(temp.path / "media/tone.wav"); },
                    "unsaved headlessScore doesnot invent nativefoldercontext");
        }
        {
            auto d = fresh(temp.path / "old/stale.sxf");
            d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::Reference);
            const auto before = read(temp.path / "old/stale.sxf");
            rejects(
                [&] {
                    d.save(temp.path / "old/stale.sxf", [&] {
                        d.remove_sound();
                        return false;
                    });
                },
                "nonhistory soundchange invalidates preparedsavegeneration");
            check(read(temp.path / "old/stale.sxf") == before && !d.sound_binding() && d.modified(),
                  "stalesave preserves callback's newer soundstate and olddestinationbytes");
            d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::Reference);
            auto original = d.data();
            const auto generation = d.state_generation();
            rejects([&] { d.save(temp.path / "new/cancel.sxf", [] { return true; }); },
                    "cancelled crossfolderboundSound save rejects");
            check(d.data() == original && d.state_generation() == generation &&
                      d.path() == temp.path / "old/stale.sxf" && d.modified() &&
                      !std::filesystem::exists(temp.path / "new/cancel.sxf"),
                  "savecancel keeps originalpath/reference/cache/dirty andfilesystem");
            rejects([&] { d.save(temp.path / "absent/fail.sxf"); },
                    "failed outputpublication does not change boundSound relative path");
            check(d.data() == original && d.path() == temp.path / "old/stale.sxf" && d.modified(),
                  "savefailure keeps originalsound/path/dirty/history");
        }
        {
            const auto folder = temp.path / "late";
            std::filesystem::create_directory(folder);
            auto d = fresh(folder / "bind.sxf");
            const auto before = d.data();
            const auto generation = d.state_generation();
            unsigned calls{};
            rejects(
                [&] {
                    d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::CopyIntoScoreFolder, [&] {
                        if (++calls == 2)
                            write(folder / "tone.wav", stereo);
                        return false;
                    });
                },
                "late unrelated collision rejects exclusive sound publication");
            check(d.data() == before && d.state_generation() == generation && !d.modified() && !d.sound_binding() &&
                      read(folder / "tone.wav") == stereo && staged_files(folder) == 0,
                  "late collision preserves foreign bytes and cleans only staged copy");
            std::filesystem::remove(folder / "tone.wav");
            d.bind_sound(temp.path / "media/tone.wav");
            const auto owned = d.data();
            const auto binding = d.sound_binding();
            const auto owned_generation = d.state_generation();
            calls = 0;
            rejects(
                [&] {
                    d.bind_sound(temp.path / "media2/tone.wav", ScoreSoundBindMode::CopyIntoScoreFolder, [&] {
                        if (++calls == 2) {
                            std::filesystem::rename(folder / "tone.wav",
                                                    temp.path /
                                                        ("displaced-" + std::to_string(d.state_generation()) + ".wav"));
                            write(folder / "tone.wav", stereo);
                        }
                        return false;
                    });
                },
                "owned destination identity rechecked after binding callback");
            check(d.data() == owned && d.sound_binding() == binding && d.state_generation() == owned_generation &&
                      read(folder / "tone.wav") == stereo && staged_files(folder) == 0,
                  "stale owned replacement preserves binding and foreign replacement");
            d.remove_sound(false);
            std::filesystem::remove(folder / "tone.wav");
            d.bind_sound(temp.path / "media/tone.wav");
            const auto prior = d.data();
            const auto prior_generation = d.state_generation();
            calls = 0;
            rejects(
                [&] {
                    d.bind_sound(temp.path / "media/next.wav", ScoreSoundBindMode::CopyIntoScoreFolder, [&] {
                        if (++calls == 2) {
                            std::filesystem::rename(folder / "tone.wav",
                                                    temp.path /
                                                        ("displaced-" + std::to_string(d.state_generation()) + ".wav"));
                            write(folder / "tone.wav", stereo);
                        }
                        return false;
                    });
                },
                "new filename publication rolls back when prior owned identity changed");
            check(d.data() == prior && d.state_generation() == prior_generation && d.sound_binding()->owned_copy &&
                      read(folder / "tone.wav") == stereo && !std::filesystem::exists(folder / "next.wav") &&
                      staged_files(folder) == 0,
                  "failed prior owned deletion removes only newly published copy and stage");
            d.remove_sound(false);
            std::filesystem::remove(folder / "tone.wav");
        }
        {
            const auto folder = temp.path / "stream-copy";
            std::filesystem::create_directory(folder);
            auto d = fresh(folder / "bind.sxf");
            auto large = mono;
            large.resize(44 + 2 * 65536 + 12);
            const auto data_size = std::uint32_t(large.size() - 44), riff_size = std::uint32_t(large.size() - 8);
            for (unsigned byte = 0; byte < 4; ++byte) {
                large[4 + byte] = std::uint8_t(riff_size >> (8 * byte));
                large[40 + byte] = std::uint8_t(data_size >> (8 * byte));
            }
            for (std::size_t i = 44; i < large.size(); ++i)
                large[i] = std::uint8_t(i * 37);
            const auto source = temp.path / "media/large.wav";
            write(source, large);
            check(d.bind_sound(source) && d.sound_binding()->metadata.sample_frames == data_size,
                  "owned sound copy streams multiple complete buffers and short final buffer");
            check(read(folder / "large.wav") == large && read(source) == large && staged_files(folder) == 0,
                  "streamed publication is byte exact and removes temporary link");
            check(d.remove_sound() && !std::filesystem::exists(folder / "large.wav") && read(source) == large,
                  "streamed copy deletion preserves selected source");
        }
#ifdef _WIN32
        {
            const auto folder = temp.path / "windows-lock";
            std::filesystem::create_directory(folder);
            auto d = fresh(folder / "bind.sxf");
            d.bind_sound(temp.path / "media/tone.wav");
            const auto before = d.data();
            const auto binding = d.sound_binding();
            const auto generation = d.state_generation();
            const auto locked = ::CreateFileW(binding->path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            check(locked != INVALID_HANDLE_VALUE, "open independent Windows reader denying delete sharing");
            try {
                rejects([&] { d.remove_sound(); }, "Windows sharing violation retains owned binding");
                rejects([&] { d.bind_sound(temp.path / "media2/tone.wav"); },
                        "Windows sharing violation rejects same-name owned replacement");
                rejects([&] { d.bind_sound(temp.path / "media/next.wav"); },
                        "Windows sharing violation rolls back different-name publication");
                check(d.data() == before && d.sound_binding() == binding && d.state_generation() == generation &&
                          read(binding->path) == mono && !std::filesystem::exists(folder / "next.wav") &&
                          staged_files(folder) == 0,
                      "Windows lock failures preserve state bytes and clean new files");
            } catch (...) {
                ::CloseHandle(locked);
                throw;
            }
            ::CloseHandle(locked);
            check(d.remove_sound() && !std::filesystem::exists(binding->path),
                  "Windows identity deletion succeeds after independent handle closes");
        }
#endif
        {
            auto d = fresh(temp.path / "old/budget.sxf");
            auto packet = d.data();
            packet.trailing.resize((1u << 20) - encode_score(packet).size());
            write(temp.path / "old/budget.sxf", encode_score(packet));
            d = ScoreDocument::open(temp.path / "old/budget.sxf");
            const auto generation = d.state_generation();
            d.bind_sound(temp.path / "media/tone.wav", ScoreSoundBindMode::Reference);
            check(d.sound_binding() && d.state_generation() != generation && d.data().trailing == packet.trailing,
                  "binding preserves score trailing bytes");
        }
        std::cout << "Score sound contracts: " << checks << " checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Score sound failure after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
