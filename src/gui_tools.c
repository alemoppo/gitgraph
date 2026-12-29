/* Dialoghi modali Win32: il modello rimane valido fino a EndDialog. */
#include "gui_tools.h"
#include "gui_open.h"
#include "gui_search.h"
#include "repo_tools.h"
#include "settings_ids.h"
#include <SDL3/SDL.h>
#include <windows.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const GitData *data;
    size_t commit;
    char *text;
    StrBuf records;
    int dialog;
} Tools;

static void put(HWND dlg, int id, const char *text)
{
    wchar_t *s = gui_utf8_to_wide(text);
    if (s) SetDlgItemTextW(dlg, id, s);
    free(s);
}

static char *get(HWND dlg, int id)
{
    int n = GetWindowTextLengthW(GetDlgItem(dlg, id)) + 1;
    wchar_t *s = xcalloc((size_t)n, sizeof *s);
    GetDlgItemTextW(dlg, id, s, n);
    char *value = gui_wide_to_utf8(s);
    free(s);
    return value ? value : xstrdup("");
}

static void show_error(HWND dlg, const char *message)
{
    wchar_t *s = gui_utf8_to_wide(message);
    MessageBoxW(dlg, s ? s : L"Git error", L"GitGraph", MB_ICONERROR);
    free(s);
}

static void add_item(HWND dlg, const char *text, size_t index)
{
    wchar_t *s = gui_utf8_to_wide(text);
    if (!s) return;
    LRESULT row = SendDlgItemMessageW(dlg, IDC_ITEMS, LB_ADDSTRING, 0, (LPARAM)s);
    if (row >= 0)
        SendDlgItemMessageW(dlg, IDC_ITEMS, LB_SETITEMDATA, row, (LPARAM)index);
    free(s);
}

static size_t selected(HWND dlg)
{
    LRESULT row = SendDlgItemMessageW(dlg, IDC_ITEMS, LB_GETCURSEL, 0, 0);
    return row < 0 ? SIZE_MAX :
        (size_t)SendDlgItemMessageW(dlg, IDC_ITEMS, LB_GETITEMDATA, row, 0);
}

static void preview(HWND dlg, Tools *t)
{
    size_t pos = selected(dlg);
    if (pos >= t->records.len) return;
    const char *record = t->records.data + pos;
    if (record[0] == '?') {
        put(dlg, IDC_PREVIEW, "Untracked file. No version in the index.");
        return;
    }
    StrBuf view, patch;
    sb_init(&view);
    sb_init(&patch);
    for (int i = 0; i < 2; ++i) {
        if (record[i] == ' ') continue;
        sb_append(&view, i ? "WORKING TREE\r\n" : "STAGED\r\n");
        repo_diff(t->data->repo_path, record + 3, !i, &patch);
        for (size_t j = 0; j < patch.len && view.len < 512 * 1024; ++j) {
            if (patch.data[j] == '\n' && (!j || patch.data[j-1] != '\r'))
                sb_append(&view, "\r");
            sb_appendn(&view, patch.data + j, 1);
        }
        if (view.len >= 512 * 1024) {
            sb_append(&view, "\r\n[Preview truncated]");
            break;
        }
        sb_append(&view, "\r\n");
    }
    put(dlg, IDC_PREVIEW, view.data);
    sb_free(&patch);
    sb_free(&view);
}

static void changes(HWND dlg, Tools *t)
{
    SendDlgItemMessageW(dlg, IDC_ITEMS, LB_RESETCONTENT, 0, 0);
    bool ok = repo_status(t->data->repo_path, &t->records);
    EnableWindow(GetDlgItem(dlg, IDC_HISTORY), ok && t->records.len);
    if (!ok || !t->records.len) {
        put(dlg, IDC_PREVIEW, ok ? "Working tree clean." : t->records.data);
        return;
    }
    for (size_t pos = 0; pos < t->records.len;) {
        const char *s = t->records.data + pos;
        size_t len = strlen(s);
        if (len >= 4) add_item(dlg, s, pos);
        pos += len + 1;
    }
    SendDlgItemMessageW(dlg, IDC_ITEMS, LB_SETCURSEL, 0, 0);
    preview(dlg, t);
}

