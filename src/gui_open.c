/* gui_open.c - normalizzazione dei percorsi e risultato del selettore SDL3.
 *
 * Solo Windows: la conversione UTF-8/UTF-16 usa le API W, come gitdata.c.
 */
#include "gui_open.h"
#include "settings_ids.h"
#include "util.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#endif

static HWND native_window(SDL_Window *win)
{
    return SDL_GetPointerProperty(SDL_GetWindowProperties(win),
                                  SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
}

static wchar_t *gui_utf8_to_wide(const char *s);

GuiAction gui_node_menu(SDL_Window *win, bool can_diff,
                        const char *const *names, size_t count, size_t *selected)
{
    *selected = 0;
    HWND hwnd = native_window(win);
    POINT p;
    if (!hwnd || !GetCursorPos(&p))
        return GUI_CANCEL;
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return GUI_CANCEL;
    AppendMenuW(menu, MF_STRING, GUI_COPY, L"Copy");
    if (count > 1) {
        HMENU choices = CreatePopupMenu();
        if (choices && AppendMenuW(menu, MF_POPUP, (UINT_PTR)choices, L"Go here")) {
            for (size_t i = 0; i < count; i++) {
                char *escaped = xmalloc(2 * strlen(names[i]) + 1);
                char *dst = escaped;
                for (const char *p = names[i]; *p; p++) {
                    if (*p == '&')
                        *dst++ = '&';
                    *dst++ = *p;
                }
                *dst = '\0';
                wchar_t *label = gui_utf8_to_wide(escaped);
                if (label)
                    AppendMenuW(choices, MF_STRING, 100 + i, label);
                free(label);
                free(escaped);
            }
        } else if (choices) {
            DestroyMenu(choices);
        }
    } else {
        AppendMenuW(menu, MF_STRING, GUI_GO_HERE, L"Go here");
    }
    if (can_diff)
        AppendMenuW(menu, MF_STRING, GUI_DIFF, L"Check for modifications...");
    int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                p.x, p.y, 0, hwnd, NULL);
    DestroyMenu(menu);
    if (chosen >= 100 && (size_t)(chosen - 100) < count) {
        *selected = (size_t)(chosen - 100);
        return GUI_GO_HERE;
    }
    return (GuiAction)chosen;
}

static char *gui_path_join(const char *dir, const char *name);

static char *settings_file(bool create)
{
    const char *root = SDL_getenv("LOCALAPPDATA");
    if (!root || !*root)
        return NULL;
    char *dir = gui_path_join(root, "GitGraph");
    char *path = (!create || SDL_CreateDirectory(dir))
        ? gui_path_join(dir, "settings.ini") : NULL;
    free(dir);
    return path;
}

static bool settings_save(const GuiSettings *s)
{
    char *path = settings_file(true);
    if (!path)
        return false;
    char buf[sizeof s->winmerge + 80];
    SDL_snprintf(buf, sizeof buf, "[Graph]\r\nCompactBranches=%s\r\n\r\n"
                 "[Tools]\r\nWinMerge=%s\r\n", s->separate ? "false" : "true", s->winmerge);
    char *tmp = NULL;
    SDL_asprintf(&tmp, "%s.%lu.tmp", path, (unsigned long)GetCurrentProcessId());
    bool ok = tmp && SDL_SaveFile(tmp, buf, strlen(buf)) && SDL_RenamePath(tmp, path);
    if (!ok && tmp)
        SDL_RemovePath(tmp);
    SDL_free(tmp);
    free(path);
    return ok;
}

static char *trim_ini(char *p)
{
    p += strspn(p, " \t");
    size_t n = strlen(p);
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
        p[--n] = '\0';
    return p;
}

static void parse_settings(GuiSettings *s, char *buf)
{
    if (!strncmp(buf, "\xEF\xBB\xBF", 3))
        buf += 3;
    char *state = NULL, *section = "";
    for (char *line = SDL_strtok_r(buf, "\r\n", &state); line;
         line = SDL_strtok_r(NULL, "\r\n", &state)) {
        char *key = trim_ini(line);
        if (*key == '[') {
            section = key;
            continue;
        }
        char *eq = strchr(key, '=');
        if (!eq)
            continue;
        *eq = '\0';
        key = trim_ini(key);
        char *value = trim_ini(eq + 1);
        if (!SDL_strcasecmp(section, "[Graph]") && !SDL_strcasecmp(key, "CompactBranches")) {
            s->separate = !SDL_strcasecmp(value, "false") || !strcmp(value, "0");
        } else if (!SDL_strcasecmp(section, "[Tools]") && !SDL_strcasecmp(key, "WinMerge") &&
                   strlen(value) < sizeof s->winmerge) {
            SDL_strlcpy(s->winmerge, value, sizeof s->winmerge);
        }
    }
}

