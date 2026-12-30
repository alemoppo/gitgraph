/* render.c - vedi render.h */
#include "render.h"

#include "util.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NO_IDX ((size_t)-1)

/* Palette delle corsie: 16 colori distinti e deterministici. La GUI a
 * riquadri non la usa piu'; resta per API e test. */
static const uint8_t g_palette[RENDER_PALETTE_SIZE][3] = {
    { 0xF0, 0x6A, 0x6A }, { 0xF0, 0xA6, 0x3A }, { 0xE8, 0xD1, 0x4A },
    { 0x8F, 0xD1, 0x4A }, { 0x4F, 0xC1, 0x6A }, { 0x3A, 0xC1, 0xA6 },
    { 0x46, 0xB1, 0xE0 }, { 0x5A, 0x9B, 0xF0 }, { 0x8A, 0x7A, 0xF0 },
    { 0xB0, 0x6A, 0xE0 }, { 0xE0, 0x6A, 0xC1 }, { 0xE0, 0x7A, 0x8A },
    { 0xC0, 0xA0, 0x80 }, { 0x90, 0xA0, 0xB0 }, { 0x6A, 0xC0, 0xA0 },
    { 0xA0, 0xC0, 0x60 },
};

void render_lane_color(size_t lane, uint8_t out[3])
{
    const uint8_t *c = g_palette[lane % RENDER_PALETTE_SIZE];
    out[0] = c[0];
    out[1] = c[1];
    out[2] = c[2];
}

void render_line_color(const RenderLine *line, uint8_t out[3])
{
    static const uint8_t chain[3] = { 99, 112, 128 };
    static const uint8_t merge[3] = { 100, 113, 166 };
    static const uint8_t ambiguous[3] = { 160, 113, 48 };
    const uint8_t *color = chain;
    if (line && line->kind == RENDER_LINE_MERGE_PARENT)
        color = merge;
    else if (line && line->dashed)
        color = ambiguous;
    memcpy(out, color, 3);
}

/* Riempie una polilinea secondo la convenzione della scena. Ogni riga ha un
 * solo commit, quindi un tratto orizzontale all'altezza di una riga non
 * attraversa mai un nodo estraneo:
 *  - stessa corsia: verticale di 2 punti;
 *  - diramazione (RENDER_LINE_BRANCH): verticale nella corsia del figlio fino
 *    alla riga del genitore, poi orizzontale fino alla corsia del genitore;
 *  - merge: se la corsia del genitore e' occupata, la verticale passa
 *    nello spazio accanto e rientra solo all'altezza del genitore. */
static size_t route_line(RenderPt pts[RENDER_MAX_POINTS], RenderPt a, RenderPt b,
                         RenderLineKind kind, bool bypass)
{
    pts[0] = a;
    if (bypass) {
        double x = b.x + ((a.x < b.x || (a.x == b.x && b.x > 0)) ? -0.5 : 0.5);
        pts[1] = (RenderPt){x, a.y};
        pts[2] = (RenderPt){x, b.y};
        pts[3] = b;
        return 4;
    }
    if (a.x == b.x) {
        pts[1] = b;
        return 2;
    }
    if (kind == RENDER_LINE_BRANCH) {
        pts[1].x = a.x;
        pts[1].y = b.y;
        pts[2] = b;
        return 3;
    }
    pts[1].x = b.x;
    pts[1].y = a.y;
    pts[2] = b;
    return 3;
}

/* Tipo di voce da raggruppare: un branch al suo primo commit (diventa un
 * riquadro-commit) o un tag alla sua punta (resta un'etichetta laterale). */
typedef enum { ENTRY_BRANCH, ENTRY_TAG } EntryKind;

typedef struct {
    size_t commit;
    EntryKind kind;
    const char *name;
    size_t branch; /* indice del branch (SIZE_MAX per un tag) */
    bool is_head;
    bool is_remote;
} LabelEntry;

/* ordine totale per il raggruppamento: commit, tipo, nome */
static int cmp_entry(const void *pa, const void *pb)
{
    const LabelEntry *a = pa;
    const LabelEntry *b = pb;
    if (a->commit != b->commit)
        return a->commit < b->commit ? -1 : 1;
    if (a->kind != b->kind)
        return a->kind < b->kind ? -1 : 1;
    return strcmp(a->name, b->name);
}

/* Scelta del commit a cui ancorare l'etichetta di un branch: il piu' vecchio
 * commit visibile posseduto dal ramo, cioe' il suo primo commit in basso nel
 * grafo. Un alias senza commit propri eredita il primo commit solo se ha la
 * stessa punta di un branch con commit propri (per esempio un remoto specchio
 * del locale); altrimenti resta sulla propria punta, come il branch
 * fast-forward che punta a un commit ormai posseduto da main. La punta deve
 * essere visibile come prima; se nessun commit posseduto e' visibile si
 * ripiega sulla punta, cosi' un branch senza commit propri non sparisce.
 * `has_commit` dice se il branch possiede commit nel layout (anche nascosti),
 * `oldest` e' il piu' vecchio commit visibile posseduto da ciascun ramo,
 * `tip_anchor` il primo commit dei branch con commit propri indicizzato per
 * commit di punta (NO_IDX se nessuno). */
