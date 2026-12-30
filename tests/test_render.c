/* test_render.c - test automatici della geometria della scena (fasi 5 e 6).
 *
 * Uso: test_render <percorso-repo-di-test>
 *
 * Verifica, su un layout costruito a mano (coordinate attese esatte), sul
 * repository di prova e su repository sintetici costruiti qui, che la scena
 * prodotta da render_build sia coerente col layout e deterministica.
 *
 * Percorso degli archi (ogni riga ha un solo commit: il gomito sta su una
 * riga, mai su una mezzeria):
 *  - nessun punto sta strettamente dentro un tratto orizzontale;
 *  - nessun punto di una catena diversa (proprietario diverso) sta dentro un
 *    tratto verticale; per i merge vale anche sulla stessa catena.
 * Le due proprieta' sono provate sul repository di prova, sul caso x/y/z, su
 * 30 rami mergiati e cancellati in sequenza e su un repository pseudo-casuale
 * (seme fisso) con rami che si sovrappongono.
 *
 * Verifica inoltre: un punto per ogni commit, alla corsia e riga del layout,
 * con l'indice del commit (HEAD e anonimi marcati); un arco per ogni arco tra
 * commit, col gomito sulla riga giusta (primo genitore verticale, diramazione
 * a 3 punti e merge fino a 4, diramazione ambigua tratteggiata, destinazione del merge
 * marcata); un blocco-commit verde per ciascun primo commit di branch (nomi
 * uniti, rappresentante che preferisce HEAD) sotto il commit e un'etichetta
 * gialla per i tag sul commit puntato; colori di corsia deterministici; due
 * costruzioni identiche; ricerca sotto il puntatore di punti, blocchi ed
 * etichette; testo del pannello (hash completo, autore, data, messaggio a capo
 * max 12 righe, genitori con "(merge)", riferimenti, ramo, stato, motivo,
 * padre suggerito); filtri (maschera, compattazione senza buchi, archi,
 * blocchi ed etichette nascosti, caso R, invarianza di Layout e History); un
 * layout vuoto produce una scena vuota. Esce con 0 se tutti i test passano, 1
 * se qualcuno fallisce, 2 su errore di preparazione.
 */
#include "config.h"
#include "gitdata.h"
#include "history.h"
#include "layout.h"
#include "render.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define NO_IDX ((size_t)-1)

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

#define REQUIRE(cond, msg)                                              \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "PREREQUISITO FALLITO: %s\n", msg);         \
            return 2;                                                   \
        }                                                               \
    } while (0)

static bool pt_eq(RenderPt p, double x, double y)
{
    return p.x == x && p.y == y;
}

/* Struttura UTF-8 valida. Non serve validare overlong o surrogati: qui conta
 * solo che il wrapping non tagli una sequenza a meta'. */
static bool utf8_valid(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t n;
        if (*p < 0x80) {
            p++;
            continue;
        }
        if ((*p & 0xE0) == 0xC0)
            n = 2;
        else if ((*p & 0xF0) == 0xE0)
            n = 3;
        else if ((*p & 0xF8) == 0xF0)
            n = 4;
        else
            return false;
        for (size_t i = 1; i < n; i++)
            if ((p[i] & 0xC0) != 0x80)
                return false;
        p += n;
    }
    return true;
}

/* ---- invarianti dei percorsi ---------------------------------------------- */

static bool strictly_between(double v, double a, double b)
{
    double lo = a < b ? a : b;
    double hi = a < b ? b : a;
    return v > lo && v < hi;
}

/* proprietario del commit (SIZE_MAX se anonimo) */
static size_t commit_owner(const Layout *lay, size_t ci)
{
    return (ci < lay->commit_count) ? lay->commits[ci].owner : NO_IDX;
}

/* Le due proprieta' del percorso. */
static void check_paths(const Render *sc, const Layout *lay, const char *tag)
{
    for (size_t i = 0; i < sc->line_count; i++) {
        const RenderLine *ln = &sc->lines[i];
        size_t from = ln->from;
        size_t to = ln->to;
        size_t owner_from = commit_owner(lay, from);
        size_t owner_to = commit_owner(lay, to);
        for (size_t s = 0; s + 1 < ln->n; s++) {
            double x0 = ln->pts[s].x, y0 = ln->pts[s].y;
            double x1 = ln->pts[s + 1].x, y1 = ln->pts[s + 1].y;
            if (y0 == y1) {
                for (size_t d = 0; d < sc->dot_count; d++) {
                    const RenderDot *dot = &sc->dots[d];
                    if (dot->p.y == y0 && strictly_between(dot->p.x, x0, x1)) {
                        CHECK(false,
                              "%s: il punto %zu sta dentro il tratto "
                              "orizzontale dell'arco %zu",
                              tag, d, i);
                        goto next_line;
                    }
                }
            } else if (x0 == x1) {
                /* la catena del tratto verticale e' quella dell'estremo che
                 * giace in questa corsia (per un merge, il genitore) */
                size_t seg_owner = (ln->pts[0].x == x0) ? owner_from : owner_to;
                for (size_t d = 0; d < sc->dot_count; d++) {
                    const RenderDot *dot = &sc->dots[d];
                    if (dot->p.x == x0 && strictly_between(dot->p.y, y0, y1) &&
                        (ln->kind == RENDER_LINE_MERGE_PARENT ||
                         commit_owner(lay, dot->commit) != seg_owner)) {
                        CHECK(false,
                              "%s: il punto %zu (catena %zu) sta dentro il "
                              "tratto verticale dell'arco %zu (catena %zu)",
                              tag, d, commit_owner(lay, dot->commit), i,
                              seg_owner);
                        goto next_line;
                    }
                }
            }
        }
    next_line:;
    }
    CHECK(true, "%s: percorsi senza nodi estranei", tag);
}

/* ---- layout costruito a mano: coordinate attese esatte -------------------- */

static void test_hand_built(void)
{
    Layout lay;
    memset(&lay, 0, sizeof lay);

    LayoutCommit commits[3];
    memset(commits, 0, sizeof commits);
    commits[0].commit = 0;
    commits[0].row = 0;
    commits[0].lane = 0;
    commits[0].owner = 0;
    commits[1].commit = 1;
    commits[1].row = 1;
    commits[1].lane = 0;
    commits[1].owner = 0;
    commits[2].commit = 2;
    commits[2].row = 2;
    commits[2].lane = 1;
    commits[2].owner = NO_IDX;

    LayoutCommitEdge ce[3];
    memset(ce, 0, sizeof ce);
    ce[0].from = 0;
    ce[0].to = 1;
    ce[0].kind = LAYOUT_CEDGE_FIRST_PARENT;
    ce[1].from = 1;
    ce[1].to = 2;
    ce[1].kind = LAYOUT_CEDGE_BRANCH;
    ce[2].from = 2;
    ce[2].to = 0;
    ce[2].kind = LAYOUT_CEDGE_MERGE_PARENT;

    lay.commits = commits;
    lay.commit_count = 3;
    lay.cedges = ce;
    lay.cedge_count = 3;
    lay.lanes = 2;
    lay.rows = 3;

    Render sc;
    render_build(&sc, NULL, NULL, &lay, NULL);

    CHECK(sc.dot_count == 3, "punti: attesi 3, ottenuti %zu", sc.dot_count);
    CHECK(sc.line_count == 3, "archi: attesi 3, ottenuti %zu", sc.line_count);
    CHECK(sc.anchor_count == 0,
          "etichette tag: attese 0, ottenute %zu", sc.anchor_count);
    CHECK(sc.block_count == 0, "blocchi branch: attesi 0, ottenuti %zu",
          sc.block_count);
    CHECK(sc.lane_count == 2, "corsie: attese 2, ottenute %zu", sc.lane_count);
    CHECK(sc.rows == 3, "righe: attese 3, ottenute %zu", sc.rows);

    if (sc.dot_count == 3) {
        CHECK(pt_eq(sc.dots[0].p, 0, 0), "punto 0: atteso (0,0)");
        CHECK(pt_eq(sc.dots[1].p, 0, 1), "punto 1: atteso (0,1)");
        CHECK(pt_eq(sc.dots[2].p, 1, 2), "punto 2: atteso (1,2)");
        CHECK(sc.dots[0].commit == 0 && sc.dots[1].commit == 1 &&
                  sc.dots[2].commit == 2,
              "indici dei commit");
        CHECK(!sc.dots[0].head && !sc.dots[0].anon, "punto 0: non HEAD, non anonimo");
        CHECK(sc.dots[2].anon, "punto 2 anonimo");
        CHECK(!sc.dots[2].head, "punto 2: non HEAD");
    }

    if (sc.line_count == 3) {
        const RenderLine *l0 = &sc.lines[0];
        const RenderLine *l1 = &sc.lines[1];
        const RenderLine *l2 = &sc.lines[2];
        CHECK(l0->kind == RENDER_LINE_FIRST_PARENT && l0->n == 2 &&
                  !l0->dashed && l0->lane == 0,
              "arco 0: primo genitore, verticale, corsia 0");
        CHECK(l0->n == 2 && pt_eq(l0->pts[0], 0, 0) && pt_eq(l0->pts[1], 0, 1),
              "arco 0: da (0,0) a (0,1)");
        /* diramazione: verticale nella corsia del figlio fino alla riga del
         * genitore, poi orizzontale fino alla corsia del genitore */
        CHECK(l1->kind == RENDER_LINE_BRANCH && l1->n == 3 && !l1->dashed &&
                  l1->lane == 0,
              "arco 1: diramazione, 3 punti, corsia 0");
        CHECK(l1->n == 3 && pt_eq(l1->pts[0], 0, 1) && pt_eq(l1->pts[1], 0, 2) &&
                  pt_eq(l1->pts[2], 1, 2),
              "arco 1: (0,1) -> (0,2) -> (1,2)");
        /* merge: orizzontale alla riga del commit fino alla corsia del
         * genitore, poi verticale in quella corsia fino al genitore */
        CHECK(l2->kind == RENDER_LINE_MERGE_PARENT && l2->n == 3 &&
                  !l2->dashed && l2->lane == 1,
              "arco 2: merge, 3 punti, corsia 1");
        CHECK(l2->n == 3 && pt_eq(l2->pts[0], 1, 2) && pt_eq(l2->pts[1], 0, 2) &&
                  pt_eq(l2->pts[2], 0, 0),
              "arco 2: (1,2) -> (0,2) -> (0,0)");
        CHECK(l0->from == 0 && l0->to == 1 && l1->from == 1 && l1->to == 2 &&
                  l2->from == 2 && l2->to == 0,
              "archi: estremi (indici dei commit)");
    }
    CHECK(sc.dots[0].merge_target, "merge: anello sulla destinazione");
    CHECK(!sc.dots[1].merge_target && !sc.dots[2].merge_target,
          "merge: anello solo sulla destinazione");

    /* ricerca sotto il puntatore (funzioni pure della selezione) */
    CHECK(render_commit_at(&sc, 0.0, 0.0, 0.5, 0.5) == 0,
          "commit_at: il punto (0,0) e' il commit 0");
    CHECK(render_commit_at(&sc, 1.0, 2.0, 0.3, 0.3) == 2,
          "commit_at: il punto (1,2) e' il commit 2");
    CHECK(render_commit_at(&sc, 0.6, 0.6, 0.4, 0.4) == NO_IDX,
          "commit_at: fuori raggio nessun commit");
    CHECK(render_commit_at(&sc, 0.0, 0.0, 0.0, 0.5) == NO_IDX,
          "commit_at: raggio nullo nessun commit");
    CHECK(render_has_commit(&sc, 1), "has_commit: commit visibile");
    CHECK(!render_has_commit(&sc, 3), "has_commit: commit assente");
    CHECK(!render_has_commit(NULL, 0), "has_commit: scena nulla");

    render_free(&sc);
}

/* Caso di controllo del merge: il branch b continua dopo il merge (Q1, Q2
 * sopra M). Il layout atteso, per riga: Q2, Q1, M (merge), M1, P2, P1, A.
 * L'arco di merge scende nella corsia di b da M fino a P2 e la destinazione
 * (P2) e' marcata; la punta del branch non lo e'. */
