#include "retas/score_sound_playback.hpp"
#include "retas/score_motion_check.hpp"
#include "../src/io/score/score_sound_math.hpp"
#include <chrono>
#include <cmath>
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
struct Temp {
    std::filesystem::path path;
    Temp() {
        for (int n = 0; n < 100; ++n) {
            path = std::filesystem::temp_directory_path() /
                   ("score-pcm-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                    std::to_string(n));
            if (std::filesystem::create_directory(path))
                return;
        }
        throw std::runtime_error("No test folder");
    }
    ~Temp() {
        std::error_code e;
        std::filesystem::remove_all(path, e);
    }
};
Bytes wave(const Bytes& pcm, int channels = 1, int bits = 8, int rate = 600) {
    Writer w(Endian::Little);
    w.raw(ascii("RIFF"));
    w.u32(std::uint32_t(36 + pcm.size() + (pcm.size() & 1)));
    w.raw(ascii("WAVEfmt "));
    w.u32(16);
    w.u16(1);
    w.u16(std::uint16_t(channels));
    w.u32(std::uint32_t(rate));
    w.u32(std::uint32_t(rate * channels * bits / 8));
    w.u16(std::uint16_t(channels * bits / 8));
    w.u16(std::uint16_t(bits));
    w.raw(ascii("data"));
    w.u32(std::uint32_t(pcm.size()));
    w.raw(pcm);
    if (pcm.size() & 1)
        w.u8(0);
    return w.data;
}
Bytes aiff(const Bytes& pcm, int channels = 1, int bits = 8) {
    Writer w;
    w.raw(ascii("FORM"));
    w.u32(std::uint32_t(46 + pcm.size() + (pcm.size() & 1)));
    w.raw(ascii("AIFFCOMM"));
    w.u32(18);
    w.u16(std::uint16_t(channels));
    w.u32(std::uint32_t(pcm.size() / (channels * bits / 8)));
    w.u16(std::uint16_t(bits));
    w.raw(Bytes{0x40, 8, 0x96, 0x20, 0, 0, 0, 0, 0, 0});
    w.raw(ascii("SSND"));
    w.u32(std::uint32_t(8 + pcm.size()));
    w.u32(0);
    w.u32(0);
    w.raw(pcm);
    if (pcm.size() & 1)
        w.u8(0);
    return w.data;
}
ScoreSoundBinding media_binding(const std::filesystem::path& p, const Bytes& bytes) {
    write_file_atomic(p, bytes);
    return {p, read_score_sound_metadata(p), false};
}
ScoreDocument score(const std::filesystem::path& p) {
    ScoreGeneral g;
    g.frame_count = 10;
    g.layer_count = 1;
    g.fps = 29;
    g.settings.resize(6);
    g.visibility.resize(7);
    auto d = ScoreDocument::create(g);
    d.save(p);
    return d;
}
void pcm(const std::filesystem::path& p) {
    const auto wav = media_binding(p / "a.wav", wave({0, 64, 128, 255}));
    auto clip = decode_score_sound_pcm(wav, {0, 99, 0, {}});
    check(clip.bytes == Bytes({0, 64, 128, 255}) && clip.fixed_rate == 0x02580000 && clip.channels == 1 &&
              clip.bits_per_sample == 8,
          "whole mode ignores supplied ticks and keeps WAV8 literal PCM");
    check(decode_score_sound_pcm(wav, {1, 1, 3, {}}).bytes == Bytes({64, 128}), "half-open600Hz byte offsets");
    check(decode_score_sound_pcm(wav, {1, 3, UINT32_MAX, {}}).bytes == Bytes({255}),
          "range end clamps to cached data bytes");
    check(decode_score_sound_pcm(wav, {1, 3, 2, {}}).bytes.empty(), "reversed range is empty");
    rejects([&] { decode_score_sound_pcm(wav, {2, 0, 0, {}}); }, "invalid playback mode rejects");
    const auto ai = media_binding(p / "a.aif", aiff({0, 127, 128, 255}));
    check(decode_score_sound_pcm(ai, {0, 0, 0, {}}).bytes == Bytes({128, 255, 0, 127}),
          "AIFF8 playback adds128 modulo256, separate from waveform projection");
    const auto a16 = media_binding(p / "b.aiff", aiff({0x80, 0, 0xff, 1, 0, 0, 0x7f, 0xff}, 2, 16));
    check(decode_score_sound_pcm(a16, {0, 0, 0, {}}).bytes == Bytes({0, 0x80, 1, 0xff, 0, 0, 0xff, 0x7f}),
          "AIFF16 swaps each signed sample to LE");
    Bytes bytes(1200);
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = std::uint8_t(i);
    const auto cd = media_binding(p / "cd.wav", wave(bytes, 2, 16, 44100));
    const auto part = decode_score_sound_pcm(cd, {1, 1, 2, {}});
    check(part.bytes == Bytes(bytes.begin() + 292, bytes.begin() + 588),
          "44100 stereo16 uses aligned native byte offsets292..588");
    auto fractional = bytes;
    fractional.resize(1304);
    fractional[1200] = 37;
    fractional[1201] = 99;
    const auto fa = media_binding(p / "fraction.aif", aiff(fractional));
    check(sample_score_sound(fa, 1200) == ScoreSoundSample{165, 128},
          "fractional waveform truncates byte rate before tick, chooses1200");
    check(decode_score_sound_pcm(fa, {1, 1200, 1201, {}}).bytes == Bytes({165}),
          "fractional playback shares native byte-rate ordering");
    auto metadata = fa.metadata;
    metadata.sample_rate = 600.25 - std::ldexp(1.0, -17);
    check(score_sound_fixed_rate(metadata) == 0x02583fff && score_sound_fixed_rate(metadata, 0x02584000) == 0x02584000,
          "AIFF floor16.16 policy and explicit captured Fixed override stay distinct");
    metadata.sample_rate = 65535.5;
    check(score_sound_fixed_rate(metadata) == 0xffff8000, "unsigned16.16 rate supports upper fractional domain");
    auto resampled = resample_score_sound_pcm(clip, 1200);
    check(resampled.bytes == Bytes({0, 0, 64, 64, 128, 128, 255, 255}) && resampled.fixed_rate == 1200u * 65536,
          "portable nearest-frame adaptation preserves interleaved source frames");
    check(encode_score_sound_wave(clip) == wave({0, 64, 128, 255}), "WAV producer exact standard PCM bytes");
    auto odd = clip;
    odd.bytes = {1, 2, 3};
    check(inspect_score_sound(encode_score_sound_wave(odd), ScoreSoundFormat::Wave).sample_frames == 3,
          "WAV output odd data gets required pad");
    auto bad = clip;
    bad.channels = 3;
    rejects([&] { resample_score_sound_pcm(bad, 48000); }, "invalid PCM metadata rejects before indexing");
    using score_sound_detail::convert_frames;
    using score_sound_detail::wave_riff_size;
    check(convert_frames(4, 1, 65535u * 65536) == 17179607040ull,
          "sub-Hz frame count without allocating the expanded output");
    check(convert_frames(UINT64_MAX, UINT32_MAX, UINT32_MAX) == UINT64_MAX,
          "wide intermediate product with representable result");
    rejects([&] { (void)convert_frames(UINT64_MAX, 1, 2); }, "resampled frame count overflow");
    if constexpr (sizeof(std::size_t) >= 8) {
        check(wave_riff_size(UINT32_MAX - 37ull) == UINT32_MAX - 1ull, "last even RIFF payload");
        rejects([&] { (void)wave_riff_size(UINT32_MAX - 36ull); }, "odd-byte padding must fit the RIFF header");
    }
    bad = clip;
    bad.fixed_rate = 0;
    rejects([&] { resample_score_sound_pcm(bad, 65535); }, "zero PCM rate rejected");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { decode_score_sound_pcm(wav, {0, 0, 0, {}}, stop.get_token()); }, "cancelled PCM preparation rejects");
    auto stale = wav;
    write_file_atomic(stale.path, Bytes{});
    rejects([&] { decode_score_sound_pcm(stale, {0, 0, 0, {}}); },
            "cached PCM cannot read beyond truncated current file");
}
void encoding(const std::filesystem::path& p) {
    const auto s = p / "paths.sxf";
    const auto japanese = p / std::filesystem::path(u8"ソ.wav");
    const auto chinese = p / std::filesystem::path(u8"声音.wav");
    media_binding(japanese, wave({0, 64, 128, 255}));
    media_binding(chinese, wave({0, 64, 128, 255}));
    const auto sjis = score_sound_relative_reference(s, japanese, {932});
    check(sjis == Bytes({0x83, 0x5c, '.', 'w', 'a', 'v'}), "CP932 trail backslash remains in native FF06 character");
    check(resolve_score_sound_reference(sjis, s, {932}) == std::filesystem::canonical(japanese),
          "CP932 FF06 resolves full DBCS component");
    const auto gbk = score_sound_relative_reference(s, chinese, {936});
    check(gbk == Bytes({0xc9, 0xf9, 0xd2, 0xf4, '.', 'w', 'a', 'v'}), "explicit CP936 native path bytes");
    check(resolve_score_sound_reference(gbk, s, {936}) == std::filesystem::canonical(chinese), "CP936 FF06 round trip");
    rejects([&] { score_sound_relative_reference(s, chinese); },
            "default ASCII remains explicit compatibility profile");
    rejects([&] { resolve_score_sound_reference(Bytes{0x83}, s, {932}); }, "truncated DBCS rejects");
    rejects([&] { resolve_score_sound_reference(ascii("a::b"), s, {932}); }, "empty native path component rejects");
    rejects([&] { normalize_score_sound_path_encoding({42}); }, "unsupported ACP policy rejects");
    auto d = score(s);
    d = ScoreDocument::open(s, {932});
    check(d.bind_sound(japanese, ScoreSoundBindMode::Reference), "document binds nonASCII path with runtime encoding");
    d.save(s);
    auto opened = ScoreDocument::open(s, {932});
    check(opened.sound_binding() && opened.data().sound_reference == sjis &&
              opened.sound_path_encoding().code_page == 932,
          "SXF save/reopen retains native bytes and selected runtime ACP");
    check(!ScoreDocument::open(s).sound_binding(),
          "raw nonASCII FF06 remains preserved under an unmatched default policy");
    auto copy = opened;
    auto moved = std::move(copy);
    auto assigned = score(p / "assigned.sxf");
    assigned = moved;
    check(assigned.sound_path_encoding() == ScoreSoundPathEncoding{932}, "copy/move/assignment keep path policy");
    std::filesystem::create_directory(p / "nested");
    assigned.save(p / "nested/moved.sxf");
    check(assigned.data().sound_reference == Bytes({'.', '.', ':', 0x83, 0x5c, '.', 'w', 'a', 'v'}),
          "Save As recomputes parent path without splitting DBCS trail");
}
void player(const std::filesystem::path& p) {
    const auto audio = media_binding(p / "long.wav", wave(Bytes(12000, 77)));
    auto d = score(p / "play.sxf");
    d.bind_sound(audio.path, ScoreSoundBindMode::Reference);
    const auto baseline = encode_score(d.data());
    const auto generation = d.state_generation();
    auto request = score_sound_play_request(d, {2, 5, 2});
    check(request.start_ticks == 40 && request.end_ticks == 100,
          "public Play truncates600/FPS before multiplying normalized boundaries");
    request = score_sound_play_request(d, {1, 2, 2});
    check(request.start_ticks == 40 && request.end_ticks == 200,
          "equal boundaries play cursor through Score frame count");
    bool active{};
    std::vector<char> order;
    std::shared_ptr<const ScoreSoundPcm> received;
    ScoreSoundPlayer* current{};
    bool reenter{}, detach_on_stop{};
    ScoreSoundPlayer output({[&](auto clip) {
                                 if (reenter)
                                     current->stop();
                                 received = std::move(clip);
                                 active = true;
                                 order.push_back('P');
                             },
                             [&] { return active; },
                             [&] {
                                 active = false;
                                 received.reset();
                                 order.push_back('S');
                                 if (detach_on_stop) {
                                     detach_on_stop = false;
                                     d.remove_sound(false);
                                 }
                             }});
    current = &output;
    check(query_score_sound_command(41042, d, output, {3, 0, 0}) &&
              !query_score_sound_command(41042, d, output, {0, 0, 0}) &&
              !query_score_sound_command(41042, d, output, {16, 0, 0}),
          "Play query accepts all selection modes except0/16");
    check(!query_score_sound_command(41042, d, output, {}, false) &&
              !execute_score_sound_command(41042, d, output, {}, true, 1),
          "backend and global guard gate command");
    check(execute_score_sound_command(41042, d, output, {1, 2, 5}) && received->bytes.size() == 60 &&
              output.is_playing(),
          "public command actually decodes selected PCM and starts shared output");
    execute_score_sound_command(41042, d, output, {1, 2, 2});
    check(order == std::vector<char>({'P', 'S', 'P'}) && received->bytes.size() == 160,
          "repeat Play stops prior output before reading new clip");
    auto other = score(p / "unbound.sxf");
    check(query_score_sound_command(41043, other, output) && execute_score_sound_command(41043, other, output) &&
              !output.is_playing(),
          "unbound Score can stop process-global playback");
    const auto n = order.size();
    check(execute_score_sound_command(41043, other, output) && order.size() == n,
          "recognized Stop consumes idle no-op");
    auto actions = make_score_motion_audio(output, d.sound_binding());
    actions.dispatch({ScoreMotionAudioAction::Kind::Play, 1, 1, 3, false});
    check(received->bytes.size() == 2, "MotionCheck sound requests drive actual PCM output engine");
    actions.dispatch({});
    check(!output.is_playing(), "MotionCheck global stop shares the same output");
    check(encode_score(d.data()) == baseline && d.state_generation() == generation,
          "audio command execution leaves Score data/history/dirty generation untouched");
    active = false;
    received.reset();
    check(!output.is_playing(), "backend completion clears logical playing state");
    output.play(audio, {0, 0, 0, {}});
    detach_on_stop = true;
    execute_score_sound_command(41042, d, output, {1, 2, 5});
    check(!d.sound_binding() && received && received->bytes.size() == 60,
          "Play freezes binding before Stop callback can clear its source Score");
    output.stop();
    reenter = true;
    rejects([&] { output.play(audio, {0, 0, 0, {}}); }, "output callbacks cannot recursively mutate player");
    check(!active, "failed callback cleans output");
    bool failing_active = true;
    ScoreSoundPlayer failing({[](auto) {},
                              [] {
                                  throw std::runtime_error("status failed");
                                  return false;
                              },
                              [&] { failing_active = false; }});
    rejects([&] { failing.play(audio); }, "output status failure propagates");
    check(!failing_active, "status failure still stops old output");
    failing_active = true;
    rejects([&] { failing.is_playing(); }, "public status failure propagates");
    check(!failing_active, "failed public status query releases output");
    auto high = d.data();
    high.general.fps = 601;
    ScoreDocument h(high);
    check(score_sound_play_request(h).end_ticks == 0, "FPS above600 preserves native empty range arithmetic");
}
}  // namespace
int main() {
    try {
        Temp t;
        pcm(t.path);
        encoding(t.path);
        player(t.path);
        std::cout << checks << " Score sound playback checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
