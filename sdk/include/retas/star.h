#ifndef RETAS_STAR_H
#define RETAS_STAR_H
/* Import the common types without asking a Windows linker to also export the ABI 1 entry. */
#define RETAS_NO_LEGACY_ENTRY
#include <retas/plugin.h>
#undef RETAS_NO_LEGACY_ENTRY

#ifdef __cplusplus
extern "C" {
#endif

#define STAR_ABI_V2 2u
#define STAR_JSON_LIMIT 1048576u
#define STAR_DATA_LIMIT 16777216u

/* Codes 0 through 4 and the low three capability bits are shared with ABI 1. */
enum star_status { STAR_CONFLICT = 5, STAR_BUSY = 6, STAR_UNSUPPORTED = 7, STAR_CANCELLED = 8, STAR_LIMIT = 9 };
enum star_capability {
    STAR_UI_OVERRIDE = 1u << 3,
    STAR_TOOLS = 1u << 4,
    STAR_DOCUMENT_READ = 1u << 5,
    STAR_DOCUMENT_WRITE = 1u << 6,
    STAR_TIMELINE_READ = 1u << 7,
    STAR_TIMELINE_WRITE = 1u << 8,
    STAR_PRODUCTION_READ = 1u << 9,
    STAR_PRODUCTION_WRITE = 1u << 10,
    STAR_EVENTS = 1u << 11,
    STAR_SERVICES = 1u << 12,
    STAR_STORAGE = 1u << 13,
    STAR_FILTERS = 1u << 14,
    STAR_FORMATS = 1u << 15,
    STAR_JOBS = 1u << 16,
    STAR_FILE_READ = 1u << 17,
    STAR_FILE_WRITE = 1u << 18,
    STAR_COMPANION = 1u << 19,
    STAR_PROTECTION = 1u << 20,
    STAR_WORKSPACE = 1u << 21,
    STAR_PROJECT_SAVE = 1u << 22,
    STAR_SYSTEM_CLIPBOARD = 1u << 23
};

/* All slices are borrowed for one call. JSON is a UTF-8 object without a terminator. */
typedef struct star_packet_v2 {
    const char* json;
    uint32_t length;
    const uint8_t* data;
    uint32_t bytes;
} star_packet_v2;
/* Reply exactly once on success, at most once on error, before returning from the call. */
typedef int32_t(RETAS_CALL* star_reply_v2)(void*, const star_packet_v2*);
typedef int32_t(RETAS_CALL* star_call_v2)(void*, const star_packet_v2*, star_reply_v2, void*);
typedef struct star_host_v2 {
    uint32_t size, abi, capabilities;
    void* user;
    /* Synchronous, only during invoke on the owning thread. Grants can be further restricted per call. */
    star_call_v2 call;
} star_host_v2;
typedef struct star_plugin_v2 {
    uint32_t size, abi;
    void* user;
    star_call_v2 invoke;
    void(RETAS_CALL* shutdown)(void*);
} star_plugin_v2;
typedef int32_t(RETAS_CALL* star_load_v2)(const star_host_v2*, star_plugin_v2*);
RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* result);

#ifdef __cplusplus
}
#endif
#endif
