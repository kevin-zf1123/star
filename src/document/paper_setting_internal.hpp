#pragma once
#include "retas/paper_setting.hpp"
namespace retas::paper_setting_detail {
struct Backup {
    std::filesystem::path directory, filename;
    Bytes bytes;
    bool named{};
};
struct Context {
    PaperSettingRequest request;
    const PaperSettingBackup* options{};
    std::optional<PaperSettingBackup> frozen_options;
    PaperSettingOutcome outcome;
    std::optional<Backup> backup;
};
Backup prepare_backup(const DocumentData&, const std::filesystem::path&, const PaperSettingBackup&,
                      std::uint64_t& storage, std::uint64_t& work, std::stop_token);
std::filesystem::path publish_backup(const Backup&, const std::function<void()>& guard, std::stop_token);
}  // namespace retas::paper_setting_detail
