#include "sdk_fixture.hpp"
namespace {
constexpr auto inspector = "studio.sample.sheet";
constexpr auto bank = ScoreBank::Derived;
Project short_cut(bool vector = false) {
    CutSpec spec;
    spec.width = 32;
    spec.height = 24;
    spec.tracks = 2;
    spec.frames = 24;
    spec.drawings = 4;
    spec.hold = 2;
    spec.vector = vector;
    auto p = Project::create_cut(spec);
    p.mark_blank(bank, 0, 8);
    p.seek(bank, 0, 0);
    return p;
}
Json provider(std::string plugin, std::string id) {
    return {{"plugin", plugin}, {"id", id}, {"version", 1}};
}
star::Result terminal(Fixture& f, Json job, bool metadata = false) {
    job["metadataOnly"] = metadata;
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (;;) {
        auto reply = f.call("job.poll", job);
        if (Json::parse(reply.packet.json).at("state") != "running")
            return reply;
        require(std::chrono::steady_clock::now() < until, "image timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
void images(Fixture& f, const fs::path& probe, const fs::path& dir) {
    auto preview = [&](const char* name) {
        auto request = ref(name);
        request.update(Json{{"x", 0}, {"y", 0}, {"width", 4}, {"height", 3}, {"target", f.target()}});
        return request;
    };
    auto key = f.target();
    auto job = f.get("image.start", preview("checker"));
    auto changed = Json{{"version", 1}, {"values", {{"lightSquare", "#2162B4"}}}}.dump();
    f.plugins.configure({{sample, changed}});
    auto meta = terminal(f, job, true);
    require(meta.packet.data.empty() && Json::parse(meta.packet.json).at("bytes") == 48, "metadata-only poll");
    auto seen = terminal(f, job);
    require(seen.packet.data.size() == 48 && seen.packet.data[0] == 232 && seen.packet.data[3] == 255 &&
                f.target() == key,
            "running generator lost its settings snapshot");
    auto second = f.get("image.start", preview("checker"));
    auto new_pixels = terminal(f, second).packet.data;
    require(new_pixels.size() == 48 && new_pixels.at(0) == 0x21 && new_pixels.at(1) == 0x62 && new_pixels.at(2) == 0xb4,
            "new generator did not use the updated setting");
    f.get("job.release", second);
    f.plugins.configure({});
    f.caller.grants = STAR_JOBS;
    f.get("job.poll", job, RETAS_DENIED);
    f.caller.grants = STAR_FILTERS | STAR_JOBS | STAR_DOCUMENT_READ;
    f.get("image.apply", job, RETAS_DENIED);
    f.caller.grants = ~0u;
    f.get("image.apply", job);
    require(f.target() != key && f.project.active().document->data.active_plane()->raster->pixel(0, 0).r == 232 * 257,
            "apply generator");
    f.get("image.apply", job, RETAS_STALE);
    auto filter = f.get("image.start", preview("negative"));
    auto pixels = terminal(f, filter);
    require(pixels.packet.data.size() == 48 && pixels.packet.data[0] == 23, "inverted pixels");
    auto renderer = f.get("image.start", preview("gray"));
    require(terminal(f, renderer).packet.data.size() == 48, "composite rendering");
    f.get("job.release", renderer);
    f.command("opacity", {{"value", 17}});
    f.get("image.apply", filter, RETAS_STALE);
    f.get("job.release", filter);
    auto blend = preview("average");
    f.get("image.start", blend, RETAS_INVALID);
    auto source = Json{{"bank", "derived"}, {"track", 0},  {"frame", 2}, {"x", 0}, {"y", 0},
                       {"width", 4},        {"height", 3}, {"halo", 0}};
    auto inputs = Json{
        {"revision", f.get("project.get").at("timingRevision")}, {"timeline", 0}, {"sources", Json::array({source})}};
    blend["inputs"] = inputs;
    f.caller.grants = STAR_FILTERS | STAR_JOBS | STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE;
    f.get("image.start", blend, RETAS_DENIED);
    f.caller.grants = ~0u;
    auto mixing = f.get("image.start", blend);
    auto average = terminal(f, mixing);
    require(average.packet.data.size() == 48 && average.packet.data.at(3) == 128, "blend with transparent frame");
    auto id = *f.project.resolve(bank, 0, 2);
    auto& doc = *f.project.drawing(id).document;
    auto before = doc.data;
    doc.data.layers.front().common.opacity = 12;
    doc.commit(std::move(before), "Other drawing");
    f.get("image.apply", mixing, RETAS_STALE);
    f.get("job.release", mixing);
    auto again = f.get("image.start", blend);
    (void)terminal(f, again);
    f.get("image.apply", again);
    require(f.project.active().document->data.active_plane()->raster->pixel(0, 0).a == 128 * 257,
            "blend result missing");
    auto path = (dir / "provider.srgb").string();
    auto file = ref("rgba");
    file["path"] = path;
    f.get("file.export", file);
    require(f.get("file.probe", file).at("confidence") == 1, "file signature");
    auto small = ref("small");
    small["path"] = path;
    small["maxWidth"] = 8;
    small["maxHeight"] = 8;
    auto thumb = f.call("file.thumbnail", small);
    require(thumb.packet.data.size() == 8 * 6 * 4 && thumb.packet.data.at(3) == 128, "thumbnail dimensions or pixels");
    small["maxHeight"] = 0;
    f.get("file.thumbnail", small, RETAS_INVALID);
    small["maxHeight"] = 8;
    small["metadataOnly"] = true;
    require(f.call("file.thumbnail", small).packet.data.empty(), "thumbnail metadata");
    small.erase("metadataOnly");
    f.plugins.scan(probe);
    f.plugins.enable("test.observer", ~0u);
    auto wrong = preview("wrongSize");
    wrong["plugin"] = "test.observer";
    auto bad = f.get("image.start", wrong);
    require(Json::parse(terminal(f, bad).packet.json).at("state") == "failed", "invalid result marked complete");
    f.get("image.apply", bad, RETAS_INVALID);
    f.get("job.release", bad);
    small.update(provider("test.observer", "badThumb"));
    f.get("file.thumbnail", small, RETAS_INVALID);
}
void services(Fixture& f, const fs::path& observer) {
    constexpr auto module = "studio.sample.pipeline";
    f.plugins.disable(sample);
    refused([&] { f.plugins.enable(module, ~0u); }, "missing service accepted");
    f.plugins.enable(sample, ~0u);
    f.plugins.enable(module, ~0u);
    auto query = provider(module, "inks");
    query["limit"] = 1;
    auto first = f.get("resources.list", query);
    require(first.at("items").size() == 1 && !first.at("next").is_null(), "resource page");
    query["cursor"] = first.at("next");
    query["revision"] = first.at("revision");
    auto second = f.get("resources.list", query);
    require(second.at("items").front().at("key") == "between", "resource cursor");
    auto read = provider(module, "inks");
    read["revision"] = first.at("revision");
    read["key"] = "between";
    require(f.call("resources.read", read).packet.data == std::vector<uint8_t>({41, 109, 206, 255}), "resource data");
    read["revision"] = "old";
    f.get("resources.read", read, RETAS_STALE);
    auto report = provider(module, "report");
    report["input"] = Json::object();
    require(f.get("services.call", report) == f.stats(), "cross-plugin statistics");
    f.plugins.disable(sample);
    f.get("services.call", report, STAR_UNSUPPORTED);
    f.plugins.enable(sample, ~0u);
    require(f.get("services.call", report) == f.stats(), "reloaded service");
    auto checks = provider(module, "exposures");
    f.caller.grants = STAR_SERVICES;
    f.get("checks.run", checks, RETAS_DENIED);
    f.caller.grants = ~0u;
    auto diagnostics = f.get("checks.run", checks);
    require(diagnostics.at("findings").front().at("cell").at("frame") == 8, "incorrect finding location");
    auto proof = provider(module, "proof");
    auto target = f.target();
    auto plan = f.get("workflow.plan", proof);
    require(f.target() == target && plan.at("steps").size() == 2, "workflow planned an edit eagerly");
    proof["options"] = {{"opacity", 150}};
    f.get("workflow.plan", proof, RETAS_INVALID);
    f.caller.grants = unsigned(RETAS_COMMANDS) | STAR_SERVICES | STAR_DOCUMENT_READ;
    f.get("actions.run", plan, RETAS_DENIED);
    f.caller.grants = ~0u;
    require(f.target() == target, "workflow elevated the caller");
    f.get("actions.run", plan);
    require(f.project.active().document->data.layers.front().common.opacity == 60, "approved steps did not execute");
    Temporary lab;
    auto bytes = read_file(observer / "observer.retas-plugin.json");
    auto probe = Json::parse(bytes.begin(), bytes.end());
    auto file = probe.at("library").get<std::string>();
    fs::copy_file(observer / file, lab.path / file);
    auto save = [&](const char* plugin, Json deps) {
        Json schema = {
            {"abi", 2},
            {"id", plugin},
            {"title", plugin},
            {"library", file},
            {"requires", deps},
            {"capabilities", {"services"}},
            {"contributes",
             Json::array({{{"kind", "service"}, {"id", "request"}, {"public", true}, {"title", "Forward"}}})}};
        auto text = schema.dump();
        write_file_atomic(lab.path / (std::string(plugin) + ".retas-plugin.json"), Bytes(text.begin(), text.end()));
    };
    auto needA = provider("a", "request"), needB = provider("b", "request");
    save("a", Json::array({needB}));
    save("b", Json::array({needA}));
    f.plugins.scan(lab.path);
    refused([&] { f.plugins.enable("a", ~0u); }, "cycle A activated");
    refused([&] { f.plugins.enable("b", ~0u); }, "cycle B activated");
    save("a", Json::array());
    needA["version"] = 2;
    save("b", Json::array({needA}));
    f.plugins.scan(lab.path);
    f.plugins.enable("a", ~0u);
    refused([&] { f.plugins.enable("b", ~0u); }, "incompatible service version activated");
    needA["version"] = 1;
    save("b", Json::array({needA}));
    f.plugins.scan(lab.path);
    f.plugins.enable("a", ~0u);
    f.plugins.enable("b", ~0u);
    auto nested = [&](Json item, Json input) {
        item["input"] = input;
        item["session"] = f.token;
        return Json{{"method", "services.call"}, {"params", item}};
    };
    Json again = nested(needA, Json{{"method", "project.get"}, {"params", Json::object()}});
    needA["input"] = nested(needB, again);
    f.get("services.call", needA, STAR_BUSY);
    needA["input"] = {{"method", "document.get"}, {"params", {{"session", f.token}}}};
    f.get("services.call", needA, RETAS_DENIED);
    auto out_of_range = provider("a", "request");
    out_of_range["optional"] = true;
    out_of_range["ranges"] = Json::array({{{"minimum", "2.0"}}});
    save("b", Json::array({out_of_range}));
    f.plugins.scan(lab.path);
    f.plugins.enable("a", ~0u);
    f.plugins.enable("b", ~0u);
    needB["input"] = again;
    f.get("services.call", needB, STAR_UNSUPPORTED);
    out_of_range["ranges"].push_back({{"minimum", "1.0"}, {"maximum", "1.1"}});
    save("b", Json::array({out_of_range}));
    f.plugins.scan(lab.path);
    f.plugins.enable("a", ~0u);
    f.plugins.enable("b", ~0u);
    require(f.get("services.call", needB).at("session") == f.token, "compatible optional service unavailable");
    write_file_atomic(lab.path / "invalid.retas-plugin.json", Bytes{123});
    refused([&] { f.plugins.scan(lab.path); }, "invalid scan accepted");
    needA["input"] = {{"method", "project.get"}, {"params", Json::object()}};
    require(f.get("services.call", needA).at("session") == f.token, "failed rescan unloaded active provider");
}
void streams(Fixture& f, const fs::path& dir) {
    constexpr auto module = "studio.sample.media";
    f.plugins.enable(module, ~0u);
    auto open = provider(module, "wave");
    auto path = dir / "guide.wav";
    open.update(Json{{"path", path.string()},
                     {"mode", "encode"},
                     {"spec", {{"media", "audio"}, {"format", "pcm_s16le"}, {"channels", 2}, {"rate", 48000}}}});
    f.caller.grants = STAR_FORMATS | STAR_FILE_READ;
    f.get("stream.open", open, RETAS_DENIED);
    f.caller.grants = ~0u;
    auto stream = f.get("stream.open", open).at("stream");
    auto close = Json{{"stream", stream}};
    Json block = {{"stream", stream}, {"pts", 0}, {"samples", 4096}};
    std::vector<uint8_t> samples(4096 * 4);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i] = uint8_t(i);
    f.call("stream.write", block, {1, 2, 3}, RETAS_INVALID);
    f.call("stream.write", block, samples);
    f.call("stream.write", block, samples, RETAS_INVALID);
    block["pts"] = 4096;
    block["samples"] = 1;
    f.call("stream.write", block, {22, 33, 44, 55});
    require(!fs::exists(path), "unfinalized audio published");
    f.caller.origin = "client:another";
    f.get("stream.close", close, RETAS_STALE);
    f.caller.origin = "client:fixture";
    auto written = f.get("stream.close", close);
    require(written.at("packets") == 2 && fs::file_size(path) == 44 + samples.size() + 4, "wrong WAVE length");
    auto bytes = read_file(path);
    require(bytes.at(40) == 4 && bytes.at(41) == 64 && bytes.at(22) == 2, "WAVE header missing");
    f.get("stream.open", open, STAR_CONFLICT);
    open.erase("spec");
    open["mode"] = "decode";
    auto reader = f.get("stream.open", open);
    require(reader.at("spec").at("rate") == 48000, "WAVE rate");
    Json next = {{"stream", reader.at("stream")}, {"binary", true}};
    f.plugins.configure({{module, R"({"version":1,"values":{"blockFrames":1024}})"}});
    auto packet = f.call("stream.read", next);
    require(packet.packet.data == samples && Json::parse(packet.packet.json).at("pts") == 0, "PCM samples");
    auto tail = f.call("stream.read", next);
    require(tail.packet.data == std::vector<uint8_t>({22, 33, 44, 55}) &&
                Json::parse(tail.packet.json).at("pts") == 4096,
            "PCM tail");
    require(f.get("stream.read", next).at("state") == "end", "stream EOF");
    f.get("stream.close", {{"stream", reader.at("stream")}});
    auto current_stream = f.get("stream.open", open);
    auto current_packet = f.call("stream.read", {{"stream", current_stream.at("stream")}, {"binary", true}});
    require(current_packet.packet.data.size() == 1024 * 4, "new stream did not use current settings");
    f.get("stream.close", {{"stream", current_stream.at("stream")}});
    f.plugins.configure({});
    fs::resize_file(path, 42);
    f.get("stream.open", open, STAR_UNSUPPORTED);
    auto movie = dir / "cut.srv";
    auto spec = Json{{"media", "video"}, {"format", "rgba8"}, {"width", 32}, {"height", 24}, {"rate", 24}};
    auto output = provider(module, "frames");
    output.update(Json{{"path", movie.string()}, {"spec", spec}, {"mode", "encode"}});
    output["spec"]["width"] = 32768;
    output["spec"]["height"] = 32768;
    f.get("stream.open", output, STAR_LIMIT);
    output["spec"] = spec;
    auto source = Json{{"bank", "derived"},
                       {"track", 0},
                       {"frame", 0},
                       {"timeline", 0},
                       {"revision", f.get("project.get").at("timingRevision")}};
    auto start = [&] {
        auto handle = f.get("stream.open", output).at("stream");
        auto frame = Json{{"stream", handle}, {"samples", 1}, {"pts", 0}, {"source", source}};
        auto stale = frame;
        stale["source"]["revision"] = 0;
        f.get("stream.write", stale, RETAS_STALE);
        f.get("stream.write", frame);
        return Json{{"stream", handle}};
    };
    auto changed = start();
    f.command("opacity", {{"value", 41}});
    f.get("stream.close", changed, RETAS_STALE);
    require(!fs::exists(movie), "export published a stale drawing");
    auto retimed = start();
    f.project.mark_blank(bank, 0, 12);
    f.get("stream.close", retimed, RETAS_STALE);
    require(!fs::exists(movie), "export published stale timing");
    source["revision"] = f.get("project.get").at("timingRevision");
    auto dropped = start();
    f.get("stream.cancel", dropped);
    require(!fs::exists(movie), "cancellation published a file");
    auto raced = start();
    write_file_atomic(movie, Bytes{1, 3, 5});
    f.get("stream.close", raced, STAR_CONFLICT);
    require(read_file(movie) == Bytes({1, 3, 5}), "stream overwrote new destination");
    fs::remove(movie);
    auto abandoned = start();
    f.plugins.disable(module);
    f.get("stream.close", abandoned, RETAS_STALE);
    require(!fs::exists(movie), "disabled encoder published data");
    f.plugins.enable(module, ~0u);
    auto saved = start();
    std::vector<uint8_t> red(32 * 24 * 4);
    for (size_t i = 0; i < red.size(); i += 4)
        red[i] = red[i + 3] = 255;
    f.call("stream.write", {{"stream", saved.at("stream")}, {"pts", 1}, {"samples", 1}}, red);
    f.get("stream.close", saved);
    output.erase("spec");
    output["mode"] = "decode";
    auto opened = f.get("stream.open", output);
    require(opened.at("spec") == spec, "video header");
    Json read = {{"stream", opened.at("stream")}};
    require(f.call("stream.read", read).packet.data.empty(), "unexpected bytes in default response");
    require(f.get("stream.read", read).at("pts") == 1, "video time");
    auto apply = read;
    apply["target"] = f.target();
    apply["pts"] = 0;
    f.get("stream.apply", apply, RETAS_STALE);
    apply["pts"] = 1;
    f.get("stream.apply", apply);
    require(f.project.active().document->data.active_plane()->raster->pixel(0, 0).r == 65535, "video frame import");
    f.get("stream.apply", apply, RETAS_STALE);
    f.get("stream.close", read);
    fs::resize_file(movie, fs::file_size(movie) - 1);
    f.get("stream.open", output, RETAS_INVALID);
}
void composite(Fixture& f, const fs::path& dir) {
    f.get(
        "document.stroke",
        {{"target", f.target()}, {"points", {{2, 2, 1}, {12, 10, 1}}}, {"color", 0xffff000000000000ull}, {"width", 3}});
    Json source = {{"bank", "derived"}, {"track", 0},   {"frame", 0}, {"surface", "composite"}, {"x", 1}, {"y", 1},
                   {"width", 14},       {"height", 12}, {"halo", 1}};
    Json inputs = {
        {"revision", f.get("project.get").at("timingRevision")}, {"timeline", 0}, {"sources", Json::array({source})}};
    auto cap = f.call("document.capture", inputs);
    require(cap.packet.data.size() == 16 * 14 * 4 &&
                std::ranges::any_of(cap.packet.data, [](auto byte) { return byte != 0; }),
            "DGA composite");
    inputs["sources"][0]["frame"] = 8;
    f.get("document.capture", inputs, RETAS_DENIED);
    auto file = ref("rgba");
    file["surface"] = "composite";
    file["path"] = (dir / "vector.srgb").string();
    require(f.get("file.export", file).at("bytes") == 32 * 24 * 4 + 12, "composite export");
}
void sequence(Fixture& f, const fs::path& probe) {
    f.plugins.enable(inspector, ~0u);
    ScoreMotionObject arrow;
    arrow.common = {1, 16, 0, 0, 9, 2, 1, 0, 20, 14, 0, {}};
    arrow.attributes = ScoreArrowAttributes{4, 2, 0x7491a7, {}};
    require(f.project.sheet()->edit_motion({}, arrow), "create reverse camera cue");
    for (auto frame : {2, 4, 9, 10}) {
        auto notes = f.get("timeline.media", {{"first", frame}, {"count", 1}}).at("annotations");
        require(frame == 10 ? notes.empty()
                            : notes.size() == 1 && notes.front().at("first") == 9 && notes.front().at("last") == 2,
                "reverse cue paging or direction");
    }
    auto original = f.project.sheet()->content_revision();
    auto ctx = f.get("project.get");
    auto preview = Json{{"bank", "derived"},
                        {"track", 0},
                        {"first", 0},
                        {"count", 12},
                        {"plugin", inspector},
                        {"version", 1},
                        {"timeline", ctx.at("timeline")},
                        {"revision", ctx.at("timingRevision")}};
    auto run = [&](const char* name) {
        preview["id"] = name;
        return f.get("timeline.preview", preview).at("preview");
    };
    auto inspect = f.get("commands.run", {{"command", provider(inspector, "inspect")}, {"args", Json::object()}});
    require(inspect.at("cell").at("frame") == 0, "inspect current drawing");
    require(run("holds").at("markers").front().at("last") == 1, "hold span");
    require(run("keys").at("markers").size() == 4, "drawing markers");
    require(run("empty").at("markers").front().at("frame") == 8, "blank marker");
    require(run("pingpong").at("frames").size() == 22, "playback count");
    require(run("ease").at("values").back() == 1, "curve endpoint");
    require(run("ghosts").at("references").size() == 3, "onion deduplication");
    require(run("fill").at("proposals").front().at("frame") == 8, "fill suggestion");
    require(run("dialogue").at("markers").empty(), "unexpected cue");
    require(f.project.sheet()->content_revision() == original, "provider authored a preview");
    f.get("commands.run", {{"command", provider(inspector, "next")}, {"args", Json::object()}});
    require(f.view.frame == 2, "sheet inspector did not seek");
    auto catalog = f.get("project.drawings", {{"limit", 2}});
    require(catalog.at("next") == 2 && catalog.at("drawings").size() == 2, "drawing pagination");
    auto page = f.get("project.drawings", {{"offset", 2}, {"revision", catalog.at("revision")}});
    require(page.at("drawings").size() == 2 && page.at("next").is_null(), "last drawing page");
    MediaClip audio;
    audio.name = "Guide";
    audio.file = "private/location.wav";
    audio.info.audio = true;
    audio.info.seconds = 1.;
    audio.start = 4;
    f.project.media().add(audio);
    auto media = f.get("timeline.media", {{"first", 0}, {"count", 12}});
    require(media.at("tracks")[0].at("soundStart") == 4 && media.dump().find("private") == std::string::npos,
            "sound metadata");
    f.get("timeline.preview", preview, RETAS_STALE);
    preview["revision"] = media.at("revision");
    require(run("dialogue").at("markers").front().at("frame") == 4, "sound start omitted");
    auto move = Json{{"timeline", 0},     {"revision", media.at("revision")},
                     {"bank", "derived"}, {"origin", {0, 1}},
                     {"target", {0, 3}},  {"op", "move"}};
    auto plan = f.get("timeline.plan", move);
    require(plan.at("overwrite") == true && plan.at("spans").size() == 1 && plan.at("spans").front().at("count") == 2,
            "plan did not cover the held exposure");
    f.get("timeline.move", move, STAR_CONFLICT);
    require(f.project.sheet()->content_revision() == original, "rejected move changed sheet");
    move["target"] = {0, 11};
    auto id = f.project.resolve(bank, 0, 0);
    auto done = f.get("timeline.move", move);
    require(f.project.resolve(bank, 0, 10) == id && !f.project.resolve(bank, 0, 0), "wrong move result");
    f.get("timeline.move", move, RETAS_STALE);
    auto undo = f.get("timeline.history", {{"timeline", 0}, {"revision", done.at("revision")}, {"redo", false}});
    require(f.project.resolve(bank, 0, 0) == id && !f.project.resolve(bank, 0, 10), "move undo");
    auto trim = Json{{"timeline", 0},     {"revision", undo.at("revision")},
                     {"bank", "derived"}, {"origin", {0, 0}},
                     {"op", "resize"},    {"edge", "last"},
                     {"frame", 0}};
    auto result = f.get("timeline.move", trim);
    require(!f.project.resolve(bank, 0, 1), "resize did not release second frame");
    auto add =
        Json{{"timeline", 0},  {"bank", "derived"}, {"track", 0}, {"frame", 0}, {"revision", result.at("revision")},
             {"number", "16"}, {"vector", true}};
    f.get("timeline.newDrawing", add, STAR_CONFLICT);
    add["frame"] = 1;
    auto created = f.get("timeline.newDrawing", add);
    require(f.project.active_id() == created.at("drawing") && f.project.active().document->data.dga, "create DGA");
    f.get("project.drawings", {{"offset", 2}, {"revision", catalog.at("revision")}}, RETAS_STALE);
    move["revision"] = created.at("revision");
    move["op"] = "copy";
    f.caller.grants = STAR_TIMELINE_READ | STAR_TIMELINE_WRITE;
    f.get("timeline.move", move, RETAS_DENIED);
    f.caller.grants = ~0u;
    f.get("timeline.move", move);
    require(f.project.resolve(bank, 0, 11) && f.project.resolve(bank, 0, 11) != f.project.resolve(bank, 0, 1),
            "copy identity");
    auto replay = [&](bool redo, int expected) {
        auto revision = f.get("project.get").at("timingRevision");
        auto count = f.project.drawings().size();
        f.get("timeline.history", {{"timeline", 0}, {"redo", redo}, {"revision", revision}}, expected);
        if (expected != RETAS_OK)
            require(f.get("project.get").at("timingRevision") == revision && f.project.drawings().size() == count,
                    "history crossed document permission boundary");
    };
    f.caller.grants = STAR_TIMELINE_READ | STAR_TIMELINE_WRITE;
    replay(false, RETAS_DENIED);
    f.caller.grants = ~0u;
    replay(false, RETAS_OK);
    f.caller.grants = STAR_TIMELINE_READ | STAR_TIMELINE_WRITE;
    replay(true, RETAS_DENIED);
    f.caller.grants = ~0u;
    replay(true, RETAS_OK);
    f.plugins.scan(probe);
    f.plugins.enable("test.observer", ~0u);
    preview["revision"] = f.get("project.get").at("timingRevision");
    preview["plugin"] = "test.observer";
    preview["id"] = "badPlayback";
    f.get("timeline.preview", preview, RETAS_INVALID);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 4, "expected providers, host, test observer");
        for (auto mode : {PluginMode::SeparateProcess, PluginMode::TrustedInProcess}) {
            Fixture test(short_cut(), argv[1], argv[2], mode);
            auto count = [&] { return test.stats().at("settingsChanges").get<int>(); };
            require(count() == 0, "load dispatched a spurious settings event");
            auto width = R"({"version":1,"values":{"inkWidth":7}})";
            test.plugins.configure({{sample, width}});
            require(count() == 1, "missing settings event");
            test.plugins.configure({{sample, width}, {"studio.sample.media", "{}"}});
            require(count() == 1, "unrelated module triggered a settings event");
            test.plugins.configure({{sample, R"({"version":1,"values":{"inkWidth":7,"inkMode":"current"}})"}});
            require(count() == 1, "equivalent snapshot triggered a settings event");
            test.plugins.configure({});
            require(count() == 2, "reset did not notify the module");
        }
        Fixture sheet(short_cut(), argv[1], argv[2]);
        sequence(sheet, argv[3]);
        Temporary temp;
        Fixture raster(short_cut(), argv[1], argv[2]);
        images(raster, argv[3], temp.path);
        Fixture vector(short_cut(true), argv[1], argv[2]);
        composite(vector, temp.path);
        Fixture recording(short_cut(), argv[1], argv[2]);
        streams(recording, temp.path);
        Fixture pipeline(short_cut(), argv[1], argv[2]);
        services(pipeline, argv[3]);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
