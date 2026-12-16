/* render.c - vedi render.h */
#include "render.h"

#include "util.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NO_IDX ((size_t)-1)

/* Palette delle corsie: 16 colori distinti e leggibili su fondo scuro. */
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

static uint8_t mix_channel(uint8_t a, uint8_t b, double t)
{
    double v = (double)a * (1.0 - t) + (double)b * t;
    if (v < 0.0)
        v = 0.0;
    if (v > 255.0)
        v = 255.0;
    return (uint8_t)(v + 0.5);
}

void render_line_color(const RenderLine *line, uint8_t out[3])
{
    size_t lane = line ? line->lane : 0;
    const uint8_t *base = g_palette[lane % RENDER_PALETTE_SIZE];
    RenderLineKind kind = line ? line->kind : RENDER_LINE_FIRST_PARENT;
    bool dashed = line ? line->dashed : false;
    if (kind == RENDER_LINE_MERGE_PARENT) {
        /* merge: tinta fredda, distinta dalle catene ma poco satura */
        static const uint8_t merge[3] = { 108, 128, 154 };
        for (int i = 0; i < 3; i++)
            out[i] = mix_channel(base[i], merge[i], 0.68);
    } else if (dashed) {
        /* relazione ambigua: ocra attenuato, riconoscibile dal tratteggio */
        static const uint8_t ambiguous[3] = { 196, 164, 102 };
        for (int i = 0; i < 3; i++)
            out[i] = mix_channel(base[i], ambiguous[i], 0.66);
    } else {
        /* catene e diramazioni: colore della corsia meno saturo */
        static const uint8_t slate[3] = { 84, 92, 108 };
        for (int i = 0; i < 3; i++)
            out[i] = mix_channel(base[i], slate[i], 0.46);
    }
}

/* Riempie una polilinea secondo la convenzione della scena. Ogni riga ha un
 * solo commit, quindi un tratto orizzontale all'altezza di una riga non
 * attraversa mai un nodo estraneo:
 *  - stessa corsia: verticale di 2 punti;
 *  - diramazione (RENDER_LINE_BRANCH): verticale nella corsia del figlio fino
 *    alla riga del genitore, poi orizzontale fino alla corsia del genitore;
 *  - merge (e suggerito): orizzontale alla riga del figlio fino alla corsia del
 *    genitore, poi verticale in quella corsia fino al genitore. */
