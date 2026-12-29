/* gui_open.h - servizi SDL3 per aprire un repository dalla GUI.
 *
 * Queste funzioni stanno fuori da gui_main.c per poter essere testate senza
 * aprire una finestra: gui_picker_result() riproduce esattamente cio' che fa
 * il callback del selettore di cartelle, e gui_repo_root() normalizza un
 * percorso arrivato dal selettore o dal drag&drop.
 */
#ifndef GG_GUI_OPEN_H
#define GG_GUI_OPEN_H

#include <stdbool.h>
#include <stddef.h>

struct SDL_Window;
/* Conversioni per i controlli Win32, risultato da liberare con free(). */
wchar_t *gui_utf8_to_wide(const char *s);
char *gui_wide_to_utf8(const wchar_t *w);
typedef enum { GUI_CANCEL, GUI_COPY, GUI_DIFF, GUI_GO_HERE } GuiAction;
GuiAction gui_node_menu(struct SDL_Window *win, bool can_diff,
                        const char *const *names, size_t count, size_t *selected);

typedef struct {
    bool separate;
    char winmerge[1024]; /* UTF-8, vuoto = preferenze Git */
} GuiSettings;
void gui_settings_load(GuiSettings *settings);
bool gui_settings_edit(struct SDL_Window *win, GuiSettings *settings);

/* Copia il primo percorso restituito da SDL_ShowOpenFolderDialog().
 * Il terzo argomento di SDL_DialogFileCallback e' l'indice del filtro, NON
 * il numero di file: per la finestra cartelle va ignorato.
 * Restituisce true solo se ha prodotto *out. filelist == NULL significa
 * errore di SDL (messaggio in err); filelist[0] == NULL significa annullamento
 * (ne' output ne' errore). */
bool gui_picker_result(const char *const *filelist, int filter, char **out,
                       char *err, size_t err_size);

/* Rimuove eventuali virgolette esterne bilanciate, rende il percorso
 * assoluto e risale fino alla prima cartella che contiene .git (file o
 * directory). Se non trova un repository restituisce il percorso assoluto
 * iniziale, lasciando a gitdata_load() l'errore. */
char *gui_repo_root(const char *raw);

/* Risale da un percorso assoluto gia' normalizzato e restituisce (da liberare
 * con free) la prima cartella che contiene .git, controllando anche la radice
 * del volume. Restituisce NULL se non c'e' alcun .git. Usata sia da
 * gui_repo_root() sia dai test, per non duplicare la logica di risalita. */
char *gui_find_git_root(const char *abs);

/* Toglie l'ultimo componente, preservando radici drive, UNC normali e UNC
 * estese (\\?\UNC\server\share). Riporta false quando il risultato e' la
 * radice, true quando e' stato rimosso un componente. Si assume un percorso
 * assoluto Windows gia' normalizzato (barre rovesciate). Esportata per poter
 * testare la risalita senza un filesystem. */
bool gui_parent_path(char *p);

/* Contatore di riferimenti con mutex: serve al selettore asincrono per non
 * distruggere il proprio contesto finche' il callback SDL non e' terminato.
 * release() restituisce true quando ha liberato l'oggetto. */
typedef struct GuiRef GuiRef;
GuiRef *gui_ref_new(void);
void gui_ref_retain(GuiRef *r);
bool gui_ref_release(GuiRef *r);

#endif /* GG_GUI_OPEN_H */