static size_t branch_start_commit(const Layout *lay, const History *hist,
                                  size_t bi, const size_t *row_of,
                                  const bool *has_commit,
                                  const size_t *oldest,
                                  const size_t *tip_anchor)
{
    if (!hist || bi >= hist->branch_count || !lay || bi >= lay->node_count)
        return NO_IDX;
    size_t tip_row = lay->nodes[bi].row;
    if (tip_row == NO_IDX || tip_row >= lay->commit_count ||
        row_of[tip_row] == NO_IDX)
        return NO_IDX;
    if (has_commit[bi])
        return oldest[bi] != NO_IDX ? oldest[bi] : tip_row;
    size_t tip = hist->branches[bi].tip_pos;
    if (tip != NO_IDX && tip < lay->commit_count &&
        tip_anchor[tip] != NO_IDX)
        return tip_anchor[tip];
    return tip_row;
}

/* Costruisce i blocchi dei branch e le etichette dei tag: un blocco per
 * primo commit (tutti i branch che partono da li' uniti in un solo riquadro)
 * e un'etichetta per commit puntato (tag uniti). I branch con punta fuori dal
 * log o nascosta dal filtro non producono blocco; con RENDER_F_HIDE_REMOTES i
 * nomi remoti non entrano nei gruppi. Nel testo di un blocco il branch
 * rappresentante (preferisce il locale HEAD) viene per primo, cosi' anche
 * l'abbreviazione del disegno lo mostra. Le coordinate sono quelle compatte. */
static void build_labels(Render *out, const GitData *data, const History *hist,
                         const Layout *lay, const size_t *row_of,
                         const size_t *lane_of, unsigned flags)
{
    size_t cap = (hist ? hist->branch_count : 0) +
                 (data ? data->ref_count : 0);
    LabelEntry *ents = xmalloc((cap ? cap : 1) * sizeof(LabelEntry));
    size_t ne = 0;
    if (hist) {
        size_t bc = hist->branch_count;
        bool *has_commit = xcalloc(bc ? bc : 1, sizeof(bool));
        size_t *oldest = xmalloc((bc ? bc : 1) * sizeof(size_t));
        size_t *tip_anchor = xmalloc((lay->commit_count ? lay->commit_count : 1) *
                                     sizeof(size_t));
        for (size_t bi = 0; bi < bc; bi++)
            oldest[bi] = NO_IDX;
        for (size_t ci = 0; ci < lay->commit_count; ci++)
            tip_anchor[ci] = NO_IDX;
        for (size_t ci = 0; ci < lay->commit_count; ci++) {
            size_t owner = lay->commits[ci].owner;
            if (owner == NO_IDX || owner >= bc)
                continue;
            has_commit[owner] = true;
            if (row_of[ci] != NO_IDX)
                oldest[owner] = ci; /* indici crescenti: l'ultimo e' il piu' vecchio */
        }
        for (size_t bi = 0; bi < bc; bi++) {
            size_t tip = hist->branches[bi].tip_pos;
            if (has_commit[bi] && oldest[bi] != NO_IDX && tip != NO_IDX &&
                tip < lay->commit_count && tip_anchor[tip] == NO_IDX)
                tip_anchor[tip] = oldest[bi];
        }
        for (size_t i = 0; i < bc; i++) {
            if ((flags & RENDER_F_HIDE_REMOTES) && hist->branches[i].is_remote)
                continue;
            size_t commit = branch_start_commit(lay, hist, i, row_of,
                                                has_commit, oldest,
                                                tip_anchor);
            if (commit == NO_IDX)
                continue;
            ents[ne].commit = commit;
            ents[ne].kind = ENTRY_BRANCH;
            ents[ne].name = hist->branches[i].name;
            ents[ne].branch = i;
            ents[ne].is_head = hist->branches[i].is_head;
            ents[ne].is_remote = hist->branches[i].is_remote;
            ne++;
        }
        free(has_commit);
        free(oldest);
        free(tip_anchor);
    }
    if (data) {
        for (size_t i = 0; i < data->ref_count; i++) {
            if (data->refs[i].kind != REF_TAG)
                continue;
            size_t ci = gitdata_find_commit(data, data->refs[i].target);
            if (ci == NO_IDX || ci >= lay->commit_count ||
                row_of[ci] == NO_IDX)
                continue;
            ents[ne].commit = ci;
            ents[ne].kind = ENTRY_TAG;
            ents[ne].name = data->refs[i].name;
            ents[ne].branch = NO_IDX;
            ents[ne].is_head = false;
            ents[ne].is_remote = false;
            ne++;
        }
    }
    if (ne == 0) {
        free(ents);
        return;
    }
    qsort(ents, ne, sizeof(LabelEntry), cmp_entry);

    out->anchors = xcalloc(ne, sizeof(RenderAnchor));
    out->blocks = xcalloc(ne, sizeof(RenderBranchBlock));
    size_t nblocks = 0, nanchors = 0;
    for (size_t i = 0; i < ne;) {
        size_t commit = ents[i].commit;
        while (i < ne && ents[i].commit == commit) {
            EntryKind kind = ents[i].kind;
            bool is_head = false, has_remote = false, has_local = false;
            size_t rep = NO_IDX;
            bool rep_remote = true;
            bool rep_head = false;
            size_t group_begin = i;
            StrBuf sb;
            sb_init(&sb);
            while (i < ne && ents[i].commit == commit && ents[i].kind == kind) {
                if (sb.len)
                    sb_append(&sb, ", ");
                sb_append(&sb, ents[i].name);
                if (kind == ENTRY_BRANCH) {
                    /* rappresentante: prima il locale che e' HEAD, poi un
                     * locale qualsiasi, infine un remoto */
                    bool better = rep == NO_IDX;
                    if (!better && rep_remote && !ents[i].is_remote)
                        better = true;
                    else if (!better && !rep_head && !ents[i].is_remote &&
                             ents[i].is_head)
                        better = true;
                    if (better) {
                        rep = ents[i].branch;
                        rep_remote = ents[i].is_remote;
                        rep_head = ents[i].is_head;
                    }
                }
                is_head = is_head || ents[i].is_head;
                has_remote = has_remote || ents[i].is_remote;
                if (kind == ENTRY_BRANCH && !ents[i].is_remote)
                    has_local = true;
                i++;
            }
            if (kind == ENTRY_BRANCH && rep != NO_IDX &&
                ents[group_begin].branch != rep) {
                const char *rep_name = NULL;
                for (size_t k = group_begin; k < i && !rep_name; k++)
                    if (ents[k].branch == rep)
                        rep_name = ents[k].name;
                if (rep_name) {
                    StrBuf ordered;
                    sb_init(&ordered);
                    sb_append(&ordered, rep_name);
                    for (size_t k = group_begin; k < i; k++) {
                        if (ents[k].branch == rep)
                            continue;
                        sb_append(&ordered, ", ");
                        sb_append(&ordered, ents[k].name);
                    }
                    sb_free(&sb);
                    sb = ordered;
                }
            }
            if (kind == ENTRY_BRANCH) {
                RenderBranchBlock *b = &out->blocks[nblocks++];
                b->branches = xmalloc((i - group_begin) * sizeof(size_t));
                b->branch_count = i - group_begin;
                for (size_t k = 0; k < b->branch_count; k++)
                    b->branches[k] = ents[group_begin + k].branch;
                b->p.x = (double)lane_of[lay->commits[commit].lane];
                b->p.y = (double)row_of[commit] + RENDER_BLOCK_DY;
                b->row = row_of[commit]; /* rimappata da insert_branch_rows() */
                b->commit = commit;
                b->text = sb.data; /* il buffer passa alla scena */
                b->is_head = is_head;
                b->has_remote = has_remote;
                b->has_local = has_local;
                b->branch = rep;
                b->w = RENDER_CARD_W;
                b->h = RENDER_CARD_H;
            } else {
                RenderAnchor *an = &out->anchors[nanchors++];
                an->p.x = (double)lane_of[lay->commits[commit].lane];
                an->p.y = (double)row_of[commit];
                an->row = row_of[commit]; /* rimappata da insert_branch_rows() */
                an->commit = commit;
                an->slot = 0;
                an->kind = RENDER_LABEL_TAG;
                an->text = sb.data; /* il buffer passa alla scena */
                an->w = RENDER_CARD_W;
                an->h = RENDER_LABEL_H;
            }
        }
    }
    out->block_count = nblocks;
    out->anchor_count = nanchors;
    if (nblocks == 0) {
        free(out->blocks);
        out->blocks = NULL;
    }
    if (nanchors == 0) {
        free(out->anchors);
        out->anchors = NULL;
    }
    free(ents);
}