static void browse(HWND dlg, const char *repo)
{
    wchar_t *root = gui_utf8_to_wide(repo);
    wchar_t *path = xcalloc(32768, sizeof *path);
    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = dlg;
    ofn.lpstrInitialDir = root;
    ofn.lpstrFile = path;
    ofn.nMaxFile = 32768;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&ofn))
        SetDlgItemTextW(dlg, IDC_PATH, path);
    free(root);
    free(path);
}

static void search(HWND dlg, Tools *t)
{
    const int ids[] = {IDC_AUTHOR, IDC_MESSAGE, IDC_SINCE, IDC_UNTIL};
    const char *keys[] = {"author:", "message:", "since:", "until:"};
    StrBuf q;
    sb_init(&q);
    for (int i = 0; i < 4; ++i) {
        char *value = get(dlg, ids[i]);
        if (*value) {
            if (q.len) sb_append(&q, " ");
            sb_append(&q, keys[i]);
            sb_append(&q, "\"");
            for (const char *p = value; *p; ++p) {
                if (*p == '"' || *p == '\\') sb_append(&q, "\\");
                sb_appendn(&q, p, 1);
            }
            sb_append(&q, "\"");
        }
        free(value);
    }
    GuiQuery filters;
    if (q.len >= 128)
        show_error(dlg, "Ricerca troppo lunga (max 127 byte).");
    else if (!gui_query_parse(q.data, &filters))
        show_error(dlg, "Compila almeno un campo e verifica le date (YYYY-MM-DD).");
    else {
        t->text = xstrdup(q.data);
        EndDialog(dlg, TOOL_SEARCH);
    }
    sb_free(&q);
}

static void tags(HWND dlg, Tools *t)
{
    const GitData *data = t->data;
    StrBuf label;
    sb_init(&label);
    int row = 0, first = -1;
    for (size_t i = 0; i < data->ref_count; ++i) {
        const GitRef *tag = &data->refs[i];
        if (tag->kind != REF_TAG) continue;
        sb_clear(&label);
        sb_appendf(&label, "%s    %.12s%s", tag->name, tag->target,
                   strcmp(tag->tag_object, tag->target) ? "    (annotated)" : "");
        add_item(dlg, label.data, i);
        if (first < 0 && gitdata_find_commit(data, tag->target) == t->commit)
            first = row;
        ++row;
    }
    SendDlgItemMessageW(dlg, IDC_ITEMS, LB_SETCURSEL, first < 0 ? 0 : first, 0);
    EnableWindow(GetDlgItem(dlg, IDOK), row > 0);
    EnableWindow(GetDlgItem(dlg, IDC_DELETE_TAG), row > 0);
    EnableWindow(GetDlgItem(dlg, IDC_CREATE_TAG), t->commit < data->commit_count);
    sb_clear(&label);
    if (t->commit < data->commit_count)
        sb_appendf(&label, "Target: %s", data->commits[t->commit].hash);
    else
        sb_append(&label, "Select a commit first.");
    put(dlg, IDC_TARGET, label.data);
    sb_free(&label);
}

static void tag_action(HWND dlg, Tools *t, int id)
{
    size_t ref = selected(dlg);
    const GitData *data = t->data;
    if (id != IDC_CREATE_TAG && ref >= data->ref_count) return;
    if (id == IDOK) {
        t->commit = gitdata_find_commit(data, data->refs[ref].target);
        if (t->commit == SIZE_MAX)
            show_error(dlg, "Il tag non punta a un commit del grafo.");
        else
            EndDialog(dlg, TOOL_SELECT);
        return;
    }
    StrBuf result;
    sb_init(&result);
    bool ok;
    if (id == IDC_CREATE_TAG) {
        char *name = get(dlg, IDC_TAG), *message = get(dlg, IDC_MESSAGE);
        ok = repo_tag_create(data, t->commit, name, message, &result);
        free(name);
        free(message);
    } else {
        sb_appendf(&result, "Eliminare il tag locale '%s' (%.12s)?\nIl remoto non cambia.",
                   data->refs[ref].name, data->refs[ref].target);
        wchar_t *question = gui_utf8_to_wide(result.data);
        int answer = MessageBoxW(dlg, question, L"GitGraph", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING);
        free(question);
        if (answer != IDYES) {
            sb_free(&result);
            return;
        }
        ok = repo_tag_delete(data, ref, &result);
    }
    if (ok) EndDialog(dlg, TOOL_RELOAD);
    else show_error(dlg, result.data);
    sb_free(&result);
}

