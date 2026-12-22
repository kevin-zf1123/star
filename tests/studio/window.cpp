#include "app.hpp"
#include "window_profile.hpp"
#include "support.hpp"
#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>
#include <iostream>
#include <fstream>
using namespace retas;
using namespace retas::studio;
namespace {
void profile(const fs::path& path) {
    require(!read_window_placement(path).valid(), "first launch must let the system place the window");
    Preferences p;
    p.implicit_canvas = true;
    p.save(path);
    Layouts l;
    l.session = StudioLayout::standard(true);
    l.named.emplace("Layout", *l.session);
    l.save(path);
    ui::WindowPlacement last{{-1846, 96, 1131, 806}, {-1920, 23, 1920, 1016}, "Display 2", 1.5f, true, true};
    save_window_placement(path, last);
    require(Preferences::read(path).implicit_canvas && Layouts::read(path).named.contains("Layout"),
            "saving window changed workspace or input");
    p.save(path);
    l.save(path);
    auto back = read_window_placement(path);
    require(back.valid() && back.bounds == last.bounds && back.work_area == last.work_area &&
                back.content_scale == last.content_scale && back.display == last.display && back.positioned &&
                back.maximized,
            "negative origin or zoomed state lost");
    save_window_placement(path, {{0, 0, 807, 554}});
    back = read_window_placement(path);
    require(back.bounds == ui::Rect{0, 0, 807, 554} && !back.positioned && !back.maximized,
            "size-only placement must not inherit global coordinates");
    for (auto raw : {R"({"client":[0,0,0,80]})", R"({"client":[0,"?",850,620]})",
                     R"({"client":[0,0,1024,700],"workArea":[0,0,1920,1080],"contentScale":0})",
                     R"({"client":[0,0,2147483647,2147483647]})", R"({"client":[]})"}) {
        auto j = nlohmann::json::parse(std::ifstream(path));
        j["mainWindow"] = nlohmann::json::parse(raw);
        write_file_atomic(path, ascii(j.dump()));
        require(!read_window_placement(path).valid() && Preferences::read(path).implicit_canvas &&
                    Layouts::read(path).named.contains("Layout"),
                "invalid geometry affected valid settings");
    }
}
// Explicit mode for a native desktop session. Only the window created by
// this test is moved. Use a fresh settings file and close it via the host.
void native(const fs::path& path) {
    ui::WindowOptions o;
    o.title = "STAR · Window placement test";
    o.width = 636;
    o.height = 476;
    o.center_title = true;
    o.low_latency = true;
    auto pass = [&](bool move, bool maximize, bool override_size) {
        ui::Callbacks cb;
        int seen{}, presented{};
        SDL_Window* root{};
        ui::Rect wanted{};
        bool zoomed{};
        cb.start = [&](auto&) {
            int n = 0;
            auto list = SDL_GetWindows(&n);
            for (int i = 0; list && i < n; ++i)
                if (std::string_view(SDL_GetWindowTitle(list[i])) == o.title)
                    root = list[i];
            SDL_free(list);
            require(root != nullptr, "no test window");
            if (move) {
                SDL_Rect work;
                require(SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(root), &work), "no display work area");
                auto width = std::min(762, work.w - 116), height = std::min(512, work.h - 148);
                require(width >= 300 && height >= 200, "test desktop too small");
                require(SDL_SetWindowSize(root, width, height), "resize denied");
                if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland")
                    require(SDL_SetWindowPosition(root, work.x + 79, work.y + 83), "placement denied");
                SDL_SyncWindow(root);
            }
            if (maximize) {
                require(SDL_MaximizeWindow(root), "maximize denied");
                SDL_SyncWindow(root);
            }
        };
        cb.presented = [&](ui::Window&, const auto&) { ++presented; };
        const auto deadline = Clock::now() + std::chrono::seconds(6);
        cb.idle = [&](ui::Window& window) {
            require(Clock::now() < deadline, "visible window kept discarding frames");
            if (++seen < 4 || presented < 2) {
                window.scene().invalidate();
                return;
            }
            int x{}, y{}, w{}, h{};
            SDL_GetWindowPosition(root, &x, &y);
            require(SDL_GetWindowSize(root, &w, &h), "client dimensions unavailable");
            wanted = {float(x), float(y), float(w), float(h)};
            zoomed = window.maximized();
            std::cout << x << "," << y << " " << w << "x" << h << " maximum=" << zoomed << std::endl;
            window.close();
        };
        require(!run_desktop(o, std::move(cb), override_size ? fs::path{} : path), "window failed to run");
        return std::pair{wanted, zoomed};
    };
    const auto [original, _] = pass(true, false, false);
    auto saved = read_window_placement(path);
    require(saved.valid() && saved.bounds.w == original.w && saved.bounds.h == original.h, "client size not stored");
    if (saved.positioned)
        require(saved.bounds == original, "desktop placement not stored");
    const auto [restored, zoom] = pass(false, false, false);
    require(!zoom && restored.w == original.w && restored.h == original.h &&
                (!saved.positioned || restored == original),
            "reopened desktop frame differs");
    auto work = saved.work_area;
    if (saved.positioned && work.w >= 640 && work.h >= 500) {
        // The toolbar can shrink the content view without a window resize
        // notification when the saved rectangle fills the desktop.
        auto full = saved;
        full.bounds = {work.x, work.y + 40, work.w, work.h - 40};
        save_window_placement(path, full);
        pass(false, false, false);
        pass(false, false, false);
        save_window_placement(path, saved);
    }
    auto cli = pass(false, false, true).first;
    require(cli.w == o.width && cli.h == o.height && read_window_placement(path).bounds == saved.bounds,
            "explicit dimensions overwrote remembered window");
    const auto [large, actually_maximized] = pass(false, true, false);
    if (actually_maximized) {
        auto next = read_window_placement(path);
        require(next.maximized && next.bounds == saved.bounds, "maximized size overwrote windowed bounds");
        require(pass(false, false, false).second, "maximize not restored");
    }
}
}  // namespace
int main(int argc, char** argv) try {
    Temporary tmp;
    profile(tmp.path / "settings.json");
    if (argc == 2 && std::string_view(argv[1]) == "--native")
        native(tmp.path / "native.json");
    std::cout << "Window placement passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
