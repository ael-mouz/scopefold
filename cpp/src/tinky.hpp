// Tinky Winky - foundation module (interface).
//
// Constants, ownership helpers, error reporting, text/path utilities and the
// output layer. This header declares; tinky.cpp defines. Only the small RAII
// types live in the header, because they are templates and inline by nature.
//
// Service-only code (tokens, impersonation, session lookup) is deliberately not
// here: it lives in svc.cpp, which is the only binary that needs it.
#pragma once

#include <windows.h>

#include <filesystem>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace tinky {

// ------------------------------------------------------------------ names --

inline constexpr const wchar_t* kService     = L"tinky";
inline constexpr const wchar_t* kPayload     = L"winkey.exe";
inline constexpr const wchar_t* kConfigName  = L"tinky.ini";
inline constexpr const wchar_t* kLogName     = L"winkey.log";
inline constexpr const wchar_t* kServiceLog  = L"svc.log";
inline constexpr const wchar_t* kMutexName   = L"Global\\TinkyWinkeySingleton";
inline constexpr const wchar_t* kStopEvent   = L"Global\\TinkyStopRequest";
inline constexpr const wchar_t* kDesktop     = L"winsta0\\default";
inline constexpr const wchar_t* kWindowClass = L"TinkyWinkyWindow";

// -------------------------------------------------------------- ownership --

// Move-only and self-closing: the C version had to pair every CloseHandle with
// every early return, and the one place it forgot was a double close.
class handle {
public:
    handle() noexcept = default;
    explicit handle(HANDLE value) noexcept : value_(value) {}
    ~handle() { reset(); }

    handle(handle&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    handle& operator=(handle&& other) noexcept {
        if (this != &other) {
            reset();
            value_ = std::exchange(other.value_, nullptr);
        }
        return *this;
    }
    handle(const handle&) = delete;
    handle& operator=(const handle&) = delete;

    [[nodiscard]] HANDLE get() const noexcept { return value_; }
    [[nodiscard]] explicit operator bool() const noexcept {
        return value_ != nullptr && value_ != INVALID_HANDLE_VALUE;
    }
    [[nodiscard]] HANDLE* put() noexcept {
        reset();
        return &value_;
    }
    void reset(HANDLE value = nullptr) noexcept {
        if (value_ != nullptr && value_ != INVALID_HANDLE_VALUE) {
            (void)::CloseHandle(value_);
        }
        value_ = value;
    }

private:
    HANDLE value_ = nullptr;
};

// Runs a callable on scope exit unless dismissed. Owns RevertToSelf.
template <class Fn>
class scope_exit {
public:
    explicit scope_exit(Fn fn) noexcept : fn_(std::move(fn)) {}
    ~scope_exit() {
        if (active_) {
            fn_();
        }
    }
    scope_exit(scope_exit&& other) noexcept
        : fn_(std::move(other.fn_)), active_(std::exchange(other.active_, false)) {}
    scope_exit(const scope_exit&) = delete;
    scope_exit& operator=(const scope_exit&) = delete;
    void dismiss() noexcept { active_ = false; }

private:
    Fn   fn_;
    bool active_ = true;
};

template <class Fn>
[[nodiscard]] scope_exit<Fn> on_scope_exit(Fn fn) noexcept {
    return scope_exit<Fn>(std::move(fn));
}

// ----------------------------------------------------------------- errors --

class win32_error : public std::runtime_error {
public:
    win32_error(DWORD code, std::string_view what)
        : std::runtime_error(std::string(what) + " failed (win32 error " +
                             std::to_string(code) + ")"),
          code_(code) {}
    [[nodiscard]] DWORD code() const noexcept { return code_; }

private:
    DWORD code_;
};

[[noreturn]] inline void throw_win32(DWORD code, std::string_view what) {
    throw win32_error(code, what);
}

[[noreturn]] inline void throw_last_error(std::string_view what) {
    throw_win32(::GetLastError(), what);
}

inline void check(BOOL ok, std::string_view what) {
    if (ok == FALSE) {
        throw_last_error(what);
    }
}

inline void check_handle(HANDLE value, std::string_view what) {
    if (value == nullptr || value == INVALID_HANDLE_VALUE) {
        throw_last_error(what);
    }
}

// ---------------------------------------------------------------- strings --

namespace text {

std::string  to_utf8(std::wstring_view text);
std::wstring from_utf8(std::string_view text);

// Locale-formatted, as the subject requires: the same binary writes
// "11/16/2026" on en-US and "16/11/2026" on fr-FR.
std::wstring format_date(const SYSTEMTIME& when);
std::wstring format_time(const SYSTEMTIME& when);
SYSTEMTIME   local_now();

// Replaces control characters so a window title cannot break the log layout.
void sanitize_in_place(std::wstring& text);

// JSON-lines helpers: the escaped text has no surrounding quotes, and the
// timestamp is locale-independent (JSON needs a stable date format).
std::wstring json_escape(std::wstring_view text);
std::wstring json_timestamp(const SYSTEMTIME& when);

}  // namespace text

// ------------------------------------------------------------------ paths --

namespace paths {

namespace fs = std::filesystem;

std::wstring module_path(HMODULE module = nullptr);
std::wstring module_directory(HMODULE module = nullptr);
std::wstring join(std::wstring_view directory, std::wstring_view name);
std::wstring file_name(std::wstring_view path);

bool exists(std::wstring_view path);
bool ensure_directory(std::wstring_view directory);
bool ensure_parent_directory(std::wstring_view path);

// A std::filesystem timestamp compares with ==, which is what removes the
// dwLowDateTime / dwHighDateTime fiddling from the hot-update checks.
std::optional<fs::file_time_type> last_write_time(std::wstring_view path);

}  // namespace paths

// ---------------------------------------------------------------- logging --

class log_file {
public:
    log_file(std::wstring path, DWORD max_size_kb);

    void append(std::wstring_view text) const;
    void rotate_if_needed() const;

private:
    std::wstring path_;
    DWORD        max_size_kb_;
};

// Diagnostic log for the service itself (svc.log). Never throws.
class trace {
public:
    explicit trace(std::wstring path);

    void write(std::wstring_view message) const;

private:
    std::wstring path_;
};

// ---------------------------------------------------------------- console --

namespace console {

// Survives redirection: WriteConsoleW when attached to a console, UTF-8 bytes
// otherwise. Both append a newline.
void out(std::wstring_view text);
void err(std::wstring_view text);

}  // namespace console

}  // namespace tinky
