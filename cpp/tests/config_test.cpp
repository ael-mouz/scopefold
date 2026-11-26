// Configuration and logging tests for the C++ implementation.
// Built with the same /Wall /WX flags as the product code.
#include "config.hpp"
#include "tinky.hpp"

#include <cstdio>

namespace {

using namespace tinky;

int g_failures = 0;

void check(bool condition, const char* label) {
    std::printf("  %s  %s\n", condition ? "ok  " : "FAIL", label);
    if (!condition) {
        ++g_failures;
    }
}

std::wstring temp_path(const wchar_t* name) {
    wchar_t directory[MAX_PATH] = {};
    (void)::GetTempPathW(static_cast<DWORD>(std::size(directory)), directory);
    std::wstring path(directory);
    path += name;
    return path;
}

bool write_ini(const std::wstring& path, const std::wstring& text) {
    handle file(::CreateFileW(path.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr));
    DWORD      written = 0;
    const DWORD bytes = static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t));
    const BOOL  ok = ::WriteFile(file.get(), text.c_str(), bytes, &written, nullptr);
    return ok != FALSE && written == bytes;
}

void test_lists() {
    std::printf("list matching\n");

    config cfg;
    cfg.ignore_processes = { L"a.exe", L"b.exe" };
    check(cfg.ignores_process(L"b.exe"), "exact match in a list");
    check(cfg.ignores_process(L"B.EXE"), "matching is case insensitive");
    cfg.ignore_processes = { L"Code.exe" };
    check(!cfg.ignores_process(L"Code.exe.bak"), "a longer name does not match a prefix");
    check(!cfg.ignores_process(L"code"), "a shorter name does not match");
    cfg.ignore_processes.clear();
    check(!cfg.ignores_process(L"anything.exe"), "empty list matches nothing");
}

void test_title_filters() {
    std::printf("window title filters\n");

    const config cfg = [] {
        config value;
        value.ignore_titles = { L"Vault", L"Password" };
        value.only_titles = { L"Notepad", L"Code" };
        return value;
    }();
    check(cfg.title_allowed(L"Untitled - Notepad"), "an allowed title is captured");
    check(!cfg.title_allowed(L"Chrome"), "a title outside the allow list is skipped");
    check(!cfg.title_allowed(L"Vault - Notepad"), "the deny list wins over the allow list");

    const config unrestricted;
    check(unrestricted.title_allowed(L"anything"), "empty lists impose no title rule");
}

void test_json() {
    std::printf("JSON escaping\n");
    check(text::json_escape(L"a\"b\\c\n\x01") == L"a\\\"b\\\\c\\n\\u0001",
          "quotes, backslashes and control characters are escaped");
    check(text::json_timestamp(SYSTEMTIME{ 2026, 11, 0, 26, 13, 8, 5, 0 }) ==
              L"2026-11-26T13:08:05",
          "timestamps use a locale-independent format");
}

void test_defaults() {
    std::printf("defaults\n");

    const config cfg = config::defaults(L"C:\\base");
    check(cfg.log_path == L"C:\\base\\winkey.log",
          "log path defaults below the install directory");
    check(cfg.max_size_kb == 1024u, "rotation defaults to 1 MiB");
    check(cfg.flush_ms == 2000u, "flush interval defaults to 2 s");
    check(cfg.restart_delay_ms == 3000u, "restart delay defaults to 3 s");
    check(cfg.ignores_process(L"winkey.exe"), "the keylogger ignores itself by default");
    check(!cfg.ignores_process(L"explorer.exe"), "other applications are logged by default");
    check(!cfg.json_output, "the human-readable format is the default");
    check(cfg.ignore_titles.empty() && cfg.only_titles.empty(), "no title filter by default");
}

