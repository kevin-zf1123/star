#include "bridge.hpp"
#include "protocol.hpp"
#include "../paths.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstdio>

namespace retas::studio::extension {
namespace {
using Json = nlohmann::json;
using transport::Endpoint;
using transport::Role;
namespace fs = std::filesystem;

// A private frame has a bounded control object and one raw byte slice. Validate
// both lengths before allocating. Nested plugin JSON is validated independently.
constexpr size_t envelope_limit = 8 * STAR_JSON_LIMIT;
void send(Endpoint pipe, Json value) {
    std::vector<uint8_t> data;
    if (value.contains("data")) {
        data = std::move(value.at("data").get_binary());
        value.erase("data");
    }
    auto bytes = value.dump();
    if (bytes.empty() || bytes.size() > envelope_limit || data.size() > STAR_DATA_LIMIT)
        throw std::length_error("Extension message too large");
    const uint32_t sizes[]{uint32_t(bytes.size()), uint32_t(data.size())};
    pipe.write({reinterpret_cast<const uint8_t*>(sizes), sizeof(sizes)});
    pipe.write({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    pipe.write(data);
}
Json receive(Endpoint pipe) {
    uint32_t sizes[2]{};
    if (!pipe.read({reinterpret_cast<uint8_t*>(sizes), sizeof(sizes)}))
        throw std::runtime_error("Extension process disconnected");
    if (!sizes[0] || sizes[0] > envelope_limit || sizes[1] > STAR_DATA_LIMIT)
        throw std::invalid_argument("Invalid extension frame");
    std::string text(sizes[0], '\0');
    if (!pipe.read({reinterpret_cast<uint8_t*>(text.data()), text.size()}))
        throw std::runtime_error("Extension message truncated");
    auto message = sdk::parse(text, envelope_limit);
    if (message.contains("data"))
        throw std::invalid_argument("Reserved extension field");
    if (sizes[1]) {
        std::vector<uint8_t> data(sizes[1]);
        if (!pipe.read(data))
            throw std::runtime_error("Extension data truncated");
        message["data"] = Json::binary(std::move(data));
    }
    return message;
}
star::Packet packet(const Json& message) {
    star::Packet p;
    p.json = sdk::string(message.at("json"), STAR_JSON_LIMIT);
    (void)sdk::parse(p.json);
    if (message.contains("data"))
        p.data = message.at("data").get_binary();
    return p;
}
Json response(const star::Result& result) {
    return {{"op", "result"},
            {"status", result.status},
            {"json", result.packet.json},
            {"data", Json::binary(result.packet.data)}};
}
star::Result answer(const Json& j) {
    return {int(sdk::number(j.at("status"), STAR_LIMIT)), packet(j)};
}
Json roundtrip(Endpoint pipe, const Json& value) {
    send(pipe, value);
    return receive(pipe);
}
Json context(const retas_context_v1& c) {
    return {{"drawing", c.drawing},
            {"generation", c.generation},
            {"layer", c.layer_identity},
            {"plane", c.plane_identity},
            {"width", c.width},
            {"height", c.height},
            {"dga", c.is_dga}};
}
retas_context_v1 read_context(const Json& value) {
    return {sizeof(retas_context_v1),
            value.at("dga").get<uint32_t>(),
            value.at("drawing").get<uint64_t>(),
            value.at("generation").get<uint64_t>(),
            value.at("layer").get<uint64_t>(),
            value.at("plane").get<uint64_t>(),
            value.at("width").get<int32_t>(),
            value.at("height").get<int32_t>()};
}
Json control(const Control& c) {
    return {{"id", c.id},       {"kind", c.kind},   {"slot", c.slot},   {"label", c.label}, {"tip", c.tip},
            {"min", c.minimum}, {"max", c.maximum}, {"value", c.value}, {"items", c.items}};
}
void register_control(const retas_host_v1& host, const Json& value) {
    const auto label = value.at("label").get<std::string>(), tip = value.at("tip").get<std::string>();
    auto items = value.at("items").get<std::vector<std::string>>();
    if (items.size() > UINT32_MAX)
        throw std::length_error("Too many choices in an extension control");
    std::vector<const char*> strings;
    for (auto& text : items)
        strings.push_back(text.c_str());
    retas_control_v1 entry{sizeof(entry),
                           value.at("id").get<unsigned>(),
                           value.at("kind").get<unsigned>(),
                           value.at("slot").get<unsigned>(),
                           label.c_str(),
                           tip.c_str(),
                           value.at("min").get<double>(),
                           value.at("max").get<double>(),
                           value.at("value").get<double>(),
                           strings.data(),
                           std::uint32_t(strings.size())};
    if (host.add_control(host.user, &entry) != RETAS_OK)
        throw std::invalid_argument("Invalid extension control");
}
Json dispatch(const retas_host_v1& host, const Json& message) {
    const auto op = message.at("op").get<std::string>();
    if (op == "context") {
        retas_context_v1 c{};
        c.size = sizeof(c);
        int status = host.get_context(host.user, &c);
        Json response{{"status", status}};
        if (status == RETAS_OK)
            response["context"] = context(c);
        return response;
    }
    if (op == "command")
        return {{"status", host.command(host.user, message.at("command").get<unsigned>())}};
    if (op != "pen")
        throw std::invalid_argument("Unexpected extension request");
    auto c = read_context(message.at("context"));
    auto& input = message.at("samples");
    if (!input.is_array() || input.empty() || input.size() > UINT32_MAX)
        throw std::invalid_argument("Invalid pen samples");
    std::vector<retas_sample_v1> points;
    points.reserve(input.size());
    for (const auto& point : input) {
        if (!point.is_array() || point.size() != 3)
            throw std::invalid_argument("Invalid extension point");
        points.push_back({point.at(0).get<double>(), point.at(1).get<double>(), point.at(2).get<double>()});
    }
    return {{"status", host.pen(host.user, &c, points.data(), std::uint32_t(points.size()),
                                message.at("color").get<std::uint64_t>(), message.at("width").get<double>())}};
}
PluginActions callbacks(Endpoint channel) {
    return {[channel](retas_context_v1& c) {
                const auto answer = roundtrip(channel, Json{{"op", "context"}});
                auto status = answer.at("status").get<int>();
                if (status == RETAS_OK)
                    c = read_context(answer.at("context"));
                return status;
            },
            [channel](unsigned op) {
                return roundtrip(channel, Json{{"op", "command"}, {"command", op}}).at("status").get<int>();
            },
            [channel](const retas_context_v1& c, std::span<const retas_sample_v1> samples, std::uint64_t color,
                      double width) {
                Json points = Json::array();
                for (auto& p : samples)
                    points.push_back(Json::array({p.x, p.y, p.pressure}));
                return roundtrip(channel, Json{{"op", "pen"},
                                               {"context", context(c)},
                                               {"samples", std::move(points)},
                                               {"color", color},
                                               {"width", width}})
                    .at("status")
                    .get<int>();
            },
            [channel](const PluginCaller&, const star::Packet& p) {
                return answer(
                    roundtrip(channel, {{"op", "request"}, {"json", p.json}, {"data", Json::binary(p.data)}}));
            },
            {}};
}
}  // namespace
Remote::Timeout::Timeout(transport::Process& process)
    : worker([this, &process] {
          std::unique_lock lock(mutex);
          while (!closed) {
              if (until == std::chrono::steady_clock::time_point{})
                  changed.wait(lock);
              else {
                  const auto deadline = until;
                  if (changed.wait_until(lock, deadline) == std::cv_status::timeout && until == deadline && !closed) {
                      process.terminate();
                      closed = true;
                  }
              }
          }
      }) {
}
Remote::Timeout::~Timeout() {
    {
        std::lock_guard lock(mutex);
        closed = true;
    }
    changed.notify_one();
    worker.join();
}
void Remote::Timeout::arm(bool on, std::chrono::milliseconds budget) {
    {
        std::lock_guard lock(mutex);
        until = on ? std::chrono::steady_clock::now() + budget : std::chrono::steady_clock::time_point{};
    }
    changed.notify_one();
}
Remote::Remote(const fs::path& program, const PluginInfo& info, const retas_host_v1& host, const star_host_v2* host2,
               std::stop_token stop)
    : child_(program, Role::Plugin), pipe_(child_.endpoint()), host_(host), host2_(host2), stop_(stop, Stop{child_}),
      initial_settings_(info.settings) {
    try {
        // Isolated jobs use their own stop source. Bound interactive callbacks
        // and discovery separately, including a library hanging in its load hook.
        timeout_ = std::make_unique<Timeout>(child_);
        timeout_->arm(true);
        auto reply = roundtrip(pipe_, Json{{"op", "load"},
                                           {"abi", info.abi},
                                           {"manifest", info.manifest},
                                           {"fingerprint", info.fingerprint},
                                           {"id", info.id},
                                           {"library", utf8(info.library)},
                                           {"capabilities", info.capabilities}});
        if (reply.contains("error"))
            throw std::runtime_error(reply.at("error").get<std::string>());
        if (reply.at("abi") != info.abi || !reply.at("controls").is_array())
            throw std::runtime_error("Incompatible extension process");
        if (info.abi == STAR_ABI_V2 && !reply.at("controls").empty())
            throw std::invalid_argument("Unexpected legacy controls");
        for (const auto& item : reply.at("controls"))
            register_control(host_, item);
        timeout_->arm(false);
        if (stop.stop_possible())
            timeout_.reset();
        running_ = true;
    } catch (...) {
        child_.terminate();
        throw;
    }
}
Remote::~Remote() {
    if (!running_)
        return;
    try {
        send(pipe_, Json{{"op", "shutdown"}});
    } catch (...) {
        child_.terminate();
    }
}
int Remote::activate(unsigned id, double value) {
    try {
        timeout_->arm(true);
        send(pipe_, Json{{"op", "activate"}, {"id", id}, {"value", value}});
        for (;;) {
            auto message = receive(pipe_);
            if (message.at("op") == "result") {
                timeout_->arm(false);
                return message.at("status").get<int>();
            }
            send(pipe_, dispatch(host_, message));
        }
    } catch (...) {
        running_ = false;
        child_.terminate();
        throw;
    }
}
star::Result Remote::invoke(const Contribution& c, const star::Packet& input, unsigned grants,
                            std::string_view settings) {
    try {
        if (timeout_) {
            auto interactive = c.grant == STAR_TOOLS || c.kind == "widget" || c.kind == "cursor" || c.kind == "overlay";
            timeout_->arm(true, interactive ? std::chrono::milliseconds(400) : std::chrono::seconds(10));
        }
        Json call = {{"op", "invoke"},
                     {"id", c.id},
                     {"grants", grants},
                     {"json", input.json},
                     {"data", Json::binary(input.data)}};
        // A detached job or stream retains its opening snapshot. A persistent
        // helper receives updates on the next call without inflating every pen packet.
        if (settings.empty())
            settings = initial_settings_;
        if (sent_settings_ != settings) {
            sent_settings_ = settings;
            call["settings"] = sent_settings_;
        }
        send(pipe_, std::move(call));
        for (;;) {
            auto message = receive(pipe_);
            if (message.at("op") == "result") {
                if (timeout_)
                    timeout_->arm(false);
                return answer(message);
            }
            if (message.at("op") != "request")
                throw std::invalid_argument("Unexpected extension call");
            if (!host2_)
                send(pipe_, response({RETAS_DENIED, {}}));
            else {
                auto p = packet(message);
                send(pipe_, response(star::call(host2_->call, host2_->user, p.json, p.data)));
            }
        }
    } catch (...) {
        running_ = false;
        child_.terminate();
        throw;
    }
}
int serve() {
    auto pipe = transport::inherited();
#ifdef _WIN32
    // Keep plugin output (printf, iostreams) off the private control pipe.
    HANDLE reply{};
    if (!DuplicateHandle(GetCurrentProcess(), pipe.output, GetCurrentProcess(), &reply, 0, FALSE,
                         DUPLICATE_SAME_ACCESS))
        transport::fail("Duplicate plugin response pipe");
    transport::Handle owned(reply);
    pipe.output = reply;
    if (!std::freopen("NUL", "wb", stdout))
        throw std::runtime_error("Cannot detach plugin stdout");
#endif
    try {
        auto request = receive(pipe);
        if (request.at("op") != "load")
            throw std::invalid_argument("Incompatible extension protocol");
        auto library = request.at("library").get<std::string>();
        const auto file = path_of(library);
        const auto id = request.at("id").get<std::string>();
        const auto granted = request.at("capabilities").get<unsigned>();
        Plugins plugins(callbacks(pipe), {}, true);
        plugins.scan(file.parent_path());
        auto entries = plugins.entries();
        auto it = std::ranges::find(entries, id, &PluginInfo::id);
        if (it == entries.end() || it->library != file || it->capabilities != granted || it->abi != request.at("abi") ||
            request.at("manifest") != it->manifest || request.at("fingerprint") != it->fingerprint)
            throw std::invalid_argument("The extension manifest has changed. Rescan the directory.");
        plugins.enable(id, granted, PluginMode::TrustedInProcess);
        auto controls = Json::array();
        for (const auto& item : plugins.controls())
            controls.push_back(control(item));
        send(pipe, Json{{"abi", it->abi}, {"controls", std::move(controls)}});
        auto contributions = plugins.contributions();
        for (;;) {
            auto message = receive(pipe);
            if (message.at("op") == "shutdown") {
                plugins.disable(id);
                return 0;
            }
            if (message.at("op") == "invoke" && it->abi == STAR_ABI_V2) {
                if (message.contains("settings"))
                    plugins.configure({{id, sdk::string(message.at("settings"), STAR_JSON_LIMIT)}});
                auto entry = std::ranges::find(contributions, sdk::identifier(message.at("id")), &Contribution::id);
                if (entry == contributions.end())
                    throw std::invalid_argument("Unknown contribution");
                send(pipe, response(plugins.invoke(*entry, packet(message),
                                                   unsigned(sdk::number(message.at("grants"), UINT32_MAX)))));
                continue;
            }
            if (message.at("op") != "activate" || it->abi != RETAS_ABI_V1)
                throw std::invalid_argument("Invalid activation");
            int status = plugins.activate(id, message.at("id").get<unsigned>(), message.at("value").get<double>());
            send(pipe, Json{{"op", "result"}, {"status", status}});
        }
    } catch (const std::exception& e) {
        try {
            send(pipe, Json{{"error", e.what()}});
        } catch (...) {
        }
        return 1;
    }
}
}  // namespace retas::studio::extension
