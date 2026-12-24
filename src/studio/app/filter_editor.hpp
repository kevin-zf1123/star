#pragma once
#include "app.hpp"
#include "../render/effects_gpu.hpp"

namespace retas::studio {
struct App::FilterEditor {
    std::uint64_t serial{}, uid{}, version{}, group{};
    DrawingKey key{};
    std::size_t layer{};
    ui::Rect anchor;
    ui::Id surface{};
    fx::Stack initial, draft;
    std::optional<std::size_t> expanded;
    std::size_t selected_stop{};
    std::atomic_bool device_failed{};
    bool create{}, show{true}, published{}, pending{}, cpu{}, failed{};
    float scroll{};
    std::shared_ptr<const effects::Layers> prepared;
    effects::Prefix prefix;
    std::shared_ptr<const DocumentData> original;
    ui::Picture picture;
    struct Job {
        std::stop_source stop;
        std::uint64_t version{};
        bool prepare{}, failed{};
        std::shared_ptr<effects::Layers> prepared;
        std::optional<PreviewImage> image;
    };
    std::shared_ptr<Job> job;
    bool current(const App&) const;
    void launch(App&);
    void finish(App&);
    void changed(App&, bool opacity_only = false);
    void controls(App&, ui::Id, float, float&);
    void stops(App&, ui::Id, float, float&);
    void insert(App&, fx::Op);
};
}  // namespace retas::studio
