#ifndef RETAS_PLUGIN_H
#define RETAS_PLUGIN_H
#include <stdint.h>
#if defined(_WIN32)
#ifdef RETAS_PLUGIN_IMPLEMENTATION
#define RETAS_EXPORT __declspec(dllexport)
#else
#define RETAS_EXPORT
#endif
#define RETAS_CALL __cdecl
#else
#define RETAS_EXPORT __attribute__((visibility("default")))
#define RETAS_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif
#define RETAS_ABI_V1 1u
enum retas_status { RETAS_OK = 0, RETAS_INVALID = 1, RETAS_DENIED = 2, RETAS_STALE = 3, RETAS_FAILED = 4 };
enum retas_capability { RETAS_UI = 1, RETAS_COMMANDS = 2, RETAS_DRAW = 4 };
enum retas_control_kind { RETAS_BUTTON = 1, RETAS_SLIDER = 2, RETAS_DROPDOWN = 3 };
enum retas_slot { RETAS_TOOL_PANEL = 1, RETAS_INSPECTOR = 2 };
enum retas_command {
    RETAS_PREVIOUS = 1,
    RETAS_NEXT = 2,
    RETAS_UNDO = 3,
    RETAS_REDO = 4,
    RETAS_SELECT_PEN = 5,
    RETAS_SELECT_ERASER = 6,
    RETAS_SELECT_BUCKET = 7
};
typedef struct retas_context_v1 {
    uint32_t size;
    uint32_t is_dga;
    uint64_t drawing;
    uint64_t generation;
    uint64_t layer_identity, plane_identity;
    int32_t width, height;
} retas_context_v1;
// Coordinates in document pixels. Pressure is normalized after input remapping.
typedef struct retas_sample_v1 {
    double x, y, pressure;
} retas_sample_v1;
typedef struct retas_control_v1 {
    uint32_t size, id, kind, slot;
    const char* label; /* UTF-8. The host copies all strings during registration. */
    const char* tip;
    double minimum, maximum, initial;
    const char* const* items;
    uint32_t count;
} retas_control_v1;
typedef struct retas_host_v1 {
    uint32_t size, abi, capabilities;
    void* user;
    int32_t(RETAS_CALL* add_control)(void*, const retas_control_v1*);
    int32_t(RETAS_CALL* get_context)(void*, retas_context_v1*);
    int32_t(RETAS_CALL* command)(void*, uint32_t);
    int32_t(RETAS_CALL* pen)(void*, const retas_context_v1*, const retas_sample_v1*, uint32_t, uint64_t, double);
} retas_host_v1;
typedef struct retas_plugin_v1 {
    uint32_t size, abi;
    void* user;
    int32_t(RETAS_CALL* activate)(void*, uint32_t, double);
    void(RETAS_CALL* shutdown)(void*);
} retas_plugin_v1;
typedef int32_t(RETAS_CALL* retas_load_v1)(const retas_host_v1*, retas_plugin_v1*);
// All calls are synchronous on the UI thread. Host table valid through shutdown.
// Inputs borrowed only for the duration of the call. No exceptions across this ABI.
#if !defined(RETAS_NO_LEGACY_ENTRY)
RETAS_EXPORT int32_t RETAS_CALL retas_plugin_load(const retas_host_v1*, retas_plugin_v1*);
#endif
#ifdef __cplusplus
}
#endif
#endif
