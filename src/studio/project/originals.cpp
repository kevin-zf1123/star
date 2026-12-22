#include "retas/studio/project.hpp"
#include "../paths.hpp"
#include "labels.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using Status = OriginalStatus;
OriginalMatch resolved(std::optional<DrawingId> id) {
    return {id ? Status::Ready : Status::NotFound, id};
}
// A moved cut commonly retains an absolute Windows path in its ATS.
// Compare names only against documents already admitted into this project.
std::string canonical_name(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    while (path.ends_with('/') && path.size() > 1)
        path.pop_back();
    const auto normalized = path_of(path).lexically_normal().generic_u8string();
    return ascii_lower({normalized.begin(), normalized.end()});
}
std::string source_name(std::string value, const std::string& root) {
    std::replace(value.begin(), value.end(), '\\', '/');
    if (value.empty())
        return {};
    auto path = path_of(value);
    for (const auto& component : path)
        if (component == "..")
            return {};
    auto key = canonical_name(std::move(value));
    if (!root.empty() && key == root)
        return ".";
    if (!root.empty() && key.starts_with(root + "/"))
        return key.substr(root.size() + 1);
    if (key.starts_with('/') || (key.size() > 1 && key[1] == ':')) {
        // Only a complete bank-relative suffix can relocate an absolute
        // binding. A matching basename alone does not establish identity.
        for (auto prefix : {"key animation/", "animation/", "原画/", "原畫/", "原/"}) {
            auto offset = key.rfind("/" + std::string(prefix));
            if (offset != key.npos)
                return key.substr(offset + 1);
        }
        return {};
    }
    return key;
}
bool in_source(std::string_view file, std::string_view source) {
    return !source.empty() && (source == "." || file == source ||
                               (file.size() > source.size() && file.starts_with(source) && file[source.size()] == '/'));
}
std::string unpadded(std::string name) {
    std::string result;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (!i || (!digit(name[i - 1]) && name[i - 1] != '.'))
            while (name[i] == '0' && i + 1 < name.size() && digit(name[i + 1]))
                ++i;
        result += name[i];
    }
    return ascii_lower(std::move(result));
}
bool matches_number(const fs::path& path, const std::string& track, const std::string& number) {
    auto file = unpadded(utf8(path.stem()));
    if (file == unpadded(number))
        return true;
    for (auto sep : {"", "-", "_", " "})
        if (file == unpadded(track + sep + number))
            return true;
    return false;
}
struct MatchSet {
    OriginalMatch match{Status::NotFound, {}};
    void add(DrawingId id) {
        if (match.status == Status::Multiple)
            return;
        if (match.id && *match.id != id)
            match = {Status::Multiple, {}};
        else
            match = resolved(id);
    }
};
}  // namespace
OriginalMatch Project::original_at(std::size_t t, std::size_t f) const {
    if (!sheet())
        return {};
    const auto& data = sheet()->data();
    if (t >= data.primary_layers.size() || f >= data.primary_layers[t].cells.size())
        return {};
    if (!track_roles_.empty())
        if (auto base = resolve(ScoreBank::Derived, t, f))
            for (auto [role, id] : related_films(*base, f))
                if (role == FilmStage::Key)
                    return resolved(id);
    const auto key = binding(ScoreBank::Primary, t, f);
    if (key) {
        if (auto mapped = mappings_.find(*key); mapped != mappings_.end())
            return resolved(mapped->second);
    }
    if (!production_ || !production_->fits(data, encoding()))
        return key ? resolved(resolve_binding(*key)) : OriginalMatch{};
    const auto entry = production_->assignment(data, encoding(), t, f);
    // A held exposure belongs to its animation start. A slash has no
    // explicit original. An ID-specific reference still applies to it.
    const auto& animation = data.derived_layers.at(t).cells;
    auto start = f;
    while (start && !(animation[start].marker & 9))
        --start;
    const auto& cell = data.primary_layers[t].cells.at(start);
    const auto original = (cell.marker & 15) == 1 ? exposure(cell, encoding()) : Exposure{};
    auto source =
        production_->original_source(t, entry ? entry->id : "", original.mark == Mark::Drawing ? original.label : "");
    if (source.conflict && source.manual.empty())
        return {Status::DuplicateNumber, {}};
    if (source.number.empty() && source.manual.empty())
        return {};
    const auto track = production_->native_track(t);
    auto native = [&] { return resolved(resolve_binding(Binding{ScoreBank::Primary, t, track, source.number})); };
    if (source.manual.empty() && source.folder.empty() && !source.sources)
        if (auto id = native(); id.id)
            return id;
    const auto root = canonical_name(utf8(root_));
    const auto manual = source_name(source.manual, root);
    const auto folder = source_name(source.folder, root);
    std::vector<std::string> paths;
    if (source.sources)
        for (const auto& s : *source.sources)
            paths.push_back(source_name(s, root));
    MatchSet named, exact;
    for (auto& d : drawings_) {
        if (d.pinned || d.bank == ScoreBank::Derived || d.document->path.empty())
            continue;
        auto relative = d.document->path.lexically_relative(root_);
        if (relative.empty() || *relative.begin() == "..")
            continue;
        auto name = canonical_name(utf8(relative));
        if (!manual.empty() && name == manual)
            exact.add(d.id);
        if (source.conflict)
            continue;
        if (source.sources) {
            if (!std::ranges::any_of(paths, [&](auto& path) { return in_source(name, path); }))
                continue;
        } else if (!source.folder.empty()) {
            if (!in_source(name, folder))
                continue;
        } else if (d.bank != ScoreBank::Primary || ascii_lower(d.track) != ascii_lower(track))
            continue;
        if (matches_number(relative, track, source.number))
            named.add(d.id);
    }
    if (exact.match.status != Status::NotFound)
        return exact.match;
    if (source.conflict)
        return {Status::DuplicateNumber, {}};
    if (!source.sources && source.folder.empty())
        if (auto id = native(); id.id)
            return id;
    return named.match;
}
}  // namespace retas::studio
