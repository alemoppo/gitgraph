#include "repo_tools.h"
#include <string.h>

static bool capture(const char *const *args, StrBuf *out, size_t limit)
{
    char err[512] = "";
    StrBuf errors;
    sb_init(&errors);
    sb_clear(out);
    int code;
    bool ran = gitdata_capture_preview(args, out, &errors, &code, err, sizeof err, limit);
    bool ok = ran && !code;
    if (!ok) {
        sb_clear(out);
        sb_append(out, !ran ? err : errors.len ? errors.data : "Comando Git fallito");
    }
    sb_free(&errors);
    return ok;
}

bool repo_status(const char *repo, StrBuf *records)
{
    /* Un solo percorso per record, anche per i rename (D + A). */
    const char *args[] = {"git", "--no-optional-locks", "-C", repo, "status",
                          "--porcelain=v1", "--no-renames", "-z", "-uall", NULL};
    return capture(args, records, SIZE_MAX);
}

bool repo_diff(const char *repo, const char *path, bool staged, StrBuf *patch)
{
    const char *args[13] = {"git", "--literal-pathspecs", "-C", repo, "diff",
                          "--no-color", "--no-ext-diff", "--no-textconv", "--no-renames",
                          NULL};
    size_t i = 9;
    if (staged) args[i++] = "--cached";
    args[i++] = "--";
    args[i++] = path;
    return capture(args, patch, 512 * 1024);
}

bool repo_history(const char *repo, const char *path, StrBuf *hashes)
{
    const char *args[] = {"git", "--literal-pathspecs", "-C", repo, "log",
                          "--follow", "--no-show-signature", "--format=%H", "-z",
                          "HEAD", "--", path, NULL};
    return capture(args, hashes, SIZE_MAX);
}

bool repo_tag_create(const GitData *data, size_t commit, const char *name,
                     const char *message, StrBuf *result)
{
    sb_clear(result);
    if (!name || !*name || *name == '-' || commit >= data->commit_count) {
        sb_append(result, "Nome tag o commit non valido.");
        return false;
    }
    const char *args[14] = {"git", "-C", data->repo_path, "tag", "--no-sign"};
    size_t i = 5;
    if (message && *message) {
        args[i++] = "-a";
        args[i++] = "-m";
        args[i++] = message;
    }
    args[i++] = "--";
    args[i++] = name;
    args[i++] = data->commits[commit].hash;
    return capture(args, result, SIZE_MAX);
}

bool repo_tag_delete(const GitData *data, size_t ref, StrBuf *result)
{
    sb_clear(result);
    if (ref >= data->ref_count || data->refs[ref].kind != REF_TAG ||
        !data->refs[ref].tag_object) {
        sb_append(result, "Tag non valido.");
        return false;
    }
    const GitRef *tag = &data->refs[ref];
    /* Nessuna cancellazione se un altro client ha spostato il tag. */
    const char *args[] = {"git", "-C", data->repo_path, "update-ref", "--no-deref",
                          "-d", tag->full_name, tag->tag_object, NULL};
    return capture(args, result, SIZE_MAX);
}
