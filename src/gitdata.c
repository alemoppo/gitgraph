/* gitdata.c - vedi gitdata.h
 *
 * Implementazione Windows: git viene eseguito con CreateProcessW (nessuna
 * shell), stdout/stderr catturati tramite pipe lette in modo non bloccante.
 * Prototipo: adatto a repository di test e uso interattivo.
 */
#ifdef _WIN32

#include "gitdata.h"

#include "util.h"

#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GG_ERR_MAX 1024

static volatile LONG closing;
void gitdata_stop_fetch(void)
{
    InterlockedExchange(&closing, 1);
}

/* ---------- esecuzione di processi ---------- */

/* Accoda un argomento alla command line, applicando le regole di quoting
 * del runtime C di Windows: le barre inverse prima di una virgoletta (o prima
 * della virgoletta di chiusura) vengono raddoppiate, cosi' un percorso che
 * termina con "\" non "mangia" la virgoletta. Gli argomenti vuoti sono
 * quotati; il resto passa invariato. */
static void append_arg(StrBuf *sb, const char *arg, bool is_program_path)
{
    if (sb->len)
        sb_append(sb, " ");
    /* il percorso del programma e' sempre quotato: forma robusta quando
     * contiene spazi o caratteri speciali */
    bool need_quote = (*arg == '\0') || (is_program_path && strchr(arg, '\\') != NULL);
    for (const char *p = arg; *p && !need_quote; p++) {
        if (*p == ' ' || *p == '\t' || *p == '"')
            need_quote = true;
    }
    if (!need_quote) {
        sb_append(sb, arg);
        return;
    }
    sb_append(sb, "\"");
    const char *p = arg;
    while (*p) {
        size_t bs = 0;
        while (*p == '\\') {
            bs++;
            p++;
        }
        if (*p == '"' || *p == '\0') {
            size_t n = bs * 2 + (*p == '"' ? 1 : 0);
            for (size_t i = 0; i < n; i++)
                sb_appendn(sb, "\\", 1);
            if (*p == '"') {
                sb_appendn(sb, "\"", 1);
                p++;
            }
        } else {
            for (size_t i = 0; i < bs; i++)
                sb_appendn(sb, "\\", 1);
            sb_appendn(sb, p, 1);
            p++;
        }
    }
    sb_append(sb, "\"");
}

void gitdata_build_cmdline(const char *const *argv, char *out, size_t out_size)
{
    StrBuf sb;
    sb_init(&sb);
    for (size_t i = 0; argv[i]; i++)
        append_arg(&sb, argv[i], i == 0);
    snprintf(out, out_size, "%s", sb.data);
    sb_free(&sb);
}

static wchar_t *utf8_to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0)
        return NULL;
    wchar_t *w = xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static char *wide_to_utf8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0)
        return NULL;
    char *s = xmalloc((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

bool git_path_to_utf8(const wchar_t *w, char *out, size_t out_size, size_t *need)
{
    if (need)
        *need = 0;
    if (!w || !out)
        return false;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0)
        return false;
    if (need)
        *need = (size_t)n;
    if ((size_t)n > out_size)
        return false; /* non entra: out non viene toccato, nemmeno in parte */
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL) <= 0)
        return false;
    return true;
}

/* Thread di lettura: consuma una pipe fino alla chiusura. Con un thread per
 * pipe non esiste attesa reciproca: se una pipe si riempie mentre l'altra
 * viene letta, l'altra la drena subito, quindi il figlio non si blocca mai in
 * scrittura (il classico deadlock delle due pipe).
 *
 * `failed` distingue la fine normale (pipe chiusa o rotta, cioe' lo scrittore
 * e' uscito) da un vero errore di lettura: nel secondo caso l'output raccolto
 * sarebbe incompleto e va segnalato. */
typedef struct {
    HANDLE pipe;
    StrBuf *out;
    bool failed;
    size_t limit;
} PipeReader;

static DWORD WINAPI pipe_reader(LPVOID param)
{
    PipeReader *r = (PipeReader *)param;
    for (;;) {
        char tmp[65536];
        DWORD got = 0;
        if (!ReadFile(r->pipe, tmp, sizeof tmp, &got, NULL)) {
            DWORD e = GetLastError();
            if (e != ERROR_BROKEN_PIPE && e != ERROR_HANDLE_EOF)
                r->failed = true; /* lettura fallita: output incompleto */
            break;                /* pipe chiusa o rotta: fine */
        }
        if (got == 0)
            break; /* scrittore chiuso: EOF */
        if (r->out->len < r->limit) {
            size_t left = r->limit - r->out->len;
            sb_appendn(r->out, tmp, got < left ? got : left);
        }
    }
    return 0;
}

/* Aggancio per i test: se impostato sostituisce la creazione del thread di
 * lettura, cosi' da esercitare il percorso in cui la lettura concorrente non e'
 * disponibile (ritornando NULL si simula il fallimento di CreateThread).
 * NULL ripristina il comportamento normale. */
static GitdataReaderThreadHook g_reader_hook = NULL;

void gitdata_set_reader_thread_hook(GitdataReaderThreadHook hook)
{
    g_reader_hook = hook;
}

static HANDLE start_reader(PipeReader *r)
{
    if (g_reader_hook)
        return (HANDLE)g_reader_hook(r);
    return CreateThread(NULL, 0, pipe_reader, r, 0, NULL);
}

/* Messaggio d'errore (err puo' essere NULL). */
static void set_err(char *err, size_t err_size, const char *fmt, ...)
{
    if (!err || err_size == 0)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, err_size, fmt, ap);
    va_end(ap);
}

