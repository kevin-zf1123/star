#include "session.hpp"
#include "../paths.hpp"
#include "../media/projected_image.hpp"
#include "../project/labels.hpp"
#include "retas/retas_resources.hpp"
#include "../../io/cel/edit_source.hpp"

namespace retas::studio::sdk {
namespace {
constexpr std::array<std::string_view, 9> stages{"layout",    "key",   "supervisor", "chief",     "direction",
                                                 "animation", "cover", "table",      "background"};
FilmStage stage_of(const Json& j) {
    auto s = identifier(j);
    auto at = std::ranges::find(stages, s);
    require(at != stages.end() && assignable_stage(FilmStage(at - stages.begin())), "Unknown film stage");
    return FilmStage(at - stages.begin());
}
Json film(const FilmVersion& v) {
    return {{"id", v.id},         {"owner", v.owner}, {"image", v.image},     {"stage", stages.at(size_t(v.stage))},
            {"person", v.person}, {"name", v.name},   {"primary", v.primary}, {"complete", v.complete}};
}
}  // namespace

star::Result Session::State::films(View& v, const PluginCaller& c, const std::string& method, const Json& a) {
    auto& p = v.project;
    Json out = Json::object();
    auto finish = [&] {
        out["revision"] = timing_revision;
        out["timeline"] = p.current_timeline();
        out["cursor"] = cursor();
        return result(out);
    };
    auto column = [&](const Json& item) {
        auto b = bank_of(item.at("bank"));
        auto t = number(item.at("track"));
        require(p.sheet() && t < layers(p.sheet()->data(), b).size(), "Unknown track");
        return p.film_track(b, t);
    };
    auto allow = [&](const FilmTrack& folder) {
        if (auto col = p.film_column(folder))
            require(!p.track_locked(col->first, col->second), "Protected track", RETAS_DENIED);
    };
    auto check_owner = [&](DrawingId id) {
        const auto& d = p.drawing(id);
        if (!d.track.empty())
            allow({d.bank, d.track});
    };
    if (a.contains("revision"))
        current(number(a.at("revision")) == timing_revision);
    if (a.contains("timeline"))
        current(number(a.at("timeline")) == p.current_timeline());
    if (method == "film.get") {
        fields(a, {"session", "timeline", "revision", "owner", "frame", "offset", "limit"});
        auto owner = a.contains("owner") ? number(a.at("owner"), UINT64_MAX, 1) : p.active_id();
        const auto& source = p.drawing(owner);
        auto list = Json::array(), related = Json::array();
        auto off = a.contains("offset") ? number(a.at("offset")) : 0;
        if (off)
            current(a.contains("revision"));
        auto limit = a.contains("limit") ? number(a.at("limit"), 512, 1) : 128;
        size_t total = 0;
        for (const auto& f : p.film_versions())
            if (f.owner == owner && total++ >= off && list.size() < limit)
                list.push_back(film(f));
        require(off <= total, "Invalid film offset");
        auto f = a.contains("frame") ? number(a.at("frame")) : v.frame;
        if (p.sheet()) {
            require(f < size_t(p.frame_count()), "Invalid frame");
            for (auto [kind, id] : p.related_films(owner, f))
                related.push_back({{"stage", stages.at(size_t(kind))}, {"drawing", id}});
        }
        auto stage = p.track_stage(source);
        out = {{"owner", owner},
               {"stage", stage ? Json(stages.at(size_t(*stage))) : Json(nullptr)},
               {"related", std::move(related)},
               {"next", off + list.size() < total ? Json(off + list.size()) : Json(nullptr)},
               {"versions", std::move(list)},
               {"total", total},
               {"pinned", bool(source.pinned)},
               {"updateAvailable", bool(source.available)},
               {"reference", source.reference_only}};
        return finish();
    }
    if (method == "film.track") {
        fields(a, {"session", "timeline", "revision", "bank", "track"});
        auto source = column(a);
        out["name"] = source.name;
        auto pairs = Json::array();
        out["role"] = nullptr;
        if (auto at = p.track_roles().find(source); at != p.track_roles().end()) {
            auto& r = at->second;
            Json target = nullptr;
            if (r.target) {
                target = {{"name", r.target->name},
                          {"bank", r.target->bank ? Json(bank_name(*r.target->bank)) : Json(nullptr)}};
                if (auto col = p.film_column(*r.target))
                    target["track"] = col->second;
            }
            out["role"] = {{"stage", stages.at(size_t(r.stage))}, {"byNumber", r.by_number}, {"target", target}};
            for (auto& pair : p.track_pairs(source, r)) {
                require(pairs.size() < 8192, "Too many track matches", STAR_LIMIT);
                pairs.push_back(
                    {{"drawing", pair.owner}, {"image", pair.image}, {"first", pair.first}, {"last", pair.last}});
            }
        }
        out["pairs"] = std::move(pairs);
        return finish();
    }
    writable(v);
    current(a.contains("revision") && a.contains("timeline"));
    require(!p.sheet_locked(), "Protected sheet", RETAS_DENIED);
    if (method == "film.assignTrack") {
        fields(a, {"session", "timeline", "revision", "bank", "track", "role"});
        auto source = column(a);
        allow(source);
        const auto& value = a.at("role");
        std::optional<TrackRole> role;
        if (!value.is_null()) {
            fields(value, {"stage", "target", "byNumber"});
            auto& r = role.emplace();
            r.stage = stage_of(value.at("stage"));
            if (value.contains("target") && !value.at("target").is_null()) {
                auto& target = value.at("target");
                fields(target, {"bank", "track"});
                r.target = column(target);
                allow(*r.target);
            }
            r.by_number = value.contains("byNumber") && boolean(value.at("byNumber"));
        }
        p.assign_track(source, role);
    } else if (method == "film.display") {
        if (a.contains("clear")) {
            fields(a, {"session", "timeline", "revision", "clear"});
            require(boolean(a.at("clear")), "Expected clear=true");
            p.clear_displays();
        } else {
            fields(a, {"session", "timeline", "revision", "track", "frame", "stage", "image", "version"});
            auto t = number(a.at("track")), f = number(a.at("frame"));
            require(p.sheet() && t < p.sheet()->data().derived_layers.size() && f < size_t(p.frame_count()),
                    "Invalid exposure");
            auto image = number(a.at("image"));
            auto version = a.contains("version") ? string(a.at("version")) : "";
            auto stage = stage_of(a.at("stage"));
            if (!p.display_as(t, f, stage, image, version)) {
                auto prior = p.display_at(ScoreBank::Derived, t, f);
                require(image ? prior && prior->image == image && prior->stage == stage && prior->version == version
                              : !prior,
                        "Incompatible display substitution", STAR_CONFLICT);
            }
        }
    } else if (method == "project.importDrawing") {
        fields(a, {"session", "timeline", "revision", "bank", "track", "parent", "path", "name"});
        FilmTrack destination;
        if (a.contains("track") || a.contains("bank"))
            destination = column(a);
        else
            require(p.clip_file(), "Loose films require a CLIP folder", STAR_UNSUPPORTED);
        allow(destination);
        auto path = path_of(string(a.at("path")));
        auto name = a.contains("name") ? string(a.at("name"), 255) : utf8(path.stem());
        require(name.find_first_of("/\\") == std::string::npos && name != "." && name != "..", "Invalid film name");
        std::vector<ImportedFilm> add;
        const auto* page = p.drawing_base();
        require(page, "No destination paper", STAR_UNSUPPORTED);
        auto data = read_reference(v, path);
        const auto ext = ascii_lower(utf8(path.extension()));
        if (data.base.width() == page->width() && data.base.height() == page->height() &&
            (data.base.dpi == page->dpi || (!data.dga && ext != ".cel")))
            media::align_film_page(data, *page);
        else {
            auto image = media::material_texture(render_retas_image_base(data, 32, false));
            data = media::fit_film(image, *page, name, p.encoding());
        }
        add.push_back({std::move(name), std::move(data), false, {}});
        out["drawing"] =
            p.add_unexposed(destination, std::move(add), a.contains("parent") ? number(a.at("parent")) : 0).front();
    } else if (method == "film.correction" || method == "film.import") {
        fields(a, {"session", "timeline", "revision", "owner", "stage", "path"});
        auto owner = number(a.at("owner"), UINT64_MAX, 1);
        check_owner(owner);
        auto stage = stage_of(a.at("stage"));
        std::string id;
        if (method == "film.import") {
            auto path = path_of(string(a.at("path")));
            auto data = read_reference(v, path);
            id = p.bind_image(owner, stage, utf8(path.filename()),
                              std::make_shared<const Bytes>(storage_detail::encode_edit_source(data)));
        } else {
            require(!a.contains("path"), "Unexpected path");
            id = p.new_correction(owner, stage);
        }
        out["version"] = film(*p.film_version(id));
    } else if (method == "film.edit") {
        auto op = identifier(a.at("op"));
        if (op == "bind") {
            fields(a, {"session", "timeline", "revision", "op", "owner", "image", "stage"});
            auto owner = number(a.at("owner"), UINT64_MAX, 1);
            check_owner(owner);
            auto id = p.bind_film(owner, number(a.at("image"), UINT64_MAX, 1), stage_of(a.at("stage")));
            out["version"] = film(*p.film_version(id));
        } else {
            auto id = string(a.at("id"));
            auto* found = p.film_version(id);
            current(found != nullptr);
            check_owner(found->owner);
            if (op == "unbind") {
                fields(a, {"session", "timeline", "revision", "op", "id"});
                p.unbind_film(id);
            } else {
                require(op == "update", "Unknown film operation");
                fields(a, {"session", "timeline", "revision", "op", "id", "set"});
                auto& change = a.at("set");
                fields(change, {"primary", "complete", "stage", "person", "name"});
                auto next = *found;
                if (change.contains("person"))
                    next.person = string(change.at("person"), 255, true);
                if (change.contains("name"))
                    next.name = string(change.at("name"), 255, true);
                if (change.contains("primary"))
                    next.primary = boolean(change.at("primary"));
                if (change.contains("complete"))
                    next.complete = boolean(change.at("complete"));
                if (change.contains("stage"))
                    next.stage = stage_of(change.at("stage"));
                p.edit_version(std::move(next));
                out["version"] = film(*p.film_version(id));
            }
        }
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown film operation");
    observe(p, c);
    refresh(v);
    return finish();
}
}  // namespace retas::studio::sdk