static void test_merge_continuation(void)
{
    Layout lay;
    memset(&lay, 0, sizeof lay);

    LayoutCommit commits[7];
    memset(commits, 0, sizeof commits);
    /* riga, corsia, proprietario: main = 0 (A, M1, M), b = 1 */
    size_t rows[7] = {0, 1, 2, 3, 4, 5, 6};
    size_t lanes[7] = {1, 1, 0, 0, 1, 1, 0};
    size_t owners[7] = {1, 1, 0, 0, 1, 1, 0};
    for (size_t i = 0; i < 7; i++) {
        commits[i].commit = i;
        commits[i].row = rows[i];
        commits[i].lane = lanes[i];
        commits[i].owner = owners[i];
    }

    LayoutCommitEdge ce[7];
    memset(ce, 0, sizeof ce);
    size_t from[7] = {0, 1, 2, 2, 3, 4, 5};
    size_t to[7] = {1, 2, 3, 4, 6, 5, 6};
    LayoutCommitEdgeKind kind[7] = {
        LAYOUT_CEDGE_FIRST_PARENT, LAYOUT_CEDGE_FIRST_PARENT,
        LAYOUT_CEDGE_FIRST_PARENT, LAYOUT_CEDGE_MERGE_PARENT,
        LAYOUT_CEDGE_FIRST_PARENT, LAYOUT_CEDGE_FIRST_PARENT,
        LAYOUT_CEDGE_BRANCH,
    };
    for (size_t i = 0; i < 7; i++) {
        ce[i].from = from[i];
        ce[i].to = to[i];
        ce[i].kind = kind[i];
    }

    lay.commits = commits;
    lay.commit_count = 7;
    lay.cedges = ce;
    lay.cedge_count = 7;
    lay.lanes = 2;
    lay.rows = 7;

    Render sc;
    render_build(&sc, NULL, NULL, &lay, NULL);
    CHECK(sc.dot_count == 7 && sc.line_count == 7,
          "merge che prosegue: %zu punti, %zu archi (attesi 7, 7)", sc.dot_count,
          sc.line_count);
    if (sc.dot_count == 7 && sc.line_count == 7) {
        CHECK(sc.dots[4].merge_target, "merge che prosegue: anello su P2");
        CHECK(!sc.dots[2].merge_target && !sc.dots[0].merge_target,
              "merge che prosegue: niente anello su M e su Q2");
        const RenderLine *m = &sc.lines[3];
        CHECK(m->kind == RENDER_LINE_MERGE_PARENT && m->from == 2 && m->to == 4,
              "merge che prosegue: arco M -> P2");
        CHECK(m->n == 3 && pt_eq(m->pts[0], 0, 2) && pt_eq(m->pts[1], 1, 2) &&
                  pt_eq(m->pts[2], 1, 4),
              "merge che prosegue: orizzontale a riga 2, poi verticale fino a P2");
    }
    render_free(&sc);
}

/* feature integra M1, poi main avanza a M2: il merge non deve toccare
 * M2, anche se M1 e M2 hanno lo stesso proprietario. */
static void test_merge_bypass(void)
{
    LayoutCommit cells[] = {{0, 0, 1, 1}, {1, 1, 0, 0}, {2, 2, 0, 0}};
    LayoutCommitEdge edge = {0, 2, LAYOUT_CEDGE_MERGE_PARENT};
    Layout lay = {.commits = cells, .commit_count = 3, .rows = 3, .lanes = 2,
                  .cedges = &edge, .cedge_count = 1};
    for (size_t side = 0; side < 2; ++side) {
        cells[0].lane = 1 - side;
        cells[1].lane = cells[2].lane = side;
        Render sc;
        render_build(&sc, NULL, NULL, &lay, NULL);
        check_paths(&sc, &lay, "merge su M1");
        const RenderLine *ln = sc.lines;
        CHECK(sc.line_count == 1 && ln->n == 4 &&
              pt_eq(ln->pts[0], 1 - side, 0) && pt_eq(ln->pts[1], 0.5, 0) &&
              pt_eq(ln->pts[2], 0.5, 2) && pt_eq(ln->pts[3], side, 2) &&
              sc.dots[2].merge_target && !sc.dots[1].merge_target,
              "merge su M1: deviazione errata (lato %zu)", side);
        render_free(&sc);
        bool visible[] = {true, false, true};
        RenderFilter filter = {visible, 0};
        render_build(&sc, NULL, NULL, &lay, &filter);
        CHECK(sc.line_count == 1 && sc.lines[0].n == 3,
              "merge su M1: deviazione inutile con M2 nascosto");
        render_free(&sc);
    }
}

/* ---- layout vuoto --------------------------------------------------------- */

static void test_empty(void)
{
    Layout lay;
    memset(&lay, 0, sizeof lay);
    Render sc;
    render_build(&sc, NULL, NULL, &lay, NULL);
    CHECK(sc.dot_count == 0 && sc.line_count == 0 && sc.anchor_count == 0 &&
              sc.block_count == 0,
          "scena vuota");
    CHECK(sc.lane_count == 0 && sc.rows == 0, "corsie e righe a zero");
    render_free(&sc);

    /* render_build con lay NULL non deve toccare nulla di pericoloso */
    Render sc2;
    render_build(&sc2, NULL, NULL, NULL, NULL);
    CHECK(sc2.dot_count == 0 && sc2.line_count == 0, "lay NULL: scena vuota");
    render_free(&sc2);
}

/* ---- palette -------------------------------------------------------------- */

static void test_palette(void)
{
    uint8_t a[3], b[3], c[3];
    render_lane_color(3, a);
    render_lane_color(3, b);
    CHECK(memcmp(a, b, 3) == 0, "colore deterministico");
    render_lane_color(3 + RENDER_PALETTE_SIZE, c);
    CHECK(memcmp(a, c, 3) == 0, "palette ciclica di %d", RENDER_PALETTE_SIZE);
    render_lane_color(0, a);
    render_lane_color(1, b);
    CHECK(memcmp(a, b, 3) != 0, "corsie adiacenti con colori diversi");
}

static void test_line_colors(void)
{
    RenderLine chain, merge, amb;
    memset(&chain, 0, sizeof chain);
    memset(&merge, 0, sizeof merge);
    memset(&amb, 0, sizeof amb);
    chain.lane = merge.lane = amb.lane = 2;
    chain.kind = RENDER_LINE_FIRST_PARENT;
    merge.kind = RENDER_LINE_MERGE_PARENT;
    amb.kind = RENDER_LINE_BRANCH;
    amb.dashed = true;

    uint8_t c[3], m[3], a[3], raw[3];
    render_line_color(&chain, c);
    render_line_color(&merge, m);
    render_line_color(&amb, a);
    render_lane_color(2, raw);
    CHECK(memcmp(c, raw, 3) != 0,
          "colore linea: catena distinta dalla palette delle corsie");
    CHECK(memcmp(c, m, 3) != 0, "colore linea: merge distinto dalla catena");
    CHECK(memcmp(c, a, 3) != 0,
          "colore linea: relazione ambigua distinta dalla catena");
    uint8_t c2[3];
    render_line_color(&chain, c2);
    CHECK(memcmp(c, c2, 3) == 0, "colore linea deterministico");
}

/* ---- caricamento comune --------------------------------------------------- */

static bool build_layout(const char *repo, GitData *data, GraphConfig *cfg,
                         History *hist, Layout *lay)
{
    char err[1024];
    if (!gitdata_load(data, repo, err, sizeof err)) {
        CHECK(false, "repository '%s' non caricabile: %s", repo, err);
        return false;
    }
    /* configurazione implicita (tronco main): i repository sintetici non hanno
     * graph.cfg, e sul repository di prova la sezione [parents] non cambia il
     * percorso degli archi tra commit (segue sempre i genitori reali). */
    char **names = xmalloc((data->ref_count ? data->ref_count : 1) *
                           sizeof(char *));
    size_t nn = 0;
    for (size_t i = 0; i < data->ref_count; i++)
        if (data->refs[i].kind == REF_LOCAL_BRANCH)
            names[nn++] = data->refs[i].name;
    memset(cfg, 0, sizeof *cfg);
    config_set_implicit_trunk(cfg, names, nn);
    free(names);
    if (!history_build(hist, data, cfg, err, sizeof err)) {
        CHECK(false, "history_build su '%s': %s", repo, err);
        config_free(cfg);
        gitdata_free(data);
        return false;
    }
    layout_build(lay, hist);
    return true;
}

static void free_all(GitData *data, GraphConfig *cfg, History *hist,
                     Layout *lay)
{
    layout_free(lay);
    history_free(hist);
    config_free(cfg);
    gitdata_free(data);
}

/* ---- blocchi dei branch ed etichette dei tag ------------------------------- */

/* Il testo contiene `name` come nome a se' stante (separatore ", ")? */
static bool text_has_token(const char *text, const char *name)
{
    size_t nl = strlen(name);
    const char *p = text;
    for (;;) {
        const char *comma = strstr(p, ", ");
        size_t seg = comma ? (size_t)(comma - p) : strlen(p);
        if (seg == nl && strncmp(p, name, nl) == 0)
            return true;
        if (!comma)
            return false;
        p = comma + 2;
    }
}

static int cmp_size(const void *pa, const void *pb)
{
    size_t a = *(const size_t *)pa;
    size_t b = *(const size_t *)pb;
    return a < b ? -1 : (a > b ? 1 : 0);
}

static size_t find_message_commit(const GitData *data, const char *prefix)
{
    size_t len = strlen(prefix);
    for (size_t ci = 0; ci < data->commit_count; ci++)
        if (strncmp(data->commits[ci].message, prefix, len) == 0)
            return ci;
    return NO_IDX;
}

/* Il piu' vecchio commit posseduto dal branch `bi` (NO_IDX se non ne possiede
 * o non ne ha di visibili); `owns` dice se possiede almeno un commit. */
static size_t branch_oldest_owned(const Layout *lay, size_t bi, bool *owns)
{
    size_t best = NO_IDX;
    *owns = false;
    for (size_t ci = 0; ci < lay->commit_count; ci++) {
        if (lay->commits[ci].owner != bi)
            continue;
        *owns = true;
        if (best == NO_IDX || ci > best)
            best = ci;
    }
    return best;
}

/* Commit atteso per il blocco del branch `bi`: il piu' vecchio commit
 * posseduto dal ramo; un riferimento senza commit propri usa il primo commit
 * solo di un branch con la stessa punta (alias specchio), altrimenti resta
 * sulla propria punta. Ritorna NO_IDX se la punta e' fuori dal log. */
static size_t expected_branch_anchor(const Layout *lay, const History *hist,
                                     size_t bi)
{
    size_t tip_row = lay->nodes[bi].row;
    if (tip_row == NO_IDX || tip_row >= lay->rows)
        return NO_IDX;
    bool owns = false;
    size_t best = branch_oldest_owned(lay, bi, &owns);
    if (owns)
        return best != NO_IDX ? best : tip_row;
    size_t tip = hist->branches[bi].tip_pos;
    if (tip != NO_IDX && tip < lay->commit_count) {
        for (size_t j = 0; j < hist->branch_count; j++) {
            if (j == bi || hist->branches[j].tip_pos != tip)
                continue;
            bool jowns = false;
            size_t jbest = branch_oldest_owned(lay, j, &jowns);
            if (jowns && jbest != NO_IDX)
                return jbest;
        }
    }
    return tip_row;
}

/* Numero di blocchi attesi: uno per commit di partenza di almeno un branch
 * visibile. I branch sullo stesso commit condividono un solo riquadro. */
static size_t expected_branch_blocks(const History *hist, const Layout *lay)
{
    size_t cap = hist ? hist->branch_count : 0;
    size_t *keys = xmalloc((cap ? cap : 1) * sizeof(size_t));
    size_t n = 0;
    for (size_t i = 0; hist && i < hist->branch_count; i++) {
        size_t anchor = expected_branch_anchor(lay, hist, i);
        if (anchor == NO_IDX)
            continue;
        keys[n++] = anchor;
    }
    qsort(keys, n, sizeof(size_t), cmp_size);
    size_t blocks = 0;
    for (size_t i = 0; i < n; i++)
        if (i == 0 || keys[i] != keys[i - 1])
            blocks++;
    free(keys);
    return blocks;
}

/* Numero di etichette attese: una per commit puntato da almeno un tag nel
 * log. I tag sullo stesso commit condividono una sola etichetta. */
