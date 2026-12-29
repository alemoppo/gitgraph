#ifndef GG_GUI_TOOLS_H
#define GG_GUI_TOOLS_H
#include "gitdata.h"
struct SDL_Window;

typedef enum {
    TOOL_CANCEL, TOOL_CHANGES, TOOL_FILE, TOOL_TAGS, TOOL_SEARCH,
    TOOL_RELOAD, TOOL_SELECT
} RepoAction;

/* *text riceve la query o il percorso, *commit la selezione del dialogo tag. */
RepoAction gui_repo_menu(struct SDL_Window *win, const GitData *data,
                         size_t *commit, char **text);
#endif
