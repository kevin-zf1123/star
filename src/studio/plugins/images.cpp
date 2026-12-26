#include "session.hpp"

namespace retas::studio::sdk {
star::Result Session::State::image(View& v, const PluginCaller& caller, const std::string& method, const Json& a) {
    poll_jobs();
    if (method == "image.apply") {
        fields(a, {"session", "job"});
        auto it = jobs.find(identifier(a.at("job")));
        current(it != jobs.end() && same(it->second->owner, caller));
        auto& j = *it->second;
        require(j.image.has_value(), "Not an image preview");
        grant(caller, j.image->grants);
        require(j.ready.has_value(), "Image still processing", STAR_BUSY);
        if (!*j.ready)
            return *j.ready;
        // No caller-supplied pixels, rectangle or stamps are accepted at apply time.
        // Document rechecks all targets and records one history entry.
        auto changed = document(v, caller, "document.edit", j.image->edit, j.ready->packet.data);
        if (changed)
            jobs.erase(it);
        return changed;
    }
    fields(a, {"session", "plugin", "id", "version", "target", "x", "y", "width", "height", "parameters", "inputs",
               "surface"});
    auto item = lookup(v, caller, a);
    require(item.grant == STAR_FILTERS, "Expected an image provider");
    require(jobs.size() < 4, "Job limit", STAR_LIMIT);
    auto params = a.value("parameters", Json::object());
    require(params.is_object(), "Expected image parameters");
    auto surface = a.value("surface", item.kind == "renderer" ? "composite" : "plane");
    Json rect = {{"x", a.at("x")}, {"y", a.at("y")}, {"width", a.at("width")}, {"height", a.at("height")}};
    auto read = rect;
    read["target"] = a.at("target");
    read["surface"] = surface;
    auto pixels = document(v, caller, "document.read", read, {});
    const auto bytes = pixels.packet.data.size();
    Json input = rect;
    input["format"] = "rgba8";
    input["surface"] = surface;
    input["parameters"] = std::move(params);
    input["sources"] = Json::array();
    if (item.kind == "generator")
        pixels.packet.data.clear();
    else
        input["sources"].push_back({{"offset", 0},
                                    {"bytes", bytes},
                                    {"width", a.at("width")},
                                    {"height", a.at("height")},
                                    {"surface", surface}});
    rect["op"] = "pixels";
    rect["offset"] = 0;
    Json edit = {{"target", a.at("target")}, {"label", item.title}, {"operations", Json::array({rect})}};
    unsigned required = STAR_FILTERS | STAR_DOCUMENT_READ;
    if (a.contains("inputs")) {
        grant(caller, STAR_TIMELINE_READ);
        required |= STAR_TIMELINE_READ;
        require(item.kind != "generator", "Generator cannot read additional sources");
        const auto& inputs = a.at("inputs");
        auto frames = document(v, caller, "document.capture", inputs, {});
        auto snapshot = parse(frames.packet.json);
        auto& blob = pixels.packet.data;
        require(blob.size() <= STAR_DATA_LIMIT - frames.packet.data.size(), "Source byte limit", STAR_LIMIT);
        for (auto& source : snapshot.at("sources")) {
            auto meta = source;
            meta.erase("target");
            meta["offset"] = blob.size() + number(source.at("offset"));
            input["sources"].push_back(std::move(meta));
        }
        blob.insert(blob.end(), frames.packet.data.begin(), frames.packet.data.end());
        edit["inputs"] = std::move(snapshot);
    }
    if (item.kind == "blend") {
        const auto& sources = input.at("sources");
        require(sources.size() == 2 && sources.back().at("width") == a.at("width") &&
                    sources.back().at("height") == a.at("height"),
                "Blend requires two matching tiles");
    }
    auto start = job(v, caller, "job.start",
                     {{"plugin", item.plugin}, {"id", item.id}, {"version", item.version}, {"input", std::move(input)}},
                     pixels.packet.data);
    auto id = parse(start.packet.json).at("job").get<std::string>();
    jobs.at(id)->image = ImageEdit{std::move(edit), bytes, required};
    return start;
}
}  // namespace retas::studio::sdk
