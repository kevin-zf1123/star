#include "retas/studio/plugins.hpp"
#include "bridge.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include "../strict_json.hpp"
#include "../paths.hpp"
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace retas::studio {
namespace {
namespace fs = std::filesystem;
struct Library {
#ifdef _WIN32
    HMODULE handle{};
    ~Library() {
        if (handle)
            FreeLibrary(handle);
    }
    retas_load_v1 open(const fs::path& path) {
        handle = LoadLibraryExW(
            path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!handle)
            throw std::system_error(GetLastError(), std::system_category(), "Cannot load extension");
        return reinterpret_cast<retas_load_v1>(GetProcAddress(handle, "retas_plugin_load"));
    }
#else
    void* handle{};
    ~Library() {
        if (handle)
            dlclose(handle);
    }
    retas_load_v1 open(const fs::path& path) {
        handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle)
            throw std::runtime_error(dlerror());
        return reinterpret_cast<retas_load_v1>(dlsym(handle, "retas_plugin_load"));
    }
#endif
};
bool valid_utf8(const char* str) {
    if (!str)
        return true;
    // JSON's strict serializer checks UTF-8, including overlong sequences
    // and invalid surrogate code points. Never route invalid bytes to fonts.
    try {
        (void)nlohmann::json(str).dump();
        return true;
    } catch (const nlohmann::json::type_error&) {
        return false;
    }
}
struct Module {
    Library library;
    const std::thread::id owner = std::this_thread::get_id();
    PluginActions& actions;
    std::string id;
    std::vector<Control> controls;
    retas_host_v1 host{};
    retas_plugin_v1 plugin{};
    std::unique_ptr<extension::Remote> remote;
    bool loading{true}, inside{}, started{};
    Module(PluginActions& a, std::string name) : actions(a), id(std::move(name)) {}
    ~Module() {
        if (started && plugin.shutdown) {
            try {
                plugin.shutdown(plugin.user);
            } catch (...) {
            }
        }
    }
    bool can(unsigned bit) const {
        return std::this_thread::get_id() == owner && (host.capabilities & bit) && inside;
    }
    static int32_t RETAS_CALL add(void* ptr, const retas_control_v1* c) noexcept {
        try {
            auto& m = *static_cast<Module*>(ptr);
            if (!m.can(RETAS_UI) || !m.loading)
                return RETAS_DENIED;
            if (!c || c->size < sizeof(*c) || !c->id || !c->label || !*c->label || !valid_utf8(c->label) ||
                !valid_utf8(c->tip) || (c->slot != RETAS_TOOL_PANEL && c->slot != RETAS_INSPECTOR) ||
                std::ranges::find(m.controls, c->id, &Control::id) != m.controls.end())
                return RETAS_INVALID;
            if (c->kind < RETAS_BUTTON || c->kind > RETAS_DROPDOWN || !std::isfinite(c->initial) ||
                !std::isfinite(c->minimum) || !std::isfinite(c->maximum) || c->minimum > c->maximum ||
                c->initial < c->minimum || c->initial > c->maximum)
                return RETAS_INVALID;
            if (c->kind == RETAS_SLIDER && c->minimum == c->maximum)
                return RETAS_INVALID;
            Control control{m.id,
                            c->id,
                            c->kind,
                            c->slot,
                            c->label,
                            c->tip ? c->tip : "",
                            c->minimum,
                            c->maximum,
                            c->initial,
                            {}};
            if (c->kind == RETAS_DROPDOWN) {
                if (!c->items || !c->count || std::trunc(c->initial) != c->initial || c->initial < 0 ||
                    c->initial >= c->count)
                    return RETAS_INVALID;
                for (std::uint32_t i = 0; i < c->count; ++i) {
                    if (!c->items[i] || !valid_utf8(c->items[i]))
                        return RETAS_INVALID;
                    control.items.emplace_back(c->items[i]);
                }
            }
            m.controls.push_back(std::move(control));
            return RETAS_OK;
        } catch (...) {
            return RETAS_FAILED;
        }
    }
    static int32_t RETAS_CALL context(void* ptr, retas_context_v1* out) noexcept {
        try {
            auto& m = *static_cast<Module*>(ptr);
            if (!m.can(RETAS_DRAW) || m.loading || !m.actions.context)
                return RETAS_DENIED;
            if (!out || out->size < sizeof(*out))
                return RETAS_INVALID;
            return m.actions.context(*out);
        } catch (...) {
            return RETAS_FAILED;
        }
    }
    static int32_t RETAS_CALL command(void* ptr, std::uint32_t op) noexcept {
        try {
            auto& m = *static_cast<Module*>(ptr);
            if (!m.can(RETAS_COMMANDS) || m.loading || !m.actions.command)
                return RETAS_DENIED;
            if (op < RETAS_PREVIOUS || op > RETAS_SELECT_BUCKET)
                return RETAS_INVALID;
            return m.actions.command(op);
        } catch (...) {
            return RETAS_FAILED;
        }
    }
    static int32_t RETAS_CALL pen(void* ptr,
                                  const retas_context_v1* key,
                                  const retas_sample_v1* points,
                                  std::uint32_t count,
                                  std::uint64_t color,
                                  double width) noexcept {
        try {
            auto& m = *static_cast<Module*>(ptr);
            if (!m.can(RETAS_DRAW) || m.loading || !m.actions.pen || !m.actions.context)
                return RETAS_DENIED;
            if (!key || key->size < sizeof(*key) || !points || !count || !std::isfinite(width) || width < 1 ||
                width > 100)
                return RETAS_INVALID;
            retas_context_v1 current{};
            current.size = sizeof(current);
            if (m.actions.context(current) != RETAS_OK || key->drawing != current.drawing ||
                key->generation != current.generation || key->layer_identity != current.layer_identity ||
                key->plane_identity != current.plane_identity)
                return RETAS_STALE;
            if (!current.is_dga)
                return RETAS_DENIED;
            std::span<const retas_sample_v1> samples(points, count);
            for (auto& p : samples)
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.pressure) || p.pressure < 0 ||
                    p.pressure > 1)
                    return RETAS_INVALID;
            return m.actions.pen(current, samples, color, width);
        } catch (...) {
            return RETAS_FAILED;
        }
    }
};
struct Scope {
    bool& flag;
    explicit Scope(bool& f) : flag(f) {
        if (flag)
            throw std::logic_error("Nested plugin operation");
        flag = true;
    }
    ~Scope() { flag = false; }
};
void valid_path(const fs::path& root, const fs::path& file) {
    if (fs::is_symlink(file) || !fs::is_regular_file(file) || fs::canonical(file).parent_path() != root)
        throw std::invalid_argument("Plugin must be a regular file in the selected directory");
}
PluginInfo read_manifest(const fs::path& root, const fs::path& path) {
    auto bytes = read_file(path);
    const auto manifest = exchange::parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!manifest.at("abi").is_number_integer() || manifest.at("abi") != RETAS_ABI_V1)
        throw std::invalid_argument("Unsupported plugin ABI");
    PluginInfo item;
    item.id = manifest.at("id").get<std::string>();
    item.title = manifest.at("title").get<std::string>();
    auto name = manifest.at("library").get<std::string>();
    const auto file = path_of(name);
    if (item.id.empty() || item.title.empty() || item.title.find('\0') != item.title.npos ||
        item.id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") !=
            std::string::npos ||
        name.empty() || name.find_first_of("/\\:") != name.npos || name.find('\0') != name.npos ||
        file.has_parent_path() || file.is_absolute())
        throw std::invalid_argument("Invalid plugin name or filename");
    item.library = root / file;
    valid_path(root, item.library);
    const auto& capabilities = manifest.at("capabilities");
    if (!capabilities.is_array())
        throw std::invalid_argument("Invalid plugin capabilities");
    for (auto& cap : capabilities) {
        if (cap == "ui")
            item.capabilities |= RETAS_UI;
        else if (cap == "commands")
            item.capabilities |= RETAS_COMMANDS;
        else if (cap == "draw")
            item.capabilities |= RETAS_DRAW;
        else
            throw std::invalid_argument("Unknown plugin capability");
    }
    return item;
}
} // namespace
struct Plugins::State {
    bool busy{};
    std::thread::id owner = std::this_thread::get_id();
    PluginActions actions;
    fs::path root, program;
    std::map<std::string, PluginInfo, std::less<>> catalog;
    std::map<std::string, std::unique_ptr<Module>, std::less<>> modules;
    void check() const {
        if (owner != std::this_thread::get_id())
            throw std::logic_error("Plugin manager is UI-thread only");
    }
};
Plugins::Plugins(PluginActions a, fs::path host) : state_(std::make_unique<State>()) {
    state_->actions = std::move(a);
    if (!host.empty())
        state_->program = fs::absolute(host);
}
Plugins::~Plugins() = default;
void Plugins::scan(const fs::path& folder) {
    auto& s = *state_;
    s.check();
    Scope guard(s.busy);
    auto root = fs::canonical(folder);
    decltype(s.catalog) incoming;
    for (const auto& file : fs::directory_iterator(root)) {
        if (!file.path().filename().u8string().ends_with(u8".retas-plugin.json"))
            continue;
        valid_path(root, file.path());
        auto info = read_manifest(root, file.path());
        if (!incoming.emplace(info.id, info).second)
            throw std::invalid_argument("Duplicate plugin identity");
    }
    s.modules.clear();
    s.catalog.swap(incoming);
    s.root.swap(root);
}
std::vector<PluginInfo> Plugins::entries() const {
    auto& s = *state_;
    s.check();
    std::vector<PluginInfo> out;
    for (auto& [id, info] : s.catalog) {
        out.push_back(info);
        if (auto it = s.modules.find(id); it != s.modules.end()) {
            out.back().active = true;
            out.back().mode = it->second->remote ? PluginMode::SeparateProcess : PluginMode::TrustedInProcess;
        }
    }
    return out;
}
std::vector<Control> Plugins::controls() const {
    auto& s = *state_;
    s.check();
    std::vector<Control> out;
    for (auto& [id, m] : s.modules)
        out.insert(out.end(), m->controls.begin(), m->controls.end());
    return out;
}
void Plugins::enable(std::string_view id, unsigned granted, PluginMode mode) {
    auto& s = *state_;
    s.check();
    Scope guard(s.busy);
    if (s.modules.contains(id))
        return;
    const auto& info = s.catalog.at(std::string(id));
    if ((info.capabilities & granted) != info.capabilities)
        throw std::invalid_argument("Required capabilities not granted");
    valid_path(s.root, info.library);
    auto m = std::make_unique<Module>(s.actions, info.id);
    m->host = {sizeof(retas_host_v1),
               RETAS_ABI_V1,
               info.capabilities,
               m.get(),
               Module::add,
               Module::context,
               Module::command,
               Module::pen};
    if (mode == PluginMode::SeparateProcess) {
        if (s.program.empty())
            throw std::runtime_error("An extension host executable is required");
        {
            Scope call(m->inside);
            m->remote = std::make_unique<extension::Remote>(s.program, info, m->host);
        }
        m->loading = false;
        s.modules.emplace(info.id, std::move(m));
        return;
    }
    if (mode != PluginMode::TrustedInProcess)
        throw std::invalid_argument("Invalid plugin mode");
    auto load = m->library.open(info.library);
    if (!load)
        throw std::invalid_argument("Missing retas_plugin_load export");
    m->plugin.size = sizeof(m->plugin);
    int result;
    {
        Scope call(m->inside);
        result = load(&m->host, &m->plugin);
    }
    m->loading = false;
    if (result != RETAS_OK || m->plugin.size < sizeof(retas_plugin_v1) || m->plugin.abi != RETAS_ABI_V1)
        throw std::runtime_error("Plugin initialization or ABI negotiation failed");
    m->started = true;
    if (!m->plugin.activate)
        throw std::runtime_error("Plugin has no activation callback");
    s.modules.emplace(info.id, std::move(m));
}
void Plugins::disable(std::string_view id) {
    auto& s = *state_;
    s.check();
    Scope guard(s.busy);
    s.modules.erase(std::string(id));
}
int Plugins::activate(std::string_view name, unsigned id, double value) {
    auto& s = *state_;
    s.check();
    Scope guard(s.busy);
    auto it = s.modules.find(name);
    if (it == s.modules.end())
        return RETAS_DENIED;
    auto& m = *it->second;
    auto control = std::ranges::find(m.controls, id, &Control::id);
    if (control == m.controls.end() || !std::isfinite(value))
        return RETAS_INVALID;
    if (control->kind == RETAS_SLIDER && (value < control->minimum || value > control->maximum))
        return RETAS_INVALID;
    if (control->kind == RETAS_DROPDOWN &&
        (value < 0 || value >= control->items.size() || std::trunc(value) != value))
        return RETAS_INVALID;
    int status = RETAS_FAILED;
    {
        Scope call(m.inside);
        try {
            status = m.remote ? m.remote->activate(id, value) : m.plugin.activate(m.plugin.user, id, value);
        } catch (...) {
            status = RETAS_FAILED;
        }
    }
    if (m.remote && !m.remote->running())
        s.modules.erase(it);
    else if (status == RETAS_OK && control->kind != RETAS_BUTTON)
        control->value = value;
    return status;
}
} // namespace retas::studio
