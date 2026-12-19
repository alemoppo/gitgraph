/* test_gui_open.c - servizi SDL3 di apertura repository, senza finestra.
 *
 * Copre due punti segnalati nella review del commit che ha introdotto CLI,
 * selettore di cartelle e drag&drop:
 *   - il terzo argomento di SDL_DialogFileCallback e' l'indice del filtro,
 *     non il numero di file (qui passiamo -1 con una selezione valida);
 *   - gui_repo_root() deve risalire fino a .git senza alterare spazi,
 *     percorsi Unicode, separatori finali e radici dei volumi.
 */
#include "gui_open.h"
#include "util.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

static int g_pass;
static int g_fail;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (cond) {                                                            \
            g_pass++;                                                          \
        } else {                                                               \
            g_fail++;                                                          \
            printf("FALLITO %s:%d: ", __FILE__, __LINE__);                     \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)

static wchar_t *wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0)
        return NULL;
    wchar_t *w = xmalloc((size_t)n * sizeof *w);
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

static bool make_dir(const char *path)
{
    wchar_t *w = wide(path);
    if (!w)
        return false;
    bool ok = CreateDirectoryW(w, NULL) != 0 ||
              GetLastError() == ERROR_ALREADY_EXISTS;
    free(w);
    return ok;
}

static bool make_file(const char *path, const char *text)
{
    wchar_t *w = wide(path);
    if (!w)
        return false;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    if (text)
        WriteFile(h, text, (DWORD)strlen(text), &written, NULL);
    CloseHandle(h);
    return true;
}

static bool path_join(char *out, size_t cap, const char *a, const char *b)
{
    int n = snprintf(out, cap, "%s\\%s", a, b);
    return n > 0 && (size_t)n < cap;
}

