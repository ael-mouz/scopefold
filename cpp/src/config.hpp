// Tinky Winky - configuration module (interface).
//
// Owns tinky.ini: the parsed shape, the parser, and the filter predicates.
#pragma once

#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

namespace tinky {

struct config {
    std::wstring              log_path;               // absolute log file path
    DWORD                     max_size_kb = 1024;     // rotate above, 0 = never
    DWORD                     flush_ms = 2000;        // idle time before a block ends
    DWORD                     restart_delay_ms = 3000;
    bool                      hot_update = true;      // restart payload when replaced
    bool                      capture_modifiers = true;
    bool                      json_output = false;    // JSON lines instead of the text log
    std::vector<std::wstring> ignore_processes;       // may be cleared by an empty value
    std::vector<std::wstring> ignore_users;
    std::vector<std::wstring> ignore_titles;          // window title substrings to skip
    std::vector<std::wstring> only_titles;            // when set, capture only these

    [[nodiscard]] bool ignores_process(std::wstring_view name) const;
    [[nodiscard]] bool ignores_user(std::wstring_view name) const;
    [[nodiscard]] bool title_allowed(std::wstring_view title) const;

    [[nodiscard]] static config defaults(const std::wstring& base_directory);

    // Fills defaults, then whatever the ini provides. A missing ini is not an
    // error: the defaults are the documented behaviour. Values are clamped.
    [[nodiscard]] static config load(const std::wstring& ini_path);
};

}  // namespace tinky
