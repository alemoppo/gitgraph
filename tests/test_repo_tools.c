#include "repo_tools.h"
#include <stdio.h>
#include <string.h>
#include <windows.h>

static DWORD WINAPI fetch_thread(void *arg)
{
    char err[256];
    return gitdata_update(arg, true, err, sizeof err);
}

/* La copia git.exe di questo test simula un fetch che non risponde. */
static int cancel_fetch(char *repo)
{
    char name[80];
    snprintf(name, sizeof name, "Local\\gitgraph-fetch-%lu", GetCurrentProcessId());
    HANDLE ready = CreateEventA(NULL, TRUE, FALSE, name);
    if (!ready || !SetEnvironmentVariableA("GG_FETCH_READY", name)) return 1;
    HANDLE worker = CreateThread(NULL, 0, fetch_thread, repo, 0, NULL);
    if (!worker || WaitForSingleObject(ready, 5000) != WAIT_OBJECT_0) return 1;
    gitdata_stop_fetch();
    DWORD code;
    bool ok = WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0 &&
              GetExitCodeThread(worker, &code) && !code;
    CloseHandle(worker);
    CloseHandle(ready);
    return !ok;
}

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s: %s %s\n", __LINE__, #expr, err, buf.data); \
    return 1; } } while (0)

int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "-C") && !strcmp(argv[3], "fetch")) {
        char name[80];
        if (!GetEnvironmentVariableA("GG_FETCH_READY", name, sizeof name)) return 2;
        HANDLE event = OpenEventA(EVENT_MODIFY_STATE, FALSE, name);
        if (!event || !SetEvent(event)) return 2;
        Sleep(30000);
        return 2;
    }
    if (argc != 3) return 2;
    if (!strcmp(argv[2], "cancel")) return cancel_fetch(argv[1]);
    const char *repo = argv[1], *file = "file [1].txt";
    char err[512] = "";
    StrBuf buf;
    sb_init(&buf);
    if (strcmp(argv[2], "inspect")) {
        CHECK(gitdata_update(repo, true, err, sizeof err) == !strcmp(argv[2], "accept"));
        sb_free(&buf);
        return 0;
    }
    GitData data;
    CHECK(gitdata_load(&data, repo, err, sizeof err));
    GitWatch *watch = gitwatch_open(repo);
    CHECK(!gitwatch_changed(watch, &data));
    CHECK(repo_status(repo, &buf));
    CHECK(!strcmp(buf.data, "MM file [1].txt") && buf.len > strlen(buf.data) + 1 &&
          !strcmp(buf.data + strlen(buf.data) + 1, "?? untracked"));
    CHECK(repo_diff(repo, file, true, &buf) && strstr(buf.data, "+staged"));
    CHECK(repo_diff(repo, file, false, &buf) && strstr(buf.data, "+unstaged"));
    CHECK(repo_history(repo, file, &buf) && !strcmp(buf.data, data.head_hash));
    CHECK(buf.len > strlen(buf.data) + 1 &&
          !strcmp(buf.data + strlen(buf.data) + 1, data.commits[1].hash));
    CHECK(repo_tag_create(&data, 0, "demo", "", &buf));
    CHECK(!repo_tag_create(&data, 1, "demo", "", &buf));
    CHECK(gitwatch_changed(watch, &data));
    gitwatch_close(watch);
    CHECK(repo_tag_create(&data, 1, "annotated", "Test annotation", &buf));
    gitdata_free(&data);
    CHECK(gitdata_load(&data, repo, err, sizeof err));
    int tags = 0;
    for (size_t i = 0; i < data.ref_count; ++i) {
        const GitRef *tag = &data.refs[i];
        if (tag->kind != REF_TAG) continue;
        bool annotated = !strcmp(tag->name, "annotated");
        CHECK(annotated == !!strcmp(tag->target, tag->tag_object));
        CHECK(!strcmp(tag->target, data.commits[annotated ? 1 : 0].hash));
        CHECK(repo_tag_delete(&data, i, &buf));
        ++tags;
    }
    CHECK(tags == 2);
    sb_free(&buf);
    gitdata_free(&data);
    return 0;
}
