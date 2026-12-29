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

static bool skip_commit(size_t commit, void *ctx)
{
    return commit != *(const size_t *)ctx;
}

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

    /* ricerca nei messaggi e nell'autore, senza distinzione di maiuscole */
    static const char *const msgs[5] = {
        "Fix parser UTF-8\nseconda riga",
        "fix README",
        "chore: pulizia",
        "Fix parser di nuovo",
        "aggiornamento",
    };
    static const char *const authors[5] = {
        "Alice",
        "Bob",
        "Alice",
        "Carol",
        "Bob",
    };
    GitCommit mcommits[5];
    memset(mcommits, 0, sizeof mcommits);
    for (size_t i = 0; i < 5; i++) {
        mcommits[i].message = (char *)msgs[i];
        mcommits[i].author = (char *)authors[i];
    }
    GitData mdata;
    memset(&mdata, 0, sizeof mdata);
    mdata.commits = mcommits;
    mdata.commit_count = 5;

    CHECK(gui_search_message_matches(&mcommits[0], "FIX PARSER"),
          "messaggi: minuscole/maiuscole non ignorate");
    CHECK(gui_search_message_matches(&mcommits[0], "  parser  "),
          "messaggi: spazi ai bordi non ignorati");
    CHECK(gui_search_message_matches(&mcommits[1], "readme"),
          "messaggi: substring non trovata");
    CHECK(gui_search_message_matches(&mcommits[2], "ALICE"),
          "messaggi: autore non cercato");
    CHECK(!gui_search_message_matches(&mcommits[2], "parser"),
          "messaggi: falso positivo");
    CHECK(!gui_search_message_matches(&mcommits[0], "x"),
          "messaggi: query di un carattere accettata");
    CHECK(!gui_search_message_matches(&mcommits[0], "   "),
          "messaggi: query vuota accettata");
    CHECK(!gui_search_message_matches(&mcommits[0], NULL),
          "messaggi: query NULL accettata");
    CHECK(!gui_search_message_matches(NULL, "fix"),
          "messaggi: commit NULL accettato");
    GitCommit null_fields;
    memset(&null_fields, 0, sizeof null_fields);
    CHECK(!gui_search_message_matches(&null_fields, "fix"),
          "messaggi: commit con campi NULL accettato");

    /* byte UTF-8: il confronto resta sui byte, senza normalizzare maiuscole
     * non ASCII; non deve leggere oltre il terminatore. */
    GitCommit utf8_commit;
    memset(&utf8_commit, 0, sizeof utf8_commit);
    utf8_commit.message = (char *)"terza revisione: \xC3\xA0" "ccenti";
    utf8_commit.author = (char *)"Test User";
    CHECK(gui_search_message_matches(&utf8_commit,
                                     " \xC3\xA0" "ccenti"),
          "messaggi: substring UTF-8 valida non trovata");
    CHECK(!gui_search_message_matches(&utf8_commit, "\xC3\x80" "ccenti"),
          "messaggi: maiuscola non ASCII normalizzata in modo imprevisto");
    CHECK(!gui_search_message_matches(&utf8_commit, "\xC3"),
          "messaggi: byte UTF-8 isolato accettato");
    CHECK(!gui_search_message_matches(&utf8_commit, "\xFF\xFE"),
          "messaggi: byte non validi hanno dato un falso positivo");

    size_t hits[8] = { 99, 99, 99, 99, 99, 99, 99, 99 };
    size_t n = gui_search_message_collect(&mdata, "FIX parser", NULL, NULL,
                                          hits, 8);
    CHECK(n == 2 && hits[0] == 0 && hits[1] == 3,
          "messaggi: raccolta nell'ordine di GitData errata (%zu)", n);
    n = gui_search_message_collect(&mdata, "alice", NULL, NULL, hits, 8);
    CHECK(n == 2 && hits[0] == 0 && hits[1] == 2,
          "messaggi: raccolta per autore errata (%zu)", n);
    n = gui_search_message_collect(&mdata, "fix", NULL, NULL, hits, 1);
    CHECK(n == 3 && hits[0] == 0,
          "messaggi: cap della raccolta non rispettato (%zu)", n);
    n = gui_search_message_collect(&mdata, "fix", NULL, NULL, NULL, 0);
    CHECK(n == 3, "messaggi: conteggio senza buffer errato (%zu)", n);
    size_t skip = 0;
    n = gui_search_message_collect(&mdata, "fix", skip_commit, &skip, hits, 8);
    CHECK(n == 2 && hits[0] == 1 && hits[1] == 3,
          "messaggi: filtro di visibilita' non applicato (%zu)", n);
    n = gui_search_message_collect(&mdata, "non-esiste", NULL, NULL, hits, 8);
    CHECK(n == 0, "messaggi: query inesistente ha corrispondenze");
    GitData mempty;
    memset(&mempty, 0, sizeof mempty);
    n = gui_search_message_collect(&mempty, "fix", NULL, NULL, hits, 8);
    CHECK(n == 0, "messaggi: modello vuoto ha corrispondenze");
    n = gui_search_message_collect(NULL, "fix", NULL, NULL, hits, 8);
    CHECK(n == 0, "messaggi: data NULL ha corrispondenze");

    /* navigazione circolare fra i risultati */
    CHECK(gui_search_step_index(0, 3, 1) == 1,
          "navigazione: successivo da 0 errato");
    CHECK(gui_search_step_index(2, 3, 1) == 0,
          "navigazione: successivo circolare errato");
    CHECK(gui_search_step_index(0, 3, -1) == 2,
          "navigazione: precedente circolare errato");
    CHECK(gui_search_step_index(1, 3, -1) == 0,
          "navigazione: precedente errato");
    CHECK(gui_search_step_index(5, 1, 1) == 0,
          "navigazione: risultato unico errato");
    CHECK(gui_search_step_index(5, 0, 1) == 0,
          "navigazione: nessun risultato errato");
    CHECK(gui_search_step_index(9, 3, 1) == 1,
          "navigazione: indice fuori intervallo errato");

    /* prima riga dei messaggi per la lista dei risultati */
    char line[16];
    size_t fl = gui_search_first_line("prima riga\nseconda", line, sizeof line);
    CHECK(fl == 10 && strcmp(line, "prima riga") == 0,
          "prima riga: multilinea errata ('%s')", line);
    fl = gui_search_first_line("\r\nseconda\nterza", line, sizeof line);
    CHECK(fl == 7 && strcmp(line, "seconda") == 0,
          "prima riga: CR/LF iniziali non saltati ('%s')", line);
    fl = gui_search_first_line("abcdefghij", line, 7);
    CHECK(fl == 6 && strcmp(line, "abc...") == 0,
          "prima riga: troncamento errato ('%s')", line);
    fl = gui_search_first_line("abcdefghij", line, 4);
    CHECK(fl == 3 && strcmp(line, "...") == 0,
          "prima riga: troncamento minimo errato ('%s')", line);
    fl = gui_search_first_line("ab\xC3\xA0" "cdef", line, 7);
    CHECK(fl == 5 && strcmp(line, "ab...") == 0,
          "prima riga: taglio UTF-8 non sicuro ('%s')", line);
    fl = gui_search_first_line(NULL, line, sizeof line);
    CHECK(fl == 0 && line[0] == '\0',
          "prima riga: messaggio NULL non gestito");
    fl = gui_search_first_line("", line, sizeof line);
    CHECK(fl == 0 && line[0] == '\0',
          "prima riga: messaggio vuoto non gestito");
    fl = gui_search_first_line("\n\r\n", line, sizeof line);
    CHECK(fl == 0 && line[0] == '\0',
          "prima riga: messaggio di soli a capo non gestito");
    fl = gui_search_first_line("abc", line, 0);
    CHECK(fl == 0, "prima riga: dimensione zero non gestita");

    /* finestra visibile e hit-test delle righe della lista risultati */
    GuiSearchWindow w = gui_search_window(0, 31, 8);
    CHECK(w.first == 0 && w.visible == 8,
          "lista: finestra iniziale errata (%zu,%zu)", w.first, w.visible);
    w = gui_search_window(7, 31, 8);
    CHECK(w.first == 0 && w.visible == 8,
          "lista: ultima riga della prima finestra errata");
    w = gui_search_window(8, 31, 8);
    CHECK(w.first == 1 && w.visible == 8,
          "lista: scorrimento al risultato 9 errato (%zu)", w.first);
    w = gui_search_window(30, 31, 8);
    CHECK(w.first == 23 && w.visible == 8,
          "lista: finestra finale errata (%zu)", w.first);
    w = gui_search_window(2, 3, 8);
    CHECK(w.first == 0 && w.visible == 3,
          "lista: meno risultati del massimo errata");
    w = gui_search_window(99, 5, 8);
    CHECK(w.first == 0 && w.visible == 5,
          "lista: posizione fuori intervallo non gestita");
    w = gui_search_window((size_t)-1, 5, 8);
    CHECK(w.first == 0 && w.visible == 5,
          "lista: posizione SIZE_MAX non gestita");
    w = gui_search_window(30, 3, 8);
    CHECK(w.first == 0 && w.visible == 3,
          "lista: posizione stale dopo riduzione risultati non gestita");
    w = gui_search_window(0, 0, 8);
    CHECK(w.first == 0 && w.visible == 0,
          "lista: zero risultati non gestito");
    w = gui_search_window(0, 5, 0);
    CHECK(w.first == 0 && w.visible == 0,
          "lista: zero righe non gestito");
    CHECK(gui_search_row_hit(100.0f, 100.0f, 33.0f, 8) == 0,
          "lista hit: prima riga errata");
    CHECK(gui_search_row_hit(132.9f, 100.0f, 33.0f, 8) == 0,
          "lista hit: confine superiore riga 0 errato");
    CHECK(gui_search_row_hit(133.0f, 100.0f, 33.0f, 8) == 1,
          "lista hit: riga 1 errata");
    CHECK(gui_search_row_hit(99.9f, 100.0f, 33.0f, 8) == -1,
          "lista hit: sopra la lista accettato");
    CHECK(gui_search_row_hit(100.0f + 8.0f * 33.0f, 100.0f, 33.0f, 8) == -1,
          "lista hit: sotto la lista accettato");
    CHECK(gui_search_row_hit(100.0f, 100.0f, 0.0f, 8) == -1,
          "lista hit: riga di altezza zero accettata");
    CHECK(gui_search_row_hit(100.0f, 100.0f, 33.0f, 0) == -1,
          "lista hit: lista vuota accettata");

    GuiQuery filters;
    GitCommit c = {.author = "Test User", .message = "Fix issue #1", .date = 86400};
    CHECK(gui_query_parse("author:\"test user\" message:fix date:1970-01-02", &filters) &&
          gui_query_matches(&filters, &c), "ricerca combinata");
    CHECK(gui_query_parse("since:1970-01-01 until:1970-01-01", &filters) &&
          !gui_query_matches(&filters, &c), "esclusione giorno successivo");
    c.date--;
    CHECK(gui_query_matches(&filters, &c), "estremo incluso");
    CHECK(gui_query_parse("message:user", &filters) && !gui_query_matches(&filters, &c),
          "autore e messaggio distinti");
    CHECK(!gui_query_parse("date:2025-02-29", &filters) &&
          !gui_query_parse("since:2024-01-01 until:2023-12-31", &filters) &&
          !gui_query_parse("author:\"test", &filters), "filtri non validi");
    strmap_free(map);
    if (g_fail > 0) {
        fprintf(stderr, "gui_search: %d controlli falliti\n", g_fail);
        return 1;
    }
    printf("gui_search: %d controlli superati\n", g_pass);
    return 0;
}
