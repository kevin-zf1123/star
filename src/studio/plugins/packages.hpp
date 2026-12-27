#pragma once
#include "catalog.hpp"
#include "../paths.hpp"

namespace retas::studio::sdk {
using Data = std::vector<uint8_t>;
using Payload = std::shared_ptr<const Data>;
constexpr size_t archive_limit = 256ull * 1024 * 1024;
constexpr size_t package_limit = 128ull * 1024 * 1024;
struct Package {
    PluginInfo info;
    Payload original;
    size_t expanded{};
};
struct ImportLimit : Error {
    ImportLimit() : Error(STAR_LIMIT, "The selection exceeds the package count or total size limit") {}
};
// One budget follows a multi-select operation across files, nested packages
// and repeated reads of the same compressed member.
struct ImportBudget {
    size_t compressed = archive_limit, expanded = 2 * archive_limit, packages = 256;
    void charge(size_t& remaining, size_t count) {
        if (count > remaining)
            throw ImportLimit{};
        remaining -= count;
    }
};
using PluginTags = std::map<std::string, std::vector<std::string>>;
std::vector<std::string> read_tags(const Json&);
struct ImportItem {
    std::string id, title, version, source, error;
    std::optional<Package> package;
    bool restore{}, configuration{}, enabled{}, trusted{};
    std::optional<std::string> settings;
    bool includes_tags{};
    std::optional<std::vector<std::string>> tags;
};
using ArchiveMembers = std::map<std::string, Payload>;
Data zip_members(const ArchiveMembers&);
std::vector<ImportItem> inspect_import(const fs::path&);
std::vector<ImportItem> inspect_import(const fs::path&, ImportBudget&);
std::vector<ImportItem> inspect_import(Payload, std::string source);
Package installed_package(const PluginInfo&);
void extract_package(const Package&, const fs::path& folder);
void backup_plugins(std::span<const PluginInfo>, const PluginPreferences&, const fs::path&, bool configuration,
                    const PluginTags& = {});
}  // namespace retas::studio::sdk