/* Chiude un handle se valido (usata sui percorsi di errore). */
static void close_if(HANDLE h)
{
    if (h && h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
}

/* Raccoglie il processo e chiude tutti gli handle: usata su ogni percorso di
 * uscita, cosi' nessun handle resta aperto e il figlio non resta attivo. */
static void reap_child(PROCESS_INFORMATION *pi)
{
    if (pi->hProcess) {
        WaitForSingleObject(pi->hProcess, INFINITE);
        CloseHandle(pi->hThread);
        CloseHandle(pi->hProcess);
        pi->hThread = NULL;
        pi->hProcess = NULL;
    }
}

/* Percorso assoluto di git.exe, risolto una sola volta e riusato.
 *
 * Perche' non basta passare "git" a CreateProcessW con lpApplicationName NULL:
 * in quel caso Windows cerca il programma anche nella directory corrente, e il
 * repository predefinito e' proprio la directory corrente, quindi un git.exe
 * piazzato nella radice del repository verrebbe eseguito al posto del vero.
 * Qui invece si percorrono le voci del PATH, se ne scelgono solo quelle
 * assolute (quindi mai ".", mai una voce relativa, mai la directory corrente;
 * le virgolette e gli spazi ai bordi che alcuni installer scrivono non sono
 * parte del percorso) e per ognuna si costruisce il candidato con
 * git_path_candidate, prendendo il primo git.exe esistente. */
static char g_git_path[GG_PATH_UTF8_MAX];
static bool g_git_searched;

/* estremi utili della voce: le virgolette (comode degli installer) e gli
 * spazi estremi non sono parte del percorso e vanno tolti prima di giudicare
 * la voce; le barre finali restano (la voce termina sempre su una
 * directory): non vanno replicate quando si costruisce il nome del file */
static void git_path_trimmed(const wchar_t *entry, size_t len, size_t *start,
                             size_t *end)
{
    size_t s = 0, e = len;
    while (s < e && (entry[s] == L'"' || entry[s] == L' '))
        s++;
    while (e > s && (entry[e - 1] == L'"' || entry[e - 1] == L' '))
        e--;
    *start = s;
    *end = e;
}

bool git_path_entry_is_usable(const wchar_t *entry, size_t entry_len)
{
    size_t s, e;
    git_path_trimmed(entry, entry_len, &s, &e);
    entry += s;
    size_t len = e - s;
    if (len == 0 || entry[0] == L'.')
        return false; /* vuota, ".", ".." o una relativa che inizia col punto */
    if (entry[0] == L'\\' && len > 1 && entry[1] == L'\\')
        return true; /* percorso UNC: assoluto */
    if (len < 3)
        return false;
    return (entry[1] == L':' && (entry[2] == L'\\' || entry[2] == L'/'));
}

bool git_path_candidate(const wchar_t *entry, size_t entry_len,
                        wchar_t *out, size_t out_size)
{
    if (!out || out_size == 0)
        return false;
    size_t s, e;
    git_path_trimmed(entry, entry_len, &s, &e);
    entry += s;
    size_t len = e - s;
    if (!git_path_entry_is_usable(entry, len))
        return false;
    /* la voce (e' pur sempre una directory, magari con la barra finale:
     * "C:\Git\cmd\" o addirittura la radice del drive "C:\") piu' "git.exe",
     * aggiungendo la barra di separazione solo se manca */
    bool con_barra = len > 0 && (entry[len - 1] == L'\\' || entry[len - 1] == L'/');
    size_t sep_len = con_barra ? 0 : 1;
    /* la voce + la barra + "git.exe" (7 + NUL) devono entrare per intero */
    if (len + sep_len + 9 > out_size)
        return false;
    memcpy(out, entry, len * sizeof(wchar_t));
    if (con_barra) {
        if (out[len - 1] == L'/')
            out[len - 1] = L'\\'; /* separatore in stile Unix: barra Windows */
    } else {
        out[len++] = L'\\';
    }
    memcpy(out + len, L"git.exe", 8 * sizeof(wchar_t)); /* 7 caratteri + NUL */
    return true;
}

/* Copia in out il percorso di git gia' risolto. Un percorso UTF-8 puo' essere
 * piu' lungo (in byte) del limite MAX_PATH sui code unit UTF-16: se non entra
 * si segnala un errore chiaro invece di consegnare un percorso troncato. */
static bool copy_git_path(char *out, size_t out_size, char *err, size_t err_size)
{
    size_t need = strlen(g_git_path) + 1;
    if (need > out_size) {
        set_err(err, err_size,
                "percorso di git non rappresentabile nel buffer: servono %zu "
                "byte, disponibili %zu", need, out_size);
        return false;
    }
    memcpy(out, g_git_path, need);
    return true;
}

/* Risolve git.exe in un percorso assoluto. Ritorna false se non e' stato
 * trovato in nessuna voce assoluta del PATH, o se il percorso non entra nel
 * buffer out: in entrambi i casi lascia in err un messaggio esplicito. */
static bool resolve_git_path(char *out, size_t out_size, char *err, size_t err_size)
{
    if (g_git_searched) {
        if (!g_git_path[0])
            goto not_found;
        return copy_git_path(out, out_size, err, err_size);
    }
    g_git_searched = true;
    g_git_path[0] = '\0';

    wchar_t path[32768];
    DWORD n = GetEnvironmentVariableW(L"PATH", path, (DWORD)(sizeof path / sizeof path[0]));
    if (n == 0 || n >= sizeof path / sizeof path[0])
        goto not_found;

    const wchar_t *p = path;
    while (*p) {
        const wchar_t *sep = wcschr(p, L';');
        size_t len = sep ? (size_t)(sep - p) : wcslen(p);
        wchar_t candidate[MAX_PATH];
        if (len > 0 && len < MAX_PATH &&
            git_path_candidate(p, len, candidate, MAX_PATH)) {
            DWORD attr = GetFileAttributesW(candidate);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                size_t need = 0;
                if (git_path_to_utf8(candidate, g_git_path, sizeof g_git_path,
                                     &need))
                    break;
                /* con la dimensione giusta non accade (il candidato e' al piu'
                 * MAX_PATH code unit UTF-16, quindi al piu' 780 byte UTF-8):
                 * se accadesse, meglio un errore esplicito di un troncamento */
                set_err(err, err_size,
                        "percorso di git troppo lungo: servono %zu byte, il "
                        "buffer ne ha %zu", need, sizeof g_git_path);
                return false;
            }
        }
        if (!sep)
            break;
        p = sep + 1;
    }
    if (!g_git_path[0])
        goto not_found;
    return copy_git_path(out, out_size, err, err_size);

not_found:
    set_err(err, err_size,
            "git non trovato nel PATH (cercato solo in voci assolute)");
    return false;
}

