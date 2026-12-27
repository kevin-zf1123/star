#pragma once
#include <retas/star.hpp>
#include <string_view>
#include <map>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace retas::studio {
using PluginPreferences = std::map<std::string, std::string>;
namespace sdk {
struct PreferenceSchema;
struct PackageDetails;
}  // namespace sdk
enum class PluginMode { SeparateProcess, TrustedInProcess };
struct Contribution {
    std::string plugin, id, kind, title, slot, command, topic, descriptor;
    unsigned version{1}, grant{};
    bool published{}, replace{}, streaming{};
    std::uint64_t activation{};
};
struct PluginCaller {
    std::string origin;
    unsigned grants{};
    std::uint64_t activation{};
    bool has(unsigned mask) const { return (grants & mask) == mask; }
};
struct PluginInfo {
    std::string id, title;
    std::filesystem::path library;
    unsigned capabilities{};
    bool active{};
    PluginMode mode{PluginMode::SeparateProcess};
    unsigned abi{RETAS_ABI_V1};
    std::string manifest;
    std::vector<Contribution> contributions;
    std::uint64_t activation{};
    std::shared_ptr<const sdk::PreferenceSchema> preferences;
    std::string settings;
    std::filesystem::path manifest_file;
    std::string fingerprint, archive_id;
    std::shared_ptr<const sdk::PackageDetails> details;
};
struct Control {
    std::string plugin;
    unsigned id{}, kind{}, slot{};
    std::string label, tip;
    double minimum{}, maximum{}, value{};
    std::vector<std::string> items;
};
struct PluginActions {
    std::function<int(retas_context_v1&)> context;
    std::function<int(unsigned)> command;
    std::function<int(const retas_context_v1&, std::span<const retas_sample_v1>, std::uint64_t, double)> pen;
    std::function<star::Result(const PluginCaller&, const star::Packet&)> request;
    std::function<void(std::uint64_t)> unloaded;
};
class Plugins {
    struct State;
    std::unique_ptr<State> state_;

public:
    explicit Plugins(PluginActions, std::filesystem::path extension_host = {}, bool helper = false);
    ~Plugins();
    Plugins(const Plugins&) = delete;
    Plugins& operator=(const Plugins&) = delete;
    // Discovery only reads manifests. No module is loaded until explicitly enabled.
    void scan(const std::filesystem::path&);
    void configure(const PluginPreferences&);
    const std::filesystem::path& directory() const;
    // Publish the selected catalog and activations together. A failed callback
    // leaves the previous modules alive, including their activation identities.
    void apply(const std::filesystem::path&, std::span<const PluginInfo> order, const std::function<void()>& publish);
    std::vector<PluginInfo> entries() const;
    std::vector<Control> controls() const;
    void enable(std::string_view id, unsigned granted, PluginMode mode = PluginMode::SeparateProcess);
    void disable(std::string_view id);
    int activate(std::string_view id, unsigned control, double value = 0);
    std::vector<Contribution> contributions(std::string_view kind = {}) const;
    // Internal calls use an enabled descriptor copied from this manager. Clients must use the checked public route.
    star::Result invoke(const Contribution&, const star::Packet& input, unsigned grants);
    const std::filesystem::path& executable() const;
};
}  // namespace retas::studio
