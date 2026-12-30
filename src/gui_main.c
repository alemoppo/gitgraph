/* gui_main.c - finestra SDL3/SDL3_ttf sulla scena (fase 5/6).
 *
 * Uso: gitgraph [opzioni] [percorso-repo]
 *   senza percorso cerca il repo dell'exe, poi offre selezione o drag&drop;
 *   con percorso apre direttamente il repository (come gitgraph_dump).
 *   --font PERCORSO   font TrueType (default: un font di sistema)
 *   --width N         larghezza della finestra (default 1100)
 *   --height N        altezza della finestra (default 760)
 *   --headless        nessuna finestra visibile (driver video "dummy")
 *   --screenshot P    disegna un fotogramma, salva un BMP in P ed esce
 *   --frames N        disegna N fotogrammi ed esce
 *   --help            questo aiuto
 *
 * Il disegno vero e proprio e' qui; la geometria della scena (corsie, righe,
 * archi, blocchi dei branch, ancore dei tag) e la ricerca sotto il puntatore
 * sono in render.c, senza SDL. Refresh e Update richiedono un fetch esplicito.
 *
 * Comandi: click sinistro su un commit, su un blocco branch o su un'etichetta
 * tag per selezionare, click nel vuoto per deselezionare, C per copiare
 * nome del ramo o hash, Tab per il pannello dei dettagli, Esc per deselezionare
 * (poi uscire); frecce per scorrere, PagSu/PagGiu di una schermata, Home/Fine,
 * "+"/"-" per lo zoom, "0"
 * per tornare all'inizio; rotella del mouse per scorrere, Ctrl+rotella per lo
 * zoom, trascinamento col tasto sinistro per spostare la vista.
 * La toolbar in alto offre ricerca (hash, branch o tag), zoom, aggiorna,
 * pannello, filtro locale e azzera.
 */
#include "config.h"
#include "gitdata.h"
#include "gui_dpi.h"
#include "gui_open.h"
#include "gui_search.h"
#include "gui_tools.h"
#include "repo_tools.h"
#include "history.h"
#include "layout.h"
#include "render.h"
#include "util.h"

#include <SDL3/SDL.h>
#ifdef _WIN32
/* Lascia al CRT la chiamata a WinMain, che converte gli argomenti in UTF-8. */
#define SDL_MAIN_HANDLED
#endif
#include <SDL3/SDL_main.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Un'unica finestra e un unico font condivisi fra avvio e grafo, sul thread UI. */
static GuiDpi dpi;
static float headless_scale;

static void ui_font_size(TTF_Font *font, float pt)
{
    TTF_SetFontSize(font, pt * dpi.scale);
}

static bool sync_display(SDL_Window *win, SDL_Renderer *ren)
{
    GuiDpi old = dpi;
    if (!dpi_sync(&dpi, win, ren, headless_scale))
        return false;
    if ((old.display != dpi.display || old.scale != dpi.scale ||
         old.pixels_w != dpi.pixels_w || old.pixels_h != dpi.pixels_h) &&
        SDL_getenv("GITGRAPH_DEBUG_DPI")) {
        SDL_Log("DPI: display=%u scale=%.3f output=%dx%d logical=%dx%d",
                (unsigned)dpi.display, dpi.scale, dpi.pixels_w, dpi.pixels_h,
                dpi.width, dpi.height);
    }
    return true;
}

/* Passo base in unita' logiche di una corsia e di una riga, a zoom 1. */
#define LANE_W 200.0f
#define ROW_H ((float)RENDER_ROW_PX)
#define COMMIT_W 134.0f
#define COMMIT_H ((float)RENDER_CARD_HEIGHT_PX)
#define LABEL_MAX_W COMMIT_W
#define LABEL_PT 13.0f
#define LABEL_PAD 3.0f
#define PANEL_PT 12.0f
#define STATUS_PT 12.0f
#define PANEL_W 380
#define TOOLBAR_H 44
#define STATUS_H 24
#define ZOOM_MIN 0.35
#define ZOOM_MAX 4.0

#define NO_IDX ((size_t)-1)

typedef struct {
    const char *repo;
    const char *font;
    const char *screenshot;
    const char *select; /* --select HASH|BRANCH */
    const char *search; /* --search HASH|BRANCH|TAG */
    const char *filter; /* --filter local|ancestors:BRANCH */
    int width;
    int height;
    int frames;
    bool headless;
} Options;

typedef struct {
    double off_x; /* prima corsia visibile (in unita' di scena) */
    double off_y; /* prima riga visibile */
    double zoom;
    int width;  /* area del grafo (senza il pannello) */
    int height;
    bool center_edges; /* consente di centrare anche la prima riga/corsia */
} View;

typedef struct {
    GitData data;
    GraphConfig cfg;
    char config_notice[384];
    History hist;
    Layout lay;
    bool *branch_selection;
    Render sc;
    SDL_Texture *overview;
    GitWatch *watch;
} Model;

/* Cache delle texture di testo delle etichette, con politica LRU semplice:
 * testo, stile semantico e dimensione (quantizzata a 1/4 di punto) formano la
 * chiave. Evita di ricreare surface e texture a ogni fotogramma. */
typedef struct {
    char *key;
    SDL_Texture *tex;
    int w;
    int h;
    unsigned long long used;
} LabelTex;

typedef enum {
    FILTER_NONE,
    FILTER_LOCAL,    /* nasconde i riferimenti remoti */
    FILTER_ANCESTORS /* solo la storia ancestrale di un branch */
} FilterKind;

typedef enum { JOB_FETCH, JOB_PULL, JOB_GO_HERE, JOB_HISTORY } GitJob;

typedef struct {
    View view;
    int win_w; /* dimensioni in pixel della finestra */
    int win_h;
    bool panel_on;
    bool sel_active;
    bool sel_is_branch; /* true: la selezione e' un branch, non un commit */
    size_t sel_commit; /* commit selezionato (per un branch: la punta) */
    size_t sel_branch; /* indice del branch selezionato */
    size_t compare_base; /* primo commit della coppia, a sinistra nel diff */
    void *diff_process;
    GuiSettings settings;
    FilterKind filter;
    size_t filter_branch; /* branch del filtro ancestrale */
    const char *repo;     /* per F5: ricaricare lo stesso repository */
    char *repo_owned;     /* copia di repo, sostituibile con un drag&drop */
    char notice[256];     /* ultimo messaggio (percorso non valido, ecc.) */
    SDL_Thread *update;
    GitJob job; /* immutabile fino alla fine del thread */
    char target_hash[65];
    char *target_branch, *target_remote;
    char *history_path;
    StrBuf history_hashes;
    char *result_file;
    char update_error[256]; /* letto dalla GUI solo dopo SDL_WaitThread */
    char search[128];     /* testo del campo di ricerca della toolbar */
    size_t cursor;        /* offset UTF-8 */
    bool select_all;
    char copy_status[80];
    Uint64 copy_until;
    bool search_focus;    /* true: il campo di ricerca riceve il testo */
    size_t *search_hits;  /* commit dei risultati della ricerca messaggi */
    size_t search_hit_count;
    size_t search_hit_pos; /* indice del risultato corrente in search_hits */
    TTF_Font *font;       /* per misurare le etichette dopo un rebuild */
    LabelTex *ltex;       /* cache texture testo delle etichette */
    size_t ltex_count;
    size_t ltex_cap;
    unsigned long long ltex_tick;
} App;

/* Il dialogo di SDL e' asincrono e il callback puo' arrivare da un altro
 * thread. Il contesto vive in heap ed e' contato: un riferimento per la
 * schermata e uno per ogni dialogo pendente, cosi' il mutex non viene
 * distrutto finche' il callback non ha finito di usarlo. */
typedef struct {
    SDL_Mutex *lock;
    GuiRef *refs; /* contatore condiviso: vedi gui_open.h */
    char *path;
    char error[256];
    bool ready;
    bool busy;
} Picker;

typedef struct {
    Picker *picker;
    char message[512];
} StartState;

/* app_open_repo() e' definita prima di questi servizi: dichiararli qui evita
 * di dover spostare il blocco dell'apertura in fondo al file. */
static void picker_release(Picker *p);
static bool model_load(Model *m, const char *repo, const GuiSettings *settings,
                       char *err, size_t err_size);
static void model_free(Model *m);
static void app_clear_selection(App *app);
static void app_clear_search_hits(App *app);
static void app_resize(Model *m, App *app);
static void app_focus_commit(Model *m, App *app, size_t commit);
static void app_focus_point(Model *m, App *app, double x, double y);
static void app_focus_rect(Model *m, App *app, double x0, double y0,
                           double x1, double y1);
static void app_select_commit(Model *m, App *app, size_t commit);
static void app_select_branch(Model *m, App *app, size_t branch);
static bool app_apply_search(Model *m, App *app, const char *query, char *err,
                             size_t err_size);
static size_t utf8_char_len(const char *s, size_t remaining);
static float measure_text(TTF_Font *font, const char *s, size_t len);
static size_t fit_text_prefix(TTF_Font *font, const char *text, size_t len,
                              float max_w);

static const char *const g_font_candidates[] = {
    "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf",
    "C:/Windows/Fonts/tahoma.ttf",  "C:/Windows/Fonts/consola.ttf",
    NULL,
};

#ifdef GG_PORTABLE
int print_licenses(void);
#endif

static void print_help(void)
{
#ifdef GG_PORTABLE
    puts("gitgraph --licenses   licenze dei componenti inclusi");
#endif
    printf("uso: gitgraph [--font PERCORSO] [--width N] [--height N]\n"
           "              [--headless] [--screenshot P] [--frames N]\n"
           "              [--select HASH|BRANCH]\n"
           "              [--search TESTO]\n"
           "              [--filter local|ancestors:BRANCH]\n"
           "              [--help] [percorso-repo]\n"
           "  percorso-repo  se assente: repository dell'eseguibile o selezione cartella;\n"
           "                 in modalita' headless: directory corrente\n"
           "  --select       seleziona un commit (hash o prefisso) o un branch;\n"
           "                 col filtro deve restare visibile, altrimenti errore\n"
           "  --search       come la ricerca della toolbar: branch, tag, hash o\n"
           "                 prefisso di almeno 4 caratteri; altrimenti testo in\n"
           "                 messaggio/autore (almeno 2 caratteri)\n"
           "  --filter       vista filtrata: local (senza remoti) oppure\n"
           "                 ancestors:BRANCH (storia ancestrale del branch)\n"
           "comandi: click sinistro = seleziona, C = copia nome branch o hash, Tab =\n"
           "         pannello, Esc = deseleziona (poi esce), R = senza remoti,\n"
           "         B = antenati del branch selezionato (di nuovo: tutti),\n"
           "         A = azzera selezione e filtri, F5 = fetch e ricarica,\n"
           "         F3/Shift+F3 o Invio = risultato di ricerca successivo/\n"
           "         precedente,\n"
           "         frecce/rotella = scorrimento, Ctrl+rotella = zoom\n"
           "toolbar: ricerca (Ctrl+F, Invio), Repository (Ctrl+G), Refresh, Update (fast-forward),\n"
           "         Details, Local, Current Pos (centra HEAD), Default\n");
}

static double view_margin_x(const View *v)
{
    /* Il margine copre tutto il semiriquadro di una card centrata sulla corsia
     * (fino a LABEL_MAX_W): cosi' commit e blocchi-branch sulla prima e
     * sull'ultima corsia non vengono tagliati ai bordi della vista. */
    double half_w = fmax(COMMIT_W, LABEL_MAX_W) / 2.0;
    return fmin(12.0 + half_w * v->zoom, v->width / 2.0);
}

static double view_margin_y(const View *v)
{
    /* Mantiene il margine del grafo anche con i tag piu' bassi. */
    double top_space = (RENDER_CARD_H / 2.0 - RENDER_TAG_DY) * ROW_H;
    double room = fmax(v->height - COMMIT_H / 2.0 * v->zoom, v->height / 2.0);
    return fmin(8.0 + top_space * v->zoom, room);
}

static float px(const View *v, double x)
{
    return (float)((x - v->off_x) * LANE_W * v->zoom + view_margin_x(v));
}

static float py(const View *v, double y)
{
    return (float)((y - v->off_y) * ROW_H * v->zoom + view_margin_y(v) +
                   TOOLBAR_H);
}

#define LABEL_MIN_ZOOM 0.5f

/* Ampiezza in unita' di scena dell'area utile della vista (fra i margini).
 * Unica definizione usata da clamp, focus, culling e hit-test. */
static double view_span_x(const View *v)
{
    double s = (v->width - 2 * view_margin_x(v)) / (LANE_W * v->zoom);
    return s > 0.0 ? s : 0.0;
}

static double view_span_y(const View *v)
{
    double s = (v->height - view_margin_y(v) - 8.0 -
                COMMIT_H / 2.0 * v->zoom) / (ROW_H * v->zoom);
    return s > 0.0 ? s : 0.0;
}

static void view_clamp(View *v, double extent_x, double extent_y)
{
    if (v->zoom < ZOOM_MIN)
        v->zoom = ZOOM_MIN;
    if (v->zoom > ZOOM_MAX)
        v->zoom = ZOOM_MAX;
    double vis_x = view_span_x(v);
    double vis_y = view_span_y(v);
    double max_x = extent_x - vis_x;
    double max_y = extent_y - vis_y;
    if (max_x < 0)
        max_x = 0;
    if (max_y < 0)
        max_y = 0;
    double min_x = 0, min_y = 0;
    if (v->center_edges) {
        min_x = -vis_x / 2;
        min_y = (view_margin_y(v) - v->height / 2.0) / (ROW_H * v->zoom);
        max_x = fmax(max_x, extent_x + min_x);
        max_y = fmax(max_y, extent_y + min_y);
        min_y = fmin(0, min_y);
    }
    if (v->off_x < min_x)
        v->off_x = min_x;
    if (v->off_x > max_x)
        v->off_x = max_x;
    if (v->off_y < min_y)
        v->off_y = min_y;
    if (v->off_y > max_y)
        v->off_y = max_y;
}

/* Rettangolo con angoli arrotondati, riempito per righe orizzontali (il
 * renderer software non ha primitive arrotondate). */
static void fill_round_rect(SDL_Renderer *ren, float x, float y, float w,
                            float h, float rad)
{
    if (w <= 0.0f || h <= 0.0f)
        return;
    if (rad < 0.0f)
        rad = 0.0f;
    if (rad > w / 2.0f)
        rad = w / 2.0f;
    if (rad > h / 2.0f)
        rad = h / 2.0f;
    if (rad < 0.5f) {
        SDL_FRect r = { x, y, w, h };
        SDL_RenderFillRect(ren, &r);
        return;
    }
    /* Il renderer software tronca separatamente posizione e altezza.
     * Scandire i pixel fisici evita buchi a scale frazionarie. */
    float s = dpi.scale;
    int top = (int)roundf(y * s);
    int rows = (int)roundf((y + h) * s) - top;
    rad *= s;
    for (int iy = 0; iy < rows; iy++) {
        float py0 = (float)iy + 0.5f;
        float inset = 0.0f;
        if (py0 < rad) {
            float d = rad - py0;
            inset = rad - sqrtf(rad * rad - d * d);
        } else if (py0 > rows - rad) {
            float d = py0 - (rows - rad);
            inset = rad - sqrtf(rad * rad - d * d);
        }
        float left = roundf(x * s + inset);
        float right = roundf((x + w) * s - inset);
        if (right <= left)
            continue;
        /* Piccolo margine contro il troncamento dopo la divisione per s. */
        SDL_FRect row = { (left + 0.001f) / s, (top + iy + 0.001f) / s,
                          (right - left + 0.001f) / s, 1.001f / s };
        SDL_RenderFillRect(ren, &row);
    }
}

/* Segmento con spessore: qualche linea parallela (il renderer software non ha
 * uno spessore di linea). Lo spessore e' arrotondato a un numero di linee e
 * centrato rispetto all'asse, cosi' anche gli spessori pari restano sottili. */
static void thick_segment(SDL_Renderer *ren, float x0, float y0, float x1,
                          float y1, float w)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f)
        return;
    float nx = -dy / len, ny = dx / len;
    int n = (int)(w + 0.5f);
    if (n < 1)
        n = 1;
    for (int k = 0; k < n; k++) {
        float off = (float)k - (float)(n - 1) / 2.0f;
        SDL_RenderLine(ren, x0 + nx * off, y0 + ny * off, x1 + nx * off,
                       y1 + ny * off);
    }
}

static void dashed_segment(SDL_Renderer *ren, float x0, float y0, float x1,
                           float y1, float dash, float gap, float w)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f)
        return;
    float ux = dx / len, uy = dy / len;
    float t = 0;
    while (t < len) {
        float e = t + dash;
        if (e > len)
            e = len;
        thick_segment(ren, x0 + ux * t, y0 + uy * t, x0 + ux * e, y0 + uy * e, w);
        t = e + gap;
    }
}

static void stroke_path(SDL_Renderer *ren, const View *v, const RenderLine *ln,
                        float w)
{
    for (size_t i = 1; i < ln->n; i++) {
        float x0 = px(v, ln->pts[i - 1].x), y0 = py(v, ln->pts[i - 1].y);
        float x1 = px(v, ln->pts[i].x), y1 = py(v, ln->pts[i].y);
        if (ln->dashed)
            dashed_segment(ren, x0, y0, x1, y1, 7 * (float)v->zoom,
                           5 * (float)v->zoom, w);
        else
            thick_segment(ren, x0, y0, x1, y1, w);
    }
}

static void draw_text(SDL_Renderer *ren, TTF_Font *font, float x, float y,
                      const char *text, size_t len, SDL_Color fg)
{
    if (!font || len == 0)
        return;
    SDL_Surface *s = TTF_RenderText_Blended(font, text, len, fg);
    if (!s)
        return;
    SDL_Texture *t = SDL_CreateTextureFromSurface(ren, s);
    if (t) {
        SDL_FRect dst = { dpi_snap(x, dpi.scale), dpi_snap(y, dpi.scale),
                          s->w / dpi.scale, s->h / dpi.scale };
        SDL_RenderTexture(ren, t, NULL, &dst);
        SDL_DestroyTexture(t);
    }
    SDL_DestroySurface(s);
}

/* Stile delle etichette: i tag sono gialli. I blocchi dei branch sono verdi,
 * come i riferimenti di TortoiseSVN; HEAD si distingue con il testo in
 * grassetto e il riquadro corallo del commit. `id` separa le voci della cache
 * delle texture. */
typedef struct {
    int id;            /* identificatore dello stile per la cache texture */
    Uint8 fr, fg, fb; /* riempimento */
    Uint8 br, bg, bb; /* bordo */
    Uint8 tr, tg, tb; /* testo */
    float border_w;
    bool bold;
} LabelStyle;

static void anchor_style(LabelStyle *st)
{
    *st = (LabelStyle){ 4, 255, 246, 184, 155, 125, 48, 77, 56, 20, 1, false };
}

static void block_style(const RenderBranchBlock *b, LabelStyle *st)
{
    if (b->is_head)
        *st = (LabelStyle){ 3, 224, 246, 222, 83, 135, 85, 29, 79, 45, 1, true };
    else
        *st = (LabelStyle){ 0, 224, 246, 222, 83, 135, 85, 29, 79, 45, 1, false };
}

static void label_cache_clear(App *app)
{
    if (!app)
        return;
    for (size_t i = 0; i < app->ltex_count; i++) {
        free(app->ltex[i].key);
        if (app->ltex[i].tex)
            SDL_DestroyTexture(app->ltex[i].tex);
    }
    free(app->ltex);
    app->ltex = NULL;
    app->ltex_count = 0;
    app->ltex_cap = 0;
    app->ltex_tick = 0;
}

static uint8_t anchor_style_id(const LabelStyle *st)
{
    return (uint8_t)st->id;
}

