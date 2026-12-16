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

GuiSearchResult gui_search_resolve(const GitData *data, const History *hist,
                                   const char *query)
{
    GuiSearchResult r = make_result(GUI_SEARCH_EMPTY, GUI_SEARCH_NONE);
    if (!query)
        return r;
    size_t len = strlen(query);
    size_t start = 0;
    while (start < len && is_space(query[start]))
        start++;
    while (len > start && is_space(query[len - 1]))
        len--;
    if (start == len)
        return r;
    const char *q = query + start;
    len -= start;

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
