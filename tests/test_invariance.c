/* test_invariance.c - la genealogia non deve dipendere dai nomi dei branch.
 *
 * Il difetto che questo test copre: le famiglie venivano visitate in ordine
 * alfabetico e "chi arriva prima rivendica il commit", quindi con gli stessi
 * commit e nomi diversi la genealogia cambiava (per esempio feature/login
 * diventava figlio di bugfix/crash, che in ordine alfabetico arriva prima).
 *
 * Il test non muove i riferimenti di Git: rinomina i riferimenti in memoria
 * (stessi commit, stesse punte) e ricostruisce il modello. Se il modello
 * dipendesse dai nomi, le due costruzioni darebbero risultati diversi. Il
 * confronto e' fatto per punta di commit, quindi i nomi non compaiono: stato,
 * padre, candidati e padre suggerito devono coincidere in ogni permutazione.
 *
 * L'unica eccezione dichiarata e' il pareggio sul nome fra candidati con la
 * stessa punta (suggestion_basis = SUGGESTION_NAME_TIE): li' il nome e' la
 * regola, quindi il confronto verifica solo la base dello spareggio e non la
 * scelta.
 */
#include "config.h"
#include "gitdata.h"
#include "history.h"
#include "layout.h"
#include "render.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

static int g_pass;
static int g_fail;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (cond) {                                                           \
            g_pass++;                                                         \
        } else {                                                               \
            g_fail++;                                                         \
            printf("FALLITO %s:%d: ", __FILE__, __LINE__);                    \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)

/* "nessun commit": come in history.c, l'assenza si indica con SIZE_MAX */
#define NO_TIP ((size_t)-1)

#define REQUIRE(cond, ...)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            g_fail++;                                                         \
            printf("FALLITO %s:%d: ", __FILE__, __LINE__);                    \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            return 2;                                                            \
        }                                                                      \
    } while (0)

/* proprieta' condivisa: serve la macro CHECK definita sopra */
#include "gg_checks.h"

/* ---------- descrizione del modello, per punta ---------- */

static size_t tip_of(const History *h, const GitData *d, const char *name)
{
    size_t node = history_find_branch(h, name);
    if (node == SIZE_MAX)
        return NO_TIP;
    return gitdata_find_commit(d, d->refs[h->branches[node].ref_index].target);
}

/* Hash abbreviato di un commit, "-" se assente. */
static const char *tip_tag(const GitData *d, size_t pos, char *buf, size_t buf_size)
{
    if (pos == NO_TIP || pos >= d->commit_count) {
        snprintf(buf, buf_size, "-");
        return buf;
    }
    snprintf(buf, buf_size, "%.8s", d->commits[pos].hash);
    return buf;
}

