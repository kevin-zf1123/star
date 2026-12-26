#include "sdk_fixture.hpp"
namespace {
void permissions(Fixture& f) {
    auto before = f.target();
    f.caller.grants = unsigned(RETAS_COMMANDS) | STAR_DOCUMENT_READ;
    f.command("opacity", {{"value", 40}}, RETAS_DENIED);
    require(f.target() == before, "read-only caller changed a document through a command");
    f.command("opacity", {{"value", 200}}, RETAS_INVALID);
    require(f.command("inspect").at("target") == before, "read-only inspection");
    f.caller.grants = STAR_EVENTS;
    require(f.get("project.get").size() == 1, "bootstrap data leaked");
    f.get("document.get", Json::object(), RETAS_DENIED);
    f.caller.grants = ~0u;
    auto edit = f.command("opacity", {{"value", 65}});
    require(edit.at("target") != before && f.project.active().document->data.layers.front().common.opacity == 65,
            "host edit");
    f.session.poll(f.view);
    require(f.stats().at("art") == 0, "own change echoed");
    f.get("document.history", {{"target", f.target()}, {"redo", false}});
    f.session.poll(f.view);
    require(f.stats().at("art") == 1, "native subscriber did not run");
    require(f.project.active().document->data.layers.front().common.opacity == 100, "opacity-only undo");
    f.get("document.history", {{"target", f.target()}, {"redo", true}});
    require(f.project.active().document->data.layers.front().common.opacity == 65, "opacity-only redo");
    auto layer = f.target().at("layer");
    auto rename = Json{{"op", "layer"}, {"id", layer}, {"name", "Test rename"}};
    f.get("document.edit", {{"label", "Rename"}, {"target", f.target()}, {"operations", Json::array({rename})}});
    f.get("document.history", {{"target", f.target()}, {"redo", false}});
    require(f.project.active().document->data.layers.front().common.name != ascii("Test rename"), "rename-only undo");
    f.get("document.history", {{"target", f.target()}, {"redo", true}});
    require(f.project.active().document->data.layers.front().common.name == ascii("Test rename"), "rename-only redo");
    const auto snapshot = f.get("document.get");
    auto key = snapshot.at("target");
    for (int i = 0; i < 260; i++) {
        f.project.activate(f.project.drawings()[i % 2 ? 0 : 1].id);
        f.session.poll(f.view);
    }
    f.get("events.read", {{"cursor", snapshot.at("cursor")}}, RETAS_STALE);
    require(f.target() != key, "returning to the same drawing revalidated a draft");
    const auto invalid =
        f.session.call(f.view, f.caller, {R"({"method":"project.get","params":{},"method":"project.get"})", {}});
    require(invalid.status == RETAS_INVALID, "duplicate field");
    auto bad = f.session.call(f.view, f.caller, {std::string(101, '[') + std::string(101, ']'), {}});
    require(bad.status == STAR_LIMIT, "depth limit");
}
void action_and_storage(Fixture& f, const fs::path& dir) {
    const auto first = f.target();
    Json steps = Json::array({{{"command", ref("opacity")}, {"args", {{"value", 71}}}},
                              {{"command", ref("opacity")}, {"args", {{"value", -7}}}},
                              {{"command", ref("opacity")}, {"args", {{"value", 99}}}}});
    auto response = f.get("actions.run", {{"steps", steps}}, RETAS_INVALID);
    require(response.at("step") == 1 && f.project.active().document->data.layers.front().common.opacity == 71,
            "action did not stop at first failure");
    require(f.target() != first, "action was not published");
    f.get("document.history", {{"target", f.target()}, {"redo", false}});
    f.view.preferences = dir;
    for (auto scope : {"session", "user"}) {
        auto key = Json{{"scope", scope}, {"key", "view.options"}};
        auto write = key;
        write["schema"] = 2;
        write["value"] = {{"enabled", true}};
        f.get("storage.set", write);
        require(f.get("storage.get", key).at("value").at("enabled") == true, "storage round trip");
        f.caller.origin = "client:other";
        require(f.get("storage.get", key).at("value").is_null(), "cross-client storage leak");
        f.caller.origin = "client:fixture";
        write["value"] = nullptr;
        f.get("storage.set", write);
        require(f.get("storage.get", key).at("value").is_null(), "deleted setting still visible");
    }
}
void files(Fixture& f, const fs::path& dir) {
    auto file = ref("rgba");
    file["path"] = (dir / "image.srgb").string();
    auto& d = *f.project.active().document;
    auto key = f.target();
    auto rect = Json{{"x", 1}, {"y", 1}, {"width", 2}, {"height", 1}};
    auto pixels = rect;
    pixels["op"] = "pixels";
    pixels["offset"] = 0;
    auto op = Json{{"label", "tile"}, {"target", key}, {"operations", Json::array({pixels})}};
    const std::vector<uint8_t> expected = {12, 34, 56, 255, 7, 8, 9, 10};
    d.data.layers.front().appearance.lock_alpha = true;
    auto mixed = op;
    mixed["operations"].insert(mixed["operations"].begin(),
                               Json{{"op", "layer"}, {"id", key.at("layer")}, {"opacity", 33}});
    f.call("document.edit", mixed, expected, RETAS_DENIED);
    require(d.data.layers.front().common.opacity == 65 && f.target() == key,
            "alpha lock did not reject the entire edit");
    d.data.layers.front().appearance.lock_alpha = false;
    f.call("document.edit", op, expected);
    rect["target"] = f.target();
    require(f.call("document.read", rect).packet.data == expected, "pixel ordering");
    f.get("file.export", file);
    f.get("file.export", file, STAR_CONFLICT);
    auto raw = read_file(dir / "image.srgb");
    require(raw.size() == size_t(d.data.base.width() * d.data.base.height() * 4 + 12) && raw[0] == 'S',
            "incorrect file output");
    f.command("invert");
    rect["target"] = f.target();
    require(f.call("document.read", rect).packet.data.front() == 243, "filter did not invert red");
    f.get("file.import", file);
    rect["target"] = f.target();
    require(f.call("document.read", rect).packet.data == expected, "codec round trip");
    write_file_atomic(dir / "invalid.srgb", ascii("incorrect magic"));
    file["path"] = (dir / "invalid.srgb").string();
    f.get("file.import", file, STAR_UNSUPPORTED);
    auto unchanged = f.target();
    raw.at(4) = 0;
    write_file_atomic(dir / "invalid.srgb", raw);
    f.get("file.import", file, RETAS_INVALID);
    fs::resize_file(dir / "invalid.srgb", STAR_DATA_LIMIT + 1ull);
    f.get("file.import", file, STAR_LIMIT);
    require(f.target() == unchanged, "invalid dimensions or oversized file changed the drawing");
    auto broken = op;
    broken["target"] = f.target();
    broken["operations"][0]["offset"] = 1;
    f.call("document.edit", broken, expected, RETAS_INVALID);
    require(broken.at("target") == f.target(), "truncated tile changed the target");
    auto page = f.get("timeline.get", {{"bank", "derived"}, {"track", 0}, {"first", 0}, {"count", 2}});
    auto inputs = Json::array();
    for (int frame = 0; frame < 2; frame++)
        inputs.push_back({{"bank", "derived"},
                          {"track", 0},
                          {"frame", frame},
                          {"x", 1},
                          {"y", 1},
                          {"width", 2},
                          {"height", 1},
                          {"halo", 1}});
    auto capture =
        f.call("document.capture", {{"timeline", 0}, {"revision", page.at("revision")}, {"sources", inputs}});
    require(capture.packet.data.size() == 96, "two padded tiles");
    f.project.drawings()[1].document->transact("other draw",
                                               [](DocumentData& data) { data.layers.front().common.opacity = 70; });
    op["inputs"] = Json::parse(capture.packet.json);
    op["target"] = f.target();
    f.call("document.edit", op, expected, RETAS_STALE);
}
void layers(Fixture& f) {
    auto& d = *f.project.active().document;
    auto op = [&](std::string name, Json args = Json::object(), int expected = RETAS_OK) {
        args["op"] = name;
        args["target"] = f.target();
        return f.get("document.layer", args, expected);
    };
    const auto original = f.target();
    op("create", {{"name", "new paint"}});
    require(d.data.layers.size() == 2, "layer creation");
    op("select", {{"layer", original.at("layer")}, {"plane", original.at("plane")}});
    require(f.target()["layer"] == original.at("layer"), "plane selection");
    auto key = f.target();
    f.get("document.selection", {{"target", key},
                                 {"op", "rectangle"},
                                 {"x", 2},
                                 {"y", 1},
                                 {"width", 5},
                                 {"height", 3},
                                 {"label", "rectangle"}});
    require(d.region_selection.document_bounds() == Rect{2, 1, 5, 3}, "rectangle selection");
    f.get("document.selection", {{"target", key}, {"op", "clear"}, {"label", "stale"}}, RETAS_STALE);
    op("mask.add");
    require(bool(d.data.layers.at(d.data.current_layer).appearance.mask), "mask from selection");
    op("mask.invert");
    op("mask.remove");
    f.get("document.selection", {{"target", f.target()}, {"op", "clear"}, {"label", "clear"}});
    op("lock", {{"value", true}});
    op("delete", Json::object(), RETAS_DENIED);
    op("lock", {{"value", false}});
    op("duplicate", {{"gap", 1}, {"parent", 0}});
    require(d.data.layers.size() == 3, "duplicate");
    op("move", {{"gap", 3}, {"parent", 0}});
    op("delete");
    require(d.data.layers.size() == 2, "delete");
    op("group", {{"name", "test group"}});
    require(!f.get("document.get").at("groups").empty(), "folder missing");
}
void vector_edit(Fixture& f) {
    const auto original = f.target();
    f.get("document.stroke",
          {{"target", original}, {"color", UINT64_MAX}, {"width", 4}, {"points", {{4, 5, 1}, {6, 7, 1}, {18, 9, 1}}}});
    auto line = f.get("document.vectors", {{"target", f.target()}}).at("lines").at(0);
    auto edit = Json{{"target", f.target()}, {"line", line.at("line")}, {"dx", 2}, {"dy", -1},
                     {"width", 3},           {"label", "Nudge"}};
    f.get("document.vector", edit);
    f.get("document.vector", edit, RETAS_STALE);
    auto changed = f.get("document.vectors", {{"target", f.target()}}).at("lines").at(0);
    require(changed.at("width") == 3 &&
                changed.at("spans")[0]["start"][0].get<double>() == line.at("spans")[0]["start"][0].get<double>() + 2,
            "native line transform");
    f.get("document.history", {{"target", f.target()}, {"redo", false}});
    require(f.get("document.vectors", {{"target", f.target()}}).at("lines").at(0) == line, "undo vector edit");
}
void jobs(Fixture& f) {
    const auto client = f.caller;
    f.caller = {"plugin:" + std::string(sample), ~0u, f.plugins.contributions("filter").front().activation};
    const auto owner = f.caller;
    auto request = ref("negative");
    request["input"] = {{"width", 1}, {"height", 1}};
    auto started = f.call("job.start", request, {0, 127, 255, 52});
    auto job = Json::parse(started.packet.json);
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (f.stats().at("jobs") == 0) {
        f.session.poll(f.view);
        require(std::chrono::steady_clock::now() < until, "no job callback");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    auto answer = f.call("job.poll", job);
    require(answer.packet.data == std::vector<uint8_t>({255, 128, 0, 52}), "isolated negative result");
    f.caller.origin = "client:peer";
    f.get("job.poll", job, RETAS_STALE);
    f.caller = owner;
    f.get("job.release", job);
    for (unsigned i = 0; i < 4; i++)
        f.get("job.start", request);
    f.get("job.start", request, STAR_LIMIT);
    auto state = f.get("job.cancel", {{"job", "5"}}).at("state");
    require(state == "cancelled" || state == "complete", "job cancellation");
    auto entries = f.plugins.contributions("command");
    f.plugins.disable(sample);
    f.caller = client;
    f.get("job.poll", {{"job", "2"}}, RETAS_STALE);
    f.plugins.enable(sample, ~0u);
    require(f.plugins.invoke(entries.front(), {}, ~0u).status == RETAS_STALE, "activation reused after reload");
}
void objects(const fs::path& dir, const fs::path& folder, const fs::path& host) {
    auto path = dir / "objects.spider";
    auto d = make_document(8, 6);
    d.layers.front().planes.front().raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
    media::SpiderFile prior;
    prior.extensions[64] = ascii("independent data");
    write_file_atomic(path, *media::encode_spider(d, {}, &prior).bytes);
    Fixture f(Project::open(path), folder, host);
    Json object = {{"op", "object"}, {"action", "create"},       {"type", "speed"},
                   {"schema", 1},    {"value", {{"angle", 35}}}, {"offset", 0}};
    auto apply = [&](const Json& obj, uint8_t red) {
        std::vector<uint8_t> bytes(8 * 6 * 4, 255);
        bytes[0] = red;
        f.call("document.edit", {{"target", f.target()}, {"operations", Json::array({obj})}, {"label", "Speed lines"}},
               std::move(bytes));
    };
    apply(object, 90);
    auto current = f.call("object.get", {{"target", f.target()}});
    auto info = Json::parse(current.packet.json);
    require(current.packet.data.front() == 1 && info.at("value").at("angle") == 35, "object source");
    f.caller.origin = "client:other";
    f.get("object.get", {{"target", f.target()}}, RETAS_DENIED);
    const auto shared = f.call("document.snapshot", {{"target", f.target()}}).packet.data;
    auto visible = media::decode_spider(std::make_shared<const Bytes>(shared.begin(), shared.end()));
    require(!visible.drawing.layers.front().provider_object &&
                visible.drawing.active_plane()->raster->pixel(0, 0).r == 90 * 257,
            "private object escaped in document snapshot");
    f.caller.origin = "client:fixture";
    auto pending = f.project.publish_spider(path, true);
    object["action"] = "update";
    object["id"] = info.at("id");
    object["value"]["angle"] = 40;
    apply(object, 120);
    f.project.finish_cut(pending.get());
    require(f.project.modified(), "late save cleared a later object update");
    auto recovery = dir / "session.msgpack";
    auto saved = SessionArchive::save(f.project, {}, recovery, false).get();
    auto restored = SessionArchive::read(recovery);
    auto recovered = restored.project.active().document->data.layers.front().provider_object;
    require(saved.recovered && recovered && recovered->value == R"({"angle":40})",
            "lost object during session recovery");
    auto detached = dir / "recovered.spider";
    (void)restored.project.publish_spider(detached, false).get();
    require(media::read_spider(detached).drawing.layers.front().provider_object->value == recovered->value,
            "recovered copy lost its object");
    refused([&] { (void)f.project.publish_clip(dir / "working.clip", ScoreBank::Derived, true).get(); },
            "working conversion silently dropped the object");
    refused([&] { (void)f.project.save_async(f.project.active_id(), dir / "working.cel").get(); },
            "native save silently dropped the object");
    require(!fs::exists(dir / "working.clip") && !fs::exists(dir / "working.cel"), "conversion created a partial file");
    auto snapshot = media::read_spider(path);
    require(snapshot.drawing.active_plane()->raster->pixel(0, 0).r == 90 * 257, "in-flight fallback changed");
    f.project.finish_cut(f.project.publish_spider(path, true).get());
    auto next = media::read_spider(path);
    require(next.file.extensions.at(64) == prior.extensions.at(64), "unknown extension lost");
    auto disabled = media::decode_spider(media::encode_spider(next.drawing, next.info, &next.file).bytes);
    require(disabled.drawing.layers.front().provider_object->value == R"({"angle":40})" &&
                disabled.drawing.active_plane()->raster->pixel(0, 0).r == 120 * 257,
            "fallback or payload lost");
    auto reordered = disabled.drawing;
    reordered.layers.insert(reordered.layers.begin(), make_document(8, 6).layers.front());
    auto again = media::decode_spider(media::encode_spider(reordered, {}, &disabled.file).bytes);
    require(!again.drawing.layers.front().provider_object && again.drawing.layers.back().provider_object,
            "object moved to the wrong layer");
    reordered.layers[0].provider_object = reordered.layers[1].provider_object;
    refused([&] { (void)media::encode_spider(reordered); }, "duplicated persistent identity");
    apply({{"op", "object"}, {"action", "detach"}, {"id", object.at("id")}}, 0);
    require(!f.project.active().document->data.layers.front().provider_object, "detach");
    f.get("document.history", {{"target", f.target()}, {"redo", false}});
    require(bool(f.project.active().document->data.layers.front().provider_object), "undo did not restore object");
}
void editable_filter(const fs::path& root, const fs::path& folder, const fs::path& host) {
    auto path = root / "negative.spider";
    auto d = make_document(8, 6);
    d.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(23, 255, 1, 100));
    write_file_atomic(path, *media::encode_spider(d).bytes);
    {
        Fixture fixture(Project::open(path), folder, host);
        fixture.command("negativeMix", {{"value", 100}});
        fixture.project.finish_cut(fixture.project.publish_spider(path, true).get());
    }
    auto absent = Project::open(path);
    require(absent.active().document->data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(232, 0, 254, 100),
            "missing provider changed fallback");
    absent.finish_cut(absent.publish_spider(path, true).get());
    Fixture fresh(Project::open(path), folder, host);
    fresh.command("negativeMix", {{"value", 0}});
    require(fresh.project.active().document->data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(23, 255, 1, 100),
            "reloaded provider lost source pixels");
}
void remote(Fixture& f, const fs::path& root, bool wait_idle) {
#ifdef _WIN32
    _wputenv_s(L"STAR_REMOTE_OUTBOX", root.c_str());
#else
    setenv("STAR_REMOTE_OUTBOX", root.c_str(), 1);
#endif
    const std::string module = "studio.sample.remote";
    f.plugins.enable(module, ~0u);
    auto command = [&](std::string id, Json args = Json::object()) {
        return f.get("commands.run", {{"command", {{"plugin", module}, {"version", 1}, {"id", id}}}, {"args", args}});
    };
    auto saved = [&](const std::string& old) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            f.session.poll(f.view);
            auto id = command("status").at("checkpoint").get<std::string>();
            if (!id.empty() && id != old)
                return id;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        throw std::runtime_error("No checkpoint was delivered");
    };
    require(command("bind", {{"asset", "cut-A3"}, {"branch", "personal"}, {"base", "C17"}}).at("bound") == true,
            "binding");
    require(f.session.checkpoint(f.view), "first capture");
    auto& doc = *f.project.active().document;
    doc.transact("later edit", [](DocumentData& data) { data.layers.front().common.opacity = 45; });
    require(f.session.checkpoint(f.view), "second capture");
    auto second = saved("");
    std::string first;
    for (const auto& file : fs::directory_iterator(root)) {
        auto id = file.path().filename().string();
        if (id != second && fs::exists(file.path() / "checkpoint.json"))
            first = id;
    }
    require(!first.empty(), "missing earlier checkpoint");
    const auto one = media::read_spider(root / first / "drawing.spider");
    const auto two = media::read_spider(root / second / "drawing.spider");
    require(one.drawing.layers.front().common.opacity != 45 && two.drawing.layers.front().common.opacity == 45,
            "save intent coalesced or snapshot changed");
    require(!fs::exists(root / first / "commit.json") && !fs::exists(root / second / "commit.json"),
            "save moved a branch");
    require(command("commit").at("committed") == second, "manual commit did not use latest snapshot");
    auto commit = Json::parse(read_file(root / second / "commit.json"));
    require(commit.at("expect") == "C17" && commit.at("branch") == "personal" && commit.at("automatic") == false,
            "wrong branch");
    require(f.session.checkpoint(f.view), "capture before unsaved edit");
    doc.transact("new unsaved edit", [](DocumentData& data) { data.layers.front().common.opacity = 38; });
    const auto stale = saved(second);
    require(command("commit").at("committed") == second && !fs::exists(root / stale / "commit.json"),
            "late save hid unsaved artwork");
    if (wait_idle) {
        doc.transact("third edit", [](DocumentData& data) { data.layers.front().common.opacity = 67; });
        require(f.session.checkpoint(f.view), "idle checkpoint");
        auto id = saved(stale);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(35);
        while (!fs::exists(root / id / "commit.json") && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        auto idle = Json::parse(read_file(root / id / "commit.json"));
        require(idle.at("automatic") == true && idle.at("expect") == "commit-" + second, "idle commit");
    }
    require(f.session.checkpoint(f.view), "capture before synchronous queue");
    auto older = doc.state_generation();
    doc.transact("new queue a", [](DocumentData& data) { data.layers.front().common.opacity = 71; });
    (void)f.get("document.get");
    doc.transact("new queue b", [](DocumentData& data) { data.layers.front().common.opacity = 82; });
    auto newest = command("queue").at("checkpoint").get<std::string>();
    auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool complete = false;
    while (!complete && std::chrono::steady_clock::now() < limit) {
        f.session.poll(f.view);
        for (const auto& file : fs::directory_iterator(root))
            if (fs::exists(file.path() / "checkpoint.json") &&
                Json::parse(read_file(file.path() / "checkpoint.json")).at("generation") == older)
                complete = true;
    }
    require(complete && command("status").at("checkpoint") == newest && command("commit").at("committed") == newest,
            "older async save or event displaced the newest queued checkpoint");
    doc.transact("rebound edit", [](DocumentData& data) { data.layers.front().common.opacity = 27; });
    require(f.session.checkpoint(f.view), "capture before rebind");
    command("bind", {{"asset", "different"}, {"branch", "personal"}, {"base", "C21"}});
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool found = false;
    while (std::chrono::steady_clock::now() < until && !found) {
        f.session.poll(f.view);
        for (const auto& d : fs::directory_iterator(root)) {
            if (!fs::exists(d.path() / "checkpoint.json"))
                continue;
            auto record = Json::parse(read_file(d.path() / "checkpoint.json"));
            require(record.at("asset") == "cut-A3", "in-flight save redirected");
            if (record.at("generation") == doc.state_generation() && record.at("id") != stale)
                found = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    require(found && command("status").at("checkpoint") == "", "old binding updated a new remote asset");
    f.plugins.disable(module);
}
void replaced_source(Fixture& f, const fs::path& root) {
    f.project.finish_cut(f.project.publish_cut(root / "conflict", ScoreBank::Derived, true).get());
    f.get("production.create", {{"request", "create"}});
    f.wait();
    auto initial = f.get("production.get");
    const auto path = root / "other.ats.json";
    auto other = Json::parse(f.project.production()->original());
    other["ProjectId"] = "other";
    write_file_atomic(path, ascii(other.dump()));
    auto task = initial.at("tasks").at(0).at("id");
    auto change = Json{{"id", task}, {"if", {{"complete", false}}}, {"set", {{"complete", true}}}};
    f.get("production.patch",
          {{"project", initial.at("project")}, {"request", "lose-race"}, {"changes", Json::array({change})}});
    f.work.wait();
    f.project.attach_production(path);
    try {
        f.project.finish_production(f.work.get());
        throw std::runtime_error("accepted wrong ATS owner");
    } catch (const std::logic_error& error) {
        f.session.published(f.project, error.what());
    }
    auto reply = f.get("production.status", {{"request", "lose-race"}});
    require(reply.at("state") == "failed" && reply.at("status") == RETAS_STALE, "missing terminal failure");
    auto events = f.get("events.read", {{"cursor", initial.at("cursor")}}).at("events");
    require(std::ranges::any_of(events,
                                [](const auto& e) {
                                    return e.at("topic") == "production.changed" && e.at("origin") == "star" &&
                                           e.at("request") != "lose-race";
                                }),
            "failed writer attributed another source to itself");
}
void observers(Fixture& f, const fs::path& folder) {
    f.plugins.scan(folder);
    const auto observer = "test.observer";
    f.plugins.enable(observer, ~0u);
    auto ref = [&](const std::string& key, Json input = Json::object()) {
        return Json{{"plugin", observer}, {"id", key}, {"version", 1}, {"input", std::move(input)}};
    };
    auto stats = [&] { return f.get("extensions.invoke", ref("stats")); };
    f.get("extensions.invoke", ref("duplicate"), RETAS_INVALID);
    f.get("extensions.invoke", ref("forget"), RETAS_INVALID);
    auto recurse = ref("request", {{"method", "extensions.invoke"}, {"params", ref("stats")}});
    recurse["input"]["params"]["session"] = f.token;
    f.get("extensions.invoke", recurse, STAR_BUSY);
    auto initial = f.get("production.get");
    auto args = Json{{"project", initial.at("project")},
                     {"request", "peer-edit"},
                     {"revision", initial.at("revision")},
                     {"person", {{"id", "artist"}, {"name", "Artist"}, {"color", "#ff0000"}}}};
    f.caller.grants = STAR_PRODUCTION_READ | STAR_PRODUCTION_WRITE;
    f.get("production.people", args);
    f.wait();
    f.caller.grants = ~0u;
    auto observed = stats();
    require(observed.at("changes") == 1 && observed.at("reads") == RETAS_DENIED && observed.at("receipts") == 0,
            "subscriber gained artwork access or saw the client's receipt");
    auto start = f.get("production.get");
    args["revision"] = start.at("revision");
    args["request"] = "failed-edit";
    args["session"] = f.token;
    args["person"]["color"] = "bad";
    f.get("extensions.invoke", ref("request", {{"method", "production.people"}, {"params", args}}));
    try {
        f.project.finish_production(f.work.get());
        throw std::runtime_error("invalid roster accepted");
    } catch (const std::invalid_argument& e) {
        f.session.published(f.project, e.what());
    }
    f.session.poll(f.view);
    require(stats().at("failures") == 1 && stats().at("receipts") == 1, "owner missed failed publication");
    args["person"]["color"] = "#0033FF";
    args["request"] = "reload";
    f.get("production.people", args);
    f.project.finish_production(f.work.get());
    f.session.published(f.project);
    f.plugins.disable(observer);
    f.plugins.enable(observer, ~0u);
    f.session.poll(f.view);
    require(stats().at("changes") == 0 && stats().at("receipts") == 0, "old event reached a new activation");
    auto before = std::chrono::steady_clock::now();
    f.get("extensions.invoke", ref("hang"));
    f.plugins.disable(observer);
    require(std::chrono::steady_clock::now() - before < std::chrono::seconds(3), "unload hung in plugin shutdown");
    f.plugins.enable(observer, ~0u);
    auto job = f.get("job.start", ref("hang"));
    before = std::chrono::steady_clock::now();
    for (;;) {
        auto state = f.get("job.poll", job).at("state");
        if (state != "running") {
            require(state == "complete", "job response lost during shutdown");
            break;
        }
        require(std::chrono::steady_clock::now() - before < std::chrono::seconds(3), "job hung in plugin shutdown");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
void timing(Fixture& f) {
    StageNode camera;
    camera.id = 7;
    camera.title = "Camera";
    camera.kind = StageKind::Camera;
    camera.width = 32;
    camera.height = 24;
    auto& curve = camera.motion[StageAxis::Scale];
    curve.set({1, 120, Interpolation::Bezier, .2, -.4});
    f.project.set_stage(TimelineStage{{camera}});
    auto revision = f.get("stage.get").at("revision");
    auto request = Json{{"revision", revision}, {"node", 7},    {"axis", "scaleY"},
                        {"frame", 1},           {"value", 140}, {"interpolation", "hold"}};
    f.get("stage.key", request);
    auto* key = f.project.stage().find(7)->motion[StageAxis::Scale].find(1);
    require(key && key->value == 140 && key->interpolation == Interpolation::Hold && key->incoming == .2 &&
                key->outgoing == -.4,
            "existing key must preserve tangents and update interpolation");
    f.get("stage.key", request, RETAS_STALE);
    f.project.set_stage({});
    auto initial = f.get("stage.get");
    f.get("stage.edit", {{"revision", initial.at("revision")},
                         {"op", "add"},
                         {"kind", "camera"},
                         {"name", "CAM"},
                         {"width", 64},
                         {"height", 32}});
    require(f.get("stage.get").at("nodes").size() == 1, "new stage camera");
    auto tree = f.get("stage.get");
    auto parent = tree.at("nodes").front().at("id");
    f.get("stage.edit", {{"revision", tree.at("revision")},
                         {"op", "add"},
                         {"kind", "artwork"},
                         {"name", "A"},
                         {"parent", parent},
                         {"bank", "derived"},
                         {"track", 0}});
    f.project.lock_track(ScoreBank::Derived, 0, true);
    auto locked = f.get("stage.get");
    auto art = locked.at("nodes").back().at("id");
    f.get("stage.edit",
          {{"revision", locked.at("revision")}, {"op", "move"}, {"node", art}, {"parent", 0}, {"before", 0}},
          RETAS_DENIED);
    f.get("stage.edit", {{"revision", locked.at("revision")}, {"op", "dissolve"}, {"node", parent}}, RETAS_DENIED);
    require(f.get("stage.get") == locked, "locked subtree was changed");
    f.project.lock_track(ScoreBank::Derived, 0, false);
    auto light = f.get("light.get");
    auto second = f.project.drawings()[1].id;
    auto refs = f.get("light.add", {{"revision", light.at("revision")}, {"drawing", second}, {"scope", "shared"}});
    require(!refs.at("references").empty(), "reference not registered");
    auto registration = refs.at("references").back().at("registration");
    f.get(
        "light.remove",
        {{"revision", refs.at("revision")}, {"drawing", second}, {"scope", "shared"}, {"registration", registration}});
    require(f.get("light.get").at("references").empty(), "reference still active");
    auto args = Json{{"bank", "derived"}, {"track", 0}, {"first", 0}, {"count", 2}};
    auto page = f.get("timeline.get", args);
    Json edit = {{"timeline", 0},    {"revision", page.at("revision")}, {"op", "blank"}, {"track", 0}, {"frame", 0},
                 {"bank", "derived"}};
    f.get("timeline.edit", edit);
    auto after = f.get("timeline.get", args);
    require(after.at("cells")[0]["drawing"].is_null() && f.project.drawings().size() == 2, "blank removed artwork");
    f.get("timeline.edit", edit, RETAS_STALE);
    auto undo = f.get("timeline.history", {{"timeline", 0}, {"revision", after.at("revision")}, {"redo", false}});
    require(!f.get("timeline.get", args).at("cells")[0]["drawing"].is_null(), "timing undo");
    f.get("timeline.history", {{"timeline", 0}, {"revision", undo.at("revision")}, {"redo", true}});
    f.project.lock_track(ScoreBank::Derived, 0, true);
    edit["revision"] = f.get("timeline.get", args).at("revision");
    f.get("timeline.edit", edit, RETAS_DENIED);
    f.project.lock_track(ScoreBank::Derived, 0, false);
    f.get("document.get", Json::object(), RETAS_DENIED);
    f.get("project.seek", {{"track", 0}, {"frame", 1}, {"bank", "derived"}});
    auto target = f.target();
    f.get("timeline.create", {{"revision", f.get("timeline.get", args).at("revision")},
                              {"name", "second"},
                              {"frames", 8},
                              {"fps", 24},
                              {"bank", "derived"},
                              {"copy", true}});
    f.get("timeline.select", {{"timeline", 0}});
    f.get("timeline.select", {{"timeline", 1}});
    f.get("timeline.select", {{"timeline", 0}});
    f.get("project.seek", {{"track", 0}, {"frame", 1}, {"bank", "derived"}});
    require(f.target() != target, "old page target remained valid");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        require(argc == 4 || argc == 5, "Expected provider directory and helper");
        Temporary temp;
        for (auto mode : {PluginMode::SeparateProcess, PluginMode::TrustedInProcess}) {
            Fixture fixture(Project::create(16, 10, 144, 2, false), argv[1], argv[2], mode);
            permissions(fixture);
            action_and_storage(fixture, temp.path);
            files(fixture, temp.path);
            layers(fixture);
            jobs(fixture);
            fs::remove(temp.path / "image.srgb");
            fs::remove(temp.path / "invalid.srgb");
        }
        objects(temp.path, argv[1], argv[2]);
        editable_filter(temp.path, argv[1], argv[2]);
        Fixture sheet(Project::create(32, 24, 144, 2), argv[1], argv[2]);
        vector_edit(sheet);
        remote(sheet, temp.path / "outbox", argc == 5);
        timing(sheet);
        Fixture conflict(Project::create(32, 24, 144, 2), argv[1], argv[2]);
        replaced_source(conflict, temp.path);
        observers(conflict, argv[3]);
        std::cout
            << "Native host callbacks, grants, history, timing, jobs, codecs, events and persistent objects passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
