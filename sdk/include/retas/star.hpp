#pragma once
#include <retas/star.h>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace star {
struct Packet {
    std::string json{"{}"};
    std::vector<uint8_t> data;

    int send(star_reply_v2 reply, void* context) const noexcept {
        if (!reply || json.empty())
            return RETAS_INVALID;
        if (json.size() > STAR_JSON_LIMIT || data.size() > STAR_DATA_LIMIT)
            return STAR_LIMIT;
        const star_packet_v2 packet{json.data(), uint32_t(json.size()), data.data(), uint32_t(data.size())};
        return reply(context, &packet);
    }
};
struct Result {
    int status{RETAS_OK};
    Packet packet;
    explicit operator bool() const noexcept { return status == RETAS_OK; }
};

inline bool compatible(const star_host_v2* host, const star_plugin_v2* out) noexcept {
    return host && host->size >= sizeof(*host) && host->abi == STAR_ABI_V2 && host->call && out &&
           out->size >= sizeof(*out);
}

namespace detail {
struct Sink {
    Packet value;
    int status{RETAS_INVALID};
    bool called{};
    static int32_t RETAS_CALL receive(void* ptr, const star_packet_v2* p) noexcept {
        auto& s = *static_cast<Sink*>(ptr);
        if (std::exchange(s.called, true) || !p || !p->json || !p->length || (p->bytes && !p->data))
            return s.status = RETAS_INVALID;
        if (p->length > STAR_JSON_LIMIT || p->bytes > STAR_DATA_LIMIT)
            return s.status = STAR_LIMIT;
        try {
            s.value.json.assign(p->json, p->length);
            if (p->bytes)
                s.value.data.assign(p->data, p->data + p->bytes);
            return s.status = RETAS_OK;
        } catch (...) {
            return s.status = RETAS_FAILED;
        }
    }
};
}  // namespace detail

// Each response owns its storage. A transport failure never retries the original operation.
inline Result call(star_call_v2 fn, void* user, std::string_view json, const std::vector<uint8_t>& data = {}) {
    if (!fn || json.empty())
        return {RETAS_INVALID, {}};
    if (json.size() > STAR_JSON_LIMIT || data.size() > STAR_DATA_LIMIT)
        return {STAR_LIMIT, {}};
    const star_packet_v2 input{json.data(), uint32_t(json.size()), data.data(), uint32_t(data.size())};
    detail::Sink sink;
    int status = fn(user, &input, detail::Sink::receive, &sink);
    if ((status == RETAS_OK || sink.called) && sink.status != RETAS_OK)
        return {sink.status, {}};
    if (status < 0 || status > STAR_LIMIT)
        return {RETAS_FAILED, {}};
    return {status, std::move(sink.value)};
}

class Host {
    const star_host_v2* table_;

public:
    explicit Host(const star_host_v2& host) : table_(&host) {}
    bool has(uint32_t grants) const { return (table_->capabilities & grants) == grants; }
    Result request(std::string_view json, const std::vector<uint8_t>& data = {}) const {
        return call(table_->call, table_->user, json, data);
    }
};
}  // namespace star
