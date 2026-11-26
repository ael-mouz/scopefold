/* Tinky Winky - configuration module (implementation). */
#include "config.h"

#include <strsafe.h>

/* ------------------------------------------------------------ ini reader -- */

/* GetPrivateProfileStringW returns zero for both "key absent" and "key present
 * but empty"; a sentinel default separates the two, which is what lets an empty
 * ignore_processes= clear the default list. */
/* Reads one ini value.
 * FALSE = key absent, TRUE = present (possibly empty).
 */
static BOOL ini_str(const wchar_t *ini, const wchar_t *section, const wchar_t *key,
                    wchar_t *out, DWORD cch) {
    DWORD copied;

    out[0] = L'\0';
    copied = GetPrivateProfileStringW(section, key, L"\x01", out, cch, ini);
    if (copied == 0) {
        return TRUE;                       /* present but empty */
    }
    if (wcscmp(out, L"\x01") == 0) {
        out[0] = L'\0';
        return FALSE;                      /* absent */
    }
    return TRUE;
}

/* Strict decimal parse: anything that is not a plain number keeps the default. */
/* Reads an ini value as a number.
 * Anything that is not a plain decimal keeps the fallback.
 */
static DWORD ini_num(const wchar_t *ini, const wchar_t *section, const wchar_t *key,
                     DWORD fallback) {
    wchar_t      buf[64];
    wchar_t     *end = NULL;
    unsigned long value;

    if (!ini_str(ini, section, key, buf, ARRAYSIZE(buf)) || buf[0] == L'\0') {
        return fallback;
    }
    value = wcstoul(buf, &end, 10);
    if (end == buf || end == NULL || *end != L'\0') {
        return fallback;
    }
    return (DWORD)value;
}

/* Constrains a value to [low, high]. */
static DWORD clamp_num(DWORD value, DWORD low, DWORD high) {
    return value < low ? low : (value > high ? high : value);
}

/* ------------------------------------------------------------- public API -- */

/* Yields the next trimmed, non-empty token of a comma separated list.
 * Returns the cursor to resume from, or NULL at the end. Scans in place. */
static const wchar_t *next_token(const wchar_t *cursor, const wchar_t **token,
                                 size_t *length) {
    while (*cursor != L'\0') {
        const wchar_t *comma = wcschr(cursor, L',');
        const wchar_t *stop = (comma != NULL) ? comma : cursor + wcslen(cursor);
        const wchar_t *first = cursor;
        const wchar_t *last = stop;

        while (first < last && (*first == L' ' || *first == L'\t')) {
            first++;
        }
        while (last > first && (last[-1] == L' ' || last[-1] == L'\t')) {
            last--;
        }
        if (first < last) {
            *token = first;
            *length = (size_t)(last - first);
            return (comma != NULL) ? comma + 1 : stop;
        }
        if (comma == NULL) {
            break;
        }
        cursor = comma + 1;
    }
    return NULL;
}

/* Case-insensitive whole-token membership test. */
BOOL list_has(const wchar_t *list, const wchar_t *item) {
    const size_t   item_len = (item != NULL) ? wcslen(item) : 0;
    const wchar_t *cursor = list;
    const wchar_t *token;
    size_t         length;

    if (list == NULL || item == NULL || item_len == 0) {
        return FALSE;
    }
    for (;;) {
        cursor = next_token(cursor, &token, &length);
        if (cursor == NULL) {
            return FALSE;
        }
        if (length == item_len && _wcsnicmp(token, item, length) == 0) {
            return TRUE;
        }
    }
}

/* Case-insensitive substring test, used by the window-title filters. */
BOOL list_contains(const wchar_t *list, const wchar_t *item) {
    const size_t   item_len = (item != NULL) ? wcslen(item) : 0;
    const wchar_t *cursor = list;
    const wchar_t *token;
    size_t         length, offset;

    if (list == NULL || item == NULL || item_len == 0) {
        return FALSE;
    }
    for (;;) {
        cursor = next_token(cursor, &token, &length);
        if (cursor == NULL) {
            return FALSE;
        }
        for (offset = 0; offset + length <= item_len; offset++) {
            if (_wcsnicmp(token, item + offset, length) == 0) {
                return TRUE;
            }
        }
    }
}

/* An allow list restricts capture to matching titles; a deny list always wins. */
BOOL title_allowed(const tinky_config *cfg, const wchar_t *title) {
    if (cfg == NULL) {
        return TRUE;
    }
    if (cfg->only_titles[0] != L'\0' && !list_contains(cfg->only_titles, title)) {
        return FALSE;
    }
    return !list_contains(cfg->ignore_titles, title);
}

/* Builds the configuration: defaults first, then the ini, then clamping.
 * A missing ini leaves the defaults, which is the documented behaviour.
 */
void config_load(tinky_config *cfg, const wchar_t *ini, const wchar_t *base) {
    wchar_t value[TINKY_LIST];
    wchar_t format[32];

    ZeroMemory(cfg, sizeof(*cfg));
    (void)path_join(cfg->path, TINKY_PATH, base, TINKY_LOG);
    cfg->max_kb            = TINKY_LOG_KIB_DEFAULT;
    cfg->flush_ms          = TINKY_FLUSH_DEFAULT;
    cfg->restart_ms        = TINKY_RESTART_DEFAULT;
    cfg->hot_update        = TRUE;
    cfg->capture_modifiers = TRUE;
    cfg->json_output       = FALSE;
    (void)StringCchCopyW(cfg->ignore_processes, TINKY_LIST, L"svc.exe,winkey.exe");

    if (!file_exists(ini)) {
        return;
    }
    if (ini_str(ini, L"logging", L"path", value, TINKY_PATH) && value[0] != L'\0') {
        (void)StringCchCopyW(cfg->path, TINKY_PATH, value);
    }
    cfg->max_kb = clamp_num(ini_num(ini, L"logging", L"max_size_kb", cfg->max_kb),
                            0, TINKY_LOG_KIB_MAX);
    cfg->flush_ms = clamp_num(ini_num(ini, L"logging", L"flush_ms", cfg->flush_ms),
                              TINKY_FLUSH_MIN, TINKY_FLUSH_MAX);
    cfg->restart_ms = clamp_num(ini_num(ini, L"service", L"restart_delay_ms", cfg->restart_ms),
                                TINKY_RESTART_MIN, TINKY_RESTART_MAX);
    if (ini_str(ini, L"filter", L"ignore_processes", value, TINKY_LIST)) {
        (void)StringCchCopyW(cfg->ignore_processes, TINKY_LIST, value);   /* empty clears */
    }
    if (ini_str(ini, L"filter", L"ignore_users", value, TINKY_LIST)) {
        (void)StringCchCopyW(cfg->ignore_users, TINKY_LIST, value);
    }
    if (ini_str(ini, L"filter", L"ignore_titles", value, TINKY_LIST)) {
        (void)StringCchCopyW(cfg->ignore_titles, TINKY_LIST, value);
    }
    if (ini_str(ini, L"filter", L"only_titles", value, TINKY_LIST)) {
        (void)StringCchCopyW(cfg->only_titles, TINKY_LIST, value);
    }
    if (ini_str(ini, L"logging", L"format", format, ARRAYSIZE(format))) {
        cfg->json_output = _wcsicmp(format, L"json") == 0;
    }
    cfg->hot_update        = ini_num(ini, L"service", L"hot_update", 1) != 0;
    cfg->capture_modifiers = ini_num(ini, L"keys", L"capture_modifiers", 1) != 0;
}
