#include "file_rename.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include <algorithm>
#include <charconv>
#include <limits>
#include <map>
#include <stdexcept>

namespace retas::studio {
namespace {
using I = std::int64_t;
using Mode = RenameRules::Mode;
using Numbers = RenameRules::Numbers;
constexpr auto max_number = std::numeric_limits<I>::max();
I integer(std::string_view input, I min = 0, I max = max_number) {
    if (input.starts_with('+'))
        input.remove_prefix(1);
    I n{};
    const auto parsed = std::from_chars(input.data(), input.data() + input.size(), n);
    if (parsed.ec != std::errc{} || parsed.ptr != input.data() + input.size() || n < min || n > max)
        throw std::invalid_argument("files.bad_number");
    return n;
}
std::string decimal(I value, std::size_t digits) {
    auto s = std::to_string(value);
    if (s.size() < digits)
        s.insert(0, digits - s.size(), '0');
    return s;
}
I plus(I value, I offset) {
    if (offset < -value || (offset > 0 && value > max_number - offset))
        throw std::invalid_argument("files.bad_number");
    return value + offset;
}
struct Formatter {
    const RenameRules& rules;
    I start{}, step{}, low{}, high{max_number};
    std::size_t digits{}, ordinal{};
    explicit Formatter(const RenameRules& r) : rules(r) {
        if (r.mode != Mode::Format && r.numbers == Numbers::Keep)
            return;
        start = integer(r.start, r.mode != Mode::Format && r.numbers == Numbers::Offset ? -max_number : 0);
        if (r.mode == Mode::Format || r.numbers == Numbers::Sequence)
            step = integer(r.step, -max_number);
        if (!r.digits.empty())
            digits = std::size_t(integer(r.digits, 0, 32));
        if (r.mode == Mode::Format)
            return;
        if (!r.lower.empty())
            low = integer(r.lower);
        if (!r.upper.empty())
            high = integer(r.upper);
        if (low > high)
            throw std::invalid_argument("files.bad_range");
    }
    I next() {
        if (ordinal && step != 0 && ordinal > std::uint64_t(max_number / std::abs(step)))
            throw std::invalid_argument("files.bad_number");
        return plus(start, step * I(ordinal++));
    }
    std::string numbered(std::string stem) {
        if (rules.numbers == Numbers::Keep)
            return stem;
        constexpr std::string_view nums = "0123456789";
        auto at = rules.first_run ? stem.find_first_of(nums) : stem.find_last_of(nums);
        if (at == stem.npos)
            return stem;
        if (!rules.first_run)
            at = stem.find_last_not_of(nums, at) + 1;
        auto length = std::min(stem.size(), stem.find_first_not_of(nums, at)) - at;
        auto value = integer(std::string_view(stem).substr(at, length));
        if (value < low || value > high)
            return stem;
        if (rules.numbers == Numbers::Offset)
            value = plus(value, start);
        else if (rules.numbers == Numbers::Replace)
            value = start;
        else
            value = next();
        return stem.replace(at, length, decimal(value, digits ? digits : length));
    }
    fs::path name(const ProjectFiles::Entry& file, const std::string* manual = nullptr, bool external = false) {
        const auto ext = file.folder ? std::string{} : utf8(file.name.extension());
        auto stem = utf8(file.folder ? file.name : file.name.stem());
        if (rules.mode == Mode::Format) {
            auto index = decimal(next(), digits);
            stem = rules.before ? index + rules.text : rules.text + index;
        } else {
            // Match numbers in the original name. Digits added by a new prefix
            // or suffix must not capture a shot's original frame number.
            stem = numbered(std::move(stem));
            if (rules.mode == Mode::Add)
                stem = rules.before ? rules.text + stem : stem + rules.text;
            else if (!rules.match.empty()) {
                for (std::size_t i = 0; (i = stem.find(rules.match, i)) != stem.npos; i += rules.text.size()) {
                    stem.replace(i, rules.match.size(), rules.text);
                    if (stem.size() > 4096)
                        throw std::invalid_argument("files.invalid_name");
                }
            }
        }
        if (manual)
            stem = *manual;
        if (stem.empty() || stem.size() + ext.size() > 255)
            throw std::invalid_argument("files.invalid_name");
        auto name = file.folder ? cut_io::component(stem + ext) : cut_io::artwork_name(stem + ext);
        if (!external && ProjectFiles::protected_name(name))
            throw std::invalid_argument("files.protected");
        return name;
    }
};
}  // namespace
RenamePreview preview_rename(std::span<const ProjectFiles::Entry> directory, const std::set<fs::path>& selection,
                             const RenameRules& rules, bool external) {
    RenamePreview result;
    std::map<std::string, std::size_t> used;
    try {
        Formatter edit(rules);
        for (const auto& file : directory) {
            if (!selection.contains(file.name) || (!external && ProjectFiles::protected_name(file.name))) {
                if (selection.contains(file.name))
                    ++result.protected_count;
                ++used[ascii_lower(utf8(file.name))];
                continue;
            }
            auto& row = result.rows.emplace_back(RenamePreview::Row{file, file.name, {}});
            try {
                row.name = edit.name(file, nullptr, external);
            } catch (const std::invalid_argument& e) {
                row.error = std::string_view(e.what()).starts_with("files.") ? e.what() : "files.invalid_name";
            }
            ++used[ascii_lower(utf8(row.name))];
        }
        for (auto& row : result.rows) {
            if (row.changed() && used.at(ascii_lower(utf8(row.name))) > 1)
                row.error = "files.duplicate";
            if (row.changed())
                ++result.changed;
            if (!row.error.empty())
                ++result.conflicts;
        }
        if (result.rows.size() + result.protected_count != selection.size())
            result.error = "files.changed";
        else if (result.rows.empty())
            result.error = "files.protected";
    } catch (const std::invalid_argument& e) {
        result.error = e.what();
    }
    return result;
}
std::string ExportNames::core_number(const fs::path& path) {
    auto stem = utf8(path.stem());
    auto last = stem.find_last_of("0123456789");
    if (last != std::string::npos) {
        auto start = stem.find_last_not_of("0123456789", last) + 1;
        auto label = stem.substr(start);
        if (auto alias = animation_alias(label)) {
            // Keep the case of the two optional Core suffix bytes.
            auto end = label.find_first_not_of("0123456789");
            if (end != std::string::npos)
                alias->replace(alias->find_first_not_of("0123456789"), std::string::npos, label.substr(end));
            return *alias;
        }
    }
    throw std::invalid_argument("export.core_number");
}
RenamePreview ExportNames::preview(std::span<const fs::path> files, NativePreferenceEncoding encoding,
                                   const std::set<fs::path>& core) const {
    RenamePreview result;
    std::map<std::string, std::size_t> used, numbers;
    try {
        Formatter edit(rules);
        for (const auto& file : files) {
            auto& row = result.rows.emplace_back(RenamePreview::Row{{file}, file, {}});
            try {
                auto it = individual.find(file);
                row.name =
                    file.parent_path() / edit.name({file.filename()}, it == individual.end() ? nullptr : &it->second);
                if (core.contains(file))
                    ++numbers[ascii_lower(utf8(row.name.parent_path() / core_number(row.name)))];
                try {
                    (void)encode_native_preference_text(utf8(row.name.filename()), encoding);
                } catch (const std::exception&) {
                    row.error = "export.unencodable";
                }
            } catch (const std::invalid_argument& e) {
                auto reason = std::string_view(e.what());
                row.error =
                    reason.starts_with("files.") || reason.starts_with("export.") ? e.what() : "files.invalid_name";
            }
            ++used[ascii_lower(utf8(row.name))];
        }
        for (auto& row : result.rows) {
            if (row.error.empty() && used.at(ascii_lower(utf8(row.name))) > 1)
                row.error = "files.duplicate";
            if (row.error.empty() && core.contains(row.entry.name) &&
                numbers.at(ascii_lower(utf8(row.name.parent_path() / core_number(row.name)))) > 1)
                row.error = "export.core_duplicate";
            if (row.changed())
                ++result.changed;
            if (!row.error.empty())
                ++result.conflicts;
        }
        if (result.rows.empty())
            result.error = "finish.no_drawings";
    } catch (const std::invalid_argument& e) {
        result.error = e.what();
    }
    return result;
}
std::vector<fs::path> ExportNames::resolve(std::span<const fs::path> files, NativePreferenceEncoding encoding,
                                           const std::set<fs::path>& core) const {
    auto result = preview(files, encoding, core);
    if (!result.error.empty())
        throw std::invalid_argument(result.error);
    std::vector<fs::path> paths;
    for (auto& row : result.rows) {
        if (!row.error.empty())
            throw std::invalid_argument(row.error);
        paths.push_back(std::move(row.name));
    }
    return paths;
}
ProjectFiles::Change RenamePreview::request(const fs::path& folder) const {
    if (!ready())
        throw std::invalid_argument(error.empty() ? "files.no_changes" : error);
    ProjectFiles::Change request;
    request.action = ProjectFiles::Action::Rename;
    request.directory = folder;
    for (const auto& row : rows)
        if (row.changed())
            request.items.push_back({folder / row.entry.name, folder / row.name, row.entry});
    return request;
}
}  // namespace retas::studio
