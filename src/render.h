/* render.h - geometria della scena da disegnare (nessuna dipendenza da SDL).
 *
 * Fase 5: dal layout (corsie e righe) si producono le primitive che servono al
 * disegno: i punti dei commit, le polilinee degli archi e le ancore delle
 * etichette dei riferimenti. Il modulo e' puro: nessuna finestra, nessun pixel,
 * solo numeri in UNITA' DI SCENA. Cosi' il disegno SDL resta un passaggio
 * separato (src/gui_main.c) e la geometria si prova senza aprire nulla.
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
 *    (3 punti);
 *  - gli archi di merge si disegnano piu' sottili e piu' trasparenti delle
 *    catene e il commit di destinazione porta un piccolo anello: cosi' un
 *    branch che continua dopo il merge non sembra puntare alla punta;
 *  - tratteggio: non si disegnano archi a livello di branch. Quando il padre di
 *    un ramo e' ambiguo, il suo arco di diramazione (dal commit proprietario
 *    piu' vecchio al primo genitore) si disegna tratteggiato, come ipotesi da
 *    confermare con [parents]; la paternita' coincide con la catena dei commit
 *    e non si duplica.
 *
 * ETICHETTE. Le etichette sono raggruppate per commit: ogni gruppo ha come
 * ancora la corsia e la riga del commit puntato (LayoutCommit.lane), non la
 * corsia del branch, cosi' un branch riallineato (fast-forward) e i suoi alias
 * compaiono sul commit di main dove sono davvero. I riferimenti dello stesso
 * tipo sullo stesso commit (per esempio un locale e il suo remoto con la stessa
 * punta) si uniscono in una sola etichetta con i nomi separati da ", ". I
 * gruppi dello stesso commit si impilano con uno slot crescente: i branch prima
 * dei tag. Lo slot e' lo scostamento in righe del centro dell'etichetta dal
 * commit puntato (0 = centrata sulla riga del commit, valori positivi verso il
 * basso). La disposizione evita anche le collisioni fra etichette di commit
 * vicini: usa la larghezza e l'altezza correnti di ogni etichetta (w, h) e
 * sposta verso il basso solo quanto basta. `render_relayout_labels()` ricalcola
 * gli slot dopo che il disegnatore ha misurato il testo reale. `text` e' di
 * proprieta' della scena e si rilascia con render_free().
 *
 * FILTRI. Un filtro e' una maschera di commit visibili passata a render_build
 * (NULL = tutti). La scena si compatta: le righe sono il rango fra i commit
 * visibili (nell'ordine topologico) e le corsie il rango fra quelle che
 * contengono almeno un commit visibile, quindi non restano buchi; gli archi
 * con un estremo nascosto si scartano e le etichette dei commit nascosti non
 * si costruiscono. Il filtro cambia solo cosa si disegna: non tocca ne'
 * Layout ne' History. `render_filter_*` riempiono la maschera, che il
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

#define RENDER_MAX_POINTS 3

typedef struct {
    RenderPt pts[RENDER_MAX_POINTS];
    size_t n;      /* punti usati (2 o 3) */
    size_t lane;   /* corsia del figlio: decide il colore */
    size_t from;   /* commit di partenza (il figlio) */
    size_t to;     /* commit di arrivo (il genitore) */
    bool dashed;   /* true per la diramazione di un padre ambiguo */
    RenderLineKind kind;
} RenderLine;

typedef struct {
    RenderPt p;
    size_t lane;
    size_t row;
    size_t commit; /* indice del commit (== row senza filtro) */
    bool head;     /* commit puntato da HEAD */
    bool anon;     /* nessun branch lo reclama */
    bool merge_target; /* destinazione di un arco di merge: anello */
} RenderDot;

typedef enum {
    RENDER_LABEL_BRANCH, /* riferimenti locali e remoti del commit */
    RENDER_LABEL_TAG     /* tag del commit */
} RenderLabelKind;

typedef struct {
    RenderPt p;     /* corsia e riga del commit puntato */
    size_t row;     /* riga del commit puntato, SIZE_MAX se fuori dal log */
    size_t commit;  /* indice del commit puntato, SIZE_MAX se fuori dal log */
    int slot;       /* scostamento in righe del centro dell'etichetta dal
                       commit puntato (0 = centrata sulla riga del commit,
                       valori positivi verso il basso, negativi verso l'alto) */
    RenderLabelKind kind;
    char *text;       /* nomi uniti da ", " (es. "branch1, origin/branch1") */
    bool is_head;     /* un riferimento del gruppo e' il branch corrente */
    bool has_remote;  /* almeno un riferimento del gruppo e' remoto */
    bool has_local;   /* almeno un riferimento del gruppo e' locale */
    size_t branch;    /* branch rappresentante del gruppo, usato dal click:
                         preferisce il locale HEAD, poi un locale, poi un
                         remoto; SIZE_MAX per un gruppo di soli tag */
    size_t *branches; /* indici di tutti i branch uniti nel gruppo, per la
                         selezione; NULL per i gruppi di tag */
    size_t branch_count;
    double w;         /* larghezza in corsie: nominale o misurata dal
                         disegnatore */
    double h;         /* altezza in righe: nominale o misurata dal disegnatore */
} RenderAnchor;