static int cmp_line(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Descrizione canonica: una riga per famiglia (per punta), ordinata per punta.
 * I nomi non compaiono, cosi' due permutazioni con nomi diversi si confrontano
 * riga per riga. */
static char *describe(const History *h, const GitData *d)
{
    size_t n = h->branch_count;
    char **lines = (char **)calloc(n ? n : 1, sizeof(char *));
    size_t count = 0;
    char a[32], b[32], c[32];

    for (size_t i = 0; i < n; i++) {
        size_t tip = gitdata_find_commit(d, d->refs[h->branches[i].ref_index].target);
        if (tip == NO_TIP)
            continue;
        /* una riga per famiglia: la famiglia e' l'insieme dei riferimenti con
         * la stessa punta, quindi basta la prima voce incontrata */
        bool gia = false;
        for (size_t k = 0; k < i && !gia; k++) {
            size_t t2 = gitdata_find_commit(d, d->refs[h->branches[k].ref_index].target);
            if (t2 == tip)
                gia = true;
        }
        if (gia)
            continue;

        StrBuf sb;
        sb_init(&sb);
        sb_appendf(&sb, "%s stato=%d padre=", tip_tag(d, tip, a, sizeof a),
                   (int)h->branches[i].state);
        if (h->branches[i].parent)
            sb_appendf(&sb, "%s", tip_tag(d, tip_of(h, d, h->branches[i].parent), b,
                                          sizeof b));
        else
            sb_append(&sb, "-");
        if (h->branches[i].fork_hash)
            sb_appendf(&sb, " fork=%.8s", h->branches[i].fork_hash);
        else
            sb_append(&sb, " fork=-");
        /* candidati, come punte, in ordine */
        char **tags = (char **)calloc(h->branches[i].candidate_count + 1,
                                      sizeof(char *));
        size_t nt = 0;
        for (size_t k = 0; k < h->branches[i].candidate_count; k++) {
            tags[nt++] = xstrdup(tip_tag(d, tip_of(h, d, h->branches[i].candidates[k]), c,
                                          sizeof c));
        }
        qsort(tags, nt, sizeof(char *), cmp_line);
        sb_append(&sb, " candidati=[");
        for (size_t k = 0; k < nt; k++) {
            if (k)
                sb_append(&sb, ",");
            sb_append(&sb, tags[k]);
            free(tags[k]);
        }
        free(tags);
        sb_append(&sb, "]");
        /* Il nome usato per distinguere alias cambia con la permutazione. */
        if (h->branches[i].suggestion_basis == SUGGESTION_NAME_TIE)
            sb_append(&sb, " suggerito=parita-di-nome");
        else if (h->branches[i].suggested_parent)
            sb_appendf(&sb, " suggerito=%s",
                       tip_tag(d, tip_of(h, d, h->branches[i].suggested_parent), b,
                               sizeof b));
        else
            sb_append(&sb, " suggerito=-");
        lines[count++] = sb.data ? sb.data : xstrdup("");
    }
    qsort(lines, count, sizeof(char *), cmp_line);

    StrBuf out;
    sb_init(&out);
    for (size_t i = 0; i < count; i++) {
        sb_append(&out, lines[i]);
        sb_append(&out, "\n");
        free(lines[i]);
    }
    free(lines);
    return out.data;
}

/* Descrizione canonica della disposizione, per famiglia (per punta): corsia,
 * riga e archi uscenti. Come describe(), i nomi non compaiono: due permutazioni
 * con nomi diversi si confrontano riga per riga. */
static char *describe_layout(const History *h, const GitData *d, const Layout *l)
{
    size_t n = h->branch_count;
    char **lines = (char **)calloc(n + l->commit_count + l->cedge_count + 1,
                                   sizeof(char *));
    size_t count = 0;
    char a[32], b[32];

    for (size_t i = 0; i < n; i++) {
        size_t tip =
            gitdata_find_commit(d, d->refs[h->branches[i].ref_index].target);
        if (tip == NO_TIP)
            continue;
        bool gia = false;
        for (size_t k = 0; k < i && !gia; k++) {
            size_t t2 =
                gitdata_find_commit(d, d->refs[h->branches[k].ref_index].target);
            if (t2 == tip)
                gia = true;
        }
        if (gia)
            continue;

        StrBuf sb;
        sb_init(&sb);
        sb_appendf(&sb, "%s corsia=%zu riga=%zu archi=[",
                   tip_tag(d, tip, a, sizeof a), l->nodes[i].lane,
                   l->nodes[i].row);
        char **tags = (char **)calloc(l->edge_count + 1, sizeof(char *));
        size_t nt = 0;
        for (size_t e = 0; e < l->edge_count; e++) {
            if (l->edges[e].child >= n)
                continue;
            size_t ctip = gitdata_find_commit(
                d, d->refs[h->branches[l->edges[e].child].ref_index].target);
            if (ctip != tip)
                continue;
            size_t ptip = gitdata_find_commit(
                d, d->refs[h->branches[l->edges[e].parent].ref_index].target);
            tags[nt] = xmalloc(64);
            snprintf(tags[nt], 64, "%s:%s", tip_tag(d, ptip, b, sizeof b),
                     l->edges[e].kind == LAYOUT_EDGE_SUGGESTED ? "suggerito"
                                                               : "continuo");
            nt++;
        }
        qsort(tags, nt, sizeof(char *), cmp_line);
        bool first = true;
        for (size_t k = 0; k < nt; k++) {
            if (k && strcmp(tags[k], tags[k - 1]) == 0)
                continue; /* archi identici (alias sulla stessa punta) */
            if (!first)
                sb_append(&sb, ",");
            first = false;
            sb_append(&sb, tags[k]);
        }
        for (size_t k = 0; k < nt; k++)
            free(tags[k]);
        free(tags);
        sb_append(&sb, "]");
        lines[count++] = sb.data ? sb.data : xstrdup("");
    }

    /* commit: riga, corsia e proprietario (per punta di commit), con gli archi
     * tra commit; anche qui i nomi non devono entrare nel confronto */
    for (size_t ci = 0; ci < l->commit_count; ci++) {
        const LayoutCommit *cell = &l->commits[ci];
        const char *owner = "-";
        if (cell->owner != NO_TIP && cell->owner < h->branch_count) {
            size_t otip = gitdata_find_commit(
                d, d->refs[h->branches[cell->owner].ref_index].target);
            owner = tip_tag(d, otip, b, sizeof b);
        }
        StrBuf sb;
        sb_init(&sb);
        sb_appendf(&sb, "commit %s riga=%zu corsia=%zu proprietario=%s",
                   tip_tag(d, ci, a, sizeof a), cell->row, cell->lane, owner);
        lines[count++] = sb.data ? sb.data : xstrdup("");
    }
    for (size_t e = 0; e < l->cedge_count; e++) {
        const LayoutCommitEdge *ce = &l->cedges[e];
        StrBuf sb;
        sb_init(&sb);
        sb_appendf(&sb, "arco tra commit %s -> %s tipo=%d",
                   tip_tag(d, ce->from, a, sizeof a),
                   tip_tag(d, ce->to, b, sizeof b), (int)ce->kind);
        lines[count++] = sb.data ? sb.data : xstrdup("");
    }
    qsort(lines, count, sizeof(char *), cmp_line);

    StrBuf out;
    sb_init(&out);
    for (size_t i = 0; i < count; i++) {
        sb_append(&out, lines[i]);
        sb_append(&out, "\n");
        free(lines[i]);
    }
    free(lines);
    return out.data;
}

/* ---------- permutazioni dei nomi ---------- */

/* Copia di GitData con i nomi del gruppo permutati: stessi commit, stesse
 * punte, solo le stringhe dei riferimenti cambiano. */
static void apply_perm(const GitData *base, const char **names, size_t n,
                       const size_t *perm, GitData *out)
{
    *out = *base;
    out->refs = (GitRef *)calloc(base->ref_count ? base->ref_count : 1,
                                 sizeof(GitRef));
    out->ref_count = 0;
    for (size_t i = 0; i < base->ref_count; i++) {
        const GitRef *src = &base->refs[i];
        if (src->kind == REF_TAG) {
            out->refs[out->ref_count++] = *src;
            continue;
        }
        const char *nuovo = src->name;
        for (size_t k = 0; k < n; k++) {
            if (strcmp(src->name, names[k]) == 0) {
                nuovo = names[perm[k]];
                break;
            }
        }
        GitRef *dst = &out->refs[out->ref_count++];
        *dst = *src;
        dst->name = xstrdup(nuovo);
        char full[512];
        snprintf(full, sizeof full, "%s%s",
                 src->kind == REF_REMOTE_BRANCH ? "refs/remotes/" : "refs/heads/",
                 nuovo);
        dst->full_name = xstrdup(full);
    }
}

static void free_perm(GitData *d)
{
    for (size_t i = 0; i < d->ref_count; i++)
        if (d->refs[i].kind != REF_TAG) {
            free(d->refs[i].name);
            free(d->refs[i].full_name);
        }
    free(d->refs);
}

/* Copia con i riferimenti in un ordine diverso (stessi oggetti, stesse punte,
 * stessi nomi): l'ordine dell'array dei riferimenti non deve entrare in nessuna
 * regola, quindi il modello deve restare identico. */
static void apply_reorder(const GitData *in, int kind, GitData *out)
{
    size_t n = in->ref_count;
    *out = *in;
    out->refs = (GitRef *)calloc(n ? n : 1, sizeof(GitRef));
    for (size_t i = 0; i < n; i++) {
        size_t src;
        if (kind == 1)
            src = n - 1 - i; /* ordine invertito */
        else if (kind == 2)
            src = (i + 1) % n; /* rotazione di uno */
        else
            src = i;
        out->refs[i] = in->refs[src];
    }
    out->ref_count = n;
}

/* Libera solo l'array: le stringhe sono quelle della copia da cui deriva. */
static void free_reorder(GitData *d)
{
    free(d->refs);
    d->refs = NULL;
    d->ref_count = 0;
}

/* Tutte le permutazioni di 0..n-1 (n <= 4: 24 al massimo). */
/* Tutte le permutazioni di 0..n-1 (n <= 4, quindi al massimo 24). */
static size_t permutations(size_t n, size_t perm[][4], size_t max)
{
    size_t p[4];
    for (size_t i = 0; i < n; i++)
        p[i] = i;
    size_t total = 1;
    for (size_t i = 2; i <= n; i++)
        total *= i;
    size_t count = 0;
    while (count < total && count < max) {
        for (size_t i = 0; i < n; i++)
            perm[count][i] = p[i];
        count++;
        if (count == total)
            break;
        /* prossima permutazione lessicografica */
        size_t i = n;
        while (i > 1 && p[i - 2] >= p[i - 1])
            i--;
        if (i <= 1)
            break;
        size_t j = n;
        while (p[j - 1] <= p[i - 2])
            j--;
        size_t tmp = p[i - 2];
        p[i - 2] = p[j - 1];
        p[j - 1] = tmp;
        for (size_t l = i - 1, r = n - 1; l < r; l++, r--) {
            size_t x = p[l];
            p[l] = p[r];
            p[r] = x;
        }
    }
    return count;
}
/* ---------- aciclicita' dei padri suggeriti ---------- */

/* I padri suggeriti formano un grafo con un arco per ogni stato 'ambiguo' con
 * suggerimento: se contenessero un ciclo, il layout non potrebbe seguirli e
 * la "catena dei padri" non avrebbe senso. Si verifica ogni modello costruito. */
static void check_suggestions_acyclic(const History *h, const char *etichetta)
{
    size_t count = h->branch_count;
    for (size_t i = 0; i < count; i++) {
        if (!h->branches[i].suggested_parent)
            continue;
        /* senza cicli la catena dei padri suggeriti termina in un branch
         * senza suggerimento: altrimenti un nodo tornerebbe su se stesso e
         * il cammino non finirebbe */
        size_t cur = i;
        size_t steps = 0;
        while (steps < count &&
               h->branches[cur].suggested_parent != NULL) {
            size_t nxt = history_find_branch(h, h->branches[cur].suggested_parent);
            if (nxt == (size_t)-1) {
                CHECK(false, "%s: suggerito '%s' non risolvito", etichetta,
                      h->branches[cur].suggested_parent);
                break;
            }
            cur = nxt;
            steps++;
        }
        CHECK(steps < count || !h->branches[cur].suggested_parent,
              "%s: ciclo nel grafo dei padri suggeriti partendo da '%s'",
              etichetta, h->branches[i].name);
    }
}

/* ---------- confronto su tutti i gruppi ---------- */

static void check_group(const GitData *base, const char **names, size_t n,
                        const char *etichetta, int *permutazioni_totali)
{
    size_t perm[24][4];
    size_t count = permutations(n, perm, 24);
    char *riferimento = NULL;
    char *rif_layout = NULL;

    for (size_t k = 0; k < count; k++) {
        GitData permuted;
        apply_perm(base, names, n, perm[k], &permuted);

        /* stesso impianto degli altri test: tronco implicito (main/master) */
        char **names = (char **)calloc(permuted.ref_count + 1, sizeof(char *));
        size_t nn = 0;
        for (size_t i = 0; i < permuted.ref_count; i++)
            if (permuted.refs[i].kind == REF_LOCAL_BRANCH)
                names[nn++] = permuted.refs[i].name;
        GraphConfig cfg;
        memset(&cfg, 0, sizeof cfg);
        config_set_implicit_trunk(&cfg, names, nn);

        History hist;
        char err[512];
        bool ok = history_build(&hist, &permuted, &cfg, err, sizeof err);
        if (!ok) {
            CHECK(false, "%s: history_build fallita (%s)", etichetta, err);
            free_perm(&permuted);
            free(names);
            config_free(&cfg);
            continue;
        }
        char *desc = describe(&hist, &permuted);
        /* il grafo dei padri suggeriti non deve chiudere in ciclo, in
         * nessuna permutazione */
        check_suggestions_acyclic(&hist, etichetta);
        /* e ogni ramo con un tronco fra gli antenati deve avere un padre o
         * un padre suggerito che arriva al tronco */
        gg_check_trunk_ancestry(&hist, &permuted, etichetta);
        /* la disposizione (fase 3) non deve dipendere dai nomi */
        Layout lay;
        layout_build(&lay, &hist);
        gg_check_layout(&lay, &hist, etichetta);
        char *dl = describe_layout(&hist, &permuted, &lay);
        layout_free(&lay);
        if (k == 0) {
            riferimento = desc;
            rif_layout = dl;
            printf("%s: %zu permutazioni, modello di riferimento:\n%s", etichetta,
                   count, riferimento);
        } else {
            CHECK(strcmp(desc, riferimento) == 0,
                  "%s: la permutazione %zu cambia il modello\n--- atteso ---\n%s"
                  "--- trovato ---\n%s",
                  etichetta, k, riferimento, desc);
            free(desc);
            CHECK(strcmp(dl, rif_layout) == 0,
                  "%s: la permutazione %zu cambia la disposizione\n"
                  "--- atteso ---\n%s--- trovato ---\n%s",
                  etichetta, k, rif_layout, dl);
            free(dl);
        }
        (*permutazioni_totali)++;
        history_free(&hist);
        free_perm(&permuted);
        free(names);
        config_free(&cfg);
    }
    free(riferimento);
    free(rif_layout);
}

/* Costruisce il modello sulla copia data e ne restituisce le due descrizioni
 * canoniche (genealogia e disposizione). Le proprieta' condivise sono
 * controllate qui: nessun chiamante deve ricordarsele. */
static bool describe_model(const GitData *d, const char *etichetta, char **out_gen,
                           char **out_lay)
{
    char **names = (char **)calloc(d->ref_count + 1, sizeof(char *));
    size_t nn = 0;
    for (size_t i = 0; i < d->ref_count; i++)
        if (d->refs[i].kind == REF_LOCAL_BRANCH)
            names[nn++] = d->refs[i].name;
    GraphConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    config_set_implicit_trunk(&cfg, names, nn);

    History hist;
    char err[512];
    bool ok = history_build(&hist, d, &cfg, err, sizeof err);
    if (!ok) {
        CHECK(false, "%s: history_build fallita (%s)", etichetta, err);
        free(names);
        config_free(&cfg);
        return false;
    }
    check_suggestions_acyclic(&hist, etichetta);
    gg_check_trunk_ancestry(&hist, d, etichetta);
    Layout lay;
    layout_build(&lay, &hist);
    gg_check_layout(&lay, &hist, etichetta);
    *out_gen = describe(&hist, d);
    *out_lay = describe_layout(&hist, d, &lay);
    layout_free(&lay);
    history_free(&hist);
    free(names);
    config_free(&cfg);
    return true;
}

/* Verita' attesa del caso a due merge: il branch 'b' e' ambiguo, senza padre,
 * con 'x' e 'y' fra i candidati, e la motivazione dichiara che la struttura non
 * distingue (nessuna certezza che Git non da'). */
static void check_b_ambiguous(const GitData *data, const char *b_name,
                              const char *x_name, const char *y_name,
                              const char *etichetta)
{
    char **names = (char **)calloc(data->ref_count + 1, sizeof(char *));
    size_t nn = 0;
    for (size_t i = 0; i < data->ref_count; i++)
        if (data->refs[i].kind == REF_LOCAL_BRANCH)
            names[nn++] = data->refs[i].name;
    GraphConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    config_set_implicit_trunk(&cfg, names, nn);

    History hist;
    char err[512];
    if (!history_build(&hist, data, &cfg, err, sizeof err)) {
        CHECK(false, "%s: history_build fallita (%s)", etichetta, err);
        free(names);
        config_free(&cfg);
        return;
    }
    size_t bi = history_find_branch(&hist, b_name);
    CHECK(bi != (size_t)-1, "%s: branch '%s' assente dal modello", etichetta,
          b_name);
    if (bi != (size_t)-1) {
        const BranchNode *bn = &hist.branches[bi];
        CHECK(bn->state == PARENT_AMBIGUOUS && bn->parent == NULL,
              "%s: '%s' atteso ambiguo senza padre, trovato %s (stato %d)",
              etichetta, b_name, bn->parent ? bn->parent : "-", (int)bn->state);
        size_t tx = tip_of(&hist, data, x_name);
        size_t ty = tip_of(&hist, data, y_name);
        bool cx = false, cy = false;
        for (size_t k = 0; k < bn->candidate_count && bn->candidates; k++) {
            size_t ct = tip_of(&hist, data, bn->candidates[k]);
            if (ct == tx)
                cx = true;
            if (ct == ty)
                cy = true;
        }
        CHECK(cx && cy,
              "%s: fra i candidati di '%s' mancano i due che hanno integrato "
              "(candidati: %zu, x=%s y=%s)",
              etichetta, b_name, bn->candidate_count, cx ? "si" : "no",
              cy ? "si" : "no");
        CHECK(bn->motivation &&
                  strstr(bn->motivation, "integrato questo branch con un merge"),
              "%s: la motivazione di '%s' non dichiara i due merge: %s",
              etichetta, b_name, bn->motivation ? bn->motivation : "-");
    }
    history_free(&hist);
    free(names);
    config_free(&cfg);
}

/* Il modello non deve cambiare quando cambiano i nomi del gruppo (base, x, y,
 * b) ne' l'ordine dei riferimenti nell'array. Il difetto coperto: il padre
 * veniva dedotto dal primo candidato con la punta di b nella storia, quindi il
 * primo nell'ordine dei riferimenti, che non e' un fatto di Git. */
static void check_doppio_merge(const GitData *data, const char **names, size_t n,
                               const char *b_name, const char *x_name,
                               const char *y_name, const char *etichetta)
{
    check_b_ambiguous(data, b_name, x_name, y_name, etichetta);

    size_t perm[24][4];
    size_t count = permutations(n, perm, 24);
    char *riferimento = NULL;
    char *rif_layout = NULL;
    size_t confronti = 0;

    for (size_t k = 0; k < count; k++) {
        GitData rinominato;
        apply_perm(data, names, n, perm[k], &rinominato);
        for (int ordine = 0; ordine < 3; ordine++) {
            GitData ordinato;
            apply_reorder(&rinominato, ordine, &ordinato);
            char *desc = NULL, *dl = NULL;
            if (describe_model(&ordinato, etichetta, &desc, &dl)) {
                if (k == 0 && ordine == 0) {
                    riferimento = desc;
                    rif_layout = dl;
                    printf("%s: %zu permutazioni x 3 ordini, modello di "
                           "riferimento:\n%s",
                           etichetta, count, riferimento);
                } else if (riferimento && rif_layout) {
                    CHECK(strcmp(desc, riferimento) == 0,
                          "%s: nomi %zu / ordine %d cambiano il modello\n"
                          "--- atteso ---\n%s--- trovato ---\n%s",
                          etichetta, k, ordine, riferimento, desc);
                    CHECK(strcmp(dl, rif_layout) == 0,
                          "%s: nomi %zu / ordine %d cambiano la disposizione\n"
                          "--- atteso ---\n%s--- trovato ---\n%s",
                          etichetta, k, ordine, rif_layout, dl);
                    free(desc);
                    free(dl);
                } else {
                    /* il modello di riferimento non e' stato costruito (il
                     * fallimento e' gia' stato registrato): niente da
                     * confrontare */
                    free(desc);
                    free(dl);
                }
                confronti++;
            }
            free_reorder(&ordinato);
        }
        free_perm(&rinominato);
    }
    CHECK(confronti == count * 3,
          "%s: modelli costruiti %zu, attesi %zu", etichetta, confronti,
          count * 3);
    free(riferimento);
    free(rif_layout);
}

/* ---------- repository di prova costruiti al volato ---------- */

static char g_work[MAX_PATH];

static bool run_git_in(const char *dir, const char *const *args, char *err,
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
        /* diagnostica: quale comando e' fallito e con quale uscita */
        printf("  [git] in %s, uscita %d: git", dir, code);
        for (size_t i = 1; argv[i]; i++)
            printf(" %s", argv[i]);
        printf(" | errore: %s", se.data ? se.data : "(vuoto)");
        if (so.data)
            printf(" | uscita: %s", so.data);
        printf("\n");
    }
    sb_free(&so);
    sb_free(&se);
    return ok && code == 0;
}

