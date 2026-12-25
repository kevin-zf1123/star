#pragma once
#include "retas/studio/project.hpp"
#include <map>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace retas::studio {
struct App;
enum class EditKind : unsigned {
    Canvas,
    Light,
    Material,
    Panels,
    Orbs,
    Environment,
    Bindings,
    Tools,
    Files,
    Timeline,
    Display,
    Composition,
    Drawing
};
struct HistoryOptions {
    static constexpr unsigned count = unsigned(EditKind::Composition);
    static constexpr unsigned all = (1u << count) - 1;
    bool enabled{};
    unsigned classes{all};
    bool accepts(EditKind kind) const { return enabled && (classes & (1u << unsigned(kind))); }
    bool operator==(const HistoryOptions&) const = default;
};
inline constexpr std::array history_labels{
    "history.canvas",   "history.light", "history.material", "history.panels", "history.orbs",   "history.environment",
    "history.bindings", "history.tools", "history.files",    "history.timing", "history.display"};
static_assert(history_labels.size() == HistoryOptions::count);
struct EditObservers;
struct EditScope {
    std::uint64_t project{};
    DrawingId drawing{};
    std::optional<std::size_t> page;
    bool operator==(const EditScope&) const = default;
};
// The route table contains only sequence numbers, scope and kind. Each
// category owns its reversible values, including the lifetime of trash.
// Drawing steps stay in Document and are represented only by a route.
class EditHistory {
public:
    using Apply = std::function<void(App&, bool redo)>;
    struct Route {
        std::uint64_t number{};
        EditKind kind{};
        EditScope scope;
        std::uint64_t workspace{};
    };

private:
    struct Action {
        std::uint64_t number{};
        Apply apply;
    };
    struct Branch {
        std::array<std::vector<Action>, unsigned(EditKind::Drawing)> stacks;
        std::vector<Route> order;
        void erase(std::function<bool(const Route&)>);
    };
    struct Seen {
        std::weak_ptr<Document> owner;
        std::uint64_t position{};
    };
    std::map<DrawingId, Seen> cursor_;
    HistoryOptions options_;
    std::uint64_t next_{};
    Branch past_, future_;
    std::map<std::string, std::uint64_t> workspaces_;
    std::uint64_t workspace_{}, last_workspace_{};
    bool replaying_{};
    void push(EditKind, EditScope, Apply);

public:
    bool composition() const {
        const auto index = unsigned(EditKind::Composition);
        return !past_.stacks[index].empty() || !future_.stacks[index].empty();
    }
    bool active() const { return !replaying_ && ((options_.enabled && options_.classes) || composition()); }
    bool accepts(EditKind k) const { return !replaying_ && (k == EditKind::Composition || options_.accepts(k)); }
    bool replaying() const { return replaying_; }
    const HistoryOptions& options() const { return options_; }
    void configure(HistoryOptions);
    void leave(std::uint64_t serial);
    void select_workspace(const std::string& name, bool rename = false, bool remove = false);
    void observe(std::uint64_t serial, const Drawing&, bool seed = false);
    void add(EditKind, EditScope, Apply);
    const Route* top(bool redo, EditScope current, bool allow_drawing) const;
    void step(App&, bool redo, Route);
};
}  // namespace retas::studio
