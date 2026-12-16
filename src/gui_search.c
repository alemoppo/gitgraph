/* gui_search.c - vedi gui_search.h */
#include "gui_search.h"

#include <string.h>

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static GuiSearchResult make_result(GuiSearchStatus status, GuiSearchKind kind)
{
    GuiSearchResult r;
    r.status = status;
    r.kind = kind;
    r.branch = GUI_SEARCH_NO_IDX;
    r.commit = GUI_SEARCH_NO_IDX;
    r.matches = 0;
    return r;
}

/* Ripulisce query dagli spazi ai bordi. Ritorna false se vuota o NULL. */
static bool trim_query(const char *query, const char **out, size_t *out_len)
{
    if (!query)
        return false;
    size_t len = strlen(query);
    size_t start = 0;
    while (start < len && is_space(query[start]))
        start++;
    while (len > start && is_space(query[len - 1]))
        len--;
    if (start == len)
        return false;
    *out = query + start;
    *out_len = len - start;
    return true;
}

static char ascii_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool contains_ci(const char *haystack, const char *needle, size_t nlen)
{
    if (!haystack || !needle || nlen == 0)
        return false;
    size_t hlen = strlen(haystack);
    if (nlen > hlen)
        return false;
    for (size_t i = 0; i + nlen <= hlen; i++) {
        size_t k = 0;
        while (k < nlen && ascii_lower(haystack[i + k]) == ascii_lower(needle[k]))
            k++;
        if (k == nlen)
            return true;
    }
    return false;
}

GuiSearchResult gui_search_resolve(const GitData *data, const History *hist,
                                   const char *query)
{
    GuiSearchResult r = make_result(GUI_SEARCH_EMPTY, GUI_SEARCH_NONE);
    const char *q = NULL;
    size_t len = 0;
    if (!trim_query(query, &q, &len))
        return r;

    if (hist) {
        for (size_t i = 0; i < hist->branch_count; i++) {
            const BranchNode *b = &hist->branches[i];
            if (!b->name || strlen(b->name) != len ||
                strncmp(b->name, q, len) != 0)
                continue;
            if (b->tip_pos == GUI_SEARCH_NO_IDX ||
                (data && b->tip_pos >= data->commit_count))
                continue;
            r = make_result(GUI_SEARCH_OK, GUI_SEARCH_BRANCH);
            r.branch = i;
            return r;
        }
    }

    if (data) {
        for (size_t i = 0; i < data->ref_count; i++) {
            const GitRef *ref = &data->refs[i];
            if (ref->kind != REF_TAG || !ref->name || !ref->target)
                continue;
            if (strlen(ref->name) != len || strncmp(ref->name, q, len) != 0)
                continue;
            size_t ci = gitdata_find_commit(data, ref->target);
            if (ci == GUI_SEARCH_NO_IDX)
                continue;
            r = make_result(GUI_SEARCH_OK, GUI_SEARCH_COMMIT);
            r.commit = ci;
            return r;
        }

        if (len < 4)
            return make_result(GUI_SEARCH_TOO_SHORT, GUI_SEARCH_NONE);
        size_t found = 0;
        size_t ci = GUI_SEARCH_NO_IDX;
        for (size_t i = 0; i < data->commit_count; i++) {
            const char *hash = data->commits[i].hash;
            if (hash && strncmp(hash, q, len) == 0) {
                if (found == 0)
                    ci = i;
                found++;
            }
        }
        if (found == 1) {
            r = make_result(GUI_SEARCH_OK, GUI_SEARCH_COMMIT);
            r.commit = ci;
            return r;
        }
        if (found > 1) {
            r = make_result(GUI_SEARCH_AMBIGUOUS, GUI_SEARCH_NONE);
            r.matches = found;
            return r;
        }
    }
    return make_result(GUI_SEARCH_NOT_FOUND, GUI_SEARCH_NONE);
}

bool gui_search_message_matches(const GitCommit *commit, const char *query)
{
    if (!commit)
        return false;
    const char *q = NULL;
    size_t len = 0;
    if (!trim_query(query, &q, &len) || len < GUI_SEARCH_MESSAGE_MIN)
        return false;
    return contains_ci(commit->message, q, len) ||
           contains_ci(commit->author, q, len);
}

size_t gui_search_message_collect(const GitData *data, const char *query,
                                  bool (*visible)(size_t commit, void *ctx),
                                  void *ctx, size_t *out, size_t cap)
{
    const char *q = NULL;
    size_t len = 0;
    if (!data || !trim_query(query, &q, &len) ||
        len < GUI_SEARCH_MESSAGE_MIN)
        return 0;
    size_t found = 0;
    for (size_t i = 0; i < data->commit_count; i++) {
        if (visible && !visible(i, ctx))
            continue;
        const GitCommit *c = &data->commits[i];
        if (!contains_ci(c->message, q, len) &&
            !contains_ci(c->author, q, len))
            continue;
        if (out && found < cap)
            out[found] = i;
        found++;
    }
    return found;
}

size_t gui_search_step_index(size_t current, size_t count, int dir)
{
    if (count == 0)
        return 0;
    current %= count;
    if (dir >= 0)
        return (current + 1) % count;
    return (current + count - 1) % count;
}