/* toglie la directory di lavoro per non lasciare il processo fermo li' */
static void back_to(const char *dir)
{
    SetCurrentDirectoryA(dir);
}

/* Crea un repository piccolo e leggibile: base, poi rami che nascono da un
 * punto scelto. Le date sono esplicite e crescenti, cosi' le date non
 * confondono il confronto fra nomi diversi. */
static void remove_tree(const char *path);

static bool make_repo(const char *path, const char *scenario, bool stesso_orario,
                    char *err, size_t err_size)
{
    /* directory pulita: un tentativo precedente interrotto non deve lasciare
     * rami vecchi, altrimenti git init riuscirebbe ma i comandi fallirebbero */
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "base", "-q", NULL};
    if (!run_git_in(path, init, err, err_size))
        return false;
    /* orari espliciti e crescenti: le date non devono confondere il confronto
     * fra nomi diversi, e ogni commit ha un orario proprio */
    static int clock = 1700000000;
    char date[32];
    const char *args[16];
    size_t k = 0;
    const char *radice[] = {"-c", "user.name=T", "-c", "user.email=t@t", "commit",
                            "-q", "--allow-empty", "-m", "R", NULL};
    snprintf(date, sizeof date, "@%d +0000", clock++);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
    for (k = 0; radice[k] && k < 15; k++)
        args[k] = radice[k];
    args[k] = NULL;
    if (!run_git_in(path, args, err, err_size))
        return false;

    if (strcmp(scenario, "nidificazione") == 0) {
        /* base: R, S ; poi un ramo che nasce da R (2 commit) e uno che nasce
         * dal primo di quei due: struttura annidata */
        clock += 60;
        snprintf(date, sizeof date, "@%d +0000", clock);
        SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
        SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
        const char *s[] = {"-c", "user.name=T", "-c", "user.email=t@t", "commit",
                           "-q", "--allow-empty", "-m", "S", NULL};
        if (!run_git_in(path, s, err, err_size))
            return false;
        const char *co[] = {"checkout", "-q", "-b", "outer", "base~1", NULL};
        if (!run_git_in(path, co, err, err_size))
            return false;
        for (int i = 0; i < 2; i++) {
            clock += 60;
            snprintf(date, sizeof date, "@%d +0000", clock);
            SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
            SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
            char msg[8];
            snprintf(msg, sizeof msg, "O%d", i + 1);
            const char *cm[] = {"-c", "user.name=T", "-c", "user.email=t@t",
                                "commit", "-q", "--allow-empty", "-m", msg, NULL};
            if (!run_git_in(path, cm, err, err_size))
                return false;
        }
        clock += 60;
        snprintf(date, sizeof date, "@%d +0000", clock);
        SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
        SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
        const char *ci[] = {"checkout", "-q", "-b", "inner", "outer~1", NULL};
        if (!run_git_in(path, ci, err, err_size))
            return false;
        const char *cmi[] = {"-c", "user.name=T", "-c", "user.email=t@t",
                             "commit", "-q", "--allow-empty", "-m", "I1", NULL};
        if (!run_git_in(path, cmi, err, err_size))
            return false;
        const char *back[] = {"checkout", "-q", "base", NULL};
        return run_git_in(path, back, err, err_size);
    }

    /* tre rami dallo stesso punto interno (hub ha un commit sopra il punto) */
    if (stesso_orario) {
        snprintf(date, sizeof date, "@%d +0000", 1700000000);
        SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
        SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
    }
    const char *ch[] = {"checkout", "-q", "-b", "hub", "base", NULL};
    if (!run_git_in(path, ch, err, err_size))
        return false;
    for (int i = 0; i < 2; i++) {
        clock += 60;
        snprintf(date, sizeof date, "@%d +0000", clock);
        SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
        SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
        char msg[8];
        snprintf(msg, sizeof msg, "H%d", i + 1);
        const char *cm[] = {"-c", "user.name=T", "-c", "user.email=t@t", "commit",
                            "-q", "--allow-empty", "-m", msg, NULL};
        if (!run_git_in(path, cm, err, err_size))
            return false;
    }
    const char *gruppi[2][2] = {{"hub2", "hub"}, {"zeta", "hub"}};
    for (int g = 0; g < 2; g++) {
        /* il punto di diramazione e' il primo commit di hub ("hub~1") */
        char da[64];
        snprintf(da, sizeof da, "hub~1");
        const char *co[8];
        size_t c = 0;
        co[c++] = "checkout";
        co[c++] = "-q";
        co[c++] = "-b";
        co[c++] = gruppi[g][0];
        co[c++] = da;
        co[c] = NULL;
        if (!run_git_in(path, co, err, err_size))
            return false;
        clock += 60;
        snprintf(date, sizeof date, "@%d +0000", clock);
        SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
        SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
        char msg[8];
        snprintf(msg, sizeof msg, "%c1", gruppi[g][0][0]);
        const char *cm[] = {"-c", "user.name=T", "-c", "user.email=t@t", "commit",
                            "-q", "--allow-empty", "-m", msg, NULL};
        if (!run_git_in(path, cm, err, err_size))
            return false;
    }
    const char *back[] = {"checkout", "-q", "base", NULL};
    return run_git_in(path, back, err, err_size);
}