static SDL_Texture *label_cache_get(App *app, SDL_Renderer *ren,
                                    TTF_Font *font, const char *text,
                                    const LabelStyle *st, int qpt, int *out_w,
                                    int *out_h)
{
    size_t need = strlen(text) + 48;
    char *key = xmalloc(need);
    snprintf(key, need, "%u|%d|%s", (unsigned)anchor_style_id(st), qpt,
              text);
    for (size_t i = 0; i < app->ltex_count; i++) {
        if (strcmp(app->ltex[i].key, key) == 0) {
            free(key);
            app->ltex[i].used = ++app->ltex_tick;
            if (out_w)
                *out_w = app->ltex[i].w;
            if (out_h)
                *out_h = app->ltex[i].h;
            return app->ltex[i].tex;
        }
    }

    TTF_SetFontStyle(font, st->bold ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL);
    TTF_SetFontSize(font, (float)qpt / 4.0f);
    SDL_Color fg = { st->tr, st->tg, st->tb, 255 };
    SDL_Surface *s = TTF_RenderText_Blended(font, text, 0, fg);
    if (!s) {
        free(key);
        return NULL;
    }
    SDL_Texture *tex = SDL_CreateTextureFromSurface(ren, s);
    int sw = s->w, sh = s->h;
    SDL_DestroySurface(s);
    if (!tex) {
        free(key);
        return NULL;
    }

    if (app->ltex_count == app->ltex_cap) {
        if (app->ltex_cap == 0) {
            app->ltex_cap = 32;
            app->ltex = xmalloc(app->ltex_cap * sizeof(LabelTex));
        } else if (app->ltex_count >= 128) {
            /* la voce meno recente lascia il posto alla nuova */
            size_t victim = 0;
            for (size_t i = 1; i < app->ltex_count; i++)
                if (app->ltex[i].used < app->ltex[victim].used)
                    victim = i;
            free(app->ltex[victim].key);
            if (app->ltex[victim].tex)
                SDL_DestroyTexture(app->ltex[victim].tex);
            if (victim != app->ltex_count - 1)
                app->ltex[victim] = app->ltex[app->ltex_count - 1];
            app->ltex_count--;
        } else {
            app->ltex_cap *= 2;
            app->ltex = xrealloc(app->ltex,
                                 app->ltex_cap * sizeof(LabelTex));
        }
    }
    LabelTex *e = &app->ltex[app->ltex_count++];
    e->key = key;
    e->tex = tex;
    e->w = sw;
    e->h = sh;
    e->used = ++app->ltex_tick;
    if (out_w)
        *out_w = sw;
    if (out_h)
        *out_h = sh;
    return tex;
}

static void draw_graph_text(SDL_Renderer *ren, TTF_Font *font, App *app,
                            const char *text, const LabelStyle *style,
                            SDL_FRect area, float pt, Uint8 alpha)
{
    if (area.w <= 0 || area.h <= 0)
        return;
    int qpt = (int)lroundf(pt * dpi.scale * 4.0f);
    int sw = 0, sh = 0;
    SDL_Texture *tex;
    /* Se i glifi non entrano, rasterizza a corpo minore. Mai deformare
     * una texture gia' pronta per adattarla al rettangolo. */
    for (;;) {
        if (qpt < 4)
            return;
        tex = label_cache_get(app, ren, font, text, style, qpt, &sw, &sh);
        if (!tex || sw <= 0 || sh <= 0)
            return;
        float fit = fminf(area.w * dpi.scale / sw, area.h * dpi.scale / sh);
        if (fit >= 1.0f)
            break;
        int next = (int)floorf(qpt * fit);
        qpt = next < qpt ? next : qpt - 1;
    }
    float w = sw / dpi.scale, h = sh / dpi.scale;
    SDL_FRect dst = { dpi_snap(area.x + (area.w - w) / 2.0f, dpi.scale),
                      dpi_snap(area.y + (area.h - h) / 2.0f, dpi.scale), w, h };
    SDL_SetTextureAlphaMod(tex, alpha);
    SDL_RenderTexture(ren, tex, NULL, &dst);
    SDL_SetTextureAlphaMod(tex, 255);
}

/* La stessa geometria e' usata per disegno e hit-test. */
static void draw_anchor(SDL_Renderer *ren, TTF_Font *font, App *app,
                        const View *v, const RenderAnchor *a, float label_pt,
                        Uint8 alpha)
{
    double rx0, ry0, rx1, ry1;
    render_label_rect(a, &rx0, &ry0, &rx1, &ry1);
    float lx = px(v, rx0);
    float ly = py(v, ry0);
    float lw = (float)((rx1 - rx0) * LANE_W * v->zoom);
    float lh = (float)((ry1 - ry0) * ROW_H * v->zoom);
    if (lw < 1.0f || lh < 1.0f)
        return;

    LabelStyle st;
    anchor_style(&st);
    float zoom = (float)v->zoom;
    float rad = 4.0f * zoom;
    float bw = fmaxf(1.0f, st.border_w * zoom);
    float cy = py(v, a->p.y);
    float edge_y = cy - COMMIT_H / 4.0f * zoom;
    float edge_x = px(v, a->p.x) + COMMIT_W / 2.0f * zoom;
    float label_y = ly + lh / 2.0f;
    float elbow_x = (edge_x + lx) / 2.0f;
    SDL_SetRenderDrawColor(ren, st.br, st.bg, st.bb, alpha);
    SDL_RenderLine(ren, edge_x, edge_y, elbow_x, edge_y);
    SDL_RenderLine(ren, elbow_x, edge_y, elbow_x, label_y);
    SDL_RenderLine(ren, elbow_x, label_y, lx, label_y);

    fill_round_rect(ren, lx, ly, lw, lh, rad);
    if (lw > 2.0f * bw && lh > 2.0f * bw) {
        SDL_SetRenderDrawColor(ren, st.fr, st.fg, st.fb,
                               alpha);
        fill_round_rect(ren, lx + bw, ly + bw, lw - 2.0f * bw,
                        lh - 2.0f * bw, rad - bw);
    }
    float pad = LABEL_PAD * zoom;
    SDL_FRect text_area = { lx + pad, ly + bw, lw - 2.0f * pad, lh - 2.0f * bw };
    const char *shown = a->display_text ? a->display_text : a->text;
    draw_graph_text(ren, font, app, shown, &st, text_area, label_pt, alpha);
}

/* Riquadro-commit verde del branch, in una riga propria sotto il primo
 * commit, collegato al commit da un tratto verticale. */
static void draw_branch_block(SDL_Renderer *ren, TTF_Font *font, App *app,
                              const View *v, const RenderBranchBlock *b,
                              float label_pt, Uint8 alpha)
{
    double rx0, ry0, rx1, ry1;
    render_block_rect(b, &rx0, &ry0, &rx1, &ry1);
    float lx = px(v, rx0);
    float ly = py(v, ry0);
    float lw = (float)((rx1 - rx0) * LANE_W * v->zoom);
    float lh = (float)((ry1 - ry0) * ROW_H * v->zoom);
    if (lw < 1.0f || lh < 1.0f)
        return;

    LabelStyle st;
    block_style(b, &st);
    float zoom = (float)v->zoom;
    float rad = 4.0f * zoom;
    float bw = fmaxf(1.0f, st.border_w * zoom);
    float cx = px(v, b->p.x);
    float commit_y = py(v, (double)b->row);
    float from_y = commit_y + COMMIT_H / 2.0f * zoom;
    if (ly > from_y) {
        SDL_SetRenderDrawColor(ren, st.br, st.bg, st.bb, alpha);
        SDL_RenderLine(ren, cx, from_y, cx, ly);
    }

    SDL_SetRenderDrawColor(ren, st.br, st.bg, st.bb, alpha);
    fill_round_rect(ren, lx, ly, lw, lh, rad);
    if (lw > 2.0f * bw && lh > 2.0f * bw) {
        SDL_SetRenderDrawColor(ren, st.fr, st.fg, st.fb, alpha);
        fill_round_rect(ren, lx + bw, ly + bw, lw - 2.0f * bw,
                        lh - 2.0f * bw, rad - bw);
    }
    if (font && v->zoom >= LABEL_MIN_ZOOM) {
        float pad = LABEL_PAD * zoom;
        SDL_FRect text_area = { lx + pad, ly + bw, lw - 2.0f * pad,
                                lh - 2.0f * bw };
        const char *shown = b->display_text ? b->display_text : b->text;
        draw_graph_text(ren, font, app, shown, &st, text_area, label_pt, alpha);
    }
}

/* Accorcia solo il testo grafico in display_text: `text` resta completo per
 * modello, dettagli e ricerche, e la funzione e' idempotente (ricalcola
 * display_text da text a ogni chiamata). Il testo che non sta nella larghezza
 * comune delle card viene abbreviato con "...". Il testo dei blocchi branch ha
 * il rappresentante per primo, cosi' l'abbreviazione non lo nasconde. */
static void prepare_graph_text(TTF_Font *font, const char *text, bool bold,
                               char **display_text)
{
    TTF_SetFontStyle(font, bold ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL);
    size_t len = strlen(text);
    float max_w = LABEL_MAX_W - 2.0f * LABEL_PAD;
    float tw = measure_text(font, text, len);
    free(*display_text);
    *display_text = NULL;
    if (tw > max_w) {
        size_t prefix = fit_text_prefix(font, text, len,
                                        max_w - measure_text(font, "...", 3));
        char *shortened = xmalloc(prefix + 4);
        memcpy(shortened, text, prefix);
        memcpy(shortened + prefix, "...", 4);
        *display_text = shortened;
    }
}

static void prepare_graph_labels(Render *sc, TTF_Font *font)
{
    if (!font)
        return;
    ui_font_size(font, LABEL_PT);
    for (size_t i = 0; i < sc->anchor_count; i++) {
        RenderAnchor *a = &sc->anchors[i];
        prepare_graph_text(font, a->text, false, &a->display_text);
    }
    for (size_t i = 0; i < sc->block_count; i++) {
        RenderBranchBlock *b = &sc->blocks[i];
        prepare_graph_text(font, b->text, b->is_head, &b->display_text);
    }
    TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
    render_place_row_labels(sc);
}

/* ---------------------------------------------------------------------------
 * Apertura del repository: argomento CLI, finestra di selezione o drag&drop.
 * Il percorso del repository resta un input: nessun file dell'applicazione
 * viene scritto dentro la cartella aperta.
 * -------------------------------------------------------------------------*/

static void SDLCALL picker_done(void *userdata, const char *const *files,
                                int filter)
{
    Picker *p = userdata;
    char *copy = NULL;
    char err[256] = "";
    bool got = gui_picker_result(files, filter, &copy, err, sizeof err);
    SDL_LockMutex(p->lock);
    p->busy = false;
    free(p->path);
    p->path = copy;
    p->ready = got;
    if (err[0])
        snprintf(p->error, sizeof p->error, "%.255s", err);
    SDL_UnlockMutex(p->lock);
    /* Rilascia il riferimento del dialogo: se la schermata e' gia' uscita,
     * questo e' l'ultimo riferimento e viene liberato tutto (dopo unlock). */
    picker_release(p);
}

static Picker *picker_new(void)
{
    Picker *p = xcalloc(1, sizeof *p);
    p->lock = SDL_CreateMutex();
    if (!p->lock) {
        free(p);
        return NULL;
    }
    p->refs = gui_ref_new(); /* riferimento della schermata */
    if (!p->refs) {
        SDL_DestroyMutex(p->lock);
        free(p);
        return NULL;
    }
    return p;
}

/* Rilascia un riferimento. Se era l'ultimo, distrugge tutto: il callback
 * asincrono ha il suo riferimento e non puo' quindi arrivare dopo. */
static void picker_release(Picker *p)
{
    if (!gui_ref_release(p->refs))
        return;
    free(p->path);
    SDL_DestroyMutex(p->lock);
    free(p);
}

static void picker_open(Picker *p, SDL_Window *win)
{
    bool open = false;
    SDL_LockMutex(p->lock);
    if (!p->busy) {
        p->busy = true;
        p->error[0] = '\0';
        /* Il chiamante (la schermata) detiene gia' un riferimento, quindi p
         * non puo' essere liberato prima di questo retain. Prenderlo qui,
         * prima di avviare il dialogo, evita che un callback molto rapido
         * cada nel periodo senza riferimento del dialogo. */
        gui_ref_retain(p->refs);
        open = true;
    }
    SDL_UnlockMutex(p->lock);
    if (open)
        SDL_ShowOpenFolderDialog(picker_done, p, win, NULL, false);
}

/* Restituisce true se il dialogo ha prodotto un percorso. In caso di errore
 * copia il messaggio in err, senza mai toccare la GUI dal callback. */
static bool picker_take(Picker *p, char **out, char *err, size_t err_size)
{
    bool ready = false;
    SDL_LockMutex(p->lock);
    if (p->ready) {
        *out = p->path;
        p->path = NULL;
        p->ready = false;
        ready = true;
    } else if (p->error[0]) {
        snprintf(err, err_size, "%s", p->error);
        p->error[0] = '\0';
    }
    SDL_UnlockMutex(p->lock);
    return ready;
}

static void draw_text_centered(SDL_Renderer *ren, TTF_Font *font, int w,
                               float y, const char *text, float pt,
                               SDL_Color fg)
{
    if (!font || !text)
        return;
    float old_pt = TTF_GetFontSize(font);
    ui_font_size(font, pt);
    float tw = measure_text(font, text, strlen(text));
    if (tw > 0)
        draw_text(ren, font, (w - tw) / 2.0f, y, text, strlen(text), fg);
    TTF_SetFontSize(font, old_pt);
}

static SDL_FRect start_button_rect(int w, int h)
{
    float bw = 280.0f, bh = 52.0f;
    SDL_FRect r = { (float)w / 2.0f - bw / 2.0f,
                    (float)h * 0.56f - bh / 2.0f, bw, bh };
    return r;
}

static bool point_in_rect(SDL_FRect r, float x, float y)
{
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

static void draw_start_screen(SDL_Renderer *ren, TTF_Font *font, int w, int h,
                              const char *message, bool busy)
{
    SDL_SetRenderDrawColor(ren, 18, 20, 26, 255);
    SDL_RenderClear(ren);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    SDL_Color title = { 235, 240, 250, 255 };
    SDL_Color body = { 190, 197, 210, 255 };
    SDL_Color bad = { 255, 150, 140, 255 };
    draw_text_centered(ren, font, w, (float)h * 0.24f, "gitgraph", 30.0f, title);
    draw_text_centered(ren, font, w, (float)h * 0.35f,
                       "Apri un repository Git", 20.0f, body);

    SDL_FRect b = start_button_rect(w, h);
    SDL_SetRenderDrawColor(ren, busy ? 45 : 40, busy ? 52 : 96,
                           busy ? 62 : 150, 255);
    SDL_RenderFillRect(ren, &b);
    draw_text_centered(ren, font, w, b.y + 14.0f,
                       busy ? "Selezione in corso..." : "Seleziona cartella",
                       18.0f, title);

    draw_text_centered(ren, font, w, b.y + b.h + 24.0f,
                       "Oppure trascina qui una cartella di repository", 16.0f,
                       body);
    draw_text_centered(ren, font, w, b.y + b.h + 50.0f,
                       "Invio apre la selezione, Esc esce", 14.0f, body);
    if (message && *message)
        draw_text_centered(ren, font, w, (float)h * 0.80f, message, 15.0f, bad);
}

/* Schermata iniziale: restituisce il percorso scelto (da liberare con free),
 * oppure NULL se l'utente chiude la finestra. */
static char *run_start_screen(SDL_Window *win, SDL_Renderer *ren,
                              TTF_Font *font,
                              const char *initial_message)
{
    StartState st;
    memset(&st, 0, sizeof st);
    if (initial_message)
        snprintf(st.message, sizeof st.message, "%.511s", initial_message);
    st.picker = picker_new();
    if (!st.picker) {
        fprintf(stderr, "mutex del selettore: %s\n", SDL_GetError());
        return NULL;
    }

    bool running = true;
    char *chosen = NULL;
    while (running && !chosen) {
        SDL_Event ev;
        /* Il callback del dialogo puo' arrivare da un altro thread senza
         * generare un evento SDL: un timeout breve lo rende visibile anche
         * quando la finestra e' ferma. */
        if (SDL_WaitEventTimeout(&ev, 100)) {
            do {
                if (ev.type == SDL_EVENT_QUIT) {
                    running = false;
                } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                    if (ev.key.key == SDLK_ESCAPE)
                        running = false;
                    else if (ev.key.key == SDLK_RETURN ||
                             ev.key.key == SDLK_KP_ENTER || ev.key.key == SDLK_O) {
                        st.message[0] = '\0';
                        picker_open(st.picker, win);
                    }
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                           ev.button.button == SDL_BUTTON_LEFT) {
                    if (!sync_display(win, ren) ||
                        !SDL_ConvertEventToRenderCoordinates(ren, &ev))
                        continue;
                    if (point_in_rect(start_button_rect(dpi.width, dpi.height), ev.button.x,
                                      ev.button.y)) {
                        st.message[0] = '\0';
                        picker_open(st.picker, win);
                    }
                } else if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data &&
                           !chosen) {
                    /* Uno solo dei percorsi consegnati in questo gruppo vince:
                     * non sovrascrivere (ne' perdere) una scelta valida. */
                    chosen = gui_repo_root(ev.drop.data);
                    if (!chosen)
                        snprintf(st.message, sizeof st.message,
                                 "percorso trascinato non valido");
                }
            } while (SDL_PollEvent(&ev));
        }

        char err[256] = "";
        char *picked = NULL;
        if (!chosen && picker_take(st.picker, &picked, err, sizeof err)) {
            chosen = gui_repo_root(picked);
            free(picked);
            if (!chosen)
                snprintf(st.message, sizeof st.message,
                         "percorso selezionato non valido");
        } else if (!chosen && err[0]) {
            snprintf(st.message, sizeof st.message, "%s", err);
        }

        if (running && !chosen) {
            if (!sync_display(win, ren))
                continue;
            bool busy = false;
            SDL_LockMutex(st.picker->lock);
            busy = st.picker->busy;
            SDL_UnlockMutex(st.picker->lock);
            draw_start_screen(ren, font, dpi.width, dpi.height, st.message, busy);
            SDL_RenderPresent(ren);
        }
    }
    picker_release(st.picker);
    if (!running) {
        free(chosen);
        return NULL;
    }
    return chosen;
}

static void repo_title(SDL_Window *win, const char *repo)
{
    char *title = NULL;
    if (SDL_asprintf(&title, "GitGraph - %s", repo) >= 0) {
        SDL_SetWindowTitle(win, title);
        SDL_free(title);
    }
}

/* Sostituisce il modello aperto (drop di un'altra cartella). In caso di
 * errore lascia il grafo corrente e mostra il messaggio nella barra di stato. */
static bool app_open_repo(Model *m, App *app, SDL_Window *win, TTF_Font *font,
                          const char *path)
{
    char err[1024];
    Model next;
    if (!model_load(&next, path, &app->settings, err, sizeof err)) {
        snprintf(app->notice, sizeof app->notice, "%.255s", err);
        fprintf(stderr, "errore: %s\n", err);
        return false;
    }
    char *owned = xstrdup(path);
    model_free(m);
    *m = next;
    m->hist.data = &m->data; /* il layout puo' essere ricalcolato da Settings */
    free(app->repo_owned);
    app->repo_owned = owned;
    app->repo = app->repo_owned;
    repo_title(win, app->repo);
    m->watch = gitwatch_open(m->data.repo_path);
    gitdata_diff_close(app->diff_process);
    app->diff_process = NULL;
    app->copy_until = 0;
    app_clear_selection(app);
    app_clear_search_hits(app);
    app->filter = FILTER_NONE;
    app->filter_branch = NO_IDX;
    app->view.zoom = 1.0;
    app->view.center_edges = false;
    app->view.off_x = 0;
    app->view.off_y = 0;
    app->search[0] = '\0';
    if (app->search_focus && win)
        SDL_StopTextInput(win);
    app->search_focus = false;
    render_build(&m->sc, &m->data, &m->hist, &m->lay, NULL);
    prepare_graph_labels(&m->sc, font);
    app_resize(m, app);
    app->notice[0] = '\0';
    return true;
}