static size_t expected_tag_groups(const GitData *data, const Layout *lay)
{
    size_t cap = data ? data->ref_count : 0;
    size_t *keys = xmalloc((cap ? cap : 1) * sizeof(size_t));
    size_t n = 0;
    for (size_t i = 0; data && i < data->ref_count; i++) {
        if (data->refs[i].kind != REF_TAG)
            continue;
        size_t ci = gitdata_find_commit(data, data->refs[i].target);
        if (ci == NO_IDX || ci >= lay->commit_count)
            continue;
        keys[n++] = ci;
    }
    qsort(keys, n, sizeof(size_t), cmp_size);
    size_t groups = 0;
    for (size_t i = 0; i < n; i++)
        if (i == 0 || keys[i] != keys[i - 1])
            groups++;
    free(keys);
    return groups;
}

static bool actual_rects_overlap(const RenderAnchor *a, const RenderAnchor *b)
{
    double ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
    render_label_rect(a, &ax0, &ay0, &ax1, &ay1);
    render_label_rect(b, &bx0, &by0, &bx1, &by1);
    return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
}

static bool rect_coords_overlap(double ax0, double ay0, double ax1, double ay1,
                                double bx0, double by0, double bx1, double by1)
{
    return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
}

static bool anchor_overlaps_block(const RenderAnchor *a,
                                  const RenderBranchBlock *b)
{
    double ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
    render_label_rect(a, &ax0, &ay0, &ax1, &ay1);
    render_block_rect(b, &bx0, &by0, &bx1, &by1);
    return rect_coords_overlap(ax0, ay0, ax1, ay1, bx0, by0, bx1, by1);
}

static bool blocks_overlap(const RenderBranchBlock *a,
                           const RenderBranchBlock *b)
{
    double ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
    render_block_rect(a, &ax0, &ay0, &ax1, &ay1);
    render_block_rect(b, &bx0, &by0, &bx1, &by1);
    return rect_coords_overlap(ax0, ay0, ax1, ay1, bx0, by0, bx1, by1);
}

/* Gruppo con due locali e un remoto sulla stessa punta: il rappresentante e'
 * il locale HEAD anche se il nome viene dopo in ordine alfabetico; il testo
 * del blocco lo mette per primo, cosi' l'abbreviazione non lo nasconde. Il
 * filtro dei soli locali toglie il remoto dal gruppo. */
static void test_head_representative(void)
{
    static const char *const hash = "4444444444444444444444444444444444444444";
    GitCommit commits[1];
    memset(commits, 0, sizeof commits);
    commits[0].hash = (char *)hash;
    commits[0].message = (char *)"M";
    StrMap *map = strmap_new();
    strmap_put(map, hash, (void *)(uintptr_t)1);
    GitData data;
    memset(&data, 0, sizeof data);
    data.commits = commits;
    data.commit_count = 1;
    data.by_hash = map;

    static const char *const names[3] = { "feature", "main", "origin/main" };
    BranchNode branches[3];
    memset(branches, 0, sizeof branches);
    for (size_t i = 0; i < 3; i++) {
        branches[i].name = (char *)names[i];
        branches[i].tip_pos = 0;
        branches[i].is_head = (i == 1);
        branches[i].is_remote = (i == 2);
    }
    History hist;
    memset(&hist, 0, sizeof hist);
    hist.branches = branches;
    hist.branch_count = 3;

    LayoutCommit cells[1];
    memset(cells, 0, sizeof cells);
    cells[0].commit = 0;
    cells[0].row = 0;
    cells[0].lane = 0;
    cells[0].owner = 0; /* feature possiede il commit; main ne eredita la punta */
    LayoutNode nodes[3];
    memset(nodes, 0, sizeof nodes);
    for (size_t i = 0; i < 3; i++) {
        nodes[i].branch = i;
        nodes[i].row = 0;
        nodes[i].lane = 0;
        nodes[i].label_of = NO_IDX;
    }
    Layout lay;
    memset(&lay, 0, sizeof lay);
    lay.nodes = nodes;
    lay.node_count = 3;
    lay.commits = cells;
    lay.commit_count = 1;
    lay.rows = 1;
    lay.lanes = 1;

    Render sc;
    render_build(&sc, &data, &hist, &lay, NULL);
    CHECK(sc.block_count == 1 && sc.anchor_count == 0,
          "gruppo HEAD: attesi 1 blocco e 0 tag, ottenuti %zu e %zu",
          sc.block_count, sc.anchor_count);
    if (sc.block_count == 1) {
        const RenderBranchBlock *b = &sc.blocks[0];
        CHECK(b->branch == 1,
              "gruppo HEAD: rappresentante atteso main, ottenuto %zu",
              b->branch);
        CHECK(b->is_head && b->has_local && b->has_remote &&
                  b->branch_count == 3 && render_block_has_branch(b, 0) &&
                  render_block_has_branch(b, 1) &&
                  render_block_has_branch(b, 2),
              "gruppo HEAD: contenuto del blocco errato");
        CHECK(strcmp(b->text, "main, feature, origin/main") == 0,
              "gruppo HEAD: il rappresentante non e' per primo ('%s')",
              b->text);
        double x0, y0, x1, y1;
        render_block_rect(b, &x0, &y0, &x1, &y1);
        CHECK(b->w == RENDER_CARD_W && b->h == RENDER_CARD_H,
              "gruppo HEAD: il blocco non ha le misure fisse della card");
        CHECK(sc.rows == 2 && b->row == 0 &&
                  b->p.y == (double)b->row + RENDER_BLOCK_DY,
              "gruppo HEAD: il blocco non occupa una riga propria sotto il "
              "commit");
        CHECK(y0 > 0.5 && y1 < 1.5,
              "gruppo HEAD: il blocco nominale esce dalla propria riga");
        CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
              "gruppo HEAD: extent non copre il blocco");
    }
    render_free(&sc);

    RenderFilter f = { NULL, RENDER_F_HIDE_REMOTES };
    render_build(&sc, &data, &hist, &lay, &f);
    CHECK(sc.block_count == 1 && sc.anchor_count == 0,
          "gruppo locale: attesi 1 blocco e 0 tag, ottenuti %zu e %zu",
          sc.block_count, sc.anchor_count);
    if (sc.block_count == 1) {
        const RenderBranchBlock *b = &sc.blocks[0];
        CHECK(b->branch == 1 && b->is_head && b->has_local &&
                  !b->has_remote && b->branch_count == 2 &&
                  render_block_has_branch(b, 0) &&
                  render_block_has_branch(b, 1) &&
                  !render_block_has_branch(b, 2),
              "gruppo locale: il remoto non e' uscito o il rappresentante e' "
              "cambiato");
        CHECK(strcmp(b->text, "main, feature") == 0,
              "gruppo locale: testo del blocco errato ('%s')", b->text);
    }
    render_free(&sc);
    strmap_free(map);
}

/* ---- collisioni fra blocchi branch ed etichette tag ----------------------- */

