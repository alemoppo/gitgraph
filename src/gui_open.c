/* gui_open.c - normalizzazione dei percorsi e risultato del selettore SDL3.
 *
 * Solo Windows: la conversione UTF-8/UTF-16 usa le API W, come gitdata.c.
 */
#include "gui_open.h"
#include "util.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

bool gui_picker_result(const char *const *filelist, int filter, char **out,
                       char *err, size_t err_size)
{
    /* SDL passa l'indice del filtro selezionato (oppure -1). Qui non ci sono
     * filtri: usarlo come conteggio scarterebbe una selezione valida. */
    (void)filter;
    *out = NULL;
    if (!filelist) {
        if (err && err_size)
            snprintf(err, err_size, "errore nella finestra di selezione");
        return false;
    }
    if (!filelist[0] || !*filelist[0])
        return false; /* annullato: ne' errore ne' percorso */
    *out = xstrdup(filelist[0]);
    return true;
}

static char *gui_path_join(const char *dir, const char *name)
{
    size_t a = strlen(dir), b = strlen(name);
    bool sep = a > 0 && (dir[a - 1] == '/' || dir[a - 1] == '\\');
    char *p = xmalloc(a + (sep ? 0 : 1) + b + 1);
    memcpy(p, dir, a);
    if (!sep)
        p[a++] = '\\';
    memcpy(p + a, name, b + 1);
    return p;
}

static wchar_t *gui_utf8_to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0)
        return NULL;
    wchar_t *w = xmalloc((size_t)n * sizeof(wchar_t));
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

static char *gui_wide_to_utf8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0)
        return NULL;
    char *s = xmalloc((size_t)n);
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL) <= 0) {
        free(s);
        return NULL;
    }
    return s;
}

static char *gui_absolute_path(const char *path)
{
    wchar_t *w = gui_utf8_to_wide(path);
    if (!w)
        return NULL;
    DWORD need = GetFullPathNameW(w, 0, NULL, NULL);
    free(w);
    if (need == 0)
        return NULL;
    wchar_t *full = xmalloc((size_t)need * sizeof(wchar_t));
    w = gui_utf8_to_wide(path);
    if (!w) {
        free(full);
        return NULL;
    }
    GetFullPathNameW(w, need, full, NULL);
    free(w);
    char *utf8 = gui_wide_to_utf8(full);
    free(full);
    return utf8;
}

static bool is_sep(char c)
{
    return c == '\\' || c == '/';
}

/* Toglie l'ultimo componente, preservando la radice del volume. Riporta
 * false quando p e' gia' la radice, dopo averla scritta in p. */
static bool gui_parent(char *p)
{
    size_t n = strlen(p);
    while (n > 1 && is_sep(p[n - 1]))
        n--;
    size_t start = n;
    while (start > 0 && !is_sep(p[start - 1]))
        start--;
    if (start == 0)
        return false;
    size_t slash = start - 1;

    /* C:\... (o C:/...). La radice e' "C:\": non trasformarla in "C:". */
    bool extended = n >= 4 && p[0] == '\\' && p[1] == '\\' &&
                    p[2] == '?' && p[3] == '\\';
    size_t drive = extended ? 4 : 0;
    if (n >= drive + 3 && p[drive + 1] == ':' &&
        is_sep(p[drive + 2])) {
        if (slash <= drive + 2) {
            p[drive + 3] = '\0';
            return false;
        }
        p[slash] = '\0';
        return true;
    }

    /* UNC \\server\share\...: la radice condivisa e' \\server\share. */
    if (n >= 2 && p[0] == '\\' && p[1] == '\\') {
        size_t k = 2;
        while (k < n && !is_sep(p[k]))
            k++;
        if (k < n)
            k++;
        while (k < n && !is_sep(p[k]))
            k++;
        if (slash <= k) {
            p[k] = '\0';
            return false;
        }
        p[slash] = '\0';
        return true;
    }

    p[slash] = '\0';
    return *p != '\0';
}

char *gui_repo_root(const char *raw)
{
    if (!raw)
        return NULL;
    size_t n = strlen(raw);
    /* Solo una coppia di virgolette esterne bilanciate: gli spazi fanno
     * parte del percorso e non vanno toccati. */
    if (n >= 2 && ((raw[0] == '"' && raw[n - 1] == '"') ||
                   (raw[0] == '\'' && raw[n - 1] == '\''))) {
        raw++;
        n -= 2;
    }
    if (n == 0)
        return NULL;

    char *trimmed = xstrndup(raw, n);
    char *abs = gui_absolute_path(trimmed);
    free(trimmed);
    if (!abs)
        return NULL;

    SDL_PathInfo info;
    if (SDL_GetPathInfo(abs, &info) && info.type == SDL_PATHTYPE_FILE) {
        char *slash = strrchr(abs, '\\');
        char *slash_fwd = strrchr(abs, '/');
        if (slash_fwd && (!slash || slash_fwd > slash))
            slash = slash_fwd;
        /* Se il file e' alla radice, gui_parent() lascia abs su "C:\\": non
         * interrompere, cosi' il controllo successivo esamina la radice. */
        if (slash)
            (void)gui_parent(abs);
    }
    for (;;) {
        char *git = gui_path_join(abs, ".git");
        bool found = SDL_GetPathInfo(git, &info);
        free(git);
        if (found)
            return abs;
        if (!gui_parent(abs)) {
            /* ultimo controllo sulla radice del volume appena raggiunta */
            char *git_root = gui_path_join(abs, ".git");
            found = SDL_GetPathInfo(git_root, &info);
            free(git_root);
            return abs;
        }
    }
}
