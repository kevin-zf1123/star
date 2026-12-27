#pragma once
#include "protocol.hpp"
#include <array>
#include <optional>
namespace retas::studio::sdk {
using Version = std::array<uint32_t, 3>;
struct VersionRange {
    std::optional<Version> minimum, maximum;
    bool include_minimum{true}, include_maximum{};
    bool accepts(Version) const;
};
struct Requirement {
    std::string plugin, service;
    unsigned version{};
    bool optional{};
    std::vector<VersionRange> ranges;
    bool accepts(const PluginInfo&) const;
    std::string label() const;
};
struct PackageDetails {
    Version version{1, 0, 0};
    std::string release{"1"}, hint, description;
    std::vector<std::string> authors, tags, conflicts, platforms;
    std::vector<Requirement> requirements;
    bool compatible() const;
};
std::string platform();
std::shared_ptr<const PackageDetails> package_details(const Json&);
bool conflicts(const PluginInfo&, const PluginInfo&);
std::string digest(std::span<const uint8_t>);
std::string identity(const PluginInfo&, std::span<const uint8_t> library);
void check_dependencies(const PluginInfo&, std::span<const PluginInfo> active);
}  // namespace retas::studio::sdk