static void test_label_collisions(void)
{
    static const char *const hashes[5] = {
        "0000000000000000000000000000000000000000",
        "1111111111111111111111111111111111111111",
        "2222222222222222222222222222222222222222",
        "3333333333333333333333333333333333333333",
        "4444444444444444444444444444444444444444",
    };
    static const size_t tag_commits[3] = { 0, 3, 4 };
    static const char *const names[3] = {
        "feature/very-long-branch-name-alpha",
        "release/another-long-branch-beta",
        "origin/remote-only-branch-gamma",
    };
    static const char *const tags[3] = {
        "v1.0-long-annotated-tag-name",
        "v1.1-second-long-tag-name",
        "v1.2-third-long-tag-name",
    };
    GitCommit commits[5];
    memset(commits, 0, sizeof commits);
    for (size_t i = 0; i < 5; i++) {
        commits[i].hash = (char *)hashes[i];
        commits[i].message = (char *)"m";
    }
    GitRef refs[3];
    memset(refs, 0, sizeof refs);
    for (size_t i = 0; i < 3; i++) {
        refs[i].name = (char *)tags[i];
        refs[i].target = (char *)hashes[tag_commits[i]];
        refs[i].kind = REF_TAG;
    }
    StrMap *map = strmap_new();
    for (size_t i = 0; i < 5; i++)
        strmap_put(map, hashes[i], (void *)(uintptr_t)(i + 1));
    GitData data;
    memset(&data, 0, sizeof data);
    data.commits = commits;
    data.commit_count = 5;
    data.refs = refs;
    data.ref_count = 3;
    data.by_hash = map;

    BranchNode branches[3];
    memset(branches, 0, sizeof branches);
    for (size_t i = 0; i < 3; i++) {
        branches[i].name = (char *)names[i];
        branches[i].tip_pos = i;
        /* HEAD non e' il primo branch in ordine alfabetico: il rappresentante
         * del gruppo deve comunque preferirlo */
        branches[i].is_head = (i == 1);
        branches[i].is_remote = (i == 2);
    }
    History hist;
    memset(&hist, 0, sizeof hist);
    hist.branches = branches;
    hist.branch_count = 3;

    LayoutCommit cells[5];
    memset(cells, 0, sizeof cells);
    for (size_t i = 0; i < 5; i++) {
        cells[i].commit = i;
        cells[i].row = i;
        cells[i].lane = 0; /* stessa corsia: collisione orizzontale certa */
        cells[i].owner = i < 3 ? i : NO_IDX;
    }
    LayoutNode nodes[3];
    memset(nodes, 0, sizeof nodes);
    for (size_t i = 0; i < 3; i++) {
        nodes[i].branch = i;
        nodes[i].row = i; /* tre commit vicini, uno per riga */
        nodes[i].lane = 0;
        nodes[i].label_of = NO_IDX;
    }
    Layout lay;
    memset(&lay, 0, sizeof lay);
    lay.nodes = nodes;
    lay.node_count = 3;
    lay.commits = cells;
    lay.commit_count = 5;
    lay.rows = 5;
    lay.lanes = 1;

    Render sc;
    render_build(&sc, &data, &hist, &lay, NULL);
    CHECK(sc.block_count == 3,
          "collisioni: attesi 3 blocchi branch (primo commit per ramo), "
          "ottenuti %zu",
          sc.block_count);
    CHECK(sc.anchor_count == 3,
          "collisioni: attese 3 etichette tag, ottenute %zu", sc.anchor_count);
    CHECK(sc.rows == 8,
          "collisioni: attese 8 righe (5 commit + 3 nodi branch), ottenute %zu",
          sc.rows);
    CHECK(sc.extent_x > 0.0, "collisioni: extent orizzontale calcolato");
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        CHECK(b->branch_count >= 1 && b->branches != NULL,
              "collisioni: branch del blocco non registrati");
        CHECK(render_block_has_branch(b, b->branch),
              "collisioni: il rappresentante non appartiene al blocco");
        double want_row = 2.0 * (double)b->commit;
        CHECK(b->commit < 3 && (double)b->row == want_row &&
                  b->p.x == 0.0 &&
                  b->p.y == (double)b->row + RENDER_BLOCK_DY,
              "collisioni: blocco branch non in riga propria sotto il commit");
    }
    for (size_t i = 0; i < sc.anchor_count; i++) {
        const RenderAnchor *a = &sc.anchors[i];
        double want_row = a->commit == 0 ? 0.0 : (double)a->commit + 3.0;
        CHECK(a->kind == RENDER_LABEL_TAG &&
                  (a->commit == 0 || a->commit == 3 || a->commit == 4) &&
                  (double)a->row == want_row && a->p.x == 0.0 &&
                  a->p.y == (double)a->row,
              "collisioni: etichetta tag non ancorata al commit puntato");
    }

    /* card tutte uguali (come il disegnatore): 134px = 0.67 corsie di
     * larghezza, 24px = 24/56 di riga di altezza. Ogni blocco occupa una riga
     * propria sotto il commit, senza toccarne la card ne' uscire dalla propria
     * riga. */
    const double commit_half = RENDER_CARD_H / 2.0;
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        double x0, y0, x1, y1;
        CHECK(b->w == RENDER_CARD_W && b->h == RENDER_CARD_H,
              "collisioni: il blocco %zu non ha le misure fisse della card", i);
        render_block_rect(b, &x0, &y0, &x1, &y1);
        CHECK(fabs((x1 - x0) - RENDER_CARD_W) < 1e-12 &&
                  fabs((y1 - y0) - RENDER_CARD_H) < 1e-12,
              "collisioni: rettangolo del blocco %zu di misura diversa", i);
        CHECK(y0 > (double)b->row + commit_half && y0 > b->p.y - 0.5 &&
                  y1 < b->p.y + 0.5,
              "collisioni: blocco branch fuori dalla propria riga sotto il "
              "commit");
        CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
              "collisioni: extent non copre il blocco %zu", i);
    }
    for (size_t i = 0; i < sc.anchor_count; i++) {
        const RenderAnchor *a = &sc.anchors[i];
        CHECK(a->w == RENDER_CARD_W && a->h == RENDER_LABEL_H,
               "collisioni: il tag %zu non ha le misure attese", i);
        double x0, y0, x1, y1;
        render_label_rect(a, &x0, &y0, &x1, &y1);
        CHECK(fabs((x1 - x0) - RENDER_CARD_W) < 1e-12 &&
                   fabs((y1 - y0) - RENDER_LABEL_H) < 1e-12,
               "collisioni: rettangolo del tag %zu di misura diversa", i);
    }
    for (size_t i = 0; i < sc.block_count; i++)
        for (size_t j = i + 1; j < sc.block_count; j++)
            CHECK(!blocks_overlap(&sc.blocks[i], &sc.blocks[j]),
                  "collisioni: blocchi branch sovrapposti");

    /* gia' con le misure nominali (prima del font) i tag non toccano i
     * blocchi-branch delle righe vicine */
    bool nominal_cross = false;
    for (size_t i = 0; i < sc.anchor_count && !nominal_cross; i++)
        for (size_t j = 0; j < sc.block_count && !nominal_cross; j++)
            if (anchor_overlaps_block(&sc.anchors[i], &sc.blocks[j]))
                nominal_cross = true;
    CHECK(!nominal_cross,
          "collisioni: tag e blocco sovrapposti gia' con misure nominali");

    /* simula le misure reali del font (piu' larghe e alte del nominale) */
    for (size_t i = 0; i < sc.anchor_count; i++) {
        RenderAnchor *a = &sc.anchors[i];
        a->w = 0.45 + 0.42 * (double)strlen(a->text);
        a->h = 1.05;
    }
    render_relayout_labels(&sc);

    bool overlaps = false;
    for (size_t i = 0; i < sc.anchor_count && !overlaps; i++)
        for (size_t j = i + 1; j < sc.anchor_count && !overlaps; j++)
            if (actual_rects_overlap(&sc.anchors[i], &sc.anchors[j]))
                overlaps = true;
    CHECK(!overlaps, "collisioni: etichette tag di commit vicini sovrapposte");

    bool cross_overlap = false;
    for (size_t i = 0; i < sc.anchor_count && !cross_overlap; i++)
        for (size_t j = 0; j < sc.block_count && !cross_overlap; j++)
            if (anchor_overlaps_block(&sc.anchors[i], &sc.blocks[j]))
                cross_overlap = true;
    CHECK(!cross_overlap,
          "collisioni: un'etichetta di tag tocca un blocco branch");

    /* le etichette tag dei commit vicini sulla stessa corsia devono essere
     * state spostate (commit 3 e 4 sono consecutivi senza blocchi in mezzo) */
    bool moved = false;
    for (size_t i = 0; i < sc.anchor_count; i++) {
        const RenderAnchor *a = &sc.anchors[i];
        if (a->commit == 4 && a->slot > 0.0)
            moved = true;
    }
    CHECK(moved, "collisioni: etichetta del commit vicino non spostata");

    /* hit-test coerente con il rettangolo reale di ogni etichetta; il centro
     * non sale mai sopra la riga 0 del grafo */
    for (size_t i = 0; i < sc.anchor_count; i++) {
        double x0, y0, x1, y1;
        render_label_rect(&sc.anchors[i], &x0, &y0, &x1, &y1);
        CHECK((double)sc.anchors[i].slot >= -(double)sc.anchors[i].p.y,
              "collisioni: etichetta %zu sopra la riga 0", i);
        CHECK(render_label_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == i,
              "collisioni: hit-test incoerente per l'etichetta %zu", i);
        CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
              "collisioni: extent non copre l'etichetta %zu", i);
    }
    for (size_t i = 0; i < sc.block_count; i++) {
        double x0, y0, x1, y1;
        render_block_rect(&sc.blocks[i], &x0, &y0, &x1, &y1);
        CHECK(render_block_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == i,
              "collisioni: hit-test incoerente per il blocco %zu", i);
        CHECK(render_block_at(&sc, x0 - 0.01, (y0 + y1) / 2.0) == NO_IDX,
              "collisioni: blocco %zu colpito fuori dal rettangolo", i);
    }
    CHECK(render_label_at(&sc, -5.0, -5.0) == NO_IDX,
          "collisioni: hit-test fuori dalle etichette");
    CHECK(render_block_at(&sc, -5.0, -5.0) == NO_IDX,
          "collisioni: hit-test fuori dai blocchi");

    /* il ricalcolo e' deterministico (stessi slot a parita' di misure) */
    double slots[6];
    for (size_t i = 0; i < sc.anchor_count && i < 6; i++)
        slots[i] = sc.anchors[i].slot;
    render_relayout_labels(&sc);
    bool same = true;
    for (size_t i = 0; i < sc.anchor_count && i < 6; i++)
        same = same && slots[i] == sc.anchors[i].slot;
    CHECK(same, "collisioni: secondo ricalcolo diverso");

    render_place_row_labels(&sc);
    for (size_t i = 0; i < sc.anchor_count; i++) {
        const RenderAnchor *a = &sc.anchors[i];
        double x0, y0, x1, y1;
        render_label_rect(a, &x0, &y0, &x1, &y1);
        CHECK(y0 > a->p.y - 1.0 + RENDER_CARD_H / 2.0 && y1 < a->p.y,
              "grafica a riquadri: tag troppo vicino alla card precedente o all'asse");
        CHECK(fabs((x0 - a->p.x) * 200.0 - 82.0) < 1e-9 &&
                  fabs(((y0 + y1) / 2.0 - a->p.y) * RENDER_ROW_PX + 28.0) < 1e-9 &&
                  fabs((y1 - y0) * RENDER_ROW_PX - 24.0) < 1e-9,
              "grafica a riquadri: posizione o altezza del tag errata");
        CHECK(render_label_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == i,
              "grafica a riquadri: hit-test etichetta");
        CHECK(sc.extent_x >= x1 && sc.extent_y >= y1,
              "grafica a riquadri: extent etichetta");
        for (size_t j = 0; j < i; j++)
            CHECK(!actual_rects_overlap(a, &sc.anchors[j]),
                  "grafica a riquadri: etichette sovrapposte");
    }
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        double x0, y0, x1, y1;
        render_block_rect(b, &x0, &y0, &x1, &y1);
        CHECK(b->w == RENDER_CARD_W && b->h == RENDER_CARD_H,
              "grafica a riquadri: blocco di misura diversa dalle card");
        CHECK(y0 > (double)b->row + RENDER_CARD_H / 2.0 && y0 > b->p.y - 0.5 &&
                  y1 < b->p.y + 0.5,
              "grafica a riquadri: blocco fuori dalla propria riga sotto il "
              "commit");
        CHECK(render_block_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == i,
              "grafica a riquadri: hit-test blocco");
        CHECK(sc.extent_x >= x1 && sc.extent_y >= y1,
              "grafica a riquadri: extent blocco");
        for (size_t j = 0; j < sc.anchor_count; j++)
            CHECK(!anchor_overlaps_block(&sc.anchors[j], b),
                  "grafica a riquadri: tag e blocco sovrapposti");
        for (size_t j = 0; j < i; j++)
            CHECK(!blocks_overlap(b, &sc.blocks[j]),
                  "grafica a riquadri: blocchi sovrapposti");
    }
    CHECK(render_commit_box_at(&sc, 0.32, 2.29, RENDER_CARD_W / 2.0,
                               RENDER_CARD_H / 2.0) == 1,
          "grafica a riquadri: angolo del rettangolo cliccabile");
    CHECK(render_commit_box_at(&sc, 0.34, 2.0, RENDER_CARD_W / 2.0,
                               RENDER_CARD_H / 2.0) == NO_IDX,
          "grafica a riquadri: click fuori dal rettangolo");

    render_free(&sc);
    strmap_free(map);
}

/* ---- controlli comuni su una scena --------------------------------------- */

/* Numero atteso di archi: uno per ogni arco tra commit con entrambe le punte
 * nel log. */
static size_t expected_edges(const Layout *lay)
{
    size_t n = 0;
    for (size_t e = 0; e < lay->cedge_count; e++)
        if (lay->cedges[e].from < lay->commit_count &&
            lay->cedges[e].to < lay->commit_count)
            n++;
    return n;
}

/* Anche un ramo configurato puo' partire da un tratto ancora condiviso. */
static size_t expected_dashed(const Layout *lay, const History *hist)
{
    size_t n = 0;
    for (size_t e = 0; e < lay->cedge_count; e++) {
        const LayoutCommitEdge *ce = &lay->cedges[e];
        if (ce->from >= lay->commit_count || ce->to >= lay->commit_count)
            continue;
        if (ce->kind != LAYOUT_CEDGE_BRANCH)
            continue;
        size_t owner = lay->commits[ce->from].owner;
        if (owner != NO_IDX && owner < hist->branch_count &&
            (hist->branches[owner].state == PARENT_AMBIGUOUS ||
             (hist->shared && hist->shared[ce->to])))
            n++;
    }
    return n;
}

static bool ambiguous_fork(const Layout *lay, const History *hist, const RenderLine *ln)
{
    size_t owner = lay->commits[ln->from].owner;
    return owner != NO_IDX && owner < hist->branch_count &&
           (hist->branches[owner].state == PARENT_AMBIGUOUS ||
            (hist->shared && hist->shared[ln->to]));
}

/* Verticale, gomito singolo o deviazione fra le corsie per i merge. */
static void check_line_shape(const Render *sc, const Layout *lay,
                             const History *hist, const char *tag)
{
    for (size_t i = 0; i < sc->line_count; i++) {
        const RenderLine *ln = &sc->lines[i];
        if (ln->n < 2 || ln->n > RENDER_MAX_POINTS) {
            CHECK(false, "%s: arco %zu con %zu punti", tag, i, ln->n);
            return;
        }
        if (ln->dashed &&
            (ln->kind != RENDER_LINE_BRANCH ||
             !ambiguous_fork(lay, hist, ln))) {
            CHECK(false, "%s: arco %zu tratteggiato senza padre ambiguo", tag, i);
            return;
        }
        if (!ln->dashed && ln->kind == RENDER_LINE_BRANCH &&
            ambiguous_fork(lay, hist, ln)) {
            CHECK(false, "%s: diramazione %zu ambigua ma non tratteggiata", tag,
                  i);
            return;
        }
        if (ln->pts[0].x != (double)(size_t)ln->pts[0].x ||
            ln->pts[0].y != (double)(size_t)ln->pts[0].y ||
            ln->pts[ln->n - 1].x != (double)(size_t)ln->pts[ln->n - 1].x ||
            ln->pts[ln->n - 1].y != (double)(size_t)ln->pts[ln->n - 1].y) {
            CHECK(false, "%s: arco %zu con estremi non interi", tag, i);
            return;
        }
        if (ln->lane != lay->commits[ln->from].lane) {
            CHECK(false, "%s: arco %zu con corsia diversa dal figlio", tag, i);
            return;
        }
        if (ln->n == 2) {
            if (ln->pts[0].x != ln->pts[1].x) {
                CHECK(false, "%s: arco %zu verticale con corsie diverse", tag, i);
                return;
            }
        } else if (ln->n == 4) {
            CHECK(ln->kind == RENDER_LINE_MERGE_PARENT &&
                  ln->pts[0].y == ln->pts[1].y && ln->pts[1].x == ln->pts[2].x &&
                  ln->pts[2].y == ln->pts[3].y &&
                  fabs(ln->pts[2].x - ln->pts[3].x) == 0.5,
                  "%s: deviazione errata per l'arco %zu", tag, i);
        } else if (ln->kind == RENDER_LINE_BRANCH) {
            if (ln->pts[0].x != ln->pts[1].x ||
                ln->pts[1].y != ln->pts[2].y) {
                CHECK(false, "%s: arco %zu di diramazione mal formato", tag, i);
                return;
            }
        } else {
            if (ln->pts[0].y != ln->pts[1].y ||
                ln->pts[1].x != ln->pts[2].x) {
                CHECK(false, "%s: arco %zu di merge mal formato", tag, i);
                return;
            }
        }
    }
    CHECK(true, "%s: forma degli archi coerente", tag);
}

