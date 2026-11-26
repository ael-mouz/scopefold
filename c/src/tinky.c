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

/* Escapes `chars` wide characters as the contents of a JSON string (no quotes).
 * The longest encoding is \uXXXX, six characters, hence the caller's buffer. */
static BOOL escape_into(wchar_t *out, size_t cch, const wchar_t *text, size_t chars) {
    size_t used = 0;
    size_t i;

    if (out == NULL || text == NULL || cch == 0) {
        return FALSE;
    }
    out[0] = L'\0';
    for (i = 0; i < chars; i++) {
        const wchar_t ch = text[i];
        wchar_t       encoded[8];
        size_t        length = 0;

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
        encoded[length] = L'\0';
        if (used + length + 1 > cch) {
            return FALSE;
        }
        memcpy(out + used, encoded, length * sizeof(wchar_t));
        used += length;
    }
    out[used] = L'\0';
    return TRUE;
}

/* Escapes a whole string, for callers with a small known-size value. */
BOOL json_escape(wchar_t *out, size_t cch, const wchar_t *text) {
    if (text == NULL) {
        text = L"";
    }
    return escape_into(out, cch, text, wcslen(text));
}

/* Writes a quoted JSON string in chunks, including the surrounding quotes. */
BOOL append_json_string(const wchar_t *path, const wchar_t *text) {
    enum { CHUNK = 128, CAPACITY = CHUNK * 6 + 1 };
    wchar_t chunk[CAPACITY];
    size_t  length, offset = 0;
    BOOL    ok;

    if (text == NULL) {
        text = L"";
    }
    ok = append_text(path, L"\"");
    length = wcslen(text);
    while (ok && offset < length) {
        const size_t take = (length - offset < CHUNK) ? length - offset : CHUNK;

        ok = escape_into(chunk, ARRAYSIZE(chunk), text + offset, take);
        if (!ok) {
            break;
        }
        ok = append_text(path, chunk);
        offset += take;
    }
    if (!ok) {
        return FALSE;
    }
    return append_text(path, L"\"");
}

/* Locale-independent ISO 8601 timestamp: JSON needs a stable date format. */
void json_timestamp(wchar_t *out, size_t cch, const SYSTEMTIME *when) {
    (void)StringCchPrintfW(out, cch, L"%04u-%02u-%02uT%02u:%02u:%02u",
                           (unsigned)when->wYear, (unsigned)when->wMonth,
                           (unsigned)when->wDay, (unsigned)when->wHour,
                           (unsigned)when->wMinute, (unsigned)when->wSecond);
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
