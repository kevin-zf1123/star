#include "retas/capacity.hpp"
#include "color_process.hpp"
#include "retas/color_preferences.hpp"
#include "retas/color_replace_transaction.hpp"
#include "../document/modal_document_guard.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <iostream>
#include <set>

namespace retas::cli_detail {
namespace {
struct Arguments {
    std::span<const std::string> values;
    std::size_t position{};
    std::set<std::string> seen;
    bool more() const { return position < values.size(); }
    std::string take() {
        if (!more())
            throw std::invalid_argument("Missing color option value");
        return values[position++];
    }
    void once(const std::string& flag) {
        if (!seen.insert(flag).second)
            throw std::invalid_argument("Repeated color option: " + flag);
    }
};
template <class T> T integer(std::string_view text, int base = 10) {
    T result{};
    if (base == 16 && text.starts_with("0x"))
        text.remove_prefix(2);
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result, base);
    if (error != std::errc{} || end != text.data() + text.size() || text.empty())
        throw std::invalid_argument("Invalid color integer");
    return result;
}
std::filesystem::path host_path(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
std::string encoded_subkey(const std::string& text, NativePreferenceEncoding encoding) {
    const auto bytes = encode_native_preference_text(text, encoding);
    return {bytes.begin(), bytes.end()};
}
// Determine the encoding before loading any PFF, without reordering color
// actions or mistaking an option's path value for another option.
std::vector<std::string> color_actions(Arguments args, NativePreferenceEncoding& encoding) {
    std::vector<std::string> result;
    while (args.more()) {
        const auto flag = args.take();
        if (flag == "--pref-code-page") {
            args.once(flag);
            encoding.code_page = integer<std::uint32_t>(args.take());
            continue;
        }
        std::size_t count{};
        if (flag == "--foreground64" || flag == "--background64" || flag == "--use-alpha" ||
            flag == "--current-sample" || flag == "--color-mode" || flag == "--palette-in" || flag == "--palette-out" ||
            flag == "--save-policy")
            count = 1;
        else if (flag == "--swatch64" || flag == "--pick-palette" || flag == "--assign-palette")
            count = 2;
        else if (flag == "--chart-ref")
            count = 3;
        else if (flag == "--pick-chart")
            count = 4;
        else
            throw std::invalid_argument("Unknown color option: " + flag);
        result.push_back(flag);
        for (std::size_t i = 0; i < count; ++i)
            result.push_back(args.take());
    }
    (void)encode_native_preference_text("", encoding);
    return result;
}
Pixel color(Arguments& args) {
    return color_state_pixel(integer<std::uint64_t>(args.take(), 16));
}
CurrentColorSlot slot(Arguments& args) {
    const auto value = args.take();
    if (value == "foreground")
        return CurrentColorSlot::Foreground;
    if (value == "background")
        return CurrentColorSlot::Background;
    throw std::invalid_argument("Expected foreground or background");
}
std::size_t chart_slot(Arguments& args) {
    const auto value = args.take();
    if (value.size() != 1 || value[0] < 'A' || value[0] > 'E')
        throw std::invalid_argument("Expected chart slot A..E");
    return std::size_t(value[0] - 'A');
}
ColorChartPosition position(Arguments& args) {
    const auto page = integer<std::size_t>(args.take());
    const auto item = integer<std::size_t>(args.take());
    if (page >= 10 || item >= 128)
        throw std::out_of_range("Chart position");
    return {page, item};
}
std::string extension(const std::filesystem::path& path) {
    auto value = path.extension().string();
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return value;
}
PaletteFormat palette_format(const std::filesystem::path& path) {
    return palette_format_from_extension(extension(path));
}
PaletteSavePolicy palette_policy(const std::string& value) {
    if (value == "native")
        return PaletteSavePolicy::NativeCanonical;
    if (value == "safe")
        return PaletteSavePolicy::SafeCanonical;
    if (value == "exact")
        return PaletteSavePolicy::ExactRaw;
    throw std::invalid_argument("Expected native, safe or exact save policy");
}
ColorChartSavePolicy chart_policy(const std::string& value) {
    if (value == "native")
        return ColorChartSavePolicy::NativeCanonical;
    if (value == "safe")
        return ColorChartSavePolicy::SafeCanonical;
    if (value == "exact")
        return ColorChartSavePolicy::ExactRaw;
    throw std::invalid_argument("Expected native, safe or exact save policy");
}
Bytes chart_bytes(const ColorChartDocument& document, const std::filesystem::path& output,
                  ColorChartSavePolicy policy) {
    const auto format = color_chart_format_from_path(output);
    if (policy == ColorChartSavePolicy::ExactRaw) {
        if (!document.can_save_exact(format))
            throw std::invalid_argument("Chart exact save requires unchanged content in the original format");
        return *document.data.original;
    }
    return encode_color_chart(document.data, format, policy);
}
Bytes rule_bytes(const std::filesystem::path& output, std::span<const ColorReplaceRule> rules) {
    const auto ext = extension(output);
    if (ext == ".src")
        return encode_color_replace_src(rules);
    if (ext == ".crf")
        return encode_color_replace_crf(rules);
    throw std::invalid_argument("Rule output must be .src or .crf");
}
void json_bytes(const Bytes& bytes) {
    std::cout << '"';
    for (auto c : bytes)
        std::cout << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
    std::cout << '"';
}
void json_color(Pixel p) {
    std::cout << '"';
    const auto bits = color_state_word(p);
    for (int shift = 60; shift >= 0; shift -= 4)
        std::cout << "0123456789abcdef"[(bits >> shift) & 15];
    std::cout << '"';
}
void unknown(const std::string& flag) {
    throw std::invalid_argument("Unknown color option: " + flag);
}
Raster flattened(const DocumentData& data, std::uint64_t& bytes, std::uint64_t& work) {
    modal_detail::data_charge(data, bytes);
    const auto width = data.base.width(), height = data.base.height();
    if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent)
        throw std::invalid_argument("Invalid color source geometry");
    const auto area = std::uint64_t(width) * height;
    modal_detail::charge(work, area, modal_detail::max_work, "Color source size overflow");
    modal_detail::charge(bytes,
                         ((std::uint64_t(width) + 255) / 256) * ((std::uint64_t(height) + 255) / 256) * 256 * 256 * 4,
                         modal_detail::max_bytes, "Color source size overflow");
    if (data.has_unrendered_content())
        throw std::invalid_argument("Cannot read colors from unrendered CEL content");
    return data.composite();
}
void color_preferences(const std::filesystem::path& input, const std::filesystem::path& output, Arguments args) {
    NativePreferenceEncoding encoding;
    const auto actions = color_actions(std::move(args), encoding);
    args = Arguments{actions};
    auto prefs = input == "-" ? ColorPreferences{} : load_color_preferences(input, encoding);
    CurrentColorService current(prefs.current);
    std::vector<int> messages;
    std::optional<std::filesystem::path> palette_out;
    auto policy = PaletteSavePolicy::SafeCanonical;
    const auto events = [&](CurrentColorEvents e) {
        messages.insert(messages.end(), e.messages.begin(), e.messages.begin() + e.count);
    };
    while (args.more()) {
        const auto flag = args.take();
        if (flag == "--foreground64" || flag == "--background64") {
            args.once(flag);
            events(current.set(flag == "--foreground64" ? CurrentColorSlot::Foreground : CurrentColorSlot::Background,
                               color(args)));
        } else if (flag == "--use-alpha") {
            args.once(flag);
            events(current.set_use_alpha(integer<std::int32_t>(args.take())));
        } else if (flag == "--current-sample") {
            args.once(flag);
            prefs.palette.current_sample = integer<std::int32_t>(args.take());
        } else if (flag == "--color-mode") {
            args.once(flag);
            prefs.palette.color_mode = integer<std::uint16_t>(args.take());
        } else if (flag == "--swatch64") {
            const auto index = integer<std::size_t>(args.take());
            const auto value = color(args);
            prefs.palette.entries.at(index) = value;
        } else if (flag == "--palette-in") {
            args.once(flag);
            const auto path = host_path(args.take());
            prefs.palette.entries = decode_palette(read_file(path), palette_format(path)).palette.entries;
        } else if (flag == "--palette-out") {
            args.once(flag);
            palette_out = host_path(args.take());
        } else if (flag == "--save-policy") {
            args.once(flag);
            policy = palette_policy(args.take());
        } else if (flag == "--pick-palette" || flag == "--assign-palette") {
            const auto index = integer<std::size_t>(args.take());
            const auto target = slot(args);
            if (flag == "--pick-palette")
                events(current.pick(prefs.palette, index, target));
            else
                current.assign(prefs.palette, index, target);
        } else if (flag == "--pick-chart") {
            const auto chart = load_color_chart(host_path(args.take()));
            const auto item = position(args);
            const auto target = slot(args);
            events(current.pick(chart.data, item, target));
        } else if (flag == "--chart-ref") {
            const auto index = chart_slot(args);
            auto path = encode_native_preference_text(args.take(), encoding);
            const auto visible = integer<std::int32_t>(args.take());
            prefs.charts[index] = {std::move(path), visible};
        } else
            unknown(flag);
    }
    if (args.seen.contains("--save-policy") && !palette_out)
        throw std::invalid_argument("Save policy requires --palette-out");
    prefs.current = current.state();
    std::optional<Bytes> exported;
    if (palette_out)
        exported = encode_palette(prefs.palette, palette_format(*palette_out), policy);
    if (output != "-")
        save_color_preferences(output, prefs, encoding);
    if (palette_out)
        write_file_atomic(*palette_out, *exported);
    std::cout << "{\"operation\":\"color-prefs-native\",\"foreground64\":";
    json_color(prefs.current.foreground);
    std::cout << ",\"background64\":";
    json_color(prefs.current.background);
    std::cout << ",\"use_alpha\":" << prefs.current.use_alpha << ",\"current_sample\":" << prefs.palette.current_sample
              << ",\"color_mode\":" << prefs.palette.color_mode << ",\"swatches\":[";
    for (std::size_t i = 0; i < 80; ++i) {
        if (i)
            std::cout << ',';
        json_color(prefs.palette.entries[i]);
    }
    std::cout << "],\"charts\":[";
    for (std::size_t i = 0; i < 5; ++i) {
        if (i)
            std::cout << ',';
        std::cout << "{\"path_hex\":";
        json_bytes(prefs.charts[i].path);
        std::cout << ",\"visible\":" << prefs.charts[i].visible << '}';
    }
    std::cout << "],\"messages\":[";
    for (std::size_t i = 0; i < messages.size(); ++i) {
        if (i)
            std::cout << ',';
        std::cout << messages[i];
    }
    std::cout << "]}\n";
}
void replace_preferences(const std::filesystem::path& input, const std::filesystem::path& output, Arguments args) {
    NativePreferenceEncoding encoding;
    std::string subkey;
    std::optional<std::filesystem::path> rules_in, rules_out;
    std::optional<std::int32_t> add, del;
    ColorReplaceRules rows;
    while (args.more()) {
        const auto flag = args.take();
        if (flag == "--pref-subkey") {
            args.once(flag);
            subkey = args.take();
        } else if (flag == "--pref-code-page") {
            args.once(flag);
            encoding.code_page = integer<std::uint32_t>(args.take());
        } else if (flag == "--rules-in") {
            args.once(flag);
            rules_in = host_path(args.take());
        } else if (flag == "--rules-out") {
            args.once(flag);
            rules_out = host_path(args.take());
        } else if (flag == "--add-columns") {
            args.once(flag);
            add = integer<std::int32_t>(args.take());
        } else if (flag == "--del-columns") {
            args.once(flag);
            del = integer<std::int32_t>(args.take());
        } else if (flag == "--replace-row") {
            const auto from = color(args);
            const auto to = color(args);
            const auto done = integer<std::int32_t>(args.take());
            if (rows.size() == 65535)
                throw std::length_error("Too many color rows");
            rows.push_back({from, to, done});
        } else
            unknown(flag);
    }
    if (subkey.empty())
        throw std::invalid_argument("Explicit BatchItem --pref-subkey is required");
    if (rules_in && !rows.empty())
        throw std::invalid_argument("Choose --rules-in or --replace-row");
    subkey = encoded_subkey(subkey, encoding);
    ColorReplacePreferences prefs;
    if (input != "-")
        if (auto reader = NativePreferenceHost::open(input, subkey, 1, encoding))
            prefs = load_color_replace_preferences(*reader);
    if (rules_in)
        prefs.rules = decode_color_replace(read_file(*rules_in));
    if (!rows.empty())
        prefs.rules = std::move(rows);
    if (add)
        prefs.add_columns = *add;
    if (del)
        prefs.del_columns = *del;
    std::optional<Bytes> exported;
    if (rules_out)
        exported = rule_bytes(*rules_out, prefs.rules);
    if (output != "-") {
        auto writer = NativePreferenceHost::open(output, subkey, 2, encoding);
        append_color_replace_preferences(*writer, prefs);
        writer->close();
    }
    if (rules_out)
        write_file_atomic(*rules_out, *exported);
    std::cout << "{\"operation\":\"color-replace-prefs-native\",\"rows\":" << prefs.rules.size()
              << ",\"add_columns\":" << prefs.add_columns << ",\"del_columns\":" << prefs.del_columns << "}\n";
}
bool same_path(const std::filesystem::path& a, const std::filesystem::path& b) {
    if (std::filesystem::weakly_canonical(a) == std::filesystem::weakly_canonical(b))
        return true;
    std::error_code error;
    return std::filesystem::equivalent(a, b, error) && !error;
}
std::string output_key(const std::filesystem::path& path) {
    // Conservative ASCII case-alias rejection also applies on case-sensitive
    // hosts. Existing filesystem aliases are additionally checked by identity.
    auto value = std::filesystem::weakly_canonical(path).generic_string();
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 32);
    return value;
}
void replace_documents(const std::filesystem::path& input, const std::filesystem::path& output, Arguments args) {
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> paths{{input, output}};
    NativePreferenceEncoding encoding;
    std::optional<std::filesystem::path> rules_file, prefs_root;
    std::string subkey;
    while (args.more()) {
        const auto flag = args.take();
        if (flag == "--rules") {
            args.once(flag);
            rules_file = host_path(args.take());
        } else if (flag == "--rules-from-prefs") {
            args.once(flag);
            prefs_root = host_path(args.take());
        } else if (flag == "--pref-code-page") {
            args.once(flag);
            encoding.code_page = integer<std::uint32_t>(args.take());
        } else if (flag == "--pref-subkey") {
            args.once(flag);
            subkey = args.take();
        } else if (flag == "--target") {
            const auto from = host_path(args.take());
            const auto to = host_path(args.take());
            paths.emplace_back(from, to);
        } else
            unknown(flag);
    }
    if (bool(rules_file) == bool(prefs_root) || bool(prefs_root) != !subkey.empty())
        throw std::invalid_argument("Choose --rules or --rules-from-prefs with --pref-subkey");
    if (!prefs_root && args.seen.contains("--pref-code-page"))
        throw std::invalid_argument("Preference code page requires --rules-from-prefs");
    if (prefs_root)
        subkey = encoded_subkey(subkey, encoding);
    ColorReplaceRules rules;
    if (rules_file)
        rules = decode_color_replace(read_file(*rules_file));
    else if (auto reader = NativePreferenceHost::open(*prefs_root, subkey, 1, encoding))
        rules = load_color_replace_preferences(*reader).rules;
    else
        rules = default_color_replace_rules();
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto& [from, to] = paths[i];
        for (const auto& path : {from, to})
            if (extension(path) != ".cel" && extension(path) != ".dga")
                throw std::invalid_argument("Color replacement targets must be CEL/DGA");
        if (std::filesystem::is_directory(to) ||
            (!to.parent_path().empty() && !std::filesystem::is_directory(to.parent_path())))
            throw std::invalid_argument("Invalid color replacement output directory");
        if (rules_file && same_path(to, *rules_file))
            throw std::invalid_argument("Color replacement output aliases rules");
        for (std::size_t j = 0; j < i; ++j)
            if (same_path(from, paths[j].first) || output_key(to) == output_key(paths[j].second) ||
                same_path(to, paths[j].second) || same_path(to, paths[j].first) || same_path(from, paths[j].second))
                throw std::invalid_argument("Color replacement targets alias each other");
    }
    std::vector<std::shared_ptr<Document>> documents;
    std::vector<Bytes> source;
    std::uint64_t source_bytes{}, decoded_bytes{};
    for (const auto& [from, to] : paths) {
        (void)to;
        auto bytes = read_file(from);
        if (bytes.size() > retas::capacity::bytes - source_bytes)
            throw std::length_error("Color input size overflow");
        source_bytes += bytes.size();
        auto decoded = decode_cel(bytes);
        modal_detail::data_charge(decoded, decoded_bytes);
        documents.push_back(std::make_shared<Document>(std::move(decoded)));
        source.push_back(std::move(bytes));
    }
    ColorReplaceTransaction transaction(documents, rules);
    transaction.execute();
    transaction.publish();
    std::vector<Bytes> outputs;
    std::uint64_t output_bytes{}, pixels{}, modified{}, converted{};
    for (std::size_t i = 0; i < documents.size(); ++i) {
        const auto& result = transaction.results()[i];
        auto& data = documents[i]->data;
        const bool change_format = data.dga != (extension(paths[i].second) == ".dga");
        data.dga = extension(paths[i].second) == ".dga";
        auto bytes = result.modified() || change_format ? encode_cel(data) : std::move(source[i]);
        if (bytes.size() > retas::capacity::bytes - output_bytes)
            throw std::length_error("Color output size overflow");
        output_bytes += bytes.size();
        outputs.push_back(std::move(bytes));
        pixels += result.changed_pixels;
        modified += result.modified();
        converted += change_format;
    }
    for (std::size_t i = 0; i < paths.size(); ++i)
        write_file_atomic(paths[i].second, outputs[i]);
    std::cout << "{\"operation\":\"color-replace\",\"targets\":" << documents.size() << ",\"modified\":" << modified
              << ",\"format_converted\":" << converted << ",\"changed_pixels\":" << pixels << "}\n";
}
}  // namespace
bool color_operation(std::string_view op) {
    return op == "color-prefs-native" || op == "color-replace-prefs-native" || op == "palette-convert" ||
           op == "color-chart-convert" || op == "color-chart-current" || op == "color-chart-extract" ||
           op == "color-chart-palette-restore" || op == "color-replace-rules" || op == "color-replace-generate" ||
           op == "color-replace";
}
int color_process(const std::filesystem::path& input, const std::filesystem::path& output, std::string_view op,
                  std::span<const std::string> arguments) {
    Arguments args{arguments};
    if (op == "color-prefs-native") {
        color_preferences(input, output, std::move(args));
        return 0;
    }
    if (op == "color-replace-prefs-native") {
        replace_preferences(input, output, std::move(args));
        return 0;
    }
    if (op == "color-replace") {
        replace_documents(input, output, std::move(args));
        return 0;
    }
    if (op == "color-chart-palette-restore") {
        NativePreferenceEncoding encoding;
        std::optional<std::size_t> index;
        while (args.more()) {
            const auto flag = args.take();
            args.once(flag);
            if (flag == "--slot")
                index = chart_slot(args);
            else if (flag == "--pref-code-page")
                encoding.code_page = integer<std::uint32_t>(args.take());
            else
                unknown(flag);
        }
        if (!index)
            throw std::invalid_argument("Chart restore requires --slot A..E");
        auto restored = restore_color_chart_palette(input, *index, encoding);
        if (output != "-")
            save_color_chart_palette(output, *index, restored, encoding);
        std::cout << "{\"operation\":\"color-chart-palette-restore\",\"path_hex\":";
        json_bytes(restored.reference.path);
        std::cout << ",\"visible\":" << restored.reference.visible
                  << ",\"modified\":" << (restored.document.modified() ? "true" : "false") << "}\n";
        return 0;
    }
    if (op == "palette-convert" || op == "color-chart-convert") {
        std::string policy = "safe";
        if (args.more()) {
            if (args.take() != "--save-policy")
                throw std::invalid_argument("Expected --save-policy");
            policy = args.take();
            if (args.more())
                unknown(args.take());
        }
        Bytes bytes;
        if (op == "palette-convert")
            bytes = encode_palette(decode_palette(read_file(input), palette_format(input)), palette_format(output),
                                   palette_policy(policy));
        else
            bytes = chart_bytes(load_color_chart(input), output, chart_policy(policy));
        write_file_atomic(output, bytes);
    } else if (op == "color-chart-current") {
        Pixel value{};
        bool specified{};
        CurrentColorSlot target = CurrentColorSlot::Foreground;
        std::int32_t alpha{};
        ColorChartPosition item{};
        auto policy = ColorChartSavePolicy::SafeCanonical;
        while (args.more()) {
            const auto flag = args.take();
            args.once(flag);
            if (flag == "--color64") {
                value = color(args);
                specified = true;
            } else if (flag == "--slot")
                target = slot(args);
            else if (flag == "--use-alpha")
                alpha = integer<std::int32_t>(args.take());
            else if (flag == "--item")
                item = position(args);
            else if (flag == "--save-policy")
                policy = chart_policy(args.take());
            else
                unknown(flag);
        }
        if (!specified)
            throw std::invalid_argument("Chart copy requires --color64");
        auto chart = load_color_chart(input);
        CurrentColorService service;
        service.set_use_alpha(alpha);
        service.set(target, value);
        const auto accepted = service.assign(chart, item, target);
        const auto bytes = chart_bytes(chart, output, policy);
        write_file_atomic(output, bytes);
        std::cout << "{\"operation\":\"color-chart-current\",\"accepted\":" << (accepted ? "true" : "false")
                  << ",\"modified_count\":" << chart.modified_count() << "}\n";
        return 0;
    } else if (op == "color-chart-extract") {
        if (args.more())
            unknown(args.take());
        auto data = decode_cel(read_file(input));
        std::uint64_t bytes{}, work{};
        const auto chart = extract_color_chart(flattened(data, bytes, work));
        if (chart)
            write_file_atomic(output, encode_color_chart(chart->data, color_chart_format_from_path(output)));
        std::cout << "{\"operation\":\"color-chart-extract\",\"created\":" << (chart ? "true" : "false") << "}\n";
        return 0;
    } else if (op == "color-replace-rules") {
        auto rules = input == "-" ? default_color_replace_rules() : decode_color_replace(read_file(input));
        ColorReplaceRules rows;
        while (args.more()) {
            if (args.take() != "--replace-row")
                throw std::invalid_argument("Expected --replace-row");
            const auto from = color(args);
            const auto to = color(args);
            const auto done = integer<std::int32_t>(args.take());
            if (rows.size() == 65535)
                throw std::length_error("Too many color rows");
            rows.push_back({from, to, done});
        }
        if (!rows.empty())
            rules = std::move(rows);
        write_file_atomic(output, rule_bytes(output, rules));
    } else if (op == "color-replace-generate") {
        if (args.take() != "--reference")
            throw std::invalid_argument("Rule generation requires --reference CEL");
        const auto reference = host_path(args.take());
        if (args.more())
            unknown(args.take());
        if (same_path(input, reference) || same_path(output, input) || same_path(output, reference))
            throw std::invalid_argument("Rule generation paths alias");
        const auto from = decode_cel(read_file(input)), to = decode_cel(read_file(reference));
        if (from.base.width() != to.base.width() || from.base.height() != to.base.height())
            throw std::invalid_argument("Color-replace source and destination dimensions differ");
        std::uint64_t bytes{}, work{};
        const auto source = flattened(from, bytes, work);
        const auto destination = flattened(to, bytes, work);
        const auto rules = generate_color_replace_rules(source, destination);
        write_file_atomic(output, rule_bytes(output, rules));
    } else
        throw std::invalid_argument("Unknown color operation");
    std::cout << "{\"operation\":\"" << op << "\"}\n";
    return 0;
}
}  // namespace retas::cli_detail