static void load_config(Model *m)
{
    const GitData *data = &m->data;
    GraphConfig *cfg = &m->cfg;
    size_t n = 0;
    ConfigBranch *branches =
        xmalloc((data->ref_count ? data->ref_count : 1) * sizeof(ConfigBranch));
    for (size_t i = 0; i < data->ref_count; i++) {
        if (data->refs[i].kind == REF_TAG)
            continue;
        const char *name = data->refs[i].name;
        const char *canonical = name;
        if (data->refs[i].kind == REF_REMOTE_BRANCH) {
            const char *slash = strchr(name, '/');
            if (slash && slash[1])
                canonical = slash + 1;
        }
        branches[n].name = name;
        branches[n].canonical = canonical;
        n++;
    }
    char *cfg_path = config_path_in_repo(data->repo_path);
    ConfigReport report;
    char err[1024];
    bool ok =
        config_load(cfg, cfg_path, branches, n, &report, err, sizeof err);
    for (size_t i = 0; i < report.count; i++)
        fprintf(stderr, "%s: %s\n",
                report.items[i].level == CONFIG_DIAG_ERROR ? "errore" : "avviso",
                report.items[i].text);
    if (!ok)
        fprintf(stderr, "%s: configurazione ignorata\n", err);
    if (report.count) {
        size_t first = 0;
        while (first + 1 < report.count && report.items[first].level != CONFIG_DIAG_ERROR)
            ++first;
        const char *description = report.items[first].text;
        size_t path_len = strlen(cfg_path);
        if (!strncmp(description, cfg_path, path_len))
            description += path_len;
        snprintf(m->config_notice, sizeof m->config_notice, "%s graph.cfg%s%s",
                 ok ? "Avviso" : "Errore", *description == ':' ? "" : ": ", description);
    } else if (!ok) {
        SDL_strlcpy(m->config_notice, err, sizeof m->config_notice);
    }
    free(cfg_path);
    config_report_free(&report);
    free(branches);
    /* un file rifiutato non e' un errore: resta il solo tronco implicito */
}

static bool model_load(Model *m, const char *repo, const GuiSettings *settings,
                       char *err, size_t err_size)
{
    memset(m, 0, sizeof *m);
    if (!gitdata_load(&m->data, repo, err, err_size))
        return false;
    load_config(m);
    if (!history_build(&m->hist, &m->data, &m->cfg, err, err_size)) {
        config_free(&m->cfg);
        gitdata_free(&m->data);
        memset(m, 0, sizeof *m);
        return false;
    }
    layout_build_mode(&m->lay, &m->hist, !settings->separate);
    return true;
}

static void model_free(Model *m)
{
    free(m->branch_selection);
    gitwatch_close(m->watch);
    if (m->overview)
        SDL_DestroyTexture(m->overview);
    render_free(&m->sc);
    layout_free(&m->lay);
    history_free(&m->hist);
    config_free(&m->cfg);
    gitdata_free(&m->data);
    memset(m, 0, sizeof *m);
}

static void app_clear_selection(App *app)
{
    app->compare_base = NO_IDX;
    app->sel_active = false;
    app->sel_is_branch = false;
    app->sel_commit = NO_IDX;
    app->sel_branch = NO_IDX;
}

static void app_clear_search_hits(App *app)
{
    free(app->result_file);
    app->result_file = NULL;
    free(app->search_hits);
    app->search_hits = NULL;
    app->search_hit_count = 0;
    app->search_hit_pos = 0;
}

/* Nelle finestre strette il pannello lascia comunque spazio al grafo. */
static void app_resize(Model *m, App *app)
{
    app->view.width = app->win_w;
    if (app->panel_on) {
        int graph_min = app->win_w / 2 < 160 ? app->win_w / 2 : 160;
        app->view.width = app->win_w - PANEL_W;
        if (app->view.width < graph_min)
            app->view.width = graph_min;
    }
    app->view.height = app->win_h - TOOLBAR_H - STATUS_H;
    if (app->view.height < 1)
        app->view.height = 1;
    view_clamp(&app->view, m->sc.extent_x, m->sc.extent_y);
}

/* Porta un rettangolo di scena nell'area visibile, senza spostare la vista se
 * e' gia' tutto visibile. Un rettangolo piu' ampio dell'area utile viene
 * centrato. La scena filtrata usa le coordinate compatte correnti, quindi
 * questo funziona anche dopo un filtro. */
static void app_focus_rect(Model *m, App *app, double x0, double y0,
                           double x1, double y1)
{
    View *v = &app->view;
    double span_x = view_span_x(v);
    double span_y = view_span_y(v);
    double left = v->off_x;
    double top = v->off_y;
    double right = left + span_x;
    double bottom = top + span_y;
    if (x1 - x0 >= span_x)
        v->off_x = (x0 + x1) / 2.0 - span_x / 2.0;
    else if (x0 < left)
        v->off_x = x0;
    else if (x1 > right)
        v->off_x = x1 - span_x;
    if (y1 - y0 >= span_y)
        v->off_y = (y0 + y1) / 2.0 - span_y / 2.0;
    else if (y0 < top)
        v->off_y = y0;
    else if (y1 > bottom)
        v->off_y = y1 - span_y;
    view_clamp(v, m->sc.extent_x, m->sc.extent_y);
}

/* Porta un punto di scena nell'area visibile, senza spostare la vista se e'
 * gia' visibile. La scena filtrata usa le coordinate compatte correnti,
 * quindi questo funziona anche dopo un filtro. */
static void app_focus_point(Model *m, App *app, double x, double y)
{
    app_focus_rect(m, app, x, y, x, y);
}

/* Porta un commit selezionato nell'area visibile, senza spostare la vista se
 * il nodo e' gia' visibile. */
static void app_focus_commit(Model *m, App *app, size_t commit)
{
    if (!render_has_commit(&m->sc, commit))
        return;
    const RenderDot *dot = &m->sc.dots[m->sc.dot_by_commit[commit]];
    app_focus_point(m, app, (double)dot->p.x, (double)dot->p.y);
}

/* Ricostruisce la scena col filtro corrente. I filtri sono maschere di commit
 * visibili: Layout e History restano intatti. */
static void scene_rebuild(Model *m, App *app)
{
    if (m->overview) {
        SDL_DestroyTexture(m->overview);
        m->overview = NULL;
    }
    app->view.center_edges = false;
    render_free(&m->sc);
    bool *mask = NULL;
    RenderFilter f;
    memset(&f, 0, sizeof f);
    if (app->filter == FILTER_LOCAL) {
        mask = xmalloc((m->lay.commit_count ? m->lay.commit_count : 1) *
                       sizeof(bool));
        render_filter_local(&m->data, &m->hist, &m->lay, mask);
        f.visible = mask;
        f.flags = RENDER_F_HIDE_REMOTES;
    } else if (app->filter == FILTER_ANCESTORS &&
               app->filter_branch < m->hist.branch_count) {
        mask = xmalloc((m->lay.commit_count ? m->lay.commit_count : 1) *
                       sizeof(bool));
        render_filter_ancestors(&m->lay,
                                m->hist.branches[app->filter_branch].tip_pos,
                                mask);
        f.visible = mask;
    }
    if (mask) {
        render_build(&m->sc, &m->data, &m->hist, &m->lay, &f);
        free(mask);
    } else {
        render_build(&m->sc, &m->data, &m->hist, &m->lay, NULL);
    }
    prepare_graph_labels(&m->sc, app->font);
    app_resize(m, app);
}

static void app_apply_filter(Model *m, App *app, FilterKind kind, size_t branch)
{
    app->filter = kind;
    app->filter_branch = (kind == FILTER_ANCESTORS) ? branch : NO_IDX;
    app_clear_search_hits(app);
    scene_rebuild(m, app);
    if (app->sel_active && !render_has_commit(&m->sc, app->sel_commit))
        app_clear_selection(app);
    else if (app->compare_base != NO_IDX && !render_has_commit(&m->sc, app->compare_base))
        app->compare_base = NO_IDX;
}

static void center_head(Model *m, App *app)
{
    size_t ci = m->data.head_hash ? gitdata_find_commit(&m->data, m->data.head_hash) : NO_IDX;
    if (ci == NO_IDX) {
        snprintf(app->notice, sizeof app->notice, "Nessun commit HEAD");
        return;
    }
    if (!render_has_commit(&m->sc, ci) && app->filter != FILTER_NONE) {
        app_apply_filter(m, app, FILTER_NONE, NO_IDX);
        snprintf(app->notice, sizeof app->notice, "Filtro rimosso per mostrare HEAD");
    }
    View *v = &app->view;
    if (render_has_commit(&m->sc, ci)) {
        const RenderDot *d = &m->sc.dots[m->sc.dot_by_commit[ci]];
        v->center_edges = true;
        v->off_x = d->p.x - view_span_x(v) / 2;
        v->off_y = d->p.y + (view_margin_y(v) - v->height / 2.0) / (ROW_H * v->zoom);
        view_clamp(v, m->sc.extent_x, m->sc.extent_y);
    }
}

/* Tasto A: via selezione e filtri, vista intera. */
static void app_reset(Model *m, App *app)
{
    app_clear_selection(app);
    app_clear_search_hits(app);
    app->filter = FILTER_NONE;
    app->filter_branch = NO_IDX;
    scene_rebuild(m, app);
}

/* Dopo Update ricostruisce modello, layout e scena. Ripristina filtro e
 * selezione per nome o hash quando ancora disponibili. */
static bool app_reload(Model *m, App *app)
{
    char *keep = NULL;
    FilterKind kind = app->filter;
    if (kind == FILTER_ANCESTORS && app->filter_branch < m->hist.branch_count)
        keep = xstrdup(m->hist.branches[app->filter_branch].name);
    bool old_sel = app->sel_active;
    bool old_sel_branch = app->sel_is_branch;
    char *old_branch = NULL;
    char *old_hash = NULL;
    if (old_sel && old_sel_branch && app->sel_branch < m->hist.branch_count)
        old_branch = xstrdup(m->hist.branches[app->sel_branch].name);
    if (old_sel && !old_sel_branch && app->sel_commit < m->data.commit_count)
        old_hash = xstrdup(m->data.commits[app->sel_commit].hash);
    Model next;
    char err[1024];
    if (!model_load(&next, app->repo, &app->settings, err, sizeof err)) {
        snprintf(app->notice, sizeof app->notice, "%.255s", err);
        fprintf(stderr, "errore: %s\n", err);
        free(keep);
        free(old_branch);
        free(old_hash);
        return false;
    }
    if (m->watch)
        next.watch = gitwatch_open(next.data.repo_path);
    /* Gli indici del modello cambiano anche per un solo nuovo commit.
     * Conserva la coppia del confronto e i risultati ancora disponibili. */
    size_t compare = app->compare_base < m->data.commit_count ?
        gitdata_find_commit(&next.data, m->data.commits[app->compare_base].hash) : NO_IDX;
    for (size_t i = 0; i < app->search_hit_count; ++i) {
        size_t ci = app->search_hits[i];
        app->search_hits[i] = gitdata_find_commit(&next.data, m->data.commits[ci].hash);
    }
    model_free(m);
    *m = next;
    m->hist.data = &m->data;
    app_clear_selection(app);
    app->filter = FILTER_NONE;
    app->filter_branch = NO_IDX;
    if (kind == FILTER_LOCAL) {
        app->filter = FILTER_LOCAL;
    } else if (kind == FILTER_ANCESTORS) {
        size_t bi = keep ? history_find_branch(&m->hist, keep) : NO_IDX;
        if (bi != NO_IDX && m->hist.branches[bi].tip_pos != NO_IDX) {
            app->filter = FILTER_ANCESTORS;
            app->filter_branch = bi;
        }
    }
    scene_rebuild(m, app);
    size_t count = 0, pos = 0;
    for (size_t i = 0; i < app->search_hit_count; ++i) {
        size_t ci = app->search_hits[i];
        if (!render_has_commit(&m->sc, ci)) continue;
        if (i <= app->search_hit_pos) pos = count;
        app->search_hits[count++] = ci;
    }
    app->search_hit_count = count;
    app->search_hit_pos = pos;
    if (!count) app_clear_search_hits(app);
    if (old_sel) {
        if (old_sel_branch && old_branch) {
            size_t bi = history_find_branch(&m->hist, old_branch);
            if (bi != NO_IDX)
                app_select_branch(m, app, bi);
        } else if (old_hash) {
            size_t ci = gitdata_find_commit(&m->data, old_hash);
            if (ci != NO_IDX && render_has_commit(&m->sc, ci))
                app_select_commit(m, app, ci);
        }
    }
    if (app->sel_active && !app->sel_is_branch && render_has_commit(&m->sc, compare))
        app->compare_base = compare;
    free(keep);
    free(old_branch);
    free(old_hash);
    app->notice[0] = '\0';
    return true;
}

/* Durante il lavoro il percorso resta di proprieta' di App. Un eventuale
 * cambio repository viene rimandato fino alla chiusura del thread. */
static int SDLCALL update_worker(void *data)
{
    App *app = data;
    if (app->job == JOB_HISTORY)
        return repo_history(app->repo, app->history_path, &app->history_hashes) ? 0 : 1;
    if (app->job == JOB_GO_HERE)
        return gitdata_go_here(app->repo, app->target_hash, app->target_branch,
                               app->target_remote, app->update_error,
                               sizeof app->update_error) ? 0 : 1;
    return gitdata_update(app->repo, app->job == JOB_PULL, app->update_error,
                          sizeof app->update_error) ? 0 : 1;
}

static void start_update(App *app, GitJob job)
{
    if (app->update)
        return;
    app->job = job;
    app->update = SDL_CreateThread(update_worker, "git-update", app);
    if (!app->update)
        snprintf(app->notice, sizeof app->notice, "%s: %.240s",
                 job == JOB_GO_HERE ? "Go here" : job == JOB_HISTORY ? "File history" :
                 job == JOB_PULL ? "Update" : "Refresh",
                 SDL_GetError());
}

static void app_show_search_hit(Model *m, App *app);

static void finish_history(Model *m, App *app, int result)
{
    const StrBuf *log = &app->history_hashes;
    if (result) {
        SDL_strlcpy(app->notice, log->data, sizeof app->notice);
    } else {
        size_t *hits = xmalloc((log->len / 40 + 1) * sizeof *hits);
        size_t n = 0;
        for (size_t pos = 0; pos < log->len;) {
            const char *hash = log->data + pos;
            size_t ci = gitdata_find_commit(&m->data, hash);
            if (ci != NO_IDX && render_has_commit(&m->sc, ci)) hits[n++] = ci;
            pos += strlen(hash) + 1;
        }
        if (n) {
            app_clear_search_hits(app);
            app->search[0] = '\0';
            app->cursor = 0;
            app->select_all = false;
            app->result_file = xstrdup(app->history_path);
            app->search_hits = hits;
            app->search_hit_count = n;
            app_show_search_hit(m, app);
        } else {
            free(hits);
            SDL_strlcpy(app->notice, log->len ? "Nessun commit del file visibile nel grafo" :
                        "Nessuna cronologia del file da HEAD", sizeof app->notice);
        }
    }
    free(app->history_path);
    app->history_path = NULL;
    sb_free(&app->history_hashes);
}

static void finish_update(Model *m, App *app)
{
    int result;
    SDL_WaitThread(app->update, &result);
    app->update = NULL;
    if (app->job == JOB_HISTORY) {
        finish_history(m, app, result);
        return;
    }
    if (app->job == JOB_GO_HERE) {
        app->copy_until = 0;
        bool loaded = app_reload(m, app);
        bool attached = app->target_branch != NULL;
        bool expected = loaded && m->data.head_hash && !strcmp(m->data.head_hash, app->target_hash) &&
            (attached ? m->data.head_branch && !strcmp(m->data.head_branch, app->target_branch)
                      : !m->data.head_branch);
        char *remote = app->target_remote;
        free(app->target_branch);
        app->target_branch = app->target_remote = NULL;
        if (!loaded) {
            free(remote);
            return;
        }
        if (result) {
            SDL_strlcpy(app->notice, app->update_error, sizeof app->notice);
        } else if (expected) {
            app_select_commit(m, app, gitdata_find_commit(&m->data, m->data.head_hash));
            center_head(m, app);
            if (remote)
                snprintf(app->notice, sizeof app->notice, "Branch attivo: %s  |  Tracking: %s",
                         m->data.head_branch, remote);
            else if (attached)
                snprintf(app->notice, sizeof app->notice, "Branch attivo: %s (%.12s)",
                         m->data.head_branch, m->data.head_hash);
            else
                snprintf(app->notice, sizeof app->notice, "HEAD su %.12s", m->data.head_hash);
        } else {
            snprintf(app->notice, sizeof app->notice, "HEAD diverso dal commit richiesto");
        }
        free(remote);
        return;
    }
    /* Anche dopo un merge rifiutato, il fetch puo' aver aggiornato i remoti. */
    if (app_reload(m, app))
        snprintf(app->notice, sizeof app->notice, "%s",
                 result ? app->update_error :
                 (app->job == JOB_PULL ? "Aggiornamento completato" : "Fetch completato"));
    if (result)
        fprintf(stderr, "%s\n", app->update_error);
}

static void app_select_commit(Model *m, App *app, size_t commit)
{
    if (commit >= m->data.commit_count)
        return;
    app->sel_active = true;
    app->sel_is_branch = false;
    app->compare_base = NO_IDX;
    app->sel_commit = commit;
    app->sel_branch = NO_IDX;
    app->panel_on = true;
    app_resize(m, app);
    app_focus_commit(m, app, commit);
}

static void app_select_branch(Model *m, App *app, size_t branch)
{
    if (branch >= m->hist.branch_count)
        return;
    size_t tip = m->hist.branches[branch].tip_pos;
    if (tip == NO_IDX || tip >= m->data.commit_count)
        return;
    app->sel_active = true;
    app->sel_is_branch = true;
    app->compare_base = NO_IDX;
    app->sel_commit = tip;
    app->sel_branch = branch;
    if (!m->branch_selection)
        m->branch_selection = xcalloc(m->data.commit_count, sizeof(bool));
    render_branch_selection(&m->hist, branch, m->branch_selection);
    app->panel_on = true;
    app_resize(m, app);
    /* La selezione di un branch si porta sul suo blocco-commit (la riga
     * sotto il primo commit del ramo); se il filtro lo nasconde ripiega sulla
     * punta. */
    for (size_t i = 0; i < m->sc.block_count; i++) {
        const RenderBranchBlock *b = &m->sc.blocks[i];
        if (!render_block_has_branch(b, branch))
            continue;
        double x0, y0, x1, y1;
        render_block_rect(b, &x0, &y0, &x1, &y1);
        app_focus_rect(m, app, x0, y0, x1, y1);
        return;
    }
    app_focus_commit(m, app, tip);
}

static void app_zoom(Model *m, App *app, float factor)
{
    if (factor > 0.0f) {
        app->view.zoom *= (double)factor;
        app_resize(m, app);
    }
}

static void search_set_hit_notice(Model *m, App *app)
{
    if (!app->search_hits || app->search_hit_pos >= app->search_hit_count)
        return;
    size_t ci = app->search_hits[app->search_hit_pos];
    if (ci >= m->data.commit_count)
        return;
    const GitCommit *c = &m->data.commits[ci];
    char sh[16];
    gitdata_short_hash(c->hash, 7, sh);
    char preview[48];
    gui_search_first_line(c->message, preview, sizeof preview);
    snprintf(app->notice, sizeof app->notice,
             "%s [%zu/%zu] %s %s (F3/Shift+F3)",
             app->result_file ? "File" : "ricerca:", app->search_hit_pos + 1,
             app->search_hit_count, sh, app->result_file ? app->result_file : preview);
}