static void remove_tree(const char *path)
{
    wchar_t *w = wide(path);
    if (!w)
        return;
    /* Rimuove solo alberi creati dal test sotto la directory di build. */
    WIN32_FIND_DATAW fd;
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%s\\*", path);
    wchar_t *wp = wide(pattern);
    HANDLE h = wp ? FindFirstFileW(wp, &fd) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
                continue;
            char child[MAX_PATH];
            int n = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1,
                                        child, sizeof child, NULL, NULL);
            if (n <= 0)
                continue;
            char full[MAX_PATH];
            if (!path_join(full, sizeof full, path, child))
                continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_tree(full);
            } else {
                wchar_t *wf = wide(full);
                if (wf) {
                    DeleteFileW(wf);
                    free(wf);
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    free(wp);
    RemoveDirectoryW(w);
    free(w);
}

static bool absolute(char *out, size_t cap, const char *path)
{
    wchar_t *w = wide(path);
    if (!w)
        return false;
    wchar_t full[MAX_PATH];
    DWORD n = GetFullPathNameW(w, MAX_PATH, full, NULL);
    free(w);
    if (n == 0 || n >= MAX_PATH)
        return false;
    return WideCharToMultiByte(CP_UTF8, 0, full, -1, out, (int)cap,
                               NULL, NULL) > 0;
}

/* GetTempPathA userebbe la code page ANSI, mentre il programma lavora in
 * UTF-8: usare la variante W e convertire. Toglie anche la barra finale. */
static bool temp_dir_utf8(char *out, size_t cap)
{
    wchar_t w[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, w);
    if (n == 0 || n >= MAX_PATH)
        return false;
    while (n > 1 && (w[n - 1] == L'\\' || w[n - 1] == L'/'))
        w[--n] = 0;
    int m = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    return m > 0 && (size_t)m < cap;
}

/* true se qualche antenato contiene .git: in quel caso il test del percorso
 * "senza alcun repo" non e' deterministico e va saltato. Usa la stessa
 * risalita di gui_repo_root, compreso il controllo sulla radice. */
static bool has_git_ancestor(const char *path)
{
    char *root = gui_find_git_root(path);
    bool found = root != NULL;
    free(root);
    return found;
}

/* Confronta il risultato con un percorso atteso dopo averlo reso assoluto:
 * i percorsi passati da CMake usano '/' e '\\' in modo misto. */
static void check_root(const char *got, const char *expected, const char *what)
{
    char norm[MAX_PATH];
    if (!absolute(norm, sizeof norm, expected)) {
        CHECK(false, "%s: percorso atteso non normalizzabile", what);
        return;
    }
    CHECK(got && strcmp(got, norm) == 0, "%s -> %s (atteso %s)",
          what, got ? got : "(null)", norm);
}

static void test_picker_result(void)
{
    char *out = (char *)0x1;
    char err[256] = "";
    const char *sel[] = { "C:\\Un repo", NULL };

    /* filter = -1: il vecchio codice con nfiles > 0 scartava la selezione. */
    bool ok = gui_picker_result(sel, -1, &out, err, sizeof err);
    CHECK(ok, "selezione con filter -1 rifiutata");
    CHECK(out && strcmp(out, sel[0]) == 0, "percorso del callback errato");
    free(out);

    out = (char *)0x1;
    err[0] = '\0';
    const char *none[] = { NULL };
    ok = gui_picker_result(none, -1, &out, err, sizeof err);
    CHECK(!ok, "annullamento segnalato come selezione");
    CHECK(out == NULL && err[0] == '\0', "annullamento: output o errore sporchi");

    out = (char *)0x1;
    err[0] = '\0';
    ok = gui_picker_result(NULL, -1, &out, err, sizeof err);
    CHECK(!ok, "errore SDL segnalato come selezione");
    CHECK(out == NULL && err[0] != '\0', "errore SDL senza messaggio");
}

static void test_parent_paths(void)
{
    char p[MAX_PATH];

    strcpy(p, "C:\\a\\b");
    CHECK(gui_parent_path(p) && strcmp(p, "C:\\a") == 0, "padre drive: %s", p);
    CHECK(!gui_parent_path(p) && strcmp(p, "C:\\") == 0, "radice drive: %s", p);

    strcpy(p, "\\\\server\\share\\a\\b");
    CHECK(gui_parent_path(p) && strcmp(p, "\\\\server\\share\\a") == 0,
          "padre UNC: %s", p);
    CHECK(!gui_parent_path(p) && strcmp(p, "\\\\server\\share") == 0,
          "radice UNC: %s", p);

    /* Il caso segnalato nella review: \\?\UNC\server\share non deve venire
     * troncato a \\?\UNC durante la risalita. */
    strcpy(p, "\\\\?\\UNC\\server\\share\\a\\b");
    CHECK(gui_parent_path(p) && strcmp(p, "\\\\?\\UNC\\server\\share\\a") == 0,
          "padre UNC estesa: %s", p);
    CHECK(!gui_parent_path(p) && strcmp(p, "\\\\?\\UNC\\server\\share") == 0,
          "radice UNC estesa: %s", p);

    /* Windows accetta anche minuscole e forme miste. */
    strcpy(p, "\\\\?\\unc\\server\\share\\a\\b");
    CHECK(gui_parent_path(p) && strcmp(p, "\\\\?\\unc\\server\\share\\a") == 0,
          "padre UNC estesa minuscola: %s", p);
    CHECK(!gui_parent_path(p) && strcmp(p, "\\\\?\\unc\\server\\share") == 0,
          "radice UNC estesa minuscola: %s", p);
    strcpy(p, "\\\\?\\Unc\\server\\share\\a");
    CHECK(!gui_parent_path(p) && strcmp(p, "\\\\?\\Unc\\server\\share") == 0,
          "radice UNC estesa mista: %s", p);

    strcpy(p, "\\\\?\\C:\\a");
    CHECK(!gui_parent_path(p) && strcmp(p, "\\\\?\\C:\\") == 0,
          "radice drive estesa: %s", p);

    strcpy(p, "C:\\a\\b\\");
    CHECK(gui_parent_path(p) && strcmp(p, "C:\\a") == 0,
          "separatore finale: %s", p);

    /* Prefisso UNC esteso senza condivisione: non inventare una radice. */
    strcpy(p, "\\\\?\\UNC\\server");
    CHECK(!gui_parent_path(p) && strcmp(p, "\\\\?\\UNC\\server") == 0,
          "UNC estesa incompleta: %s", p);

    strcpy(p, "a\\b");
    CHECK(gui_parent_path(p) && strcmp(p, "a") == 0, "padre relativo: %s", p);
    CHECK(!gui_parent_path(p), "radice relativa");
}

static void test_refcount(void)
{
    /* Schermata che esce mentre il dialogo e' ancora pendente. */
    GuiRef *r = gui_ref_new();
    CHECK(r != NULL, "gui_ref_new");
    if (!r)
        return;
    gui_ref_retain(r); /* dialogo */
    CHECK(!gui_ref_release(r), "rilascio schermata con dialogo pendente");
    CHECK(gui_ref_release(r), "rilascio callback finale");

    /* Ordine inverso: callback prima della chiusura della schermata. */
    r = gui_ref_new();
    CHECK(r != NULL, "gui_ref_new (secondo)");
    if (!r)
        return;
    gui_ref_retain(r);
    CHECK(!gui_ref_release(r), "rilascio callback prima della schermata");
    CHECK(gui_ref_release(r), "rilascio schermata finale");
}

typedef struct {
    GuiRef *ref;
    SDL_AtomicInt *last;
} RefCtx;

static int SDLCALL ref_thread(void *data)
{
    RefCtx *ctx = data;
    /* retain/release ripetuti: il riferimento del thread resta vivo per
     * tutta la durata, cosi' l'oggetto non viene liberato durante i loop. */
    for (int i = 0; i < 200; i++) {
        gui_ref_retain(ctx->ref);
        gui_ref_release(ctx->ref);
    }
    if (gui_ref_release(ctx->ref))
        SDL_AddAtomicInt(ctx->last, 1);
    return 0;
}

static void test_refcount_threads(void)
{
    GuiRef *r = gui_ref_new();
    CHECK(r != NULL, "gui_ref_new (concorrenza)");
    if (!r)
        return;
    SDL_AtomicInt last = { 0 };
    RefCtx ctx = { r, &last };
    SDL_Thread *th[4];
    const int n = (int)(sizeof th / sizeof th[0]);

    for (int i = 0; i < n; i++)
        gui_ref_retain(r); /* un riferimento per ciascun thread */
    for (int i = 0; i < n; i++)
        th[i] = SDL_CreateThread(ref_thread, "gg_ref", &ctx);
    for (int i = 0; i < n; i++) {
        int rc = 1;
        if (th[i])
            SDL_WaitThread(th[i], &rc);
        CHECK(th[i] != NULL && rc == 0, "thread di refcount %d", i);
    }
    /* Il riferimento iniziale di gui_ref_new resta al main: e' l'ultimo a
     * essere rilasciato. Conta anche lui, cosi' l'atteso e' esattamente uno. */
    if (gui_ref_release(r))
        SDL_AddAtomicInt(&last, 1);
    CHECK(SDL_GetAtomicInt(&last) == 1, "ultimo rilascio concorrente: %d",
          SDL_GetAtomicInt(&last));
}

static void test_settings(const char *base)
{
    char roaming[MAX_PATH + 32], local[MAX_PATH + 32];
    char old[MAX_PATH + 64], ini[MAX_PATH + 64];
    snprintf(roaming, sizeof roaming, "%s\\Roaming", base);
    snprintf(local, sizeof local, "%s\\Local", base);
    snprintf(old, sizeof old, "%s\\GitGraph\\settings.txt", roaming);
    snprintf(ini, sizeof ini, "%s\\GitGraph\\settings.ini", local);
    SDL_Environment *env = SDL_GetEnvironment();
    if (!SDL_SetEnvironmentVariable(env, "APPDATA", roaming, true) ||
        !SDL_SetEnvironmentVariable(env, "LOCALAPPDATA", local, true)) {
        CHECK(false, "ambiente isolato per le preferenze");
        return;
    }
    GuiSettings s;
    gui_settings_load(&s);
    CHECK(!s.separate && !s.winmerge[0] && !SDL_GetPathInfo(ini, NULL),
          "avvio senza impostazioni");

    char dir[MAX_PATH + 64];
    snprintf(dir, sizeof dir, "%s\\GitGraph", roaming);
    const char legacy[] = "1\nC:\\Strumenti \xc3\xa8\\WinMergeU.exe";
    CHECK(SDL_CreateDirectory(dir) && SDL_SaveFile(old, legacy, sizeof legacy - 1),
          "preparazione preferenze precedenti");
    gui_settings_load(&s);
    CHECK(!s.separate && !s.winmerge[0] && !SDL_GetPathInfo(ini, NULL),
          "il vecchio file deve essere ignorato senza migrazione");
    snprintf(dir, sizeof dir, "%s\\GitGraph", local);
    const char initial[] = "[Graph]\r\nCompactBranches=false\r\n\r\n"
                           "[Tools]\r\nWinMerge=C:\\Strumenti \xc3\xa8\\WinMergeU.exe\r\n";
    CHECK(SDL_CreateDirectory(dir) && SDL_SaveFile(ini, initial, sizeof initial - 1),
          "preparazione INI locale");
    gui_settings_load(&s);
    CHECK(s.separate && !strcmp(s.winmerge, "C:\\Strumenti \xc3\xa8\\WinMergeU.exe"),
          "lettura INI UTF-8");
    const char edited[] = "\xEF\xBB\xBF[Tools]\nWinMerge = C:\\A=B\\wm.exe\n"
                          "[Graph]\nCompactBranches = true\n";
    CHECK(SDL_SaveFile(ini, edited, sizeof edited - 1), "modifica INI");
    gui_settings_load(&s);
    CHECK(!s.separate && !strcmp(s.winmerge, "C:\\A=B\\wm.exe") &&
          SDL_GetPathInfo(old, NULL), "lettura INI modificato e vecchio file intatto");
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "uso: test_gui_open <build-dir> <repo-di-prova>\n");
        return 2;
    }
    const char *build = argv[1];
    const char *repo = argv[2];

    test_picker_result();
    test_parent_paths();
    test_refcount();
    test_refcount_threads();

    char root[MAX_PATH], sub[MAX_PATH], file[MAX_PATH];
    if (!absolute(root, sizeof root, repo)) {
        printf("FALLITO: percorso assoluto non ottenibile\n");
        return 2;
    }
    char *got = gui_repo_root(repo);
    CHECK(got && strcmp(got, root) == 0, "repo normale: %s != %s",
          got ? got : "(null)", root);
    free(got);

    /* Sottocartella e file interno devono risalire alla radice del repo. */
    snprintf(sub, sizeof sub, "%.200s\\src", root);
    CHECK(make_dir(sub), "creazione sottocartella");
    got = gui_find_git_root(sub);
    CHECK(got && strcmp(got, root) == 0, "avvio da sottocartella del repo");
    free(got);
    got = gui_repo_root(sub);
    CHECK(got && strcmp(got, root) == 0, "sottocartella -> %s",
          got ? got : "(null)");
    free(got);
    snprintf(file, sizeof file, "%.200s\\src\\file.txt", root);
    CHECK(make_file(file, "x"), "creazione file interno");
    got = gui_repo_root(file);
    CHECK(got && strcmp(got, root) == 0, "file interno -> %s",
          got ? got : "(null)");
    free(got);

    char base[MAX_PATH], base_norm[MAX_PATH];
    snprintf(base, sizeof base, "%.200s\\gui_open_tmp", build);
    remove_tree(base);
    if (!make_dir(base)) {
        printf("FALLITO: creazione directory temporanea\n");
        return 2;
    }
    /* gui_find_git_root() presuppone un percorso assoluto normalizzato:
     * CMake passa build con separatori misti (e su UNC potrebbe iniziare //). */
    if (!absolute(base_norm, sizeof base_norm, base)) {
        printf("FALLITO: normalizzazione directory temporanea\n");
        return 2;
    }

    /* .git come file (worktree/submodule). */
    char wt[MAX_PATH], wtgit[MAX_PATH];
    snprintf(wt, sizeof wt, "%.200s\\worktree", base_norm);
    snprintf(wtgit, sizeof wtgit, "%.200s\\.git", wt);
    CHECK(make_dir(wt) && make_file(wtgit, "gitdir: x\n"), "creazione worktree");
    got = gui_find_git_root(wt);
    check_root(got, wt, "avvio dal worktree");
    free(got);
    got = gui_repo_root(wtgit);
    check_root(got, wt, ".git file");
    free(got);

    /* Spazi legittimi nel nome, anche con virgolette esterne. */
    char sp[MAX_PATH], spgit[MAX_PATH], quoted[MAX_PATH];
    snprintf(sp, sizeof sp, "%.200s\\repo con spazi", base);
    snprintf(spgit, sizeof spgit, "%.200s\\.git", sp);
    CHECK(make_dir(sp) && make_dir(spgit), "creazione repo con spazi");
    got = gui_repo_root(sp);
    check_root(got, sp, "spazi interni");
    free(got);
    snprintf(quoted, sizeof quoted, "\"%.200s\"", sp);
    got = gui_repo_root(quoted);
    check_root(got, sp, "percorso quotato");
    free(got);

    /* Unicode: sorgente ASCII, byte UTF-8 costruiti con escape. */
    char uni[MAX_PATH], unigit[MAX_PATH];
    snprintf(uni, sizeof uni, "%.200s\\caff\xC3\xA8", base);
    snprintf(unigit, sizeof unigit, "%.200s\\.git", uni);
    CHECK(make_dir(uni) && make_dir(unigit), "creazione repo Unicode");
    got = gui_repo_root(uni);
    check_root(got, uni, "Unicode");
    free(got);

    /* Una cartella sotto l'albero di sorgenti: se c'e' un .git in un antenato
     * la risalita lo trova, altrimenti resta il percorso scelto. */
    char empty[MAX_PATH], norm_empty[MAX_PATH];
    snprintf(empty, sizeof empty, "%.200s\\senza_repo", base);
    CHECK(make_dir(empty), "creazione cartella senza repo");
    CHECK(absolute(norm_empty, sizeof norm_empty, empty), "assoluto senza repo");
    char *expected = gui_find_git_root(base_norm);
    got = gui_repo_root(empty);
    CHECK(got && strchr(got, ':') && strchr(got, '\\'),
          "percorso senza repo non assoluto: %s", got ? got : "(null)");
    check_root(got, expected ? expected : norm_empty,
               expected ? "risalita a .git antenato" : "nessun .git antenato");
    free(expected);
    free(got);

    /* Fuori da qualsiasi repository: meglio restituire il percorso scelto
     * che la radice del volume raggiunta risalendo. */
    char tmpdir[MAX_PATH], outside[MAX_PATH];
    if (temp_dir_utf8(tmpdir, sizeof tmpdir)) {
        snprintf(outside, sizeof outside, "%.180s\\gg_gui_open_no_repo", tmpdir);
        if (has_git_ancestor(tmpdir)) {
            /* Runner con .git in un antenato: il comportamento atteso cambia. */
            printf("SKIP senza alcun repo: .git in un antenato di %s\n", tmpdir);
        } else {
            remove_tree(outside);
            CHECK(make_dir(outside), "creazione cartella fuori dal repo");
            got = gui_find_git_root(outside);
            CHECK(!got, "avvio fuori dal repo: atteso selettore");
            free(got);
            got = gui_repo_root(outside);
            check_root(got, outside, "senza alcun repo");
            free(got);
            remove_tree(outside);
        }
    }

    /* Radice del volume: non deve diventare "C:" (directory corrente del
     * drive) ne' essere alterata dalla risalita. */
    char drive[4] = { 'C', ':', '\\', '\0' };
    if (getenv("SystemDrive") && strlen(getenv("SystemDrive")) >= 2) {
        drive[0] = getenv("SystemDrive")[0];
        drive[1] = ':';
    }
    got = gui_repo_root(drive);
    CHECK(got && strcmp(got, drive) == 0, "radice del volume -> %s",
          got ? got : "(null)");
    free(got);

    test_settings(base_norm);
    remove_tree(base);
    printf("test_gui_open: %d passati, %d falliti\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