void test_load() {
    std::printf("loading tinky.ini\n");

    const std::wstring ini = temp_path(L"tinky_cpp_unit.ini");
    (void)::DeleteFileW(ini.c_str());
    check(config::load(ini).max_size_kb == 1024u, "a missing ini falls back to defaults");

    (void)::WritePrivateProfileStringW(L"logging", L"max_size_kb", L"2048", ini.c_str());
    (void)::WritePrivateProfileStringW(L"logging", L"flush_ms", L"750", ini.c_str());
    (void)::WritePrivateProfileStringW(L"logging", L"path", L"C:\\logs\\custom.log", ini.c_str());
    (void)::WritePrivateProfileStringW(L"filter", L"ignore_processes",
                                       L"Alpha.exe , Beta.exe", ini.c_str());
    (void)::WritePrivateProfileStringW(L"filter", L"ignore_titles", L"Vault", ini.c_str());
    (void)::WritePrivateProfileStringW(L"filter", L"only_titles", L"Notepad", ini.c_str());
    (void)::WritePrivateProfileStringW(L"logging", L"format", L"json", ini.c_str());
    (void)::WritePrivateProfileStringW(L"service", L"hot_update", L"0", ini.c_str());

    const config cfg = config::load(ini);
    check(cfg.max_size_kb == 2048u, "max_size_kb is parsed as a number");
    check(cfg.flush_ms == 750u, "flush_ms is parsed as a number");
    check(cfg.log_path == L"C:\\logs\\custom.log", "log path override is honoured");
    check(!cfg.hot_update, "boolean 0 maps to false");
    check(cfg.ignores_process(L"beta.exe"), "loaded process filter works");
    check(cfg.ignores_process(L"alpha.exe"), "loaded list is trimmed and split");
    check(cfg.json_output, "format=json enables JSON lines");
    check(cfg.title_allowed(L"Untitled - Notepad"), "loaded allow list matches a title");
    check(!cfg.title_allowed(L"Chrome"), "loaded allow list restricts capture");
    check(!cfg.title_allowed(L"Secret Vault"), "loaded deny list wins");

    (void)::DeleteFileW(ini.c_str());
}

void test_empty_and_clamps() {
    std::printf("empty values and clamping\n");

    const std::wstring ini = temp_path(L"tinky_cpp_empty.ini");
    check(write_ini(ini, L"\xFEFF[logging]\r\nmax_size_kb=abc\r\nflush_ms=1\r\n"
                          L"[filter]\r\nignore_processes=\r\n"
                          L"[service]\r\nrestart_delay_ms=999999\r\n"),
          "crafted ini written");

    const config cfg = config::load(ini);
    check(cfg.ignore_processes.empty(), "an explicit empty list clears the default");
    check(!cfg.ignores_process(L"winkey.exe"), "cleared list ignores nothing");
    check(cfg.max_size_kb == 1024u, "a non numeric value falls back to the default");
    check(cfg.flush_ms == 250u, "flush_ms is clamped up to the minimum");
    check(cfg.restart_delay_ms == 60000u, "restart_delay_ms is clamped down to the maximum");

    (void)::DeleteFileW(ini.c_str());
}

void test_log() {
    std::printf("log file\n");

    const std::wstring path = temp_path(L"tinky_cpp_rotate.log");
    const std::wstring archive = path + L".1";
    (void)::DeleteFileW(path.c_str());
    (void)::DeleteFileW(archive.c_str());
    (void)::DeleteFileW((path + L".2").c_str());
    (void)::DeleteFileW((path + L".3").c_str());

    const log_file log(path, 1u);
    log.append(L"hello\n");
    check(paths::exists(path), "append creates the log file");
    log.append(std::wstring(2000, L'x'));
    log.rotate_if_needed();
    check(paths::exists(archive), "an oversized log is rotated to .1");

    log.append(std::wstring(2000, L'x'));
    log.rotate_if_needed();
    check(paths::exists(path + L".2"), "a second rotation advances .1 to .2");
    log.append(std::wstring(2000, L'x'));
    log.rotate_if_needed();
    check(paths::exists(path + L".3"), "a third rotation advances archives to .3");

    (void)::DeleteFileW(path.c_str());
    (void)::DeleteFileW(archive.c_str());
    (void)::DeleteFileW((path + L".2").c_str());
    (void)::DeleteFileW((path + L".3").c_str());
    const log_file unlimited(path, 0u);
    unlimited.append(std::wstring(2000, L'x'));
    unlimited.rotate_if_needed();
    check(!paths::exists(archive), "max_size_kb=0 disables rotation");

    (void)::DeleteFileW(path.c_str());
    (void)::DeleteFileW(archive.c_str());
}

}  // namespace

int wmain() {
    std::printf("Tinky Winky tests (C++)\n\n");

    test_lists();
    test_title_filters();
    test_json();
    test_defaults();
    test_load();
    test_empty_and_clamps();
    test_log();

    std::printf("\n%s (%d failure(s))\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}