static void app_show_search_hit(Model *m, App *app)
{
    if (!app->search_hits || app->search_hit_pos >= app->search_hit_count)
        return;
    size_t ci = app->search_hits[app->search_hit_pos];
    if (ci >= m->data.commit_count || !render_has_commit(&m->sc, ci))
        return;
    app_select_commit(m, app, ci);
    search_set_hit_notice(m, app);
}

/* Naviga circolarmente fra i risultati della ricerca messaggi: dir > 0
 * successivo, dir < 0 precedente. */
static bool app_step_search(Model *m, App *app, int dir)
{
    if (!app->search_hits || app->search_hit_count == 0)
        return false;
    app->search_hit_pos =
        gui_search_step_index(app->search_hit_pos, app->search_hit_count, dir);
    app_show_search_hit(m, app);
    return true;
}

/* Esegue una ricerca della toolbar: branch, tag, hash o prefisso e, se non
 * corrisponde nulla, testo in messaggio/autore. Scrive l'esito in err e in
 * app->notice; in caso di errore la selezione corrente resta invariata. */
static bool app_apply_search(Model *m, App *app, const char *query, char *err,
                             size_t err_size)
{
    if (query != app->search)
        snprintf(app->search, sizeof app->search, "%s", query ? query : "");
    app_clear_search_hits(app);
    GuiSearchResult r = gui_search_resolve(&m->data, &m->hist, app->search);
    const char *shown = app->search;
    char msg[256];
    switch (r.status) {
    case GUI_SEARCH_OK:
        if (r.kind == GUI_SEARCH_BRANCH &&
            r.branch < m->hist.branch_count) {
            size_t tip = m->hist.branches[r.branch].tip_pos;
            if (!render_has_commit(&m->sc, tip)) {
                snprintf(msg, sizeof msg,
                         "ricerca: '%s' non visibile con il filtro attivo",
                         shown);
                snprintf(err, err_size, "%s", msg);
                snprintf(app->notice, sizeof app->notice, "%s", msg);
                return false;
            }
            app_select_branch(m, app, r.branch);
            app->notice[0] = '\0';
            return true;
        }
        if (r.kind == GUI_SEARCH_COMMIT && r.commit < m->data.commit_count) {
            if (!render_has_commit(&m->sc, r.commit)) {
                snprintf(msg, sizeof msg,
                         "ricerca: '%s' non visibile con il filtro attivo",
                         shown);
                snprintf(err, err_size, "%s", msg);
                snprintf(app->notice, sizeof app->notice, "%s", msg);
                return false;
            }
            app_select_commit(m, app, r.commit);
            app->notice[0] = '\0';
            return true;
        }
        break;
    case GUI_SEARCH_EMPTY:
        snprintf(msg, sizeof msg, "ricerca: testo vuoto");
        break;
    case GUI_SEARCH_AMBIGUOUS:
        snprintf(msg, sizeof msg, "ricerca: '%s' ambiguo (%zu commit)", shown,
                 r.matches);
        break;
    case GUI_SEARCH_TOO_SHORT:
    case GUI_SEARCH_NOT_FOUND: {
        const char *p = shown + strspn(shown, " \t");
        bool advanced = !strncmp(p, "author:", 7) || !strncmp(p, "message:", 8) ||
                        !strncmp(p, "since:", 6) || !strncmp(p, "until:", 6) ||
                        !strncmp(p, "date:", 5);
        GuiQuery filters;
        if (advanced && !gui_query_parse(p, &filters)) {
            snprintf(msg, sizeof msg, "Filtri non validi: author: message: since: until: date: (YYYY-MM-DD)");
            break;
        }
        size_t all = 0, got = 0;
        size_t *hits = xmalloc((m->sc.dot_count + 1) * sizeof *hits);
        for (size_t i = 0; i < m->data.commit_count; ++i) {
            const GitCommit *c = &m->data.commits[i];
            if (!(advanced ? gui_query_matches(&filters, c) : gui_search_message_matches(c, shown)))
                continue;
            ++all;
            if (render_has_commit(&m->sc, i)) hits[got++] = i;
        }
        if (got) {
            app->search_hits = hits;
            app->search_hit_count = got;
            app_show_search_hit(m, app);
            return true;
        }
        free(hits);
        if (all > 0) {
            snprintf(msg, sizeof msg,
                     "ricerca: '%s' non visibile con il filtro attivo",
                     shown);
        } else if (r.status == GUI_SEARCH_TOO_SHORT) {
            snprintf(msg, sizeof msg,
                     "ricerca: '%s' troppo corta (min 4 caratteri)", shown);
        } else {
            snprintf(msg, sizeof msg, "ricerca: '%s' non trovato", shown);
        }
        break;
    }
    default:
        snprintf(msg, sizeof msg, "ricerca: '%s' non trovato", shown);
        break;
    }
    snprintf(err, err_size, "%s", msg);
    snprintf(app->notice, sizeof app->notice, "%s", msg);
    return false;
}

/* Applica --filter, --select e --search al modello appena caricato. La
 * selezione e' un nome di branch, oppure un hash completo o un suo prefisso
 * non ambiguo.
 * In caso di errore scrive in err: in modalita' interattiva viene mostrato
 * nella barra di stato invece di chiudere il programma. */
static bool app_prepare(Model *m, App *app, const Options *opt,
                        char *err, size_t err_size)
{
    err[0] = '\0';
    if (opt->filter) {
        if (strcmp(opt->filter, "local") == 0) {
            app_apply_filter(m, app, FILTER_LOCAL, NO_IDX);
        } else if (strncmp(opt->filter, "ancestors:", 10) == 0) {
            const char *name = opt->filter + 10;
            size_t bi = history_find_branch(&m->hist, name);
            if (bi == NO_IDX || m->hist.branches[bi].tip_pos == NO_IDX) {
                snprintf(err, err_size, "filtro: branch '%s' non trovato", name);
                return false;
            }
            app_apply_filter(m, app, FILTER_ANCESTORS, bi);
        } else {
            snprintf(err, err_size,
                     "filtro non valido: %s (local|ancestors:BRANCH)",
                     opt->filter);
            return false;
        }
    }
    if (opt->select) {
        size_t bi = history_find_branch(&m->hist, opt->select);
        if (bi != NO_IDX && m->hist.branches[bi].tip_pos != NO_IDX) {
            app_select_branch(m, app, bi);
        } else {
            size_t len = strlen(opt->select);
            size_t found = 0, ci = NO_IDX;
            if (len >= 4) {
                for (size_t i = 0; i < m->data.commit_count; i++)
                    if (strncmp(m->data.commits[i].hash, opt->select, len) ==
                        0) {
                        if (ci == NO_IDX)
                            ci = i;
                        found++;
                    }
            }
            if (found != 1) {
                snprintf(err, err_size,
                         "selezione: '%s' non trovato o ambiguo (%zu)",
                         opt->select, found);
                return false;
            }
            app_select_commit(m, app, ci);
        }
        if (app->sel_active && !render_has_commit(&m->sc, app->sel_commit)) {
            snprintf(err, err_size,
                     "selezione: '%s' non visibile con il filtro richiesto",
                     opt->select);
            return false;
        }
    }
    if (opt->search) {
        if (!app_apply_search(m, app, opt->search, err, err_size))
            return false;
    }
    return true;
}

static size_t utf8_char_len(const char *s, size_t remaining)
{
    if (remaining == 0)
        return 0;
    unsigned char c = (unsigned char)s[0];
    size_t n = 1;
    if ((c & 0xE0) == 0xC0)
        n = 2;
    else if ((c & 0xF0) == 0xE0)
        n = 3;
    else if ((c & 0xF8) == 0xF0)
        n = 4;
    if (n > remaining)
        n = remaining;
    return n;
}

static float measure_text(TTF_Font *font, const char *s, size_t len)
{
    int tw = 0, th = 0;
    if (!TTF_GetStringSize(font, s, len, &tw, &th))
        return 0.0f;
    return tw / dpi.scale;
}

/* Testo mandato a capo in base alla larghezza reale in pixel, senza spezzare le
 * sequenze UTF-8; si ferma prima di superare `bottom`. Aggiorna *y. */
static void draw_wrapped_line(SDL_Renderer *ren, TTF_Font *font, float x,
                              float *y, float max_w, const char *s, size_t len,
                              SDL_Color fg, float line_h, float bottom)
{
    if (max_w < 8.0f)
        max_w = 8.0f;
    const char *p = s;
    size_t remaining = len;
    while (remaining > 0 && *y + line_h <= bottom) {
        while (remaining > 0 && (*p == ' ' || *p == '\t')) {
            p++;
            remaining--;
        }
        if (remaining == 0)
            break;
        size_t off = 0, last_space = 0;
        bool have_space = false;
        while (off < remaining) {
            size_t step = utf8_char_len(p + off, remaining - off);
            if (step == 0)
                break;
            float cand = measure_text(font, p, off + step);
            if (cand > max_w && off > 0)
                break;
            if (cand > max_w && off == 0) {
                off = step;
                break;
            }
            if (p[off] == ' ' || p[off] == '\t') {
                last_space = off;
                have_space = true;
            }
            off += step;
        }
        if (off < remaining && have_space && last_space > 0)
            off = last_space;
        if (off == 0)
            off = utf8_char_len(p, remaining);
        size_t draw_len = off;
        while (draw_len > 0 &&
               (p[draw_len - 1] == ' ' || p[draw_len - 1] == '\t'))
            draw_len--;
        if (draw_len > 0) {
            draw_text(ren, font, x, *y, p, draw_len, fg);
            *y += line_h;
        }
        p += off;
        remaining -= off;
        while (remaining > 0 && (*p == ' ' || *p == '\t')) {
            p++;
            remaining--;
        }
    }
}

static size_t fit_text_prefix(TTF_Font *font, const char *text, size_t len,
                              float max_w)
{
    size_t off = 0;
    while (off < len) {
        size_t step = utf8_char_len(text + off, len - off);
        if (measure_text(font, text, off + step) > max_w)
            break;
        off += step;
    }
    return off;
}

/* Disegna text entro max_w pixel, accorciando con "..." senza spezzare
 * sequenze UTF-8. Ritorna la larghezza disegnata. */
static float draw_text_fit(SDL_Renderer *ren, TTF_Font *font, float x, float y,
                           const char *text, size_t len, float max_w,
                           SDL_Color fg)
{
    if (!text || len == 0 || max_w <= 4.0f)
        return 0.0f;
    float tw = measure_text(font, text, len);
    if (tw <= max_w) {
        draw_text(ren, font, x, y, text, len, fg);
        return tw;
    }
    const char *dots = "...";
    float dots_w = measure_text(font, dots, 3);
    float limit = max_w - dots_w;
    if (limit <= 0.0f)
        return 0.0f;
    size_t off = fit_text_prefix(font, text, len, limit);
    float w = 0.0f;
    if (off > 0) {
        draw_text(ren, font, x, y, text, off, fg);
        w = measure_text(font, text, off);
    }
    draw_text(ren, font, x + w, y, dots, 3, fg);
    return w + dots_w;
}

static void draw_field(SDL_Renderer *ren, TTF_Font *font, float x, float *y,
                       float w, float col, float bottom, const char *label,
                       const char *value, size_t value_len, SDL_Color vcolor,
                       bool bold)
{
    ui_font_size(font, 9.5f);
    TTF_SetFontStyle(font, TTF_STYLE_BOLD);
    SDL_Color cap = { 118, 132, 158, 255 };
    draw_text(ren, font, x, *y + 1.0f, label, strlen(label), cap);
    ui_font_size(font, 12.0f);
    TTF_SetFontStyle(font, bold ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL);
    float vy = *y;
    float maxw = w - col;
    if (maxw < 20.0f)
        maxw = 20.0f;
    draw_wrapped_line(ren, font, x + col, &vy, maxw, value, value_len,
                      vcolor, 16.5f, bottom);
    if (vy <= *y)
        vy = *y + 16.5f;
    *y = vy;
}

static void draw_section_header(SDL_Renderer *ren, TTF_Font *font, float x,
                                float *y, float w, const char *label)
{
    ui_font_size(font, 9.5f);
    TTF_SetFontStyle(font, TTF_STYLE_BOLD);
    SDL_Color cap = { 122, 176, 208, 255 };
    draw_text(ren, font, x, *y, label, strlen(label), cap);
    float tw = measure_text(font, label, strlen(label));
    float line_x = x + tw + 8.0f;
    float line_y = *y + 7.0f;
    if (line_x < x + w) {
        SDL_SetRenderDrawColor(ren, 48, 56, 74, 255);
        SDL_RenderLine(ren, line_x, line_y, x + w, line_y);
    }
    *y += 16.0f;
}

static bool line_prefix(const char *line, size_t len, const char *prefix,
                        const char **rest, size_t *rest_len)
{
    size_t n = strlen(prefix);
    if (len < n || strncmp(line, prefix, n) != 0)
        return false;
    if (rest)
        *rest = line + n;
    if (rest_len)
        *rest_len = len - n;
    return true;
}

/* Larghezza della colonna delle caption nel pannello, misurata col font
 * corrente e limitata a meta' dello spazio utile. */
static float panel_label_col(TTF_Font *font, float content_w)
{
    static const char *const labels[] = {
        "AUTORE", "DATA", "GENITORI", "RIFERIMENTI", "RAMO", "STATO",
        "MOTIVO", "PADRE SUGGERITO"
    };
    ui_font_size(font, 9.5f);
    TTF_SetFontStyle(font, TTF_STYLE_BOLD);
    float maxw = 0.0f;
    for (size_t i = 0; i < sizeof labels / sizeof labels[0]; i++) {
        float w = measure_text(font, labels[i], strlen(labels[i]));
        if (w > maxw)
            maxw = w;
    }
    TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
    float col = maxw + 14.0f;
    if (col > content_w * 0.45f)
        col = content_w * 0.45f;
    if (col < 72.0f)
        col = 72.0f;
    return col;
}

#define SEARCH_RESULTS_MAX 8
#define SEARCH_HEADER_H 22.0f
#define SEARCH_ROW_H 33.0f

/* Disposizione della lista dei risultati di ricerca in fondo al pannello.
 * Unica definizione usata da disegno e hit-test: la lista occupa cio' che
 * avanza sotto i dettagli, fino a SEARCH_RESULTS_MAX righe, e lascia sempre
 * spazio ai dettagli del risultato corrente. */
typedef struct {
    bool active;
    float x;
    float y;       /* inizio sezione (intestazione) */
    float w;
    int visible;   /* righe mostrate */
    size_t first;  /* primo indice di search_hits mostrato */
    float row_y0;
} SearchListLayout;

static SearchListLayout search_list_layout(const App *app)
{
    SearchListLayout sl;
    memset(&sl, 0, sizeof sl);
    if (!app->panel_on || !app->search_hits || app->search_hit_count == 0)
        return sl;
    float y0 = (float)TOOLBAR_H;
    float h = (float)(app->win_h - TOOLBAR_H - STATUS_H);
    if (h < 1.0f)
        h = 1.0f;
    float content_top = y0 + 54.0f;
    float content_bottom = y0 + h - 8.0f;
    float total = content_bottom - content_top;
    float avail = total - 54.0f - 8.0f;
    int rows = (int)((avail - SEARCH_HEADER_H - 4.0f) / SEARCH_ROW_H);
    if (rows <= 0)
        return sl;
    if ((size_t)rows > app->search_hit_count)
        rows = (int)app->search_hit_count;
    if (rows > SEARCH_RESULTS_MAX)
        rows = SEARCH_RESULTS_MAX;
    if (rows <= 0)
        return sl;
    float section_h = SEARCH_HEADER_H + 4.0f + (float)rows * SEARCH_ROW_H;
    float sy = content_bottom - section_h;
    if (sy < content_top + 54.0f + 8.0f)
        return sl;
    float x = (float)app->view.width;
    float panel_w = (float)app->win_w - x;
    sl.active = true;
    sl.x = x + 18.0f;
    sl.w = panel_w - 36.0f;
    sl.y = sy;
    sl.visible = rows;
    size_t pos = app->search_hit_pos < app->search_hit_count
                     ? app->search_hit_pos
                     : 0;
    GuiSearchWindow win =
        gui_search_window(pos, app->search_hit_count, (size_t)rows);
    sl.visible = (int)win.visible;
    sl.first = win.first;
    sl.row_y0 = sy + SEARCH_HEADER_H + 4.0f;
    return sl;
}

static bool search_list_row_at(const App *app, float mx, float my,
                               size_t *out_idx)
{
    SearchListLayout sl = search_list_layout(app);
    if (!sl.active || !out_idx)
        return false;
    if (mx < sl.x - 6.0f || mx > sl.x + sl.w + 6.0f)
        return false;
    int row = gui_search_row_hit(my, sl.row_y0, SEARCH_ROW_H,
                                 (size_t)sl.visible);
    if (row < 0)
        return false;
    size_t idx = sl.first + (size_t)row;
    if (idx >= app->search_hit_count)
        return false;
    *out_idx = idx;
    return true;
}

static void draw_search_list(SDL_Renderer *ren, TTF_Font *font, Model *m,
                             App *app, SearchListLayout sl, float x, float y0,
                             float h, float tx)
{
    float sep_y = sl.y - 6.0f;
    float panel_w = (float)app->win_w - x;
    SDL_SetRenderDrawColor(ren, 20, 23, 32, 255);
    SDL_FRect lbg = { x, sep_y, panel_w, y0 + h - sep_y };
    SDL_RenderFillRect(ren, &lbg);
    SDL_SetRenderDrawColor(ren, 48, 56, 74, 255);
    SDL_RenderLine(ren, x, sep_y, x + panel_w, sep_y);

    size_t pos = app->search_hit_pos < app->search_hit_count
                     ? app->search_hit_pos
                     : 0;
    char hdr[64];
    snprintf(hdr, sizeof hdr, "%s  %zu/%zu", app->result_file ? "FILE" : "RISULTATI", pos + 1,
             app->search_hit_count);
    ui_font_size(font, 9.5f);
    TTF_SetFontStyle(font, TTF_STYLE_BOLD);
    SDL_Color cap = { 122, 176, 208, 255 };
    draw_text(ren, font, tx, sl.y + 2.0f, hdr, strlen(hdr), cap);
    float hdrw = measure_text(font, hdr, strlen(hdr));
    const char *hint = "F3/Shift+F3";
    ui_font_size(font, 8.5f);
    TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
    float hw = measure_text(font, hint, strlen(hint));
    if (tx + hdrw + 14.0f + hw <= sl.x + sl.w) {
        SDL_Color hintc = { 104, 116, 138, 255 };
        draw_text(ren, font, sl.x + sl.w - hw, sl.y + 3.0f, hint,
                  strlen(hint), hintc);
    }

    for (int r = 0; r < sl.visible; r++) {
        size_t idx = sl.first + (size_t)r;
        if (idx >= app->search_hit_count)
            break;
        size_t ci = app->search_hits[idx];
        if (ci >= m->data.commit_count)
            continue;
        const GitCommit *c = &m->data.commits[ci];
        float ry = sl.row_y0 + (float)r * SEARCH_ROW_H;
        bool cur = idx == pos;
        if (cur) {
            SDL_SetRenderDrawColor(ren, 34, 62, 78, 255);
            fill_round_rect(ren, sl.x - 6.0f, ry, sl.w + 12.0f,
                            SEARCH_ROW_H - 3.0f, 4.0f);
            SDL_SetRenderDrawColor(ren, 112, 190, 160, 255);
            SDL_FRect bar = { sl.x - 6.0f, ry + 4.0f, 2.0f,
                              SEARCH_ROW_H - 11.0f };
            SDL_RenderFillRect(ren, &bar);
        }
        char sh[16];
        gitdata_short_hash(c->hash, 7, sh);
        TTF_SetFontStyle(font, TTF_STYLE_BOLD);
        ui_font_size(font, 10.5f);
        SDL_Color hc = cur ? (SDL_Color){ 162, 224, 250, 255 }
                           : (SDL_Color){ 132, 166, 198, 255 };
        draw_text(ren, font, sl.x + 2.0f, ry + 4.0f, sh, strlen(sh), hc);
        float hwid = measure_text(font, sh, strlen(sh));
        float mx = sl.x + 2.0f + hwid + 10.0f;
        float mw = sl.x + sl.w - mx;
        TTF_SetFontStyle(font, cur ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL);
        ui_font_size(font, 11.0f);
        SDL_Color mc = cur ? (SDL_Color){ 232, 240, 252, 255 }
                           : (SDL_Color){ 196, 206, 222, 255 };
        char line[160];
        gui_search_first_line(c->message, line, sizeof line);
        draw_text_fit(ren, font, mx, ry + 2.5f, line, strlen(line), mw, mc);
        TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
        ui_font_size(font, 9.5f);
        SDL_Color ac = cur ? (SDL_Color){ 170, 188, 208, 255 }
                           : (SDL_Color){ 126, 140, 164, 255 };
        const char *author = c->author ? c->author : "";
        draw_text_fit(ren, font, mx, ry + 16.0f, author, strlen(author), mw,
                      ac);
    }
    TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
}

