/* gui_search.c - vedi gui_search.h */
#include "gui_search.h"

#include <string.h>
#include <time.h>
#include <stdio.h>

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

static bool parse_day(const char *s, int64_t *result)
{
    int y, m, d;
    if (strlen(s) != 10 || s[4] != '-' || s[7] != '-' ||
        sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3 || y < 1970 || y > 3000 ||
        m < 1 || m > 12 || d < 1 || d > 31)
        return false;
    struct tm day = {0};
    day.tm_year = y - 1900;
    day.tm_mon = m - 1;
    day.tm_mday = d;
    *result = _mkgmtime64(&day);
    char check[16];
    return *result >= 0 && strftime(check, sizeof check, "%Y-%m-%d", &day) &&
           !strcmp(check, s);
}

bool gui_query_parse(const char *text, GuiQuery *query)
{
    memset(query, 0, sizeof *query);
    query->since = INT64_MIN;
    query->until = INT64_MAX;
    bool any = false;
    const char *p = text;
    while (p && *p) {
        while (is_space(*p)) ++p;
        if (!*p) break;
        const char *fields[] = {"author:", "message:", "since:", "until:", "date:"};
        size_t field = 0;
        while (field < 5 && strncmp(p, fields[field], strlen(fields[field]))) ++field;
        if (field == 5) return false;
        p += strlen(fields[field]);
        bool quoted = *p == '"';
        if (quoted) ++p;
        char value[128];
        size_t len = 0;
        while (*p && (quoted ? *p != '"' : !is_space(*p))) {
            if (len + 1 == sizeof value) return false;
            if (quoted && *p == '\\' && (p[1] == '"' || p[1] == '\\')) ++p;
            value[len++] = *p++;
        }
        if (!len || (quoted && *p != '"')) return false;
        if (quoted) ++p;
        if (*p && !is_space(*p)) return false;
        value[len] = '\0';
        if (field < 2) {
            char *dest = field == 0 ? query->author : query->message;
            if (*dest) return false;
            memcpy(dest, value, len + 1);
        } else {
            int64_t day;
            if (!parse_day(value, &day)) return false;
            if (field != 3) {
                if (query->since != INT64_MIN) return false;
                query->since = day;
            }
            if (field != 2) {
                if (query->until != INT64_MAX) return false;
                query->until = day + 86399;
            }
        }
        any = true;
    }
    return any && query->since <= query->until;
}

bool gui_query_matches(const GuiQuery *q, const GitCommit *c)
{
    return c->date >= q->since && c->date <= q->until &&
           (!*q->author || contains_ci(c->author, q->author, strlen(q->author))) &&
           (!*q->message || contains_ci(c->message, q->message, strlen(q->message)));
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

size_t gui_search_first_line(const char *message, char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return 0;
    out[0] = '\0';
    if (!message)
        return 0;
    const char *p = message;
    while (*p == '\n' || *p == '\r')
        p++;
    size_t line_len = 0;
    while (p[line_len] && p[line_len] != '\n' && p[line_len] != '\r')
        line_len++;
    size_t max = out_size - 1;
    if (line_len <= max) {
        memcpy(out, p, line_len);
        out[line_len] = '\0';
        return line_len;
    }
    size_t keep = max;
    size_t ell = 0;
    if (max >= 3) {
        keep = max - 3;
        ell = 3;
    }
    if (keep < line_len) {
        while (keep > 0 && ((unsigned char)p[keep] & 0xC0) == 0x80)
            keep--;
    }
    memcpy(out, p, keep);
    if (ell) {
        memcpy(out + keep, "...", ell);
        keep += ell;
    }
    out[keep] = '\0';
    return keep;
}

GuiSearchWindow gui_search_window(size_t pos, size_t count, size_t max_rows)
{
    GuiSearchWindow w;
    w.first = 0;
    w.visible = 0;
    if (count == 0 || max_rows == 0)
        return w;
    if (max_rows > count)
        max_rows = count;
    if (pos >= count)
        pos = count - 1;
    size_t first = 0;
    if (pos >= max_rows)
        first = pos - max_rows + 1;
    if (first + max_rows > count)
        first = count - max_rows;
    w.first = first;
    w.visible = max_rows;
    return w;
}

int gui_search_row_hit(float my, float row_y0, float row_h, size_t visible)
{
    if (visible == 0 || row_h <= 0.0f || my < row_y0)
        return -1;
    float rel = my - row_y0;
    size_t row = (size_t)(rel / row_h);
    if (row >= visible)
        return -1;
    return (int)row;
}
