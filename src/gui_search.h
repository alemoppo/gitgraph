/* gui_search.h - risoluzione delle ricerche della toolbar, senza SDL.
 *
 * La ricerca accetta, nell'ordine:
 *  - nome esatto di un branch (locale o remoto);
 *  - nome esatto di un tag;
 *  - hash completo o prefisso di almeno 4 caratteri di un commit.
 * La priorita' fra branch e tag con lo stesso nome e' del branch.
 */
#ifndef GG_GUI_SEARCH_H
#define GG_GUI_SEARCH_H

#include <stddef.h>

#include "gitdata.h"
#include "history.h"

#define GUI_SEARCH_NO_IDX ((size_t)-1)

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

#endif /* GG_GUI_SEARCH_H */
