// Tinky Winky - foundation module (implementation).
//
// Contents:
//   text::to_utf8 / from_utf8    UTF-8 <-> UTF-16 conversion
//   text::format_date / time     locale-formatted timestamp parts
//   text::local_now              GetLocalTime in a value
//   text::sanitize_in_place      strip control characters from titles
//   text::json_escape / timestamp  stable, escaped JSON-lines values
//   paths::module_path/dir       where this exe lives; everything resolves from it
//   paths::join / file_name      std::filesystem wrappers
//   paths::exists/ensure_*       idempotent directory creation
//   paths::last_write_time       compared with == to detect changes
//   log_file::append             UTF-8 append, opened per call
//   log_file::rotate_if_needed   move to .1 above the size limit
//   trace::write                 timestamped svc.log line
//   console::out / err           console when attached, UTF-8 when redirected
#include "tinky.hpp"

#include <algorithm>
#include <iterator>
#include <system_error>

namespace tinky {

// ------------------------------------------------------------------ text ---

namespace text {

std::string to_utf8(std::wstring_view source) {
    if (source.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, source.data(),
                                             static_cast<int>(source.size()),
                                             nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string converted(static_cast<std::size_t>(needed), '\0');
    (void)::WideCharToMultiByte(CP_UTF8, 0, source.data(),
                                static_cast<int>(source.size()),
                                converted.data(), needed, nullptr, nullptr);
    return converted;
}

std::wstring from_utf8(std::string_view source) {
    if (source.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(CP_UTF8, 0, source.data(),
                                             static_cast<int>(source.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring converted(static_cast<std::size_t>(needed), L'\0');
    (void)::MultiByteToWideChar(CP_UTF8, 0, source.data(),
                                static_cast<int>(source.size()),
                                converted.data(), needed);
    return converted;
}

std::wstring format_date(const SYSTEMTIME& when) {
    wchar_t   buffer[64] = {};
    const int written = ::GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0u, &when, nullptr,
                                          buffer, static_cast<int>(std::size(buffer)), nullptr);
    return written > 0 ? std::wstring(buffer, static_cast<std::size_t>(written - 1))
                       : std::wstring{};
}

std::wstring format_time(const SYSTEMTIME& when) {
    wchar_t   buffer[64] = {};
    const int written = ::GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0u, &when, nullptr,
                                          buffer, static_cast<int>(std::size(buffer)));
    return written > 0 ? std::wstring(buffer, static_cast<std::size_t>(written - 1))
                       : std::wstring{};
}

SYSTEMTIME local_now() {
    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    return now;
}

void sanitize_in_place(std::wstring& text) {
    for (wchar_t& ch : text) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
            ch = L' ';
        }
    }
}

std::wstring json_escape(std::wstring_view source) {
    std::wstring result;
    result.reserve(source.size() + 8);
    for (const wchar_t ch : source) {
        switch (ch) {
        case L'"':  result += L"\\\""; break;
        case L'\\': result += L"\\\\"; break;
        case L'\b': result += L"\\b";  break;
        case L'\f': result += L"\\f";  break;
        case L'\n': result += L"\\n";  break;
        case L'\r': result += L"\\r";  break;
        case L'\t': result += L"\\t";  break;
        default:
            if (static_cast<unsigned>(ch) < 0x20) {
                result += std::format(L"\\u{:04x}", static_cast<unsigned>(ch));
            } else {
                result.push_back(ch);
            }
            break;
        }
    }
    return result;
}

std::wstring json_timestamp(const SYSTEMTIME& when) {
    return std::format(L"{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", when.wYear, when.wMonth,
                       when.wDay, when.wHour, when.wMinute, when.wSecond);
}

}  // namespace text

// ----------------------------------------------------------------- paths ---

namespace paths {

std::wstring module_path(HMODULE module) {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(module, buffer.data(),
                                                  static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            throw_last_error("GetModuleFileNameW");
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring module_directory(HMODULE module) {
    return fs::path(module_path(module)).parent_path().wstring();
}

std::wstring join(std::wstring_view directory, std::wstring_view name) {
    return (fs::path(directory) / fs::path(name)).wstring();
}

std::wstring file_name(std::wstring_view path) {
    return fs::path(path).filename().wstring();
}

bool exists(std::wstring_view path) {
    std::error_code error;
    return !path.empty() && fs::exists(fs::path(path), error) && !error;
}

// create_directories builds every missing component and treats an existing
// directory as success, so no manual component loop is needed.
bool ensure_directory(std::wstring_view directory) {
    if (directory.empty()) {
        return false;
    }
    std::error_code error;
    fs::create_directories(fs::path(directory), error);
    return exists(directory);
}

bool ensure_parent_directory(std::wstring_view path) {
    const fs::path full(path);
    return full.has_parent_path() && ensure_directory(full.parent_path().wstring());
}

std::optional<fs::file_time_type> last_write_time(std::wstring_view path) {
    std::error_code error;
    const auto      stamp = fs::last_write_time(fs::path(path), error);
    return error ? std::nullopt : std::optional<fs::file_time_type>(stamp);
}

}  // namespace paths

// --------------------------------------------------------------- logging ---

log_file::log_file(std::wstring path, DWORD max_size_kb)
    : path_(std::move(path)), max_size_kb_(max_size_kb) {}

void log_file::append(std::wstring_view text) const {
    if (text.empty()) {
        return;
    }
    handle file(::CreateFileW(path_.c_str(), FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) {
        return;
    }
    const std::string utf8 = text::to_utf8(text);
    DWORD             written = 0;
    (void)::WriteFile(file.get(), utf8.data(), static_cast<DWORD>(utf8.size()),
                      &written, nullptr);
    (void)::FlushFileBuffers(file.get());
}

void log_file::rotate_if_needed() const {
    if (max_size_kb_ == 0) {
        return;
    }
    handle file(::CreateFileW(path_.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || ::GetFileSizeEx(file.get(), &size) == FALSE) {
        return;
    }
    if (size.QuadPart < static_cast<LONGLONG>(max_size_kb_) * 1024) {
        return;
    }
    const std::wstring archive1 = path_ + L".1";
    const std::wstring archive2 = path_ + L".2";
    const std::wstring archive3 = path_ + L".3";

    (void)::DeleteFileW(archive3.c_str());
    (void)::MoveFileExW(archive2.c_str(), archive3.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    (void)::MoveFileExW(archive1.c_str(), archive2.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    (void)::MoveFileExW(path_.c_str(), archive1.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

trace::trace(std::wstring path) : path_(std::move(path)) {}

void trace::write(std::wstring_view message) const {
    if (path_.empty()) {
        return;
    }
    const SYSTEMTIME   now = text::local_now();
    const std::wstring line = std::format(L"[{} {}] {}\r\n", text::format_date(now),
                                          text::format_time(now), message);
    log_file(path_, 0).append(line);
    ::OutputDebugStringW(line.c_str());
}

// --------------------------------------------------------------- console ---

namespace console {
namespace {

void write_to(HANDLE stream, std::wstring_view text) {
    DWORD written = 0;
    if (::WriteConsoleW(stream, text.data(), static_cast<DWORD>(text.size()),
                        &written, nullptr) == FALSE) {
        const std::string utf8 = text::to_utf8(text);
        (void)::WriteFile(stream, utf8.data(), static_cast<DWORD>(utf8.size()),
                          &written, nullptr);
    }
}

}  // namespace

void out(std::wstring_view text) {
    write_to(::GetStdHandle(STD_OUTPUT_HANDLE), std::format(L"{}\n", text));
}

void err(std::wstring_view text) {
    write_to(::GetStdHandle(STD_ERROR_HANDLE), std::format(L"{}\n", text));
}

}  // namespace console

}  // namespace tinky