/* Assegna a ogni blocco-branch una riga propria subito sotto il commit di
 * partenza e fa slittare di una riga tutto cio' che segue: commit, archi,
 * etichette tag e blocchi. Il grafo si allunga come se ogni blocco fosse un
 * nodo in piu' (il "commit zero" del ramo). `base_rows` e' il numero di righe
 * prima dell'inserimento; le righe dei commit sono i ranghi compatti. */
static void insert_branch_rows(Render *r, size_t base_rows)
{
    if (!r || r->block_count == 0 || base_rows == 0)
        return;
    bool *has_block = xcalloc(base_rows, sizeof(bool));
    for (size_t i = 0; i < r->block_count; i++) {
        size_t row = r->blocks[i].row;
        if (row < base_rows)
            has_block[row] = true;
    }
    size_t *new_row = xmalloc(base_rows * sizeof(size_t));
    size_t inserted = 0;
    for (size_t row = 0; row < base_rows; row++) {
        new_row[row] = row + inserted;
        if (has_block[row])
            inserted++;
    }
    if (inserted > 0) {
        for (size_t i = 0; i < r->dot_count; i++) {
            RenderDot *d = &r->dots[i];
            if (d->row < base_rows) {
                d->row = new_row[d->row];
                d->p.y = (double)d->row;
            }
        }
        for (size_t i = 0; i < r->line_count; i++) {
            RenderLine *ln = &r->lines[i];
            for (size_t k = 0; k < ln->n; k++) {
                double oy = ln->pts[k].y;
                if (oy >= 0.0 && oy < (double)base_rows &&
                    (double)(size_t)oy == oy)
                    ln->pts[k].y = (double)new_row[(size_t)oy];
            }
        }
        for (size_t i = 0; i < r->anchor_count; i++) {
            RenderAnchor *a = &r->anchors[i];
            if (a->row < base_rows) {
                a->row = new_row[a->row];
                a->p.y = (double)a->row;
            }
        }
        for (size_t i = 0; i < r->block_count; i++) {
            RenderBranchBlock *b = &r->blocks[i];
            if (b->row < base_rows) {
                b->row = new_row[b->row];
                b->p.y = (double)b->row + RENDER_BLOCK_DY;
            }
        }
        r->rows = base_rows + inserted;
    }
    free(new_row);
    free(has_block);
}

void render_label_rect(const RenderAnchor *a, double *x0, double *y0,
                       double *x1, double *y1)
{
    if (x0)
        *x0 = a->p.x + RENDER_LABEL_DX;
    if (y0)
        *y0 = a->p.y + (double)a->slot - a->h / 2.0;
    if (x1)
        *x1 = a->p.x + RENDER_LABEL_DX + a->w;
    if (y1)
        *y1 = a->p.y + (double)a->slot + a->h / 2.0;
}