/* Rimuove un albero (solo sotto la directory temporanea creata dal test). */
static void remove_tree(const char *path)
{
    char temp[MAX_PATH];
    DWORD n = GetTempPathA(sizeof temp, temp);
    if (n == 0 || n >= sizeof temp)
        return;
    size_t tl = strlen(temp);
    while (tl > 0 && (temp[tl - 1] == '\\' || temp[tl - 1] == '/'))
        temp[--tl] = '\0';
    /* il percorso deve stare sotto la temporanea e avere il nostro prefisso */
    if (strncmp(path, temp, tl) != 0)
        return;
    if (strstr(path, "gg_invarianza") == NULL)
        return;
    /* il percorso da elencare e' la directory con il carattere jolly: con la
     * directory nuda FindFirstFile restituirebbe lei stessa */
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

/* ---------- i casi di riproduzione mk3: due fratelli sullo stesso punto ---- */

/* Un commit vuoto con l'istante voluto. Lo script di riproduzione mk3.sh usa
 * una data per riga (`cm N`): qui l'ordine relativo delle date resta lo
 * stesso, con istanti separati per non introdurre pareggi di data. */
static bool commit_at(const char *path, long long istante, const char *msg,
                      char *err, size_t err_size)
{
    char date[40];
    snprintf(date, sizeof date, "@%lld +0000", istante);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
    const char *cm[] = {"-c", "user.name=T", "-c", "user.email=t@t", "commit",
                        "-q", "--allow-empty", "-m", msg, NULL};
    bool ok = run_git_in(path, cm, err, err_size);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", NULL);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", NULL);
    return ok;
}

