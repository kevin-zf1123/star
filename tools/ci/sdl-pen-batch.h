/* STAR mobile input diagnostics. Included by the two patched SDL pen backends. */
#ifndef STAR_PEN_BATCH_H
#define STAR_PEN_BATCH_H

// The owning window registers a private SDL user event. Put the count
// before the first real point in this native delivery. The ID is a value,
// not a pointer to a touch or a provider object with a shorter lifetime.
static void STAR_PenBatch(SDL_Window *window, SDL_PenID pen, int points)
{
    if (window && pen && points > 0) {
        const Sint64 type = SDL_GetNumberProperty(SDL_GetWindowProperties(window), "spiderui.pen.batch", 0);
        if (type >= SDL_EVENT_USER && type < SDL_EVENT_LAST) {
            SDL_Event mark;
            SDL_zero(mark);
            mark.user.type = (Uint32)type;
            mark.user.windowID = SDL_GetWindowID(window);
            mark.user.code = points;
            mark.user.data1 = (void *)(uintptr_t)pen;
            SDL_PushEvent(&mark);
        }
    }
}
#endif
