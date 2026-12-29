#include "session.hpp"
#include "../paths.hpp"
#include "../project/labels.hpp"
#include "../render/registration.hpp"
#include "retas/studio/render.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../io/cel/edit_source.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/native_preference_host.hpp"

namespace retas::studio {
// Only light-table metadata participates in a registration transaction.
// No drawing pixels, score history or pending file writes are copied.
struct LightTableEdit {
    Project& p;
    decltype(Project::manual_) shared;
    decltype(Project::local_) local;
    decltype(Project::working_) working;
    decltype(Project::cleared_tables_) cleared;
    LightDisplay display;
    uint64_t revision;
    uint32_t registration;
    unsigned opacity;
    bool following, committed{};
    std::optional<unsigned> original;
    // Navigation only mutates the active page and shared rows. Keep rollback
    // proportional to this page even on a cut with thousands of visited cels.
    DrawingId page{};
    struct SavedSlot {
        sdk::FollowSlot& rule;
        DrawingId owner;
        decltype(sdk::FollowSlot::placements) previous;
    };
    std::vector<SavedSlot> slots;
    explicit LightTableEdit(Project& project, std::vector<sdk::FollowSlot>* moving = nullptr)
        : p(project), shared(p.manual_), display(p.display_), revision(p.light_revision_),
          registration(p.next_registration_), opacity(p.table_opacity_), following(p.follow_),
          original(p.original_opacity_), page(moving ? p.active_id() : 0) {
        if (!page) {
            local = p.local_;
            working = p.working_;
            cleared = p.cleared_tables_;
            return;
        }
        if (auto it = p.local_.find(page); it != p.local_.end())
            local.insert(*it);
        if (auto it = p.working_.find(page); it != p.working_.end())
            working.insert(*it);
        slots.reserve(moving->size());
        for (auto& f : *moving) {
            auto owner = f.scope == ReferenceScope::Drawing ? page : 0;
            auto& saved = slots.emplace_back(SavedSlot{f, owner, {}});
            if (auto it = f.placements.find(owner); it != f.placements.end())
                saved.previous.insert(*it);
        }
    }
    void mark_changed() { ++p.light_revision_; }
    static void release(Project& p, const sdk::FollowSlot& rule) {
        for (const auto& [owner, placement] : rule.placements) {
            if (!placement.generated)
                continue;
            auto key = placement.key;
            auto* rows = &p.manual_;
            if (rule.scope == ReferenceScope::Drawing) {
                auto it = p.local_.find(owner);
                if (it == p.local_.end())
                    continue;
                rows = &it->second;
            }
            auto it = std::ranges::find(*rows, key, &Reference::key);
            if (it == rows->end())
                continue;
            if (owner) {
                auto page = p.working_.find(owner);
                if (page != p.working_.end() && size_t(it - rows->begin()) < page->second.above)
                    --page->second.above;
            }
            rows->erase(it);
            ++p.light_revision_;
        }
    }
    ~LightTableEdit() {
        if (committed)
            return;
        p.manual_.swap(shared);
        if (page) {
            p.local_.erase(page);
            p.local_.merge(local);
            p.working_.erase(page);
            p.working_.merge(working);
            for (auto& s : slots) {
                s.rule.placements.erase(s.owner);
                s.rule.placements.merge(s.previous);
            }
        } else {
            p.local_.swap(local);
            p.working_.swap(working);
            p.cleared_tables_.swap(cleared);
        }
        std::swap(p.display_, display);
        p.light_revision_ = revision;
        p.next_registration_ = registration;
        p.table_opacity_ = opacity;
        p.follow_ = following;
        p.original_opacity_ = original;
    }
};
namespace sdk {
namespace {
constexpr auto local = ReferenceScope::Drawing, shared = ReferenceScope::Shared;
constexpr std::array<std::string_view, 3> modes{"color", "monotone", "halftone"};

ReferenceScope scope(const Json& a) {
    auto& s = a.at("scope");
    require(s == "drawing" || s == "shared", "Unknown light-table scope");
    return s == "drawing" ? local : shared;
}
DrawingId active(const Project& p) {
    return p.blank() ? 0 : p.active_id();
}
int offset(const Json& value) {
    require(value.is_number_integer(), "Expected an integer offset");
    return int(real(value, -4096, 4096));
}
Json row(const Reference& r) {
    return {{"drawing", r.id},
            {"registration", r.registration},
            {"scope", r.scope == local ? "drawing" : "shared"},
            {"visible", r.visible},
            {"opacity", r.opacity},
            {"tracked", r.tracked},
            {"pose", {r.pose.a, r.pose.b, r.pose.x, r.pose.y}},
            {"warp", r.warp.m},
            {"flipX", r.flip_x},
            {"flipY", r.flip_y},
            {"mode", modes.at(size_t(r.mode))},
            {"tint", r.tint},
            {"multiply", r.multiply ? Json(*r.multiply) : Json(nullptr)}};
}
void style(Reference& r, const Json& edit) {
    fields(edit, {"opacity", "visible", "pose", "warp", "flipX", "flipY", "mode", "tint", "multiply"});
    if (edit.contains("opacity")) {
        r.opacity = unsigned(number(edit.at("opacity"), 100));
        if (r.tracked)
            r.follow_opacity_override = true;
    }
    if (edit.contains("visible"))
        r.visible = boolean(edit.at("visible"));
    if (edit.contains("flipX"))
        r.flip_x = boolean(edit.at("flipX"));
    if (edit.contains("flipY"))
        r.flip_y = boolean(edit.at("flipY"));
    if (edit.contains("tint"))
        r.tint = unsigned(number(edit.at("tint"), 0xffffff));
    if (edit.contains("multiply")) {
        if (edit.at("multiply").is_null())
            r.multiply.reset();
        else
            r.multiply = boolean(edit.at("multiply"));
    }
    if (edit.contains("mode")) {
        const auto mode = identifier(edit.at("mode"));
        auto it = std::ranges::find(modes, mode);
        require(it != modes.end(), "Unknown reference display mode");
        r.mode = PreviewReferenceMode(it - modes.begin());
    }
    if (edit.contains("pose")) {
        const auto& pose = edit.at("pose");
        require(pose.is_array() && pose.size() == 4, "Expected [a,b,x,y]");
        r.pose = {real(pose[0]), real(pose[1]), real(pose[2]), real(pose[3])};
    }
    if (edit.contains("warp")) {
        const auto& warp = edit.at("warp");
        require(warp.is_array() && warp.size() == 9, "Expected a 3 by 3 transform");
        for (size_t i = 0; i < 9; ++i)
            r.warp.m[i] = real(warp[i]);
    }
    (void)r.pose.inverse();
    (void)r.matrix().inverse();
}
Reference lookup_row(const Project& p, const Json& a, DrawingId table = 0) {
    auto kind = scope(a);
    ReferenceKey k{number(a.at("drawing"), UINT64_MAX, 1), uint32_t(number(a.at("registration"), UINT32_MAX, 1))};
    auto r = p.reference_info(k, kind, table);
    current(r.has_value());
    return *r;
}
void set_options(Project& p, const Json& a, DrawingId table) {
    if (table != active(p))
        fields(a, {"op", "working"});
    fields(a, {"op", "opacity", "working", "hidden", "showAll", "onion", "colorOnion", "earlier", "later", "steps",
               "followOriginal", "originalOpacity"});
    require(a.size() > 1, "Empty light-table change");
    if (a.contains("opacity"))
        p.table_opacity(unsigned(number(a.at("opacity"), 100)));
    if (a.contains("working")) {
        require(table, "No working drawing");
        auto value = p.working_sheet(table);
        auto& changes = a.at("working");
        fields(changes, {"above", "opacity", "visible", "half"});
        if (changes.contains("above"))
            value.above = number(changes.at("above"), p.references(local, table).size());
        if (changes.contains("opacity"))
            value.opacity = unsigned(number(changes.at("opacity"), 100));
        if (changes.contains("visible"))
            value.visible = boolean(changes.at("visible"));
        if (changes.contains("half"))
            value.half = boolean(changes.at("half"));
        p.set_working_sheet(table, value);
    }
    auto& d = p.light_display();
    if (a.contains("hidden"))
        d.hidden = boolean(a.at("hidden"));
    if (a.contains("showAll"))
        d.show_all = boolean(a.at("showAll"));
    if (a.contains("onion"))
        d.onion = boolean(a.at("onion"));
    if (a.contains("colorOnion"))
        d.color_onion = boolean(a.at("colorOnion"));
    if (a.contains("earlier"))
        d.earlier = unsigned(number(a.at("earlier"), 0xffffff));
    if (a.contains("later"))
        d.later = unsigned(number(a.at("later"), 0xffffff));
    if (a.contains("steps")) {
        const auto& steps = a.at("steps");
        require(steps.is_array() && steps.size() <= 64, "Expected up to 64 onion steps");
        d.steps.clear();
        for (const auto& value : steps) {
            int n = offset(value);
            require(n != 0 && d.steps.insert(n).second, "Expected distinct nonzero onion steps");
        }
    }
    if (a.contains("originalOpacity")) {
        const auto& value = a.at("originalOpacity");
        p.set_original_opacity(value.is_null() ? std::nullopt : std::optional<unsigned>(unsigned(number(value, 100))));
    }
    if (a.contains("followOriginal"))
        p.follow_original(boolean(a.at("followOriginal")));
}

std::optional<DrawingId> tracked_drawing(const View& v, const FollowSlot& f) {
    const auto& p = v.project;
    if (!active(p))
        return {};
    if (f.mode == "fixed")
        return f.fixed;
    const auto b = f.bank.value_or(v.bank);
    const auto track = f.track.value_or(v.track);
    if (!p.sheet() || v.unbound) {
        if (f.mode != "relative" || f.track || f.bank)
            return {};
        auto id = active(p);
        for (int i = 0; i < std::abs(f.offset); ++i) {
            auto n = p.neighbor(id, f.offset);
            if (!n)
                return {};
            id = *n;
        }
        return id;
    }
    const auto& score = p.sheet()->data();
    if (v.frame >= size_t(p.frame_count()) || track >= layers(score, b).size())
        return {};
    if (f.mode == "original") {
        if (track >= score.primary_layers.size() || track >= score.derived_layers.size())
            return {};
        return p.original_at(track, v.frame).id;
    }
    const auto& cells = layers(score, b).at(track).cells;
    auto pos = v.frame;
    if (pos >= cells.size())
        return {};
    auto previous = p.resolve(b, track, pos);
    if (!previous)
        return {};
    if (!f.offset)
        return previous;
    const int step = f.offset < 0 ? -1 : 1;
    int remaining = std::abs(f.offset);
    while (step < 0 ? pos > 0 : pos + 1 < cells.size()) {
        pos = step < 0 ? pos - 1 : pos + 1;
        if (!(cells[pos].marker & 9))
            continue;
        auto candidate = p.resolve(b, track, pos);
        if (candidate != previous && candidate && --remaining == 0)
            return candidate;
        previous = candidate;
    }
    return {};
}

DrawingId table_owner(const Project& p, ReferenceScope s) {
    return s == local ? active(p) : 0;
}
void sync_rows(View& v, std::vector<FollowSlot>& rules) {
    auto& p = v.project;
    if (!active(p) || rules.empty())
        return;
    // Compute the targets together, so two slots can exchange drawings.
    std::set<std::pair<ReferenceScope, uint32_t>> controlled;
    for (auto& f : rules) {
        auto it = f.placements.find(table_owner(p, f.scope));
        if (it != f.placements.end() && p.reference_info(it->second.key, f.scope))
            controlled.emplace(f.scope, it->second.key.registration);
    }
    std::set<std::pair<ReferenceScope, DrawingId>> taken;
    for (auto s : {local, shared})
        for (auto& r : p.references(s))
            if (!controlled.contains({s, r.registration}))
                taken.emplace(s, r.id);
    for (auto& f : rules) {
        const auto owner = table_owner(p, f.scope);
        auto it = f.placements.find(owner);
        auto old = it == f.placements.end() ? std::optional<Reference>{} : p.reference_info(it->second.key, f.scope);
        if (it != f.placements.end() && !old) {
            // A user removed, replaced or moved this row from the native panel.
            // Do not adopt an unrelated row or recreate a manually removed one.
            continue;
        }
        auto next = tracked_drawing(v, f);
        if (!next || *next == active(p) || !taken.emplace(f.scope, *next).second) {
            if (old && it->second.generated) {
                p.unreference(old->key(), f.scope);
                f.placements.erase(owner);
            }
            continue;
        }
        (void)p.drawing(*next);
        if (old && old->id == *next)
            continue;
        if (old) {
            const auto& previous = p.drawing(old->id);
            const auto& target = p.drawing(*next);
            if (previous.track != target.track || previous.bank != target.bank || target.pinned) {
                // A shared follower can cross tracks on navigation. A manual
                // registration must keep the native same-track replacement rule.
                if (!it->second.generated)
                    continue;
                auto rows = p.references(f.scope);
                const size_t index = std::ranges::find(rows, old->key(), &Reference::key) - rows.begin();
                const bool above = f.scope == local && index < p.working_sheet().above;
                p.unreference(old->key(), f.scope);
                auto added = p.reference(std::array{*next}, f.scope).front();
                old->id = *next;
                old->registration = added.registration;
                p.configure_reference(*old);
                p.move_reference(old->key(), f.scope, f.scope, index, above);
                it->second.key = old->key();
                continue;
            }
            p.replace_reference(old->key(), *next, f.scope);
            it->second.key.drawing = *next;
        } else {
            auto entry = p.reference(std::array{*next}, f.scope).front();
            style(entry, f.style);
            p.configure_reference(entry);
            f.placements[owner] = {entry.key(), true};
        }
    }
}

void rule(View& v, const PluginCaller& c, const Json& a, std::vector<FollowSlot>& rules) {
    fields(a, {"op", "slot", "mode", "scope", "offset", "bank", "track", "drawing", "registration", "set",
               "removeGenerated"});
    auto& p = v.project;
    auto slot = identifier(a.at("slot"));
    auto mode = identifier(a.at("mode"));
    auto it = std::ranges::find_if(rules, [&](const auto& f) { return same(f.caller, c) && f.name == slot; });
    if (mode == "off") {
        fields(a, {"op", "slot", "mode", "removeGenerated"});
        current(it != rules.end());
        if (a.contains("removeGenerated") && boolean(a.at("removeGenerated")))
            LightTableEdit::release(p, *it);
        rules.erase(it);
        return;
    }
    require(!a.contains("removeGenerated"), "Only stopping a rule can remove its generated placements");
    require(active(p), "No working drawing");
    require(mode == "fixed" || mode == "relative" || mode == "original", "Unknown follow rule");
    FollowSlot f;
    f.caller = c;
    f.name = slot;
    f.mode = mode;
    f.scope = a.contains("scope") ? scope(a) : local;
    if (a.contains("bank"))
        f.bank = bank_of(a.at("bank"));
    if (a.contains("track")) {
        auto b = f.bank.value_or(v.bank);
        f.track = number(a.at("track"));
        require(p.sheet() && *f.track < layers(p.sheet()->data(), b).size(), "Missing follow track");
    }
    if (mode == "relative") {
        f.offset = offset(a.at("offset"));
        require(f.offset || f.track || f.bank, "Zero offset needs an explicit track or bank");
    } else
        require(!a.contains("offset"), "Only relative rules take an offset");
    if (mode == "fixed") {
        require(!f.bank && !f.track, "A fixed reference takes a drawing");
        f.fixed = number(a.at("drawing"), UINT64_MAX, 1);
        (void)p.drawing(f.fixed);
    } else
        require(!a.contains("drawing") || a.contains("registration"), "Unexpected drawing");
    if (mode == "original")
        require(!f.bank, "An original follows the derived track");
    f.style = a.contains("set") ? a.at("set") : Json::object();
    Reference check;
    style(check, f.style);
    if (it != rules.end()) {
        require(it->scope == f.scope, "Unbind before changing follow scope");
        f.placements = it->placements;
    }
    if (a.contains("registration")) {
        require(a.contains("scope"), "A bound row needs its scope");
        const auto r = lookup_row(p, a);
        require(!r.tracked, "This registration follows the native original", STAR_CONFLICT);
        const auto owner = table_owner(p, f.scope);
        for (const auto& other : rules) {
            auto prev = other.placements.find(owner);
            if (prev != other.placements.end() && other.scope == f.scope && prev->second.key == r.key())
                require(same(other.caller, c) && other.name == slot, "Row already follows another rule", STAR_CONFLICT);
        }
        auto prev = f.placements.find(owner);
        require(prev == f.placements.end() || prev->second.key == r.key(), "Unbind before assigning another row",
                STAR_CONFLICT);
        if (prev == f.placements.end())
            f.placements[owner] = {r.key(), false};
    }
    if (it != rules.end())
        *it = std::move(f);
    else {
        require(rules.size() < 64, "Too many follow rules", STAR_LIMIT);
        rules.push_back(std::move(f));
    }
}
DrawingId table_of(const Project& p, const Json& a, DrawingId fallback) {
    if (!a.contains("table"))
        return fallback;
    auto id = number(a.at("table"), UINT64_MAX, 1);
    const auto& d = p.drawing(id);
    require(!d.reference_only, "A reference cannot own a table");
    return id;
}
struct AlignmentPlan {
    std::array<Reference, 2> rows;
};
AlignmentPlan plan_alignment(const Project& p, DrawingId table, const Json& a) {
    require(table, "Select a working drawing first");
    auto& pair = a.at("pair");
    require(pair.is_array() && pair.size() == 2, "Expected two registrations");
    AlignmentPlan plan;
    for (size_t i = 0; i < 2; ++i) {
        fields(pair[i], {"scope", "drawing", "registration"});
        auto& r = plan.rows[i] = lookup_row(p, pair[i], table);
        require(r.id != table, "The working drawing cannot be a reference");
    }
    require(plan.rows[0].key() != plan.rows[1].key(), "Choose two distinct registrations");
    auto point = [](const Json& xy) -> ContinuousViewPoint {
        require(xy.is_array() && xy.size() == 2, "Expected a point [x,y]");
        return {real(xy[0], -1000000, 1000000), real(xy[1], -1000000, 1000000)};
    };
    auto ratio = real(a.at("fraction"), 0, 1);
    std::array<ReferencePose, 2> poses;
    if (a.contains("points")) {
        const auto& points = a.at("points");
        require(points.is_array() && points.size() == 4, "Expected two landmarks per drawing");
        std::array<ContinuousViewPoint, 4> marks;
        for (size_t i = 0; i < 4; ++i) {
            const auto& r = plan.rows[i / 2];
            auto xy = point(points[i]);
            const auto& base = p.drawing(r.id).document->data.base;
            if (r.flip_x)
                xy.x = base.width() - xy.x;
            if (r.flip_y)
                xy.y = base.height() - xy.y;
            marks[i] = r.warp.map(xy);
        }
        poses = align_references(marks, ratio);
    } else {
        plan.rows = register_inbetween(p, table, plan.rows, ratio);
        return plan;
    }
    for (size_t i = 0; i < 2; ++i)
        plan.rows[i].pose = poses[i];
    return plan;
}
void apply(View& v, const PluginCaller& c, const Json& a, std::vector<FollowSlot>& rules, DrawingId table) {
    auto& p = v.project;
    auto op = identifier(a.at("op"));
    if (op == "align") {
        fields(a, {"op", "pair", "fraction", "points"});
        auto plan = plan_alignment(p, table, a);
        p.configure_references(plan.rows, table);
        return;
    }
    if (op == "set")
        return set_options(p, a, table);
    if (op == "follow" || op == "restore")
        require(table == active(p), "This operation applies to the active view");
    if (op == "follow")
        return rule(v, c, a, rules);
    if (op == "clear") {
        fields(a, {"op", "scope", "all"});
        if (a.contains("all") && boolean(a.at("all"))) {
            require(table == active(p) && !a.contains("scope"), "Cannot clear every table with a scope");
            p.clear_all_references();
        } else {
            require(table == active(p) || a.contains("scope"), "Specify which table to clear");
            auto selected = a.contains("scope") ? std::optional(scope(a)) : std::nullopt;
            if (selected == local)
                require(table, "No working drawing");
            p.clear_references(selected, table);
        }
        return;
    }
    if (op == "restore") {
        fields(a, {"op"});
        current(p.restore_cleared_references());
        return;
    }
    auto s = scope(a);
    if (s == local)
        require(table, "No working drawing");
    if (op == "add") {
        fields(a, {"op", "drawing", "scope", "set", "gap", "above"});
        auto id = number(a.at("drawing"), UINT64_MAX, 1);
        (void)p.drawing(id);
        auto ref = p.reference(std::array{id}, s, table).front();
        if (a.contains("set")) {
            style(ref, a.at("set"));
            p.configure_reference(ref, table);
        }
        if (a.contains("gap") || a.contains("above")) {
            const auto count = p.references(s, table).size() - 1;
            auto gap = a.contains("gap") ? number(a.at("gap"), count) : p.working_sheet(table).above;
            require(s == local || !a.contains("above"), "Shared rows have no working sheet");
            p.move_reference(ref.key(), s, s, gap, a.contains("above") && boolean(a.at("above")), table);
        }
        return;
    }
    auto r = lookup_row(p, a, table);
    if (op == "remove") {
        fields(a, {"op", "scope", "drawing", "registration"});
        p.unreference(r.key(), s, table);
    } else if (op == "update") {
        fields(a, {"op", "scope", "drawing", "registration", "set"});
        require(!a.at("set").empty(), "Empty row change");
        style(r, a.at("set"));
        p.configure_reference(r, table);
    } else if (op == "move") {
        fields(a, {"op", "scope", "drawing", "registration", "to", "gap", "above"});
        auto to = scope(Json{{"scope", a.at("to")}});
        p.move_reference(r.key(), s, to, number(a.at("gap"), p.references(to, table).size()),
                         a.contains("above") && boolean(a.at("above")), table);
    } else if (op == "replace") {
        fields(a, {"op", "scope", "drawing", "registration", "replacement"});
        auto id = number(a.at("replacement"), UINT64_MAX, 1);
        (void)p.drawing(id);
        p.replace_reference(r.key(), id, s, table);
    } else
        throw Error(RETAS_INVALID, "Unknown light-table operation");
}

Json info(const Project& p, const PluginCaller& c, const std::vector<FollowSlot>& rules, const Json& query,
          DrawingId table) {
    const auto& display = p.light_display();
    auto current_sheet = p.working_sheet(table);
    Json out = {{"owner", active(p) ? Json(active(p)) : Json(nullptr)},
                {"table", table ? Json(table) : Json(nullptr)},
                {"opacity", p.table_opacity()},
                {"followOriginal", p.following()},
                {"originalOpacity", p.original_opacity() ? Json(*p.original_opacity()) : Json(nullptr)},
                {"hidden", display.hidden},
                {"showAll", display.show_all},
                {"onion", display.onion},
                {"colorOnion", display.color_onion},
                {"earlier", display.earlier},
                {"later", display.later},
                {"steps", display.steps},
                {"canRestore", p.can_restore_references()},
                {"working",
                 {{"above", current_sheet.above},
                  {"opacity", current_sheet.opacity},
                  {"visible", current_sheet.visible},
                  {"half", current_sheet.half}}}};
    auto refs = Json::array(), slots = Json::array();
    auto off = query.contains("offset") ? number(query.at("offset")) : 0;
    auto limit = query.contains("limit") ? number(query.at("limit"), 1024, 1) : 1024;
    size_t count{};
    for (auto s : {local, shared}) {
        if (query.contains("scope") && scope(query) != s)
            continue;
        auto entries = p.references(s, table);
        for (size_t i = 0; i < entries.size(); ++i) {
            if (count++ < off || refs.size() >= limit)
                continue;
            auto obj = row(entries[i]);
            obj["index"] = i;
            refs.push_back(std::move(obj));
        }
    }
    require(off <= count, "Invalid reference offset");
    out["total"] = count;
    out["next"] = off + refs.size() < count ? Json(off + refs.size()) : Json(nullptr);
    for (const auto& f : rules)
        if (same(f.caller, c)) {
            Json slot = {{"slot", f.name},
                         {"mode", f.mode},
                         {"scope", f.scope == local ? "drawing" : "shared"},
                         {"offset", f.offset},
                         {"set", f.style}};
            if (f.bank)
                slot["bank"] = bank_name(*f.bank);
            if (f.track)
                slot["track"] = *f.track;
            if (f.fixed)
                slot["drawing"] = f.fixed;
            auto it = f.placements.find(f.scope == local ? table : 0);
            if (it != f.placements.end() && p.reference_info(it->second.key, f.scope, table))
                slot["registration"] = it->second.key.registration;
            slots.push_back(std::move(slot));
        }
    out["follows"] = std::move(slots);
    out["references"] = std::move(refs);
    return out;
}
}  // namespace

DocumentData read_reference(View& v, const std::filesystem::path& file) {
    namespace fs = std::filesystem;
    require(fs::is_regular_file(fs::symlink_status(file)), "Select a regular file");
    const auto ext = ascii_lower(utf8(file.extension()));
    require(!ext.empty() && fs::file_size(file) <= STAR_DATA_LIMIT, "Invalid reference or file too large", STAR_LIMIT);
    DocumentData data;
    if (ext == ".cel" || ext == ".dga")
        data = decode_cel(read_packet_file(file, STAR_DATA_LIMIT));
    else if (v.decode_reference)
        data = v.decode_reference(file);
    else {
        auto codecs = default_batch_image_codecs();
        auto decoder = codecs.find(ext.substr(1));
        require(decoder && decoder->decode, "Unsupported image format", STAR_UNSUPPORTED);
        data = decoder->decode(ext.substr(1), read_packet_file(file, STAR_DATA_LIMIT), {}).data;
    }
    storage_detail::optimize(data);
    return data;
}

void Session::State::forget_follows(std::string_view prefix) {
    std::erase_if(follows, [&](const auto& f) { return f.caller.origin.starts_with(prefix); });
}
void Session::State::observe_view(View& v, const PluginCaller& caller) {
    auto& p = v.project;
    const Navigation next{active(p), p.current_timeline(), v.bank, v.track, v.frame, p.blank(), v.unbound};
    const bool initialized = navigation.has_value();
    const bool moved = !navigation || *navigation != next;
    const auto authority = caller.origin.empty() ? ~0u : caller.grants;
    static const std::set<TimelinePoint> empty;
    const auto& selected = v.selection && !v.rectangle ? *v.selection : empty;
    if (rectangle != v.rectangle || selection != selected ||
        (initialized && (navigation->page != next.page || navigation->bank != next.bank))) {
        rectangle = v.rectangle;
        selection = selected;
        ++selection_stamp;
        if (initialized)
            emit("project.selectionChanged", STAR_TIMELINE_READ,
                 {{"origin", caller.origin.empty() ? "star" : caller.origin},
                  {"timeline", next.page},
                  {"bank", bank_name(next.bank)},
                  {"selectionRevision", selection_stamp},
                  {"reset", true}},
                 {}, authority);
    }
    if (moved) {
        navigation = next;
        ++navigation_revision;
        if (initialized)
            emit("project.navigationChanged", STAR_TIMELINE_READ,
                 {{"origin", caller.origin.empty() ? "star" : caller.origin},
                  {"drawing", next.drawing ? Json(next.drawing) : Json(nullptr)},
                  {"timeline", next.page},
                  {"track", next.track},
                  {"frame", next.frame},
                  {"bank", bank_name(next.bank)},
                  {"unbound", next.unbound},
                  {"blank", next.blank},
                  {"revision", navigation_revision}},
                 {}, authority);
    }
    if (moved || follow_timing != timing_revision || follow_production != revision)
        follow_pending = !follows.empty();
    follow_timing = timing_revision;
    follow_production = revision;
    if (follow_pending && !v.busy && !v.work.valid()) {
        follow_pending = false;
        auto before = p.light_revision();
        // A removed track or unavailable film must not interrupt navigation.
        auto applied = checked([&] {
            LightTableEdit edit(p, &follows);
            sync_rows(v, follows);
            edit.committed = true;
            return ok();
        });
        if (!applied)
            emit("light.changed", STAR_TIMELINE_READ,
                 {{"origin", "star"}, {"followError", applied.status}, {"reset", true}});
        else if (before != p.light_revision()) {
            if (v.light_changed)
                v.light_changed();
            else
                refresh(v);
        }
    }
    if (moved || native_light != p.light_revision() || light_display != p.light_display() ||
        original_opacity != p.original_opacity() || observed_view_epoch != p.view_epoch()) {
        observed_view_epoch = p.view_epoch();
        native_light = p.light_revision();
        light_display = p.light_display();
        original_opacity = p.original_opacity();
        ++light_revision;
        if (initialized)
            emit("light.changed", STAR_TIMELINE_READ,
                 {{"origin", caller.origin.empty() ? "star" : caller.origin},
                  {"owner", active(p) ? Json(active(p)) : Json(nullptr)},
                  {"revision", light_revision},
                  {"reset", true}},
                 {}, authority);
    }
}
star::Result Session::State::light(View& v, const PluginCaller& c, const std::string& method, const Json& a) {
    auto& p = v.project;
    if (a.contains("owner"))
        current(number(a.at("owner")) == active(p));
    auto table = table_of(p, a, active(p));
    if (method == "light.alignment") {
        fields(a, {"session", "table", "owner", "revision", "pair", "fraction", "points"});
        if (a.contains("revision"))
            current(number(a.at("revision")) == light_revision);
        auto plan = plan_alignment(p, table, a);
        return result({{"table", table},
                       {"revision", light_revision},
                       {"references", Json::array({row(plan.rows[0]), row(plan.rows[1])})}});
    }
    if (method == "light.page") {
        fields(a, {"session", "table", "owner", "revision", "registration", "opacity", "offset", "limit"});
        require(table && active(p), "Select a working drawing first");
        const auto offset = a.contains("offset") ? number(a.at("offset")) : 0;
        if (offset || a.contains("revision"))
            current(number(a.at("revision")) == light_revision);
        const auto limit = a.contains("limit") ? number(a.at("limit"), 1024, 1) : 128;
        const auto id = a.contains("registration") ? uint32_t(number(a.at("registration"), UINT32_MAX, 1)) : 0u;
        if (id) {
            auto ref = p.reference_info({active(p), id}, {}, table);
            current(ref && ref->visible);
        }
        auto opacity = a.contains("opacity") ? unsigned(number(a.at("opacity"), 100)) : p.working_sheet(table).opacity;
        auto list = p.paging_references(table, opacity, id);
        require(offset <= list.size(), "Invalid paging offset");
        auto end = std::min<uint64_t>(list.size(), offset + limit);
        auto rows = Json::array();
        for (auto i = offset; i < end; ++i)
            rows.push_back(row(list[i]));
        return result({{"revision", light_revision},
                       {"owner", active(p)},
                       {"table", table},
                       {"transform", p.paging_transform(table, id).m},
                       {"references", std::move(rows)},
                       {"total", list.size()},
                       {"next", end < list.size() ? Json(end) : Json(nullptr)}});
    }
    if (method == "light.get" || method == "light.list") {
        fields(a, {"session", "table", "owner", "revision", "scope", "offset", "limit"});
        if (a.contains("revision") || (a.contains("offset") && number(a.at("offset"))))
            current(number(a.at("revision")) == light_revision);
        auto out = info(p, c, follows, a, table);
        out["revision"] = light_revision;
        out["cursor"] = cursor();
        return result(out);
    }
    writable(v);
    current(number(a.at("revision")) == light_revision);
    Json out;
    if (method == "light.import") {
        fields(a, {"session", "table", "owner", "revision", "scope", "path", "opacity", "gap", "above"});
        auto kind = scope(a);
        require(table, "No working drawing");
        auto path = path_of(string(a.at("path")));
        auto count = p.references(kind, table).size();
        auto gap = a.contains("gap") ? number(a.at("gap"), count) : count;
        auto percent = a.contains("opacity") ? unsigned(number(a.at("opacity"), 100)) : 100;
        bool above = a.contains("above") && boolean(a.at("above"));
        auto data = read_reference(v, path);
        auto source = std::make_shared<const Bytes>(storage_detail::encode_edit_source(data));
        const auto id = p.insert_reference({utf8(path), 1, std::move(source)}, std::move(data), utf8(path.filename()),
                                           table, kind, gap, percent, above);
        out = {{"owner", active(p)},
               {"table", table},
               {"drawing", id},
               {"registration", p.references(kind, table).at(gap).registration}};
    } else {
        auto ops = Json::array();
        if (method == "light.batch") {
            fields(a, {"session", "revision", "owner", "table", "operations"});
            const auto& operations = a.at("operations");
            require(operations.is_array() && !operations.empty() && operations.size() <= 256,
                    "Expected 1 to 256 operations");
            ops = operations;
        } else {
            auto one = a;
            require(!one.contains("op"), "Unexpected operation");
            for (auto k : {"session", "revision", "owner", "table"})
                one.erase(k);
            one["op"] = method.substr(6);
            ops.push_back(std::move(one));
        }
        LightTableEdit edit(p);
        auto updated = follows;
        bool rules_changed = false;
        for (auto& op : ops) {
            auto address = table_of(p, op, table);
            if (op.is_object())
                op.erase("table");
            apply(v, c, op, updated, address);
            if (op.at("op") == "follow")
                rules_changed = true;
        }
        if (rules_changed) {
            sync_rows(v, updated);
            if (p.light_revision() == edit.revision)
                edit.mark_changed();
        }
        out = info(p, c, updated, Json::object(), table);
        require(out.dump().size() + 256 <= STAR_JSON_LIMIT, "Reply too large", STAR_LIMIT);
        follows.swap(updated);
        edit.committed = true;
    }
    observe_view(v, c);
    out["revision"] = light_revision;
    out["cursor"] = cursor();
    if (v.light_changed)
        v.light_changed();
    else
        refresh(v);
    return result(out);
}
}  // namespace sdk
}  // namespace retas::studio