/* Lo stesso storico dello script di riproduzione mk3.sh: main (A, B), il
 * genitore P (L1, L2) nato da main~1, il figlio C che nasce a L2 e il
 * genitore che prosegue con L3 prima (modalita' A) o dopo (modalita' B) del
 * lavoro di C. In entrambi i casi il punto di diramazione di entrambi i rami
 * e' L2: due fratelli nati dallo stesso punto. */
static bool make_mk3(const char *path, const char *p_name, const char *c_name,
                     char mode, char *err, size_t err_size)
{
    back_to(g_work);
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "main", "-q", NULL};
    if (!run_git_in(path, init, err, err_size))
        return false;
    long long t = 1771000000; /* base fissa: il repo e' ripetibile */
    if (!commit_at(path, t, "A", err, err_size) ||
        !commit_at(path, t + 1, "B", err, err_size))
        return false;
    const char *co_p[] = {"checkout", "-q", "-b", p_name, "main~1", NULL};
    if (!run_git_in(path, co_p, err, err_size))
        return false;
    if (!commit_at(path, t + 2, "L1", err, err_size) ||
        !commit_at(path, t + 3, "L2", err, err_size))
        return false;
    if (mode == 'A') {
        /* il genitore prosegue (L3), poi il figlio nasce da P~1 (= L2) */
        if (!commit_at(path, t + 4, "L3", err, err_size))
            return false;
        char da[MAX_PATH];
        snprintf(da, sizeof da, "%s~1", p_name);
        const char *co_c[] = {"checkout", "-q", "-b", c_name, da, NULL};
        if (!run_git_in(path, co_c, err, err_size))
            return false;
        if (!commit_at(path, t + 5, "C1", err, err_size))
            return false;
    } else {
        /* il figlio nasce dalla punta del genitore (= L2), poi il genitore
         * prosegue (L3) */
        const char *co_c[] = {"checkout", "-q", "-b", c_name, p_name, NULL};
        if (!run_git_in(path, co_c, err, err_size))
            return false;
        if (!commit_at(path, t + 4, "C1", err, err_size))
            return false;
        const char *back[] = {"checkout", "-q", p_name, NULL};
        if (!run_git_in(path, back, err, err_size))
            return false;
        if (!commit_at(path, t + 5, "L3", err, err_size))
            return false;
    }
    const char *fine[] = {"checkout", "-q", "main", NULL};
    return run_git_in(path, fine, err, err_size);
}