static void draw_panel(SDL_Renderer *ren, TTF_Font *font, Model *m, App *app)
{
    float x = (float)app->view.width;
    int panel_w = app->win_w - app->view.width;
    float y0 = (float)TOOLBAR_H;
    float h = (float)(app->win_h - TOOLBAR_H - STATUS_H);
    if (h < 1.0f)
        h = 1.0f;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    /* ombra laterale sul grafo: separa visivamente il pannello */
    for (int k = 1; k <= 10; k++) {
        Uint8 a = (Uint8)(72 / k);
        SDL_SetRenderDrawColor(ren, 5, 7, 11, a);
        SDL_FRect sh = { x - (float)k, y0, 1.0f, h };
        SDL_RenderFillRect(ren, &sh);
    }
    SDL_SetRenderDrawColor(ren, 23, 26, 35, 255);
    SDL_FRect bg = { x, y0, (float)panel_w, h };
    SDL_RenderFillRect(ren, &bg);
    SDL_SetRenderDrawColor(ren, 29, 33, 45, 255);
    SDL_FRect band = { x, y0, (float)panel_w, 42.0f };
    if (band.h > h)
        band.h = h;
    SDL_RenderFillRect(ren, &band);
    SDL_SetRenderDrawColor(ren, 56, 64, 84, 255);
    SDL_RenderLine(ren, x, y0 + 41.5f, x + (float)panel_w, y0 + 41.5f);
    SDL_SetRenderDrawColor(ren, 78, 90, 116, 255);
    SDL_RenderLine(ren, x, y0, x, y0 + h);
    SDL_SetRenderDrawColor(ren, 42, 48, 64, 255);
    SDL_RenderLine(ren, x - 1.0f, y0, x - 1.0f, y0 + h);
    if (font) {
        TTF_SetFontStyle(font, TTF_STYLE_BOLD);
        ui_font_size(font, 12.0f);
        SDL_Color title = { 224, 231, 244, 255 };
        draw_text(ren, font, x + 18.0f, y0 + 12.0f, "DETTAGLI", 8, title);
        SDL_SetRenderDrawColor(ren, 112, 190, 160, 255);
        SDL_FRect acc = { x + 18.0f, y0 + 31.0f, 34.0f, 2.0f };
        SDL_RenderFillRect(ren, &acc);
        TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
    }
    if (!font)
        return;

    char *text = NULL;
    if (app->sel_active && app->sel_commit < m->data.commit_count) {
        text = render_details_text(&m->data, &m->hist, &m->lay, app->sel_commit,
                                   app->sel_is_branch ? app->sel_branch : NO_IDX,
                                   44);
    }
    if (!text)
        text = xstrdup("nessuna selezione\n\n"
                       "click su un commit, su un\n"
                       "blocco branch o su un'etichetta\n"
                       "tag: dettagli e selezione\n\n"
                       "C: copia l'hash completo\n"
                       "Tab: mostra/nascondi il pannello\n"
                       "Esc: deseleziona, poi esce\n");

    SDL_Rect clip = { (int)x + 1, TOOLBAR_H + 42, panel_w - 2,
                      (int)h - 42 };
    if (clip.h < 0)
        clip.h = 0;
    SDL_SetRenderClipRect(ren, &clip);

    SearchListLayout sl = search_list_layout(app);
    float tx = x + 18.0f;
    float content_w = (float)panel_w - 36.0f;
    float col = panel_label_col(font, content_w);
    float panel_bottom = y0 + h - 10.0f;
    float bottom = sl.active ? sl.y - 10.0f : panel_bottom;
    float ty = y0 + 54.0f;
    enum { MODE_NORMAL, MODE_MESSAGE, MODE_MOTIVO } mode = MODE_NORMAL;
    const char *p = text;
    while (*p && ty < bottom) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && p[len - 1] == '\r')
            len--;
        if (len == 0) {
            ty += 6.0f;
            if (nl)
                p = nl + 1;
            else
                break;
            continue;
        }
        const char *rest = NULL;
        size_t rest_len = 0;
        if (line_prefix(p, len, "selezione: branch ", &rest, &rest_len)) {
            mode = MODE_NORMAL;
            TTF_SetFontStyle(font, TTF_STYLE_BOLD);
            ui_font_size(font, 9.5f);
            SDL_Color cap = { 118, 206, 160, 255 };
            draw_text(ren, font, tx, ty, "BRANCH SELEZIONATO", 18, cap);
            ty += 14.0f;
            ui_font_size(font, 15.0f);
            TTF_SetFontStyle(font, TTF_STYLE_BOLD);
            SDL_Color vc = { 156, 238, 190, 255 };
            draw_wrapped_line(ren, font, tx, &ty, content_w, rest, rest_len,
                              vc, 20.0f, bottom);
            ty += 6.0f;
        } else if (line_prefix(p, len, "commit: ", &rest, &rest_len)) {
            mode = MODE_NORMAL;
            TTF_SetFontStyle(font, TTF_STYLE_BOLD);
            ui_font_size(font, 9.5f);
            SDL_Color cap = { 118, 132, 158, 255 };
            draw_text(ren, font, tx, ty, "COMMIT", 6, cap);
            ty += 14.0f;
            ui_font_size(font, 12.0f);
            TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
            SDL_Color vc = { 142, 214, 242, 255 };
            draw_wrapped_line(ren, font, tx, &ty, content_w, rest, rest_len, vc,
                              16.0f, bottom);
            ty += 5.0f;
        } else if (line_prefix(p, len, "autore: ", &rest, &rest_len)) {
            mode = MODE_NORMAL;
            SDL_Color vc = { 222, 228, 240, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom, "AUTORE",
                       rest, rest_len, vc, false);
        } else if (line_prefix(p, len, "data:", &rest, &rest_len)) {
            while (rest_len > 0 && *rest == ' ') {
                rest++;
                rest_len--;
            }
            mode = MODE_NORMAL;
            SDL_Color vc = { 168, 178, 198, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom, "DATA", rest,
                       rest_len, vc, false);
        } else if (len == 10 && strncmp(p, "messaggio:", 10) == 0) {
            mode = MODE_MESSAGE;
            ty += 2.0f;
            draw_section_header(ren, font, tx, &ty, content_w, "MESSAGGIO");
        } else if (line_prefix(p, len, "genitori:", &rest, &rest_len)) {
            while (rest_len > 0 && *rest == ' ') {
                rest++;
                rest_len--;
            }
            mode = MODE_NORMAL;
            SDL_Color vc = { 206, 214, 230, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom, "GENITORI",
                       rest, rest_len, vc, false);
        } else if (line_prefix(p, len, "riferimenti:", &rest, &rest_len)) {
            while (rest_len > 0 && *rest == ' ') {
                rest++;
                rest_len--;
            }
            mode = MODE_NORMAL;
            SDL_Color vc = { 206, 214, 230, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom,
                       "RIFERIMENTI", rest, rest_len, vc, false);
        } else if (line_prefix(p, len, "ramo: ", &rest, &rest_len)) {
            mode = MODE_NORMAL;
            SDL_Color vc = { 226, 232, 244, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom, "RAMO",
                       rest, rest_len, vc, true);
        } else if (line_prefix(p, len, "stato: ", &rest, &rest_len)) {
            mode = MODE_NORMAL;
            SDL_Color vc = { 200, 208, 224, 255 };
            if (rest_len >= 5 && memcmp(rest, "certo", 5) == 0)
                vc = (SDL_Color){ 136, 220, 164, 255 };
            else if (rest_len >= 11 && memcmp(rest, "configurato", 11) == 0)
                vc = (SDL_Color){ 132, 190, 240, 255 };
            else if (rest_len >= 7 && memcmp(rest, "dedotto", 7) == 0)
                vc = (SDL_Color){ 126, 210, 214, 255 };
            else if (rest_len >= 7 && memcmp(rest, "ambiguo", 7) == 0)
                vc = (SDL_Color){ 238, 198, 116, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom, "STATO",
                       rest, rest_len, vc, false);
        } else if (line_prefix(p, len, "motivo: ", &rest, &rest_len)) {
            mode = MODE_MOTIVO;
            SDL_Color vc = { 184, 194, 212, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom, "MOTIVO",
                       rest, rest_len, vc, false);
        } else if (line_prefix(p, len, "padre suggerito: ", &rest,
                               &rest_len)) {
            mode = MODE_NORMAL;
            SDL_Color vc = { 238, 198, 116, 255 };
            draw_field(ren, font, tx, &ty, content_w, col, bottom,
                       "PADRE SUGGERITO", rest, rest_len, vc, false);
        } else if (mode == MODE_MESSAGE) {
            ui_font_size(font, 12.5f);
            TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
            SDL_Color vc = { 226, 232, 242, 255 };
            draw_wrapped_line(ren, font, tx, &ty, content_w, p, len, vc, 17.0f,
                              bottom);
        } else if (mode == MODE_MOTIVO) {
            ui_font_size(font, 11.5f);
            TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
            SDL_Color vc = { 176, 186, 204, 255 };
            float maxw = content_w - col;
            if (maxw < 40.0f)
                maxw = 40.0f;
            draw_wrapped_line(ren, font, tx + col, &ty, maxw, p, len, vc,
                              15.5f, bottom);
        } else {
            ui_font_size(font, 12.0f);
            TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
            SDL_Color vc = { 190, 198, 214, 255 };
            draw_wrapped_line(ren, font, tx, &ty, content_w, p, len, vc, 17.0f,
                              bottom);
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    if (sl.active)
        draw_search_list(ren, font, m, app, sl, x, y0, h, tx);
    SDL_SetRenderClipRect(ren, NULL);
    TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
    free(text);
}

static void draw_status(SDL_Renderer *ren, TTF_Font *font, Model *m, App *app)
{
    SDL_SetRenderDrawColor(ren, 28, 30, 38, 255);
    SDL_FRect bar = { 0, (float)(app->win_h - STATUS_H), (float)app->win_w,
                      (float)STATUS_H };
    SDL_RenderFillRect(ren, &bar);
    char sel[200] = "nessuna";
    if (app->sel_active && app->sel_is_branch &&
        app->sel_branch < m->hist.branch_count) {
        snprintf(sel, sizeof sel, "branch %s",
                 m->hist.branches[app->sel_branch].name);
    } else if (app->sel_active && app->sel_commit < m->data.commit_count) {
        char sh[16];
        gitdata_short_hash(m->data.commits[app->sel_commit].hash, 8, sh);
        if (app->compare_base < m->data.commit_count)
            snprintf(sel, sizeof sel, "%.8s -> %s (clic destro per confrontare)",
                     m->data.commits[app->compare_base].hash, sh);
        else
            snprintf(sel, sizeof sel, "commit %s", sh);
    }
    char filt[220] = "nessuno";
    if (app->filter == FILTER_LOCAL)
        snprintf(filt, sizeof filt, "local (senza remoti)");
    else if (app->filter == FILTER_ANCESTORS &&
             app->filter_branch < m->hist.branch_count)
        snprintf(filt, sizeof filt, "antenati: %s",
                 m->hist.branches[app->filter_branch].name);
    char line[1200];
    const char *notice = app->notice;
    if (app->update)
        notice = app->job == JOB_HISTORY ? "Lettura cronologia file..." :
                 app->job == JOB_GO_HERE ? "Cambio commit in corso..." :
                 app->job == JOB_PULL ? "Aggiornamento in corso..." : "Fetch in corso...";
    if (SDL_GetTicks() < app->copy_until)
        notice = app->copy_status;
    snprintf(line, sizeof line,
             "%s%s%s%s%scommit visibili: %zu   corsie: %zu   filtro: %s   selezione: %s",
             notice, notice[0] ? "   |   " : "",
             m->config_notice, m->config_notice[0] ? "   |   " : "",
             m->data.head_hash && !m->data.head_branch ? "DETACHED HEAD   |   " : "",
             m->sc.dot_count, m->sc.lane_count, filt, sel);
    if (!font)
        return;
    ui_font_size(font, STATUS_PT);
    SDL_Color fg = { 190, 197, 210, 255 };
    draw_text(ren, font, 10.0f, (float)(app->win_h - STATUS_H) + 4.0f, line,
              strlen(line), fg);
}

typedef enum {
    TB_NONE = 0,
    TB_SEARCH,
    TB_CLEAR,
    TB_ZOOM_OUT,
    TB_ZOOM_IN,
    TB_ZOOM_RESET,
    TB_REPOSITORY,
    TB_RELOAD,
    TB_UPDATE,
    TB_PANEL,
    TB_LOCAL,
    TB_CURRENT,
    TB_SETTINGS,
    TB_RESET
} ToolbarAction;

typedef struct {
    SDL_FRect search;
    SDL_FRect clear;
    SDL_FRect btn[TB_RESET + 1];
    bool vis[TB_RESET + 1];
} ToolbarLayout;

static float toolbar_btn_w(ToolbarAction a)
{
    switch (a) {
    case TB_ZOOM_OUT:
    case TB_ZOOM_IN:
        return 30.0f;
    case TB_ZOOM_RESET:
        return 42.0f;
    case TB_LOCAL:
        return 58.0f;
    case TB_CURRENT:
    case TB_REPOSITORY:
        return 92.0f;
    case TB_SETTINGS:
        return 76.0f;
    case TB_RELOAD:
    case TB_UPDATE:
    case TB_RESET:
    case TB_PANEL:
        return 70.0f;
    default:
        return 0.0f;
    }
}

static const char *toolbar_btn_label(ToolbarAction a)
{
    switch (a) {
    case TB_ZOOM_OUT: return "-";
    case TB_ZOOM_IN: return "+";
    case TB_ZOOM_RESET: return "1:1";
    case TB_REPOSITORY: return "Repository";
    case TB_RELOAD: return "Refresh";
    case TB_UPDATE: return "Update";
    case TB_PANEL: return "Details";
    case TB_LOCAL: return "Local";
    case TB_CURRENT: return "Current Pos";
    case TB_SETTINGS: return "Settings";
    case TB_RESET: return "Default";
    default: return "";
    }
}

/* Disposizione responsive della toolbar: il campo ricerca occupa lo spazio a
 * sinistra, i pulsanti sono allineati a destra. Su finestre strette i pulsanti
 * meno urgenti spariscono per primi, senza mai sovrapporsi alla ricerca. */
static ToolbarLayout toolbar_layout(int win_w)
{
    ToolbarLayout tl;
    memset(&tl, 0, sizeof tl);
    for (int a = TB_ZOOM_OUT; a <= TB_RESET; a++)
        tl.vis[a] = true;
    static const int hide_order[] = { TB_ZOOM_RESET, TB_LOCAL, TB_RELOAD, TB_UPDATE,
                                      TB_RESET, TB_ZOOM_OUT, TB_ZOOM_IN, TB_CURRENT, TB_PANEL,
                                      TB_SETTINGS };
    const float gap = 4.0f;
    float bw = 0.0f;
    int nbtn = 0;
    for (;;) {
        bw = 0.0f;
        nbtn = 0;
        for (int a = TB_ZOOM_OUT; a <= TB_RESET; a++) {
            if (!tl.vis[a])
                continue;
            bw += toolbar_btn_w((ToolbarAction)a);
            nbtn++;
        }
        float gaps = nbtn > 1 ? (float)(nbtn - 1) * gap : 0.0f;
        if (20.0f + 8.0f + bw + gaps + 80.0f <= (float)win_w)
            break;
        bool hid = false;
        for (size_t i = 0; i < sizeof hide_order / sizeof hide_order[0];
             i++) {
            int a = hide_order[i];
            if (tl.vis[a]) {
                tl.vis[a] = false;
                hid = true;
                break;
            }
        }
        if (!hid)
            break;
    }
    float gaps = nbtn > 1 ? (float)(nbtn - 1) * gap : 0.0f;
    float sw = (float)win_w - 20.0f - 8.0f - bw - gaps;
    if (sw < 60.0f)
        sw = 60.0f;
    tl.search = (SDL_FRect){ 10.0f, 8.0f, sw, 28.0f };
    tl.clear = (SDL_FRect){ tl.search.x + tl.search.w - 23.0f,
                            tl.search.y + 5.0f, 18.0f, 18.0f };
    float rx = (float)win_w - 10.0f;
    for (int a = TB_RESET; a >= TB_ZOOM_OUT; a--) {
        if (!tl.vis[a])
            continue;
        float w = toolbar_btn_w((ToolbarAction)a);
        rx -= w;
        tl.btn[a] = (SDL_FRect){ rx, 8.0f, w, 28.0f };
        rx -= gap;
    }
    return tl;
}

static ToolbarAction toolbar_hit(const ToolbarLayout *tl, const App *app,
                                 float mx, float my)
{
    if (app->search[0] && point_in_rect(tl->clear, mx, my))
        return TB_CLEAR;
    if (point_in_rect(tl->search, mx, my))
        return TB_SEARCH;
    for (int a = TB_ZOOM_OUT; a <= TB_RESET; a++)
        if (tl->vis[a] && point_in_rect(tl->btn[a], mx, my))
            return (ToolbarAction)a;
    return TB_NONE;
}

static bool overview_hit(const Model *m, const View *v, float x, float y);

static void draw_node_tip(SDL_Renderer *ren, TTF_Font *font, const App *app,
                          const Model *m, float mx, float my)
{
    const View *v = &app->view;
    if (mx < 0 || mx >= v->width || my >= TOOLBAR_H + v->height)
        return;
    double x = (mx - view_margin_x(v)) / (LANE_W * v->zoom) + v->off_x;
    double y = (my - TOOLBAR_H - view_margin_y(v)) / (ROW_H * v->zoom) + v->off_y;
    size_t bi = render_block_at(&m->sc, x, y);
    size_t ai = v->zoom >= LABEL_MIN_ZOOM ? render_label_at(&m->sc, x, y) : NO_IDX;
    const char *text;
    char header[512] = "";
    if (bi != NO_IDX)
        text = m->sc.blocks[bi].text;
    else if (ai != NO_IDX)
        text = m->sc.anchors[ai].text;
    else {
        size_t ci = render_commit_box_at(&m->sc, x, y, RENDER_CARD_W / 2,
                                         RENDER_CARD_H / 2);
        if (ci >= m->data.commit_count)
            return;
        const GitCommit *c = &m->data.commits[ci];
        char date[32];
        render_format_date(c->date, date);
        snprintf(header, sizeof header, "%s  |  %s", date, c->author);
        text = c->message;
    }
    ui_font_size(font, 12);
    float limit = fminf(520, app->win_w - 28);
    if (limit < 20)
        return;
    const char *lines[24];
    size_t lengths[24];
    int n = 0;
    if (*header) {
        lines[n] = header;
        lengths[n++] = strlen(header);
    }
    int rows = (int)((v->height - 20) / 18);
    while (*text && n < 24 && n < rows) {
        text += strspn(text, " \r\n");
        size_t len = strcspn(text, "\r\n");
        size_t take = fit_text_prefix(font, text, len, limit);
        if (!take)
            break;
        lines[n] = text;
        lengths[n++] = take;
        text += take;
    }
    if (!n || rows < 1)
        return;
    float width = 0;
    for (int i = 0; i < n; i++)
        width = fmaxf(width, measure_text(font, lines[i], lengths[i]));
    width = fminf(limit, ceilf(width));
    float h = 12 + 18 * n;
    float left = fmaxf(4, fminf(mx + 12, app->win_w - width - 24));
    float top = my + 18;
    if (top + h > TOOLBAR_H + v->height)
        top = fmaxf(TOOLBAR_H, my - h - 12);
    SDL_SetRenderDrawColor(ren, 24, 27, 36, 255);
    fill_round_rect(ren, left, top, width + 20, h, 5);
    for (int i = 0; i < n; i++)
        draw_text_fit(ren, font, left + 10, top + 6 + 18 * i, lines[i],
                      lengths[i], width, (SDL_Color){ 244, 247, 252, 255 });
}

