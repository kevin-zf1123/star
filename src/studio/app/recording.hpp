#pragma once
#include "../media/recording_codec.hpp"
#include "retas/studio/project.hpp"
#include <memory>
#include <string>
#include <future>

namespace retas::studio::recording {
// The writer serializes all appends and history changes off the event
// thread. Each open project keeps its own cache subscriptions and options.
class Writer;
std::shared_ptr<Writer> writer(std::filesystem::path directory, std::function<void()> wake = {});

class Session {
    struct Impl;
    std::unique_ptr<Impl> impl_;

public:
    Session(std::shared_ptr<Writer>, const Project&, std::string_view untitled);
    ~Session();
    bool ready() const;
    bool enabled() const;
    bool keep_undone() const;
    bool busy() const;
    std::size_t count() const;
    std::size_t waiting() const;
    bool pending(DrawingKey) const;
    bool poll(const Project&);
    std::string error();
    void enable(const Project&, bool);
    void keep(bool);
    void observe(const Drawing&, bool active, std::uint64_t undone_display = 0);
    void complete(DrawingKey, spiderui::Picture);
    void clear();
    std::future<media::RecordingExport> snapshot(media::MovieOutput = {});
};
}  // namespace retas::studio::recording