/* Un merge --no-ff con l'istante voluto (autore e committer). */
static bool merge_at(const char *path, long long istante, const char *branch,
                     char *err, size_t err_size)
{
    char date[40];
    snprintf(date, sizeof date, "@%lld +0000", istante);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", date);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", date);
    const char *mg[] = {"-c",   "user.name=T", "-c",      "user.email=t@t",
                        "merge", "-q",         "--no-ff", "-m",
                        "MERGE", branch,       NULL};
    bool ok = run_git_in(path, mg, err, err_size);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", NULL);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", NULL);
    return ok;
}

/* Repository con due candidati distinti che hanno integrato lo stesso branch
 * con un merge: 'b' nasce da un punto interno di 'base' (P, che non e' la punta
 * di nessuno e non sta sul tronco), 'x' e 'y' nascono da quel punto e poi
 * uniscono 'b' con un merge --no-ff. La struttura Git non dice quale dei due
 * sia il padre: il modello deve restare ambiguo, qualunque sia l'ordine dei
 * riferimenti. */
static bool make_doppio_merge(const char *path, const char *b_name,
                              const char *x_name, const char *y_name, char *err,
                              size_t err_size)
{
    back_to(g_work);
    remove_tree(path);
    CreateDirectoryA(path, NULL);
    const char *init[] = {"init", "-b", "main", "-q", NULL};
    if (!run_git_in(path, init, err, err_size))
        return false;
    long long t = 1780000000; /* base fissa: repository ripetibile */
    if (!commit_at(path, t, "A", err, err_size) ||
        !commit_at(path, t + 1, "B", err, err_size))
        return false;
    /* base nasce da main~1 (= A): P e Q */
    const char *co_base[] = {"checkout", "-q", "-b", "base", "main~1", NULL};
    if (!run_git_in(path, co_base, err, err_size))
        return false;
    if (!commit_at(path, t + 2, "P", err, err_size) ||
        !commit_at(path, t + 3, "Q", err, err_size))
        return false;
    /* b nasce da base~1 (= P) */
    const char *da = "base~1";
    const char *co_b[] = {"checkout", "-q", "-b", b_name, da, NULL};
    if (!run_git_in(path, co_b, err, err_size))
        return false;
    if (!commit_at(path, t + 4, "B1", err, err_size))
        return false;
    /* x e y nascono da P e ognuno integra b con un merge */
    const char *nomi[2] = {x_name, y_name};
    const char *msg[2] = {"X1", "Y1"};
    for (int i = 0; i < 2; i++) {
        const char *co[8];
        size_t c = 0;
        co[c++] = "checkout";
        co[c++] = "-q";
        co[c++] = "-b";
        co[c++] = nomi[i];
        co[c++] = da;
        co[c] = NULL;
        if (!run_git_in(path, co, err, err_size))
            return false;
        if (!commit_at(path, t + 5 + 2 * i, msg[i], err, err_size))
            return false;
        if (!merge_at(path, t + 6 + 2 * i, b_name, err, err_size))
            return false;
    }
    const char *fine[] = {"checkout", "-q", "main", NULL};
    return run_git_in(path, fine, err, err_size);
}

static void check_mk3_scene(const History *hist, const char *etichetta);

/* Verita' nota dei casi mk3 (regola dei fratelli): i due rami nascono dallo
 * stesso punto e nessuno contiene l'altro, quindi sono sempre ambigui
 * l'uno con l'altro, qualunque sia il nome o la data dei commit. */