/* Esegue `argv` (argv[0] = programma, es. "git"; terminato da NULL).
 * Cattura stdout e stderr.
 *
 * Ritorna true quando l'output e' stato raccolto per intero (il codice di
 * uscita del processo finisce in exit_code, anche se diverso da zero).
 * Ritorna false, senza lasciare processi sospesi ne' handle aperti, se:
 *  - il processo non e' partito;
 *  - non si e' potuto creare un thread per pipe: in questo caso il figlio viene
 *    terminato e raccolto, le pipe svuotate fino alla fine e l'errore
 *    segnalato, invece di attendere una lettura che non puo' avvenire;
 *  - la lettura di una pipe e' fallita (output incompleto). */
bool gitdata_capture(const char *const *argv, StrBuf *out, StrBuf *errout,
                     int *exit_code, char *err, size_t err_size)
{
    return gitdata_capture_preview(argv, out, errout, exit_code, err, err_size, SIZE_MAX);
}

bool gitdata_capture_preview(const char *const *argv, StrBuf *out, StrBuf *errout,
                             int *exit_code, char *err, size_t err_size, size_t limit)
{
    if (exit_code)
        *exit_code = -1;

    /* Programma da eseguire: se e' "git", viene risolto una volta sola in un
     * percorso assoluto (mai la directory corrente), passato come
     * lpApplicationName e citato, quotato, in testa alla riga di comando. */
    char app[GG_PATH_UTF8_MAX];
    const char *app_arg = argv[0];
    bool is_git = argv[0] && _stricmp(argv[0], "git") == 0;
    if (is_git) {
        if (!resolve_git_path(app, sizeof app, err, err_size))
            return false;
        app_arg = app;
    } else {
        /* un percorso UTF-8 puo' superare MAX_PATH byte: anche qui niente
         * troncamenti silenziosi */
        const char *prog = argv[0] ? argv[0] : "";
        size_t plen = strlen(prog) + 1;
        if (plen > sizeof app) {
            set_err(err, err_size,
                    "percorso del programma non rappresentabile nel buffer: "
                    "servono %zu byte, disponibili %zu", plen, sizeof app);
            return false;
        }
        memcpy(app, prog, plen);
        app_arg = app;
    }

    StrBuf cmdline;
    sb_init(&cmdline);
    append_arg(&cmdline, app_arg, true);
    for (size_t i = 1; argv[i]; i++)
        append_arg(&cmdline, argv[i], false);
    wchar_t *wcmd = utf8_to_wide(cmdline.data);
    sb_free(&cmdline);
    if (!wcmd) {
        set_err(err, err_size, "conversione della riga di comando fallita");
        return false;
    }
    wchar_t *wapp = NULL;
    if (is_git) {
        /* percorso assoluto gia' risolto: e' lui il lpApplicationName */
        wapp = utf8_to_wide(app);
        if (!wapp) {
            set_err(err, err_size, "conversione del percorso del programma fallita");
            free(wcmd);
            return false;
        }
    }

    SECURITY_ATTRIBUTES sa = {0};
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;

    HANDLE out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL;
    if (!CreatePipe(&out_r, &out_w, &sa, 0) ||
        !CreatePipe(&err_r, &err_w, &sa, 0)) {
        DWORD e = GetLastError();
        set_err(err, err_size, "CreatePipe fallita (errore %lu)", (unsigned long)e);
        /* chiude anche le pipe create solo in parte */
        close_if(out_r);
        close_if(out_w);
        close_if(err_r);
        close_if(err_w);
        free(wcmd);
        return false;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, 0, NULL);

    STARTUPINFOW si = {0};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul_in != INVALID_HANDLE_VALUE ? nul_in : GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = out_w;
    si.hStdError = err_w;

    PROCESS_INFORMATION pi = {0};
    /* lpApplicationName esplicito: niente ricerca nella directory corrente */
    bool fetch = is_git && argv[1] && !strcmp(argv[1], "-C") &&
                 argv[2] && argv[3] && !strcmp(argv[3], "fetch");
    HANDLE job = fetch ? CreateJobObjectW(NULL, NULL) : NULL;
    BOOL ok = (!fetch || job) && CreateProcessW(wapp, wcmd, NULL, NULL, TRUE,
              CREATE_NO_WINDOW | (fetch ? CREATE_SUSPENDED : 0), NULL, NULL, &si, &pi);
    DWORD spawn_err = ok ? 0 : GetLastError();
    if (ok && job && (!AssignProcessToJobObject(job, pi.hProcess) ||
                      ResumeThread(pi.hThread) == (DWORD)-1)) {
        spawn_err = GetLastError();
        TerminateProcess(pi.hProcess, 1);
        reap_child(&pi);
        ok = FALSE;
    }
    free(wapp);
    free(wcmd);
    CloseHandle(out_w);
    CloseHandle(err_w);
    close_if(nul_in);

    if (!ok) {
        close_if(job);
        close_if(out_r);
        close_if(err_r);
        if (spawn_err == ERROR_FILE_NOT_FOUND || spawn_err == ERROR_PATH_NOT_FOUND)
            set_err(err, err_size, "%s non trovato nel PATH (risolto in '%s')",
                    is_git ? "git" : "programma", app);
        else
            set_err(err, err_size, "avvio di '%s' fallito (errore %lu)", app,
                    (unsigned long)spawn_err);
        return false;
    }

    /* Un thread per pipe: nessuna attesa reciproca, quindi nessun blocco
     * quando una delle due pipe si riempie. */
    PipeReader ro = { out_r, out, false, limit };
    PipeReader re = { err_r, errout, false, SIZE_MAX };
    HANDLE to = start_reader(&ro);
    HANDLE te = start_reader(&re);

    if (!to || !te) {
        /* Senza lettura concorrente non si puo' attendere: il figlio potrebbe
         * restare bloccato su una pipe piena mentre l'altra non viene letta.
         * Viene quindi terminato e raccolto, le due pipe vengono svuotate fino
         * alla fine (il produttore e' morto, quindi non possono piu' bloccare)
         * e l'errore viene segnalato: meglio un errore esplicito che un
         * output troncato usato come se fosse completo. */
        DWORD thread_err = GetLastError();
        if (job)
            TerminateJobObject(job, 1);
        else
            TerminateProcess(pi.hProcess, 1);
        close_if(job);
        WaitForSingleObject(pi.hProcess, INFINITE);
        if (to)
            WaitForSingleObject(to, INFINITE); /* il figlio e' morto: arriva a EOF */
        else
            pipe_reader(&ro);
        if (te)
            WaitForSingleObject(te, INFINITE);
        else
            pipe_reader(&re);
        close_if(to);
        close_if(te);
        close_if(out_r);
        close_if(err_r);
        reap_child(&pi);
        set_err(err, err_size,
                "lettura di git non disponibile (thread di lettura non creato, "
                "errore %lu): il processo e' stato terminato",
                (unsigned long)thread_err);
        return false;
    }

    HANDLE both[2] = { to, te };
    bool wait_ok = true;
    if (job) {
        HANDLE all[] = {to, te, pi.hProcess};
        while (WaitForMultipleObjects(3, all, TRUE, 100) == WAIT_TIMEOUT) {
            if (InterlockedCompareExchange(&closing, 0, 0)) {
                TerminateJobObject(job, 1);
                break;
            }
        }
        CloseHandle(job);
    }
    if (WaitForMultipleObjects(2, both, TRUE, INFINITE) == WAIT_FAILED) {
        /* i thread vanno comunque raccolti prima di chiudere le pipe: attesa
         * individuale e segnalazione del fallimento */
        WaitForSingleObject(to, INFINITE);
        WaitForSingleObject(te, INFINITE);
        wait_ok = false;
    }
    close_if(to);
    close_if(te);
    close_if(out_r);
    close_if(err_r);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (exit_code)
        *exit_code = (int)code;
    reap_child(&pi);

    if (!wait_ok) {
        set_err(err, err_size, "attesa dei thread di lettura fallita (errore %lu)",
                (unsigned long)GetLastError());
        return false;
    }
    if (ro.failed || re.failed) {
        set_err(err, err_size, "lettura dell'output di git incompleta");
        return false;
    }
    return true;
}