static void draw_toolbar_tip(SDL_Renderer *ren, TTF_Font *font, App *app, const Model *m,
                             const ToolbarLayout *tl)
{
    if (headless_scale || SDL_GetMouseFocus() != SDL_GetRenderWindow(ren))
        return;
    float x, y;
    if (SDL_GetMouseState(&x, &y) & SDL_BUTTON_LMASK)
        return;
    float mx, my;
    if (!SDL_RenderCoordinatesFromWindow(ren, x, y, &mx, &my))
        return;
    if (my >= TOOLBAR_H) {
        if (!overview_hit(m, &app->view, mx, my))
            draw_node_tip(ren, font, app, m, mx, my);
        return;
    }
    ToolbarAction action = toolbar_hit(tl, app, mx, my);
    const char *tip;
    switch (action) {
    case TB_CLEAR: tip = "Cancella la ricerca"; break;
    case TB_ZOOM_OUT: tip = "Riduci lo zoom (-)"; break;
    case TB_ZOOM_IN: tip = "Aumenta lo zoom (+)"; break;
    case TB_ZOOM_RESET: tip = "Riporta lo zoom al 100%"; break;
    case TB_REPOSITORY: tip = "Ricerca avanzata, modifiche locali, cronologia file e tag (Ctrl+G)"; break;
    case TB_RELOAD: tip = "Esegui git fetch e aggiorna il grafo (F5)"; break;
    case TB_UPDATE: tip = "Fetch e avanzamento fast-forward verso l'upstream"; break;
    case TB_PANEL: tip = app->panel_on ? "Nascondi i dettagli (Tab)"
                                       : "Mostra i dettagli (Tab)"; break;
    case TB_LOCAL: tip = app->filter == FILTER_LOCAL ? "Mostra anche i rami remoti (R)"
                                                    : "Nascondi i rami remoti (R)"; break;
    case TB_RESET: tip = "Azzera ricerca, selezione e filtri"; break;
    case TB_CURRENT: tip = "Centra il commit corrente (HEAD)"; break;
    case TB_SETTINGS: tip = "Colonne dei branch e percorso di WinMerge"; break;
    default: return;
    }
    ui_font_size(font, 12.0f);
    /* A DPI frazionari sommare e sottrarre il padding puo' far perdere
     * una frazione di pixel e attivare i puntini anche se il testo entra. */
    float text_w = fminf(ceilf(measure_text(font, tip, strlen(tip))),
                         app->win_w - 28.0f);
    float w = text_w + 20.0f;
    SDL_FRect b = action == TB_CLEAR ? tl->clear : tl->btn[action];
    float left = fmaxf(4, fminf(b.x + (b.w - w) / 2, app->win_w - w - 4));
    float top = TOOLBAR_H + 3.0f;
    SDL_SetRenderDrawColor(ren, 24, 27, 36, 255);
    fill_round_rect(ren, left, top, w, 28, 5);
    draw_text_fit(ren, font, left + 10, top + 6, tip, strlen(tip), text_w,
                  (SDL_Color){ 244, 247, 252, 255 });
}

static void draw_toolbar(SDL_Renderer *ren, TTF_Font *font, App *app, const Model *m)
{
    ToolbarLayout tl = toolbar_layout(app->win_w);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 24, 27, 36, 255);
    SDL_FRect bg = { 0, 0, (float)app->win_w, (float)TOOLBAR_H };
    SDL_RenderFillRect(ren, &bg);
    SDL_SetRenderDrawColor(ren, 52, 60, 78, 255);
    SDL_RenderLine(ren, 0, (float)TOOLBAR_H - 0.5f, (float)app->win_w,
                   (float)TOOLBAR_H - 0.5f);

    /* campo di ricerca */
    if (app->search_focus)
        SDL_SetRenderDrawColor(ren, 96, 176, 216, 255);
    else
        SDL_SetRenderDrawColor(ren, 58, 66, 84, 255);
    fill_round_rect(ren, tl.search.x - 1.0f, tl.search.y - 1.0f,
                    tl.search.w + 2.0f, tl.search.h + 2.0f, 7.0f);
    SDL_SetRenderDrawColor(ren, 15, 17, 23, 255);
    fill_round_rect(ren, tl.search.x, tl.search.y, tl.search.w, tl.search.h,
                    6.0f);

    if (font) {
        TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
        ui_font_size(font, 11.5f);
        float inner_x = tl.search.x + 10.0f;
        float avail = tl.search.w - 38.0f;
        if (avail < 10.0f)
            avail = 10.0f;
        SDL_Rect clip = { (int)tl.search.x + 3, (int)tl.search.y + 2,
                          (int)tl.search.w - 6, (int)tl.search.h - 4 };
        SDL_SetRenderClipRect(ren, &clip);
        if (app->search[0]) {
            SDL_Color fg = { 226, 232, 244, 255 };
            float tw = measure_text(font, app->search, strlen(app->search));
            float caret = app->search_focus
                ? (app->cursor ? measure_text(font, app->search, app->cursor) : 0)
                : tw;
            float tx = inner_x - fmaxf(0, caret - avail);
            if (app->search_focus && app->select_all) {
                SDL_SetRenderDrawColor(ren, 38, 91, 150, 255);
                SDL_FRect selection = { tx, tl.search.y + 4, tw, 20 };
                SDL_RenderFillRect(ren, &selection);
            }
            draw_text(ren, font, tx, tl.search.y + 6.0f, app->search,
                      strlen(app->search), fg);
            if (app->search_focus) {
                float cx = tx + caret + 2.0f;
                if (cx > tl.search.x + tl.search.w - 26.0f)
                    cx = tl.search.x + tl.search.w - 26.0f;
                SDL_SetRenderDrawColor(ren, 142, 214, 242, 255);
                SDL_RenderLine(ren, cx, tl.search.y + 7.0f, cx,
                               tl.search.y + 21.0f);
            }
        } else {
            SDL_Color ph = { 108, 118, 138, 255 };
            const char *hint = "cerca hash, branch, tag o messaggio";
            draw_text(ren, font, inner_x, tl.search.y + 6.0f, hint,
                      strlen(hint), ph);
            if (app->search_focus) {
                SDL_SetRenderDrawColor(ren, 142, 214, 242, 255);
                SDL_RenderLine(ren, inner_x, tl.search.y + 7.0f, inner_x,
                               tl.search.y + 21.0f);
            }
        }
        SDL_SetRenderClipRect(ren, NULL);
        if (app->search[0]) {
            SDL_Color xc = { 156, 168, 190, 255 };
            ui_font_size(font, 11.0f);
            float tw = measure_text(font, "x", 1);
            draw_text(ren, font, tl.clear.x + (tl.clear.w - tw) / 2.0f,
                      tl.clear.y + 2.0f, "x", 1, xc);
        }

        for (int a = TB_ZOOM_OUT; a <= TB_RESET; a++) {
            if (!tl.vis[a])
                continue;
            bool active = (app->update && (app->job == JOB_PULL || app->job == JOB_FETCH) &&
                           a == (app->job == JOB_PULL ? TB_UPDATE : TB_RELOAD)) ||
                          (a == TB_PANEL && app->panel_on) ||
                          (a == TB_LOCAL &&
                           app->filter != FILTER_NONE);
            if (active) {
                SDL_SetRenderDrawColor(ren, 88, 156, 188, 255);
                fill_round_rect(ren, tl.btn[a].x - 1.0f, tl.btn[a].y - 1.0f,
                                tl.btn[a].w + 2.0f, tl.btn[a].h + 2.0f,
                                6.0f);
                SDL_SetRenderDrawColor(ren, 34, 62, 78, 255);
                fill_round_rect(ren, tl.btn[a].x, tl.btn[a].y, tl.btn[a].w,
                                tl.btn[a].h, 5.0f);
            } else {
                SDL_SetRenderDrawColor(ren, 58, 66, 84, 255);
                fill_round_rect(ren, tl.btn[a].x - 1.0f, tl.btn[a].y - 1.0f,
                                tl.btn[a].w + 2.0f, tl.btn[a].h + 2.0f,
                                6.0f);
                SDL_SetRenderDrawColor(ren, 31, 36, 48, 255);
                fill_round_rect(ren, tl.btn[a].x, tl.btn[a].y, tl.btn[a].w,
                                tl.btn[a].h, 5.0f);
            }
            const char *lab = toolbar_btn_label((ToolbarAction)a);
            TTF_SetFontStyle(font, TTF_STYLE_BOLD);
            ui_font_size(font, 10.5f);
            float lw = measure_text(font, lab, strlen(lab));
            SDL_Color lc = active ? (SDL_Color){ 228, 246, 252, 255 }
                                  : (SDL_Color){ 198, 208, 226, 255 };
            draw_text(ren, font, tl.btn[a].x + (tl.btn[a].w - lw) / 2.0f,
                      tl.btn[a].y + 7.0f, lab, strlen(lab), lc);
        }
        TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
        draw_toolbar_tip(ren, font, app, m, &tl);
    }
}

static void draw_commit_card(SDL_Renderer *ren, TTF_Font *font, App *app,
                             const RenderDot *dot, const char *hash, bool hot,
                             bool dim)
{
    const View *v = &app->view;
    float z = (float)v->zoom;
    SDL_FRect box = { px(v, dot->p.x) - COMMIT_W * z / 2.0f,
                      py(v, dot->p.y) - COMMIT_H * z / 2.0f,
                      COMMIT_W * z, COMMIT_H * z };
    LabelStyle style = { 5, 235, 239, 244, 132, 145, 161, 41, 52, 68, 1, true };
    if (dot->head)
        style = (LabelStyle){ 6, 252, 224, 222, 162, 74, 73, 110, 31, 37, 1, true };
    else if (dot->merge_target)
        style = (LabelStyle){ 7, 214, 226, 250, 76, 112, 176, 30, 54, 110, 1, true };
    else if (dot->shared)
        style = (LabelStyle){ 9, 237, 230, 250, 137, 112, 178, 70, 47, 105, 1, true };
    else if (dot->anon)
        style = (LabelStyle){ 8, 241, 242, 245, 176, 182, 192, 111, 120, 134, 1, true };

    if (hot) {
        SDL_SetRenderDrawColor(ren, 33, 99, 183, 255);
        fill_round_rect(ren, box.x - 2.0f, box.y - 2.0f, box.w + 4.0f,
                        box.h + 4.0f, 4.0f * z + 1.0f);
    }
    float bw = dot->head ? fmaxf(2.0f, 3.0f * z) : fmaxf(1.0f, z);
    SDL_SetRenderDrawColor(ren, style.br, style.bg, style.bb, dim ? 125 : 255);
    fill_round_rect(ren, box.x, box.y, box.w, box.h, 4.0f * z);
    SDL_SetRenderDrawColor(ren, style.fr, style.fg, style.fb, dim ? 150 : 255);
    fill_round_rect(ren, box.x + bw, box.y + bw, box.w - 2.0f * bw,
                    box.h - 2.0f * bw, 4.0f * z - bw);
    if (hot && !app->sel_is_branch) {
        SDL_FRect mark = {box.x + 8 * z, box.y + 8 * z, 8 * z, 8 * z};
        SDL_SetRenderDrawColor(ren, 33, 99, 183, 255);
        SDL_RenderFillRect(ren, &mark);
    }
    if (dot->head && dot->merge_target) {
        /* HEAD e destinazione di merge insieme: il corallo resta per HEAD, un
         * pallino blu indipendente segnala il merge anche su questo riquadro */
        SDL_SetRenderDrawColor(ren, 76, 112, 176, dim ? 180 : 255);
        fill_round_rect(ren, box.x + box.w - 7.0f * z, box.y + 3.0f * z,
                        4.0f * z, 4.0f * z, 2.0f * z);
    }

    if (font && z >= LABEL_MIN_ZOOM) {
        char short_hash[16];
        gitdata_short_hash(hash, 8, short_hash);
        SDL_FRect text_area = { box.x + 4.0f * z, box.y + bw,
                               box.w - 8.0f * z, box.h - 2.0f * bw };
        draw_graph_text(ren, font, app, short_hash, &style, text_area, LABEL_PT * z,
                        dim ? 150 : 255);
    }
}

/* La miniatura usa una scala per asse. Lo stesso rettangolo di scena serve
 * per disegnare l'albero e per proiettare i bordi della vista sul riquadro. */
typedef struct {
    double left, top, sx, sy;
} MapScale;

static SDL_FPoint map_point(MapScale s, double x, double y)
{
    return (SDL_FPoint){ (float)((x - s.left) * s.sx),
                         (float)((y - s.top) * s.sy) };
}

static void map_node(SDL_Renderer *r, SDL_FPoint p, float w, float h)
{
    SDL_FRect rect = { p.x - w / 2, p.y - h / 2, w, h };
    SDL_RenderFillRect(r, &rect);
}

/* La parte statica viene rasterizzata solo al cambio di scena o dimensioni.
 * Un renderer separato evita di alterare scala DPI e clip del grafo. */
static SDL_Texture *make_overview(SDL_Renderer *ren, const Render *sc,
                                  MapScale s, int w, int h)
{
    SDL_Surface *surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!surface)
        return NULL;
    SDL_Renderer *r = SDL_CreateSoftwareRenderer(surface);
    if (!r) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    SDL_SetRenderDrawColor(r, 252, 253, 255, 255);
    SDL_RenderClear(r);
    for (size_t i = 0; i < sc->line_count; i++) {
        const RenderLine *line = &sc->lines[i];
        SDL_FPoint pts[RENDER_MAX_POINTS];
        for (size_t j = 0; j < line->n; j++)
            pts[j] = map_point(s, line->pts[j].x, line->pts[j].y);
        SDL_SetRenderDrawColor(r, 151, 167, 193, 255);
        SDL_RenderLines(r, pts, (int)line->n);
    }
    float nw = fmaxf(2, fminf(10, (float)s.sx * 0.62f));
    for (size_t i = 0; i < sc->block_count; i++) {
        const RenderBranchBlock *b = &sc->blocks[i];
        SDL_FPoint p = map_point(s, b->p.x, b->p.y);
        SDL_SetRenderDrawColor(r, 45, 154, 90, 255);
        SDL_RenderLine(r, p.x, map_point(s, b->p.x, b->row).y, p.x, p.y);
        map_node(r, p, nw, 3);
    }
    SDL_SetRenderDrawColor(r, 215, 163, 30, 255);
    for (size_t i = 0; i < sc->anchor_count; i++) {
        const RenderAnchor *a = &sc->anchors[i];
        map_node(r, map_point(s, a->p.x + RENDER_LABEL_DX + a->w / 2,
                              a->p.y + a->slot), nw, 3);
    }
    const RenderDot *head = NULL;
    for (size_t i = 0; i < sc->dot_count; i++) {
        const RenderDot *d = &sc->dots[i];
        if (d->head)
            head = d;
        SDL_SetRenderDrawColor(r, 68, 87, 115, 255);
        map_node(r, map_point(s, d->p.x, d->p.y), nw, 2);
    }
    if (head) {
        SDL_SetRenderDrawColor(r, 214, 64, 56, 255);
        map_node(r, map_point(s, head->p.x, head->p.y), 7, 5);
    }
    SDL_RenderPresent(r);
    SDL_DestroyRenderer(r);
    SDL_Texture *texture = SDL_CreateTextureFromSurface(ren, surface);
    SDL_DestroySurface(surface);
    return texture;
}

typedef struct {
    SDL_FRect box, area;
    MapScale scale;
} Overview;

static Overview overview_layout(const Render *sc, const View *v)
{
    if (!sc->dot_count || v->width < 180 || v->height < 140)
        return (Overview){0};
    int w = SDL_min(174, v->width / 4), h = SDL_min(196, v->height / 3);
    SDL_FRect box = { v->width - w - 12, TOOLBAR_H + 12, w, h };
    const double top = RENDER_TAG_DY - 0.5;
    MapScale s = { -0.5, top, w / (sc->extent_x + 1.0),
                   h / (sc->extent_y + 0.5 - top) };
    double x = v->off_x - view_margin_x(v) / (LANE_W * v->zoom);
    double y = v->off_y - view_margin_y(v) / (ROW_H * v->zoom);
    SDL_FPoint a = map_point(s, x, y);
    SDL_FPoint b = map_point(s, x + v->width / (LANE_W * v->zoom),
                             y + v->height / (ROW_H * v->zoom));
    float left = SDL_clamp(a.x, 0, w - 3), up = SDL_clamp(a.y, 0, h - 3);
    SDL_FRect area = { box.x + left, box.y + up,
                       SDL_clamp(b.x - left, 3, w - left),
                       SDL_clamp(b.y - up, 3, h - up) };
    return (Overview){box, area, s};
}

static bool overview_hit(const Model *m, const View *v, float x, float y)
{
    SDL_FRect box = overview_layout(&m->sc, v).box;
    SDL_FRect frame = {box.x - 5, box.y - 5, box.w + 10, box.h + 10};
    return m->overview && box.w > 0 && point_in_rect(frame, x, y);
}

/* Memorizza la presa in unita' di scena, anche quando il rettangolo blu
 * e' parzialmente tagliato ai bordi o ridotto a pochi pixel. */
static void overview_pan(const Render *sc, View *v, float mx, float my,
                         bool start, RenderPt *grab)
{
    Overview map = overview_layout(sc, v);
    if (!map.box.w)
        return;
    double x = map.scale.left + (mx - map.box.x) / map.scale.sx;
    double y = map.scale.top + (my - map.box.y) / map.scale.sy;
    if (start) {
        if (point_in_rect(map.area, mx, my)) {
            grab->x = x - v->off_x;
            grab->y = y - v->off_y;
        } else {
            grab->x = view_span_x(v) / 2;
            grab->y = (v->height / 2.0 - view_margin_y(v)) / (ROW_H * v->zoom);
        }
    }
    v->off_x = x - grab->x;
    v->off_y = y - grab->y;
    view_clamp(v, sc->extent_x, sc->extent_y);
}

static void draw_overview(SDL_Renderer *ren, Model *m, const View *v)
{
    const Render *sc = &m->sc;
    Overview map = overview_layout(sc, v);
    SDL_FRect box = map.box, area = map.area;
    int w = (int)box.w, h = (int)box.h;
    if (!w)
        return;
    if (m->overview && (m->overview->w != w || m->overview->h != h)) {
        SDL_DestroyTexture(m->overview);
        m->overview = NULL;
    }
    if (!m->overview)
        m->overview = make_overview(ren, sc, map.scale, w, h);
    if (!m->overview)
        return;
    SDL_SetRenderDrawColor(ren, 111, 130, 157, 255);
    fill_round_rect(ren, box.x - 5, box.y - 5, w + 10, h + 10, 5);
    SDL_SetRenderDrawColor(ren, 252, 253, 255, 255);
    fill_round_rect(ren, box.x - 4, box.y - 4, w + 8, h + 8, 4);
    SDL_RenderTexture(ren, m->overview, NULL, &box);
    SDL_SetRenderDrawColor(ren, 38, 123, 235, 42);
    SDL_RenderFillRect(ren, &area);
    SDL_SetRenderDrawColor(ren, 25, 99, 202, 255);
    SDL_RenderRect(ren, &area);
}

