#ifndef GG_REPO_TOOLS_H
#define GG_REPO_TOOLS_H
#include "gitdata.h"

/* Buffer inizializzati dal chiamante. In caso di errore contengono il messaggio. */
bool repo_status(const char *repo, StrBuf *records);
bool repo_diff(const char *repo, const char *path, bool staged, StrBuf *patch);
bool repo_history(const char *repo, const char *path, StrBuf *hashes);
bool repo_tag_create(const GitData *data, size_t commit, const char *name,
                     const char *message, StrBuf *result);
bool repo_tag_delete(const GitData *data, size_t ref, StrBuf *result);
#endif