/* Esegue `git`. args = argomenti dopo "git". */
static bool run_git(const char *const *args, StrBuf *out, StrBuf *errout,
                    int *exit_code, char *err, size_t err_size)
{
    const char *argv[64];
    size_t n = 0;
    argv[n++] = "git";
    for (size_t i = 0; args[i] && n < 62; i++)
        argv[n++] = args[i];
    argv[n] = NULL;
    return gitdata_capture(argv, out, errout, exit_code, err, err_size);
}

/* Prima riga non vuota di un buffer, ripulita per il messaggio d'errore. */
static void first_line(const char *s, char *dst, size_t dst_size)
{
    if (!dst || !dst_size)
        return;
    size_t i = 0;
    while (s && s[i] && s[i] != '\r' && s[i] != '\n' && i + 1 < dst_size) {
        dst[i] = s[i];
        i++;
    }
    dst[i] = '\0';
    if (i == 0)
        snprintf(dst, dst_size, "errore sconosciuto");
}

bool gitdata_update(const char *repo, bool with_pull, char *err, size_t err_size)
{
    const char *fetch[] = { "-C", repo, "fetch", "--quiet", NULL };
    const char *pull[] = { "-C", repo, "merge", "--quiet", "--ff-only",
                           "--no-autostash", "--no-overwrite-ignore", "@{upstream}", NULL };
    StrBuf so, se;
    sb_init(&so);
    sb_init(&se);
    bool ok = true;
    for (int step = 0; step < (with_pull ? 2 : 1); ++step) {
        if (InterlockedCompareExchange(&closing, 0, 0)) {
            ok = false;
            break;
        }
        int code;
        char detail[1024] = "";
        sb_clear(&so);
        sb_clear(&se);
        bool ran = run_git(step ? pull : fetch, &so, &se, &code, detail, sizeof detail);
        if (!ran || code != 0) {
            if (ran) {
                const char *msg = se.len ? se.data : so.data;
                /* Git antepone talvolta piu' righe di suggerimenti. */
                const char *fatal = msg ? strstr(msg, "\nfatal: ") : NULL;
                first_line(fatal ? fatal + 1 : msg, detail, sizeof detail);
            }
            set_err(err, err_size, "%s: %s", step ? "Update" : "Fetch", detail);
            ok = false;
            break;
        }
    }
    sb_free(&so);
    sb_free(&se);
    return ok;
}

/* ---------- parsing ---------- */

static void strip_trailing_newlines(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

static bool is_hex_hash(const char *s, size_t len)
{
    if (len < 7 || len > 128)
        return false;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    }
    return true;
}

bool gitdata_go_here(const char *repo, const char *hash, const char *branch,
                     const char *remote, char *err, size_t err_size)
{
    size_t len = hash ? strlen(hash) : 0;
    if (!repo || !*repo || (len != 40 && len != 64) || !is_hex_hash(hash, len) ||
        (branch && (!*branch || *branch == '-')) || (remote && (!branch || !*remote))) {
        set_err(err, err_size, "Go here: destinazione non valida");
        return false;
    }
    const char *status[] = {"-C", repo, "status", "--porcelain=v1",
                            "--untracked-files=no", "--ignore-submodules=none", NULL};
    StrBuf upstream;
    sb_init(&upstream);
    if (branch) {
        sb_append(&upstream, remote ? "refs/remotes/" : "refs/heads/");
        sb_append(&upstream, remote ? remote : branch);
    }
    const char *go[13] = {"-C", repo, "switch", "--no-overwrite-ignore",
                          "--no-recurse-submodules", "--no-guess"};
    size_t n = 6;
    if (remote) {
        go[n++] = "--track";
        go[n++] = "-c";
        go[n++] = branch;
    } else if (!branch) {
        go[n++] = "--detach";
    }
    go[n++] = "--";
    go[n] = remote ? upstream.data : branch ? branch : hash;
    StrBuf out, errors;
    sb_init(&out);
    sb_init(&errors);
    bool ok = false;
    const char *verify[] = {"-C", repo, "rev-parse", "--verify", upstream.data, NULL};
    for (int step = 0; step < 3; step++) {
        if (step == 1 && !branch)
            continue;
        int code;
        sb_clear(&out);
        sb_clear(&errors);
        if (!run_git(step == 0 ? status : step == 1 ? verify : go,
                     &out, &errors, &code, err, err_size))
            break;
        if (code != 0) {
            char detail[220];
            first_line(errors.len ? errors.data : out.data, detail, sizeof detail);
            set_err(err, err_size, "Go here: %s", detail);
            break;
        }
        if (!step && out.len) {
            set_err(err, err_size, "Go here: modifiche locali presenti. Esegui commit o stash prima di cambiare commit.");
            break;
        }
        if (step == 1) {
            strip_trailing_newlines(out.data);
            if (strcmp(out.data, hash)) {
                set_err(err, err_size, "Go here: branch cambiato. Aggiorna il grafo e riprova.");
                break;
            }
        }
        ok = step == 2;
    }
    sb_free(&upstream);
    sb_free(&out);
    sb_free(&errors);
    return ok;
}

