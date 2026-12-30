/* render.h - geometria della scena da disegnare (nessuna dipendenza da SDL).
 *
 * Fase 5: dal layout (corsie e righe) si producono le primitive che servono al
 * disegno: i punti dei commit, le polilinee degli archi, i riquadri-commit dei
 * branch e le ancore delle etichette dei tag. Il modulo e' puro: nessuna
 * finestra, nessun pixel, solo numeri in UNITA' DI SCENA. Cosi' il disegno SDL
 * resta un passaggio separato (src/gui_main.c) e la geometria si prova senza
 * aprire nulla.
 *
 * UNITA' DI SCENA. x e' la corsia (0 = la piu' a sinistra), y e' la riga
 * topologica (0 = il commit piu' recente, in alto; y cresce verso il passato,
 * cioe' verso il basso come nel dump). Il passaggio a pixel (margini, passo di
 * corsia e di riga, zoom, scorrimento) e' del disegnatore.
 *
 * ARCHI. Ogni arco e' una polilinea di al piu' RENDER_MAX_POINTS punti. Poiche'
 * ogni riga ha un solo commit, un tratto orizzontale all'altezza di una riga
 * non attraversa mai un nodo estraneo: conviene quindi appoggiare il gomito a
 * una riga, non a una mezzeria.
 *  - primo genitore (stessa corsia): segmento verticale di 2 punti;
 *  - diramazione (primo genitore in un'altra corsia): verticale nella corsia
 *    del figlio fino alla riga del genitore, poi orizzontale a quella riga fino
 *    alla corsia del genitore (3 punti);
 *  - genitore di merge: orizzontale alla riga del commit di merge fino alla
 *    corsia del genitore, poi verticale in quella corsia fino al genitore
 *    (3 punti). Se attraverserebbe un altro commit, passa fra le corsie
 *    e rientra alla riga del genitore (4 punti);
 *  - gli archi di merge si disegnano piu' sottili e piu' trasparenti delle
 *    catene e il commit di destinazione viene evidenziato (merge_target): cosi'
 *    un branch che continua dopo il merge non sembra puntare alla punta;
 *  - tratteggio: l'arco di diramazione di un ramo con padre ambiguo o
 *    con base ancora condivisa e' tratteggiato. Non si aggiungono archi
 *    fra i blocchi dei branch.
 *
 * BLOCCHI DEI BRANCH. Il nome di un branch non e' un'etichetta laterale: e' un
 * riquadro-commit verde sulla corsia, in una riga propria subito sotto il primo
 * commit del ramo (il piu' vecchio commit visibile posseduto dal ramo, in basso
 * nel grafo), con un collegamento verticale al commit. E' il "commit zero" del
 * branch: la sua riga e' una riga di scena in piu' e allunga il grafo, facendo
 * slittare tutte le righe successive. Il blocco compare solo se la punta del
 * branch e' visibile nella scena: con un filtro che nasconde la punta, anche
 * eventuali commit posseduti ancora visibili non producono il blocco. Un
 * riferimento senza commit propri usa il primo commit di un branch con la
 * stessa punta (per esempio un remoto specchio
 * del locale); altrimenti resta sulla propria punta. I riferimenti dello stesso
 * commit si uniscono in un solo blocco con i nomi separati da ", ". La
 * geometria e' `render_block_rect()`: riquadro centrato sulla corsia, con il
 * centro `RENDER_BLOCK_DY` righe sotto la riga di scena del commit ancorato
 * (`row` resta la riga di scena del commit, non quella del blocco). `text` e
 * `display_text` (versione abbreviata solo per il disegno, o NULL) sono di
 * proprieta' della scena e si rilasciano con render_free().
 *
 * ETICHETTE DEI TAG. I tag restano etichette laterali sul commit puntato,
 * raggruppate per commit. Lo slot e' lo scostamento in righe del centro
 * dell'etichetta dal commit (0 = centrata sulla riga, valori positivi verso il
 * basso). La disposizione evita le collisioni fra etichette di commit vicini:
 * usa la larghezza e l'altezza correnti (w, h) e sposta verso il basso solo
 * quanto basta. `render_relayout_labels()` ricalcola gli slot dopo che il
 * disegnatore ha misurato il testo reale. `render_place_row_labels()` mette i
 * tag sopra e a destra del commit, lasciando libero l'asse orizzontale.
 *
 * FILTRI. Un filtro e' una maschera di commit visibili passata a render_build
 * (NULL = tutti). La scena si compatta: le righe sono il rango fra i commit
 * visibili (nell'ordine topologico) e le corsie il rango fra quelle che
 * contengono almeno un commit visibile, quindi non restano buchi; gli archi
 * con un estremo nascosto si scartano e blocchi ed etichette dei commit
 * nascosti non si costruiscono. Il filtro cambia solo cosa si disegna: non
 * tocca ne' Layout ne' History. `render_filter_*` riempiono la maschera, che il
 * chiamante alloca (un elemento per commit del log).
 */
