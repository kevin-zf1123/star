// Local outbox for a site-specific transport. No editor headers or live project pointers.
#include <retas/star.hpp>
#include <nlohmann/json.hpp>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <thread>

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Key = std::pair<std::string, uint64_t>;
struct Binding {
    std::string asset, branch, base, latest, last_commit;
    uint64_t generation{}, observed{}, epoch{}, serial{}, observed_seq{};
    Clock::time_point due{};
    bool dirty{};
    fs::path outbox;
};
struct Capture {
    Key key;
    Binding binding;
    uint64_t received{};
    std::ofstream output;
};
void publish(const fs::path& dir, const std::string& name, const Json& payload) {
    auto tmp = dir / (name + ".tmp");
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(tmp, std::ios::binary | std::ios::trunc);
    out << payload.dump();
    out.close();
    fs::rename(tmp, dir / (name + ".json"));
}
std::string checkpoint_id() {
    std::random_device entropy;
    constexpr char digits[] = "0123456789abcdef";
    std::string id;
    for (unsigned i = 0; i < 16; ++i) {
        auto byte = entropy() & 255;
        id.push_back(digits[byte >> 4]);
        id.push_back(digits[byte & 15]);
    }
    return id;
}
Json acknowledgement(const fs::path& root, const Binding& b) {
    if (b.latest.empty())
        return nullptr;
    auto file = root / b.latest / "receipt.json";
    if (!fs::is_regular_file(fs::symlink_status(file)) || fs::file_size(file) > 65536)
        return nullptr;
    std::ifstream input(file, std::ios::binary);
    auto data = Json::parse(input, nullptr, false);
    if (!data.is_object() || data.value("checkpoint", "") != b.latest || data.value("asset", "") != b.asset ||
        data.value("requested", "") != b.branch)
        return nullptr;
    return {{"state", data.at("state")}, {"branch", data.at("branch")}, {"revision", data.at("revision")}};
}
struct Remote {
    star::Host host;
    std::string fallback;
    std::mutex mutex;
    std::condition_variable wake;
    std::map<Key, Binding> bindings;
    std::map<std::string, Capture> captures;
    bool stop{};
    std::chrono::seconds idle_delay{30};
    uint64_t next_binding{};
    std::thread idle;
    std::string error;
    explicit Remote(const star_host_v2& t) : host(t) {
        const auto* outbox = std::getenv("STAR_REMOTE_OUTBOX");
        if (outbox)
            fallback = outbox;
    }
    fs::path destination_for(const std::string& setting) const {
        const auto& path = setting.empty() ? fallback : setting;
        if (path.empty())
            return {};
#if defined(__cpp_char8_t)
        fs::path result(reinterpret_cast<const char8_t*>(path.c_str()));
#else
        fs::path result = fs::u8path(path);
#endif
        if (setting.empty()) {
            result = fs::absolute(result);
            fs::create_directories(result);
        }
        if (!result.is_absolute() || !fs::is_directory(fs::symlink_status(result)))
            throw std::runtime_error("Choose an existing outbox directory");
        return result;
    }
    void arm(Binding& binding) {
        if (!idle_delay.count() || binding.dirty || binding.latest.empty() || binding.latest == binding.last_commit)
            binding.due = {};
        else
            binding.due = Clock::now() + idle_delay;
    }
    ~Remote() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
        }
        wake.notify_one();
        if (idle.joinable())
            idle.join();
    }
    void commit(Binding& b, bool automatic) {
        if (b.dirty || b.latest.empty() || b.last_commit == b.latest)
            return;
        // The consumer must durably acknowledge the checkpoint before moving a
        // branch. A compare-and-swap failure leaves the queued request intact.
        auto id = b.latest;
        publish(b.outbox / id, "commit",
                {{"asset", b.asset},
                 {"branch", b.branch},
                 {"expect", b.base},
                 {"checkpoint", id},
                 {"operation", "commit-" + id},
                 {"automatic", automatic}});
        b.last_commit = id;
        b.base = "commit-" + id;
        b.due = {};
    }
    void timer() {
        std::unique_lock<std::mutex> lock(mutex);
        while (!stop) {
            wake.wait_for(lock, 1s);
            if (stop)
                return;
            for (auto& item : bindings) {
                auto& b = item.second;
                if (b.due == Clock::time_point{} || Clock::now() < b.due)
                    continue;
                try {
                    commit(b, true);
                } catch (...) {
                    b.due = {};
                    error = "Cannot queue the idle commit";
                }
            }
        }
    }
    void save(const Json& in, const star_packet_v2& packet) {
        const Key key{in.at("session").get<std::string>(), in.at("drawing").get<uint64_t>()};
        auto found = bindings.find(key);
        if (in.at("phase") == "begin" && found == bindings.end())
            return;
        auto id = in.at("id").get<std::string>();
        if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != id.npos)
            throw std::runtime_error("Invalid checkpoint ID");
        if (in.contains("error")) {
            captures.erase(id);
            error = "Snapshot failed";
            return;
        }
        if (in.at("phase") == "begin") {
            auto& captured = captures[id];
            captured.key = key;
            ++found->second.serial;
            captured.binding = found->second;
            found->second.observed = in.at("generation").get<uint64_t>();
            found->second.observed_seq = in.at("cursor").at("seq").get<uint64_t>();
            found->second.due = {};
            found->second.dirty = true;
            return;
        }
        // The user may have bound another asset between the save and the
        // asynchronous encoder's first chunk. Only the old binding may receive it.
        if (!captures.count(id))
            return;
        auto dir = captures.at(id).binding.outbox / id;
        if (in.at("offset") == 0) {
            if (!fs::create_directory(dir))
                throw std::runtime_error("Checkpoint already exists");
            auto& item = captures.at(id);
            item.output.exceptions(std::ios::failbit | std::ios::badbit);
            item.output.open(dir / "drawing.part", std::ios::binary);
        }
        auto& item = captures.at(id);
        if (item.key != key || item.received != in.at("offset").get<uint64_t>())
            throw std::runtime_error("Checkpoint sequence broken");
        if (packet.bytes)
            item.output.write(reinterpret_cast<const char*>(packet.data), packet.bytes);
        item.received += packet.bytes;
        if (!in.at("final").get<bool>())
            return;
        if (item.received != in.at("size").get<uint64_t>())
            throw std::runtime_error("Incomplete checkpoint");
        item.output.close();
        fs::rename(dir / "drawing.part", dir / "drawing.spider");
        const auto& b = item.binding;
        publish(dir, "checkpoint",
                {{"asset", b.asset},
                 {"branch", b.branch},
                 {"base", b.base},
                 {"id", id},
                 {"bytes", item.received},
                 {"operation", "save-" + id},
                 {"generation", in.at("generation")}});
        if (found != bindings.end() && found->second.epoch == b.epoch && found->second.serial == b.serial) {
            auto& current = found->second;
            current.latest = id;
            current.generation = in.at("generation").get<uint64_t>();
            current.dirty = current.observed != current.generation;
            arm(current);
            wake.notify_one();
        }
        captures.erase(id);
    }
    Json run(const Json& request, const star_packet_v2& packet) {
        auto id = request.at("id").get<std::string>();
        auto& in = request.at("input");
        const auto& prefs = request.at("settings").at("values");
        if (id == "configure") {
            std::lock_guard<std::mutex> lock(mutex);
            auto delay =
                std::chrono::seconds(prefs.at("automatic").get<bool>() ? prefs.at("idleSeconds").get<int>() : 0);
            if (delay != idle_delay) {
                idle_delay = delay;
                for (auto& pair : bindings)
                    arm(pair.second);
                wake.notify_one();
            }
            return Json::object();
        }
        if (id == "save" || id == "activity") {
            std::lock_guard<std::mutex> lock(mutex);
            if (id == "save")
                save(in, packet);
            else {
                Key key{in.at("session").get<std::string>(), in.at("drawing").get<uint64_t>()};
                auto it = bindings.find(key);
                if (it != bindings.end() && in.at("seq").get<uint64_t>() <= it->second.observed_seq)
                    return Json::object();
                if (it != bindings.end()) {
                    it->second.observed = in.at("generation").get<uint64_t>();
                    it->second.observed_seq = in.at("seq").get<uint64_t>();
                }
                if (it != bindings.end() && it->second.generation != it->second.observed) {
                    it->second.dirty = true;
                    it->second.due = {};
                }
            }
            return Json::object();
        }
        auto ctx = host.request(R"({"method":"project.get","params":{}})");
        if (!ctx)
            throw std::runtime_error("No active cut");
        auto view = Json::parse(ctx.packet.json);
        Key key{view.at("session").get<std::string>(), view.at("drawing").get<uint64_t>()};
        auto doc = host.request(Json{{"method", "document.get"}, {"params", {{"session", key.first}}}}.dump());
        if (!doc)
            throw std::runtime_error("Cannot read drawing");
        auto document = Json::parse(doc.packet.json);
        auto target = document.at("target");
        auto generation = target.at("generation").get<uint64_t>();
        std::lock_guard<std::mutex> lock(mutex);
        if (id == "unbind") {
            bindings.erase(key);
            return {{"bound", false}, {"message", "Drawing disconnected"}};
        }
        if (id == "bind") {
            auto asset = in.at("asset").get<std::string>(), branch = in.at("branch").get<std::string>(),
                 base = in.at("base").get<std::string>();
            if (asset.empty() || branch.empty() || base.empty() || branch == "main" || asset.size() > 256 ||
                branch.size() > 256 || base.size() > 256)
                throw std::runtime_error("Choose a personal branch and a base");
            auto destination = destination_for(prefs.at("outbox").get<std::string>());
            if (destination.empty())
                return {{"bound", false}, {"message", "Choose an outbox in plugin preferences"}};
            if (!idle.joinable())
                idle = std::thread([this] { timer(); });
            idle_delay =
                std::chrono::seconds(prefs.at("automatic").get<bool>() ? prefs.at("idleSeconds").get<int>() : 0);
            bindings[key] = {asset, branch, base};
            bindings[key].outbox = std::move(destination);
            bindings[key].epoch = ++next_binding;
        }
        auto it = bindings.find(key);
        if (it == bindings.end())
            return {{"bound", false}, {"message", "Bind the drawing to a remote asset first"}};
        auto& b = it->second;
        b.observed_seq = document.at("cursor").at("seq").get<uint64_t>();
        if (generation != b.observed) {
            b.observed = generation;
            if (generation != b.generation) {
                b.dirty = true;
                b.due = {};
            }
        }
        if (id == "queue") {
            auto snapshot = host.request(
                Json{{"method", "document.snapshot"}, {"params", {{"session", key.first}, {"target", target}}}}.dump());
            if (!snapshot)
                throw std::runtime_error(
                    "Cannot queue this snapshot. Use the normal Save command for a large drawing.");
            auto capture = checkpoint_id();
            Json spec = {{"id", capture},        {"phase", "begin"},      {"cursor", document.at("cursor")},
                         {"session", key.first}, {"drawing", key.second}, {"generation", generation}};
            star_packet_v2 block{};
            save(spec, block);
            block.data = snapshot.packet.data.data();
            block.bytes = uint32_t(snapshot.packet.data.size());
            spec.update(Json{{"phase", "chunk"}, {"offset", 0}, {"final", true}, {"size", block.bytes}});
            save(spec, block);
        }
        if (id == "commit")
            commit(b, false);
        auto receipt = acknowledgement(b.outbox, b);
        const std::string state = receipt.is_object() ? receipt.at("state").get<std::string>() : "";
        return {{"bound", true},
                {"receipt", receipt},
                {"asset", b.asset},
                {"branch", b.branch},
                {"checkpoint", b.latest},
                {"committed", b.last_commit},
                {"message", !error.empty()              ? error
                            : b.dirty                   ? "Save the newer drawing before committing"
                            : b.latest.empty()          ? "Ready to save"
                            : state == "forked"         ? "Saved to a separate branch"
                            : state == "committed"      ? "Personal branch updated"
                            : state == "pending"        ? "Waiting for the parent revision"
                            : b.latest == b.last_commit ? "Commit queued locally"
                            : state == "stored"         ? "Checkpoint stored"
                                                        : "Checkpoint queued locally"}};
    }
};
int32_t RETAS_CALL invoke(void* ptr, const star_packet_v2* p, star_reply_v2 send, void* sink) noexcept {
    try {
        auto request = Json::parse(p->json, p->json + p->length);
        auto result = static_cast<Remote*>(ptr)->run(request.at("params"), *p);
        return star::Packet{result.dump(), {}}.send(send, sink);
    } catch (const std::exception& e) {
        try {
            star::Packet{Json{{"message", e.what()}}.dump(), {}}.send(send, sink);
        } catch (...) {
        }
        return RETAS_FAILED;
    } catch (...) {
        return RETAS_FAILED;
    }
}
void RETAS_CALL shutdown(void* ptr) noexcept {
    delete static_cast<Remote*>(ptr);
}
}  // namespace
extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* out) {
    if (!star::compatible(host, out))
        return RETAS_INVALID;
    try {
        *out = {sizeof(*out), STAR_ABI_V2, new Remote(*host), invoke, shutdown};
        return RETAS_OK;
    } catch (...) {
        return RETAS_FAILED;
    }
}