void *gitdata_diff_start(const char *repo, const char *left, const char *right,
                         const char *winmerge, char *err, size_t err_size)
{
    size_t len = left ? strlen(left) : 0;
    if (!right || (len != 40 && len != 64) || strlen(right) != len ||
        !is_hex_hash(left, len) || !is_hex_hash(right, len) || !strcmp(left, right)) {
        set_err(err, err_size, "Seleziona due commit diversi");
        return NULL;
    }
    const char *check[] = {"-C", repo, "diff", "--quiet", "--no-ext-diff",
                           "--no-textconv", left, right, "--", NULL};
    const char *config[] = {"-C", repo, "config", "--get-regexp",
                            "^diff\\.(guitool|tool)$", NULL};
    StrBuf out, errors;
    sb_init(&out);
    sb_init(&errors);
    int code;
    HANDLE process = NULL;
    if (!run_git(check, &out, &errors, &code, err, err_size))
        goto done;
    if (code != 1) {
        if (code == 0)
            set_err(err, err_size, "Nessuna differenza tra i due commit");
        else
            first_line(errors.data, err, err_size);
        goto done;
    }
    sb_clear(&out);
    sb_clear(&errors);
    if (!run_git(config, &out, &errors, &code, err, err_size))
        goto done;
    if (code != 0 && code != 1) {
        first_line(errors.data, err, err_size);
        goto done;
    }

    /* run_git ha gia' risolto git.exe. Nessuna pipe da tenere aperta:
     * Git gestisce le cartelle temporanee anche se GitGraph viene chiuso. */
    bool custom = winmerge && *winmerge;
    const char *args[] = {"-C", repo, "difftool", "--dir-diff", "--no-prompt",
                          "--trust-exit-code",
                          "--no-symlinks", !custom && code == 0 ? "--gui" : "--tool=winmerge",
                          left, right, "--", NULL};
    StrBuf cmd;
    sb_init(&cmd);
    append_arg(&cmd, g_git_path, true);
    if (custom) {
        StrBuf option;
        sb_init(&option);
        sb_append(&option, "difftool.winmerge.path=");
        sb_append(&option, winmerge);
        for (char *p = option.data; *p; p++)
            if (*p == '\\')
                *p = '/';
        append_arg(&cmd, "-c", false);
        append_arg(&cmd, option.data, false);
        sb_free(&option);
    }
    for (size_t i = 0; args[i]; i++)
        append_arg(&cmd, args[i], false);
    wchar_t *exe = utf8_to_wide(g_git_path);
    wchar_t *line = utf8_to_wide(cmd.data);
    sb_free(&cmd);
    STARTUPINFOW si = {0};
    si.cb = sizeof si;
    /* Gli script di Git for Windows richiedono descrittori validi anche
     * quando il chiamante e' un'applicazione senza console. */
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = si.hStdOutput = si.hStdError = nul;
    PROCESS_INFORMATION pi;
    if (!exe || !line)
        set_err(err, err_size, "Percorso non valido per git difftool");
    else if (nul == INVALID_HANDLE_VALUE ||
             !CreateProcessW(exe, line, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                             NULL, NULL, &si, &pi))
        set_err(err, err_size, "Avvio git difftool fallito (%lu)", GetLastError());
    else {
        CloseHandle(pi.hThread);
        process = pi.hProcess;
    }
    close_if(nul);
    free(exe);
    free(line);
done:
    sb_free(&out);
    sb_free(&errors);
    return process;
}

bool gitdata_diff_done(void *process, bool *success)
{
    if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT)
        return false;
    DWORD code;
    *success = GetExitCodeProcess(process, &code) && code == 0;
    return true;
}

void gitdata_diff_close(void *process)
{
    close_if(process);
}

static bool parse_commits(const StrBuf *raw, GitData *d, char *err, size_t err_size)
{
    /* Il flusso e' una sequenza di record di 5 campi separati da NUL
     * (H, P, an, ct, B), ciascun record terminato da un NUL aggiuntivo (-z).
     * Il messaggio %B puo' contenere NUL? No: git non ammette NUL nei commit. */
    const char *p = raw->data;
    const char *end = raw->data + raw->len;

    size_t cap = 64;
    d->commits = xmalloc(cap * sizeof(GitCommit));
    d->commit_count = 0;

    while (p < end) {
        const char *fields[5];
        size_t lens[5];
        for (int f = 0; f < 5; f++) {
            fields[f] = p;
            const char *nul = memchr(p, '\0', (size_t)(end - p));
            if (!nul) {
                /* l'ultimo record puo' non avere il NUL di terminazione */
                if (f == 4) {
                    lens[f] = (size_t)(end - p);
                    p = end;
                    break;
                }
                set_err(err, err_size, "output di git log troncato (campo %d)", f);
                return false;
            }
            lens[f] = (size_t)(nul - p);
            p = nul + 1;
        }
        if (lens[0] == 0 || !is_hex_hash(fields[0], lens[0])) {
            /* puo' capitare solo per l'eventuale NUL finale: salta */
            if (lens[0] == 0 && p >= end)
                break;
            set_err(err, err_size, "output di git log inatteso (campo hash non esadecimale)");
            return false;
        }
        if (d->commit_count == cap) {
            cap *= 2;
            d->commits = xrealloc(d->commits, cap * sizeof(GitCommit));
        }
        GitCommit *c = &d->commits[d->commit_count++];
        memset(c, 0, sizeof *c);
        c->hash = xstrndup(fields[0], lens[0]);
        c->author = xstrndup(fields[2], lens[2]);
        c->date = (int64_t)strtoll(fields[3], NULL, 10);
        c->message = xstrndup(fields[4], lens[4]);
        strip_trailing_newlines(c->message);

        /* genitori: hash separati da spazi */
        size_t pcap = 4;
        c->parents = xmalloc(pcap * sizeof(char *));
        const char *q = fields[1];
        const char *qend = fields[1] + lens[1];
        while (q < qend) {
            while (q < qend && *q == ' ')
                q++;
            const char *tok = q;
            while (q < qend && *q != ' ')
                q++;
            if (q > tok) {
                if (c->parent_count == pcap) {
                    pcap *= 2;
                    c->parents = xrealloc(c->parents, pcap * sizeof(char *));
                }
                c->parents[c->parent_count++] = xstrndup(tok, (size_t)(q - tok));
            }
        }
    }
    return true;
}

