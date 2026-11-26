/* Tinky Winky - foundation module (interface).
 *
 * Constants, path helpers and the output layer shared by svc.exe, winkey.exe
 * and the test binary. This header only declares; tinky.c defines. Both
 * binaries link the same object file, so each helper exists once per
 * executable instead of once per translation unit.
 */
#ifndef TINKY_H
#define TINKY_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wchar.h>

/* ---- names shared by the service and the keylogger ---------------------- */
#define TINKY_SERVICE   L"tinky"
#define TINKY_PAYLOAD   L"winkey.exe"
#define TINKY_INI       L"tinky.ini"
#define TINKY_LOG       L"winkey.log"
#define TINKY_SVC_LOG   L"svc.log"
#define TINKY_MUTEX     L"Global\\TinkyWinkeySingleton"
#define TINKY_STOP      L"Global\\TinkyStopRequest"
#define TINKY_DESKTOP   L"winsta0\\default"

/* ---- fixed buffer contracts -------------------------------------------- */
#define TINKY_PATH      1024    /* any full path, including the log file     */
#define TINKY_NAME      128     /* a process name or a user name             */
#define TINKY_LIST      512     /* a raw comma separated filter list         */

/* ---- tunables, named once so defaults and clamps cannot drift apart ----- */
enum {
    TINKY_LOG_KIB_DEFAULT = 1024,
    TINKY_LOG_KIB_MAX     = 1048576,
    TINKY_FLUSH_DEFAULT   = 2000,
    TINKY_FLUSH_MIN       = 250,
    TINKY_FLUSH_MAX       = 60000,
    TINKY_RESTART_DEFAULT = 3000,
    TINKY_RESTART_MIN     = 500,
    TINKY_RESTART_MAX     = 60000
};

/* ---- paths ------------------------------------------------------------- */
BOOL file_exists(const wchar_t *path);
BOOL make_dir(const wchar_t *dir);
BOOL make_parent(const wchar_t *file);
BOOL module_dir(HMODULE module, wchar_t *out, DWORD cch);
BOOL path_join(wchar_t *out, size_t cch, const wchar_t *dir, const wchar_t *name);

/* ---- output ------------------------------------------------------------ */
/* Appends UTF-8 to a file, creating it if needed. Safe to call from the
 * keylogger's timer; never from the hook itself. */
BOOL append_text(const wchar_t *path, const wchar_t *text);

/* JSON-lines support: escape one value, or append a complete record. */
BOOL json_escape(wchar_t *out, size_t cch, const wchar_t *text);
BOOL append_json_record(const wchar_t *path, const SYSTEMTIME *when,
                        const wchar_t *type, const wchar_t *title,
                        const wchar_t *process, DWORD pid, const wchar_t *text);
void json_timestamp(wchar_t *out, size_t cch, const SYSTEMTIME *when);

/* Timestamped line to the service diagnostic log. No-op when path is empty. */
void trace(const wchar_t *path, const wchar_t *fmt, ...);

/* Console output that survives redirection: WriteConsoleW when attached to a
 * console, UTF-8 bytes otherwise. Both write exactly the formatted text. */
void console_out(const wchar_t *fmt, ...);
void console_err(const wchar_t *fmt, ...);

#endif /* TINKY_H */