static void check_mk3(const GitData *data, const char *p_name,
                      const char *c_name, bool p_piu_vecchio,
                      const char *etichetta)
{
    char **names = (char **)calloc(data->ref_count + 1, sizeof(char *));
    size_t nn = 0;
    for (size_t i = 0; i < data->ref_count; i++)
        if (data->refs[i].kind == REF_LOCAL_BRANCH)
            names[nn++] = data->refs[i].name;
    GraphConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    config_set_implicit_trunk(&cfg, names, nn);
    History hist;
    char err[512];
    if (!history_build(&hist, data, &cfg, err, sizeof err)) {
        CHECK(false, "%s: history_build fallita (%s)", etichetta, err);
        free(names);
        config_free(&cfg);
        return;
    }
    /* Invertire le date non inverte la paternita'. */
    const char *nome_nato_prima = p_piu_vecchio ? p_name : c_name;
    const char *nome_nato_dopo = p_piu_vecchio ? c_name : p_name;
    for (size_t i = 0; i < hist.branch_count; i++) {
        const BranchNode *b = &hist.branches[i];
        bool e_prima = strcmp(b->name, nome_nato_prima) == 0;
        bool e_dopo = strcmp(b->name, nome_nato_dopo) == 0;
        if (!e_prima && !e_dopo)
            continue; /* solo i due fratelli; main e' coperto dall'aciclicita' */
        const char *altro = e_prima ? nome_nato_dopo : nome_nato_prima;
        CHECK(b->state == PARENT_AMBIGUOUS && b->parent == NULL,
              "%s: '%s' atteso ambiguo senza padre, trovato %s (stato %d)",
              etichetta, b->name, b->parent ? b->parent : "-", (int)b->state);
        bool c_altro = false, c_main = false;
        for (size_t k = 0; k < b->candidate_count && b->candidates; k++) {
            if (strcmp(b->candidates[k], altro) == 0)
                c_altro = true;
            if (strcmp(b->candidates[k], "main") == 0)
                c_main = true;
        }
        CHECK(b->candidate_count == 2 && c_altro && c_main,
              "%s: '%s' attesi i candidati '%s' e 'main', trovati %zu",
              etichetta, b->name, altro, b->candidate_count);
        CHECK(b->suggested_parent && !strcmp(b->suggested_parent, "main") &&
              b->suggestion_basis == SUGGESTION_ANCESTOR,
              "%s: '%s' deve suggerire il tronco comune", etichetta, b->name);
        CHECK(b->fork_pos < data->commit_count && hist.shared[b->fork_pos],
              "%s: tratto condiviso non marcato", etichetta);
    }
    check_suggestions_acyclic(&hist, etichetta);
    gg_check_trunk_ancestry(&hist, data, etichetta);
    check_mk3_scene(&hist, etichetta);
    /* Ripetere la prova anche dopo aver accettato i suggerimenti per
     * uno o entrambi i rami. Il padre configurato non risolve il bivio. */
    ParentOverride parents[] = {{xstrdup(p_name), "main"}, {xstrdup(c_name), "main"}};
    cfg.overrides = parents;
    for (size_t count = 1; count <= 2; ++count) {
        cfg.override_count = count;
        History configured;
        if (!history_build(&configured, data, &cfg, err, sizeof err)) {
            CHECK(false, "%s: history_build con override: %s", etichetta, err);
            break;
        }
        for (size_t j = 0; j < count; ++j) {
            size_t id = history_find_branch(&configured, parents[j].branch);
            CHECK(id < configured.branch_count &&
                  configured.branches[id].state == PARENT_CONFIGURED,
                  "%s: override ignorato", etichetta);
        }
        check_mk3_scene(&configured, etichetta);
        history_free(&configured);
    }
    free(parents[0].branch);
    free(parents[1].branch);
    cfg.overrides = NULL;
    cfg.override_count = 0;
    printf("%s: verificati '%s' e '%s' (fratelli, ambigui)\n", etichetta,
           nome_nato_prima, nome_nato_dopo);
    history_free(&hist);
    free(names);
    config_free(&cfg);
}