void gui_settings_load(GuiSettings *s)
{
    memset(s, 0, sizeof *s);
    char *path = settings_file(false);
    if (!path)
        return;
    char *buf = SDL_LoadFile(path, NULL);
    if (buf)
        parse_settings(s, buf);
    SDL_free(buf);
    free(path);
}

static INT_PTR CALLBACK settings_proc(HWND dlg, UINT msg, WPARAM w, LPARAM l)
{
    wchar_t file[MAX_PATH] = {0};
    GuiSettings *s = (GuiSettings *)GetWindowLongPtrW(dlg, DWLP_USER);
    if (msg == WM_INITDIALOG) {
        s = (GuiSettings *)l;
        SetWindowLongPtrW(dlg, DWLP_USER, l);
        CheckRadioButton(dlg, IDC_REUSE, IDC_SEPARATE, s->separate ? IDC_SEPARATE : IDC_REUSE);
        MultiByteToWideChar(CP_UTF8, 0, s->winmerge, -1, file, MAX_PATH);
        SendDlgItemMessageW(dlg, IDC_WINMERGE, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
        SetDlgItemTextW(dlg, IDC_WINMERGE, file);
        return TRUE;
    }
    if (msg != WM_COMMAND)
        return FALSE;
    switch (LOWORD(w)) {
    case IDC_BROWSE: {
        OPENFILENAMEW of = {0};
        of.lStructSize = sizeof of;
        of.hwndOwner = dlg;
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.lpstrFilter = L"WinMerge (*.exe)\0*.exe\0";
        of.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&of))
            SetDlgItemTextW(dlg, IDC_WINMERGE, file);
        return TRUE;
    }
    case IDOK: {
        GuiSettings next = {0};
        next.separate = IsDlgButtonChecked(dlg, IDC_SEPARATE) == BST_CHECKED;
        GetDlgItemTextW(dlg, IDC_WINMERGE, file, MAX_PATH);
        if (*file) {
            DWORD attr = GetFileAttributesW(file);
            size_t len = wcslen(file);
            if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) ||
                len < 5 || _wcsicmp(file + len - 4, L".exe") ||
                !((file[1] == ':' && (file[2] == '\\' || file[2] == '/')) ||
                  (file[0] == '\\' && file[1] == '\\')) ||
                !WideCharToMultiByte(CP_UTF8, 0, file, -1, next.winmerge,
                                     sizeof next.winmerge, NULL, NULL)) {
                MessageBoxW(dlg, L"Select an existing executable using its full path.",
                            L"WinMerge", MB_ICONWARNING);
                return TRUE;
            }
        }
        if (!settings_save(&next)) {
            MessageBoxW(dlg, L"Could not save settings.", L"GitGraph", MB_ICONERROR);
            return TRUE;
        }
        *s = next;
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    case IDCANCEL:
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

bool gui_settings_edit(SDL_Window *win, GuiSettings *settings)
{
    return DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_SETTINGS),
                           native_window(win), settings_proc, (LPARAM)settings) == IDOK;
}

