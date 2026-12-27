#include "catalog.hpp"
#include "retas/studio/content_id.hpp"
#include <charconv>

namespace retas::studio::sdk {
namespace {
Version version(const Json& value) {
    if (value.is_number_integer())
        return {uint32_t(number(value, UINT32_MAX, 1)), 0, 0};
    auto input = string(value, 32);
    std::string_view parts = input;
    Version result{};
    for (size_t n = 0; n < 3; ++n) {
        auto stop = parts.find('.');
        auto current = parts.substr(0, stop);
        auto [end, error] = std::from_chars(current.data(), current.data() + current.size(), result[n]);
        require(error == std::errc{} && end == current.data() + current.size(), "Invalid release version");
        if (stop == parts.npos)
            return result;
        parts.remove_prefix(stop + 1);
    }
    throw Error(RETAS_INVALID, "Use up to three numeric version components");
}
std::string display(const Version& n) {
    return std::to_string(n[0]) + "." + std::to_string(n[1]) + "." + std::to_string(n[2]);
}
std::vector<std::string> labels(const Json& raw, std::string_view key, bool ids = false) {
    if (!raw.contains(key))
        return {};
    auto& input = raw.at(key);
    require(input.is_array() && input.size() <= 64, "Invalid package metadata");
    std::vector<std::string> list;
    for (auto& value : input) {
        auto text = ids ? identifier(value) : string(value, 128);
        require(std::ranges::find(list, text) == list.end(), "Duplicate package metadata");
        list.push_back(std::move(text));
    }
    return list;
}
}  // namespace
std::string platform() {
#if defined(__APPLE__)
    std::string os = "macos";
#elif defined(_WIN32)
    std::string os = "windows";
#elif defined(__FreeBSD__)
    std::string os = "freebsd";
#else
    std::string os = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    return os + "-arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return os + "-x64";
#else
    return os + "-other";
#endif
}
bool PackageDetails::compatible() const {
    return platforms.empty() || std::ranges::find(platforms, platform()) != platforms.end();
}
bool VersionRange::accepts(Version v) const {
    return (!minimum || v > *minimum || (v == *minimum && include_minimum)) &&
           (!maximum || v < *maximum || (v == *maximum && include_maximum));
}
bool Requirement::accepts(const PluginInfo& target) const {
    if (plugin != target.id || !target.details || !target.details->compatible())
        return false;
    if (!ranges.empty() &&
        !std::ranges::any_of(ranges, [&](auto& range) { return range.accepts(target.details->version); }))
        return false;
    return service.empty() || std::ranges::any_of(target.contributions, [&](const auto& item) {
               return item.kind == "service" && item.published && item.id == service && item.version == version;
           });
}
std::string Requirement::label() const {
    auto text = plugin;
    if (!service.empty())
        text += " / " + service + " v" + std::to_string(version);
    for (auto& r : ranges) {
        text += r.include_minimum ? " [" : " (";
        text += r.minimum ? display(*r.minimum) : "…";
        text += ", ";
        text += r.maximum ? display(*r.maximum) : "…";
        text += r.include_maximum ? "]" : ")";
    }
    return text;
}
std::shared_ptr<const PackageDetails> package_details(const Json& data) {
    auto out = std::make_shared<PackageDetails>();
    if (data.contains("version")) {
        auto& value = data.at("version");
        out->version = version(value);
        out->release = value.is_string() ? value.get<std::string>() : value.dump();
    }
    out->authors = labels(data, "authors");
    if (data.contains("author"))
        out->authors.push_back(string(data.at("author"), 128));
    out->tags = labels(data, "tags");
    out->conflicts = labels(data, "conflicts", true);
    out->platforms = labels(data, "platforms", true);
    if (data.contains("platforms"))
        require(!out->platforms.empty(), "Empty platform list");
    if (data.contains("installHint"))
        out->hint = string(data.at("installHint"), 1024);
    if (data.contains("description"))
        out->description = string(data.at("description"), 1024);
    const auto owner = identifier(data.at("id"));
    require(std::ranges::find(out->conflicts, owner) == out->conflicts.end(), "Plugin conflicts with itself");
    if (data.contains("requires")) {
        const auto& deps = data.at("requires");
        require(deps.is_array() && deps.size() <= 128, "Invalid dependencies");
        std::set<std::pair<std::string, std::string>> seen;
        for (auto& d : deps) {
            fields(d, {"plugin", "id", "version", "optional", "ranges"});
            Requirement dep;
            dep.plugin = identifier(d.at("plugin"));
            require(dep.plugin != owner, "Self dependency");
            if (d.contains("optional"))
                dep.optional = boolean(d.at("optional"));
            require(d.contains("id") == d.contains("version"), "A service needs its ID and version");
            if (d.contains("id")) {
                dep.service = identifier(d.at("id"));
                dep.version = unsigned(number(d.at("version"), UINT32_MAX, 1));
            }
            require(seen.emplace(dep.plugin, dep.service).second, "Duplicate dependency");
            if (d.contains("ranges")) {
                const auto& ranges = d.at("ranges");
                require(ranges.is_array() && !ranges.empty() && ranges.size() <= 16, "Invalid version ranges");
                for (auto& r : ranges) {
                    fields(r, {"minimum", "maximum", "includeMinimum", "includeMaximum"});
                    VersionRange range;
                    require(r.contains("minimum") || r.contains("maximum"), "Empty range");
                    if (r.contains("minimum"))
                        range.minimum = version(r.at("minimum"));
                    if (r.contains("maximum"))
                        range.maximum = version(r.at("maximum"));
                    if (r.contains("includeMinimum"))
                        range.include_minimum = boolean(r.at("includeMinimum"));
                    if (r.contains("includeMaximum"))
                        range.include_maximum = boolean(r.at("includeMaximum"));
                    if (range.minimum && range.maximum)
                        require(*range.minimum < *range.maximum || (*range.minimum == *range.maximum &&
                                                                    range.include_minimum && range.include_maximum),
                                "Empty range");
                    dep.ranges.push_back(range);
                }
            }
            out->requirements.push_back(std::move(dep));
        }
    }
    return out;
}
bool conflicts(const PluginInfo& a, const PluginInfo& b) {
    if (a.id == b.id)
        return false;
    auto names = [](const PluginInfo& src, const PluginInfo& other) {
        return std::ranges::find(src.details->conflicts, other.id) != src.details->conflicts.end();
    };
    if (names(a, b) || names(b, a))
        return true;
    for (auto& c : a.contributions)
        if (c.replace)
            for (auto& match : b.contributions)
                if (match.replace && match.slot == c.slot)
                    return true;
    return false;
}
void check_dependencies(const PluginInfo& info, std::span<const PluginInfo> active) {
    require(info.details && info.details->compatible(), "Incompatible plugin platform", STAR_UNSUPPORTED);
    for (auto& d : info.details->requirements)
        if (!d.optional)
            require(std::ranges::any_of(active, [&](auto& p) { return p.active && d.accepts(p); }),
                    "Required plugin or service unavailable: " + d.label(), STAR_UNSUPPORTED);
    for (auto& other : active)
        if (other.active)
            require(!conflicts(info, other), "Plugin conflict: " + other.id, STAR_CONFLICT);
}
std::string digest(std::span<const uint8_t> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string text;
    for (auto byte : content_id(bytes)) {
        text.push_back(digits[byte >> 4]);
        text.push_back(digits[byte & 15]);
    }
    return text;
}
std::string identity(const PluginInfo& info, std::span<const uint8_t> library) {
    const auto text = info.manifest + "\n" + digest(library);
    return digest({reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}
}  // namespace retas::studio::sdk
