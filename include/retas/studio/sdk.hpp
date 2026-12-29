#pragma once
#include "plugins.hpp"
#include "project.hpp"
#include <array>
#include <future>
#include <set>

namespace retas::studio::sdk {
// All references and hooks are borrowed for the duration of a dispatch. A Session
// moves with its cut, so a delayed result can never redirect to the focused view.
struct View {
    Project& project;
    std::future<WrittenProduction>& work;
    Plugins* plugins{};
    ScoreBank bank{ScoreBank::Derived};
    size_t track{}, frame{};
    bool unbound{}, busy{}, desktop{};
    const std::set<TimelinePoint>* selection{};
    std::optional<std::array<size_t, 4>> rectangle;
    std::function<void(DrawingId)> activate;
    std::function<void(Placement)> seek;
    std::function<void(size_t, bool)> timeline;
    std::function<void(TimelineStage)> stage;
    std::function<int(unsigned)> command;
    std::function<int(bool)> history;
    std::function<int(bool)> timing_history;
    std::function<void()> refresh;
    std::function<void()> attached;
    std::function<void(View&)> coordinates;
    std::filesystem::path preferences;
    std::function<void()> light_changed;
    std::function<DrawingId(DrawingId)> update_pin;
    std::function<DocumentData(const std::filesystem::path&)> decode_reference;
    std::function<MediaInfo(const std::filesystem::path&)> inspect_media;
    std::function<void()> media_changed;
    std::function<void(std::optional<ClipPaper>)> paper_changed;
    std::function<star::Result(const PluginCaller&, const std::string&, const star::Packet&)> workbench;
};
class Session {
    struct State;
    std::unique_ptr<State> state_;

public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    star::Result call(View&, const PluginCaller&, const star::Packet&);
    void poll(View&);
    // Reap workers and expire idle streams without invoking parked editor callbacks.
    void maintain();
    void discard(const PluginCaller&, std::string_view job);
    // Called by the existing active/parked work completion path after finish_production.
    void published(Project&, const std::string& error = {});
    void unload(std::uint64_t activation);
    void focus();
    void pin_replaced(DrawingId previous, DrawingId current);
    bool checkpoint(View&);
};

struct EndpointOptions {
    unsigned port{}, grants{};
    std::string token;
};
class Endpoint {
    struct State;
    std::unique_ptr<State> state_;

public:
    explicit Endpoint(EndpointOptions);
    ~Endpoint();
    unsigned port() const;
    void poll(const std::function<star::Result(const PluginCaller&, const star::Packet&)>&);
};
std::string take_token();
unsigned grant_list(std::string_view);
std::vector<std::string> grant_names(unsigned);
}  // namespace retas::studio::sdk
