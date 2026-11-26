/* Tinky Winky - foundation module (implementation). */
#include "tinky.h"

#include <pathcch.h>
#include <shlobj.h>
#include <strsafe.h>

#include <string.h>

#pragma comment(lib, "pathcch.lib")
#pragma comment(lib, "shell32.lib")

/* ---------------------------------------------------------------- paths -- */

/* TRUE when the path names an existing file or directory. */
BOOL file_exists(const wchar_t *path) {
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

/* SHCreateDirectoryExW creates intermediates and reports "already exists" as a
 * success, so the manual component-by-component loop is unnecessary. */
/* Creates a directory and any missing parents.
 * An existing directory counts as success.
 */
BOOL make_dir(const wchar_t *dir) {
    const int rc = SHCreateDirectoryExW(NULL, dir, NULL);

    return (rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS) ? TRUE : file_exists(dir);
}

/* Creates the directory that contains a file. */
BOOL make_parent(const wchar_t *file) {
    wchar_t tmp[TINKY_PATH];

    if (FAILED(StringCchCopyW(tmp, TINKY_PATH, file)) ||
        FAILED(PathCchRemoveFileSpec(tmp, TINKY_PATH))) {
        return FALSE;
    }
    return tmp[0] == L'\0' ? TRUE : make_dir(tmp);
}

/* Writes the directory of an executable image into `out`. */
BOOL module_dir(HMODULE module, wchar_t *out, DWORD cch) {
    const DWORD len = GetModuleFileNameW(module, out, cch);

    if (len == 0 || len >= cch) {
        return FALSE;
    }
    return SUCCEEDED(PathCchRemoveFileSpec(out, cch));
}

/* Joins a directory and a name into `out`, normalising separators. */
BOOL path_join(wchar_t *out, size_t cch, const wchar_t *dir, const wchar_t *name) {
    return SUCCEEDED(PathCchCombineEx(out, cch, dir, name, PATHCCH_ALLOW_LONG_PATHS));
}

/* --------------------------------------------------------------- output -- */

/* Appends text to a file as UTF-8, creating the file when missing.
 * Called from the keylogger timer, never from the hook itself.
 */
BOOL append_text(const wchar_t *path, const wchar_t *text) {
    HANDLE file;
    char  *utf8;
    int    need;
    DWORD  written = 0;
    BOOL   ok;

    need = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    if (need <= 1) {
        return TRUE;
    }
    utf8 = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)need);
    if (utf8 == NULL) {
        return FALSE;
    }
    (void)WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, need, NULL, NULL);

    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ok = file != INVALID_HANDLE_VALUE &&
         WriteFile(file, utf8, (DWORD)(need - 1), &written, NULL) != FALSE;
    if (file != INVALID_HANDLE_VALUE) {
        if (ok) {
            (void)FlushFileBuffers(file);
        }
        (void)CloseHandle(file);
    }
    (void)HeapFree(GetProcessHeap(), 0, utf8);
    return ok;
}

/* Appends `length` characters and NUL-terminates; FALSE when it would overflow. */
static BOOL put_text(wchar_t *out, size_t cch, size_t *used,
                     const wchar_t *text, size_t length) {
    if (*used + length + 1 > cch) {
        return FALSE;
    }
    if (length > 0) {
        memcpy(out + *used, text, length * sizeof(wchar_t));
    }
    *used += length;
    out[*used] = L'\0';
    return TRUE;
}

/* Appends one escaped character to out[used]. The longest encoding is \uXXXX. */
static BOOL escape_append(wchar_t *out, size_t cch, size_t *used, wchar_t ch) {
    wchar_t encoded[8];
    size_t  length = 0;

    switch (ch) {
    case L'"':  encoded[length++] = L'\\'; encoded[length++] = L'"';  break;
    case L'\\': encoded[length++] = L'\\'; encoded[length++] = L'\\'; break;
    case L'\b': encoded[length++] = L'\\'; encoded[length++] = L'b';  break;
    case L'\f': encoded[length++] = L'\\'; encoded[length++] = L'f';  break;
    case L'\n': encoded[length++] = L'\\'; encoded[length++] = L'n';  break;
    case L'\r': encoded[length++] = L'\\'; encoded[length++] = L'r';  break;
    case L'\t': encoded[length++] = L'\\'; encoded[length++] = L't';  break;
    default:
        if (ch < 0x20) {
            if (FAILED(StringCchPrintfW(encoded, ARRAYSIZE(encoded),
                                        L"\\u%04x", (unsigned)ch))) {
                return FALSE;
            }
            length = wcslen(encoded);
        } else {
            encoded[length++] = ch;
        }
        break;
    }
    return put_text(out, cch, used, encoded, length);
}