/* Confronto un prefisso su un campo delimitato da lunghezza: i nomi dei ref
 * non vengono copiati in un array fisso, quindi devono essere esaminati con
 * la loro lunghezza reale. */
static bool ref_has_prefix(const char *name, size_t len, const char *prefix)
{
    size_t plen = strlen(prefix);
    return len >= plen && memcmp(name, prefix, plen) == 0;
}

static bool parse_refs(const StrBuf *raw, GitData *d, char *err, size_t err_size)
{
    /* Una riga per ref, campi separati da NUL:
     * refname, symref, objecttype, objectname, *objectname, upstream, *objecttype */
    size_t cap = 32;
    d->refs = xmalloc(cap * sizeof(GitRef));
    d->ref_count = 0;

    const char *p = raw->data;
    const char *end = raw->data + raw->len;
    while (p < end) {
        const char *line_end = memchr(p, '\n', (size_t)(end - p));
        if (!line_end)
            line_end = end;
        const char *fields[7] = {0};
        size_t lens[7] = {0};
        const char *q = p;
        for (int f = 0; f < 7 && q <= line_end; f++) {
            fields[f] = q;
            const char *nul = memchr(q, '\0', (size_t)(line_end - q));
            if (!nul) {
                /* ultimo campo: termina a fine riga, non con NUL */
                lens[f] = (size_t)(line_end - q);
                break;
            }
            lens[f] = (size_t)(nul - q);
            q = nul + 1;
        }
        p = line_end < end ? line_end + 1 : end;

        const char *refname = fields[0];
        size_t refname_len = lens[0];
        if (!refname || refname_len == 0)
            continue;

        bool has_symref = fields[1] && lens[1] > 0;
        const char *objtype = fields[2] ? fields[2] : "";
        size_t objtype_len = lens[2];
        const char *objname = fields[3];
        size_t objname_len = lens[3];
        const char *peeled = fields[4];
        size_t peeled_len = lens[4];

        RefKind kind;
        const char *short_name = NULL;
        size_t short_len = 0;
        if (ref_has_prefix(refname, refname_len, "refs/heads/")) {
            kind = REF_LOCAL_BRANCH;
            short_name = refname + 11;
            short_len = refname_len - 11;
        } else if (ref_has_prefix(refname, refname_len, "refs/remotes/")) {
            if (has_symref)
                continue; /* es. origin/HEAD: riferimento simbolico */
            kind = REF_REMOTE_BRANCH;
            short_name = refname + 13;
            short_len = refname_len - 13;
        } else if (ref_has_prefix(refname, refname_len, "refs/tags/")) {
            kind = REF_TAG;
            short_name = refname + 10;
            short_len = refname_len - 10;
        } else {
            continue;
        }
        if (short_len == 0)
            continue;
        if (!objname || objname_len == 0 || !is_hex_hash(objname, objname_len))
            continue;

        /* Per i tag annotati vale l'oggetto dereferenziato; se il tag punta a
         * qualcosa che non e' un commit lo si ignora (fuori dal grafo). */
        const char *target = objname;
        size_t target_len = objname_len;
        if (kind == REF_TAG) {
            if (objtype_len == 3 && strncmp(objtype, "tag", 3) == 0) {
                if (!peeled || peeled_len == 0 || !is_hex_hash(peeled, peeled_len))
                    continue;
                if (!((lens[6] == 6 && !memcmp(fields[6], "commit", 6)) ||
                      (lens[6] == 3 && !memcmp(fields[6], "tag", 3))))
                    continue;
                target = peeled;
                target_len = peeled_len;
            } else if (objtype_len == 6 && strncmp(objtype, "commit", 6) == 0) {
                /* tag leggero */
            } else {
                continue; /* tree/blob */
            }
        }

        if (d->ref_count == cap) {
            cap *= 2;
            d->refs = xrealloc(d->refs, cap * sizeof(GitRef));
        }
        GitRef *r = &d->refs[d->ref_count++];
        memset(r, 0, sizeof *r);
        r->name = xstrndup(short_name, short_len);
        r->full_name = xstrndup(refname, refname_len);
        r->target = xstrndup(target, target_len);
        if (kind == REF_LOCAL_BRANCH && lens[5])
            r->upstream = xstrndup(fields[5], lens[5]);
        if (kind == REF_TAG) {
            r->tag_object = xstrndup(objname, objname_len);
            /* *objectname rimuove un solo livello. Interroga Git per i
             * soli tag annidati, mantenendo l'oggetto esterno per delete. */
            if (lens[6] == 3 && !memcmp(fields[6], "tag", 3)) {
                char revision[140];
                snprintf(revision, sizeof revision, "%s^{commit}", r->tag_object);
                const char *args[] = {"-C", d->repo_path, "rev-parse", "--verify", revision, NULL};
                StrBuf so, se;
                sb_init(&so);
                sb_init(&se);
                int code;
                bool ok = run_git(args, &so, &se, &code, err, err_size);
                sb_free(&se);
                if (!ok) {
                    sb_free(&so);
                    return false;
                }
                if (so.len)
                    strip_trailing_newlines(so.data);
                if (code || !so.len || !is_hex_hash(so.data, strlen(so.data))) {
                    /* Un tag annidato puo' anche terminare su un blob/tree. */
                    sb_free(&so);
                    free(r->name);
                    free(r->full_name);
                    free(r->target);
                    free(r->tag_object);
                    --d->ref_count;
                    continue;
                }
                free(r->target);
                r->target = so.data;
            }
        }
        r->kind = kind;
        r->is_head = false;
    }
    return true;
}

/* ---------- API ---------- */

/* Costruisce la mappa hash->indice e risolve gli hash dei genitori in indici,
 * una sola volta dopo il parsing: la deduzione dei branch lavora poi solo su
 * indici (nessuna scansione lineare). */
