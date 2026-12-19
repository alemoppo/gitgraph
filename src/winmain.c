/* Punto d'ingresso dell'eseguibile Windows (sottosistema grafico).
 * main() resta il programma; qui arrivano gli argomenti UTF-16, convertiti in
 * UTF-8 prima di chiamarlo. La modalita' headless scrive sui pipe ereditati. */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv);

#ifdef GG_PORTABLE
#include <fcntl.h>
#include <io.h>

int print_licenses(void)
{
    HRSRC res = FindResourceW(NULL, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
    if (!res)
        return 1;
    DWORD size = SizeofResource(NULL, res);
    HGLOBAL data = LoadResource(NULL, res);
    const char *text = data ? LockResource(data) : NULL;
    if (!text || !size)
        return 1;

    /* Una GUI lanciata da cmd non eredita automaticamente la console.
     * Conserva invece stdout se il chiamante ha impostato un file o pipe. */
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (!GetConsoleMode(out, &mode) && GetFileType(out) != FILE_TYPE_UNKNOWN) {
        _setmode(_fileno(stdout), _O_BINARY);
        return fwrite(text, 1, size, stdout) != size || fflush(stdout) != 0;
    }
    if (!GetConsoleMode(out, &mode)) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS))
            return 1;
        out = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    int count = MultiByteToWideChar(CP_UTF8, 0, text, (int)size, NULL, 0);
    if (!count)
        return 1;
    wchar_t *wide = malloc((size_t)count * sizeof *wide);
    if (!wide)
        return 1;
    int ok = MultiByteToWideChar(CP_UTF8, 0, text, (int)size, wide, count) == count;
    for (int pos = 0; ok && pos < count;) {
        DWORD written = 0;
        DWORD chunk = count - pos > 4096 ? 4096 : (DWORD)(count - pos);
        ok = WriteConsoleW(out, wide + pos, chunk, &written, NULL) && written;
        pos += (int)written;
    }
    free(wide);
    return !ok;
}
#endif

static char **arguments_utf8(int *out_count)
{
    int argc = 0;
    LPWSTR *wargs = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!wargs || argc < 0)
        return NULL;
    char **argv = calloc((size_t)argc + 1, sizeof *argv);
    if (!argv) {
        LocalFree(wargs);
        return NULL;
    }
    for (int i = 0; i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargs[i], -1,
                                    NULL, 0, NULL, NULL);
        if (n <= 0) {
            argv[i] = calloc(1, 1);
        } else {
            argv[i] = malloc((size_t)n);
            if (argv[i])
                WideCharToMultiByte(CP_UTF8, 0, wargs[i], -1, argv[i], n,
                                    NULL, NULL);
        }
        if (!argv[i]) {
            for (int j = 0; j < i; j++)
                free(argv[j]);
            free(argv);
            LocalFree(wargs);
            return NULL;
        }
    }
    LocalFree(wargs);
    *out_count = argc;
    return argv;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command,
                   int show)
{
    (void)instance;
    (void)previous;
    (void)command;
    (void)show;
    int argc = 0;
    char **argv = arguments_utf8(&argc);
    if (!argv)
        return 1;
    int rc = main(argc, argv);
    for (int i = 0; i < argc; i++)
        free(argv[i]);
    free(argv);
    return rc;
}
