/* Configuration and helper tests for the C implementation.
 * Built with the same /Wall /WX flags as the product code. */
#include "config.h"

#include <strsafe.h>

#include <stdio.h>

static int g_failures;

static void check(BOOL condition, const char *label) {
    printf("  %s  %s\n", condition ? "ok  " : "FAIL", label);
    if (!condition) {
        g_failures++;
    }
}

static BOOL write_ini(const wchar_t *path, const wchar_t *text) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD  written = 0;
    DWORD  bytes;
    BOOL   ok;

    if (file == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    bytes = (DWORD)((wcslen(text) + 1) * sizeof(wchar_t));
    ok = WriteFile(file, text, bytes, &written, NULL) && written == bytes;
    (void)CloseHandle(file);
    return ok;
}

static void temp_path(wchar_t *out, const wchar_t *name) {
    wchar_t directory[MAX_PATH] = L"";
    DWORD   length = GetTempPathW(MAX_PATH, directory);

    if (length == 0 || length >= MAX_PATH) {
        directory[0] = L'\0';
    }
    (void)StringCchPrintfW(out, TINKY_PATH, L"%s%s", directory, name);
}

static void test_lists(void) {
    puts("list matching");
    check(list_has(L"a.exe,b.exe", L"b.exe"), "exact match in a list");
    check(list_has(L"Alpha.exe, Beta.exe", L"alpha.EXE"), "matching is case insensitive");
    check(list_has(L"Alpha.exe , Beta.exe", L"Beta.exe"), "spaces around an item are trimmed");
    check(list_has(L"solo.exe", L"solo.exe"), "single element list");
    check(!list_has(L"Code.exe", L"Code.exe.bak"), "a longer name does not match a prefix");
    check(!list_has(L"Code.exe", L"code"), "a shorter name does not match");
    check(!list_has(L"", L"anything.exe"), "empty list matches nothing");
    check(!list_has(L"a.exe", L""), "empty token matches nothing");
}

static void test_title_filters(void) {
    tinky_config cfg;

    puts("window title filters");
    check(list_contains(L"Notepad, Visual Studio Code", L"visual studio code"),
          "title matching is case insensitive");
    check(list_contains(L"  Notepad  ", L"Untitled - Notepad"),
          "title entries match substrings");
    check(!list_contains(L"", L"anything"), "an empty list matches no title");

    ZeroMemory(&cfg, sizeof(cfg));
    (void)StringCchCopyW(cfg.ignore_titles, TINKY_LIST, L"Vault, Password");
    (void)StringCchCopyW(cfg.only_titles, TINKY_LIST, L"Notepad, Code");
    check(title_allowed(&cfg, L"Untitled - Notepad"), "an allowed title is captured");
    check(!title_allowed(&cfg, L"Chrome"), "a title outside the allow list is skipped");
    check(!title_allowed(&cfg, L"Vault - Notepad"), "the deny list wins over the allow list");

    cfg.ignore_titles[0] = L'\0';
    cfg.only_titles[0] = L'\0';
    check(title_allowed(&cfg, L"anything"), "empty lists impose no title rule");
}

static void test_json(void) {
    wchar_t escaped[128];

    puts("JSON escaping");
    check(json_escape(escaped, ARRAYSIZE(escaped), L"a\"b\\c\n\x01"),
          "escaping fits in the buffer");
    check(wcscmp(escaped, L"a\\\"b\\\\c\\n\\u0001") == 0,
          "quotes, backslashes and control characters are escaped");
}

