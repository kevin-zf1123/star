#ifdef RETAS_MOBILE
#include <SDL3/SDL_main.h>
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include "../../platform/android.hpp"
#include <cmath>
#include <cstdlib>
#endif
#else
#include "window_profile.hpp"
#endif
#include "../diagnostics.hpp"
#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iostream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__FreeBSD__)
#include <sys/param.h>
#include <sys/sysctl.h>
#include <unistd.h>
#endif
namespace retas::studio {
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
bool trash_file(const fs::path&) noexcept;
#endif
namespace {
fs::path executable() {
#ifdef __ANDROID__
    // SDLActivity copies the catalogs into the app's own writable sandbox.
    const auto* base = SDL_GetAndroidInternalStoragePath();
    if (!base || !*base)
        throw std::runtime_error("Android application storage unavailable");
    return fs::path(base) / "STAR";
#elif defined(_WIN32)
    std::wstring s(MAX_PATH, L'\0');
    for (;;) {
        auto n = GetModuleFileNameW(nullptr, s.data(), DWORD(s.size()));
        if (!n)
            throw std::runtime_error("Cannot resolve program path");
        if (n < s.size()) {
            s.resize(n);
            return fs::path(s);
        }
        s.resize(s.size() * 2);
    }
#elif defined(__APPLE__)
    std::uint32_t n{};
    _NSGetExecutablePath(nullptr, &n);
    std::string path(n, '\0');
    if (_NSGetExecutablePath(path.data(), &n))
        throw std::runtime_error("Cannot resolve bundle path");
    return fs::canonical(path.c_str());
#elif defined(__FreeBSD__)
    // procfs is optional on FreeBSD. Resolve the actual launch image even
    // when STAR was started via a desktop entry or a symlink on PATH.
    int mib[]{CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    char filename[PATH_MAX]{};
    std::size_t length = sizeof(filename);
    if (sysctl(mib, 4, filename, &length, nullptr, 0) || !length || length > sizeof(filename) ||
        filename[length - 1] != '\0' || !filename[0])
        throw std::runtime_error("Cannot resolve program path");
    return fs::canonical(filename);
#else
    return fs::canonical("/proc/self/exe");
#endif
}
template <class T> T parse(std::string_view s) {
    T n{};
    auto [p, e] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (e != std::errc{} || p != s.data() + s.size())
        throw std::invalid_argument("Invalid numeric option");
    return n;
}
}  // namespace
int App::run() {
    diagnostics::note("graphics.start");
    ui::WindowOptions w;
    w.title = "STAR";
#ifdef RETAS_IPAD
    w.suppress_metal_hud = true;
#endif
#ifndef RETAS_MOBILE
    w.client_frame = true;
#endif
    w.low_latency = true;
    w.width = opts.width;
    w.height = opts.height;
    w.vsync = !opts.no_vsync && preferences_.vsync;
    w.hidden = !opts.capture.empty();
    if (opts.vulkan)
        w.backend = ui::Backend::Vulkan;
    ui::Callbacks cb;
    cb.start = [this](auto& win) {
        diagnostics::note("graphics.ready");
        initialize_window(win);
        diagnostics::note("workspace.ready");
        if (opts.demo)
            load(example_cut());
        else if (!opts.project.empty())
            open(opts.project);
        else
            show_home();
    };
    cb.layout = [this](auto&) { rebuild = true; };
    cb.live_resize = [this](auto&) {
        if (!gesture && !dragging && !helper_drag && !scene().captured() && !translations().language().empty()) {
            if (scene().popup())
                scene().dismiss();
            rebuild = false;
            layout();
        }
    };
    cb.idle = [this](auto&) { idle(); };
    cb.next_tick = [this] {
        auto due = motion && playing && visible_motion_frame && *visible_motion_frame == motion_frame
                       ? std::min(playback_due, paper_loop.next)
                       : Clock::time_point::max();
#ifndef RETAS_MOBILE
        if (sdk_endpoint || sdk_session)
            due = std::min(due, Clock::now() + std::chrono::milliseconds(25));
#endif
        if (clipboard_work.valid())
            due = std::min(due, Clock::now() + std::chrono::milliseconds(8));
        return due;
    };
    cb.key = [this](auto&, const auto& e) {
        try {
            return keyboard(e);
        } catch (const std::exception& ex) {
            message(tr(ex.what()));
            return true;
        }
    };
    cb.drop_at = [this](auto&, ui::DroppedFile file) { drop_file(std::move(file)); };
    cb.focus_changed = [this](auto&, bool focused) {
        if (!focused) {
            stationary.reset();
            clear_cursor();
            pen_rate.active = false;
            space_held = false;
            space_playback.reset();
            active_modifiers = 0;
            refresh_modifier_pad(true);
            if (preview_source)
                return_preview();
        }
        if (focused && !opening.valid() && !dialog && !gesture)
            try {
                check_references();
            } catch (const std::exception& e) {
                message(tr(e.what()));
            }
    };
#if defined(__APPLE__) && !defined(RETAS_IPAD)
    cb.claims_shortcut = [this](ui::Key key, unsigned flags) { return claims_shortcut(key, flags); };
    if (!w.hidden)
        cb.menu_action = [this](auto&, std::string_view name) {
            try {
                menu_action(name);
            } catch (const std::exception& e) {
                message(tr(e.what()));
            }
        };
#endif
    cb.pencil_tap = [this](auto&) { pencil_tap(); };
    cb.pencil_squeeze = [this](auto&) {
        if (!scene().modal() && !dialog && !gesture && !scene().captured())
            show_panel(Panel::Tools);
    };
    cb.background = [this](auto&) {
        work_clock = {};
        refresh_modifier_pad(true);
        poll_input_settings(true);
        remember_layout();
        // A suspended iPad may never reach the next idle callback.
        home.poll();
        if (preferences_.auto_enabled() || preferences_.reopen)
            checkpoint(true);
    };
    cb.panel_closed = [this](auto&, ui::Id id) { close_float(id); };
    cb.display_changed = [this](auto&) { display_changed(); };
    cb.prepare_frame = [this](auto&, auto& frame) {
        if (diagnostics::enabled() && diagnostic_frames < 3) {
            char entry[180];
            std::size_t width = 0, height = 0, images = 0, glass = 0;
            for (const auto& row : frame.draws) {
                glass += row.kind == ui::Primitive::Glass;
                if (row.image) {
                    ++images;
                    if (std::size_t(row.image->width) * row.image->height > width * height) {
                        width = row.image->width;
                        height = row.image->height;
                    }
                }
            }
            std::snprintf(entry, sizeof(entry),
                          "paint %.0fx%.0f scale %.4g damage %zu draws %zu glass %zu images %zu largest %zux%zu",
                          frame.viewport.w * frame.scale, frame.viewport.h * frame.scale, double(frame.scale),
                          frame.damage.size(), frame.draws.size(), glass, images, width, height);
            diagnostics::note(entry);
        }
        prepare_frame(frame);
    };
    cb.prepare_panel_frame = [this](auto&, ui::Id id, auto& frame, bool changed) {
        if (diagnostics::enabled() && diagnostic_frames < 3) {
            char info[144];
            const bool complete = frame.damage.size() == 1 && frame.damage.front() == frame.viewport;
            std::snprintf(info, sizeof(info), "panel %llu %.0fx%.0f scale %.4g %s", static_cast<unsigned long long>(id),
                          frame.viewport.w * frame.scale, frame.viewport.h * frame.scale, double(frame.scale),
                          complete ? "full" : "partial");
            diagnostics::note(info);
        }
        prepare_frame(frame, id, changed);
    };
    cb.presented = [this](auto&, [[maybe_unused]] const auto& frame) {
#ifdef __ANDROID__
        android::window_presented(int(std::lround(frame.viewport.w * frame.scale)),
                                  int(std::lround(frame.viewport.h * frame.scale)), appearance.lock_orientation);
#endif
        if (canvas_surface(0))
            frame_presented();
        if (diagnostics::enabled() || opts.startup_check) {
            if (project_serial && diagnostic_frames < 3) {
                ++diagnostic_frames;
                diagnostics::note(diagnostic_frames == 1   ? "workspace.first.presented"
                                  : diagnostic_frames == 2 ? "workspace.second.presented"
                                                           : "workspace.third.presented");
            }
        }
    };
    cb.panel_presented = [this](auto&, ui::Id id) {
        if (canvas_surface(id))
            frame_presented();
    };
    cb.close_requested = [this](auto&) { return close_requested(); };
#ifdef RETAS_MOBILE
    auto result = ui::run(w, std::move(cb));
#else
    // Diagnostic and explicitly sized windows must leave the desktop
    // session alone, even if a daily profile was supplied on the CLI.
    const bool remember = !opts.startup_check && !opts.explicit_window_size && !settings_error;
    auto result = run_desktop(w, std::move(cb), remember ? opts.settings : fs::path{});
#endif
    if (result == 0)
        home.remember_drawing(*this);
    home.flush();
    if ((opts.startup_check || opts.check_playback) && !diagnostic_complete && result == 0)
        return 2;
    return result;
}
#if defined(RETAS_STUDIO_NAVIGATION_BENCH)
int benchmark_navigation(const Options&);
int benchmark_ink(Options, bool stream);
int benchmark_pen(Options, fs::path);
int benchmark_effects(std::string_view);
#endif
int start(std::span<const std::string> args) {
    bool flat_panels = false, foreground = false, isolated = false;
    Options o;
#ifndef RETAS_MOBILE
    auto sdk_token = sdk::take_token();
#endif
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    o.recycle = trash_file;
#endif
#ifdef __ANDROID__
    const auto files = executable().parent_path();
    fs::create_directories(files / "Documents");
    fs::create_directories(files / "tmp");
    setenv("HOME", files.c_str(), 1);
    setenv("TMPDIR", (files / "tmp").c_str(), 1);
#endif
    o.settings = Preferences::default_path();
    o.worker = executable().parent_path() /
#ifdef _WIN32
               "retas_render_worker.exe";
#else
               "retas_render_worker";
#endif
    for (std::size_t i = 1; i < args.size(); ++i) {
        auto arg = args[i];
        auto value = [&] {
            if (++i >= args.size())
                throw std::invalid_argument("Option requires a value: " + arg);
            return args[i];
        };
#if defined(RETAS_STUDIO_NAVIGATION_BENCH)
        if (arg == "--trace-input") {
            o.trace_input = true;
            continue;
        }
        if (arg == "--benchmark-ink" || arg == "--benchmark-stream")
            return benchmark_ink(std::move(o), arg == "--benchmark-stream");
        if (arg == "--benchmark-navigation")
            return benchmark_navigation(o);
        if (arg == "--benchmark-effects")
            return benchmark_effects(value());
        if (arg == "--benchmark-pen")
            return benchmark_pen(std::move(o), path_of(value()));
#endif
        if (arg == "--help") {
            std::cout
                << "STAR [file.star|file.zip|file.clip|file.spider|cut-directory|file.dga|file.cel|file.sxf|file.xdts|file.ats.json] [--demo] "
                   "[--compact] [--language zh-Hans|ja|en] [--input file] [--brushes library.msgpack] "
                   "[--diagnostics file] [--check-startup] [--check-playback frames] [--compatibility] [--cpu-exposures] [--window-size WxH] [--inspect] "
                   "[--vertical] [--light] [--combined] [--vulkan] [--no-vsync] [--threads N] "
                   "[--stylos-platform win32|mac-i386] [--settings file] [--code-page N] [--history N] "
                   "[--preview-bytes N] [--table N] [--plugins "
                   "directory] [--enable-plugin id | --trusted-plugin id] [--plugin-grants list] "
                   "[--sdk-port N --sdk-grants list] [--capture file.ppm]\n";
            return 0;
        }
        if (arg == "--diagnostics") {
            diagnostics::begin(path_of(value()));
            diagnostics::note("STAR " RETAS_STUDIO_VERSION);
            continue;
        }
        if (arg == "--check-playback") {
            o.check_playback = parse<unsigned>(value());
            if (o.check_playback < 2 || o.check_playback > 100000)
                throw std::invalid_argument("Use 2 to 100000 playback frames");
            isolated = true;
            continue;
        }
        if (arg == "--check-startup") {
            o.startup_check = o.demo = true;
            continue;
        }
        if (arg == "--no-glass") {
            flat_panels = true;
            continue;
        }
        if (arg == "--no-prefetch") {
            foreground = true;
            continue;
        }
        if (arg == "--fresh-profile") {
            isolated = true;
            continue;
        }
        if (arg == "--compatibility") {
            o.compatibility = true;
            continue;
        }
        if (arg == "--cpu-exposures") {
            o.cpu_exposures = true;
            continue;
        }
        if (arg == "--demo")
            o.demo = true;
        else if (arg == "--compact")
            o.compact = true;
        else if (arg == "--inspect")
            o.inspect = true;
        else if (arg == "--stylos-platform")
            o.platform = stylos_platform(value());
        else if (arg == "--vertical")
            o.vertical = true;
        else if (arg == "--light")
            o.light = true;
        else if (arg == "--combined")
            continue;  // Older launchers request the now standard workspace.
        else if (arg == "--vulkan")
            o.vulkan = true;
        else if (arg == "--no-vsync")
            o.no_vsync = true;
#ifndef RETAS_MOBILE
        else if (arg == "--sdk-port") {
            o.sdk_endpoint.port = parse<unsigned>(value());
            if (!o.sdk_endpoint.port || o.sdk_endpoint.port > 65535)
                throw std::invalid_argument("Invalid SDK port");
        } else if (arg == "--sdk-grants")
            o.sdk_endpoint.grants = sdk::grant_list(value());
        else if (arg == "--plugin-grants")
            o.plugin_grants = sdk::grant_list(value());
#endif
        else if (arg == "--plugins")
            o.plugins = path_of(value());
        else if (arg == "--enable-plugin" || arg == "--trusted-plugin") {
            if (!o.activate.empty())
                throw std::invalid_argument("Specify one extension to enable at startup");
            o.activate = value();
            o.trusted_plugin = arg == "--trusted-plugin";
        } else if (arg == "--language") {
            o.language = value();
            if (std::ranges::find(languages, o.language) == languages.end())
                throw std::invalid_argument("Unknown language");
        } else if (arg == "--input")
            o.input = path_of(value());
        else if (arg == "--brushes")
            o.brushes = path_of(value());
        else if (arg == "--window-size") {
            auto size = value();
            auto x = size.find('x');
            if (x == size.npos)
                throw std::invalid_argument("Use --window-size WIDTHxHEIGHT");
            o.explicit_window_size = true;
            o.width = parse<int>(size.substr(0, x));
            o.height = parse<int>(size.substr(x + 1));
            if (o.width < 480 || o.height < 360)
                throw std::invalid_argument("Window too small for the workspace");
        } else if (arg == "--settings")
            o.settings = path_of(value());
        else if (arg == "--threads")
            o.threads = parse<unsigned>(value());
        else if (arg == "--preview-bytes")
            o.cache_bytes = parse<std::uint64_t>(value());
        else if (arg == "--code-page")
            o.open.encoding.code_page = parse<std::uint32_t>(value());
        else if (arg == "--history")
            o.open.history_depth = parse<std::size_t>(value());
        else if (arg == "--table")
            o.open.xdts_table = parse<std::size_t>(value());
        else if (arg == "--capture")
            o.capture = path_of(value());
        else if (arg.starts_with('-') || !o.project.empty())
            throw std::invalid_argument("Unknown argument: " + arg);
        else
            o.project = path_of(arg);
    }
    if (o.check_playback && o.project.empty())
        o.demo = true;
#ifdef RETAS_IPAD
    if (o.check_playback && !o.project.empty() && !o.project.has_parent_path())
        o.project = fs::path(std::getenv("HOME")) / "tmp" / o.project;
#endif
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    // Resolve next to the running bundle, including renamed and relocated apps.
    // Discovery never enables a module or writes into a signed bundle.
    if (o.plugins.empty()) {
        const auto macos = o.worker.parent_path();
        const auto contents = macos.parent_path();
        const auto bundle = contents.parent_path();
        if (macos.filename() == "MacOS" && contents.filename() == "Contents" && bundle.extension() == ".app") {
            auto folder = bundle.parent_path() / "plugins";
            o.plugins = std::move(folder);
            o.discovered_plugins = true;
        }
    }
#endif
    if (o.demo && !o.project.empty())
        throw std::invalid_argument("Select either the demo or an existing cut");
    if (!o.capture.empty() && (o.capture.extension() != ".ppm" || fs::exists(o.capture)))
        throw std::invalid_argument("Use a new PPM destination");
    if (isolated) {
        diagnostics::note("profile.fresh");
        o.settings.clear();
    }
    if (o.compatibility) {
        diagnostics::note("profile.isolated");
        o.settings.clear();
        o.threads = 1;
        o.cpu_exposures = true;
    }
    if (!o.settings.empty()) {
        std::error_code ec;
        (void)fs::symlink_status(o.settings, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) {
            // A managed or disconnected profile must not prevent startup.
            // Never migrate over an inaccessible copy or create a sibling.
            diagnostics::note("profile.inaccessible");
            o.settings.clear();
            o.settings_unavailable = true;
        }
    }
    const auto regular = [](const fs::path& path) {
        std::error_code ec;
        return !path.empty() && fs::is_regular_file(fs::symlink_status(path, ec)) && !ec;
    };
    if (!o.settings.empty() && o.settings == Preferences::default_path()) {
        try {
            Preferences::adopt_previous(o.settings);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
        }
    }
    if (o.brushes.empty() && !o.settings.empty()) {
        auto personal = o.settings.parent_path() / "brushes.msgpack";
        if (regular(personal))
            o.brushes = personal;
    }
    if (o.input.empty()) {
        auto personal = o.settings.parent_path() / "stylos-input.json";
        if (!o.settings.empty() && regular(personal))
            o.input = personal;
#ifdef RETAS_IPAD
        else if (auto embedded = executable().parent_path() / "stylos-input.json"; regular(embedded))
            o.input = embedded;
#elif defined(__APPLE__)
        else if (auto embedded = executable().parent_path().parent_path() / "Resources" / "stylos-input.json";
                 regular(embedded))
            o.input = embedded;
#endif
    }
    if (o.brushes.empty()) {
        auto root = executable().parent_path();
#if defined(__APPLE__) && !defined(RETAS_IPAD)
        if (root.filename() == "MacOS")
            root = root.parent_path() / "Resources";
#endif
        if (auto library = root / "brushes.msgpack"; regular(library))
            o.brushes = library;
    }
    diagnostics::note("profile.lookup.done");
#ifndef RETAS_MOBILE
    if (o.sdk_endpoint.port)
        o.sdk_endpoint.token = std::move(sdk_token);
#endif
    App app(std::move(o));
    if (flat_panels) {
        diagnostics::note("glass.disabled");
        app.preferences_.placement = GlassPlacement::Off;
    }
    if (foreground) {
        diagnostics::note("prefetch.disabled");
        app.preferences_.exposure_cache = 0;
        app.preferences_.film_cache = false;
        app.preferences_.cache_policy.lookahead = 0;
    }
    return app.run();
}
}  // namespace retas::studio
#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    try {
        std::vector<std::string> args;
        for (int i = 0; i < argc; ++i)
            args.push_back(retas::studio::utf8(argv[i]));
#else
int main(int argc, char** argv) {
    try {
        std::vector<std::string> args(argv, argv + argc);
#endif
        auto result = retas::studio::start(args);
        retas::studio::diagnostics::note(result ? "launcher.incomplete" : "launcher.complete");
        retas::studio::diagnostics::finish();
        return result;
    } catch (const std::exception& e) {
        retas::studio::diagnostics::failure(e);
        retas::studio::diagnostics::finish();
        std::cerr << e.what() << '\n';
        return 1;
    }
}