#ifndef GG_RENDER_H
#define GG_RENDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gitdata.h"
#include "history.h"
#include "layout.h"

/* Punto in unita' di scena. */
typedef struct {
    double x; /* corsia */
    double y; /* riga */
} RenderPt;

typedef enum {
    RENDER_LINE_FIRST_PARENT, /* catena: primo genitore nella stessa corsia */
    RENDER_LINE_MERGE_PARENT, /* secondo genitore (o successivo) di un merge */
    RENDER_LINE_BRANCH        /* diramazione: primo genitore in altra corsia */
} RenderLineKind;

#define RENDER_MAX_POINTS 4

typedef struct {
    RenderPt pts[RENDER_MAX_POINTS];
    size_t n;      /* punti usati (2..4) */
    size_t lane;   /* corsia del figlio */
    size_t from;   /* commit di partenza (il figlio) */
    size_t to;     /* commit di arrivo (il genitore) */
    bool dashed;   /* padre ambiguo o bivio condiviso */
    RenderLineKind kind;
} RenderLine;

#define RENDER_BATCH 64
typedef struct { double x0, y0, x1, y1; } RenderBounds;

typedef struct {
    RenderPt p;
    size_t lane;
    size_t row;    /* riga di scena, dopo l'inserimento delle righe branch */
    size_t commit; /* indice del commit nel log */
    bool head;     /* commit puntato da HEAD */
    bool anon;     /* catena senza un riferimento attivo */
    bool shared;   /* tratto comune a piu' rami senza proprietario certo */
    bool merge_target; /* destinazione di un arco di merge: evidenziata */
} RenderDot;

typedef enum {
    RENDER_LABEL_TAG /* tag del commit */
} RenderLabelKind;

typedef struct {
    RenderPt p;     /* corsia e riga del commit puntato */
    size_t row;     /* riga del commit puntato, SIZE_MAX se fuori dal log */
    size_t commit;  /* indice del commit puntato, SIZE_MAX se fuori dal log */
    double slot;    /* scostamento in righe del centro dell'etichetta dal
                       commit puntato (0 = centrata sulla riga, valori
                       positivi verso il basso, negativi verso l'alto) */
    RenderLabelKind kind;
    char *text;       /* nomi uniti da ", " */
    char *display_text; /* testo abbreviato per il disegno, NULL = text;
                           rigenerabile dal disegnatore, mai usato dal modello */
    double w;         /* larghezza in corsie: nominale o misurata dal
                         disegnatore */
    double h;         /* altezza in righe: nominale o misurata dal disegnatore */
} RenderAnchor;

/* Riquadro-commit di un branch, in una riga propria subito sotto il suo primo
 * commit (come un commit in piu', il "commit zero" del ramo). */
typedef struct {
    RenderPt p;     /* centro del riquadro (corsia, riga del commit + DY) */
    size_t row;     /* riga di scena del primo commit, SIZE_MAX se fuori dal log */
    size_t commit;  /* indice del primo commit, SIZE_MAX se fuori dal log */
    char *text;       /* nomi uniti da ", "; il rappresentante e' per primo
                         (es. "branch1, origin/branch1") */
    char *display_text; /* testo abbreviato per il disegno, NULL = text */
    bool is_head;     /* un riferimento del gruppo e' il branch corrente */
    bool has_remote;  /* almeno un riferimento del gruppo e' remoto */
    bool has_local;   /* almeno un riferimento del gruppo e' locale */
    size_t branch;    /* branch rappresentante, usato dal click: preferisce
                         il locale HEAD, poi un locale, poi un remoto */
    size_t *branches; /* indici di tutti i branch uniti nel blocco */
    size_t branch_count;
    double w;         /* larghezza in corsie: nominale o misurata */
    double h;         /* altezza in righe: nominale o misurata */
} RenderBranchBlock;