static void test_defaults(void) {
    tinky_config cfg;

    puts("defaults");
    config_load(&cfg, L"C:\\does-not-exist.ini", L"C:\\base");
    check(wcscmp(cfg.path, L"C:\\base\\winkey.log") == 0,
          "log path defaults below the install directory");
    check(cfg.max_kb == 1024, "rotation defaults to 1 MiB");
    check(cfg.flush_ms == 2000, "flush interval defaults to 2 s");
    check(cfg.restart_ms == 3000, "restart delay defaults to 3 s");
    check(list_has(cfg.ignore_processes, L"winkey.exe"),
          "the keylogger ignores itself by default");
    check(!list_has(cfg.ignore_processes, L"explorer.exe"),
          "other applications are logged by default");
    check(!cfg.json_output, "the human-readable format is the default");
    check(cfg.ignore_titles[0] == L'\0' && cfg.only_titles[0] == L'\0',
          "no title filter by default");
}

static void test_load(void) {
    wchar_t      ini[TINKY_PATH];
    tinky_config cfg;

    puts("loading tinky.ini");
    temp_path(ini, L"tinky_c_unit.ini");
    (void)DeleteFileW(ini);

    (void)WritePrivateProfileStringW(L"logging", L"max_size_kb", L"2048", ini);
    (void)WritePrivateProfileStringW(L"logging", L"flush_ms", L"750", ini);
    (void)WritePrivateProfileStringW(L"logging", L"path", L"C:\\logs\\custom.log", ini);
    (void)WritePrivateProfileStringW(L"filter", L"ignore_processes",
                                     L"Alpha.exe, Beta.exe", ini);
    (void)WritePrivateProfileStringW(L"filter", L"ignore_titles", L"Vault", ini);
    (void)WritePrivateProfileStringW(L"filter", L"only_titles", L"Notepad", ini);
    (void)WritePrivateProfileStringW(L"logging", L"format", L"json", ini);
    (void)WritePrivateProfileStringW(L"service", L"hot_update", L"0", ini);

    config_load(&cfg, ini, L"C:\\base");
    check(cfg.max_kb == 2048, "max_size_kb is parsed as a number");
    check(cfg.flush_ms == 750, "flush_ms is parsed as a number");
    check(wcscmp(cfg.path, L"C:\\logs\\custom.log") == 0, "log path override is honoured");
    check(!cfg.hot_update, "boolean 0 maps to FALSE");
    check(cfg.hot_update == FALSE, "hot update can be disabled");
    check(list_has(cfg.ignore_processes, L"beta.exe"), "loaded process filter works");
    check(cfg.json_output, "format=json enables JSON lines");
    check(list_contains(cfg.ignore_titles, L"Secret Vault"), "title deny list is loaded");
    check(list_contains(cfg.only_titles, L"Untitled - Notepad"), "title allow list is loaded");
    check(!title_allowed(&cfg, L"Chrome"), "loaded title allow list restricts capture");

    (void)DeleteFileW(ini);
}

static void test_empty_and_clamps(void) {
    wchar_t      ini[TINKY_PATH];
    tinky_config cfg;

    puts("empty values and clamping");
    temp_path(ini, L"tinky_c_empty.ini");
    check(write_ini(ini,
                    L"\xFEFF[logging]\r\nmax_size_kb=abc\r\nflush_ms=1\r\n"
                    L"[filter]\r\nignore_processes=\r\n"
                    L"[service]\r\nrestart_delay_ms=999999\r\n"),
          "crafted ini written");

    config_load(&cfg, ini, L"C:\\base");
    check(cfg.ignore_processes[0] == L'\0', "an explicit empty list clears the default");
    check(!list_has(cfg.ignore_processes, L"winkey.exe"), "cleared list ignores nothing");
    check(cfg.max_kb == 1024, "a non numeric value falls back to the default");
    check(cfg.flush_ms == 250, "flush_ms is clamped up to the minimum");
    check(cfg.restart_ms == 60000, "restart_delay_ms is clamped down to the maximum");

    (void)DeleteFileW(ini);
}

int wmain(void) {
    puts("Tinky Winky configuration tests (C)\n");

    test_lists();
    test_title_filters();
    test_json();
    test_defaults();
    test_load();
    test_empty_and_clamps();

    printf("\n%s (%d failure(s))\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}


