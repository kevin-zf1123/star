#include "retas/star.hpp"
#include <nlohmann/json.hpp>
#include <thread>
#include <cstdlib>
#include <chrono>
namespace {
using Json = nlohmann::json;
struct Probe {
    star::Host host;
    int reads{-1}, changes{}, receipts{}, failures{};
    bool delay{};
};
int32_t RETAS_CALL invoke(void* ptr, const star_packet_v2* packet, star_reply_v2 reply, void* sink) noexcept {
    try {
        auto& p = *static_cast<Probe*>(ptr);
        auto args = Json::parse(packet->json, packet->json + packet->length).at("params");
        auto& id = args.at("id");
        auto& input = args.at("input");
        auto response = Json::object();
        if (id == "second" && input.at("phase") != "cancel")
            response = {{"points", input.at("points")}, {"color", input.at("color")}, {"width", 1}};
        if (id == "slow") {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            response = {{"points", input.at("points")}};
        }
        if (id == "drop") {
            if (input.at("phase") == "update")
                std::_Exit(31);
            response = {{"points", input.at("points")}};
        }
        if (id == "badPlayback")
            response = {{"frames", {2147483647}}};
        if (id == "wrongSize")
            response = {{"format", "rgba8"}};
        if (id == "badThumb")
            response = {{"format", "rgba8"}, {"width", 4294967295u}, {"height", 4294967295u}};
        if (id == "widget")
            return RETAS_FAILED;
        if (id == "hang")
            p.delay = true;
        if (id == "work") {
            ++p.changes;
            auto request = Json{{"method", "document.get"}, {"params", {{"session", input.at("session")}}}};
            p.reads = p.host.request(request.dump()).status;
        }
        if (id == "receipt") {
            ++p.receipts;
            if (input.at("state") == "failed")
                ++p.failures;
        }
        if (id == "stats")
            response = {{"reads", p.reads}, {"changes", p.changes}, {"receipts", p.receipts}, {"failures", p.failures}};
        if (id == "request") {
            auto result = p.host.request(input.dump());
            auto code = result.packet.send(reply, sink);
            return code == RETAS_OK ? result.status : code;
        }
        if (id == "duplicate") {
            star::Packet r;
            (void)r.send(reply, sink);
            (void)r.send(reply, sink);
            return RETAS_OK;
        }
        if (id == "forget")
            return RETAS_OK;
        return star::Packet{response.dump(), {}}.send(reply, sink);
    } catch (...) {
        return RETAS_INVALID;
    }
}
void RETAS_CALL shutdown(void* ptr) {
    auto* p = static_cast<Probe*>(ptr);
    if (p->delay)
        std::this_thread::sleep_for(std::chrono::seconds(8));
    delete p;
}
}  // namespace
extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* out) {
    if (!star::compatible(host, out))
        return RETAS_INVALID;
    try {
        *out = {sizeof(*out), STAR_ABI_V2, new Probe{star::Host(*host)}, invoke, shutdown};
        return RETAS_OK;
    } catch (...) {
        return RETAS_FAILED;
    }
}
