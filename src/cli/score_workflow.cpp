#include "retas/capacity.hpp"
#include "score_workflow.hpp"
#include "retas/score_motion_check.hpp"
#include "retas/score_swf_export.hpp"
#include "retas/score_page_export.hpp"
#include "retas/png.hpp"
#include <charconv>
#include <iostream>
#include <set>

namespace retas::cli_detail {
namespace {
int integer(const std::string& text) {
    int n{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), n);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::invalid_argument("Invalid Score workflow integer");
    return n;
}
void json(std::string_view value) {
    std::cout << '"';
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\')
            std::cout << '\\' << char(c);
        else if (c < 32 || c >= 128)
            std::cout << "\\u00" << hex[c >> 4] << hex[c & 15];
        else
            std::cout << char(c);
    }
    std::cout << '"';
}
PrefArchive preferences(const std::filesystem::path& p) {
    if (p.empty())
        return {};
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(p)) ||
        std::filesystem::file_size(p) > retas::capacity::bytes)
        throw std::invalid_argument("Score preferences require a regular file that fits in an addressable buffer");
    return decode_preference_archive(read_file(p));
}
Bytes hex_bytes(const std::string& text) {
    if (text.size() % 2 || text.size() > 131070)
        throw std::invalid_argument("Invalid Score resource-label hex");
    Bytes out;
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        throw std::invalid_argument("Invalid hex digit");
    };
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text[i + 1])));
    return out;
}
std::string extension(const std::filesystem::path& path) {
    auto value = path.extension().string();
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return value;
}
}  // namespace
bool score_workflow_operation(const std::string& op) {
    return op == "score-context" || op == "score-motion-check" || op == "score-motion-settings" ||
           op == "score-export-swf" || op == "score-export-pages";
}
int score_workflow(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& op,
                   const std::vector<std::string>& args) {
    ScoreMotionRenderer renderer = ScoreMotionRenderer::PaintMan;
    CutFolderRootLoadSettings load;
    ScoreSoundPathEncoding encoding;
    std::filesystem::path prefs, accepted;
    ScoreMotionRange range;
    int steps = 1, tick_ms = 41, result = 1;
    std::vector<int> commands;
    std::set<std::string> seen;
    std::size_t labels{};
    bool refresh{}, selected{};
    ScoreSwfOptions swf;
    const bool swf_operation = op == "score-export-swf", page_operation = op == "score-export-pages";
    ScorePageSettings page_settings{0, 0};
    ScorePageFont font;
    std::string image_format = "cel";
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto& flag = args[i];
        const auto next = [&]() -> const std::string& {
            if (++i >= args.size())
                throw std::invalid_argument("Missing " + flag + " argument");
            return args[i];
        };
        if (flag != "--command" && flag != "--mn6-label-hex" && flag != "--cf6-image-extension" &&
            !seen.insert(flag).second)
            throw std::invalid_argument("Repeated Score workflow option");
        if (flag == "--stylos" && op == "score-motion-check") {
            renderer = ScoreMotionRenderer::Stylos260;
            load.read_only = true;
        } else if (flag == "--metadata-code-page" && op == "score-motion-check") {
            const int page = integer(next());
            if (page <= 0)
                throw std::invalid_argument("Invalid Score metadata code page");
            load.metadata_encoding.code_page = static_cast<std::uint32_t>(page);
        } else if (flag == "--model-root")
            load.model_root = next();
        else if (flag == "--sound-code-page") {
            const auto page = integer(next());
            if (page < 0)
                throw std::invalid_argument("Invalid Score sound code page");
            encoding = normalize_score_sound_path_encoding({std::uint32_t(page)});
        } else if (flag == "--cf6-image-extension") {
            load.image_extensions.push_back(next());
        } else if (flag == "--mn6-label-hex") {
            if (labels == 9)
                throw std::invalid_argument("Exactly nine Score resource labels");
            load.category_names[labels++] = hex_bytes(next());
        } else if ((flag == "--swf-key" || flag == "--swf-inbetween") && swf_operation) {
            const auto value = integer(next());
            if (value != 0 && value != 1)
                throw std::invalid_argument("SWF bank switches require0/1");
            if (flag == "--swf-key")
                swf.key = value;
            else
                swf.inbetween = value;
        } else if (flag == "--three-seconds" && page_operation)
            page_settings.three_seconds = integer(next());
        else if (flag == "--all-frames" && page_operation)
            page_settings.all_frames = integer(next());
        else if (flag == "--font-dpi" && page_operation)
            font.dpi = integer(next());
        else if (flag == "--screen-dpi" && page_operation)
            font.screen_dpi = integer(next());
        else if (flag == "--font-family" && page_operation)
            font.family = next();
        else if (flag == "--image-format" && page_operation)
            image_format = next();
        else if (flag == "--refresh" && op == "score-context")
            refresh = true;
        else if (flag == "--prefs" && (op == "score-motion-check" || op == "score-motion-settings"))
            prefs = next();
        else if (flag == "--accepted" && op == "score-motion-settings")
            accepted = next();
        else if (flag == "--result" && op == "score-motion-settings")
            result = integer(next());
        else if (flag == "--first" && op == "score-motion-check")
            range.first = integer(next());
        else if (flag == "--last" && op == "score-motion-check")
            range.last = integer(next());
        else if (flag == "--selected" && op == "score-motion-check") {
            selected = true;
            range.first = integer(next());
            range.last = integer(next());
        } else if (flag == "--steps" && (op == "score-motion-check" || op == "score-motion-settings"))
            steps = integer(next());
        else if (flag == "--tick-ms" && (op == "score-motion-check" || op == "score-motion-settings"))
            tick_ms = integer(next());
        else if (flag == "--command" && (op == "score-motion-check" || op == "score-motion-settings")) {
            commands.push_back(integer(next()));
        } else
            throw std::invalid_argument("Unsupported " + op + " option: " + flag);
    }
    if (labels && labels != 9)
        throw std::invalid_argument("Provide all nine Score resource labels");
    if (steps < 1 || tick_ms < 0 || tick_ms > 3600000)
        throw std::invalid_argument("Invalid Score clock/steps");
    if (selected) {
        if (seen.contains("--first") || seen.contains("--last"))
            throw std::invalid_argument("Use either selected or explicit Score range");
        if (range.first > range.last)
            std::swap(range.first, range.last);
        if (range.first == range.last)
            throw std::invalid_argument("Selected Score playback requires distinct boundaries");
    }
    if (!swf_operation && !page_operation && output != "-") {
        const auto expected = op == "score-context" ? ".sxf" : op == "score-motion-settings" ? ".pff" : ".png";
        const auto ext = extension(output);
        if (op == "score-context" ? (ext != ".sxf" && ext != ".csv" && ext != ".tsf") : ext != expected)
            throw std::invalid_argument("Invalid Score workflow output extension");
        const auto status = std::filesystem::symlink_status(output);
        if (status.type() != std::filesystem::file_type::not_found && !std::filesystem::is_regular_file(status))
            throw std::invalid_argument("Score workflow output must be a direct regular file or new path");
        if ((op == "score-motion-check" || op == "score-motion-settings") && std::filesystem::exists(output) &&
            std::filesystem::equivalent(input, output))
            throw std::invalid_argument("Score workflow cannot overwrite its input Score");
    }
    if (swf_operation && (output == "-" || !seen.contains("--swf-key") || !seen.contains("--swf-inbetween")))
        throw std::invalid_argument("Score SWF requires an output directory and both accepted bank switches");
    if (page_operation && (output == "-" || !seen.contains("--three-seconds") || !seen.contains("--all-frames")))
        throw std::invalid_argument("Score pages require an output directory and both accepted layout settings");
    auto workflow = ScoreWorkflow::open(input, std::move(load), {}, encoding);
    if (page_operation) {
        ScorePageSource source{&workflow.document().data(), input, {}, {}};
        if (const auto* root = workflow.cut_folder()) {
            source.metadata = {root->archive().info.text_04, root->archive().info.text_10};
            source.protected_paths = {root->archive_path(), root->management_path()};
            for (const auto& binding : root->model_bindings())
                if (!binding.host_path.empty())
                    source.protected_paths.push_back(binding.host_path);
            for (const auto& child : root->child_folders()) {
                source.protected_paths.push_back(child.path / "cfinfo.cf6");
                for (const auto& entry : child.owner.index().entries)
                    source.protected_paths.push_back(child.path / entry.filename.substr(0, entry.filename.find('\0')));
            }
        }
        const auto pages = export_score_pages(std::span(&source, 1), output, page_settings, font, image_format);
        workflow.close();
        std::cout << "{\"operation\":\"score-export-pages\",\"pages\":[";
        bool first = true;
        for (const auto& page : pages) {
            if (!first)
                std::cout << ',';
            first = false;
            std::cout << "{\"page\":" << page.page + 1 << ",\"saved\":" << (page.saved ? "true" : "false")
                      << ",\"bytes\":" << page.bytes << ",\"path\":";
            json(page.path.string());
            std::cout << ",\"error\":";
            json(page.error);
            std::cout << '}';
        }
        std::cout << "]}\n";
        return 0;
    }
    if (swf_operation) {
        if (!workflow.cut_folder())
            throw std::invalid_argument("Score SWF requires an admitted parent CutFolder: " +
                                        workflow.association_error());
        const auto results = export_score_swf(workflow.document(), *workflow.cut_folder(), output, swf);
        workflow.close();
        std::cout << "{\"operation\":\"score-export-swf\",\"columns\":[";
        bool first = true;
        for (const auto& r : results) {
            if (!first)
                std::cout << ',';
            first = false;
            std::cout << "{\"bank\":" << (r.bank == ScoreBank::Primary ? 1 : 2) << ",\"column\":" << r.column
                      << ",\"generated\":" << (r.generated ? "true" : "false") << ",\"bytes\":" << r.bytes
                      << ",\"path\":";
            json(r.path.string());
            std::cout << '}';
        }
        std::cout << "]}\n";
        return 0;
    }
    if (op == "score-context") {
        if (output != "-") {
            if (extension(output) == ".sxf")
                workflow.save_as(output);
            else
                workflow.save_interchange(output);
        }
        if (refresh)
            workflow.refresh_cut_folder();
        std::cout << "{\"operation\":\"score-context\",\"associated\":" << (workflow.cut_folder() ? "true" : "false")
                  << ",\"children\":" << (workflow.cut_folder() ? workflow.cut_folder()->child_count() : 0)
                  << ",\"metadata\":";
        json(workflow.cut_folder() ? workflow.cut_folder()->archive_path().string() : "");
        std::cout << ",\"error\":";
        json(workflow.association_error());
        std::cout << "}\n";
        workflow.close();
        return 0;
    }
    auto old = preferences(prefs);
    auto settings = renderer == ScoreMotionRenderer::Stylos260 ? load_stylos_motion_preferences(old)
                                                               : load_motion_check_preferences(old);
    bool play = true, saved{};
    if (op == "score-motion-settings") {
        if (output == "-")
            throw std::invalid_argument("Score MotionCheck settings require an output PFF path");
        if (!accepted.empty())
            settings = load_motion_check_preferences(preferences(accepted), settings);
        const auto action = accept_score_motion_settings(result, workflow.cut_folder() != nullptr, settings, old);
        play = action.play;
        if (action.save) {
            write_file_atomic(output, encode_preference_archive(action.preferences));
            saved = true;
        }
    }
    ScoreMotionEvent event;
    std::size_t cached{}, audio_count{};
    if (play) {
        if (!workflow.cut_folder())
            throw std::invalid_argument("Score MotionCheck requires an admitted parent CutFolder");
        ScoreMotionCheckSession session(workflow.document(), *workflow.cut_folder(), settings, range,
                                        default_batch_image_codecs(), {}, {}, renderer);
        for (int n = 0; n < steps && !event.exited; ++n) {
            event = session.tick(std::int64_t(n) * tick_ms,
                                 n == steps - 1 ? std::span<const int>(commands) : std::span<const int>{});
            audio_count += event.audio.size();
        }
        cached = session.cached_frames();
        if (op == "score-motion-check" && output != "-" && event.frame) {
            auto frame = *event.frame;
            if (event.blank) {
                const auto c = settings.blank_color;
                for (int y = 0; y < frame.height; ++y)
                    for (int x = 0; x < frame.width; ++x)
                        frame.set_pixel(x, y, Pixel::rgba8(c & 255, (c >> 8) & 255, (c >> 16) & 255));
            }
            write_file_atomic(output, encode_png(frame));
        }
        audio_count += session.close().size();
    }
    workflow.close();
    std::cout << "{\"operation\":";
    json(op);
    std::cout << ",\"preferences_saved\":" << (saved ? "true" : "false")
              << ",\"play_requested\":" << (play ? "true" : "false") << ",\"frame\":" << event.frame_index
              << ",\"cache_id\":" << event.cache_id << ",\"cached_frames\":" << cached << ",\"fps\":" << event.fps
              << ",\"warming\":" << (event.warming ? "true" : "false")
              << ",\"blank\":" << (event.blank ? "true" : "false") << ",\"deadline_ms\":" << event.deadline_ms
              << ",\"audio_requests\":" << audio_count << ",\"voice_hex\":\"";
    constexpr char hex[] = "0123456789abcdef";
    for (const auto byte : event.voice)
        std::cout << hex[byte >> 4] << hex[byte & 15];
    std::cout << "\"}\n";
    return 0;
}
}  // namespace retas::cli_detail