void render_block_rect(const RenderBranchBlock *b, double *x0, double *y0,
                       double *x1, double *y1)
{
    if (x0)
        *x0 = b->p.x - b->w / 2.0;
    if (y0)
        *y0 = b->p.y - b->h / 2.0;
    if (x1)
        *x1 = b->p.x + b->w / 2.0;
    if (y1)
        *y1 = b->p.y + b->h / 2.0;
}

/* Distanza minima fra due rettangoli di etichette, in unita' di scena. */
#define LABEL_GAP_X 0.06
#define LABEL_GAP_Y 0.02

static bool anchor_overlaps(const RenderAnchor *a, const RenderAnchor *b)
{
    double ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
    render_label_rect(a, &ax0, &ay0, &ax1, &ay1);
    render_label_rect(b, &bx0, &by0, &bx1, &by1);
    return ax0 < bx1 + LABEL_GAP_X && bx0 < ax1 + LABEL_GAP_X &&
           ay0 < by1 + LABEL_GAP_Y && by0 < ay1 + LABEL_GAP_Y;
}

static void update_extent(Render *r)
{
    double ex = r->lane_count > 0 ? (double)(r->lane_count - 1) : 0.0;
    if (r->lane_count == 1) {
        for (size_t i = 0; i < r->line_count; ++i)
            if (r->lines[i].n == 4) {
                ex = 0.5;
                break;
            }
    }
    double ey = r->rows > 0 ? (double)(r->rows - 1) : 0.0;
    for (size_t i = 0; i < r->anchor_count; i++) {
        double x0, y0, x1, y1;
        render_label_rect(&r->anchors[i], &x0, &y0, &x1, &y1);
        (void)x0;
        (void)y0;
        if (x1 + 0.15 > ex)
            ex = x1 + 0.15;
        if (y1 + 0.15 > ey)
            ey = y1 + 0.15;
    }
    for (size_t i = 0; i < r->block_count; i++) {
        double x0, y0, x1, y1;
        render_block_rect(&r->blocks[i], &x0, &y0, &x1, &y1);
        (void)x0;
        (void)y0;
        if (x1 + 0.15 > ex)
            ex = x1 + 0.15;
        if (y1 + 0.15 > ey)
            ey = y1 + 0.15;
    }
    r->extent_x = ex;
    r->extent_y = ey;
}

/* Prova a sistemare il gruppo [begin, end) con il primo ancoraggio a `base`.
 * Restituisce false se un'etichetta del gruppo entrerebbe in collisione con una
 * gia' sistemata prima del gruppo (in tal caso chiamante prova un altro base).
 * Le eventuali collisioni interne al gruppo si risolvono aumentando lo slot,
 * cosi' le etichette restano impilate anche con misure del font inattese. */
static bool place_group_base(Render *r, size_t begin, size_t end, int base)
{
    int prev_slot = 0;
    for (size_t k = begin; k < end; k++) {
        RenderAnchor *a = &r->anchors[k];
        int slot = (k == begin) ? base : prev_slot + 1;
        for (;;) {
            a->slot = slot;
            bool hit_any = false;
            bool hit_prior = false;
            for (size_t j = 0; j < k; j++) {
                if (anchor_overlaps(a, &r->anchors[j])) {
                    hit_any = true;
                    if (j < begin) {
                        hit_prior = true;
                        break;
                    }
                }
            }
            if (hit_prior)
                return false;
            if (!hit_any)
                break;
            slot++;
        }
        prev_slot = slot;
    }
    return true;
}

/* Base sotto la quale il gruppo [begin, end) non tocca nessuna etichetta gia'
 * sistemata, qualunque sia l'altezza dei suoi membri. Serve da fallback e
 * garantisce che la ricerca di una posizione termini sempre. */
static int group_fallback_base(const Render *r, size_t begin, size_t end,
                               int row)
{
    const RenderAnchor *first = &r->anchors[begin];
    double need = -(double)row;
    if (begin > 0) {
        double prior_bottom = first->p.y - first->h / 2.0;
        for (size_t j = 0; j < begin; j++) {
            const RenderAnchor *p = &r->anchors[j];
            double bottom = p->p.y + (double)p->slot + p->h / 2.0;
            if (bottom > prior_bottom)
                prior_bottom = bottom;
        }
        double max_half = first->h / 2.0;
        for (size_t k = begin; k < end; k++) {
            double half = r->anchors[k].h / 2.0 -
                          (double)(k - begin);
            if (half > max_half)
                max_half = half;
        }
        need = prior_bottom + LABEL_GAP_Y + max_half - first->p.y;
        if (need < -(double)row)
            need = -(double)row;
    }
    int base = (int)need;
    if ((double)base < need)
        base++;
    return base;
}

void render_relayout_labels(Render *r)
{
    if (!r)
        return;
    size_t i = 0;
    while (i < r->anchor_count) {
        size_t begin = i;
        size_t commit = r->anchors[i].commit;
        while (i < r->anchor_count && r->anchors[i].commit == commit) {
            RenderAnchor *a = &r->anchors[i];
            if (a->w <= 0.0)
                a->w = RENDER_LABEL_PAD;
            if (a->h <= 0.0)
                a->h = RENDER_LABEL_H;
            i++;
        }
        size_t len = i - begin;
        int row_i = (int)r->anchors[begin].p.y;
        /* posizione centrata del gruppo: per len=1 e len=2 parte da 0 */
        int center_base = -((int)(len - 1) / 2);
        if (center_base < -row_i)
            center_base = -row_i;
        int fallback = group_fallback_base(r, begin, i, row_i);
        if (fallback < center_base)
            fallback = center_base;
        /* cerca base centrata, poi +1, -1, +2, -2...; non sale sopra la
         * riga 0 del grafo e ha un numero finito di tentativi */
        int max_attempt = 2 * (fallback - center_base) + 2;
        bool placed = false;
        for (int attempt = 0; attempt <= max_attempt; attempt++) {
            int step = (attempt + 1) / 2;
            int off;
            if (attempt == 0)
                off = 0;
            else if (attempt % 2 == 1)
                off = step;
            else
                off = -step;
            int base = center_base + off;
            if (base < -row_i)
                continue;
            if (place_group_base(r, begin, i, base)) {
                placed = true;
                break;
            }
        }
        if (!placed)
            place_group_base(r, begin, i, fallback);
    }
    update_extent(r);
}

