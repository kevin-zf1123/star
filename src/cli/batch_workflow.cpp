#include "batch_workflow.hpp"
#include "retas/batch_set_archive.hpp"
#include "retas/motion_check.hpp"
#include "retas/png.hpp"
#include <charconv>
#include <iostream>
#include <map>
#include <set>

namespace retas::cli_detail {
namespace {
int integer(const std::string& text) {
    int out{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), out);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::invalid_argument("Invalid integer: " + text);
    return out;
}
std::filesystem::path host_path(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
std::string ext(const std::filesystem::path& p) {
    const auto bytes = p.extension().u8string();
    auto value = std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!value.empty())
        value.erase(value.begin());
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return value;
}
struct Files {
    BatchImageCodecs codecs = default_batch_image_codecs();
    std::map<std::filesystem::path, Bytes> opened;
    BatchDecodedImage load(const std::filesystem::path& p) {
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(p)) || !std::filesystem::is_regular_file(p))
            throw std::invalid_argument("Sequence input must be a regular file");
        auto bytes = read_file(p);
        if (bytes.size() > batch_set_max_bytes)
            throw std::length_error("Sequence file size overflow");
        const auto* codec = codecs.find(ext(p));
        if (!codec || !codec->ordinary_cel || !codec->decode)
            throw std::invalid_argument("No ordinary sequence decoder");
        auto image = codec->decode(ext(p), bytes, {});
        opened[p] = std::move(bytes);
        return image;
    }
    Bytes save(const std::filesystem::path& p, const DocumentData& data, const BatchImageContext& context) {
        const auto* codec = codecs.find(ext(p));
        if (!codec || !codec->encode)
            throw std::invalid_argument("No sequence encoder");
        auto bytes = codec->encode(ext(p), data, context, {});
        const auto before = opened.find(p);
        if (before != opened.end() && read_file(p) != before->second)
            throw std::runtime_error("Sequence file changed since Open");
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(p)))
            throw std::invalid_argument("Sequence destination symlink");
        auto snapshot = bytes;
        auto [entry, inserted] = opened.try_emplace(p);
        (void)inserted;
        write_file_atomic(p, bytes);
        entry->second.swap(snapshot);
        return bytes;
    }
};
}  // namespace
bool batch_workflow_operation(const std::string& op) {
    return op == "batch-files" || op == "batch-current" || op == "batch-sequence" || op == "sequence-preview" ||
           op == "motion-check";
}
int batch_workflow(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& op,
                   const std::vector<std::string>& arguments) {
    std::vector<std::filesystem::path> paths;
    std::filesystem::path document, preferences;
    int current{}, first{}, last{}, steps = 1, tick_ms = 41, list{};
    bool native{}, skip{}, encoding_given{};
    std::vector<int> commands;
    CloseSaveResponse decision = CloseSaveResponse::Cancel;
    BatchSetRuntime runtime;
    std::map<std::size_t, PrefArchive> accepted;
    MotionTextFonts text_fonts{MotionTextFonts::None};
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& flag = arguments[i];
        const auto next = [&]() -> const std::string& {
            if (++i >= arguments.size())
                throw std::invalid_argument("Missing argument for " + flag);
            return arguments[i];
        };
        if (flag == "--frame") {
            if (paths.size() >= batch_set_max_nodes)
                throw std::length_error("Too many sequence frames");
            paths.push_back(host_path(next()));
        } else if (flag == "--document")
            document = host_path(next());
        else if (flag == "--current")
            current = integer(next());
        else if (flag == "--first")
            first = integer(next());
        else if (flag == "--last")
            last = integer(next());
        else if (flag == "--steps")
            steps = integer(next());
        else if (flag == "--tick-ms")
            tick_ms = integer(next());
        else if (flag == "--command")
            commands.push_back(integer(next()));
        else if (flag == "--prefs")
            preferences = host_path(next());
        else if (flag == "--list")
            list = integer(next());
        else if (flag == "--native")
            native = true;
        else if (flag == "--skip-unwritable")
            skip = integer(next()) != 0;
        else if (flag == "--pref-code-page") {
            if (encoding_given)
                throw std::invalid_argument("Repeated preference code page");
            encoding_given = true;
            const auto cp = integer(next());
            if (cp < 0)
                throw std::invalid_argument("Negative preference code page");
            runtime.text_encoding = {std::uint32_t(cp)};
        } else if (flag == "--dirty") {
            const auto value = next();
            if (value == "save")
                decision = CloseSaveResponse::Save;
            else if (value == "discard")
                decision = CloseSaveResponse::Discard;
            else if (value == "cancel")
                decision = CloseSaveResponse::Cancel;
            else
                throw std::invalid_argument("Dirty decision must be save, discard or cancel");
        } else if (flag == "--settings") {
            const auto ordinal = integer(next());
            if (ordinal < 0)
                throw std::invalid_argument("Negative Batch item ordinal");
            const auto path = next();
            accepted[std::size_t(ordinal)] = decode_preference_archive(read_file(host_path(path)));
        } else if (flag == "--global") {
            const auto kind = integer(next());
            const auto path = next();
            runtime.operation_globals[kind] = decode_preference_archive(read_file(host_path(path)));
        } else if (flag == "--text-font-backend") {
            if (op != "motion-check" || text_fonts != MotionTextFonts::None || next() != "system")
                throw std::invalid_argument("motion-check Text font backend must be system");
            text_fonts = MotionTextFonts::Platform;
        } else
            throw std::invalid_argument("Unsupported " + op + " option: " + flag);
    }
    if (current < 0 || list < 0 || steps < 0 || tick_ms < 0 || tick_ms > 3600000)
        throw std::invalid_argument("Invalid sequence index/steps/clock");
    if (encoding_given && (!native || (op != "batch-files" && op != "batch-current" && op != "batch-sequence")))
        throw std::invalid_argument("Preference code page requires a native Batch workflow");
    if (native)
        (void)encode_native_preference_text("", runtime.text_encoding);
    Files files;
    runtime.codecs = files.codecs;
    runtime.skip_unwritable_inputs = skip;
    runtime.sequence_first = first;
    runtime.sequence_last = last;
    if (!accepted.empty())
        runtime.settings_provider = [&](auto, auto ordinal,
                                        const BatchItemSlot& source) -> std::optional<BatchItemSlot> {
            const auto found = accepted.find(ordinal);
            if (found == accepted.end())
                return {};
            auto item = source;
            if (item.kind == 23)
                item.value = load_consecutive_fill_preferences(found->second);
            else
                item.value = load_batch_operation_preferences(item.kind, found->second);
            return item;
        };
    if (op == "batch-files") {
        if (output != "-")
            throw std::invalid_argument("batch-files requires output '-'");
        const auto set = native ? load_native_batch_set_preferences(input, {}, {}, runtime.text_encoding)
                                : load_batch_set_directory(input).set;
        const auto result = execute_batch_set_files(set, std::size_t(list), runtime);
        if (!result.completed)
            throw std::runtime_error(result.error.empty() ? "Batch files aborted" : result.error);
        std::size_t saved{};
        for (const auto& f : result.files)
            saved += f.saved;
        std::cout << "{\"operation\":\"batch-files\",\"completed\":true,\"files\":" << result.files.size()
                  << ",\"saved_files\":" << saved << "}\n";
        return 0;
    }
    if (op == "batch-current") {
        if (document.empty())
            throw std::invalid_argument("batch-current requires --document");
        auto loaded = files.load(document);
        Document live(std::move(loaded.data));
        live.path = document;
        const auto set = native ? load_native_batch_set_preferences(input, {}, {}, runtime.text_encoding)
                                : load_batch_set_directory(input).set;
        const auto result = execute_batch_set_current(live, set, std::size_t(list), runtime);
        if (!result.completed)
            throw std::runtime_error(result.error.empty() ? "Batch current aborted" : result.error);
        if (output != "-")
            files.save(output, live.data, loaded.context);
        std::cout << "{\"operation\":\"batch-current\",\"completed\":true,\"items\":" << result.files[0].executed_items
                  << ",\"native_status\":" << result.files[0].native_status << "}\n";
        return 0;
    }
    if (paths.empty()) {
        if (op == "batch-sequence")
            throw std::invalid_argument("batch-sequence requires --frame paths");
        paths.push_back(input);
    }
    if (std::size_t(current) >= paths.size())
        throw std::invalid_argument("Current sequence index is outside frames");
    auto initial = files.load(paths[std::size_t(current)]);
    CelSequenceProviders providers;
    providers.load = [&](const auto& path, std::stop_token) -> std::optional<BatchDecodedImage> {
        return files.load(path);
    };
    providers.settle = [decision](const Document&) { return decision; };
    providers.save = [&](const auto& path, const auto& data, const auto& context,
                         std::stop_token) -> std::optional<Bytes> { return files.save(path, data, context); };
    CelSequence sequence(paths, std::size_t(current), std::move(initial), std::move(providers));
    if (op == "batch-sequence") {
        if (output != "-")
            throw std::invalid_argument("batch-sequence requires output '-'");
        const auto set = native ? load_native_batch_set_preferences(input, {}, {}, runtime.text_encoding)
                                : load_batch_set_directory(input).set;
        runtime.sequence = &sequence;
        const auto result = execute_batch_set_sequence(sequence, set, std::size_t(list), runtime);
        if (!result.completed)
            throw std::runtime_error(result.error.empty() ? "Batch sequence aborted" : result.error);
        std::cout << "{\"operation\":\"batch-sequence\",\"completed\":true,\"files\":" << result.files.size()
                  << ",\"index\":" << sequence.index()
                  << ",\"restore_attempted\":" << (result.sequence_restore_attempted ? "true" : "false") << "}\n";
        return 0;
    }
    if (op == "sequence-preview") {
        if (output != "-")
            throw std::invalid_argument("sequence-preview requires output '-'");
        const auto result = run_cel_preview(sequence, std::size_t(steps));
        if (result.cancelled || result.unavailable)
            throw std::runtime_error("CEL preview navigation stopped");
        std::cout << "{\"operation\":\"sequence-preview\",\"navigated\":" << result.navigated
                  << ",\"index\":" << sequence.index() << "}\n";
        return 0;
    }
    MotionFrameRequest request;
    request.text_fonts = text_fonts;
    PrefArchive old;
    if (!preferences.empty()) {
        old = decode_preference_archive(read_file(preferences));
        request.settings = load_motion_check_preferences(old);
    }
    MotionCheckSession player(sequence, request, {first ? first : 1, last});
    MotionCheckEvent event;
    for (int n = 0; n < steps; ++n)
        event = player.tick(std::int64_t(n) * tick_ms,
                            n == steps - 1 ? std::span<const int>(commands) : std::span<const int>{});
    if (output != "-" && event.frame) {
        auto frame = *event.frame;
        if (event.blank) {
            const auto c = player.settings().blank_color;
            const auto pixel = Pixel::rgba8(c & 255, (c >> 8) & 255, (c >> 16) & 255);
            for (int y = 0; y < frame.height; ++y)
                for (int x = 0; x < frame.width; ++x)
                    frame.set_pixel(x, y, pixel);
        }
        write_file_atomic(output, encode_png(frame));
    }
    const auto saved = player.close(old);
    if (!preferences.empty())
        write_file_atomic(preferences, encode_preference_archive(saved));
    std::cout << "{\"operation\":\"motion-check\",\"index\":" << event.index
              << ",\"cached_frames\":" << player.cached_frames()
              << ",\"warming\":" << (event.warming ? "true" : "false") << ",\"deadline_ms\":" << event.deadline_ms
              << "}\n";
    return 0;
}
}  // namespace retas::cli_detail
