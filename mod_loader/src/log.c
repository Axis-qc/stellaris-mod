#include "log.h"

#define LOG_MAX_PATH      1024
#define LOG_ROTATE_BYTES  (4u * 1024u * 1024u)

static wchar_t g_log_path[LOG_MAX_PATH];
static HANDLE  g_log_file = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_log_cs;
static int     g_log_cs_ready = 0;

static void open_log_locked(void) {
    DWORD written = 0;

    /* 超过上限就改名 .old 重开，只保留一代，避免长期累积。 */
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(g_log_path, GetFileExInfoStandard, &fad)) {
        ULARGE_INTEGER sz;
        sz.LowPart  = fad.nFileSizeLow;
        sz.HighPart = fad.nFileSizeHigh;
        if (sz.QuadPart > LOG_ROTATE_BYTES) {
            wchar_t old_path[LOG_MAX_PATH];
            if (swprintf_s(old_path, LOG_MAX_PATH, L"%s.old", g_log_path) > 0) {
                DeleteFileW(old_path);
                MoveFileW(g_log_path, old_path);
            }
        }
    }

    g_log_file = CreateFileW(g_log_path,
                             FILE_APPEND_DATA,
                             FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL,
                             OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL,
                             NULL);
    (void)written;
}

void log_init(const wchar_t* logdir) {
    if (!logdir || !logdir[0]) return;

    InitializeCriticalSection(&g_log_cs);
    g_log_cs_ready = 1;

    /* 目录可能还不存在（首次运行），CreateDirectoryW 不递归但这里只需一层 */
    wchar_t dir[LOG_MAX_PATH];
    if (swprintf_s(dir, LOG_MAX_PATH, L"%s", logdir) > 0) {
        CreateDirectoryW(dir, NULL);
    }

    if (swprintf_s(g_log_path, LOG_MAX_PATH, L"%s\\mod_loader.log", logdir) <= 0) {
        g_log_path[0] = L'\0';
        return;
    }

    EnterCriticalSection(&g_log_cs);
    open_log_locked();
    LeaveCriticalSection(&g_log_cs);
}

void log_write(const wchar_t* fmt, ...) {
    if (g_log_file == INVALID_HANDLE_VALUE) return;
    if (!g_log_cs_ready) return;

    SYSTEMTIME st;
    GetLocalTime(&st);

    wchar_t line[4096];
    int prefix = swprintf_s(line, 4096,
                            L"[%04u-%02u-%02u %02u:%02u:%02u] ",
                            st.wYear, st.wMonth, st.wDay,
                            st.wHour, st.wMinute, st.wSecond);
    if (prefix < 0) return;

    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf_s(line + prefix, 4096 - prefix, _TRUNCATE, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;

    size_t chars = (size_t)prefix + (size_t)n;

    /* 转成 UTF-8 写入，避免不同代码页下中文变问号 */
    char utf8[8192];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line, (int)chars, utf8, sizeof(utf8) - 2, NULL, NULL);
    if (bytes <= 0) return;
    utf8[bytes] = '\n';

    EnterCriticalSection(&g_log_cs);
    if (g_log_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_log_file, utf8, (DWORD)bytes + 1, &written, NULL);
    }
    LeaveCriticalSection(&g_log_cs);
}

void log_shutdown(void) {
    if (!g_log_cs_ready) return;
    EnterCriticalSection(&g_log_cs);
    if (g_log_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_log_file);
        g_log_file = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&g_log_cs);
    DeleteCriticalSection(&g_log_cs);
    g_log_cs_ready = 0;
}