void render_place_row_labels(Render *r)
{
    for (size_t i = 0; i < r->anchor_count; i++) {
        RenderAnchor *a = &r->anchors[i];
        a->slot = RENDER_TAG_DY;
        if (a->h > RENDER_LABEL_H)
            a->h = RENDER_LABEL_H;
    }
    for (size_t i = 0; i < r->block_count; i++)
        if (r->blocks[i].h > RENDER_CARD_H)
            r->blocks[i].h = RENDER_CARD_H;
    update_extent(r);
}

size_t render_commit_box_at(const Render *r, double x, double y,
                            double half_w, double half_h)
{
    for (size_t i = 0; i < r->dot_count; i++) {
        const RenderDot *d = &r->dots[i];
        if (d->p.y > y + half_h)
            break;
        if (d->p.y >= y - half_h &&
            d->p.x >= x - half_w && d->p.x <= x + half_w)
            return d->commit;
    }
    return NO_IDX;
}

/* Raggiungibilita' in avanti dai genitori: segna i commit visibili partendo
 * dalle radici, seguendo gli archi tra commit (child -> parent) al contrario.
 * Adiacenza in O(commit + archi), cosi' il filtro resta lineare. */
static void reachable_from(const Layout *lay, bool *visible,
                           const size_t *roots, size_t root_count)
{
    size_t n = lay->commit_count;
    if (n == 0)
        return;
    size_t *head = xmalloc(n * sizeof(size_t));
    for (size_t i = 0; i < n; i++)
        head[i] = NO_IDX;
    size_t *next =
        xmalloc((lay->cedge_count ? lay->cedge_count : 1) * sizeof(size_t));
    for (size_t e = 0; e < lay->cedge_count; e++) {
        size_t from = lay->cedges[e].from;
        size_t to = lay->cedges[e].to;
        if (from >= n || to >= n)
            continue;
        next[e] = head[from];
        head[from] = e;
    }
    size_t *stack = xmalloc(n * sizeof(size_t));
    size_t sp = 0;
    for (size_t i = 0; i < root_count; i++) {
        size_t r = roots[i];
        if (r < n && !visible[r]) {
            visible[r] = true;
            stack[sp++] = r;
        }
    }
    while (sp > 0) {
        size_t ci = stack[--sp];
        for (size_t e = head[ci]; e != NO_IDX; e = next[e]) {
            size_t to = lay->cedges[e].to;
            if (to < n && !visible[to]) {
                visible[to] = true;
                stack[sp++] = to;
            }
        }
    }
    free(head);
    free(next);
    free(stack);
}

void render_filter_all(const Layout *lay, bool *visible)
{
    memset(visible, 1, lay->commit_count * sizeof(bool));
}

void render_filter_local(const GitData *data, const History *hist,
                         const Layout *lay, bool *visible)
{
    size_t n = lay->commit_count;
    memset(visible, 0, n * sizeof(bool));
    if (n == 0)
        return;
    size_t cap = (hist ? hist->branch_count : 0) +
                 (data ? data->ref_count : 0) + 1;
    size_t *roots = xmalloc(cap * sizeof(size_t));
    size_t nr = 0;
    if (hist) {
        for (size_t i = 0; i < hist->branch_count; i++) {
            if (hist->branches[i].is_remote)
                continue;
            size_t tip = hist->branches[i].tip_pos;
            if (tip != NO_IDX && tip < n)
                roots[nr++] = tip;
        }
    }
    if (data) {
        for (size_t i = 0; i < data->ref_count; i++) {
            if (data->refs[i].kind != REF_TAG || !data->refs[i].target)
                continue;
            size_t ci = gitdata_find_commit(data, data->refs[i].target);
            if (ci != NO_IDX && ci < n)
                roots[nr++] = ci;
        }
        if (data->head_hash) {
            size_t ci = gitdata_find_commit(data, data->head_hash);
            if (ci != NO_IDX && ci < n)
                roots[nr++] = ci;
        }
    }
    reachable_from(lay, visible, roots, nr);
    free(roots);
}

void render_filter_ancestors(const Layout *lay, size_t root, bool *visible)
{
    size_t n = lay->commit_count;
    memset(visible, 0, n * sizeof(bool));
    if (root >= n)
        return;
    reachable_from(lay, visible, &root, 1);
}

