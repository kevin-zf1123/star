#include "support.hpp"
#include "retas/studio/plugins.hpp"
#include "retas/studio/project.hpp"
#include "retas/vector_color_metadata.hpp"
#include <iostream>
#ifdef _WIN32
#include <process.h>
#define process_id _getpid
#else
#include <unistd.h>
#define process_id getpid
#endif
using namespace retas;
using namespace retas::studio;
int main(int argc, char** argv) {
    try {
        require(argc >= 3, "Specify the test plugin folder and host");
        auto p = Project::create(128, 90, 144, 2);
        Plugins* manager{};
        bool invalidate{};
        std::uint64_t layer_id = 51;
        bool retarget{};
        Plugins plugins({[&](retas_context_v1& c) {
                             const auto target = p.key(p.active_id());
                             c = {sizeof(c), 1, target.id, target.generation, layer_id, 27, 128, 90};
                             if (retarget)
                                 ++layer_id;
                             if (invalidate)
                                 p.step(1);
                             return RETAS_OK;
                         },
                         [&](unsigned op) {
                             require(op == RETAS_NEXT, "unexpected command");
                             refused([&] { manager->scan(argv[1]); }, "reentrant plugin scan");
                             p.step(1);
                             return RETAS_OK;
                         },
                         [&](const retas_context_v1& c,
                             std::span<const retas_sample_v1> input,
                             std::uint64_t color,
                             double width) {
                             std::vector<VectorBrushStrokeSample> samples;
                             for (auto& s : input)
                                 samples.push_back({{s.x, s.y}, s.pressure});
                             StylosPenSettings pen;
                             pen.width_px = int(width);
                             require(width == 6 && input.front().x == input.back().x, "control state");
                             return p.stroke({c.drawing, c.generation}, pen, color, samples) ? RETAS_OK
                                                                                             : RETAS_FAILED;
                         }},
                        argv[2]);
        manager = &plugins;
        plugins.scan(argv[1]);
        const std::string id = "studio.sample.guides";
        require(plugins.entries().size() == 1 && plugins.controls().empty(), "discovery must not run plugin");
        refused([&] { plugins.enable(id, RETAS_UI); }, "plugin enabled without drawing grant");
        plugins.enable(id, RETAS_UI | RETAS_COMMANDS | RETAS_DRAW);
        require(plugins.controls().size() == 4 && plugins.entries()[0].active &&
                    plugins.entries()[0].mode == PluginMode::SeparateProcess,
                "published remote controls");
        const auto first = p.active_id();
        require(plugins.activate(id, 1) == RETAS_OK && p.active_id() != first, "plugin navigation");
        require(plugins.activate(id, 2, -1) == RETAS_INVALID && plugins.activate(id, 3, 2) == RETAS_INVALID,
                "invalid controls");
        require(plugins.activate(id, 2, 6) == RETAS_OK && plugins.activate(id, 3, 1) == RETAS_OK, "plugin state");
        require(plugins.activate(id, 4) == RETAS_OK, "plugin pen call");
        auto& d = *p.active().document;
        require(d.can_undo() && vector_line_plane_references(*d.data.active_plane()).size() == 1, "real line");
        d.undo();
        require(vector_line_plane_references(*d.data.active_plane()).empty(), "plugin edit undo");
        retarget = true;
        require(plugins.activate(id, 4) == RETAS_STALE, "same document, different layer");
        retarget = false;
        invalidate = true;
        require(plugins.activate(id, 4) == RETAS_STALE, "stale drawing before publication");
        Temporary bad;
        write_file_atomic(bad.path / "bad.retas-plugin.json",
                          ascii(R"({"id":"bad","abi":1,"title":"x","library":"../escape","capabilities":[]})"));
        refused([&] { plugins.scan(bad.path); }, "nonlocal module admitted");
        auto library = plugins.entries().at(0).library;
        fs::copy_file(library, bad.path / "example");
        write_file_atomic(
            bad.path / "bad.retas-plugin.json",
            ascii(
                R"({"id":"bad","abi":1,"title":"x","library":"example","capabilities":["draw"],"capabilities":[]})"));
        refused([&] { plugins.scan(bad.path); }, "conflicting capability declarations");
        require(plugins.controls().size() == 4, "failed scan removed active controls");
        plugins.disable(id);
        require(plugins.controls().empty() && plugins.activate(id, 1) == RETAS_DENIED, "unload");
        plugins.enable(id, 7, PluginMode::TrustedInProcess);
        require(plugins.controls()[1].value == 3 && plugins.entries()[0].mode == PluginMode::TrustedInProcess,
                "clean trusted activation after reload");
        require(plugins.activate(id, 1) == RETAS_OK, "trusted command dispatch");
        if (argc >= 4) {
            Plugins isolated({}, argv[2]);
            isolated.scan(argv[3]);
            isolated.enable("test.isolated", RETAS_UI);
            require(isolated.controls().size() == 1 &&
                        std::stoull(isolated.controls().front().label) != std::uint64_t(process_id()),
                    "default extension must run in a separate process");
            const auto key = p.key(p.active_id());
            require(isolated.activate("test.isolated", 1) == RETAS_FAILED && isolated.controls().empty() &&
                        !isolated.entries().at(0).active && p.current(key),
                    "failed process detached without an edit");
            isolated.enable("test.isolated", RETAS_UI);
            require(isolated.controls().size() == 1, "restart after disconnected child");
            require(plugins.activate(id, 1) == RETAS_OK, "another extension remains available");
            Plugins absent({}, bad.path / "no-extension-host");
            absent.scan(argv[1]);
            refused([&] { absent.enable(id, 7); }, "missing host silently fell back to the editor process");
        }
        std::cout
            << "Runtime extension, control insertion, permissions, unload, stale target and pen checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
