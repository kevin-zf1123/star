#pragma once
#include <retas/plugin.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace retas::studio {
enum class PluginMode { SeparateProcess, TrustedInProcess };
struct PluginInfo {
    std::string id, title;
    std::filesystem::path library;
    unsigned capabilities{};
    bool active{};
    PluginMode mode{PluginMode::SeparateProcess};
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
};
class Plugins {
    struct State;
    std::unique_ptr<State> state_;

public:
    explicit Plugins(PluginActions, std::filesystem::path extension_host = {});
    ~Plugins();
    Plugins(const Plugins&) = delete;
    Plugins& operator=(const Plugins&) = delete;
    // Discovery only reads manifests. No module is loaded until explicitly enabled.
    void scan(const std::filesystem::path&);
    std::vector<PluginInfo> entries() const;
    std::vector<Control> controls() const;
    void enable(std::string_view id, unsigned granted, PluginMode mode = PluginMode::SeparateProcess);
    void disable(std::string_view id);
    int activate(std::string_view id, unsigned control, double value = 0);
};
}  // namespace retas::studio