void render_branch_selection(const History *hist, size_t branch, bool *selected)
{
    const GitData *data = hist->data;
    size_t n = data->commit_count;
    memset(selected, 0, n * sizeof *selected);
    if (branch >= hist->branch_count || !hist->commit_owner) return;
    size_t tip = hist->branches[branch].tip_pos;
    if (tip >= n) return;
    size_t owner = hist->commit_owner[tip];
    /* Gli alias sulla stessa punta condividono la selezione. Un semplice
     * puntatore sul tronco non deve invece accendere tutto il tronco. */
    if (owner >= hist->branch_count || hist->branches[owner].tip_pos != tip)
        owner = branch;
    selected[tip] = true;
    bool shared = false;
    for (size_t ci = tip; ci < n;) {
        if (hist->shared && hist->shared[ci])
            shared = true;
        else if (shared || hist->commit_owner[ci] != owner)
            break;
        selected[ci] = true;
        const GitCommit *c = &data->commits[ci];
        if (!c->parent_count || c->parent_idx[0] <= ci) break;
        ci = c->parent_idx[0];
    }
}

void render_build(Render *out, const GitData *data, const History *hist,
                  const Layout *lay, const RenderFilter *filter)
{
    memset(out, 0, sizeof *out);
    if (!lay)
        return;
    size_t n = lay->commit_count;
    const bool *vis = filter ? filter->visible : NULL;
    unsigned flags = filter ? filter->flags : 0;
    /* Senza filtro la scena resta quella del layout, corsie vuote comprese;
     * con un filtro si compatta: righe e corsie sono il rango fra i visibili,
     * quindi non restano buchi. */
    bool compact = (filter != NULL);

    /* righe visibili: il rango fra i visibili, nell'ordine topologico */
    size_t *row_of = xmalloc((n ? n : 1) * sizeof(size_t));
    size_t nvis = 0;
    for (size_t ci = 0; ci < n; ci++) {
        if (compact && vis && !vis[ci]) {
            row_of[ci] = NO_IDX;
            continue;
        }
        row_of[ci] = nvis++;
    }

    /* corsie visibili: il rango fra quelle che hanno almeno un commit visibile */
    size_t nlanes = lay->lanes;
    bool *used = xcalloc(nlanes ? nlanes : 1, sizeof(bool));
    if (compact) {
        for (size_t ci = 0; ci < n; ci++)
            if (row_of[ci] != NO_IDX)
                used[lay->commits[ci].lane] = true;
    } else {
        for (size_t l = 0; l < nlanes; l++)
            used[l] = true;
    }
    size_t *lane_of = xmalloc((nlanes ? nlanes : 1) * sizeof(size_t));
    size_t nl = 0;
    for (size_t l = 0; l < nlanes; l++)
        lane_of[l] = used[l] ? nl++ : NO_IDX;
    out->lane_count = nl;
    size_t base_rows = compact ? nvis : lay->rows;
    out->rows = base_rows;

    size_t head_ci = NO_IDX;
    if (data && data->head_hash)
        head_ci = gitdata_find_commit(data, data->head_hash);

    /* punti dei commit visibili: uno per cella, alla corsia e riga compatte */
    out->dot_count = nvis;
    out->dots = xcalloc(nvis ? nvis : 1, sizeof(RenderDot));
    /* Righe visibili numerate da 1 (zero = nessuna). Il predecessore in
     * corsia permette di verificare ogni merge in tempo costante. */
    size_t *last = xcalloc(nl + 1, sizeof *last);
    size_t *previous = xmalloc((nvis + 1) * sizeof *previous);
    for (size_t ci = 0; ci < n; ci++) {
        if (row_of[ci] == NO_IDX)
            continue;
        const LayoutCommit *cell = &lay->commits[ci];
        RenderDot *d = &out->dots[row_of[ci]];
        d->p.x = (double)lane_of[cell->lane];
        d->p.y = (double)row_of[ci];
        d->lane = lane_of[cell->lane];
        d->row = row_of[ci];
        previous[d->row] = last[d->lane];
        last[d->lane] = d->row + 1;
        d->commit = ci;
        d->head = (ci == head_ci);
        d->shared = hist && hist->shared && hist->shared[ci];
        d->anon = (cell->owner == NO_IDX && !d->shared);
        d->merge_target = false;
    }
    free(last);

    /* Un arco per ogni relazione con entrambi gli estremi visibili. */
    size_t cap = lay->cedge_count;
    out->lines = xcalloc(cap ? cap : 1, sizeof(RenderLine));
    size_t nlines = 0;

    for (size_t e = 0; e < lay->cedge_count; e++) {
        const LayoutCommitEdge *ce = &lay->cedges[e];
        if (ce->from >= n || ce->to >= n)
            continue;
        if (row_of[ce->from] == NO_IDX || row_of[ce->to] == NO_IDX)
            continue;
        RenderLine *ln = &out->lines[nlines];
        RenderPt a = { (double)lane_of[lay->commits[ce->from].lane],
                       (double)row_of[ce->from] };
        RenderPt b = { (double)lane_of[lay->commits[ce->to].lane],
                       (double)row_of[ce->to] };
        ln->from = ce->from;
        ln->to = ce->to;
        switch (ce->kind) {
        case LAYOUT_CEDGE_FIRST_PARENT:
            ln->kind = RENDER_LINE_FIRST_PARENT;
            break;
        case LAYOUT_CEDGE_MERGE_PARENT:
            ln->kind = RENDER_LINE_MERGE_PARENT;
            break;
        default:
            ln->kind = RENDER_LINE_BRANCH;
            break;
        }
        bool bypass = ln->kind == RENDER_LINE_MERGE_PARENT &&
                      previous[row_of[ce->to]] > row_of[ce->from] + 1;
        ln->n = route_line(ln->pts, a, b, ln->kind, bypass);
        ln->lane = lane_of[lay->commits[ce->from].lane];
        ln->dashed = false;
        if (ln->kind == RENDER_LINE_MERGE_PARENT)
            out->dots[row_of[ce->to]].merge_target = true;
        if (ln->kind == RENDER_LINE_BRANCH && hist) {
            size_t owner = lay->commits[ce->from].owner;
            if (owner != NO_IDX && owner < hist->branch_count &&
                (hist->branches[owner].state == PARENT_AMBIGUOUS ||
                 out->dots[row_of[ce->to]].shared))
                ln->dashed = true;
        }
        nlines++;
    }
    out->line_count = nlines;
    free(previous);

    /* riferimenti: un blocco per primo commit del branch (nomi uniti, col
     * rappresentante per primo) e un'etichetta per commit puntato dai tag.
     * I blocchi occupano una riga propria sotto il primo commit del ramo e
     * allungano il grafo; le etichette restano sul commit puntato. */
    build_labels(out, data, hist, lay, row_of, lane_of, flags);
    insert_branch_rows(out, base_rows);
    render_relayout_labels(out);
    out->dot_by_commit = row_of;
    out->commit_count = n;
    out->bounds = xcalloc(nlines + 1, sizeof(RenderBounds));
    out->batches = xcalloc(nlines / RENDER_BATCH + 1, sizeof(RenderBounds));
    for (size_t i = 0; i < nlines; ++i) {
        const RenderLine *line = &out->lines[i];
        RenderPt p = line->pts[0];
        RenderBounds *b = &out->bounds[i], *group = &out->batches[i / RENDER_BATCH];
        *b = (RenderBounds){p.x, p.y, p.x, p.y};
        for (size_t k = 1; k < line->n; ++k) {
            p = line->pts[k];
            if (p.x < b->x0) b->x0 = p.x;
            if (p.x > b->x1) b->x1 = p.x;
            if (p.y < b->y0) b->y0 = p.y;
            if (p.y > b->y1) b->y1 = p.y;
        }
        if (!(i % RENDER_BATCH)) *group = *b;
        if (b->x0 < group->x0) group->x0 = b->x0;
        if (b->x1 > group->x1) group->x1 = b->x1;
        if (b->y0 < group->y0) group->y0 = b->y0;
        if (b->y1 > group->y1) group->y1 = b->y1;
    }
    free(lane_of);
    free(used);
}