/* Controlla una scena completa su un repository. */
static void check_scene(const char *repo, const char *tag)
{
    GitData data;
    GraphConfig cfg;
    History hist;
    Layout lay;
    if (!build_layout(repo, &data, &cfg, &hist, &lay)) {
        CHECK(false, "%s: repository non costruibile", tag);
        return;
    }
    Render sc;
    render_build(&sc, &data, &hist, &lay, NULL);

    /* punti: uno per commit, alla sua corsia e con le righe slittate dai
     * blocchi-branch inseriti nel grafo */
    CHECK(sc.dot_count == lay.commit_count, "%s: punti == commit (%zu vs %zu)",
          tag, sc.dot_count, lay.commit_count);
    CHECK(sc.lane_count == lay.lanes, "%s: corsie == layout", tag);
    size_t want_blocks = expected_branch_blocks(&hist, &lay);
    CHECK(sc.rows == lay.rows + want_blocks,
          "%s: righe == layout + blocchi branch (%zu vs %zu + %zu)", tag,
          sc.rows, lay.rows, want_blocks);
    for (size_t ci = 0; ci < sc.dot_count; ci++) {
        const RenderDot *d = &sc.dots[ci];
        const LayoutCommit *cell = &lay.commits[ci];
        size_t extra = 0;
        for (size_t bi = 0; bi < sc.block_count; bi++) {
            size_t bc = sc.blocks[bi].commit;
            if (bc < lay.commit_count &&
                lay.commits[bc].row < cell->row)
                extra++;
        }
        size_t want_row = cell->row + extra;
        if (d->lane != cell->lane || d->row != want_row ||
            d->commit != ci ||
            !pt_eq(d->p, (double)cell->lane, (double)want_row) ||
            d->shared != (hist.shared && hist.shared[ci]) ||
            d->anon != (cell->owner == NO_IDX && !d->shared)) {
            CHECK(false, "%s: punto %zu non coerente con la cella", tag, ci);
            break;
        }
    }

    size_t edges = expected_edges(&lay);
    CHECK(sc.line_count == edges, "%s: archi: attesi %zu, ottenuti %zu", tag,
          edges, sc.line_count);
    check_line_shape(&sc, &lay, &hist, tag);
    check_paths(&sc, &lay, tag);
    size_t dashed = 0;
    for (size_t i = 0; i < sc.line_count; i++)
        if (sc.lines[i].dashed)
            dashed++;
    CHECK(dashed == expected_dashed(&lay, &hist),
          "%s: diramazioni tratteggiate: attese %zu, ottenute %zu", tag,
          expected_dashed(&lay, &hist), dashed);

    /* blocchi branch: uno per commit di partenza, centrato sulla corsia del
     * commit e in una riga propria sotto di esso (RENDER_BLOCK_DY) */
    CHECK(sc.block_count == want_blocks,
          "%s: blocchi branch: attesi %zu, ottenuti %zu", tag, want_blocks,
          sc.block_count);
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        const RenderDot *base = NULL;
        for (size_t ci = 0; ci < sc.dot_count && !base; ci++)
            if (sc.dots[ci].commit == b->commit)
                base = &sc.dots[ci];
        bool ok = b->text && b->text[0] && b->row != NO_IDX &&
                  b->row < sc.rows && b->commit != NO_IDX && base != NULL &&
                  b->row == base->row &&
                  b->p.x == base->p.x &&
                  b->p.y == (double)b->row + RENDER_BLOCK_DY &&
                  b->w == RENDER_CARD_W && b->h == RENDER_CARD_H &&
                  b->branch_count >= 1 && b->branches != NULL &&
                  b->branch != NO_IDX && b->branch < hist.branch_count &&
                  render_block_has_branch(b, b->branch);
        if (ok) {
            for (size_t k = 0; k < b->branch_count; k++)
                if (b->branches[k] >= hist.branch_count)
                    ok = false;
        }
        if (!ok) {
            CHECK(false, "%s: blocco branch %zu non coerente col primo commit",
                  tag, i);
            break;
        }
    }
    /* etichette tag: una per commit puntato, alla corsia e riga del commit */
    CHECK(sc.anchor_count == expected_tag_groups(&data, &lay),
          "%s: etichette tag: attese %zu, ottenute %zu", tag,
          expected_tag_groups(&data, &lay), sc.anchor_count);
    for (size_t i = 0; i < sc.anchor_count; i++) {
        const RenderAnchor *a = &sc.anchors[i];
        const RenderDot *base = NULL;
        for (size_t ci = 0; ci < sc.dot_count && !base; ci++)
            if (sc.dots[ci].commit == a->commit)
                base = &sc.dots[ci];
        if (!a->text || !a->text[0] || a->row == NO_IDX ||
            a->row >= sc.rows || base == NULL || a->row != base->row ||
            a->p.x != base->p.x || a->p.y != (double)a->row ||
            a->w != RENDER_CARD_W || a->h != RENDER_LABEL_H ||
            a->kind != RENDER_LABEL_TAG) {
            CHECK(false, "%s: etichetta tag %zu non coerente col commit puntato",
                  tag, i);
            break;
        }
    }
    /* nessuna sovrapposizione fra etichette tag, ne' fra blocchi, e extent di
     * scorrimento sufficiente a raggiungere tutto e l'ultima riga/corsia */
    {
        bool global_overlap = false;
        for (size_t i = 0; i < sc.anchor_count && !global_overlap; i++)
            for (size_t j = i + 1; j < sc.anchor_count && !global_overlap; j++)
                if (actual_rects_overlap(&sc.anchors[i], &sc.anchors[j]))
                    global_overlap = true;
        CHECK(!global_overlap, "%s: etichette tag di commit vicini sovrapposte",
              tag);
        bool block_overlap = false;
        for (size_t i = 0; i < sc.block_count && !block_overlap; i++)
            for (size_t j = i + 1; j < sc.block_count && !block_overlap; j++)
                if (blocks_overlap(&sc.blocks[i], &sc.blocks[j]))
                    block_overlap = true;
        CHECK(!block_overlap, "%s: blocchi branch sovrapposti", tag);
        bool label_block_overlap = false;
        for (size_t i = 0; i < sc.anchor_count && !label_block_overlap; i++)
            for (size_t j = 0; j < sc.block_count && !label_block_overlap; j++)
                if (anchor_overlaps_block(&sc.anchors[i], &sc.blocks[j]))
                    label_block_overlap = true;
        CHECK(!label_block_overlap,
              "%s: etichette tag e blocchi branch sovrapposti", tag);
        CHECK(sc.extent_x >= (sc.lane_count > 0
                                  ? (double)(sc.lane_count - 1)
                                  : 0.0) - 1e-9,
              "%s: extent_x non copre le corsie", tag);
        CHECK(sc.extent_y >= (sc.rows > 0 ? (double)(sc.rows - 1) : 0.0) -
                                1e-9,
              "%s: extent_y non copre le righe", tag);
        for (size_t i = 0; i < sc.anchor_count; i++) {
            double x0, y0, x1, y1;
            render_label_rect(&sc.anchors[i], &x0, &y0, &x1, &y1);
            (void)x0;
            (void)y0;
            CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
                  "%s: extent non copre l'etichetta tag %zu", tag, i);
        }
        for (size_t i = 0; i < sc.block_count; i++) {
            double x0, y0, x1, y1;
            render_block_rect(&sc.blocks[i], &x0, &y0, &x1, &y1);
            (void)x0;
            (void)y0;
            CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
                  "%s: extent non copre il blocco branch %zu", tag, i);
        }
    }
    /* copertura: ogni branch e ogni tag con punta nel log compare nel tipo
     * giusto; il branch e' un blocco al suo primo commit, il tag un'etichetta
     * al commit puntato */
    for (size_t i = 0; i < hist.branch_count; i++) {
        size_t anchor = expected_branch_anchor(&lay, &hist, i);
        if (anchor == NO_IDX)
            continue;
        bool found = false;
        for (size_t j = 0; j < sc.block_count && !found; j++)
            found = sc.blocks[j].commit == anchor &&
                    text_has_token(sc.blocks[j].text, hist.branches[i].name);
        CHECK(found, "%s: branch '%s' senza blocco al primo commit", tag,
              hist.branches[i].name);
    }
    if (data.ref_count) {
        for (size_t i = 0; i < data.ref_count; i++) {
            if (data.refs[i].kind != REF_TAG)
                continue;
            size_t ci = gitdata_find_commit(&data, data.refs[i].target);
            if (ci == NO_IDX || ci >= lay.rows)
                continue;
            bool found = false;
            for (size_t j = 0; j < sc.anchor_count && !found; j++)
                found = sc.anchors[j].kind == RENDER_LABEL_TAG &&
                        sc.anchors[j].commit == ci &&
                        text_has_token(sc.anchors[j].text, data.refs[i].name);
            CHECK(found, "%s: tag '%s' senza etichetta", tag, data.refs[i].name);
        }
    }

    /* determinismo: seconda costruzione identica */
    Render sc2;
    render_build(&sc2, &data, &hist, &lay, NULL);
    CHECK(sc2.dot_count == sc.dot_count && sc2.line_count == sc.line_count &&
              sc2.anchor_count == sc.anchor_count &&
              sc2.block_count == sc.block_count,
          "%s: seconda costruzione: stesse lunghezze", tag);
    if (sc.dot_count == sc2.dot_count && sc.dot_count > 0)
        CHECK(memcmp(sc.dots, sc2.dots, sc.dot_count * sizeof(RenderDot)) == 0,
              "%s: punti identici fra due costruzioni", tag);
    if (sc.line_count == sc2.line_count && sc.line_count > 0)
        CHECK(memcmp(sc.lines, sc2.lines, sc.line_count * sizeof(RenderLine)) == 0,
              "%s: archi identici fra due costruzioni", tag);
    for (size_t i = 0; i < sc.anchor_count && i < sc2.anchor_count; i++) {
        const RenderAnchor *a = &sc.anchors[i];
        const RenderAnchor *b = &sc2.anchors[i];
        if (a->row != b->row || a->commit != b->commit || a->slot != b->slot ||
            a->kind != b->kind || a->p.x != b->p.x || a->p.y != b->p.y ||
            a->w != b->w || a->h != b->h || strcmp(a->text, b->text) != 0) {
            CHECK(false, "%s: etichetta %zu diversa fra due costruzioni", tag, i);
            break;
        }
        if (i + 1 == sc.anchor_count)
            CHECK(true, "%s: etichette identiche fra due costruzioni", tag);
    }
    for (size_t i = 0; i < sc.block_count && i < sc2.block_count; i++) {
        const RenderBranchBlock *a = &sc.blocks[i];
        const RenderBranchBlock *b = &sc2.blocks[i];
        bool ok = a->row == b->row && a->commit == b->commit &&
                  a->p.x == b->p.x && a->p.y == b->p.y && a->w == b->w &&
                  a->h == b->h && a->is_head == b->is_head &&
                  a->has_remote == b->has_remote &&
                  a->has_local == b->has_local && a->branch == b->branch &&
                  a->branch_count == b->branch_count &&
                  strcmp(a->text, b->text) == 0;
        for (size_t k = 0; ok && k < a->branch_count; k++)
            ok = a->branches[k] == b->branches[k];
        if (!ok) {
            CHECK(false, "%s: blocco branch %zu diverso fra due costruzioni",
                  tag, i);
            break;
        }
        if (i + 1 == sc.block_count)
            CHECK(true, "%s: blocchi identici fra due costruzioni", tag);
    }
    render_free(&sc2);

    printf("%s: %zu righe, %zu corsie, %zu archi, %zu blocchi, %zu tag\n", tag,
           sc.rows, sc.lane_count, sc.line_count, sc.block_count,
           sc.anchor_count);
    render_free(&sc);
    free_all(&data, &cfg, &hist, &lay);
}

/* ---- verifiche mirate sulle etichette del repository di prova ------------- */

/* Verifica blocchi e tag nel repository di prova: main e branch1 partono dal
 * loro primo commit; ff, pur puntando a un commit posseduto da main, resta
 * sulla propria punta F1 perche' non ha un alias con la stessa punta e commit
 * propri; un remoto sulla stessa punta del locale (origin/branch1,
 * origin/feature-x) ne eredita il primo commit; un remoto indietro con punta
 * diversa (origin/main) resta sulla propria punta. */