bool gui_picker_result(const char *const *filelist, int filter, char **out,
                       char *err, size_t err_size)
{
    /* SDL passa l'indice del filtro selezionato (oppure -1). Qui non ci sono
     * filtri: usarlo come conteggio scarterebbe una selezione valida. */
    (void)filter;
    *out = NULL;
    if (!filelist) {
        if (err && err_size) {
            const char *detail = SDL_GetError();
            if (detail && *detail)
                snprintf(err, err_size, "errore nella finestra di selezione: %s",
                         detail);
            else
                snprintf(err, err_size, "errore nella finestra di selezione");
        }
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
    if (need == 0) {
        free(w);
        return NULL;
    }
    wchar_t *full = xmalloc((size_t)need * sizeof(wchar_t));
    DWORD got = GetFullPathNameW(w, need, full, NULL);
    free(w);
    if (got == 0 || got >= need) {
        free(full);
        return NULL;
    }
    char *utf8 = gui_wide_to_utf8(full);
    free(full);
    return utf8;
}

static bool is_sep(char c)
{
    return c == '\\' || c == '/';
}

static void trim_seps(char *p, size_t min)
{
    size_t n = strlen(p);
    while (n > min && is_sep(p[n - 1]))
        p[--n] = '\0';
}

/* Salta server e condivisione partendo da un indice dato. */
static size_t unc_root_end(const char *p, size_t n, size_t k)
{
    while (k < n && !is_sep(p[k]))
        k++;
    if (k < n)
        k++;
    while (k < n && !is_sep(p[k]))
        k++;
    return k;
}

/* Toglie l'ultimo componente, preservando la radice del volume. Riporta
 * false quando il risultato e' la radice (sia che p lo fosse gia', sia che
 * ci si arrivi risalendo), true quando e' stato rimosso un componente. */
bool gui_parent_path(char *p)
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

    /* C:\... (o C:/...), anche nella forma estesa \\?\C:\. La radice e'
     * "C:\" / "\\?\C:\": non trasformarla in "C:" / "\\?\C:". */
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

    /* UNC estesa \\?\UNC\server\share: la radice e' \\?\UNC\server\share,
     * non \\?\UNC (che non identifica alcuna condivisione). */
    /* Windows accetta \\?\unc\ e forme miste: il confronto deve essere
     * case-insensitive, altrimenti si cade nel ramo UNC normale e la radice
     * diventa \\?\unc invece di \\?\unc\server\share. */
    if (extended && n >= 8 && SDL_strncasecmp(p + 4, "UNC\\", 4) == 0) {
        size_t k = unc_root_end(p, n, 8);
        if (slash <= k) {
            p[k] = '\0';
            trim_seps(p, 8);
            return false;
        }
        p[slash] = '\0';
        return true;
    }

    /* UNC normale \\server\share\...: la radice condivisa e' \\server\share. */
    if (n >= 2 && p[0] == '\\' && p[1] == '\\') {
        size_t k = unc_root_end(p, n, 2);
        if (slash <= k) {
            p[k] = '\0';
            trim_seps(p, 2);
            return false;
        }
        p[slash] = '\0';
        return true;
    }

    p[slash] = '\0';
    return *p != '\0';
}

struct GuiRef {
    SDL_Mutex *lock;
    int count;
};

GuiRef *gui_ref_new(void)
{
    SDL_Mutex *lock = SDL_CreateMutex();
    if (!lock)
        return NULL;
    GuiRef *r = xcalloc(1, sizeof *r);
    r->lock = lock;
    r->count = 1; /* riferimento del creatore */
    return r;
}

void gui_ref_retain(GuiRef *r)
{
    SDL_LockMutex(r->lock);
    r->count++;
    SDL_UnlockMutex(r->lock);
}

bool gui_ref_release(GuiRef *r)
{
    SDL_LockMutex(r->lock);
    bool last = --r->count == 0;
    SDL_UnlockMutex(r->lock);
    if (last) {
        SDL_DestroyMutex(r->lock);
        free(r);
    }
    return last;
}

char *gui_find_git_root(const char *abs)
{
    if (!abs)
        return NULL;
    char *p = xstrdup(abs);
    SDL_PathInfo info;
    for (;;) {
        char *git = gui_path_join(p, ".git");
        bool found = SDL_GetPathInfo(git, &info);
        free(git);
        /* Il controllo viene fatto anche sulla radice: gui_parent_path()
         * riporta false quando il risultato e' la radice, che puo' essere
         * proprio il repository. */
        if (found)
            return p;
        if (!gui_parent_path(p)) {
            free(p);
            return NULL;
        }
    }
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

    char *original = xstrdup(abs);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(abs, &info) && info.type == SDL_PATHTYPE_FILE) {
        char *slash = strrchr(abs, '\\');
        char *slash_fwd = strrchr(abs, '/');
        if (slash_fwd && (!slash || slash_fwd > slash))
            slash = slash_fwd;
        /* Se il file e' alla radice, gui_parent_path() lascia abs su "C:\\":
         * non interrompere, cosi' il controllo successivo esamina la radice. */
        if (slash)
            (void)gui_parent_path(abs);
    }
    char *found = gui_find_git_root(abs);
    free(abs);
    if (found) {
        free(original);
        return found;
    }
    /* Nessun repository: meglio mostrare all'utente il percorso che ha
     * scelto, non la radice del volume raggiunta dalla risalita. */
    return original;
}
