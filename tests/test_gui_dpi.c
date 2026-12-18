#include "gui_dpi.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #expr, SDL_GetError()); \
    return 1; \
} } while (0)

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window *win = SDL_CreateWindow("dpi", 1200, 900, 0);
    CHECK(win);
    SDL_Renderer *ren = SDL_CreateRenderer(win, "software");
    CHECK(ren);
    GuiDpi dpi = {0};
    const float scales[] = {1, 1.25f, 1.5f, 1.25f, 1};
    for (int i = 0; i < 25; ++i) {
        float s = scales[i % 5];
        CHECK(dpi_sync(&dpi, win, ren, s));
        CHECK(dpi.width * s == 1200 && dpi.height * s == 900);
        SDL_Event ev = {0};
        ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        ev.button.windowID = SDL_GetWindowID(win);
        ev.button.x = 123 * s;
        ev.button.y = 88 * s;
        CHECK(SDL_ConvertEventToRenderCoordinates(ren, &ev));
        CHECK(fabsf(ev.button.x - 123) < 0.001f);
        CHECK(fabsf(ev.button.y - 88) < 0.001f);
        float snapped = dpi_snap(13.33f, s) * s;
        CHECK(fabsf(snapped - roundf(snapped)) < 0.001f);
    }

    /* Lato interno del campo di ricerca: nessuna riga vuota fra i
     * riempimenti, anche col troncamento del renderer software. */
    SDL_Surface *bmp = SDL_LoadBMP(argv[1]);
    CHECK(bmp && bmp->w == 1200 && bmp->h == 900);
    float s = strtof(argv[2], NULL);
    for (int y = (int)(12 * s); y < (int)(32 * s); ++y) {
        Uint8 r, g, b, a;
        CHECK(SDL_ReadSurfacePixel(bmp, (int)(16 * s), y, &r, &g, &b, &a));
        CHECK(r == 15 && g == 17 && b == 23);
    }
    /* La miniatura in alto a destra contiene anche i nodi fuori vista e
     * il bordo blu del rettangolo della vista, a entrambi i DPI. */
    int green = 0, blue = 0;
    for (int y = (int)(50 * s); y < (int)(260 * s); ++y) {
        for (int x = bmp->w - (int)(196 * s); x < bmp->w; ++x) {
            Uint8 r, g, b, a;
            CHECK(SDL_ReadSurfacePixel(bmp, x, y, &r, &g, &b, &a));
            green += g > r + 60 && g > b + 30;
            blue += b > r + 120 && b > g + 70;
        }
    }
    CHECK(green > 0 && blue > 20);
    SDL_DestroySurface(bmp);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