static void test_real_labels(const char *repo)
{
    GitData data;
    GraphConfig cfg;
    History hist;
    Layout lay;
    if (!build_layout(repo, &data, &cfg, &hist, &lay))
        return;
    Render sc;
    render_build(&sc, &data, &hist, &lay, NULL);

    size_t ff_b = history_find_branch(&hist, "ff");
    size_t main_b = history_find_branch(&hist, "main");
    size_t b1_b = history_find_branch(&hist, "branch1");
    size_t om_b = history_find_branch(&hist, "origin/main");
    size_t ob1_b = history_find_branch(&hist, "origin/branch1");
    size_t ofx_b = history_find_branch(&hist, "origin/feature-x");
    size_t up_b = history_find_branch(&hist, "upstream/main");
    size_t fx_b = history_find_branch(&hist, "feature/x");
    CHECK(ff_b != NO_IDX && main_b != NO_IDX && b1_b != NO_IDX &&
              om_b != NO_IDX && ob1_b != NO_IDX && ofx_b != NO_IDX &&
              up_b != NO_IDX && fx_b != NO_IDX,
          "blocchi branch: branch attesi assenti dal repository di prova");

    size_t a_ci = find_message_commit(&data, "A:");
    size_t f1_ci = find_message_commit(&data, "F1:");
    size_t b3_ci = find_message_commit(&data, "B3:");
    size_t c1_ci = find_message_commit(&data, "C1:");
    size_t fx1_ci = find_message_commit(&data, "FX1:");
    size_t merge_rm1_ci =
        find_message_commit(&data, "main: primo merge di rm");
    CHECK(a_ci != NO_IDX && f1_ci != NO_IDX && b3_ci != NO_IDX && c1_ci != NO_IDX &&
              fx1_ci != NO_IDX && merge_rm1_ci != NO_IDX,
          "blocchi branch: commit del repository di prova assenti");

    size_t main_anchor = main_b != NO_IDX
                             ? expected_branch_anchor(&lay, &hist, main_b)
                             : NO_IDX;
    size_t ff_anchor = ff_b != NO_IDX
                           ? expected_branch_anchor(&lay, &hist, ff_b)
                           : NO_IDX;
    CHECK(main_anchor == a_ci,
          "main: il blocco non e' ancorato alla radice A");
    CHECK(ff_b != NO_IDX && hist.branches[ff_b].tip_pos == f1_ci,
          "ff: la punta non e' il commit F1 del repository di prova");
    CHECK(ff_anchor == f1_ci,
          "ff: senza commit propri deve restare sulla propria punta F1");
    CHECK(ff_anchor != main_anchor,
          "ff: non deve essere spostato alla radice di main");

    bool saw_ff = false, ff_ok = false;
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        if (!saw_ff && text_has_token(b->text, "ff")) {
            saw_ff = true;
            ff_ok = b->commit == f1_ci &&
                    b->p.x == (double)lay.commits[b->commit].lane &&
                    b->p.y == (double)b->row + RENDER_BLOCK_DY &&
                    text_has_token(b->text, "upstream/main") &&
                    !text_has_token(b->text, "main");
        }
    }
    CHECK(saw_ff, "ff: nessun blocco branch");
    CHECK(ff_ok, "ff: blocco atteso sotto la punta F1 con upstream/main, "
                 "non unito a main");

    bool b1_start = false, b2_start = false;
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        CHECK(!hist.shared[b->commit], "blocco su un commit condiviso: %s", b->text);
        if (text_has_token(b->text, "branch2") && b->commit == c1_ci)
            b2_start = true;
        if (!text_has_token(b->text, "branch1"))
            continue;
        if (b->commit == b3_ci && text_has_token(b->text, "origin/branch1") &&
            render_block_has_branch(b, b1_b) &&
            b->branch == history_find_branch(&hist, "branch1"))
            b1_start = true;
    }
    CHECK(b2_start, "branch2: blocco atteso sul primo commit esclusivo C1");
    CHECK(b1_start, "branch1 e origin/branch1: blocco atteso insieme su B3 "
                    "col rappresentante branch1");

    bool fx_start = false;
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        if (text_has_token(b->text, "feature/x") &&
            text_has_token(b->text, "origin/feature-x") &&
            b->commit == fx1_ci && render_block_has_branch(b, fx_b))
            fx_start = true;
    }
    CHECK(fx_start, "feature/x e origin/feature-x: blocco atteso insieme "
                    "su FX1");

    bool om_ok = false;
    for (size_t i = 0; i < sc.block_count; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        if (text_has_token(b->text, "origin/main")) {
            size_t tip = hist.branches[om_b].tip_pos;
            om_ok = tip == merge_rm1_ci && b->commit == tip &&
                    !text_has_token(b->text, "main");
        }
    }
    CHECK(om_ok, "origin/main: remoto indietro atteso sotto la propria punta");
    CHECK(ob1_b != NO_IDX && ofx_b != NO_IDX && up_b != NO_IDX &&
              fx_b != NO_IDX,
          "blocchi branch: branch remoti/locali attesi assenti");

    bool has_tag = false;
    for (size_t i = 0; i < sc.anchor_count && !has_tag; i++)
        has_tag = sc.anchors[i].kind == RENDER_LABEL_TAG;
    CHECK(has_tag, "nessuna etichetta di tag nel repository di prova");

    /* ricerca sotto il puntatore: il centro del rettangolo nominale di un
     * blocco-branch lo ritrova; un punto a sinistra no. Anche il tag e'
     * cliccabile nel proprio rettangolo. */
    size_t bi = NO_IDX;
    for (size_t i = 0; i < sc.block_count && bi == NO_IDX; i++) {
        const RenderBranchBlock *b = &sc.blocks[i];
        if (b->branch != NO_IDX && text_has_token(b->text, "branch1"))
            bi = i;
    }
    CHECK(bi != NO_IDX, "block_at: blocco di branch1 assente");
    if (bi != NO_IDX) {
        const RenderBranchBlock *b = &sc.blocks[bi];
        double x0, y0, x1, y1;
        render_block_rect(b, &x0, &y0, &x1, &y1);
        CHECK(render_block_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == bi,
              "block_at: il centro del blocco lo ritrova");
        CHECK(render_block_at(&sc, x0 - 0.01, (y0 + y1) / 2.0) == NO_IDX,
              "block_at: fuori dal blocco nessun blocco");
        CHECK(b->branch == history_find_branch(&hist, "branch1"),
              "block_at: branch rappresentante del blocco");
        const RenderDot *base = NULL;
        for (size_t k = 0; k < sc.dot_count && !base; k++)
            if (sc.dots[k].commit == b->commit)
                base = &sc.dots[k];
        CHECK(b->commit == b3_ci && base != NULL &&
                  b->row == base->row && b->p.x == base->p.x &&
                  b->p.y == (double)b->row + RENDER_BLOCK_DY,
              "block_at: blocco in riga propria sotto il primo commit di "
              "branch1");
    }
    if (sc.anchor_count > 0) {
        const RenderAnchor *a = &sc.anchors[0];
        double x0, y0, x1, y1;
        render_label_rect(a, &x0, &y0, &x1, &y1);
        CHECK(render_label_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == 0,
              "label_at: il centro dell'etichetta tag la ritrova");
        CHECK(render_label_at(&sc, -5.0, -5.0) == NO_IDX,
              "label_at: fuori dalle etichette nessun tag");
    }

    /* dettagli di un commit di merge: hash completo, genitori con "merge",
     * riferimenti, ramo proprietario, stato e motivazione */
    size_t merge_ci = NO_IDX;
    for (size_t ci = 0; ci < data.commit_count && merge_ci == NO_IDX; ci++)
        if (data.commits[ci].parent_count > 1)
            merge_ci = ci;
    CHECK(merge_ci != NO_IDX, "dettagli: nessun merge nel repo di prova");
    if (merge_ci != NO_IDX) {
        char *t = render_details_text(&data, &hist, &lay, merge_ci, NO_IDX, 48);
        CHECK(t && strstr(t, data.commits[merge_ci].hash),
              "dettagli: hash completo assente");
        CHECK(t && strstr(t, "(merge)"), "dettagli: genitori senza (merge)");
        CHECK(t && strstr(t, "autore: ") && strstr(t, "data:   "),
              "dettagli: autore o data assenti");
        CHECK(t && strstr(t, "riferimenti:"), "dettagli: riferimenti assenti");
        CHECK(t && strstr(t, "ramo: ") && strstr(t, "stato: ") &&
                  strstr(t, "motivo: "),
              "dettagli: ramo, stato o motivazione assenti");
        free(t);
    }

    /* selezione di un branch ambiguo: intestazione e padre suggerito */
    size_t b1 = history_find_branch(&hist, "branch1");
    CHECK(b1 != NO_IDX, "dettagli: branch1 assente");
    if (b1 != NO_IDX && hist.branches[b1].tip_pos < data.commit_count) {
        char *t = render_details_text(&data, &hist, &lay,
                                      hist.branches[b1].tip_pos, b1, 48);
        CHECK(t && strstr(t, "selezione: branch branch1"),
              "dettagli: intestazione del branch selezionato assente");
        if (hist.branches[b1].state == PARENT_AMBIGUOUS &&
            hist.branches[b1].suggested_parent)
            CHECK(t && strstr(t, "padre suggerito:"),
                  "dettagli: padre suggerito assente");
        free(t);
    }

    render_free(&sc);
    free_all(&data, &cfg, &hist, &lay);
}

/* Il messaggio nel pannello va a capo e si ferma a 12 righe; un commit fuori
 * intervallo non produce testo. */
static void test_details_wrap(void)
{
    static const char msg[] =
        "m01\nm02\nm03\nm04\nm05\nm06\nm07\nm08\nm09\nm10\n"
        "m11\nm12\nm13\nm14\nm15\nm16\nm17\nm18\nm19\nm20";
    GitCommit c;
    memset(&c, 0, sizeof c);
    c.hash = "0123456789012345678901234567890123456789";
    c.author = "Autore";
    c.message = (char *)msg;
    GitData d;
    memset(&d, 0, sizeof d);
    d.commits = &c;
    d.commit_count = 1;
    History h;
    memset(&h, 0, sizeof h);
    LayoutCommit lc;
    memset(&lc, 0, sizeof lc);
    lc.owner = NO_IDX;
    Layout lay;
    memset(&lay, 0, sizeof lay);
    lay.commits = &lc;
    lay.commit_count = 1;
    lay.rows = 1;
    lay.lanes = 1;

    char *t = render_details_text(&d, &h, &lay, 0, NO_IDX, 40);
    CHECK(t && strstr(t, c.hash), "dettagli: hash completo");
    CHECK(t && strstr(t, "m01") && strstr(t, "m12"),
          "dettagli: messaggio troncato troppo presto");
    CHECK(t && !strstr(t, "m13"), "dettagli: messaggio oltre 12 righe");
    free(t);
    CHECK(render_details_text(&d, &h, &lay, 5, NO_IDX, 40) == NULL,
          "dettagli: commit fuori intervallo senza testo");

    /* il taglio a capo non deve spezzare le sequenze UTF-8 (2, 3 e 4 byte) */
    static const char emoji[] =
        "\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80"
        "\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80"
        "\xF0\x9F\x98\x80\xF0\x9F\x98\x80";
    static const char euro[] =
        "\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC"
        "\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC";
    static const char accent[] =
        "\xC3\xA0\xC3\xA0\xC3\xA0\xC3\xA0\xC3\xA0\xC3\xA0\xC3\xA0\xC3\xA0"
        "\xC3\xA0\xC3\xA0";
    GitCommit c2 = c;
    c2.date = INT64_MAX;
    c2.message = (char *)emoji;
    GitData d2 = d;
    d2.commits = &c2;
    char *u = render_details_text(&d2, &h, &lay, 0, NO_IDX, 21);
    CHECK(u && utf8_valid(u), "dettagli: wrapping UTF-8 a 4 byte");
    CHECK(u && strstr(u, "\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80"
                         "\xF0\x9F\x98\x80\n"),
          "dettagli: quattro emoji sulla stessa riga");
    CHECK(u && !strstr(u, "data:   \n"), "dettagli: data non vuota");
#ifdef _WIN32
    CHECK(u && strstr(u, "data:   -\n"),
          "dettagli: data fuori intervallo resa come '-'");
#endif
    free(u);

    c2.message = (char *)euro;
    u = render_details_text(&d2, &h, &lay, 0, NO_IDX, 22);
    CHECK(u && utf8_valid(u), "dettagli: wrapping UTF-8 a 3 byte");
    free(u);

    c2.message = (char *)accent;
    u = render_details_text(&d2, &h, &lay, 0, NO_IDX, 21);
    CHECK(u && utf8_valid(u), "dettagli: wrapping UTF-8 a 2 byte");
    free(u);

    /* date normali, negative e fuori intervallo: la riga non resta mai vuota */
    c2.date = 0;
    c2.message = (char *)"data zero";
    u = render_details_text(&d2, &h, &lay, 0, NO_IDX, 40);
    CHECK(u && strstr(u, "data:   1970-01-01 00:00Z\n"),
          "dettagli: data zero non formattata");
    free(u);
    c2.date = -1;
    u = render_details_text(&d2, &h, &lay, 0, NO_IDX, 40);
    CHECK(u && !strstr(u, "data:   \n"), "dettagli: data negativa vuota");
    free(u);
    c2.date = INT64_MIN;
    u = render_details_text(&d2, &h, &lay, 0, NO_IDX, 40);
    CHECK(u && !strstr(u, "data:   \n"), "dettagli: data INT64_MIN vuota");
    free(u);
}

