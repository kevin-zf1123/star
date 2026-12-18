#pragma once
#include "color_replace.hpp"

namespace retas {
// Modern current/all-document adapter over the native replacement workers.
// Capture and publication must be serialized with live document writes.
// execute() uses private state and may run on a worker thread. No callbacks
// occur during capture, execution or publication. A failed/cancelled job
// publishes nothing and cannot be reused; histories belong to each document.
// Source backing and worst-case output tile sizes are checked for overflow.
class ColorReplaceTransaction {
    struct Target {
        std::shared_ptr<Document> live;
        std::uint64_t generation;
        DocumentData witness;
        Document candidate;
    };
    enum class Stage {Captured,Executed,Published,Failed};
    Stage stage_{Stage::Captured};
    std::vector<Target> targets_;
    ColorReplaceRules rules_;
    std::vector<ColorReplaceResult> results_;
    std::string label_;
public:
    ColorReplaceTransaction(std::span<const std::shared_ptr<Document>> targets,
                            std::span<const ColorReplaceRule> rules,
                            std::string label="Replace colors",
                            std::stop_token stop={});
    ColorReplaceTransaction(const ColorReplaceTransaction&)=delete;
    ColorReplaceTransaction& operator=(const ColorReplaceTransaction&)=delete;
    ColorReplaceTransaction(ColorReplaceTransaction&&) noexcept=default;
    ColorReplaceTransaction& operator=(ColorReplaceTransaction&&) noexcept=default;
    void execute(std::stop_token stop={});
    void publish(std::stop_token stop={});
    // Deduplicated by Document identity, retaining first input order.
    std::span<const ColorReplaceResult> results() const noexcept{return results_;}
};
}
