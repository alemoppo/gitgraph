/* gui_search.h - risoluzione delle ricerche della toolbar, senza SDL.
 *
 * La ricerca accetta, nell'ordine:
 *  - nome esatto di un branch (locale o remoto);
 *  - nome esatto di un tag;
 *  - hash completo o prefisso di almeno 4 caratteri di un commit;
 *  - testo (almeno 2 byte) nel messaggio o nell'autore di un commit,
 *    senza distinzione fra maiuscole e minuscole ASCII.
 * La priorita' fra branch e tag con lo stesso nome e' del branch.
 */
#ifndef GG_GUI_SEARCH_H
#define GG_GUI_SEARCH_H

#include <stddef.h>

#include "gitdata.h"
#include "history.h"

#define GUI_SEARCH_NO_IDX ((size_t)-1)
#define GUI_SEARCH_MESSAGE_MIN 2

typedef enum {
    GUI_SEARCH_NONE,
    GUI_SEARCH_BRANCH,
    GUI_SEARCH_COMMIT
} GuiSearchKind;

typedef enum {
    GUI_SEARCH_OK,
    GUI_SEARCH_EMPTY,
    GUI_SEARCH_TOO_SHORT,
    GUI_SEARCH_NOT_FOUND,
    GUI_SEARCH_AMBIGUOUS
} GuiSearchStatus;

typedef struct {
    GuiSearchStatus status;
    GuiSearchKind kind;
    size_t branch;  /* indice in History.branches per GUI_SEARCH_BRANCH */
    size_t commit;  /* indice in GitData.commits per GUI_SEARCH_COMMIT */
    size_t matches; /* commit con il prefisso di hash (per AMBIGUOUS) */
} GuiSearchResult;

/* Risolve query (spazi ai bordi ignorati). Non modifica data/hist. */
GuiSearchResult gui_search_resolve(const GitData *data, const History *hist,
                                   const char *query);

/* true se la query, ripulita dagli spazi ai bordi, compare nel messaggio o
 * nell'autore del commit (case-insensitive ASCII). Query vuota o piu' corta
 * di GUI_SEARCH_MESSAGE_MIN: false. Non modifica commit. */
bool gui_search_message_matches(const GitCommit *commit, const char *query);

/* Raccoglie in out (fino a cap elementi) gli indici dei commit il cui
 * messaggio o autore corrisponde alla query, nell'ordine di GitData (dal piu'
 * recente). Se visible non e' NULL considera solo i commit per cui restituisce
 * true. Ritorna il numero totale di corrispondenze, anche se supera cap;
 * out puo' essere NULL o cap 0 per contarle soltanto. Non alloca memoria. */
size_t gui_search_message_collect(const GitData *data, const char *query,
                                  bool (*visible)(size_t commit, void *ctx),
                                  void *ctx, size_t *out, size_t cap);

/* Indice successivo (dir > 0) o precedente (dir < 0) fra count risultati,
 * circolare. Con count 0 ritorna 0. */
size_t gui_search_step_index(size_t current, size_t count, int dir);

#endif /* GG_GUI_SEARCH_H */