static void draw_frame(SDL_Renderer *ren, TTF_Font *font, Model *m, App *app)
{
    const View *v = &app->view;
    SDL_SetRenderDrawColor(ren, 249, 250, 252, 255);
    SDL_RenderClear(ren);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    SDL_Rect graph_clip = { 0, TOOLBAR_H, v->width, v->height };
    SDL_SetRenderClipRect(ren, &graph_clip);
    double margin_rows = view_margin_y(v) / (ROW_H * v->zoom);
    double margin_cols = view_margin_x(v) / (LANE_W * v->zoom);
    double r0 = v->off_y - margin_rows - 1.0;
    double r1 = r0 + v->height / (ROW_H * v->zoom) + 2.0;
    double c0 = v->off_x - margin_cols - 1.0;
    double c1 = c0 + view_span_x(v) + 2.0 * margin_cols + 2.0;

    /* Gli archi passano sotto i riquadri. */
    for (size_t i = 0; i < m->sc.line_count; i++) {
        const RenderLine *ln = &m->sc.lines[i];
        if (!(i % RENDER_BATCH)) {
            const RenderBounds *group = &m->sc.batches[i / RENDER_BATCH];
            if (group->y1 < r0 || group->y0 > r1 || group->x1 < c0 || group->x0 > c1) {
                i += RENDER_BATCH - 1;
                continue;
            }
        }
        const RenderBounds *b = &m->sc.bounds[i];
        if (b->y1 < r0 || b->y0 > r1 || b->x1 < c0 || b->x0 > c1)
            continue;
        bool hot = false, dim = false;
        if (app->sel_active) {
            if (app->sel_is_branch) {
                bool selected = ln->from < m->lay.commit_count &&
                                m->branch_selection[ln->from];
                hot = ln->from == app->sel_commit ||
                      (selected && ln->kind != RENDER_LINE_MERGE_PARENT);
                dim = !hot && !selected;
            } else {
                hot = ln->from == app->sel_commit || ln->to == app->sel_commit;
            }
        }
        uint8_t rgb[3];
        render_line_color(ln, rgb);
        Uint8 alpha = 220;
        float w = 1.1f * (float)v->zoom;
        if (ln->kind == RENDER_LINE_MERGE_PARENT) {
            /* il merge non e' una catena: piu' sottile, freddo e trasparente,
             * cosi' resta distinto ma non domina il grafo */
            alpha = 170;
            w = 0.9f * (float)v->zoom;
        } else if (ln->dashed) {
            alpha = 200;
            w = 1.1f * (float)v->zoom;
        }
        if (hot) {
            alpha = 255;
            w = 1.8f * (float)v->zoom;
        } else if (dim) {
            alpha = 95;
        }
        SDL_SetRenderDrawColor(ren, rgb[0], rgb[1], rgb[2], alpha);
        stroke_path(ren, v, ln, w);
    }

    size_t start = 0, end = m->sc.dot_count;
    while (start < end) {
        size_t mid = start + (end - start) / 2;
        if ((double)m->sc.dots[mid].row < r0)
            start = mid + 1;
        else
            end = mid;
    }
    for (size_t i = start; i < m->sc.dot_count; i++) {
        const RenderDot *d = &m->sc.dots[i];
        if ((double)d->row > r1)
            break;
        if (d->p.x < c0 || d->p.x > c1)
            continue;
        if (d->commit >= m->data.commit_count ||
            d->commit >= m->lay.commit_count)
            continue;
        bool branch_selection = app->sel_active && app->sel_is_branch;
        bool hot = app->sel_active &&
                   (d->commit == app->sel_commit || d->commit == app->compare_base ||
                     (branch_selection && m->branch_selection[d->commit]));
        draw_commit_card(ren, font, app, d, m->data.commits[d->commit].hash,
                         hot, branch_selection && !hot);
    }

    /* Blocchi-commit dei branch e etichette dei tag. I tag stanno sul commit
     * puntato; i blocchi branch occupano una riga propria sotto il primo
     * commit di ciascun ramo. I blocchi si disegnano sempre (come le card dei
     * commit), con il solo testo condizionato a font e zoom, per ultimi e
     * sopra a tutto il resto del grafo. */
    float label_pt = LABEL_PT * (float)v->zoom;
    if (font && v->zoom >= LABEL_MIN_ZOOM) {
        for (size_t i = 0; i < m->sc.anchor_count; i++) {
            const RenderAnchor *a = &m->sc.anchors[i];
            double y0, y1, x1;
            render_label_rect(a, NULL, &y0, &x1, &y1);
            if (y1 < r0 || y0 > r1 || x1 < c0 || a->p.x > c1)
                continue;
            Uint8 alpha = 255;
            if (app->sel_active && app->sel_is_branch &&
                (a->commit >= m->lay.commit_count ||
                 !m->branch_selection[a->commit]))
                alpha = 70;
            draw_anchor(ren, font, app, v, a, label_pt, alpha);
        }
    }
    for (size_t i = 0; i < m->sc.block_count; i++) {
        const RenderBranchBlock *b = &m->sc.blocks[i];
        double x0, y0, x1, y1;
        render_block_rect(b, &x0, &y0, &x1, &y1);
        if (y1 < r0 || y0 > r1 || x1 < c0 || x0 > c1)
            continue;
        Uint8 alpha = 255;
        if (app->sel_active && app->sel_is_branch &&
            !render_block_has_branch(b, app->sel_branch))
            alpha = 165;
        draw_branch_block(ren, font, app, v, b, label_pt, alpha);
    }
    draw_overview(ren, m, v);
    if (font)
        TTF_SetFontStyle(font, TTF_STYLE_NORMAL);
    SDL_SetRenderClipRect(ren, NULL);

    if (app->panel_on)
        draw_panel(ren, font, m, app);
    draw_status(ren, font, m, app);
    draw_toolbar(ren, font, app, m);
}

static void app_set_search_focus(App *app, SDL_Window *win, bool on)
{
    if (app->search_focus == on)
        return;
    app->search_focus = on;
    app->cursor = strlen(app->search);
    app->select_all = false;
    if (win) {
        if (on)
            SDL_StartTextInput(win);
        else
            SDL_StopTextInput(win);
    }
}

static size_t search_prev(const App *app)
{
    size_t i = app->cursor;
    if (i)
        i--;
    while (i && ((unsigned char)app->search[i] & 0xc0) == 0x80)
        i--;
    return i;
}

static size_t search_next(const App *app)
{
    size_t i = app->cursor, len = strlen(app->search);
    return i < len ? i + utf8_char_len(app->search + i, len - i) : i;
}

static void search_edit(App *app, size_t start, size_t end, const char *text)
{
    size_t len = strlen(app->search), add = strcspn(text, "\r\n");
    if (app->select_all) {
        start = 0;
        end = len;
    }
    if (add >= sizeof app->search - (len - (end - start))) {
        snprintf(app->notice, sizeof app->notice, "Ricerca troppo lunga (max 127 byte)");
        return;
    }
    memmove(app->search + start + add, app->search + end, len - end + 1);
    memcpy(app->search + start, text, add);
    app->cursor = start + add;
    app->select_all = false;
    app->notice[0] = '\0';
    app_clear_search_hits(app);
}

static void handle_toolbar_click(Model *m, App *app, SDL_Window *win,
                                 ToolbarAction act)
{
    switch (act) {
    case TB_SEARCH:
        app_set_search_focus(app, win, true);
        return;
    case TB_CLEAR:
        search_edit(app, 0, strlen(app->search), "");
        app_set_search_focus(app, win, true);
        return;
    default:
        app_set_search_focus(app, win, false);
        break;
    }
    switch (act) {
    case TB_ZOOM_OUT:
        app_zoom(m, app, 1.0f / 1.1f);
        break;
    case TB_ZOOM_IN:
        app_zoom(m, app, 1.1f);
        break;
    case TB_ZOOM_RESET:
        app->view.zoom = 1.0;
        app_resize(m, app);
        break;
    case TB_REPOSITORY: {
        if (app->update) {
            SDL_strlcpy(app->notice, "Attendi la fine dell'operazione Git", sizeof app->notice);
            break;
        }
        size_t ci = app->sel_active ? app->sel_commit :
                    m->data.head_hash ? gitdata_find_commit(&m->data, m->data.head_hash) : NO_IDX;
        char *text = NULL;
        RepoAction action = gui_repo_menu(win, &m->data, &ci, &text);
        if (action == TOOL_RELOAD) {
            app_reload(m, app);
        } else if (action == TOOL_SELECT) {
            if (!render_has_commit(&m->sc, ci))
                app_apply_filter(m, app, FILTER_NONE, NO_IDX);
            app_clear_search_hits(app);
            app_select_commit(m, app, ci);
            app->notice[0] = '\0';
        } else if (action == TOOL_SEARCH) {
            char err[256];
            app_apply_search(m, app, text, err, sizeof err);
        } else if (action == TOOL_FILE) {
            app->history_path = text;
            sb_init(&app->history_hashes);
            start_update(app, JOB_HISTORY);
            if (app->update) text = NULL;
            else {
                app->history_path = NULL;
                sb_free(&app->history_hashes);
            }
        }
        free(text);
        break;
    }
    case TB_RELOAD:
        start_update(app, JOB_FETCH);
        break;
    case TB_UPDATE:
        start_update(app, JOB_PULL);
        break;
    case TB_PANEL:
        app->panel_on = !app->panel_on;
        app_resize(m, app);
        break;
    case TB_LOCAL:
        app_apply_filter(m, app,
                         app->filter == FILTER_LOCAL ? FILTER_NONE
                                                     : FILTER_LOCAL,
                         NO_IDX);
        break;
    case TB_CURRENT:
        center_head(m, app);
        break;
    case TB_SETTINGS: {
        bool old = app->settings.separate;
        if (gui_settings_edit(win, &app->settings) && old != app->settings.separate) {
            layout_free(&m->lay);
            layout_build_mode(&m->lay, &m->hist, !app->settings.separate);
            app->view.off_x = 0;
            scene_rebuild(m, app);
            if (app->sel_active)
                app_focus_commit(m, app, app->sel_commit);
        }
        break;
    }
    case TB_RESET:
        app_reset(m, app);
        app->search[0] = '\0';
        app->notice[0] = '\0';
        break;
    default:
        break;
    }
}

static void select_for_diff(Model *m, App *app, size_t ci, bool ctrl)
{
    size_t base = NO_IDX;
    if (ctrl && app->sel_active && !app->sel_is_branch) {
        base = app->compare_base != NO_IDX ? app->compare_base : app->sel_commit;
        if (ci == base || ci == app->sel_commit) {
            if (ci == app->sel_commit)
                ci = base;
            else
                ci = app->sel_commit;
            base = NO_IDX;
        }
    }
    app_select_commit(m, app, ci);
    app->compare_base = base;
}

static void copy_text(App *app, const char *text, bool branch)
{
    if (!SDL_SetClipboardText(text))
        snprintf(app->copy_status, sizeof app->copy_status, "Copia non riuscita");
    else if (branch)
        snprintf(app->copy_status, sizeof app->copy_status, "Nome branch copiato negli appunti");
    else
        snprintf(app->copy_status, sizeof app->copy_status, "Hash copiato negli appunti: %.8s", text);
    app->copy_until = SDL_GetTicks() + 2000;
}

static void confirm_go_here(Model *m, App *app, SDL_Window *win, size_t ci,
                            const BranchNode *branch)
{
    const char *local = NULL, *remote = NULL;
    if (branch) {
        local = branch->canonical;
        if (branch->is_remote) {
            size_t bi = history_find_branch(&m->hist, local);
            if (bi == NO_IDX || m->hist.branches[bi].is_remote)
                remote = branch->name;
            else
                ci = m->hist.branches[bi].tip_pos;
        }
    }
    if (ci >= m->data.commit_count)
        return;
    const char *hash = m->data.commits[ci].hash;
    if (m->data.head_hash && !strcmp(hash, m->data.head_hash) &&
        (!local || (m->data.head_branch && !strcmp(local, m->data.head_branch)))) {
        center_head(m, app);
        SDL_strlcpy(app->notice, "Sei gia' su questo commit", sizeof app->notice);
        return;
    }
    char *message = NULL;
    if (remote)
        SDL_asprintf(&message, "Creare il branch locale '%s' da '%s' (%.12s) e passare a questo branch?\n\n"
                     "Il nuovo branch seguira' il remoto.", local, remote, hash);
    else if (branch && branch->is_remote)
        SDL_asprintf(&message, "Passare al branch locale esistente '%s' (%.12s)?\n\n"
                     "Nessun pull automatico. Il tracking esistente rimane invariato.",
                     local, hash);
    else if (local)
        SDL_asprintf(&message, "Passare al branch locale '%s' (%.12s)?\n\n"
                     "I nuovi commit saranno aggiunti a questo branch. Nessun pull automatico.",
                     local, hash);
    else
        SDL_asprintf(&message, "Passare da %.12s a %.12s?\n\n"
                     "Git aggiornera' i file di lavoro in modalita' detached HEAD.\n"
                     "Nessun branch verra' spostato. Per conservare nuovi commit crea un branch.",
                     m->data.head_hash ? m->data.head_hash : "HEAD", hash);
    if (!message)
        return;
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,
         0, "Annulla"},
        {0, 1, "Go here"}
    };
    const SDL_MessageBoxData dialog = {SDL_MESSAGEBOX_WARNING, win, "GitGraph - Go here",
                                       message, 2, buttons, NULL};
    int choice = 0;
    bool confirmed = SDL_ShowMessageBox(&dialog, &choice) && choice == 1;
    SDL_free(message);
    if (!confirmed)
        return;
    if (SDL_strlcpy(app->target_hash, hash, sizeof app->target_hash) >= sizeof app->target_hash) {
        SDL_strlcpy(app->notice, "Hash non valido", sizeof app->notice);
        return;
    }
    app->target_branch = local ? xstrdup(local) : NULL;
    app->target_remote = remote ? xstrdup(remote) : NULL;
    start_update(app, JOB_GO_HERE);
    if (!app->update) {
        free(app->target_branch);
        free(app->target_remote);
        app->target_branch = app->target_remote = NULL;
    }
}

static void handle_node_menu(Model *m, App *app, SDL_Window *win, float mx, float my)
{
    const View *v = &app->view;
    if (mx < 0 || mx >= v->width ||
        my < TOOLBAR_H || my >= TOOLBAR_H + v->height || overview_hit(m, v, mx, my))
        return;
    double x = (mx - view_margin_x(v)) / (LANE_W * v->zoom) + v->off_x;
    double y = (my - view_margin_y(v) - TOOLBAR_H) / (ROW_H * v->zoom) + v->off_y;
    size_t ci = render_commit_box_at(&m->sc, x, y, COMMIT_W / (2.0 * LANE_W),
                                     COMMIT_H / (2.0 * ROW_H));
    bool can_diff = app->compare_base != NO_IDX &&
                    (ci == app->compare_base || ci == app->sel_commit);
    const RenderBranchBlock *group = NULL;
    if (ci == NO_IDX) {
        size_t block = render_block_at(&m->sc, x, y);
        if (block == NO_IDX)
            return;
        /* Il blocco e' disegnato alla nascita del ramo, non alla punta. */
        group = &m->sc.blocks[block];
        size_t branch = group->branch;
        if (branch >= m->hist.branch_count)
            return;
        ci = m->hist.branches[branch].tip_pos;
    }
    if (ci >= m->data.commit_count)
        return;
    size_t count = group ? group->branch_count : 0, selected = 0;
    const char **names = count ? xmalloc(count * sizeof *names) : NULL;
    for (size_t i = 0; i < count; i++)
        names[i] = m->hist.branches[group->branches[i]].name;
    GuiAction action = gui_node_menu(win, can_diff, names, count, &selected);
    free(names);
    if (action == GUI_COPY) {
        copy_text(app, m->data.commits[ci].hash, false);
        return;
    }
    if (action != GUI_GO_HERE && (action != GUI_DIFF || !can_diff))
        return;
    app->copy_until = 0;
    if (app->diff_process || app->update) {
        snprintf(app->notice, sizeof app->notice, "%s", app->update ?
                 "Attendi la fine dell'aggiornamento" : "Confronto gia' in corso");
        return;
    }
    if (action == GUI_GO_HERE) {
        const BranchNode *branch = group ? &m->hist.branches[group->branches[selected]] : NULL;
        confirm_go_here(m, app, win, branch ? branch->tip_pos : ci, branch);
        return;
    }
    app->diff_process = gitdata_diff_start(app->repo,
        m->data.commits[app->compare_base].hash, m->data.commits[app->sel_commit].hash,
        app->settings.winmerge, app->notice, sizeof app->notice);
    if (app->diff_process)
        snprintf(app->notice, sizeof app->notice, "Confronto in corso...");
}

/* Click sinistro senza trascinamento: toolbar, commit, blocco branch,
 * etichetta tag o vuoto. */
static void handle_click(Model *m, App *app, SDL_Window *win, float mx,
                         float my, bool ctrl)
{
    if (my < (float)TOOLBAR_H) {
        ToolbarLayout tl = toolbar_layout(app->win_w);
        ToolbarAction act = toolbar_hit(&tl, app, mx, my);
        if (act != TB_NONE)
            handle_toolbar_click(m, app, win, act);
        else
            app_set_search_focus(app, win, false);
        return;
    }
    app_set_search_focus(app, win, false);
    if (app->panel_on && mx >= (float)app->view.width) {
        size_t idx = 0;
        if (search_list_row_at(app, mx, my, &idx)) {
            app->search_hit_pos = idx;
            app_show_search_hit(m, app);
        }
        return; /* il pannello non seleziona il grafo */
    }
    if (my >= (float)(app->win_h - STATUS_H))
        return; /* la barra di stato non seleziona */
    const View *v = &app->view;
    double sx = (mx - view_margin_x(v)) / (LANE_W * v->zoom) + v->off_x;
    double sy = (my - view_margin_y(v) - TOOLBAR_H) / (ROW_H * v->zoom) + v->off_y;
    size_t ci = render_commit_box_at(&m->sc, sx, sy, COMMIT_W / (2.0 * LANE_W),
                                     COMMIT_H / (2.0 * ROW_H));
    if (ci != NO_IDX) {
        select_for_diff(m, app, ci, ctrl);
        return;
    }
    size_t bi = render_block_at(&m->sc, sx, sy);
    if (bi != NO_IDX) {
        const RenderBranchBlock *b = &m->sc.blocks[bi];
        if (b->branch != NO_IDX)
            app_select_branch(m, app, b->branch);
        return;
    }
    size_t ai = app->font && v->zoom >= LABEL_MIN_ZOOM
                    ? render_label_at(&m->sc, sx, sy)
                    : NO_IDX;
    if (ai != NO_IDX) {
        const RenderAnchor *a = &m->sc.anchors[ai];
        app_select_commit(m, app, a->commit);
        return;
    }
    app_clear_selection(app);
}