bool render_block_has_branch(const RenderBranchBlock *b, size_t branch)
{
    if (!b)
        return false;
    for (size_t i = 0; i < b->branch_count; i++)
        if (b->branches[i] == branch)
            return true;
    return false;
}

void render_free(Render *r)
{
    if (!r)
        return;
    for (size_t i = 0; i < r->anchor_count; i++) {
        free(r->anchors[i].text);
        free(r->anchors[i].display_text);
    }
    for (size_t i = 0; i < r->block_count; i++) {
        free(r->blocks[i].text);
        free(r->blocks[i].display_text);
        free(r->blocks[i].branches);
    }
    free(r->dots);
    free(r->lines);
    free(r->bounds);
    free(r->batches);
    free(r->dot_by_commit);
    free(r->anchors);
    free(r->blocks);
    memset(r, 0, sizeof *r);
}

/* ---- selezione e dettagli (fase 6) ---------------------------------------- */

bool render_has_commit(const Render *r, size_t commit)
{
    if (!r)
        return false;
    if (r->dot_by_commit)
        return commit < r->commit_count && r->dot_by_commit[commit] != NO_IDX;
    for (size_t i = 0; i < r->dot_count; i++)
        if (r->dots[i].commit == commit)
            return true;
    return false;
}

size_t render_commit_at(const Render *r, double x, double y, double rx,
                        double ry)
{
    if (!r || rx <= 0 || ry <= 0)
        return NO_IDX;
    size_t best = NO_IDX;
    double best_d = 1.0;
    for (size_t i = 0; i < r->dot_count; i++) {
        const RenderDot *d = &r->dots[i];
        double dx = (x - d->p.x) / rx;
        double dy = (y - d->p.y) / ry;
        double dist = dx * dx + dy * dy;
        if (dist <= 1.0 && (best == NO_IDX || dist < best_d)) {
            best = d->commit;
            best_d = dist;
        }
    }
    return best;
}

size_t render_label_at(const Render *r, double x, double y)
{
    if (!r)
        return NO_IDX;
    /* dal fondo: l'ultima etichetta disegnata e' quella col slot piu' alto */
    for (size_t i = r->anchor_count; i > 0; i--) {
        double x0, y0, x1, y1;
        render_label_rect(&r->anchors[i - 1], &x0, &y0, &x1, &y1);
        if (x >= x0 && x <= x1 && y >= y0 && y <= y1)
            return i - 1;
    }
    return NO_IDX;
}

size_t render_block_at(const Render *r, double x, double y)
{
    if (!r)
        return NO_IDX;
    for (size_t i = r->block_count; i > 0; i--) {
        double x0, y0, x1, y1;
        render_block_rect(&r->blocks[i - 1], &x0, &y0, &x1, &y1);
        if (x >= x0 && x <= x1 && y >= y0 && y <= y1)
            return i - 1;
    }
    return NO_IDX;
}

static const char *parent_state_name(ParentState st)
{
    switch (st) {
    case PARENT_CERTAIN:
        return "certo";
    case PARENT_CONFIGURED:
        return "configurato";
    case PARENT_DEDUCED:
        return "dedotto";
    case PARENT_AMBIGUOUS:
        return "ambiguo";
    default:
        return "nessuno";
    }
}

