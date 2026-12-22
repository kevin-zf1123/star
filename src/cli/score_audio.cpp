#include "retas/capacity.hpp"
#include "score_audio.hpp"
#include "retas/score_sound_playback.hpp"
#include "retas/document.hpp"
#include <charconv>
#include <iostream>
#include <set>

namespace retas::cli_detail {
namespace {
template <class T> T integer(const std::string& text) {
    T n{};
    const auto r = std::from_chars(text.data(), text.data() + text.size(), n);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
        throw std::invalid_argument("Invalid Score audio integer");
    return n;
}
}  // namespace
bool score_audio_operation(const std::string& op) {
    return op == "score-sound-play" || op == "score-sound-stop";
}
int score_audio(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& op,
                const std::vector<std::string>& args) {
    ScoreSoundPathEncoding encoding;
    ScoreSoundSelection selection;
    std::optional<std::uint32_t> fixed;
    std::uint32_t rate{};
    bool device{};
    std::vector<int> commands;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto& flag = args[i];
        const auto next = [&]() -> const std::string& {
            if (++i == args.size())
                throw std::invalid_argument("Missing Score audio argument");
            return args[i];
        };
        if (flag != "--sound-command" && !seen.insert(flag).second)
            throw std::invalid_argument("Repeated Score audio option");
        if (flag == "--sound-code-page")
            encoding = normalize_score_sound_path_encoding({integer<std::uint32_t>(next())});
        else if (flag == "--sound-fixed-rate")
            fixed = integer<std::uint32_t>(next());
        else if (flag == "--sound-output-rate")
            rate = integer<std::uint32_t>(next());
        else if (flag == "--sound-selection-mode")
            selection.mode = integer<std::int32_t>(next());
        else if (flag == "--sound-first")
            selection.first = integer<std::int32_t>(next());
        else if (flag == "--sound-last")
            selection.last = integer<std::int32_t>(next());
        else if (flag == "--sound-device") {
            const auto value = integer<int>(next());
            if (value != 0 && value != 1)
                throw std::invalid_argument("Score audio device expects0/1");
            device = value != 0;
        } else if (flag == "--sound-command") {
            commands.push_back(integer<int>(next()));
        } else
            throw std::invalid_argument("Unknown Score audio option");
    }
    if (fixed && !*fixed)
        throw std::invalid_argument("Zero Score audio fixed rate");
    if (rate > 65535)
        throw std::invalid_argument("Score audio output rate exceeds65535");
    if (op == "score-sound-stop" && (!args.empty() || output != "-"))
        throw std::invalid_argument("Score audio Stop accepts no options and output '-'");
    if (device && output != "-")
        throw std::invalid_argument("Device playback requires output '-'");
    if (output != "-") {
        auto ext = output.extension().string();
        for (auto& c : ext)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        if (ext != ".wav")
            throw std::invalid_argument("Score audio output requires WAV");
        const auto status = std::filesystem::symlink_status(output);
        if (status.type() != std::filesystem::file_type::not_found && !std::filesystem::is_regular_file(status))
            throw std::invalid_argument("Score audio output must be a direct regular file or new path");
        if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output))
            throw std::invalid_argument("Score audio output would overwrite its input");
    }
    ScoreGeneral general;
    general.frame_count = 4;
    general.layer_count = 1;
    general.fps = 24;
    general.settings.resize(6);
    general.visibility.resize(7);
    auto document = op == "score-sound-stop" ? ScoreDocument::create(general) : ScoreDocument::open(input, encoding);
    std::shared_ptr<const ScoreSoundPcm> captured;
    bool active{};
    std::size_t starts{}, stops{};
    ScoreSoundPlayer player({[&](auto pcm) {
                                 captured = std::move(pcm);
                                 active = true;
                                 ++starts;
                             },
                             [&] { return active; },
                             [&] {
                                 active = false;
                                 ++stops;
                             }});
    const auto command = op == "score-sound-stop" ? 41043 : 41042;
    const bool enabled = query_score_sound_command(command, document, player, selection);
    execute_score_sound_command(command, document, player, selection, true, 0, {}, fixed);
    for (const auto c : commands) {
        if (c != 41042 && c != 41043)
            throw std::invalid_argument("Score audio accepts only41042/41043");
        execute_score_sound_command(c, document, player, selection, true, 0, {}, fixed);
    }
    if (captured && output != "-") {
        const auto audio = document.sound_binding()->path;
        if (std::filesystem::exists(output) && std::filesystem::equivalent(audio, output))
            throw std::invalid_argument("Score audio output would overwrite bound source");
        auto pcm = rate ? resample_score_sound_pcm(*captured, rate) : *captured;
        if (pcm.fixed_rate & 65535)
            pcm = resample_score_sound_pcm(pcm, 48000);
        write_file_atomic(output, encode_score_sound_wave(pcm));
    }
    const bool playing = player.is_playing();
    if (device && playing)
        play_score_sound_device(captured);
    player.stop();
    std::cout << "{\"operation\":\"" << op << "\",\"enabled\":" << (enabled ? "true" : "false")
              << ",\"starts\":" << starts << ",\"stops\":" << stops
              << ",\"pcm_bytes\":" << (captured ? captured->bytes.size() : 0)
              << ",\"fixed_rate\":" << (captured ? captured->fixed_rate : 0)
              << ",\"device_requested\":" << (device ? "true" : "false") << ",\"history_added\":0}\n";
    return 0;
}
}  // namespace retas::cli_detail
