#include <retas/plugin.h>
#include <stdlib.h>

typedef struct State {
    const retas_host_v1* host;
    double width;
    int vertical;
} State;
static int32_t RETAS_CALL activate(void* opaque, uint32_t id, double value) {
    State* state = (State*)opaque;
    const retas_host_v1* h = state->host;
    if (id == 1)
        return h->command(h->user, RETAS_NEXT);
    if (id == 2) {
        state->width = value;
        return RETAS_OK;
    }
    if (id == 3) {
        state->vertical = (int)value;
        return RETAS_OK;
    }
    if (id != 4)
        return RETAS_INVALID;
    retas_context_v1 ctx = {0};
    ctx.size = sizeof(ctx);
    int32_t code = h->get_context(h->user, &ctx);
    if (code != RETAS_OK)
        return code;
    if (!ctx.is_dga)
        return RETAS_DENIED;
    retas_sample_v1 samples[5];
    for (int i = 0; i < 5; i++) {
        double f = .2 + i * .15;
        samples[i] =
            (retas_sample_v1){ctx.width * (state->vertical ? .5 : f), ctx.height * (state->vertical ? f : .5), 1};
    }
    return h->pen(h->user, &ctx, samples, 5, UINT64_C(0xffffa8583814e232), state->width);
}
static void RETAS_CALL shutdown_plugin(void* opaque) {
    free(opaque);
}
RETAS_EXPORT int32_t RETAS_CALL retas_plugin_load(const retas_host_v1* h, retas_plugin_v1* result) {
    if (!h || h->abi != RETAS_ABI_V1 || h->size < sizeof(*h) || !result || result->size < sizeof(*result))
        return RETAS_INVALID;
    const char* items[] = {"Horizontal", "Vertical"};
    const retas_control_v1 controls[] = {
        {sizeof(retas_control_v1),
         1,
         RETAS_BUTTON,
         RETAS_TOOL_PANEL,
         "Next drawing",
         "Switch drawing without saving",
         0,
         1,
         0,
         NULL,
         0},
        {sizeof(retas_control_v1), 2, RETAS_SLIDER, RETAS_INSPECTOR, "Guide width", "Pixels", 1, 24, 3, NULL, 0},
        {sizeof(retas_control_v1),
         3,
         RETAS_DROPDOWN,
         RETAS_INSPECTOR,
         "Direction",
         "Guide direction",
         0,
         1,
         0,
         items,
         2},
        {sizeof(retas_control_v1),
         4,
         RETAS_BUTTON,
         RETAS_INSPECTOR,
         "Draw guide",
         "Commit one undoable vector line",
         0,
         1,
         0,
         NULL,
         0}};
    for (unsigned i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        int32_t status = h->add_control(h->user, &controls[i]);
        if (status != RETAS_OK)
            return status;
    }
    State* state = (State*)calloc(1, sizeof(*state));
    if (!state)
        return RETAS_FAILED;
    state->host = h;
    state->width = 3;
    *result = (retas_plugin_v1){sizeof(*result), RETAS_ABI_V1, state, activate, shutdown_plugin};
    return RETAS_OK;
}
