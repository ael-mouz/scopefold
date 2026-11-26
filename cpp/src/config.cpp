// Tinky Winky - configuration module (implementation).
//
// Contents:
//   profile_string    one ini value; nullopt = absent, value = present (maybe empty)
//   trim              whitespace strip
//   profile_number    strict decimal or fallback
//   split_list        comma separated -> vector, items trimmed
//   iequals/contains  case-insensitive filter lookup
//   contains_substring  case-insensitive substring lookup for window titles
//   clamp_number      range clamp, with the ranges declared just above
//   config::defaults / load / ignores_* / title_allowed
#include "config.hpp"

#include "tinky.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>

namespace tinky {
namespace {

// GetPrivateProfileStringW returns zero for both "key absent" and "key present
// but empty"; a sentinel default separates the two, which is what lets an empty
// ignore_processes= clear the default list.
std::optional<std::wstring> profile_string(const std::wstring& file,
                                           const wchar_t* section,
                                           const wchar_t* key) {
    std::wstring buffer(256, L'\0');
    for (;;) {
        const DWORD capacity = static_cast<DWORD>(buffer.size());
        const DWORD copied = ::GetPrivateProfileStringW(section, key, L"\x01",
                                                        buffer.data(), capacity, file.c_str());
        if (copied == 0) {
            return std::wstring{};          // present, but empty
        }
        if (copied >= capacity - 1) {
            buffer.resize(buffer.size() * 2);
            continue;
        }
        buffer.resize(copied);
        if (buffer == L"\x01") {
            return std::nullopt;            // absent
        }
        return buffer;
    }
}

std::wstring trim(std::wstring text) {
    const auto space = [](wchar_t ch) {
        return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
    };
    text.erase(text.begin(), std::find_if_not(text.begin(), text.end(), space));
    text.erase(std::find_if_not(text.rbegin(), text.rend(), space).base(), text.end());
    return text;
}

DWORD profile_number(const std::wstring& file, const wchar_t* section,
                     const wchar_t* key, DWORD fallback) {
    const auto raw = profile_string(file, section, key);
    if (!raw.has_value()) {
        return fallback;
    }
    const std::wstring value = trim(*raw);
    if (value.empty()) {
        return fallback;
    }
    wchar_t*            end = nullptr;
    const unsigned long parsed = std::wcstoul(value.c_str(), &end, 10);
    if (end == value.c_str() || end == nullptr || *end != L'\0') {
        return fallback;
    }
    return static_cast<DWORD>(parsed);
}

std::vector<std::wstring> split_list(std::wstring_view list) {
    std::vector<std::wstring> items;
    std::size_t               start = 0;
    for (;;) {
        const auto comma = list.find(L',', start);
        std::wstring item = trim(std::wstring((comma == std::wstring_view::npos)
                                                  ? list.substr(start)
                                                  : list.substr(start, comma - start)));
        if (!item.empty()) {
            items.push_back(std::move(item));
        }
        if (comma == std::wstring_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return items;
}

bool iequals(std::wstring_view left, std::wstring_view right) {
    return ::CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
                                  right.data(), static_cast<int>(right.size()),
                                  TRUE) == CSTR_EQUAL;
}

bool contains(const std::vector<std::wstring>& items, std::wstring_view name) {
    return std::any_of(items.begin(), items.end(),
                       [name](const std::wstring& item) { return iequals(item, name); });
}

bool contains_substring(const std::vector<std::wstring>& items, std::wstring_view value) {
    return std::any_of(items.begin(), items.end(), [value](const std::wstring& item) {
        if (item.empty() || item.size() > value.size()) {
            return false;
        }
        for (std::size_t offset = 0; offset + item.size() <= value.size(); ++offset) {
            if (::CompareStringOrdinal(value.data() + offset, static_cast<int>(item.size()),
                                       item.data(), static_cast<int>(item.size()),
                                       TRUE) == CSTR_EQUAL) {
                return true;
            }
        }
        return false;
    });
}

DWORD clamp_number(DWORD value, DWORD low, DWORD high) {
    return value < low ? low : (value > high ? high : value);
}

// Range constants, kept next to their use.
constexpr DWORD kLogKibDefault = 1024;
constexpr DWORD kLogKibMax = 1048576;
constexpr DWORD kFlushDefault = 2000;
constexpr DWORD kFlushMin = 250;
constexpr DWORD kFlushMax = 60000;
constexpr DWORD kRestartDefault = 3000;
constexpr DWORD kRestartMin = 500;
constexpr DWORD kRestartMax = 60000;

}  // namespace

bool config::ignores_process(std::wstring_view name) const {
    return contains(ignore_processes, name);
}

bool config::ignores_user(std::wstring_view name) const {
    return contains(ignore_users, name);
}

bool config::title_allowed(std::wstring_view title) const {
    if (!only_titles.empty() && !contains_substring(only_titles, title)) {
        return false;
    }
    return !contains_substring(ignore_titles, title);
}

config config::defaults(const std::wstring& base_directory) {
    config cfg;
    cfg.log_path         = paths::join(base_directory, kLogName);
    cfg.max_size_kb      = kLogKibDefault;
    cfg.flush_ms         = kFlushDefault;
    cfg.restart_delay_ms = kRestartDefault;
    cfg.ignore_processes = { L"svc.exe", L"winkey.exe" };
    return cfg;
}

config config::load(const std::wstring& ini_path) {
    config cfg = defaults(paths::module_directory());
    if (!paths::exists(ini_path)) {
        return cfg;
    }

    if (const auto value = profile_string(ini_path, L"logging", L"path");
        value.has_value() && !value->empty()) {
        cfg.log_path = *value;
    }
    cfg.max_size_kb = clamp_number(
        profile_number(ini_path, L"logging", L"max_size_kb", cfg.max_size_kb),
        0, kLogKibMax);
    cfg.flush_ms = clamp_number(
        profile_number(ini_path, L"logging", L"flush_ms", cfg.flush_ms),
        kFlushMin, kFlushMax);
    cfg.restart_delay_ms = clamp_number(
        profile_number(ini_path, L"service", L"restart_delay_ms", cfg.restart_delay_ms),
        kRestartMin, kRestartMax);

    if (const auto value = profile_string(ini_path, L"filter", L"ignore_processes")) {
        cfg.ignore_processes = split_list(*value);   // empty clears
    }
    if (const auto value = profile_string(ini_path, L"filter", L"ignore_users")) {
        cfg.ignore_users = split_list(*value);
    }
    if (const auto value = profile_string(ini_path, L"filter", L"ignore_titles")) {
        cfg.ignore_titles = split_list(*value);
    }
    if (const auto value = profile_string(ini_path, L"filter", L"only_titles")) {
        cfg.only_titles = split_list(*value);
    }
    if (const auto value = profile_string(ini_path, L"logging", L"format")) {
        cfg.json_output = iequals(trim(*value), L"json");
    }
    cfg.hot_update = profile_number(ini_path, L"service", L"hot_update", 1) != 0;
    cfg.capture_modifiers = profile_number(ini_path, L"keys", L"capture_modifiers", 1) != 0;
    return cfg;
}

}  // namespace tinky
