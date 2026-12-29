#include "session.hpp"
#include "../paths.hpp"
#include "../project/labels.hpp"
#include "../../io/cel/edit_source.hpp"
#include "../../canvas/raster/native_storage.hpp"

namespace retas::studio::sdk {
namespace {
Json paper_info(const Project& p) {
    Json page = nullptr, gates = nullptr;
    if (auto& r = p.clip_paper(); r)
        page = {{"name", r->name},
                {"rgb", p.paper_color()},
                {"color", r->color},
                {"visible", r->visible},
                {"opacity", r->opacity}};
    if (auto& r = p.animation_paper(); r)
        gates = {{"width", r->width},
                 {"height", r->height},
                 {"drawingWidth", r->drawing_width},
                 {"drawingHeight", r->drawing_height},
                 {"offsetX", r->offset_x},
                 {"offsetY", r->offset_y},
                 {"margins", r->margins},
                 {"safe", r->safe},
                 {"anchor", r->anchor},
                 {"drawing", r->drawing},
                 {"action", r->action},
                 {"show", r->show},
                 {"showAction", r->show_action},
                 {"designation", r->designation}};
    auto& anchors = p.paper_alignment();
    return {{"paper", page},
            {"frames", gates},
            {"alignment",
             {{"light", unsigned(anchors.light)},
              {"image", unsigned(anchors.image)},
              {"video", unsigned(anchors.video)},
              {"track", unsigned(anchors.track)}}}};
}
void set_paper(View& v, const Json& a) {
    fields(a, {"session", "revision", "timeline", "paper", "frames", "alignment"});
    auto& p = v.project;
    auto page = p.clip_paper();
    auto frames = p.animation_paper();
    auto anchors = p.paper_alignment();
    require(a.contains("paper") || a.contains("frames") || a.contains("alignment"), "Empty paper settings");
    if (a.contains("paper")) {
        auto& changes = a.at("paper");
        if (changes.is_null())
            page.reset();
        else {
            fields(changes, {"name", "visible", "opacity", "rgb", "color"});
            if (!page)
                page.emplace();
            if (changes.contains("name"))
                page->name = string(changes.at("name"), 255);
            if (changes.contains("visible"))
                page->visible = boolean(changes.at("visible"));
            if (changes.contains("opacity"))
                page->opacity = unsigned(number(changes.at("opacity"), 256));
            if (changes.contains("rgb")) {
                require(!changes.contains("color"), "Choose RGB or 32-bit channels");
                auto rgb = number(changes.at("rgb"), 0xffffff);
                for (unsigned i = 0; i < 3; ++i)
                    page->color[i] = uint32_t((rgb >> (16 - 8 * i)) & 255u) * 0x01010101u;
            } else if (changes.contains("color")) {
                auto& rgb = changes.at("color");
                require(rgb.is_array() && rgb.size() == 3, "Expected 3 paper channels");
                for (unsigned i = 0; i < 3; ++i)
                    page->color[i] = uint32_t(number(rgb[i], UINT32_MAX));
            }
        }
    }
    if (a.contains("frames")) {
        auto& f = a.at("frames");
        if (f.is_null())
            frames.reset();
        else {
            fields(f, {"width", "height", "drawingWidth", "drawingHeight", "offsetX", "offsetY", "margins", "safe",
                       "anchor", "drawing", "action", "show", "showAction", "designation"});
            if (!frames)
                frames.emplace();
            auto dimension = [&](const char* k, double& x) {
                if (f.contains(k))
                    x = real(f.at(k), -65535, 65535);
            };
            auto flag = [&](const char* k, bool& x) {
                if (f.contains(k))
                    x = boolean(f.at(k));
            };
            auto edges = [&](const char* k, auto& dest) {
                if (!f.contains(k))
                    return;
                auto& values = f.at(k);
                require(values.is_array() && values.size() == 4, "Expected four margins");
                for (size_t i = 0; i < 4; ++i)
                    dest[i] = real(values[i], -65535, 65535);
            };
            dimension("width", frames->width);
            dimension("height", frames->height);
            dimension("drawingWidth", frames->drawing_width);
            dimension("drawingHeight", frames->drawing_height);
            dimension("offsetX", frames->offset_x);
            dimension("offsetY", frames->offset_y);
            edges("margins", frames->margins);
            edges("safe", frames->safe);
            flag("drawing", frames->drawing);
            flag("action", frames->action);
            flag("show", frames->show);
            flag("showAction", frames->show_action);
            if (f.contains("anchor"))
                frames->anchor = unsigned(number(f.at("anchor"), 8));
            if (f.contains("designation"))
                frames->designation = unsigned(number(f.at("designation"), 1));
            require(frames->valid(), "Invalid animation paper");
        }
    }
    if (a.contains("alignment")) {
        auto& cfg = a.at("alignment");
        fields(cfg, {"light", "image", "video", "track"});
        if (cfg.contains("light"))
            anchors.light = PaperAnchor(number(cfg.at("light"), 8));
        if (cfg.contains("image"))
            anchors.image = PaperAnchor(number(cfg.at("image"), 8));
        if (cfg.contains("video"))
            anchors.video = PaperAnchor(number(cfg.at("video"), 8));
        if (cfg.contains("track"))
            anchors.track = PaperAnchor(number(cfg.at("track"), 8));
    }
    if (page != p.clip_paper()) {
        if (v.paper_changed && p.sheet())
            v.paper_changed(std::move(page));
        else
            p.set_paper(std::move(page));
    }
    if (frames != p.animation_paper())
        p.animation_paper(std::move(frames));
    if (anchors != p.paper_alignment())
        p.set_paper_alignment(anchors);
}
template <class T> std::future<star::Result> publication(std::future<T> write, std::string format) {
    return std::async(std::launch::async, [job = std::move(write), format = std::move(format)]() mutable {
        return checked([&] {
            (void)job.get();
            return result({{"format", format}, {"published", true}});
        });
    });
}
void export_snapshot(View& v, const PluginCaller& c, const Json& a, PendingJob& job) {
    auto& p = v.project;
    auto path = std::filesystem::absolute(path_of(string(a.at("path")))).lexically_normal();
    auto fmt = identifier(a.at("format"));
    require(std::filesystem::symlink_status(path).type() == std::filesystem::file_type::not_found, "Destination exists",
            STAR_CONFLICT);
    auto ext = ascii_lower(utf8(path.extension()));
    if (fmt == "png" || fmt == "native" || fmt == "spider") {
        grant(c, STAR_DOCUMENT_READ);
        fields(a, {"session", "target", "format", "path"});
        if (fmt == "png")
            job.worker = publication(p.export_png(p.active_id(), path), fmt);
        else if (fmt == "native")
            job.worker = publication(p.save_async(p.active_id(), path), fmt);
        else {
            for (auto& l : p.active().document->data.layers)
                require(!l.provider_object || (c.has(STAR_STORAGE) && l.provider_object->owner == c.origin),
                        "Private provider object", RETAS_DENIED);
            job.worker = publication(p.publish_spider(path, false), fmt);
        }
        return;
    }
    grant(c, STAR_TIMELINE_READ);
    require(p.sheet(), "Missing sheet", STAR_UNSUPPORTED);
    if (fmt == "sxf" || fmt == "xdts") {
        fields(a, {"session", "timeline", "revision", "format", "path", "bank"});
        if (fmt == "sxf") {
            require(ext == ".sxf", "Expected SXF output");
            grant(c, STAR_FILE_READ);
            job.worker = publication(p.save_sheet_async(path), fmt);
        } else {
            require(ext == ".xdts", "Expected XDTS output");
            auto bank = bank_of(a.at("bank"));
            auto bytes =
                export_xdts(*p.sheet(), bank, p.encoding(), p.sheet()->exchange_source(bank), utf8(path.stem()));
            job.worker = std::async(std::launch::async, [path, bytes = std::move(bytes)] {
                return checked([&] {
                    storage_detail::write_new_checked(path, bytes, {});
                    return result({{"format", "xdts"}, {"published", true}});
                });
            });
        }
        return;
    }
    fields(a, {"session", "timeline", "revision", "format", "path", "bank", "tracks"});
    grant(c, STAR_DOCUMENT_READ | STAR_FILE_READ);
    if (p.production())
        grant(c, STAR_PRODUCTION_READ);
    for (auto& d : p.drawings())
        for (auto& l : d.document->data.layers)
            require(!l.provider_object || (c.has(STAR_STORAGE) && l.provider_object->owner == c.origin),
                    "Private provider object", RETAS_DENIED);
    auto bank = bank_of(a.at("bank"));
    if (fmt == "clip") {
        require(!a.contains("tracks") && ext == ".clip", "Expected CLIP output");
        job.worker = publication(p.publish_clip(path, bank, false), fmt);
    } else if (fmt == "cut") {
        if (a.contains("tracks")) {
            auto& tracks = a.at("tracks");
            require(tracks.is_array() && !tracks.empty() && tracks.size() <= 512, "Invalid export tracks");
            FilmSelection selected;
            for (auto& t : tracks) {
                fields(t, {"bank", "track"});
                selected.insert(p.film_track(bank_of(t.at("bank")), number(t.at("track"))));
            }
            job.worker = publication(p.export_tracks(path, bank, selected), fmt);
        } else
            job.worker = publication(p.publish_cut(path, bank), fmt);
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown export format");
}
}  // namespace

star::Result Session::State::project_data(View& v, const PluginCaller& c, const std::string& method, const Json& a) {
    auto& p = v.project;
    if (method == "project.info") {
        fields(a, {"session"});
        Json out = {
            {"name", p.cut_name()},         {"modified", p.modified()},        {"workTimeMs", p.work_time_ms()},
            {"packed", p.packed()},         {"clip", p.clip_file()},           {"spider", p.spider_file()},
            {"folder", p.folder_project()}, {"timelines", p.timeline_count()}, {"drawings", p.drawings().size()},
            {"editable", p.editable()}};
        if (auto* page = p.drawing_base()) {
            out["width"] = page->width();
            out["height"] = page->height();
            out["dpi"] = page->dpi;
        }
        if (c.has(STAR_FILE_READ)) {
            out["source"] = utf8(p.source_path());
            out["sheet"] = utf8(p.sheet_path());
            if (c.has(STAR_PRODUCTION_READ))
                out["ats"] = utf8(p.production_path());
        }
        return result(out);
    }
    if (method == "project.locate") {
        fields(a, {"session", "drawing", "bank"});
        auto id = number(a.at("drawing"), UINT64_MAX, 1);
        auto& d = p.drawing(id);
        auto opt = [](auto x) { return x ? Json(*x) : Json(nullptr); };
        Json out = {{"drawing", id},
                    {"generation", p.key(id).generation},
                    {"previous", opt(p.neighbor(id, -1))},
                    {"next", opt(p.neighbor(id, 1))},
                    {"reference", d.reference_only},
                    {"pinned", bool(d.pinned)},
                    {"modified", d.document->modified()},
                    {"width", d.document->data.base.width()},
                    {"height", d.document->data.base.height()},
                    {"dpi", d.document->data.base.dpi}};
        if (c.has(STAR_TIMELINE_READ)) {
            auto where = p.locate(id, a.contains("bank") ? bank_of(a.at("bank")) : v.bank);
            out["position"] =
                where ? Json{{"bank", bank_name(where->bank)}, {"track", where->track}, {"frame", where->frame}}
                      : Json(nullptr);
        }
        if (c.has(STAR_FILE_READ) && !p.packed())
            out["file"] = utf8(d.document->path);
        return result(out);
    }
    if (method == "project.paper") {
        fields(a, {"session", "timeline", "revision"});
        if (a.contains("revision"))
            current(number(a.at("revision")) == timing_revision);
        if (a.contains("timeline"))
            current(number(a.at("timeline")) == p.current_timeline());
        auto info = paper_info(p);
        info["timeline"] = p.current_timeline();
        info["revision"] = timing_revision;
        return result(info);
    }
    writable(v);
    if (method == "project.export") {
        require(jobs.size() < 4, "Job limit", STAR_LIMIT);
        if (a.contains("target")) {
            grant(c, STAR_DOCUMENT_READ);
            current(p.active_id() && !p.blank() && a.at("target") == target(p, p.active_id()));
        } else {
            grant(c, STAR_TIMELINE_READ);
            current(number(a.at("revision")) == timing_revision && number(a.at("timeline")) == p.current_timeline());
            require(a.at("format") != "png" && a.at("format") != "native" && a.at("format") != "spider",
                    "A drawing target is required");
        }
        auto entry = std::make_unique<PendingJob>();
        entry->owner = c;
        entry->access = Clock::now();
        entry->publishing = true;
        auto id = std::to_string(++next_job);
        export_snapshot(v, c, a, *entry);
        jobs.emplace(id, std::move(entry));
        return result({{"job", id}});
    }
    if (method == "project.editPicture") {
        fields(a, {"session", "target"});
        current(p.active_id() && !p.blank() && a.at("target") == target(p, p.active_id()));
        require(p.edit_picture(p.active_id()), "This picture cannot be edited", STAR_UNSUPPORTED);
        // Materialization can keep the same drawing ID and history generation.
        // Invalidate both the catalogue and all outstanding drawing targets.
        ++replacements;
        observe(p, c);
        refresh(v);
        return result({{"target", target(p, p.active_id())}});
    }
    current(number(a.at("revision")) == timing_revision && number(a.at("timeline")) == p.current_timeline());
    require(!p.sheet_locked(), "Protected sheet", RETAS_DENIED);
    Json out = Json::object();
    if (method == "project.setPaper") {
        set_paper(v, a);
        out = paper_info(p);
    } else if (method == "project.importSheet") {
        fields(a, {"session", "timeline", "revision", "path", "bank", "table"});
        auto b = bank_of(a.at("bank"));
        require(p.sheet() && p.sheet()->protection().tracks.empty(), "Missing or protected sheet", RETAS_DENIED);
        auto file = path_of(string(a.at("path")));
        require(std::filesystem::is_regular_file(std::filesystem::symlink_status(file)), "Expected an XDTS file");
        auto buffer = read_packet_file(file, STAR_DATA_LIMIT);
        XdtsSource source{Bytes(buffer.begin(), buffer.end()), a.contains("table") ? number(a.at("table")) : 0};
        p.import_sheet(source, b);
        if (!v.unbound) {
            v.frame = std::min(v.frame, size_t(p.frame_count() - 1));
            v.track = std::min(v.track, layers(p.sheet()->data(), v.bank).size() - 1);
            if (v.seek)
                v.seek({v.bank, v.track, v.frame});
            else
                p.seek(v.bank, v.track, v.frame);
        }
    } else if (method == "project.updatePin") {
        fields(a, {"session", "timeline", "revision", "drawing", "path", "version"});
        auto id = number(a.at("drawing"), UINT64_MAX, 1);
        auto& pin = p.drawing(id).pinned;
        require(bool(pin), "Expected a pinned drawing");
        require(!v.desktop || v.update_pin, "A reference check is pending", STAR_BUSY);
        require(a.contains("path") == a.contains("version"), "A replacement needs both path and version");
        if (a.contains("path")) {
            auto data = read_reference(v, path_of(string(a.at("path"))));
            require(data.dga == p.drawing(id).document->data.dga, "Incompatible replacement");
            auto bytes = std::make_shared<const Bytes>(storage_detail::encode_edit_source(data));
            current(p.notify_version(id, {pin->asset, number(a.at("version"), UINT64_MAX, 1), std::move(bytes)}));
        }
        auto next = v.update_pin ? v.update_pin(id) : p.update_pin(id);
        require(next != 0, "Reference update unavailable", STAR_BUSY);
        if (!v.update_pin)
            pin_replaced(id, next);
        out["drawing"] = next;
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown project method");
    observe(p, c);
    refresh(v);
    out["timeline"] = p.current_timeline();
    out["revision"] = timing_revision;
    return result(out);
}
}  // namespace retas::studio::sdk