static INT_PTR CALLBACK tools_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    Tools *t = (Tools *)GetWindowLongPtrW(dlg, DWLP_USER);
    if (msg == WM_INITDIALOG) {
        t = (Tools *)lp;
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        SendDlgItemMessageW(dlg, IDC_ITEMS, LB_SETHORIZONTALEXTENT, 2400, 0);
        if (t->dialog == IDD_CHANGES) changes(dlg, t);
        if (t->dialog == IDD_TAGS) tags(dlg, t);
        return TRUE;
    }
    if (msg != WM_COMMAND || !t) return FALSE;
    int id = LOWORD(wp);
    if (id == IDCANCEL) EndDialog(dlg, TOOL_CANCEL);
    else if (t->dialog == IDD_SEARCH && id == IDOK) search(dlg, t);
    else if (t->dialog == IDD_HISTORY && id == IDC_BROWSE) browse(dlg, t->data->repo_path);
    else if (t->dialog == IDD_HISTORY && id == IDOK) {
        char *path = get(dlg, IDC_PATH);
        if (!*path) {
            free(path);
            show_error(dlg, "Seleziona un file.");
        } else {
            t->text = path;
            EndDialog(dlg, TOOL_FILE);
        }
    } else if (t->dialog == IDD_CHANGES) {
        if (id == IDC_RESCAN) changes(dlg, t);
        if (id == IDC_ITEMS && HIWORD(wp) == LBN_SELCHANGE) preview(dlg, t);
        if (id == IDC_HISTORY || (id == IDC_ITEMS && HIWORD(wp) == LBN_DBLCLK)) {
            size_t pos = selected(dlg);
            if (pos < t->records.len) {
                t->text = xstrdup(t->records.data + pos + 3);
                EndDialog(dlg, TOOL_FILE);
            }
        }
    } else if (t->dialog == IDD_TAGS) {
        if (id == IDC_ITEMS && HIWORD(wp) == LBN_DBLCLK) id = IDOK;
        if (id == IDC_CREATE_TAG || id == IDC_DELETE_TAG || id == IDOK)
            tag_action(dlg, t, id);
    } else return FALSE;
    return TRUE;
}

RepoAction gui_repo_menu(SDL_Window *win, const GitData *data, size_t *commit, char **text)
{
    HWND parent = SDL_GetPointerProperty(SDL_GetWindowProperties(win),
                                         SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    POINT p;
    if (!parent || !GetCursorPos(&p)) return TOOL_CANCEL;
    HMENU menu = CreatePopupMenu();
    if (!menu) return TOOL_CANCEL;
    AppendMenuW(menu, MF_STRING, IDD_SEARCH, L"Advanced search...");
    AppendMenuW(menu, MF_STRING, IDD_CHANGES, L"Uncommitted changes...");
    AppendMenuW(menu, MF_STRING, IDD_HISTORY, L"File history...");
    AppendMenuW(menu, MF_STRING, IDD_TAGS, L"Local tags...");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, TOOL_RELOAD, L"Reload local graph");
    int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, parent, NULL);
    DestroyMenu(menu);
    if (!id || id == TOOL_RELOAD) return (RepoAction)id;
    Tools t = {.data = data, .commit = *commit, .dialog = id};
    sb_init(&t.records);
    INT_PTR action = DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(id),
                                     parent, tools_proc, (LPARAM)&t);
    sb_free(&t.records);
    *commit = t.commit;
    *text = t.text;
    if (action < 0) show_error(parent, "Impossibile aprire il dialogo.");
    return action < 0 ? TOOL_CANCEL : (RepoAction)action;
}
