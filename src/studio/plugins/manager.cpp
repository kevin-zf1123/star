#include "retas/studio/plugins.hpp"
#include "bridge.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include "protocol.hpp"
#include "preferences.hpp"
#include "catalog.hpp"
#include <atomic>
#include "../paths.hpp"
#include "../project/publish_directory.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace retas::studio {
namespace {
namespace fs = std::filesystem;
std::atomic_uint64_t next_activation{1};
struct Library {
    // The original may be replaced while a package is in use. Both the
    // editor and its helper only map bytes that passed the identity check.
    std::unique_ptr<cut_io::DirectoryStage> image;
    fs::path prepare(std::span<const uint8_t> code) {
        image = std::make_unique<cut_io::DirectoryStage>(fs::temp_directory_path());
#ifndef _WIN32
        fs::permissions(image->root(), fs::perms::owner_all);
#endif
#ifdef _WIN32
        auto file = image->root() / "module.dll";
#else
        auto file = image->root() / "module.so";
#endif
        storage_detail::write_new_checked(file, code, {});
        return file;
    }
#ifdef _WIN32
    HMODULE handle{};
    ~Library() {
        if (handle)
            FreeLibrary(handle);
    }
    template <class T> T open(std::span<const uint8_t> bytes, const char* symbol) {
        auto path = prepare(bytes);
        handle =
            LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!handle)
            throw std::system_error(GetLastError(), std::system_category(), "Cannot load extension");
        return reinterpret_cast<T>(GetProcAddress(handle, symbol));
    }
#else
    void* handle{};
    ~Library() {
        if (handle)
            dlclose(handle);
    }
    template <class T> T open(std::span<const uint8_t> bytes, const char* symbol) {
        auto path = prepare(bytes);
        handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle)
            throw std::runtime_error(dlerror());
        image.reset();
        return reinterpret_cast<T>(dlsym(handle, symbol));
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
    star_host_v2 host2{};
    star_plugin_v2 plugin2{};
    PluginCaller caller;
    bool in_request{};
    static int32_t RETAS_CALL request(void* ptr, const star_packet_v2* in, star_reply_v2 reply, void* opaque) noexcept {
        auto& m = *static_cast<Module*>(ptr);
        if (std::this_thread::get_id() != m.owner || !m.inside || m.in_request || m.loading || !m.actions.request)
            return RETAS_DENIED;
        if (!reply)
            return RETAS_INVALID;
        m.in_request = true;
        auto answer = sdk::checked([&]() { return m.actions.request(m.caller, sdk::copy(in)); });
        const auto code = answer.packet.send(reply, opaque);
        m.in_request = false;
        return code == RETAS_OK ? answer.status : code;
    }
    std::unique_ptr<extension::Remote> remote;
    bool loading{true}, inside{}, started{};
    Module(PluginActions& a, std::string name) : actions(a), id(std::move(name)) {}
    ~Module() {
        if (started && plugin2.shutdown) {
            try {
                plugin2.shutdown(plugin2.user);
            } catch (...) {
            }
        }
        if (started && plugin.shutdown) {
            try {
                plugin.shutdown(plugin.user);
            } catch (...) {
            }
        }
    }
    bool can(unsigned bit) const { return std::this_thread::get_id() == owner && (host.capabilities & bit) && inside; }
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
            Control control{m.id,       c->id,      c->kind,    c->slot, c->label, c->tip ? c->tip : "",
                            c->minimum, c->maximum, c->initial, {}};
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
    static int32_t RETAS_CALL pen(void* ptr, const retas_context_v1* key, const retas_sample_v1* points,
                                  std::uint32_t count, std::uint64_t color, double width) noexcept {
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
PluginInfo read_manifest(const fs::path& root, const fs::path& path, std::vector<uint8_t>* verified = nullptr) {
    auto bytes = sdk::read_packet_file(path, STAR_JSON_LIMIT);
    const auto manifest = sdk::parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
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
    sdk::manifest(item, manifest);
    item.manifest_file = path;
    auto code = sdk::read_packet_file(item.library, 128ull * 1024 * 1024);
    item.fingerprint = sdk::identity(item, code);
    if (verified)
        *verified = std::move(code);
    return item;
}
}  // namespace
uint64_t sdk::activation_watermark() noexcept {
    return next_activation.load() - 1;
}
struct Plugins::State {
    bool busy{}, helper{};
    PluginPreferences preferences;
    static std::string resolve(const PluginInfo& info, const PluginPreferences& prefs) {
        if (!info.preferences)
            return {};
        auto it = prefs.find(info.id);
        return info.preferences->encode(info.preferences->resolve(it == prefs.end() ? std::string_view{} : it->second));
    }
    unsigned depth{};
    void unloaded(const Module& m) {
        if (actions.unloaded && m.caller.activation)
            actions.unloaded(m.caller.activation);
    }
    std::thread::id owner = std::this_thread::get_id();
    PluginActions actions;
    fs::path root, program;
    std::map<std::string, PluginInfo, std::less<>> catalog;
    std::map<std::string, std::unique_ptr<Module>, std::less<>> modules;
    void retire(decltype(modules)::iterator it) {
        // An unload listener can cancel a live pen and call the manager again.
        // Detach the activation first, retaining its storage through notification.
        auto node = modules.extract(it);
        unloaded(*node.mapped());
    }
    void check() const {
        if (owner != std::this_thread::get_id())
            throw std::logic_error("Plugin manager is UI-thread only");
    }
};
Plugins::Plugins(PluginActions a, fs::path host, bool helper) : state_(std::make_unique<State>()) {
    state_->helper = helper;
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
    auto discover = [&](const fs::path& path, std::string archive = {}) {
        valid_path(path.parent_path(), path);
        auto info = read_manifest(path.parent_path(), path);
        info.archive_id = std::move(archive);
        info.settings = State::resolve(info, s.preferences);
        if (!incoming.emplace(info.id, info).second)
            throw std::invalid_argument("Duplicate plugin identity: " + info.id);
    };
    for (const auto& file : fs::directory_iterator(root)) {
        const auto name = file.path().filename().u8string();
        if (name.ends_with(u8".retas-plugin.json"))
            discover(file.path());
        else if (!s.helper && name.ends_with(u8".star-plugin")) {
            const auto id = file.path().stem().string();
            sdk::require(id.size() == 64 && id.find_first_not_of("0123456789abcdef") == id.npos &&
                             fs::is_directory(file.symlink_status()),
                         "Invalid managed plugin directory");
            unsigned count = 0;
            for (const auto& child : fs::directory_iterator(file.path()))
                if (child.path().filename().u8string().ends_with(u8".retas-plugin.json")) {
                    discover(child.path(), id);
                    ++count;
                }
            sdk::require(count == 1, "Invalid installed plugin");
        }
    }
    auto retired = std::exchange(s.modules, {});
    for (const auto& [_, module] : retired)
        s.unloaded(*module);
    s.catalog.swap(incoming);
    s.root.swap(root);
}
void Plugins::configure(const PluginPreferences& prefs) {
    auto& s = *state_;
    s.check();
    if (prefs == s.preferences)
        return;
    std::vector<Contribution> notices;
    {
        Scope guard(s.busy);
        std::map<std::string, std::string> changed;
        for (const auto& [id, info] : s.catalog) {
            if (!info.preferences)
                continue;
            auto record = State::resolve(info, prefs);
            if (record != info.settings)
                changed.emplace(id, std::move(record));
        }
        if (!s.helper)
            for (auto& item : contributions("event"))
                if (item.topic == "settings.changed" && changed.contains(item.plugin))
                    notices.push_back(item);
        s.preferences = prefs;
        for (auto& [id, value] : changed)
            s.catalog.at(id).settings = std::move(value);
    }
    // Publish only after every active module has the new revision. No access to
    // the focused document is needed or granted while processing these notices.
    for (auto& item : notices)
        (void)invoke(item, {R"({"topic":"settings.changed"})", {}}, 0);
}
std::vector<PluginInfo> Plugins::entries() const {
    auto& s = *state_;
    s.check();
    std::vector<PluginInfo> out;
    for (auto& [id, info] : s.catalog) {
        out.push_back(info);
        if (auto it = s.modules.find(id); it != s.modules.end()) {
            out.back().active = true;
            out.back().activation = it->second->caller.activation;
            for (auto& c : out.back().contributions)
                c.activation = out.back().activation;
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
    const auto directory = info.library.parent_path();
    sdk::require(directory == s.root ||
                     (directory.parent_path() == s.root && fs::is_directory(fs::symlink_status(directory))),
                 "Invalid plugin directory");
    valid_path(directory, info.library);
    valid_path(directory, info.manifest_file);
    std::vector<uint8_t> verified;
    auto live =
        read_manifest(directory, info.manifest_file, mode == PluginMode::TrustedInProcess ? &verified : nullptr);
    sdk::require(live.fingerprint == info.fingerprint, "Plugin changed. Rescan and review permissions.", RETAS_STALE);
    auto m = std::make_unique<Module>(s.actions, info.id);
    m->caller = {"plugin:" + info.id, info.capabilities, next_activation.fetch_add(1)};
    if (!s.helper)
        sdk::check_dependencies(info, entries());
    m->host2 = {sizeof(star_host_v2), STAR_ABI_V2, info.capabilities, m.get(), Module::request};
    m->host = {sizeof(retas_host_v1), RETAS_ABI_V1,    info.capabilities, m.get(),
               Module::add,           Module::context, Module::command,   Module::pen};
    if (mode == PluginMode::SeparateProcess) {
        if (s.program.empty())
            throw std::runtime_error("An extension host executable is required");
        {
            Scope call(m->inside);
            m->remote = std::make_unique<extension::Remote>(s.program, info, m->host, &m->host2);
        }
        m->loading = false;
        s.modules.emplace(info.id, std::move(m));
        return;
    }
    if (mode != PluginMode::TrustedInProcess)
        throw std::invalid_argument("Invalid plugin mode");
    if (info.abi == STAR_ABI_V2) {
        auto load = m->library.open<star_load_v2>(verified, "star_plugin_load_v2");
        if (!load)
            throw std::invalid_argument("Missing star_plugin_load_v2 export");
        m->plugin2.size = sizeof(m->plugin2);
        const int status = load(&m->host2, &m->plugin2);
        if (status != RETAS_OK || m->plugin2.size < sizeof(star_plugin_v2) || m->plugin2.abi != STAR_ABI_V2)
            throw std::runtime_error("Plugin ABI 2 negotiation failed");
        m->started = true;
        m->loading = false;
        if (!m->plugin2.invoke)
            throw std::runtime_error("Missing invocation callback");
        s.modules.emplace(info.id, std::move(m));
        return;
    }
    auto load = m->library.open<retas_load_v1>(verified, "retas_plugin_load");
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
const fs::path& Plugins::directory() const {
    return state_->root;
}
void Plugins::apply(const fs::path& folder, std::span<const PluginInfo> order, const std::function<void()>& publish) {
    auto& s = *state_;
    s.check();
    sdk::require(!s.busy, "Plugin operation in progress", STAR_BUSY);
    Plugins staged({}, s.program);
    staged.configure(s.preferences);
    staged.scan(folder);
    auto& incoming = *staged.state_;
    std::set<std::string> desired;
    for (auto& request : order) {
        const auto found = incoming.catalog.find(request.id);
        sdk::require(found != incoming.catalog.end() && found->second.fingerprint == request.fingerprint &&
                         found->second.capabilities == request.capabilities && desired.insert(request.id).second,
                     "Plugin selection changed", RETAS_STALE);
    }
    // Retain live modules until the new catalog has loaded and the profile
    // writer has committed. Module callbacks keep referring to this State.
    auto prior = std::move(s.modules);
    s.modules.clear();
    s.catalog.swap(incoming.catalog);
    s.root.swap(incoming.root);
    std::set<std::string> reused;
    try {
        for (auto& request : order) {
            auto old = prior.find(request.id);
            const auto& now = s.catalog.at(request.id);
            if (old != prior.end() && incoming.catalog.at(request.id).fingerprint == now.fingerprint &&
                incoming.catalog.at(request.id).library == now.library &&
                bool(old->second->remote) == (request.mode == PluginMode::SeparateProcess)) {
                sdk::check_dependencies(now, entries());
                reused.insert(request.id);
                s.modules.insert(prior.extract(old));
            } else
                enable(request.id, request.capabilities, request.mode);
        }
        publish();
    } catch (...) {
        for (auto& key : reused)
            if (auto node = s.modules.extract(key); !node.empty())
                prior.insert(std::move(node));
        s.modules.clear();
        s.modules = std::move(prior);
        s.catalog.swap(incoming.catalog);
        s.root.swap(incoming.root);
        throw;
    }
    for (auto& [_, module] : prior) {
        try {
            s.unloaded(*module);
        } catch (...) { /* Already committed. */
        }
    }
}
void Plugins::disable(std::string_view id) {
    auto& s = *state_;
    s.check();
    decltype(s.modules)::node_type retired;
    {
        Scope guard(s.busy);
        if (auto it = s.modules.find(id); it != s.modules.end())
            retired = s.modules.extract(it);
    }
    // Cancellation may now run through surviving processors in another module.
    if (!retired.empty())
        s.unloaded(*retired.mapped());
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
    if (control->kind == RETAS_DROPDOWN && (value < 0 || value >= control->items.size() || std::trunc(value) != value))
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
        s.retire(it);
    else if (status == RETAS_OK && control->kind != RETAS_BUTTON)
        control->value = value;
    return status;
}
const fs::path& Plugins::executable() const {
    return state_->program;
}
std::vector<Contribution> Plugins::contributions(std::string_view kind) const {
    auto& s = *state_;
    s.check();
    std::vector<Contribution> out;
    for (const auto& [id, m] : s.modules) {
        for (const auto& c : s.catalog.at(id).contributions) {
            if (!kind.empty() && c.kind != kind)
                continue;
            out.push_back(c);
            out.back().activation = m->caller.activation;
        }
    }
    return out;
}

star::Result Plugins::invoke(const Contribution& descriptor, const star::Packet& input, unsigned grants) {
    auto& s = *state_;
    s.check();
    auto it = s.modules.find(descriptor.plugin);
    if (it == s.modules.end() || it->second->caller.activation != descriptor.activation)
        return {RETAS_STALE, {}};
    auto& m = *it->second;
    if ((s.busy && !s.depth) || m.inside || s.depth >= 8)
        return {STAR_BUSY, {}};
    const auto& info = s.catalog.at(descriptor.plugin);
    const auto& all = info.contributions;
    auto at = std::ranges::find(all, descriptor.id, &Contribution::id);
    if (at == all.end() || at->kind != descriptor.kind || at->version != descriptor.version)
        return {STAR_UNSUPPORTED, {}};
    if ((grants & at->grant) != at->grant && !s.helper && at->kind != "event")
        return {RETAS_DENIED, {}};
    const auto answer = sdk::checked([&]() -> star::Result {
        sdk::require(input.data.size() <= STAR_DATA_LIMIT, "Input limit", STAR_LIMIT);
        auto args = sdk::parse(input.json);
        if (at->kind == "command")
            args = sdk::arguments(*at, std::move(args));
        struct Call {
            State& state;
            explicit Call(State& s) : state(s) {
                ++s.depth;
                s.busy = true;
            }
            ~Call() {
                if (!--state.depth)
                    state.busy = false;
            }
        } call(s);
        Scope inside(m.inside);
        m.caller.grants = grants & info.capabilities & sdk::phase_grants(at->kind);
        star::Result result;
        if (m.remote)
            result = m.remote->invoke(*at, input, grants, info.settings);
        else {
            sdk::Json params = {{"id", at->id}, {"kind", at->kind}, {"input", std::move(args)}};
            if (!info.settings.empty())
                params["settings"] = sdk::parse(info.settings);
            const auto envelope = sdk::Json{{"method", "invoke"}, {"params", std::move(params)}}.dump();
            result = star::call(m.plugin2.invoke, m.plugin2.user, envelope, input.data);
        }
        (void)sdk::parse(result.packet.json);
        return result;
    });
    if (m.remote && !m.remote->running()) {
        s.retire(it);
    }
    return answer;
}
}  // namespace retas::studio
