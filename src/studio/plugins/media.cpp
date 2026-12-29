#include "session.hpp"
#include "../paths.hpp"

namespace retas::studio::sdk {
namespace {
Json media_info(const MediaClip& t) {
    return {{"id", t.id},
            {"name", t.name},
            {"audio", t.info.audio},
            {"video", t.info.video()},
            {"seconds", t.info.seconds},
            {"width", t.info.width},
            {"height", t.info.height},
            {"start", t.start},
            {"soundStart", t.sound_start ? Json(*t.sound_start) : Json(nullptr)},
            {"trim", t.trim},
            {"trimFraction", t.trim_fraction},
            {"duration", t.duration},
            {"visible", t.visible},
            {"muted", t.muted},
            {"opacity", t.opacity},
            {"gain", t.gain},
            {"embedded", t.embedded},
            {"locked", t.locked},
            {"view", t.view == MediaView::Subview ? "subview" : "underlay"},
            {"timeline", t.timeline ? Json(*t.timeline) : Json(nullptr)},
            {"rect", {t.x, t.y, t.width, t.height}},
            {"transform", t.transform.m},
            {"replacesSheetAudio", t.replaces_sheet_audio}};
}

void properties(MediaClip& t, const Json& changes, const PluginCaller& c) {
    fields(changes, {"name", "start", "trim", "trimFraction", "duration", "soundStart", "visible", "muted", "opacity",
                     "gain", "view", "rect", "transform", "embedded", "replacesSheetAudio"});
    if (changes.contains("name"))
        t.name = string(changes.at("name"), 255);
    auto integer = [](const Json& value) {
        require(value.is_number_integer(), "Frame must be an integer");
        return int(real(value, -100000000, 100000000));
    };
    if (changes.contains("start"))
        t.start = integer(changes.at("start"));
    if (changes.contains("trim"))
        t.trim = int(number(changes.at("trim"), 100000000));
    if (changes.contains("trimFraction"))
        t.trim_fraction = real(changes.at("trimFraction"), 0, 1);
    if (changes.contains("duration"))
        t.duration = real(changes.at("duration"), 0, t.info.seconds);
    if (changes.contains("soundStart")) {
        const auto& value = changes.at("soundStart");
        if (value.is_null())
            t.sound_start.reset();
        else
            t.sound_start = integer(value);
    }
    if (changes.contains("visible"))
        t.visible = boolean(changes.at("visible"));
    if (changes.contains("muted"))
        t.muted = boolean(changes.at("muted"));
    if (changes.contains("replacesSheetAudio"))
        t.replaces_sheet_audio = boolean(changes.at("replacesSheetAudio"));
    if (changes.contains("opacity"))
        t.opacity = real(changes.at("opacity"), 0, 1);
    if (changes.contains("gain"))
        t.gain = real(changes.at("gain"), 0, 1);
    if (changes.contains("view")) {
        const auto& view = changes.at("view");
        require(view == "subview" || view == "underlay", "Unknown media view");
        t.view = view == "subview" ? MediaView::Subview : MediaView::Underlay;
    }
    if (changes.contains("embedded")) {
        grant(c, STAR_FILE_READ);
        t.embedded = boolean(changes.at("embedded"));
    }
    if (changes.contains("rect")) {
        auto& r = changes.at("rect");
        require(r.is_array() && r.size() == 4, "Expected [x,y,width,height]");
        t.x = real(r[0]);
        t.y = real(r[1]);
        t.width = real(r[2], 0);
        t.height = real(r[3], 0);
    }
    if (changes.contains("transform")) {
        auto& m = changes.at("transform");
        require(m.is_array() && m.size() == 9, "Expected nine transform coefficients");
        for (size_t i = 0; i < 9; ++i)
            t.transform.m[i] = real(m.at(i));
        (void)t.transform.inverse();
    }
}
void source_file(View& v, MediaClip& t, const Json& a) {
    auto file = std::filesystem::absolute(path_of(string(a.at("path")))).lexically_normal();
    require(media_extension(file) && std::filesystem::is_regular_file(std::filesystem::symlink_status(file)),
            "Expected a regular media file");
    MediaInfo info;
    if (v.inspect_media)
        info = v.inspect_media(file);
    else {
        require(a.contains("info"), "Headless media registration needs a probed source description", STAR_UNSUPPORTED);
        auto& source = a.at("info");
        fields(source, {"seconds", "width", "height", "audio"});
        info.seconds = real(source.at("seconds"), 0, 1.e8);
        info.width = unsigned(number(source.at("width"), 65535));
        info.height = unsigned(number(source.at("height"), 65535));
        info.audio = boolean(source.at("audio"));
        require(uint64_t(info.width) * info.height <= 128u * 1024 * 1024, "Invalid media dimensions");
    }
    if (t.id)
        require(t.info.video() == info.video() && t.info.audio == info.audio, "Incompatible media", STAR_CONFLICT);
    t.file = std::move(file);
    t.resource.reset();
    t.local.reset();
    t.info = info;
}
}  // namespace
star::Result Session::State::media(View& v, const PluginCaller& c, const std::string& method, const Json& a) {
    auto& p = v.project;
    auto& media = p.media();
    if (method == "media.get") {
        fields(a, {"session", "id", "offset", "limit", "revision", "timeline"});
        if (a.contains("timeline"))
            current(number(a.at("timeline")) == p.current_timeline());
        if (a.contains("revision") || a.contains("offset"))
            current(number(a.at("revision")) == timing_revision);
        auto& tracks = media.tracks();
        size_t off = a.contains("offset") ? number(a.at("offset"), tracks.size()) : 0;
        size_t end = std::min<size_t>(tracks.size(), off + (a.contains("limit") ? number(a.at("limit"), 512, 1) : 128));
        auto list = Json::array();
        if (a.contains("id")) {
            auto* clip = media.find(number(a.at("id"), UINT64_MAX, 1));
            current(clip != nullptr);
            list.push_back(media_info(*clip));
            end = tracks.size();
        } else
            for (size_t i = off; i < end; ++i)
                list.push_back(media_info(tracks.at(i)));
        return result({{"timeline", p.current_timeline()},
                       {"revision", timing_revision},
                       {"items", std::move(list)},
                       {"total", tracks.size()},
                       {"next", end < tracks.size() ? Json(end) : Json(nullptr)},
                       {"cursor", cursor()}});
    }
    writable(v);
    current(number(a.at("revision")) == timing_revision && number(a.at("timeline")) == p.current_timeline());
    require(!p.sheet_locked(), "Protected sheet", RETAS_DENIED);
    uint64_t id{};
    if (method == "media.add") {
        fields(a, {"session", "timeline", "revision", "path", "info", "set", "pageOnly"});
        MediaClip clip;
        source_file(v, clip, a);
        if (a.contains("pageOnly") && boolean(a.at("pageOnly")))
            clip.timeline = p.current_timeline();
        if (a.contains("set"))
            properties(clip, a.at("set"), c);
        id = media.add(std::move(clip));
    } else {
        id = number(a.at("id"), UINT64_MAX, 1);
        auto* prior = media.find(id);
        current(prior != nullptr);
        require(!prior->locked || method == "media.protect", "Protected clip", RETAS_DENIED);
        if (method == "media.remove") {
            fields(a, {"session", "timeline", "revision", "id"});
            for (size_t i = 0; i < p.timeline_count(); ++i)
                require(!p.timeline_stage(i).video(id), "Remove the stage video node first", STAR_CONFLICT);
            media.remove(id);
        } else {
            auto next = *prior;
            if (method == "media.update") {
                fields(a, {"session", "timeline", "revision", "id", "set"});
                properties(next, a.at("set"), c);
            } else if (method == "media.protect") {
                fields(a, {"session", "timeline", "revision", "id", "locked"});
                next.locked = boolean(a.at("locked"));
            } else if (method == "media.relink") {
                fields(a, {"session", "timeline", "revision", "id", "path", "info"});
                source_file(v, next, a);
            } else
                throw Error(STAR_UNSUPPORTED, "Unknown media edit");
            media.update(std::move(next));
        }
    }
    observe(p, c);
    if (v.media_changed)
        v.media_changed();
    else
        refresh(v);
    return result(
        {{"timeline", p.current_timeline()}, {"revision", timing_revision}, {"id", id}, {"cursor", cursor()}});
}
}  // namespace retas::studio::sdk