void render_format_date(int64_t unix_time, char out[32])
{
    out[0] = '-';
    out[1] = '\0';
    time_t t = (time_t)unix_time;
    /* se time_t e' piu' stretto di int64_t, la conversione puo' troncare:
     * il round-trip la rende esplicita e ci fermiamo sul fallback */
    if ((int64_t)t != unix_time)
        return;
    struct tm tmv;
#ifdef _WIN32
    if (gmtime_s(&tmv, &t) != 0)
        return;
#else
    if (!gmtime_r(&t, &tmv))
        return;
#endif
    if (strftime(out, 32, "%Y-%m-%d %H:%MZ", &tmv) == 0) {
        out[0] = '-';
        out[1] = '\0';
    }
}

/* Aggiunge il testo mandando a capo a `width` byte, spezzando sulle spazi
 * quando c'e' posto; si ferma dopo `max_lines` righe. Il taglio non spezza
 * mai una sequenza UTF-8: se cade dentro un carattere multibyte arretra al
 * confine precedente. */
static void append_wrapped(StrBuf *sb, const char *text, size_t width,
                           size_t max_lines)
{
    if (width < 8)
        width = 8;
    size_t lines = 0;
    const char *p = text ? text : "";
    while (*p && lines < max_lines) {
        const char *nl = strchr(p, '\n');
        size_t seg = nl ? (size_t)(nl - p) : strlen(p);
        while (seg > 0 && p[seg - 1] == '\r')
            seg--;
        size_t off = 0;
        while (off < seg && lines < max_lines) {
            size_t take = seg - off;
            if (take > width) {
                take = width;
                /* se il taglio cade dentro un carattere UTF-8, torna al
                 * primo byte del carattere */
                if (((unsigned char)p[off + take] & 0xC0) == 0x80) {
                    size_t b = take;
                    while (b > 0 &&
                           ((unsigned char)p[off + b] & 0xC0) == 0x80)
                        b--;
                    if (b > 0)
                        take = b;
                }
                size_t br = take;
                while (br > 0 && p[off + br] != ' ')
                    br--;
                if (br > 0)
                    take = br;
            }
            size_t s = off, e = off + take;
            while (s < e && p[s] == ' ')
                s++;
            while (e > s && p[e - 1] == ' ')
                e--;
            sb_appendn(sb, p + s, e - s);
            sb_append(sb, "\n");
            lines++;
            off += take;
            while (off < seg && p[off] == ' ')
                off++;
        }
        if (!nl)
            break;
        p = nl + 1;
    }
}

char *render_details_text(const GitData *data, const History *hist,
                          const Layout *lay, size_t commit, size_t branch,
                          size_t width)
{
    if (!data || commit >= data->commit_count)
        return NULL;
    const GitCommit *c = &data->commits[commit];
    StrBuf sb;
    sb_init(&sb);
    if (branch != NO_IDX && hist && branch < hist->branch_count)
        sb_appendf(&sb, "selezione: branch %s\n\n",
                   hist->branches[branch].name);
    sb_appendf(&sb, "commit: %s\n", c->hash ? c->hash : "-");
    sb_appendf(&sb, "autore: %s\n", (c->author && c->author[0]) ? c->author
                                                                 : "-");
    char date[32];
    render_format_date(c->date, date);
    sb_appendf(&sb, "data:   %s\n", date);

    sb_append(&sb, "messaggio:\n");
    append_wrapped(&sb, c->message, width > 2 ? width - 2 : width, 12);

    sb_append(&sb, "genitori:");
    if (c->parent_count == 0) {
        sb_append(&sb, " (nessuno)");
    } else {
        for (size_t k = 0; k < c->parent_count; k++) {
            char sh[16];
            gitdata_short_hash(c->parents[k], 8, sh);
            sb_appendf(&sb, " %s", sh);
        }
        if (c->parent_count > 1)
            sb_append(&sb, "  (merge)");
    }
    sb_append(&sb, "\n");

    sb_append(&sb, "riferimenti:");
    {
        bool any = false;
        for (size_t i = 0; i < data->ref_count; i++) {
            if (!data->refs[i].target ||
                strcmp(data->refs[i].target, c->hash) != 0)
                continue;
            sb_appendf(&sb, " %s%s", data->refs[i].name,
                       data->refs[i].is_head ? " (HEAD)" : "");
            any = true;
        }
        if (!any)
            sb_append(&sb, " (nessuno)");
    }
    sb_append(&sb, "\n");

    size_t owner = NO_IDX;
    if (branch != NO_IDX && hist && branch < hist->branch_count) {
        owner = branch;
    } else if (lay && commit < lay->commit_count) {
        owner = lay->commits[commit].owner;
    }
    if (hist && hist->shared && hist->shared[commit] && branch == NO_IDX) {
        sb_append(&sb, "ramo: tratto condiviso\nstato: ambiguo\n");
    } else if (owner == NO_IDX || !hist || owner >= hist->branch_count) {
        sb_append(&sb, "ramo: anonimo\n");
        if (hist && hist->merge_hint && hist->merge_hint[commit])
            sb_appendf(&sb, "motivo: nome dal messaggio di merge: %s\n", hist->merge_hint[commit]);
    } else {
        const BranchNode *b = &hist->branches[owner];
        sb_appendf(&sb, "ramo: %s  (padre: %s)\n", b->name,
                   b->parent ? b->parent : "-");
        sb_appendf(&sb, "stato: %s\n", parent_state_name(b->state));
        sb_append(&sb, "motivo: ");
        append_wrapped(&sb,
                       (b->motivation && b->motivation[0]) ? b->motivation : "-",
                       width > 10 ? width - 8 : width, 6);
        if (b->state == PARENT_AMBIGUOUS && b->suggested_parent)
            sb_appendf(&sb, "padre suggerito: %s\n", b->suggested_parent);
    }
    return sb.data;
}