typedef struct {
    RenderDot *dots;
    size_t dot_count;
    RenderLine *lines;
    RenderBounds *bounds, *batches;
    size_t *dot_by_commit;
    size_t commit_count;
    size_t line_count;
    RenderAnchor *anchors;
    size_t anchor_count;
    RenderBranchBlock *blocks;
    size_t block_count;
    size_t lane_count;
    size_t rows;      /* righe di scena: commit piu' una riga per ogni blocco
                         branch (i nodi-branch allungano il grafo) */
    double extent_x; /* coordinata di scena piu' a destra da rendere visibile
                        (corsie o fondo di etichette e blocchi), per lo
                        scorrimento */
    double extent_y; /* coordinata di scena piu' in basso da rendere visibile
                        (righe o fondo di etichette e blocchi), per lo
                        scorrimento */
} Render;

/* Geometria nominale in unita' di scena (passo 200x80 px a zoom 1).
 * Tutte le card sono larghe 134 px; commit e branch sono alti 48 px, i tag
 * 24 px. Disegno, collisioni e hit-test usano le stesse misure. */
#define RENDER_LABEL_DX (82.0 / 200.0)
#define RENDER_LABEL_PAD 0.45
#define RENDER_CARD_W 0.67
#define RENDER_ROW_PX 80.0
#define RENDER_CARD_HEIGHT_PX 48.0
#define RENDER_CARD_H (RENDER_CARD_HEIGHT_PX / RENDER_ROW_PX)
/* Mantiene il centro del tag 28 px sopra l'asse del commit. */
#define RENDER_TAG_DY (-RENDER_CARD_H / 2.0 - 4.0 / RENDER_ROW_PX)
#define RENDER_LABEL_H (RENDER_CARD_H / 2.0)
#define RENDER_BLOCK_MAX_W RENDER_CARD_W
#define RENDER_BLOCK_H RENDER_CARD_H

/* Distanza del centro del blocco-branch dalla riga di scena del primo commit:
 * il blocco occupa una riga propria subito sotto il commit, come un nodo in
 * piu' del grafo; tutte le righe successive slittano di una riga. */
#define RENDER_BLOCK_DY 1.0

#define RENDER_PALETTE_SIZE 16

/* Colore della corsia `lane`: sempre lo stesso per lo stesso indice (palette
 * ciclica). Deterministico, quindi verificabile; la GUI a riquadri non lo usa
 * piu', resta per API e test. */
void render_lane_color(size_t lane, uint8_t out[3]);

/* Colore di un collegamento: grigio per catene e diramazioni, blu per i
 * merge e ocra per le diramazioni tratteggiate. */
void render_line_color(const RenderLine *line, uint8_t out[3]);

/* Rettangolo in unita' di scena occupato da un'etichetta di tag (testo piu'
 * padding). La stessa geometria usata dal disegnatore e dalla ricerca sotto il
 * puntatore: x0 = p.x + RENDER_LABEL_DX, y0 = p.y + slot - h/2,
 * x1 = x0 + w, y1 = y0 + h. */
void render_label_rect(const RenderAnchor *a, double *x0, double *y0,
                       double *x1, double *y1);

/* Rettangolo in unita' di scena occupato dal riquadro-commit di un branch:
 * centrato sulla corsia, x0 = p.x - w/2, y0 = p.y - h/2, x1 = p.x + w/2,
 * y1 = p.y + h/2. La stessa geometria per disegno, hit-test ed extent. */
void render_block_rect(const RenderBranchBlock *b, double *x0, double *y0,
                       double *x1, double *y1);

/* Ricalcola gli slot delle etichette dei tag con le larghezze/altezze correnti
 * (w, h). Per ogni commit prova prima la posizione centrata, poi via via uno
 * slot in basso e uno in alto finche' l'etichetta non entra senza sovrapporsi
 * a quelle gia' sistemate (senza uscire sopra la riga 0). I blocchi dei branch
 * hanno righe proprie e non partecipano allo spostamento delle etichette.
 * Aggiorna extent_x/extent_y. Deterministico. */