static void build_indexes(GitData *d)
{
    d->by_hash = strmap_new();
    for (size_t i = 0; i < d->commit_count; i++)
        strmap_put(d->by_hash, d->commits[i].hash, (void *)(uintptr_t)(i + 1));
    for (size_t i = 0; i < d->commit_count; i++) {
        GitCommit *c = &d->commits[i];
        c->parent_idx = xmalloc((c->parent_count ? c->parent_count : 1) * sizeof(size_t));
        for (size_t k = 0; k < c->parent_count; k++) {
            void *v = strmap_get(d->by_hash, c->parents[k]);
            c->parent_idx[k] = v ? (size_t)(uintptr_t)v - 1 : (size_t)-1;
        }
    }
}

size_t gitdata_find_commit(const GitData *d, const char *hash)
{
    if (!d->by_hash || !hash)
        return (size_t)-1;
    void *v = strmap_get(d->by_hash, hash);
    return v ? (size_t)(uintptr_t)v - 1 : (size_t)-1;
}

void gitdata_short_hash(const char *hash, size_t n, char out[16])
{
    size_t len = strlen(hash);
    if (n > 12)
        n = 12;
    if (n > len)
        n = len;
    memcpy(out, hash, n);
    out[n] = '\0';
}

static char *repo_argument(const char *path)
{
    wchar_t *win = NULL;
    if (path && *path) {
        win = utf8_to_wide(path);
    } else {
        DWORD need = GetCurrentDirectoryW(0, NULL);
        wchar_t *cwd = xmalloc((size_t)need * sizeof(wchar_t));
        GetCurrentDirectoryW(need, cwd);
        win = cwd;
    }
    if (!win)
        return NULL;
    DWORD need = GetFullPathNameW(win, 0, NULL, NULL);
    wchar_t *full = xmalloc((size_t)need * sizeof(wchar_t));
    GetFullPathNameW(win, need, full, NULL);
    free(win);
    char *utf8 = wide_to_utf8(full);
    free(full);
    return utf8;
}

static void free_partial(GitData *d)
{
    for (size_t i = 0; i < d->commit_count; i++) {
        GitCommit *c = &d->commits[i];
        free(c->hash);
        for (size_t k = 0; k < c->parent_count; k++)
            free(c->parents[k]);
        free(c->parents);
        free(c->parent_idx);
        free(c->author);
        free(c->message);
    }
    free(d->commits);
    for (size_t i = 0; i < d->ref_count; i++) {
        free(d->refs[i].name);
        free(d->refs[i].full_name);
        free(d->refs[i].target);
        free(d->refs[i].tag_object);
        free(d->refs[i].upstream);
    }
    free(d->refs);
    free(d->head_branch);
    free(d->head_hash);
    free(d->repo_path);
    strmap_free(d->by_hash);
    memset(d, 0, sizeof *d);
}

static bool load_data(GitData *out, const char *path, bool refs_only, char *err, size_t err_size)
{
    memset(out, 0, sizeof *out);
    char errbuf[GG_ERR_MAX] = {0};
    char firstl[256];

    char *repo = repo_argument(path);
    if (!repo) {
        set_err(err, err_size, "percorso del repository non valido");
        return false;
    }
    out->repo_path = repo;

    StrBuf so, se;
    sb_init(&so);
    sb_init(&se);
    int code = 0;

    /* 1. validazione: il percorso e' un repository git? */
    if (!refs_only) {
        const char *args[] = {"-C", repo, "rev-parse", "--git-dir", NULL};
        sb_clear(&so);
        sb_clear(&se);
        if (!run_git(args, &so, &se, &code, errbuf, sizeof errbuf)) {
            set_err(err, err_size, "%s", errbuf);
            goto fail;
        }
        if (code != 0) {
            first_line(se.data, firstl, sizeof firstl);
            set_err(err, err_size, "'%s' non e' un repository git valido: %s",
                     repo, firstl);
            goto fail;
        }
    }

    /* 2. branch corrente (assente se HEAD e' scollegata).
     * Non usare --short: se esiste anche un tag con lo stesso nome, alcune
     * versioni di Git restituiscono "heads/main" invece di "main". Il ref
     * completo e' inequivocabile e lo normalizziamo qui. */
    {
        const char *args[] = {"-C", repo, "symbolic-ref", "-q", "HEAD", NULL};
        sb_clear(&so);
        sb_clear(&se);
        if (!run_git(args, &so, &se, &code, errbuf, sizeof errbuf)) {
            set_err(err, err_size, "%s", errbuf);
            goto fail;
        }
        if (code == 0 && so.len > 0) {
            strip_trailing_newlines(so.data);
            if (strncmp(so.data, "refs/heads/", 11) == 0)
                out->head_branch = xstrdup(so.data + 11);
            else
                out->head_branch = xstrdup(so.data);
        }
    }

    /* 3. hash di HEAD (assente in repo senza commit) */
    {
        const char *args[] = {"-C", repo, "rev-parse", "--verify", "--quiet", "HEAD", NULL};
        sb_clear(&so);
        sb_clear(&se);
        if (!run_git(args, &so, &se, &code, errbuf, sizeof errbuf)) {
            set_err(err, err_size, "%s", errbuf);
            goto fail;
        }
        if (code == 0 && so.len > 0) {
            strip_trailing_newlines(so.data);
            out->head_hash = xstrdup(so.data);
        }
    }

    /* 4. riferimenti */
    {
        const char *args[] = {
            "-C", repo, "for-each-ref",
            "--format=%(refname)%00%(symref)%00%(objecttype)%00%(objectname)%00%(*objectname)%00%(upstream)%00%(*objecttype)",
            "refs/heads", "refs/remotes", "refs/tags", NULL};
        sb_clear(&so);
        sb_clear(&se);
        if (!run_git(args, &so, &se, &code, errbuf, sizeof errbuf)) {
            set_err(err, err_size, "%s", errbuf);
            goto fail;
        }
        if (code != 0) {
            first_line(se.data, firstl, sizeof firstl);
            set_err(err, err_size, "git for-each-ref fallito: %s", firstl);
            goto fail;
        }
        if (!parse_refs(&so, out, err, err_size))
            goto fail;
    }

    /* 5. commit: git log --branches --tags --remotes HEAD (senza --all,
     *    che includerebbe refs/stash), ordinati topologicamente. */
    if (!refs_only) {
        const char *args[16];
        size_t n = 0;
        args[n++] = "--no-optional-locks";
        args[n++] = "-c";
        args[n++] = "i18n.logOutputEncoding=UTF-8";
        args[n++] = "-C";
        args[n++] = repo;
        args[n++] = "log";
        args[n++] = "--no-show-signature";
        args[n++] = "--branches";
        args[n++] = "--tags";
        args[n++] = "--remotes";
        if (out->head_hash)
            args[n++] = "HEAD";
        args[n++] = "--topo-order";
        args[n++] = "-z";
        args[n++] = "--pretty=format:%H%x00%P%x00%an%x00%ct%x00%B";
        args[n++] = "--";
        args[n] = NULL;

        sb_clear(&so);
        sb_clear(&se);
        if (!run_git(args, &so, &se, &code, errbuf, sizeof errbuf)) {
            set_err(err, err_size, "%s", errbuf);
            goto fail;
        }
        if (code != 0) {
            first_line(se.data, firstl, sizeof firstl);
            set_err(err, err_size, "git log fallito: %s", firstl);
            goto fail;
        }
        if (!parse_commits(&so, out, err, err_size))
            goto fail;
        build_indexes(out);
    }

    /* 6. marcatura HEAD sui branch locali */
    if (out->head_branch) {
        for (size_t i = 0; i < out->ref_count; i++) {
            GitRef *r = &out->refs[i];
            if (r->kind == REF_LOCAL_BRANCH && strcmp(r->name, out->head_branch) == 0)
                r->is_head = true;
        }
    }

    sb_free(&so);
    sb_free(&se);
    return true;

fail:
    sb_free(&so);
    sb_free(&se);
    free_partial(out);
    if (err && err_size)
        err[err_size - 1] = '\0';
    return false;
}

