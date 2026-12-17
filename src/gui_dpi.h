#ifndef GG_GUI_DPI_H
#define GG_GUI_DPI_H

#include <SDL3/SDL.h>
#include <math.h>

typedef struct {
    SDL_DisplayID display;
    float scale;
    int pixels_w, pixels_h;
    int width, height; /* unita' logiche, indipendenti dallo zoom del grafo */
} GuiDpi;

static inline float dpi_snap(float logical, float scale)
{
    return roundf(logical * scale) / scale;
}

/* Scala assoluta: non riutilizzare le dimensioni logiche del frame precedente. */
static inline bool dpi_sync(GuiDpi *dpi, SDL_Window *win, SDL_Renderer *ren,
                            float forced_scale)
{
    int w, h;
    if (!SDL_GetRenderOutputSize(ren, &w, &h) || w <= 0 || h <= 0)
        return false;
    float s = forced_scale > 0 ? forced_scale : SDL_GetWindowDisplayScale(win);
    if (!isfinite(s) || s <= 0)
        s = dpi->scale > 0 ? dpi->scale : 1.0f;
    if (!SDL_SetRenderScale(ren, s, s))
        return false;
    *dpi = (GuiDpi){ SDL_GetDisplayForWindow(win), s, w, h,
                     (int)ceilf(w / s), (int)ceilf(h / s) };
    return true;
}

#endif