void render_relayout_labels(Render *r);

/* Dispone le etichette dei tag sopra il centro della riga del commit e limita
 * l'altezza di etichette e blocchi a RENDER_LABEL_H e RENDER_CARD_H
 * rispettivamente, lasciando
 * libero il centro per gli archi orizzontali. Presuppone al massimo
 * un'etichetta TAG per commit, come prodotto da render_build(). Aggiorna gli
 * extent. */
void render_place_row_labels(Render *r);

/* Cerca il commit nel rettangolo centrato sul nodo, in unita' di scena. */
size_t render_commit_box_at(const Render *r, double x, double y,
                            double half_w, double half_h);

/* Vero se il blocco contiene il branch `branch` (identificato come in
 * History.branches). */
bool render_block_has_branch(const RenderBranchBlock *b, size_t branch);

void render_format_date(int64_t unix_time, char out[32]);

/* Filtro di visibilita' per render_build. */
typedef struct {
    const bool *visible; /* un elemento per commit (indice = riga); NULL = tutti */
    unsigned flags;
} RenderFilter;

/* Nasconde i blocchi dei branch remoti (le loro punte possono restare
 * visibili): e' il filtro dei soli riferimenti locali. */
#define RENDER_F_HIDE_REMOTES 1u

/* Riempie `visible` (lay->commit_count elementi) con tutti i commit visibili. */
void render_filter_all(const Layout *lay, bool *visible);

/* Visibili solo i commit raggiungibili da branch locali, tag e HEAD; con
 * RENDER_F_HIDE_REMOTES spariscono anche i blocchi dei branch remoti. */
void render_filter_local(const GitData *data, const History *hist,
                         const Layout *lay, bool *visible);

/* Visibili solo i commit raggiungibili da `root` (storia ancestrale, seguendo
 * tutti i genitori; `root` compreso), o nessuno se `root` e' fuori dal log. */
void render_filter_ancestors(const Layout *lay, size_t root, bool *visible);

/* Maschera di selezione: commit propri e tratto condiviso adiacente.
 * Il chiamante fornisce un elemento per commit di hist->data. */
void render_branch_selection(const History *hist, size_t branch, bool *selected);

/* Costruisce la scena. `data` puo' essere NULL (nessun commit di HEAD noto
 * ne' tag); `hist` puo' essere NULL (nessun blocco di branch); `lay` non NULL.
 * `filter` puo' essere NULL (tutti i commit visibili). Azzera `out`, che il
 * chiamante rilascia con render_free(). */
void render_build(Render *out, const GitData *data, const History *hist,
                  const Layout *lay, const RenderFilter *filter);

void render_free(Render *r);

/* ---- selezione e dettagli (fase 6) ---------------------------------------- */

/* true se il commit compare nella scena (cioe' e' visibile col filtro usato
 * per costruirla). */
bool render_has_commit(const Render *r, size_t commit);

/* Indice della cella del commit sotto il punto (x, y in unita' di scena) entro
 * l'ellisse di semiassi rx (corsie) e ry (righe), o SIZE_MAX se nessuna. A
 * parita' di distanza vince la cella piu' vicina. */
size_t render_commit_at(const Render *r, double x, double y, double rx,
                        double ry);

/* Indice dell'etichetta di tag il cui rettangolo nominale contiene il punto
 * (x, y in unita' di scena), o SIZE_MAX. */
size_t render_label_at(const Render *r, double x, double y);

/* Indice del blocco-branch il cui rettangolo contiene il punto (x, y in unita'
 * di scena), o SIZE_MAX. */
size_t render_block_at(const Render *r, double x, double y);

/* Testo del pannello dei dettagli per il commit `commit` e, se `branch` non e'
 * SIZE_MAX, per quel branch selezionato. `width` e' la larghezza in colonne:
 * il messaggio va a capo e si ferma a 12 righe. Ritorna una stringa da
 * liberare con free(), o NULL se il commit non esiste. */
char *render_details_text(const GitData *data, const History *hist,
                          const Layout *lay, size_t commit, size_t branch,
                          size_t width);

#endif /* GG_RENDER_H */