/* Filtro degli antenati di branch2 sul repository di prova: 6 commit
 * (C2, C1, B2, B1, B, A) su 3 corsie, con righe e corsie compatte e senza
 * buchi; gli archi con un estremo nascosto spariscono. Il filtro non tocca
 * ne' Layout ne' History (confronto prima/dopo). */
static void test_filter_ancestors(const char *repo)
{
    GitData data;
    GraphConfig cfg;
    History hist;
    Layout lay;
    if (!build_layout(repo, &data, &cfg, &hist, &lay))
        return;
    Layout lay0 = lay;
    History hist0 = hist;
    BranchNode *br0 = xmalloc((hist.branch_count ? hist.branch_count : 1) *
                              sizeof(BranchNode));
    memcpy(br0, hist.branches, hist.branch_count * sizeof(BranchNode));
    size_t b2 = history_find_branch(&hist, "branch2");
    CHECK(b2 != NO_IDX, "filtro antenati: branch2 assente");
    bool *mask = xmalloc((lay.commit_count ? lay.commit_count : 1) * sizeof(bool));

    if (b2 != NO_IDX) {
        render_filter_ancestors(&lay, hist.branches[b2].tip_pos, mask);
        size_t nvis = 0;
        for (size_t i = 0; i < lay.commit_count; i++)
            nvis += mask[i] ? 1 : 0;
        CHECK(nvis == 6, "filtro antenati: attesi 6 commit, ottenuti %zu", nvis);

        RenderFilter f = { mask, 0 };
        Render sc;
        render_build(&sc, &data, &hist, &lay, &f);
        CHECK(sc.dot_count == 6 && sc.rows == 7,
              "filtro antenati: punti compattati piu' una riga per il blocco "
              "branch");
        CHECK(sc.lane_count == 3,
              "filtro antenati: attese 3 corsie, ottenute %zu", sc.lane_count);
        static const char *const subj[6] = { "C2", "C1", "B2", "B1", "B", "A" };
        static const size_t want_lane[6] = { 2, 2, 1, 1, 0, 0 };
        static const size_t want_row[6] = { 0, 1, 3, 4, 5, 6 };
        bool table_ok = sc.dot_count == 6;
        for (size_t i = 0; i < sc.dot_count && table_ok; i++) {
            const GitCommit *c = &data.commits[sc.dots[i].commit];
            table_ok = sc.dots[i].row == want_row[i] &&
                       sc.dots[i].lane == want_lane[i] &&
                       strncmp(c->message, subj[i], strlen(subj[i])) == 0;
        }
        CHECK(table_ok, "filtro antenati: tabella (soggetto, riga, corsia), "
                        "corsie senza buchi");
        CHECK(sc.line_count == 5, "filtro antenati: attesi 5 archi, ottenuti %zu",
              sc.line_count);
        for (size_t i = 0; i < sc.line_count; i++)
            CHECK(sc.lines[i].from < lay.commit_count &&
                      sc.lines[i].to < lay.commit_count &&
                      mask[sc.lines[i].from] && mask[sc.lines[i].to],
                  "filtro antenati: arco con estremo nascosto");
        /* fra i commit visibili c'e' il solo blocco di branch2 (in riga
         * propria subito sotto C1, che sta alla riga compatta 1 in corsia 2)
         * e il solo tag base-b (sul commit B, riga di scena 5, corsia 0) */
        size_t c1 = find_message_commit(&data, "C1:");
        size_t b_ci = find_message_commit(&data, "B:");
        CHECK(c1 != NO_IDX && b_ci != NO_IDX,
              "filtro antenati: commit C1 o B assente dal log");
        CHECK(sc.block_count == 1,
              "filtro antenati: atteso 1 blocco branch, ottenuti %zu",
              sc.block_count);
        if (sc.block_count == 1) {
            const RenderBranchBlock *b = &sc.blocks[0];
            CHECK(b->commit == c1 && b->branch == b2 &&
                      b->branch_count == 1 && b->branches[0] == b2 &&
                      text_has_token(b->text, "branch2") &&
                      !b->has_remote && b->has_local,
                  "filtro antenati: blocco atteso per il solo branch2");
            CHECK(b->row == 1 && b->p.x == 2.0 && b->p.y == 2.0,
                  "filtro antenati: blocco branch2 fuori dalla riga/corsia "
                  "compatta attesa (riga commit %zu, x %.2f, y %.2f)",
                  b->row, b->p.x, b->p.y);
            double x0, y0, x1, y1;
            render_block_rect(b, &x0, &y0, &x1, &y1);
            CHECK(render_block_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == 0,
                  "filtro antenati: hit-test del blocco branch2 fallito");
            CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
                  "filtro antenati: extent non copre il blocco branch2");
        }
        CHECK(sc.anchor_count == 1,
              "filtro antenati: atteso il solo tag base-b, ottenute %zu "
              "etichette",
              sc.anchor_count);
        if (sc.anchor_count == 1) {
            const RenderAnchor *a = &sc.anchors[0];
            CHECK(a->kind == RENDER_LABEL_TAG && a->commit == b_ci &&
                      a->row == 5 && a->p.x == 0.0 && a->p.y == 5.0 &&
                      strcmp(a->text, "base-b") == 0,
                  "filtro antenati: etichetta tag errata ('%s')", a->text);
            double x0, y0, x1, y1;
            render_label_rect(a, &x0, &y0, &x1, &y1);
            CHECK(render_label_at(&sc, (x0 + x1) / 2.0, (y0 + y1) / 2.0) == 0,
                  "filtro antenati: hit-test del tag base-b fallito");
            CHECK(sc.extent_x >= x1 - 1e-9 && sc.extent_y >= y1 - 1e-9,
                  "filtro antenati: extent non copre il tag base-b");
        }
        render_free(&sc);
    }
    /* filtro dei soli locali: tutte le punte remote sono raggiungibili dai
     * locali, quindi nessun commit sparisce, ma i nomi remoti escono */
    render_filter_local(&data, &hist, &lay, mask);
    size_t nloc = 0;
    for (size_t i = 0; i < lay.commit_count; i++)
        nloc += mask[i] ? 1 : 0;
    CHECK(nloc == lay.commit_count,
          "filtro locale: attesi tutti i %zu commit visibili, ottenuti %zu",
          lay.commit_count, nloc);
    RenderFilter fl = { mask, RENDER_F_HIDE_REMOTES };
    Render sc2;
    render_build(&sc2, &data, &hist, &lay, &fl);
    size_t b1_b = history_find_branch(&hist, "branch1");
    CHECK(b1_b != NO_IDX, "filtro locale: branch1 assente");
    bool remote_anchor = false;
    for (size_t i = 0; i < sc2.anchor_count && !remote_anchor; i++)
        for (size_t b = 0; b < hist.branch_count && !remote_anchor; b++)
            if (hist.branches[b].is_remote &&
                text_has_token(sc2.anchors[i].text, hist.branches[b].name))
                remote_anchor = true;
    CHECK(!remote_anchor, "filtro locale: un'etichetta contiene un nome remoto");
    bool remote_block = false;
    for (size_t i = 0; i < sc2.block_count && !remote_block; i++) {
        const RenderBranchBlock *b = &sc2.blocks[i];
        CHECK(b->branch_count >= 1 && b->branches != NULL,
              "filtro locale: blocco branch %zu senza membri", i);
        if (b->branch == NO_IDX || b->branch >= hist.branch_count ||
            hist.branches[b->branch].is_remote)
            remote_block = true;
        for (size_t k = 0; k < b->branch_count && !remote_block; k++) {
            size_t bi = b->branches[k];
            if (bi >= hist.branch_count || hist.branches[bi].is_remote)
                remote_block = true;
        }
    }
    CHECK(!remote_block,
          "filtro locale: un blocco contiene un indice di branch remoto");
    bool only_local = false;
    for (size_t i = 0; i < sc2.block_count && !only_local; i++) {
        const RenderBranchBlock *b = &sc2.blocks[i];
        only_local = text_has_token(b->text, "branch1") && !b->has_remote &&
                     b->has_local && b->branch_count == 1 &&
                     b->branches[0] == b1_b;
    }
    CHECK(only_local, "filtro locale: branch1 e origin/branch1 non separati");
    render_free(&sc2);

    CHECK(memcmp(&lay, &lay0, sizeof lay) == 0, "filtro: Layout invariato");
    CHECK(memcmp(&hist, &hist0, sizeof hist) == 0, "filtro: History invariata");
    CHECK(memcmp(hist.branches, br0, hist.branch_count * sizeof(BranchNode)) == 0,
          "filtro: branch invariati");
    free(mask);
    free(br0);
    free_all(&data, &cfg, &hist, &lay);
}

/* ---- repository sintetici ------------------------------------------------- */

static char g_work[MAX_PATH];

static bool run_git(const char *dir, const char *const *args, char *err,
                    size_t err_size)
{
    SetCurrentDirectoryA(dir);
    StrBuf so, se;
    sb_init(&so);
    sb_init(&se);
    int code = -1;
    const char *argv[16];
    size_t n = 0;
    argv[n++] = "git";
    for (size_t i = 0; args[i] && n < 15; i++)
        argv[n++] = args[i];
    argv[n] = NULL;
    bool ok = gitdata_capture(argv, &so, &se, &code, err, err_size);
    if (!ok || code != 0) {
        fprintf(stderr, "  [git] in %s, uscita %d | errore: %s\n", dir, code,
                se.data ? se.data : "(vuoto)");
    }
    sb_free(&so);
    sb_free(&se);
    return ok && code == 0;
}

static void back_to(const char *dir)
{
    SetCurrentDirectoryA(dir);
}

static void remove_tree(const char *path)
{
    char temp[MAX_PATH];
    DWORD n = GetTempPathA(sizeof temp, temp);
    if (n == 0 || n >= sizeof temp)
        return;
    size_t tl = strlen(temp);
    while (tl > 0 && (temp[tl - 1] == '\\' || temp[tl - 1] == '/'))
        temp[--tl] = '\0';
    if (strncmp(path, temp, tl) != 0)
        return;
    if (strstr(path, "gg_render") == NULL)
        return;
    WIN32_FIND_DATAA fd;
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%s\\*", path);
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0)
                continue;
            char child[MAX_PATH];
            snprintf(child, sizeof child, "%s\\%s", path, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                SetFileAttributesA(child, FILE_ATTRIBUTE_DIRECTORY);
                remove_tree(child);
            } else {
                SetFileAttributesA(child, FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(child);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(path);
}

static bool commit_at(const char *path, long long t, const char *msg, char *err,
                      size_t err_size)
{
    char date[40];
    snprintf(date, sizeof date, "@%lld +0000", t);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
    const char *cm[] = {"-c", "user.name=T", "-c", "user.email=t@t", "commit",
                        "-q", "--allow-empty", "-m", msg, NULL};
    bool ok = run_git(path, cm, err, err_size);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", NULL);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", NULL);
    return ok;
}

static bool merge_at(const char *path, long long t, const char *branch,
                     const char *msg, char *err, size_t err_size)
{
    char date[40];
    snprintf(date, sizeof date, "@%lld +0000", t);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
    const char *mg[] = {"-c", "user.name=T", "-c", "user.email=t@t", "merge",
                        "-q", "--no-ff", branch, "-m", msg, NULL};
    bool ok = run_git(path, mg, err, err_size);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", NULL);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", NULL);
    return ok;
}

