/* test_gui_search.c - test della risoluzione delle ricerche della toolbar.
 *
 * Usa un modello sintetico, senza SDL: branch, tag, hash completo/prefisso,
 * prefisso ambiguo, testo vuoto/troppo corto, spazi ai bordi, priorita' del
 * branch sul tag omonimo. Esce con 0 se tutti i controlli passano.
 */
#include "gitdata.h"
#include "gui_search.h"
#include "history.h"
#include "util.h"

#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, ...)                                                \
    do {                                                                \
        if (cond) {                                                     \
            g_pass++;                                                   \
        } else {                                                        \
            g_fail++;                                                   \
            fprintf(stderr, "FALLITO %s:%d: ", __FILE__, __LINE__);     \
            fprintf(stderr, __VA_ARGS__);                               \
            fputc('\n', stderr);                                        \
        }                                                               \
    } while (0)

int main(void)
{
    static const char *const hashes[5] = {
        "aaaa111100000000000000000000000000000001",
        "aaaa111100000000000000000000000000000002",
        "aaaa222200000000000000000000000000000003",
        "bbbb333300000000000000000000000000000004",
        "cccc444400000000000000000000000000000005",
    };
    GitCommit commits[5];
    memset(commits, 0, sizeof commits);
    for (size_t i = 0; i < 5; i++) {
        commits[i].hash = (char *)hashes[i];
        commits[i].message = (char *)"m";
    }
    GitRef refs[4];
    memset(refs, 0, sizeof refs);
    refs[0].name = (char *)"v1.0";
    refs[0].target = (char *)hashes[2];
    refs[0].kind = REF_TAG;
    refs[1].name = (char *)"same-name";
    refs[1].target = (char *)hashes[3];
    refs[1].kind = REF_TAG;
    refs[2].name = (char *)"main";
    refs[2].target = (char *)hashes[4];
    refs[2].kind = REF_LOCAL_BRANCH;
    refs[3].name = (char *)"origin/main";
    refs[3].target = (char *)hashes[3];
    refs[3].kind = REF_REMOTE_BRANCH;

    StrMap *map = strmap_new();
    for (size_t i = 0; i < 5; i++)
        strmap_put(map, hashes[i], (void *)(uintptr_t)(i + 1));
    GitData data;
    memset(&data, 0, sizeof data);
    data.commits = commits;
    data.commit_count = 5;
    data.refs = refs;
    data.ref_count = 4;
    data.by_hash = map;

    BranchNode branches[3];
    memset(branches, 0, sizeof branches);
    branches[0].name = (char *)"main";
    branches[0].tip_pos = 4;
    branches[1].name = (char *)"same-name";
    branches[1].tip_pos = 1;
    branches[2].name = (char *)"origin/main";
    branches[2].tip_pos = 3;
    branches[2].is_remote = true;
    History hist;
    memset(&hist, 0, sizeof hist);
    hist.branches = branches;
    hist.branch_count = 3;
    hist.data = &data;

    GuiSearchResult r = gui_search_resolve(&data, &hist, "main");
    CHECK(r.status == GUI_SEARCH_OK && r.kind == GUI_SEARCH_BRANCH &&
              r.branch == 0,
          "ricerca: branch main non risolto");

    r = gui_search_resolve(&data, &hist, "  origin/main \t");
    CHECK(r.status == GUI_SEARCH_OK && r.kind == GUI_SEARCH_BRANCH &&
              r.branch == 2,
          "ricerca: branch remoto con spazi non risolto");

    r = gui_search_resolve(&data, &hist, "v1.0");
    CHECK(r.status == GUI_SEARCH_OK && r.kind == GUI_SEARCH_COMMIT &&
              r.commit == 2,
          "ricerca: tag v1.0 non risolto");

    r = gui_search_resolve(&data, &hist, "same-name");
    CHECK(r.status == GUI_SEARCH_OK && r.kind == GUI_SEARCH_BRANCH &&
              r.branch == 1,
          "ricerca: il branch deve avere priorita' sul tag omonimo");

    r = gui_search_resolve(&data, &hist, hashes[1]);
    CHECK(r.status == GUI_SEARCH_OK && r.kind == GUI_SEARCH_COMMIT &&
              r.commit == 1,
          "ricerca: hash completo non risolto");

    r = gui_search_resolve(&data, &hist, "cccc4");
    CHECK(r.status == GUI_SEARCH_OK && r.kind == GUI_SEARCH_COMMIT &&
              r.commit == 4,
          "ricerca: prefisso hash univoco non risolto");

    r = gui_search_resolve(&data, &hist, "aaaa1111");
    CHECK(r.status == GUI_SEARCH_AMBIGUOUS && r.matches == 2,
          "ricerca: prefisso ambiguo non segnalato");
    r = gui_search_resolve(&data, &hist, "aaaa");
    CHECK(r.status == GUI_SEARCH_AMBIGUOUS && r.matches == 3,
          "ricerca: prefisso ambiguo di 4 caratteri non segnalato");

    r = gui_search_resolve(&data, &hist, "9999");
    CHECK(r.status == GUI_SEARCH_NOT_FOUND, "ricerca: inesistente trovato");

    r = gui_search_resolve(&data, &hist, "abc");
    CHECK(r.status == GUI_SEARCH_TOO_SHORT, "ricerca: prefisso corto accettato");

    r = gui_search_resolve(&data, &hist, "   ");
    CHECK(r.status == GUI_SEARCH_EMPTY, "ricerca: testo vuoto non segnalato");

    r = gui_search_resolve(&data, &hist, NULL);
    CHECK(r.status == GUI_SEARCH_EMPTY, "ricerca: query NULL non gestita");

    /* modello vuoto: nessun crash e nessun falso positivo */
    GitData empty;
    memset(&empty, 0, sizeof empty);
    History empty_hist;
    memset(&empty_hist, 0, sizeof empty_hist);
    r = gui_search_resolve(&empty, &empty_hist, "main");
    CHECK(r.status == GUI_SEARCH_NOT_FOUND,
          "ricerca: modello vuoto ha trovato un risultato");
    r = gui_search_resolve(&empty, &empty_hist, "abcd");
    CHECK(r.status == GUI_SEARCH_NOT_FOUND,
          "ricerca: hash su modello vuoto trovato");
    r = gui_search_resolve(&empty, &empty_hist, "  ");
    CHECK(r.status == GUI_SEARCH_EMPTY,
          "ricerca: modello vuoto con spazi non vuoto");

    strmap_free(map);
    if (g_fail > 0) {
        fprintf(stderr, "gui_search: %d controlli falliti\n", g_fail);
        return 1;
    }
    printf("gui_search: %d controlli superati\n", g_pass);
    return 0;
}