static void handle_key(const SDL_KeyboardEvent *k, Model *m, App *app,
                       SDL_Window *win, bool *running)
{
    View *v = &app->view;
    bool ctrl = (k->mod & SDL_KMOD_CTRL) != 0;
    if (ctrl && k->key == SDLK_G) {
        if (!k->repeat) handle_toolbar_click(m, app, win, TB_REPOSITORY);
        return;
    }
    if (ctrl && k->key == SDLK_F) {
        app_set_search_focus(app, win, true);
        app->cursor = strlen(app->search);
        app->select_all = true;
        return;
    }
    if (app->search_focus) {
        if (ctrl && k->key == SDLK_A) {
            app->cursor = strlen(app->search);
            app->select_all = true;
        } else if (ctrl && k->key == SDLK_V) {
            char *text = SDL_GetClipboardText();
            if (text && *text)
                search_edit(app, app->cursor, app->cursor, text);
            SDL_free(text);
        } else if (k->key == SDLK_LEFT || k->key == SDLK_RIGHT ||
                   k->key == SDLK_HOME || k->key == SDLK_END) {
            if (k->key == SDLK_HOME || (app->select_all && k->key == SDLK_LEFT))
                app->cursor = 0;
            else if (k->key == SDLK_END || app->select_all)
                app->cursor = strlen(app->search);
            else
                app->cursor = k->key == SDLK_LEFT ? search_prev(app) : search_next(app);
            app->select_all = false;
        } else if (k->key == SDLK_ESCAPE) {
            app_set_search_focus(app, win, false);
        } else if (k->key == SDLK_RETURN || k->key == SDLK_KP_ENTER) {
            char err[256];
            if (app_apply_search(m, app, app->search, err, sizeof err))
                app_set_search_focus(app, win, false);
        } else if (k->key == SDLK_BACKSPACE) {
            search_edit(app, search_prev(app), app->cursor, "");
        } else if (k->key == SDLK_DELETE) {
            search_edit(app, app->cursor, search_next(app), "");
        }
        return;
    }
    if (k->key == SDLK_F3) {
        app_step_search(m, app, (k->mod & SDL_KMOD_SHIFT) ? -1 : 1);
        return;
    }
    if (k->key == SDLK_RETURN || k->key == SDLK_KP_ENTER) {
        app_step_search(m, app, 1);
        return;
    }
    if (k->key == SDLK_ESCAPE) {
        if (app->sel_active)
            app_clear_selection(app);
        else
            *running = false;
        return;
    }
    if (k->key == SDLK_TAB) {
        app->panel_on = !app->panel_on;
        app_resize(m, app);
        return;
    }
    if (k->key == SDLK_C) {
        if (app->sel_active && app->sel_commit < m->data.commit_count) {
            bool branch = app->sel_is_branch && app->sel_branch < m->hist.branch_count;
            const char *text = branch ? m->hist.branches[app->sel_branch].name
                                      : m->data.commits[app->sel_commit].hash;
            copy_text(app, text, branch);
        }
        return;
    }
    if (k->key == SDLK_R) {
        app_apply_filter(m, app,
                         app->filter == FILTER_LOCAL ? FILTER_NONE : FILTER_LOCAL,
                         NO_IDX);
        return;
    }
    if (k->key == SDLK_B) {
        if (app->sel_active && app->sel_is_branch) {
            if (app->filter == FILTER_ANCESTORS &&
                app->filter_branch == app->sel_branch)
                app_apply_filter(m, app, FILTER_NONE, NO_IDX);
            else
                app_apply_filter(m, app, FILTER_ANCESTORS, app->sel_branch);
        }
        return;
    }
    if (k->key == SDLK_A) {
        app_reset(m, app);
        return;
    }
    if (k->key == SDLK_DOWN)
        v->off_y += 1;
    else if (k->key == SDLK_UP)
        v->off_y -= 1;
    else if (k->key == SDLK_RIGHT)
        v->off_x += 0.25;
    else if (k->key == SDLK_LEFT)
        v->off_x -= 0.25;
    else if (k->key == SDLK_PAGEDOWN)
        v->off_y += 10;
    else if (k->key == SDLK_PAGEUP)
        v->off_y -= 10;
    else if (k->key == SDLK_HOME)
        v->off_y = 0;
    else if (k->key == SDLK_END)
        v->off_y = 1e9;
    else if (k->key == SDLK_PLUS || k->key == SDLK_EQUALS ||
             k->key == SDLK_KP_PLUS)
        app_zoom(m, app, 1.1f);
    else if (k->key == SDLK_MINUS || k->key == SDLK_KP_MINUS)
        app_zoom(m, app, 1.0f / 1.1f);
    else if (k->key == SDLK_0) {
        v->center_edges = false;
        v->zoom = 1.0;
        v->off_x = 0;
        v->off_y = 0;
    }
    view_clamp(v, m->sc.extent_x, m->sc.extent_y);
}

static bool app_sync_display(SDL_Window *win, SDL_Renderer *ren, Model *m,
                             App *app, bool *dragging, bool *moved)
{
    float old_scale = dpi.scale;
    if (!sync_display(win, ren))
        return false;
    if (dpi.scale != old_scale) {
        if (dragging && *dragging) {
            *dragging = false;
            *moved = true;
        }
        label_cache_clear(app);
        prepare_graph_labels(&m->sc, app->font);
    }
    app->win_w = dpi.width;
    app->win_h = dpi.height;
    app_resize(m, app);
    return true;
}

int gitgraph_main(int argc, char **argv)
{
    Options opt;
    memset(&opt, 0, sizeof opt);
    opt.width = 1100;
    opt.height = 760;

    for (int i = 1; i < argc; i++) {
#ifdef GG_PORTABLE
        if (strcmp(argv[i], "--licenses") == 0)
            return print_licenses();
#endif
        if (strcmp(argv[i], "--font") == 0 && i + 1 < argc)
            opt.font = argv[++i];
        else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc)
            opt.width = atoi(argv[++i]);
        else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc)
            opt.height = atoi(argv[++i]);
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            opt.frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            opt.screenshot = argv[++i];
        else if (strcmp(argv[i], "--select") == 0 && i + 1 < argc)
            opt.select = argv[++i];
        else if (strcmp(argv[i], "--search") == 0 && i + 1 < argc)
            opt.search = argv[++i];
        else if (strcmp(argv[i], "--filter") == 0 && i + 1 < argc)
            opt.filter = argv[++i];
        else if (strcmp(argv[i], "--headless") == 0)
            opt.headless = true;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            fprintf(stderr, "opzione sconosciuta: %s\n", argv[i]);
            print_help();
            return 2;
        } else {
            opt.repo = argv[i];
        }
    }
    if (opt.width < 200 || opt.height < 150) {
        fprintf(stderr, "dimensioni della finestra troppo piccole\n");
        return 2;
    }

    bool headless = opt.headless || opt.screenshot != NULL || opt.frames > 0;
    if (headless) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        headless_scale = 1.0f;
        const char *sim = SDL_getenv("GITGRAPH_HEADLESS_SCALE");
        if (sim) {
            char *end;
            float scale = strtof(sim, &end);
            if (*end || !isfinite(scale) || scale < 1.0f || scale > 4.0f) {
                fprintf(stderr, "GITGRAPH_HEADLESS_SCALE: valore non valido\n");
                return 2;
            }
            headless_scale = scale;
        }
    }
#ifdef _WIN32
    SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "permonitorv2");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window *win = SDL_CreateWindow("gitgraph", opt.width, opt.height,
                                       SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, NULL) : NULL;
    if (!win || !ren || !sync_display(win, ren)) {
        fprintf(stderr, "finestra/renderer: %s\n", SDL_GetError());
        if (ren)
            SDL_DestroyRenderer(ren);
        if (win)
            SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    TTF_Font *font = NULL;
    if (TTF_Init()) {
        if (opt.font) {
            font = TTF_OpenFont(opt.font, LABEL_PT * dpi.scale);
            if (!font)
                fprintf(stderr, "font non caricabile (%s): %s\n", opt.font,
                        SDL_GetError());
        } else {
            for (size_t i = 0; g_font_candidates[i] && !font; i++)
                font = TTF_OpenFont(g_font_candidates[i], LABEL_PT * dpi.scale);
        }
        if (!font)
            fprintf(stderr,
                    "avviso: nessun font trovato: le etichette non vengono "
                    "disegnate (usa --font)\n");
    } else {
        fprintf(stderr, "avviso: TTF_Init: %s (etichette disattivate)\n",
                SDL_GetError());
    }

    Model m;
    memset(&m, 0, sizeof m);
    App app;
    memset(&app, 0, sizeof app);
    if (!headless)
        gui_settings_load(&app.settings);
    char *repo_owned = NULL;
    char *queued_root = NULL; /* ultimo drop: applicato a DROP_COMPLETE */
    bool drop_ready = false;
    char start_error[512] = "";
    char prep_err[256] = "";
    bool model_ok = false;
    int rc = 0;

    /* In modalita' headless senza argomenti resta la directory corrente,
     * cosi' gli screenshot e i test non cambiano comportamento. */
    if (opt.repo) {
        repo_owned = gui_repo_root(opt.repo);
        if (!repo_owned) {
            fprintf(stderr, "errore: percorso non valido: %s\n", opt.repo);
            rc = 1;
            goto cleanup;
        }
    } else if (headless)
        repo_owned = xstrdup(".");
    else {
        repo_owned = gui_find_git_root(SDL_GetBasePath());
        if (!repo_owned)
            repo_owned = run_start_screen(win, ren, font, NULL);
    }

    if (!repo_owned)
        goto cleanup; /* finestra chiusa dalla schermata iniziale */
    for (;;) {
        char err[1024];
        if (model_load(&m, repo_owned, &app.settings, err, sizeof err)) {
            model_ok = true;
            break;
        }
        fprintf(stderr, "errore: %s\n", err);
        if (headless) {
            rc = 1;
            goto cleanup;
        }
        snprintf(start_error, sizeof start_error, "%.511s", err);
        char *retry =
            run_start_screen(win, ren, font, start_error);
        if (!retry)
            goto cleanup;
        free(repo_owned);
        repo_owned = retry;
    }

    app.repo_owned = repo_owned;
    repo_owned = NULL;
    app.repo = app.repo_owned;
    repo_title(win, app.repo);
    app_clear_selection(&app);
    app.filter_branch = NO_IDX;
    app.view.zoom = 1.0;
    sync_display(win, ren);
    app.win_w = dpi.width;
    app.win_h = dpi.height;
    app.font = font;
    render_build(&m.sc, &m.data, &m.hist, &m.lay, NULL);
    prepare_graph_labels(&m.sc, font);
    app_resize(&m, &app);
    if (!app_prepare(&m, &app, &opt, prep_err, sizeof prep_err)) {
        if (headless) {
            fprintf(stderr, "%s\n", prep_err);
            rc = 2;
            goto cleanup;
        }
        /* Con la schermata iniziale l'utente ha gia' scelto un repository:
         * un --select/--filter non valido non deve chiudere la finestra. */
        snprintf(app.notice, sizeof app.notice, "%.255s", prep_err);
    }
    printf("render: %zu commit, %zu corsie, %zu righe, %zu archi, %zu etichette "
           "(driver %s, renderer %s)\n",
           m.sc.dot_count, m.sc.lane_count, m.sc.rows, m.sc.line_count,
           m.sc.anchor_count, SDL_GetCurrentVideoDriver(),
           SDL_GetRendererName(ren));
    fflush(stdout);

    bool running = true;
    if (headless) {
        int total = opt.screenshot ? 1 : (opt.frames > 0 ? opt.frames : 1);
        for (int f = 0; f < total; f++) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_EVENT_QUIT)
                    running = false;
            }
            if (!running)
                break;
            if (!app_sync_display(win, ren, &m, &app, NULL, NULL)) {
                rc = 1;
                goto cleanup;
            }
            draw_frame(ren, font, &m, &app);
            if (!opt.screenshot)
                SDL_RenderPresent(ren);
        }
        if (opt.screenshot) {
            SDL_Surface *shot = SDL_RenderReadPixels(ren, NULL);
            if (!shot) {
                fprintf(stderr, "screenshot: %s\n", SDL_GetError());
                running = false;
            } else if (!SDL_SaveBMP(shot, opt.screenshot)) {
                fprintf(stderr, "salvataggio BMP: %s\n", SDL_GetError());
                running = false;
            } else {
                printf("screenshot: %s\n", opt.screenshot);
                fflush(stdout);
            }
            if (shot)
                SDL_DestroySurface(shot);
        }
    } else {
        bool dragging = false;
        bool map_drag = false;
        bool ctrl_click = false;
        RenderPt map_grab = {0};
        bool moved = false;
        float down_x = 0, down_y = 0, last_x = 0, last_y = 0;

        if (app_sync_display(win, ren, &m, &app, &dragging, &moved)) {
            draw_frame(ren, font, &m, &app);
            SDL_RenderPresent(ren);
        }

        m.watch = gitwatch_open(m.data.repo_path);
        Uint64 next_check = SDL_GetTicks() + 1000;
        while (running) {
            SDL_Event ev = {0};
            bool busy = app.update || app.copy_until || app.diff_process;
            bool received = SDL_WaitEventTimeout(&ev, busy ? 100 : 1000);
            bool refreshed = false;
            if (!app.update && !dragging && SDL_GetTicks() >= next_check) {
                if (gitwatch_changed(m.watch, &m.data)) {
                    if (app_reload(&m, &app))
                        SDL_strlcpy(app.notice, "Grafo aggiornato", sizeof app.notice);
                    refreshed = true;
                }
                next_check = SDL_GetTicks() + 1000;
            }
            if (!received && !busy && !refreshed)
                continue;
            if (!received) ev.type = 0;
            do {
                switch (ev.type) {
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    dragging = false;
                    moved = true;
                    continue;
                case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                case SDL_EVENT_WINDOW_RESIZED:
                case SDL_EVENT_WINDOW_RESTORED:
                    /* Prima dei click eventualmente gia' nella stessa coda. */
                    app_sync_display(win, ren, &m, &app, &dragging, &moved);
                    continue;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP:
                case SDL_EVENT_MOUSE_MOTION:
                case SDL_EVENT_MOUSE_WHEEL:
                    if (!SDL_ConvertEventToRenderCoordinates(ren, &ev))
                        continue;
                    break;
                }
                if (ev.type == SDL_EVENT_QUIT)
                    running = false;
                else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                    if (app.search_focus) {
                        search_edit(&app, app.cursor, app.cursor, ev.text.text);
                    }
                } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                    if (ev.key.key == SDLK_F5) {
                        if (!ev.key.repeat)
                            start_update(&app, JOB_FETCH);
                    } else {
                        handle_key(&ev.key, &m, &app, win, &running);
                    }
                } else if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data) {
                    /* Un drop non e' un pan: interrompe un trascinamento
                     * iniziato prima che SDL consegnasse il file. Piu' DROP_FILE
                     * arrivano nello stesso gruppo: carica solo l'ultimo, a
                     * DROP_COMPLETE, invece di fare un model_load per file. */
                    dragging = false;
                    moved = false;
                    char *root = gui_repo_root(ev.drop.data);
                    if (root) {
                        free(queued_root);
                        queued_root = root;
                        drop_ready = false;
                    }
                } else if (ev.type == SDL_EVENT_DROP_COMPLETE) {
                    dragging = false;
                    moved = false;
                    if (queued_root && app.update) {
                        drop_ready = true;
                    } else if (queued_root) {
                        app_open_repo(&m, &app, win, font, queued_root);
                        free(queued_root);
                        queued_root = NULL;
                    }
                } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                    if (SDL_GetModState() & SDL_KMOD_CTRL) {
                        if (!ev.wheel.y)
                            continue;
                        View old = app.view;
                        double x = ev.wheel.mouse_x, y = ev.wheel.mouse_y;
                        app.view.zoom *= (ev.wheel.y > 0) ? 1.1 : 1 / 1.1;
                        app_resize(&m, &app);
                        View *v = &app.view;
                        if (x >= 0 && x < old.width && y >= TOOLBAR_H &&
                            y < TOOLBAR_H + old.height) {
                            v->off_x = old.off_x + (x - view_margin_x(&old)) / (LANE_W * old.zoom)
                                       - (x - view_margin_x(v)) / (LANE_W * v->zoom);
                            v->off_y = old.off_y + (y - TOOLBAR_H - view_margin_y(&old)) / (ROW_H * old.zoom)
                                       - (y - TOOLBAR_H - view_margin_y(v)) / (ROW_H * v->zoom);
                            view_clamp(v, m.sc.extent_x, m.sc.extent_y);
                        }
                    } else {
                        app.view.off_y -= ev.wheel.y;
                        app.view.off_x -= ev.wheel.x * 0.25;
                        view_clamp(&app.view, m.sc.extent_x, m.sc.extent_y);
                    }
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           ev.button.button == SDL_BUTTON_RIGHT && !dragging) {
                    handle_node_menu(&m, &app, win, ev.button.x, ev.button.y);
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                           ev.button.button == SDL_BUTTON_LEFT) {
                    ctrl_click = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
                    dragging = ev.button.y >= (float)TOOLBAR_H;
                    moved = false;
                    down_x = last_x = ev.button.x;
                    down_y = last_y = ev.button.y;
                    map_drag = overview_hit(&m, &app.view, down_x, down_y);
                    if (map_drag) {
                        app_set_search_focus(&app, win, false);
                        moved = true;
                        overview_pan(&m.sc, &app.view, down_x, down_y, true, &map_grab);
                    }
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           ev.button.button == SDL_BUTTON_LEFT) {
                    if (dragging && map_drag)
                        overview_pan(&m.sc, &app.view, ev.button.x, ev.button.y,
                                     false, &map_grab);
                    else if (!moved && !overview_hit(&m, &app.view, ev.button.x, ev.button.y))
                        handle_click(&m, &app, win, ev.button.x,
                                     ev.button.y, ctrl_click);
                    dragging = false;
                } else if (ev.type == SDL_EVENT_MOUSE_MOTION && dragging) {
                    if (map_drag) {
                        overview_pan(&m.sc, &app.view, ev.motion.x, ev.motion.y,
                                     false, &map_grab);
                        continue;
                    }
                    if (fabsf(ev.motion.x - down_x) > 3.0f ||
                        fabsf(ev.motion.y - down_y) > 3.0f)
                        moved = true;
                    app.view.off_x -=
                        (ev.motion.x - last_x) / (LANE_W * app.view.zoom);
                    app.view.off_y -=
                        (ev.motion.y - last_y) / (ROW_H * app.view.zoom);
                    last_x = ev.motion.x;
                    last_y = ev.motion.y;
                    view_clamp(&app.view, m.sc.extent_x, m.sc.extent_y);
                }
            } while (SDL_PollEvent(&ev));
            if (app.copy_until && SDL_GetTicks() >= app.copy_until)
                app.copy_until = 0;
            bool success;
            if (app.diff_process && gitdata_diff_done(app.diff_process, &success)) {
                gitdata_diff_close(app.diff_process);
                app.diff_process = NULL;
                snprintf(app.notice, sizeof app.notice, "%s", success ?
                         "Confronto terminato" : "Errore git difftool: verifica WinMerge o diff.guitool");
            }
            if (app.update && SDL_GetThreadState(app.update) == SDL_THREAD_COMPLETE) {
                finish_update(&m, &app);
                if (drop_ready && queued_root) {
                    app_open_repo(&m, &app, win, font, queued_root);
                    free(queued_root);
                    queued_root = NULL;
                    drop_ready = false;
                }
            }
            if (!app_sync_display(win, ren, &m, &app, &dragging, &moved))
                continue;
            draw_frame(ren, font, &m, &app);
            SDL_RenderPresent(ren);
        }
    }

cleanup:
    gitdata_stop_fetch();
    gitdata_diff_close(app.diff_process);
    if (app.update)
        SDL_WaitThread(app.update, NULL);
    free(app.target_branch);
    free(app.target_remote);
    free(app.history_path);
    sb_free(&app.history_hashes);
    if (app.search_focus && win)
        SDL_StopTextInput(win);
    app.search_focus = false;
    app_clear_search_hits(&app);
    label_cache_clear(&app);
    if (model_ok)
        model_free(&m);
    free(app.repo_owned);
    free(repo_owned);
    free(queued_root);
    if (font)
        TTF_CloseFont(font);
    TTF_Quit();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
