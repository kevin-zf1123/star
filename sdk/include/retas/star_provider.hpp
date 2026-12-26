#pragma once
#include <retas/star.hpp>
#include <type_traits>

namespace star {
// An optional C++17 adapter. The provider is constructed once per activation and
// owns its resources until shutdown. No borrowed packet crosses the C boundary.
template <class Provider> int32_t load(const star_host_v2* host, star_plugin_v2* out) noexcept {
    static_assert(std::is_nothrow_destructible_v<Provider>);
    if (!compatible(host, out))
        return RETAS_INVALID;
    struct Adapter {
        static int32_t RETAS_CALL invoke(void* self, const star_packet_v2* p, star_reply_v2 send, void* sink) noexcept {
            if (!self || !p || !send || !p->json || !p->length || (p->bytes && !p->data))
                return RETAS_INVALID;
            if (p->length > STAR_JSON_LIMIT || p->bytes > STAR_DATA_LIMIT)
                return STAR_LIMIT;
            try {
                Packet request;
                request.json.assign(p->json, p->length);
                if (p->bytes)
                    request.data.assign(p->data, p->data + p->bytes);
                Result r = static_cast<Provider*>(self)->invoke(std::move(request));
                int status = r.packet.send(send, sink);
                return status == RETAS_OK ? r.status : status;
            } catch (...) {
                return RETAS_INVALID;
            }
        }
        static void RETAS_CALL shutdown(void* self) noexcept { delete static_cast<Provider*>(self); }
    };
    try {
        *out = {sizeof(*out), STAR_ABI_V2, new Provider(*host), Adapter::invoke, Adapter::shutdown};
        return RETAS_OK;
    } catch (...) {
        return RETAS_FAILED;
    }
}
}  // namespace star