static size_t route_line(RenderPt pts[RENDER_MAX_POINTS], RenderPt a, RenderPt b,
                         RenderLineKind kind)
{
    pts[0] = a;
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

/* Voce di etichetta: un riferimento (branch o tag) alla sua punta. */
typedef struct {
    size_t commit;
    RenderLabelKind kind;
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

/* Costruisce le etichette: una per (commit puntato, tipo). I riferimenti di un
 * branch con punta fuori dal log o nascosta dal filtro non producono etichetta
 * (non c'e' una cella a cui ancorarli); con RENDER_F_HIDE_REMOTES i nomi
 * remoti non entrano nei gruppi. Le coordinate sono quelle compatte. */
static void build_labels(Render *out, const GitData *data, const History *hist,
                         const Layout *lay, const size_t *row_of,
                         const size_t *lane_of, unsigned flags)
{
    size_t cap = (hist ? hist->branch_count : 0) +
                 (data ? data->ref_count : 0);
    LabelEntry *ents = xmalloc((cap ? cap : 1) * sizeof(LabelEntry));
    size_t ne = 0;
    if (hist) {
        for (size_t i = 0; i < hist->branch_count; i++) {
            if ((flags & RENDER_F_HIDE_REMOTES) && hist->branches[i].is_remote)
                continue;
            size_t row = lay->nodes[i].row;
            if (row == NO_IDX || row >= lay->commit_count ||
                row_of[row] == NO_IDX)
                continue;
            ents[ne].commit = row;
            ents[ne].kind = RENDER_LABEL_BRANCH;
            ents[ne].name = hist->branches[i].name;
            ents[ne].branch = i;
            ents[ne].is_head = hist->branches[i].is_head;
            ents[ne].is_remote = hist->branches[i].is_remote;
            ne++;
        }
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
            ents[ne].kind = RENDER_LABEL_TAG;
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
    size_t gi = 0;
    for (size_t i = 0; i < ne;) {
        size_t commit = ents[i].commit;
        int slot = 0;
        while (i < ne && ents[i].commit == commit) {
            RenderLabelKind kind = ents[i].kind;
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
                if (kind == RENDER_LABEL_BRANCH) {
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
                if (kind == RENDER_LABEL_BRANCH && !ents[i].is_remote)
                    has_local = true;
                i++;
            }
            RenderAnchor *an = &out->anchors[gi++];
            if (kind == RENDER_LABEL_BRANCH && i > group_begin) {
                an->branches = xmalloc((i - group_begin) * sizeof(size_t));
                an->branch_count = i - group_begin;
                for (size_t k = 0; k < an->branch_count; k++)
                    an->branches[k] = ents[group_begin + k].branch;
            }
            an->p.x = (double)lane_of[lay->commits[commit].lane];
            an->p.y = (double)row_of[commit];
            an->row = row_of[commit];
            an->commit = commit;
            an->slot = slot++;
            an->kind = kind;
            an->text = sb.data; /* il buffer passa alla scena */
            an->is_head = is_head;
            an->has_remote = has_remote;
            an->has_local = has_local;
            an->branch = rep;
            an->w = RENDER_LABEL_PAD +
                    RENDER_LABEL_CHAR * (double)strlen(sb.data);
            an->h = RENDER_LABEL_H;
        }
    }
    out->anchor_count = gi;
    free(ents);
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
    r->extent_x = ex;
    r->extent_y = ey;
}

/* Prova a sistemare il gruppo [begin, end) con il primo ancoraggio a `base`.
 * Restituisce false se un'etichetta del gruppo entrerebbe in collisione con una
 * gia' sistemata prima del gruppo (in tal caso chiamante prova un altro base).
 * Le collisioni interne al gruppo si risolvono aumentando lo slot, cosi'
 * branch e tag restano impilati anche con misure del font inattese. */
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
    out->rows = compact ? nvis : lay->rows;

    size_t head_ci = NO_IDX;
    if (data && data->head_hash)
        head_ci = gitdata_find_commit(data, data->head_hash);

    /* punti dei commit visibili: uno per cella, alla corsia e riga compatte */
    out->dot_count = nvis;
    out->dots = xcalloc(nvis ? nvis : 1, sizeof(RenderDot));
    for (size_t ci = 0; ci < n; ci++) {
        if (row_of[ci] == NO_IDX)
            continue;
        const LayoutCommit *cell = &lay->commits[ci];
        RenderDot *d = &out->dots[row_of[ci]];
        d->p.x = (double)lane_of[cell->lane];
        d->p.y = (double)row_of[ci];
        d->lane = lane_of[cell->lane];
        d->row = row_of[ci];
        d->commit = ci;
        d->head = (ci == head_ci);
        d->anon = (cell->owner == NO_IDX);
        d->merge_target = false;
    }

    /* archi: uno per ogni arco con entrambi gli estremi visibili. La
     * diramazione di un ramo con padre ambiguo si disegna tratteggiata (e' la
     * ipotesi del layout). */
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
        ln->n = route_line(ln->pts, a, b, ln->kind);
        ln->lane = lane_of[lay->commits[ce->from].lane];
        ln->dashed = false;
        if (ln->kind == RENDER_LINE_MERGE_PARENT)
            out->dots[row_of[ce->to]].merge_target = true;
        if (ln->kind == RENDER_LINE_BRANCH && hist) {
            size_t owner = lay->commits[ce->from].owner;
            if (owner != NO_IDX && owner < hist->branch_count &&
                hist->branches[owner].state == PARENT_AMBIGUOUS)
                ln->dashed = true;
        }
        nlines++;
    }
    out->line_count = nlines;

    /* etichette: un gruppo per (commit puntato visibile, tipo), alla corsia
     * compatta del commit. I nomi dello stesso gruppo si uniscono; i gruppi
     * dello stesso commit si impilano con uno slot crescente (branch prima dei
     * tag). */
    build_labels(out, data, hist, lay, row_of, lane_of, flags);
    render_relayout_labels(out);
    free(row_of);
    free(lane_of);
    free(used);
}

bool render_anchor_has_branch(const RenderAnchor *a, size_t branch)
{
    if (!a || a->kind != RENDER_LABEL_BRANCH)
        return false;
    for (size_t i = 0; i < a->branch_count; i++)
        if (a->branches[i] == branch)
            return true;
    return false;
}

void render_free(Render *r)
{
    if (!r)
        return;
    for (size_t i = 0; i < r->anchor_count; i++) {
        free(r->anchors[i].text);
        free(r->anchors[i].branches);
    }
    free(r->dots);
    free(r->lines);
    free(r->anchors);
    memset(r, 0, sizeof *r);
}

/* ---- selezione e dettagli (fase 6) ---------------------------------------- */

bool render_has_commit(const Render *r, size_t commit)
{
    if (!r)
        return false;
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
    /* dal fondo: l'ultimo gruppo disegnato e' quello col slot piu' alto */
    for (size_t i = r->anchor_count; i > 0; i--) {
        double x0, y0, x1, y1;
        render_label_rect(&r->anchors[i - 1], &x0, &y0, &x1, &y1);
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

static void format_date(int64_t unix_time, char out[32])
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
    format_date(c->date, date);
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
    if (owner == NO_IDX || !hist || owner >= hist->branch_count) {
        sb_append(&sb, "ramo: anonimo\n");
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
