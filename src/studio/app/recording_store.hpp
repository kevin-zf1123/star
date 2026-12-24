#pragma once
#include "../media/recording_codec.hpp"
#include "retas/studio/project.hpp"
#include <memory>
#include <string>
#include <vector>
#include <functional>

namespace retas::studio::recording {
struct Options {
    bool enabled{}, keep_undone{true};
    bool operator==(const Options&) const = default;
};
struct Status {
    Options options;
    std::size_t count{};
};
struct Step {
    // Stable for the life of a Document, including its attached undo stack.
    std::string owner;
    DrawingKey key;
    std::uint64_t revision{};
    bool force_key{};
};
struct Entry {
    std::int64_t id{}, parent{};
    std::uint64_t revision{}, generation{};
    std::string owner;
};
using Cut = std::int64_t;
// All mutation, encoding and frame ordering run on one background writer.
// An export holds a separate read transaction at a completed step boundary.
class Store {
    struct Impl;
    std::unique_ptr<Impl> impl_;

public:
    explicit Store(const std::filesystem::path& file);
    ~Store();
    Cut find(std::string_view name, bool create = false);
    Cut relocate(Cut, std::string_view name, bool first_save);
    Status status(Cut);
    void configure(Cut, Options);
    void append(Cut, const Step&, spiderui::Picture);
    std::size_t undo(Cut, std::string_view owner, std::uint64_t revision, bool keep,
                     std::uint64_t display_generation = 0);
    void clear(Cut);
    void release_encoder();
    std::vector<Entry> entries(Cut);
    media::RecordingExport snapshot(Cut, media::MovieOutput = {});
};
}  // namespace retas::studio::recording