bool gitdata_load(GitData *out, const char *path, char *err, size_t err_size)
{
    return load_data(out, path, false, err, err_size);
}

void gitdata_free(GitData *d)
{
    free_partial(d);
}

/* Le notifiche di Windows includono anche index e file di lock. Prima
 * di ricostruire il grafo confrontiamo soltanto HEAD e i riferimenti. */
struct GitWatch {
    HANDLE dirs[2];
    wchar_t *config;
    FILETIME stamp;
    ULONGLONG next_check;
};

static FILETIME config_stamp(const wchar_t *path)
{
    WIN32_FILE_ATTRIBUTE_DATA attr;
    FILETIME missing = {0};
    return path && GetFileAttributesExW(path, GetFileExInfoStandard, &attr)
         ? attr.ftLastWriteTime : missing;
}

GitWatch *gitwatch_open(const char *repo)
{
    GitWatch *w = xcalloc(1, sizeof *w);
    StrBuf out, errors;
    sb_init(&out);
    sb_init(&errors);
    sb_appendf(&out, "%s/graph.cfg", repo);
    w->config = utf8_to_wide(out.data);
    w->stamp = config_stamp(w->config);
    sb_clear(&out);
    const char *args[] = {"-C", repo, "rev-parse", "--path-format=absolute",
                          "--git-dir", "--git-common-dir", NULL};
    int code;
    char err[128];
    if (run_git(args, &out, &errors, &code, err, sizeof err) && !code) {
        char *dir = out.data;
        for (int i = 0; i < 2 && dir && *dir; ++i) {
            char *end = strchr(dir, '\n');
            if (end) *end++ = '\0';
            strip_trailing_newlines(dir);
            if (i && !strcmp(out.data, dir)) break;
            wchar_t *path = utf8_to_wide(dir);
            if (path) {
                w->dirs[i] = FindFirstChangeNotificationW(path, TRUE,
                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                    FILE_NOTIFY_CHANGE_LAST_WRITE);
                free(path);
            }
            dir = end;
        }
    }
    sb_free(&out);
    sb_free(&errors);
    return w;
}

static bool same_string(const char *a, const char *b)
{
    return a && b ? !strcmp(a,b) : a == b;
}

bool gitwatch_changed(GitWatch *w, const GitData *loaded)
{
    if (!w) return false;
    ULONGLONG now = GetTickCount64();
    bool check = now >= w->next_check;
    for (int i = 0; i < 2; ++i) {
        HANDLE h = w->dirs[i];
        if (!h || h == INVALID_HANDLE_VALUE || WaitForSingleObject(h, 0) != WAIT_OBJECT_0)
            continue;
        check = true;
        if (!FindNextChangeNotification(h)) {
            FindCloseChangeNotification(h);
            w->dirs[i] = NULL;
        }
    }
    FILETIME stamp = config_stamp(w->config);
    if (CompareFileTime(&stamp, &w->stamp)) return true;
    if (!check) return false;
    /* Recupero anche notifiche perse, filesystem senza supporto o clone
     * cambiato fra il caricamento iniziale e l'apertura degli handle. */
    w->next_check = now + (w->dirs[0] && w->dirs[0] != INVALID_HANDLE_VALUE ? 60000 : 5000);
    GitData current;
    char err[256];
    if (!load_data(&current, loaded->repo_path, true, err, sizeof err)) {
        w->next_check = now + 5000;
        return false;
    }
    bool changed = !same_string(current.head_hash, loaded->head_hash) ||
                   !same_string(current.head_branch, loaded->head_branch) ||
                   current.ref_count != loaded->ref_count;
    for (size_t i = 0; !changed && i < current.ref_count; ++i) {
        const GitRef *a = &current.refs[i], *b = &loaded->refs[i];
        changed = strcmp(a->full_name, b->full_name) || strcmp(a->target, b->target) ||
                  !same_string(a->tag_object, b->tag_object) ||
                  !same_string(a->upstream, b->upstream);
    }
    gitdata_free(&current);
    return changed;
}

void gitwatch_close(GitWatch *w)
{
    if (!w) return;
    for (int i = 0; i < 2; ++i)
        if (w->dirs[i] && w->dirs[i] != INVALID_HANDLE_VALUE)
            FindCloseChangeNotification(w->dirs[i]);
    free(w->config);
    free(w);
}

#else /* !_WIN32 */

#error "gitgraph: prototipo Windows-only (gitdata.c richiede Win32)"

#endif