/* main A; x (X1,X2) e y (Y1,Y2) da A; M1 su main; merge --no-ff di x e di y;
 * z (Z1,Z2) dal merge di y; merge --no-ff di z; x, y e z cancellati. X e Y si
 * sovrappongono (corsie anonime distinte), Z riusa una corsia. */
static bool make_xy_repo(const char *path, char *err, size_t err_size)
{
    back_to(g_work);
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "main", "-q", NULL};
    if (!run_git(path, init, err, err_size))
        return false;
    long long t = 1773000000;
    if (!commit_at(path, t, "A", err, err_size))
        return false;
    const char *cx[] = {"checkout", "-q", "-b", "x", "main", NULL};
    if (!run_git(path, cx, err, err_size))
        return false;
    if (!commit_at(path, t + 60, "X1", err, err_size) ||
        !commit_at(path, t + 120, "X2", err, err_size))
        return false;
    const char *cy[] = {"checkout", "-q", "-b", "y", "main", NULL};
    if (!run_git(path, cy, err, err_size))
        return false;
    if (!commit_at(path, t + 180, "Y1", err, err_size) ||
        !commit_at(path, t + 240, "Y2", err, err_size))
        return false;
    const char *cm[] = {"checkout", "-q", "main", NULL};
    if (!run_git(path, cm, err, err_size))
        return false;
    if (!commit_at(path, t + 300, "M1", err, err_size) ||
        !merge_at(path, t + 360, "x", "MX", err, err_size) ||
        !merge_at(path, t + 420, "y", "MY", err, err_size))
        return false;
    const char *cz[] = {"checkout", "-q", "-b", "z", "main", NULL};
    if (!run_git(path, cz, err, err_size))
        return false;
    if (!commit_at(path, t + 480, "Z1", err, err_size) ||
        !commit_at(path, t + 540, "Z2", err, err_size))
        return false;
    if (!run_git(path, cm, err, err_size))
        return false;
    if (!merge_at(path, t + 600, "z", "MZ", err, err_size))
        return false;
    const char *dx[] = {"branch", "-D", "x", NULL};
    const char *dy[] = {"branch", "-D", "y", NULL};
    const char *dz[] = {"branch", "-D", "z", NULL};
    return run_git(path, dx, err, err_size) &&
           run_git(path, dy, err, err_size) && run_git(path, dz, err, err_size);
}

/* main A; n rami b1..bn, ognuno creato dalla punta corrente di main con un
 * commit, poi mergiato --no-ff e cancellato: gli n commit restano anonimi ma
 * i loro intervalli non si sovrappongono (una sola corsia anonima). */
static bool make_many_deleted_repo(const char *path, int n, char *err,
                                   size_t err_size)
{
    back_to(g_work);
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "main", "-q", NULL};
    if (!run_git(path, init, err, err_size))
        return false;
    long long t = 1774000000;
    if (!commit_at(path, t, "A", err, err_size))
        return false;
    const char *cm[] = {"checkout", "-q", "main", NULL};
    for (int i = 1; i <= n; i++) {
        char br[16], subj[16], msg[16];
        snprintf(br, sizeof br, "b%d", i);
        snprintf(subj, sizeof subj, "C%d", i);
        snprintf(msg, sizeof msg, "M%d", i);
        const char *cb[] = {"checkout", "-q", "-b", br, "main", NULL};
        if (!run_git(path, cb, err, err_size))
            return false;
        if (!commit_at(path, t + 60LL * i, subj, err, err_size))
            return false;
        if (!run_git(path, cm, err, err_size))
            return false;
        if (!merge_at(path, t + 60LL * i + 30, br, msg, err, err_size))
            return false;
        const char *db[] = {"branch", "-D", br, NULL};
        if (!run_git(path, db, err, err_size))
            return false;
    }
    return true;
}

/* Generatore pseudo-casuale deterministico (seme fisso): la riproduzione e'
 * sempre la stessa. */
static unsigned g_rng;

static unsigned rnd(unsigned n)
{
    g_rng = g_rng * 1103515245u + 12345u;
    return (g_rng >> 16) % (n ? n : 1);
}

/* Repository con rami che si sovrappongono: rami creati da commit diversi di
 * main, alcuni mergiati e cancellati (catene anonime sovrapposte), altri
 * mergiati e conservati (rami con nome). Seme fisso. */
static bool make_random_repo(const char *path, char *err, size_t err_size)
{
    back_to(g_work);
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "main", "-q", NULL};
    if (!run_git(path, init, err, err_size))
        return false;
    long long t = 1776000000;
    unsigned depth = 0;
    for (int i = 0; i < 3; i++) {
        char msg[16];
        snprintf(msg, sizeof msg, "A%d", i);
        if (!commit_at(path, t, msg, err, err_size))
            return false;
        t += 60;
        depth++;
    }
    const char *cm[] = {"checkout", "-q", "main", NULL};
    g_rng = 0xC0FFEEu;
    int kept = 0, deleted = 0;
    for (int i = 0; i < 18; i++) {
        unsigned back = rnd(depth < 3 ? depth : 3); /* main~back */
        char base[32], br[16];
        snprintf(base, sizeof base, "main~%u", back);
        snprintf(br, sizeof br, "r%d", i);
        const char *cb[] = {"checkout", "-q", "-b", br, base, NULL};
        if (!run_git(path, cb, err, err_size))
            return false;
        int nc = 1 + (int)rnd(2);
        for (int j = 0; j < nc; j++) {
            char msg[24];
            snprintf(msg, sizeof msg, "R%d_%d", i, j);
            if (!commit_at(path, t, msg, err, err_size))
                return false;
            t += 60;
        }
        if (!run_git(path, cm, err, err_size))
            return false;
        char merge_msg[24];
        snprintf(merge_msg, sizeof merge_msg, "MR%d", i);
        if (!merge_at(path, t, br, merge_msg, err, err_size))
            return false;
        t += 60;
        depth++;
        if (rnd(2) == 0) {
            const char *db[] = {"branch", "-D", br, NULL};
            if (!run_git(path, db, err, err_size))
                return false;
            deleted++;
        } else {
            kept++;
        }
    }
    printf("casuale: %d rami conservati, %d cancellati\n", kept, deleted);
    return kept > 0 && deleted > 0;
}

/* main A, M; origin/tmp punta a R, creato su tmp e poi cancellato dal locale:
 * R resta raggiungibile solo dal riferimento remoto. */
static bool make_remote_only_repo(const char *path, char *err, size_t err_size)
{
    back_to(g_work);
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "main", "-q", NULL};
    if (!run_git(path, init, err, err_size))
        return false;
    long long t = 1777000000;
    if (!commit_at(path, t, "A", err, err_size))
        return false;
    const char *cb[] = {"checkout", "-q", "-b", "tmp", "main", NULL};
    if (!run_git(path, cb, err, err_size))
        return false;
    if (!commit_at(path, t + 60, "R", err, err_size))
        return false;
    const char *cr[] = {"update-ref", "refs/remotes/origin/tmp", "tmp", NULL};
    if (!run_git(path, cr, err, err_size))
        return false;
    const char *cm[] = {"checkout", "-q", "main", NULL};
    if (!run_git(path, cm, err, err_size))
        return false;
    if (!commit_at(path, t + 120, "M", err, err_size))
        return false;
    const char *dt[] = {"branch", "-D", "tmp", NULL};
    return run_git(path, dt, err, err_size);
}

/* Filtro dei soli locali: R, raggiungibile solo dal remoto, sparisce con la
 * sua corsia e i suoi riferimenti. */
static void test_filter_local_remote_only(const char *path)
{
    GitData data;
    GraphConfig cfg;
    History hist;
    Layout lay;
    if (!build_layout(path, &data, &cfg, &hist, &lay))
        return;
    size_t r = NO_IDX;
    for (size_t ci = 0; ci < data.commit_count && r == NO_IDX; ci++)
        if (data.commits[ci].message[0] == 'R')
            r = ci;
    CHECK(r != NO_IDX, "filtro locale: commit R assente");

    bool *mask = xmalloc((lay.commit_count ? lay.commit_count : 1) * sizeof(bool));
    render_filter_local(&data, &hist, &lay, mask);
    CHECK(r != NO_IDX && r < lay.commit_count && !mask[r],
          "filtro locale: il commit solo-remoto non e' nascosto");

    RenderFilter f = { mask, RENDER_F_HIDE_REMOTES };
    Render sc;
    render_build(&sc, &data, &hist, &lay, &f);
    CHECK(sc.dot_count == 2 && sc.rows == 3 && sc.lane_count == 1,
          "filtro locale: %zu commit, %zu righe, %zu corsie (attesi 2, 3, 1)",
          sc.dot_count, sc.rows, sc.lane_count);
    CHECK(sc.dot_count == 2 && sc.dots[0].row == 0 && sc.dots[1].row == 1 &&
              sc.dots[0].lane == 0 && sc.dots[1].lane == 0,
          "filtro locale: righe e corsie compatte");
    bool remote = false;
    for (size_t i = 0; i < sc.anchor_count && !remote; i++)
        remote = strstr(sc.anchors[i].text, "origin/tmp") != NULL;
    for (size_t i = 0; i < sc.block_count && !remote; i++)
        remote = strstr(sc.blocks[i].text, "origin/tmp") != NULL;
    CHECK(!remote, "filtro locale: blocco o etichetta del remoto presente");
    CHECK(sc.anchor_count == 0, "filtro locale: nessuna etichetta tag attesa");
    CHECK(sc.block_count == 1 && sc.blocks[0].has_local &&
              !sc.blocks[0].has_remote &&
              sc.blocks[0].row == 1 && sc.blocks[0].p.y == 2.0 &&
              text_has_token(sc.blocks[0].text, "main"),
          "filtro locale: atteso il solo blocco main in riga propria sotto A");
    render_free(&sc);
    free(mask);
    free_all(&data, &cfg, &hist, &lay);
}

/* ---- pytest-style entry points ------------------------------------------- */

static int g_rc = 0;

static void run_synthetic_repos(void)
{
    char err[1024];
    DWORD wn = GetCurrentDirectoryA(sizeof g_work, g_work);
    if (wn == 0 || wn >= sizeof g_work) {
        fprintf(stderr, "directory corrente non leggibile\n");
        g_rc = 2;
        return;
    }
    char root[MAX_PATH];
    DWORD rn = GetTempPathA(sizeof root, root);
    if (rn == 0 || rn >= sizeof root) {
        fprintf(stderr, "percorso temporaneo non ottenibile\n");
        g_rc = 2;
        return;
    }
    size_t rl = strlen(root);
    while (rl > 0 && (root[rl - 1] == '\\' || root[rl - 1] == '/'))
        root[--rl] = '\0';

    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\gg_render_xy", root);
    if (!make_xy_repo(path, err, sizeof err)) {
        CHECK(false, "creazione del repo x/y/z fallita: %s", err);
    } else {
        check_scene(path, "x/y/z");
    }
    back_to(g_work);
    remove_tree(path);

    snprintf(path, sizeof path, "%s\\gg_render_many", root);
    if (!make_many_deleted_repo(path, 30, err, sizeof err)) {
        CHECK(false, "creazione del repo con 30 rami fallita: %s", err);
    } else {
        check_scene(path, "30 rami cancellati");
    }
    back_to(g_work);
    remove_tree(path);

    snprintf(path, sizeof path, "%s\\gg_render_random", root);
    if (!make_random_repo(path, err, sizeof err)) {
        CHECK(false, "creazione del repo casuale fallita: %s", err);
    } else {
        check_scene(path, "casuale");
    }
    back_to(g_work);
    remove_tree(path);

    snprintf(path, sizeof path, "%s\\gg_render_remote", root);
    if (!make_remote_only_repo(path, err, sizeof err)) {
        CHECK(false, "creazione del repo con commit solo-remoto fallita: %s",
              err);
    } else {
        test_filter_local_remote_only(path);
    }
    back_to(g_work);
    remove_tree(path);
}

int main(int argc, char **argv)
{
    test_hand_built();
    test_merge_continuation();
    test_merge_bypass();
    test_empty();
    test_palette();
    test_label_collisions();
    test_head_representative();
    test_line_colors();

    if (argc >= 2) {
        check_scene(argv[1], "repo di prova");
        test_real_labels(argv[1]);
        test_filter_ancestors(argv[1]);
    } else {
        fprintf(stderr, "avviso: nessun repository di prova: uso i soli sintetici\n");
    }
    test_details_wrap();

    run_synthetic_repos();
    if (g_rc != 0)
        return g_rc;

    printf("render: %d controlli passati, %d falliti\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
