#include <retas/plugin.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <process.h>
#define process_id _getpid
#else
#include <unistd.h>
#define process_id getpid
#endif

static int32_t RETAS_CALL activate(void* opaque, uint32_t id, double value) {
    (void)opaque;
    (void)value;
    if (id != 1)
        return RETAS_INVALID;
    _Exit(EXIT_FAILURE);
}
RETAS_EXPORT int32_t RETAS_CALL retas_plugin_load(const retas_host_v1* h, retas_plugin_v1* result) {
    if (!h || h->abi != RETAS_ABI_V1 || h->size < sizeof(*h) || !result || result->size < sizeof(*result))
        return RETAS_INVALID;
    if (h->command(h->user, RETAS_UNDO) != RETAS_DENIED)
        return RETAS_FAILED;
    char name[32];
    snprintf(name, sizeof(name), "%ld", (long)process_id());
    const retas_control_v1 c = {sizeof(c), 1, RETAS_BUTTON, RETAS_TOOL_PANEL, name, "Stop test extension", 0, 1, 0,
                                NULL,      0};
    if (h->add_control(h->user, &c) != RETAS_OK)
        return RETAS_FAILED;
    *result = (retas_plugin_v1){sizeof(*result), RETAS_ABI_V1, NULL, activate, NULL};
    return RETAS_OK;
}