typedef struct {
    RenderDot *dots;
    size_t dot_count;
    RenderLine *lines;
    size_t line_count;
    RenderAnchor *anchors;
    size_t anchor_count;
    size_t lane_count;
    size_t rows;
    double extent_x; /* coordinata di scena piu' a destra da rendere visibile
                        (corsie o fondo delle etichette), per lo scorrimento */
    double extent_y; /* coordinata di scena piu' in basso da rendere visibile
                        (righe o fondo delle etichette), per lo scorrimento */
} Render;

/* Geometria nominale delle etichette, in unita' di scena: il testo comincia a
 * destra del punto (RENDER_LABEL_DX), ogni carattere vale RENDER_LABEL_CHAR
 * corsie piu' RENDER_LABEL_PAD di margine, e ogni slot occupa una riga. La usa
 * la ricerca sotto il puntatore; il disegnatore puo' sostituire w e h con le
 * misure reali del font, restando nelle stesse unita', e poi richiamare
 * render_relayout_labels() per far rispettare le nuove misure. */
#define RENDER_LABEL_DX 0.45
#define RENDER_LABEL_CHAR 0.30
#define RENDER_LABEL_PAD 0.45
#define RENDER_LABEL_H 0.90

#define RENDER_PALETTE_SIZE 16

/* Colore della corsia `lane`: sempre lo stesso per lo stesso indice (palette
 * ciclica). Deterministico, quindi verificabile. */
void render_lane_color(size_t lane, uint8_t out[3]);

/* Colore semantico di un collegamento: le catene e le diramazioni sono la
 * versione attenuata del colore della corsia, i merge hanno una tinta fredda
 * distinta e le relazioni ambigue (tratteggiate) una tinta ocra. Deterministico
 * e indipendente dal disegnatore. */
void render_line_color(const RenderLine *line, uint8_t out[3]);

/* Rettangolo in unita' di scena occupato da un'etichetta (testo piu' padding),
 * La stessa geometria usata dal disegnatore e dalla ricerca sotto il puntatore:
 * x0 = p.x + RENDER_LABEL_DX, y0 = p.y + slot - h/2, x1 = x0 + w, y1 = y0 + h. */
void render_label_rect(const RenderAnchor *a, double *x0, double *y0,
                       double *x1, double *y1);

/* Ricalcola gli slot delle etichette con le larghezze/altezze correnti (w, h).
 * Per ogni commit prova prima la posizione centrata, poi via via uno slot in
 * basso e uno in alto finche' il gruppo non entra senza sovrapporsi a quelli
 * gia' sistemati (senza uscire sopra la riga 0). I gruppi dello stesso commit
 * restano impilati con il branch sopra il tag. Aggiorna extent_x/extent_y.
 * Deterministico. */
void render_relayout_labels(Render *r);

/* Vero se l'etichetta contiene il branch `branch` (identificato come in
 * History.branches). Per i tag e' sempre falso. */
bool render_anchor_has_branch(const RenderAnchor *a, size_t branch);

/* Filtro di visibilita' per render_build. */
typedef struct {
    const bool *visible; /* un elemento per commit (indice = riga); NULL = tutti */
    unsigned flags;
} RenderFilter;

/* Nasconde le etichette dei riferimenti remoti (le loro punte possono restare
 * visibili): e' il filtro dei soli riferimenti locali. */
#define RENDER_F_HIDE_REMOTES 1u

/* Riempie `visible` (lay->commit_count elementi) con tutti i commit visibili. */
void render_filter_all(const Layout *lay, bool *visible);

/* Visibili solo i commit raggiungibili da branch locali, tag e HEAD; con
 * RENDER_F_HIDE_REMOTES spariscono anche le etichette dei remoti. */
void render_filter_local(const GitData *data, const History *hist,
                         const Layout *lay, bool *visible);

/* Visibili solo i commit raggiungibili da `root` (storia ancestrale, seguendo
 * tutti i genitori; `root` compreso), o nessuno se `root` e' fuori dal log. */
void render_filter_ancestors(const Layout *lay, size_t root, bool *visible);

/* Costruisce la scena. `data` puo' essere NULL (nessun commit di HEAD noto),
 * `hist` puo' essere NULL (nessuna etichetta); `lay` non NULL. `filter` puo'
 * essere NULL (tutti i commit visibili). Azzera `out`, che il chiamante
 * rilascia con render_free(). */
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

/* Indice del gruppo di etichette il cui rettangolo nominale contiene il punto
 * (x, y in unita' di scena), o SIZE_MAX. */
size_t render_label_at(const Render *r, double x, double y);

/* Testo del pannello dei dettagli per il commit `commit` e, se `branch` non e'
 * SIZE_MAX, per quel branch selezionato. `width` e' la larghezza in colonne:
 * il messaggio va a capo e si ferma a 12 righe. Ritorna una stringa da
 * liberare con free(), o NULL se il commit non esiste. */
char *render_details_text(const GitData *data, const History *hist,
                          const Layout *lay, size_t commit, size_t branch,
                          size_t width);

#endif /* GG_RENDER_H */