/* Appends `text` escaped as JSON string contents, without the quotes. */
static BOOL put_escaped(wchar_t *out, size_t cch, size_t *used,
                        const wchar_t *text) {
    for (; text != NULL && *text != L'\0'; text++) {
        if (!escape_append(out, cch, used, *text)) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Escapes `text` as JSON string contents, without the surrounding quotes. */
BOOL json_escape(wchar_t *out, size_t cch, const wchar_t *text) {
    size_t used = 0;

    if (out == NULL || cch == 0) {
        return FALSE;
    }
    out[0] = L'\0';
    return put_escaped(out, cch, &used, text);
}

/* Locale-independent ISO 8601 timestamp: JSON needs a stable date format. */
void json_timestamp(wchar_t *out, size_t cch, const SYSTEMTIME *when) {
    (void)StringCchPrintfW(out, cch, L"%04u-%02u-%02uT%02u:%02u:%02u",
                           (unsigned)when->wYear, (unsigned)when->wMonth,
                           (unsigned)when->wDay, (unsigned)when->wHour,
                           (unsigned)when->wMinute, (unsigned)when->wSecond);
}

/* Appends one JSON object line, built directly in a single heap block. */
BOOL append_json_record(const wchar_t *path, const SYSTEMTIME *when,
                        const wchar_t *type, const wchar_t *title,
                        const wchar_t *process, DWORD pid, const wchar_t *text) {
    const size_t tlen = (title != NULL) ? wcslen(title) : 0;
    const size_t plen = (process != NULL) ? wcslen(process) : 0;
    const size_t xlen = (text != NULL) ? wcslen(text) : 0;
    const size_t cap = 6 * (tlen + plen + xlen) + 256;
    wchar_t     *line;
    wchar_t      stamp[32], number[16];
    size_t       used = 0;
    BOOL         ok;

    if (path == NULL || when == NULL || type == NULL) {
        return FALSE;
    }
    line = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, cap * sizeof(wchar_t));
    if (line == NULL) {
        return FALSE;
    }
    json_timestamp(stamp, ARRAYSIZE(stamp), when);
    (void)StringCchPrintfW(number, ARRAYSIZE(number), L"%lu", (unsigned long)pid);

    ok = put_text(line, cap, &used, L"{\"ts\":\"", 7) &&
         put_text(line, cap, &used, stamp, wcslen(stamp)) &&
         put_text(line, cap, &used, L"\",\"type\":\"", 10) &&
         put_text(line, cap, &used, type, wcslen(type)) &&
         put_text(line, cap, &used, L"\",\"title\":\"", 11) &&
         put_escaped(line, cap, &used, title) &&
         put_text(line, cap, &used, L"\",\"process\":\"", 13) &&
         put_text(line, cap, &used, process, plen) &&
         put_text(line, cap, &used, L"\",\"pid\":", 8) &&
         put_text(line, cap, &used, number, wcslen(number)) &&
         put_text(line, cap, &used, L",\"text\":\"", 9) &&
         put_escaped(line, cap, &used, text) &&
         put_text(line, cap, &used, L"\"}\r\n", 4);
    if (ok) {
        ok = append_text(path, line);
    }
    (void)HeapFree(GetProcessHeap(), 0, line);
    return ok;
}

/* A redirected stdout is not a console, so WriteConsoleW fails and the text is
 * written as UTF-8 instead. This is what keeps `svc.exe status > file` readable. */
/* Console output when attached to a console, UTF-8 bytes when redirected.
 * This is what keeps `svc.exe status > file` readable.
 */
static void console_write(HANDLE stream, const wchar_t *text) {
    DWORD written = 0;
    char *utf8;
    int   need;

    if (WriteConsoleW(stream, text, (DWORD)wcslen(text), &written, NULL)) {
        return;
    }
    need = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    if (need <= 1) {
        return;
    }
    utf8 = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)need);
    if (utf8 == NULL) {
        return;
    }
    (void)WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, need, NULL, NULL);
    (void)WriteFile(stream, utf8, (DWORD)(need - 1), &written, NULL);
    (void)HeapFree(GetProcessHeap(), 0, utf8);
}

/* Formats a va_list into a stack buffer and writes it out. */
static void console_vwrite(HANDLE stream, const wchar_t *fmt, va_list args) {
    wchar_t line[TINKY_PATH * 4];

    (void)StringCchVPrintfW(line, ARRAYSIZE(line), fmt, args);
    console_write(stream, line);
}

/* printf-style output on stdout. */
void console_out(const wchar_t *fmt, ...) {
    va_list args;

    va_start(args, fmt);
    console_vwrite(GetStdHandle(STD_OUTPUT_HANDLE), fmt, args);
    va_end(args);
}

/* printf-style output on stderr. */
void console_err(const wchar_t *fmt, ...) {
    va_list args;

    va_start(args, fmt);
    console_vwrite(GetStdHandle(STD_ERROR_HANDLE), fmt, args);
    va_end(args);
}

/* Appends a timestamped line to the service log and to the debugger. */
void trace(const wchar_t *path, const wchar_t *fmt, ...) {
    wchar_t    message[900];
    wchar_t    line[1024];
    wchar_t    stamp[64];
    SYSTEMTIME now;
    va_list    args;

    if (path == NULL || path[0] == L'\0') {
        return;
    }
    va_start(args, fmt);
    (void)StringCchVPrintfW(message, ARRAYSIZE(message), fmt, args);
    va_end(args);

    GetLocalTime(&now);
    (void)StringCchPrintfW(stamp, ARRAYSIZE(stamp), L"%04u-%02u-%02u %02u:%02u:%02u",
                           (unsigned)now.wYear, (unsigned)now.wMonth, (unsigned)now.wDay,
                           (unsigned)now.wHour, (unsigned)now.wMinute, (unsigned)now.wSecond);
    (void)StringCchPrintfW(line, ARRAYSIZE(line), L"[%s] %s\r\n", stamp, message);

    (void)append_text(path, line);
    OutputDebugStringW(line);
}