static void check_mk3_scene(const History *hist, const char *etichetta)
{
    const GitData *data = hist->data;
    for (int reuse = 0; reuse <= 1; ++reuse) {
        Layout lay;
        layout_build_mode(&lay, hist, reuse != 0);
        gg_check_layout(&lay, hist, etichetta);
        Render sc;
        render_build(&sc, data, hist, &lay, NULL);
        CHECK(sc.lane_count == 4 && lay.shared_lane_count == 1,
              "%s: attesi tronco, tratto comune e due rami", etichetta);
        size_t shared = 0, forks = 0, blocks = 0;
        for (size_t i = 0; i < sc.dot_count; ++i) {
            const RenderDot *dot = &sc.dots[i];
            if (!dot->shared) continue;
            ++shared;
            CHECK(!dot->anon && dot->lane == lay.shared_lane,
                  "%s: tratto comune scambiato per ramo cancellato", etichetta);
        }
        for (size_t i = 0; i < sc.line_count; ++i) {
            const RenderLine *line = &sc.lines[i];
            if (!hist->shared[line->to] || hist->shared[line->from]) continue;
            ++forks;
            CHECK(line->kind == RENDER_LINE_BRANCH && line->dashed,
                  "%s: un ramo sembra proseguire il tratto comune", etichetta);
        }
        for (size_t i = 0; i < sc.block_count; ++i) {
            const RenderBranchBlock *block = &sc.blocks[i];
            const BranchNode *b = &hist->branches[block->branch];
            if (b->is_long_lived) continue;
            ++blocks;
            CHECK(block->commit == b->tip_pos && !hist->shared[block->commit] &&
                  block->p.x == (double)lay.nodes[block->branch].lane,
                  "%s: blocco di %s fuori dal commit esclusivo", etichetta, b->name);
            bool *selected = xcalloc(data->commit_count, sizeof *selected);
            render_branch_selection(hist, block->branch, selected);
            for (size_t ci = 0; ci < data->commit_count; ++ci)
                CHECK(selected[ci] == (ci == b->tip_pos || hist->shared[ci]),
                      "%s: selezione di %s errata sul commit %zu", etichetta, b->name, ci);
            free(selected);
        }
        CHECK(shared == 2 && forks == 2 && blocks == 2,
              "%s: geometria del bivio incompleta (riuso=%d)", etichetta, reuse);
        render_free(&sc);
        layout_free(&lay);
    }
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    if (argc < 3) {
        fprintf(stderr, "uso: test_invariance <directory-di-lavoro> <percorso-repo>\n");
        return 2;
    }
    /* percorso di lavoro assoluto: il test cambia directory mentre esegue git,
     * e un percorso relativo non basterebbe a tornare indietro */
    char work[MAX_PATH];
    DWORD wn = GetFullPathNameA(argv[1], (DWORD)sizeof work, work, NULL);
    REQUIRE(wn > 0 && wn < sizeof work, "percorso di lavoro non assolutizzato");
    snprintf(g_work, sizeof g_work, "%s", work);
    const char *repo = argv[2];

    GitData base;
    char err[1024];
    REQUIRE(gitdata_load(&base, repo, err, sizeof err),
            "caricamento del repo di prova fallito: %s", err);

    int permutazioni = 0;
    /* gruppi con nidificazione o fratelli nel repository di prova */
    const char *g1[] = {"branch1", "branch2"};
    const char *g2[] = {"branch1", "sp"};
    const char *g3[] = {"oA", "oB", "oC"};
    const char *g4[] = {"amb1", "amb2", "ambbase"};
    const char *g5[] = {"feature/x", "rb", "rm"};
    check_group(&base, g1, 2, "fixture: branch1/branch2 (nidificazione)", &permutazioni);
    check_group(&base, g2, 2, "fixture: branch1/sp (nidificazione)", &permutazioni);
    check_group(&base, g3, 3, "fixture: oA/oB/oC (fratelli)", &permutazioni);
    check_group(&base, g4, 3, "fixture: amb1/amb2/ambbase (alias)", &permutazioni);
    check_group(&base, g5, 3, "fixture: feature-x/rb/rm (fratelli)", &permutazioni);
    gitdata_free(&base);

    /* i due casi di riproduzione, costruiti qui con date esplicite */
    back_to(g_work);
    char root[MAX_PATH];
    DWORD rn = GetTempPathA(sizeof root, root);
    REQUIRE(rn > 0 && rn < sizeof root, "percorso temporaneo non ottenibile");
    size_t rl = strlen(root);
    while (rl > 0 && (root[rl - 1] == '\\' || root[rl - 1] == '/'))
        root[--rl] = '\0';
    char path1[MAX_PATH], path2[MAX_PATH];
    snprintf(path1, sizeof path1, "%s\\gg_invarianza_nid", root);
    snprintf(path2, sizeof path2, "%s\\gg_invarianza_frat", root);
    REQUIRE(make_repo(path1, "nidificazione", false, err, sizeof err),
            "creazione del repository di nidificazione fallita: %s", err);
    REQUIRE(gitdata_load(&base, path1, err, sizeof err),
            "caricamento del repository di nidificazione fallito: %s", err);
    const char *r1[] = {"outer", "inner"};
    check_group(&base, r1, 2, "riproduzione: outer/inner (nidificazione)",
                &permutazioni);
    gitdata_free(&base);

    REQUIRE(make_repo(path2, "fratelli", false, err, sizeof err),
            "creazione del repository di fratelli fallita: %s", err);
    REQUIRE(gitdata_load(&base, path2, err, sizeof err),
            "caricamento del repository di fratelli fallito: %s", err);
    const char *r2[] = {"hub", "hub2", "zeta"};
    check_group(&base, r2, 3, "riproduzione: hub/hub2/zeta (fratelli)", &permutazioni);
    gitdata_free(&base);

    /* stesso caso con tutti i commit alla stessa ora: e' come nascono i
     * repository generati in blocco (fast-import), dove le date non distinguono
     * nulla e il modello deve restare uguale comunque */
    char path3[MAX_PATH];
    snprintf(path3, sizeof path3, "%s\\gg_invarianza_stessi", root);
    REQUIRE(make_repo(path3, "fratelli", true, err, sizeof err),
            "creazione del repository a orari uguali fallita: %s", err);
    REQUIRE(gitdata_load(&base, path3, err, sizeof err),
            "caricamento del repository a orari uguali fallito: %s", err);
    const char *r3[] = {"hub", "hub2", "zeta"};
    check_group(&base, r3, 3, "riproduzione: hub/hub2/zeta (orari uguali)",
                &permutazioni);
    gitdata_free(&base);
    SetEnvironmentVariableA("GIT_AUTHOR_DATE", NULL);
    SetEnvironmentVariableA("GIT_COMMITTER_DATE", NULL);
    back_to(g_work); /* prima di cancellare: la directory corrente non puo' rimanere li' */
    remove_tree(path1);
    remove_tree(path2);
    remove_tree(path3);

    /* i quattro casi di riproduzione mk3: modalita' A e B con i nomi in
     * entrambi gli ordini. Fratelli sempre ambigui e stesso tronco comune. */
    const struct {
        const char *p, *c;
        char mode;
        bool p_vecchio;
        const char *et;
    } casi_mk3[] = {
        {"feature/login", "bugfix/crash", 'A', true,
         "mk3: modalita' A, genitore feature/login"},
        {"bugfix/crash", "feature/login", 'A', true,
         "mk3: modalita' A, nomi invertiti"},
        {"feature/login", "bugfix/crash", 'B', false,
         "mk3: modalita' B, genitore feature/login"},
        {"bugfix/crash", "feature/login", 'B', false,
         "mk3: modalita' B, nomi invertiti"},
    };
    for (size_t m = 0; m < sizeof casi_mk3 / sizeof casi_mk3[0]; m++) {
        char path_mk[MAX_PATH];
        snprintf(path_mk, sizeof path_mk, "%s\\gg_invarianza_mk3%zu", root, m);
        REQUIRE(make_mk3(path_mk, casi_mk3[m].p, casi_mk3[m].c,
                         casi_mk3[m].mode, err, sizeof err),
                "creazione del repository %s fallita: %s", casi_mk3[m].et, err);
        REQUIRE(gitdata_load(&base, path_mk, err, sizeof err),
                "caricamento del repository %s fallito: %s", casi_mk3[m].et,
                err);
        check_mk3(&base, casi_mk3[m].p, casi_mk3[m].c, casi_mk3[m].p_vecchio,
                  casi_mk3[m].et);
        gitdata_free(&base);
        back_to(g_work);
        remove_tree(path_mk);
    }

    /* il caso dei due candidati che hanno integrato lo stesso branch con un
     * merge: la struttura non distingue e il modello non deve scegliere il
     * primo candidato per ordine dei riferimenti */
    char path_dm[MAX_PATH];
    snprintf(path_dm, sizeof path_dm, "%s\\gg_invarianza_dm", root);
    const char *b_nome = "b", *x_nome = "x", *y_nome = "y";
    REQUIRE(make_doppio_merge(path_dm, b_nome, x_nome, y_nome, err, sizeof err),
            "creazione del repository a due merge fallita: %s", err);
    REQUIRE(gitdata_load(&base, path_dm, err, sizeof err),
            "caricamento del repository a due merge fallito: %s", err);
    const char *g_dm[] = {"base", x_nome, y_nome, b_nome};
    check_doppio_merge(&base, g_dm, 4, b_nome, x_nome, y_nome,
                       "riproduzione: due candidati integrano 'b' (merge)");
    gitdata_free(&base);
    back_to(g_work);
    remove_tree(path_dm);

    printf("%d controlli superati, %d falliti (%d permutazioni confrontate)\n",
           g_pass, g_fail, permutazioni);
    return g_fail > 0 ? 1 : 0;
}
