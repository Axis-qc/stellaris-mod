#include "loader.h"
#include "log.h"
#include "plugin_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* ------------------------------------------------------------------ */
/* 文件与文本工具                                                       */
/* ------------------------------------------------------------------ */

int loader_read_text_file(const wchar_t* path, DWORD max_bytes, wchar_t* out, size_t out_cap) {
    if (!path || !out || out_cap < 2) return -1;
    out[0] = L'\0';

    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;

    /* 多读 3 字节留给 BOM 判定 */
    DWORD want = max_bytes + 3;
    char* raw = (char*)malloc(want);
    if (!raw) { CloseHandle(h); return -1; }

    DWORD got = 0;
    BOOL ok = ReadFile(h, raw, want, &got, NULL);
    CloseHandle(h);
    if (!ok || got == 0) { free(raw); return -1; }

    char* start = raw;
    DWORD len = got;
    if (len >= 3 && (unsigned char)start[0] == 0xEF && (unsigned char)start[1] == 0xBB &&
        (unsigned char)start[2] == 0xBF) {
        start += 3;
        len -= 3;
    }
    if (len > max_bytes) len = max_bytes;

    /* 先按 UTF-8 解，失败再退回系统代码页。.mod / json 都是 UTF-8，但 mod 名可能来自其他编码 */
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, (int)len, out, (int)out_cap - 1);
    if (n <= 0) {
        n = MultiByteToWideChar(CP_ACP, 0, start, (int)len, out, (int)out_cap - 1);
    }
    free(raw);
    if (n <= 0) { out[0] = L'\0'; return -1; }
    out[n] = L'\0';
    return n;
}

static int is_space_w(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

int loader_extract_quoted(const wchar_t* text, const wchar_t* key, wchar_t* out, size_t out_cap) {
    if (!text || !key || !out || out_cap < 2) return 0;
    out[0] = L'\0';

    size_t key_len = wcslen(key);
    const wchar_t* p = text;

    while ((p = wcsstr(p, key)) != NULL) {
        /* 要求 key 前面不是标识符字符，避免 matched 到 xxx_name 这类 */
        if (p != text && !is_space_w(*(p - 1)) && *(p - 1) != L'{' && *(p - 1) != L',') {
            p += key_len;
            continue;
        }
        const wchar_t* q = p + key_len;
        while (is_space_w(*q)) ++q;
        if (*q != L'=') { p += key_len; continue; }
        ++q;
        while (is_space_w(*q)) ++q;
        if (*q != L'"') { p += key_len; continue; }
        ++q;
        const wchar_t* end = wcschr(q, L'"');
        if (!end) return 0;
        size_t n = (size_t)(end - q);
        if (n >= out_cap) n = out_cap - 1;
        wmemcpy(out, q, n);
        out[n] = L'\0';
        return 1;
    }
    return 0;
}

int loader_parse_enabled_mods(const wchar_t* json, wchar_t out[][LOADER_MAX_PATH], int max) {
    if (!json || !out || max <= 0) return 0;

    const wchar_t* p = wcsstr(json, L"\"enabled_mods\"");
    if (!p) return 0;
    p += wcslen(L"\"enabled_mods\"");
    while (*p && *p != L'[') ++p;
    if (*p != L'[') return 0;
    ++p;

    int count = 0;
    for (;;) {
        while (*p && *p != L'"' && *p != L']') ++p;
        if (*p != L'"') break;
        ++p;
        const wchar_t* end = wcschr(p, L'"');
        if (!end) break;

        if (count < max) {
            size_t n = (size_t)(end - p);
            if (n >= LOADER_MAX_PATH) n = LOADER_MAX_PATH - 1;
            wmemcpy(out[count], p, n);
            out[count][n] = L'\0';
            ++count;
        } else {
            /* 超出上限：只统计不保存，由调用方在日志里体现 */
            ++count;
        }
        p = end + 1;
        while (*p && *p != L',' && *p != L']') ++p;
        if (*p == L']') break;
        if (*p == L',') ++p;
    }
    return count;
}

void loader_normalize_path(wchar_t* path) {
    if (!path) return;
    for (wchar_t* p = path; *p; ++p) {
        if (*p == L'/') *p = L'\\';
    }
    /* 去尾部空白与反斜杠 */
    size_t n = wcslen(path);
    while (n > 0 && (is_space_w(path[n - 1]) || path[n - 1] == L'\\' ||
                     path[n - 1] == L'"' || path[n - 1] == L'\'')) {
        path[--n] = L'\0';
    }
}

int loader_resolve_mod_dir(const wchar_t* userdir, const wchar_t* mod_rel, wchar_t* out_dir,
                           size_t out_cap, wchar_t* out_name, size_t name_cap) {
    if (!userdir || !mod_rel || !out_dir) return 0;
    out_dir[0] = L'\0';
    if (out_name && name_cap) out_name[0] = L'\0';

    /* mod_rel 形如 "mod/xxx.mod"，相对 userdir。也可能是绝对路径。 */
    wchar_t mod_file[LOADER_MAX_PATH];
    if (mod_rel[0] && (mod_rel[1] == L':' || (mod_rel[0] == L'\\' && mod_rel[1] == L'\\'))) {
        if (wcsncpy_s(mod_file, LOADER_MAX_PATH, mod_rel, _TRUNCATE) != 0) return 0;
    } else {
        if (swprintf_s(mod_file, LOADER_MAX_PATH, L"%s\\%s", userdir, mod_rel) <= 0) return 0;
    }
    loader_normalize_path(mod_file);

    wchar_t text[LOADER_MAX_PATH * 4];
    if (loader_read_text_file(mod_file, LOADER_MODFILE_MAX, text, LOADER_MAX_PATH * 4) < 0) {
        log_write(L"WARN     .mod 读取失败: %s", mod_file);
        return 0;
    }

    wchar_t path_val[LOADER_MAX_PATH];
    if (!loader_extract_quoted(text, L"path", path_val, LOADER_MAX_PATH)) {
        log_write(L"WARN     .mod 里没有 path=: %s", mod_file);
        return 0;
    }
    loader_normalize_path(path_val);

    if (wcsncpy_s(out_dir, out_cap, path_val, _TRUNCATE) != 0) return 0;

    if (out_name && name_cap) {
        wchar_t name_val[256];
        if (loader_extract_quoted(text, L"name", name_val, 256)) {
            wcsncpy_s(out_name, name_cap, name_val, _TRUNCATE);
        } else {
            /* 没有 name 就用 .mod 文件名兜底 */
            const wchar_t* base = wcsrchr(mod_file, L'\\');
            base = base ? base + 1 : mod_file;
            wcsncpy_s(out_name, name_cap, base, _TRUNCATE);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* 用户目录                                                             */
/* ------------------------------------------------------------------ */

static int get_userdir(wchar_t* out, size_t out_cap) {
    out[0] = L'\0';

    /* 1. 命令行 -userdir=<路径>。值到下一个 '-' 或结尾为止，与引擎解析规则一致。 */
    const wchar_t* cmd = GetCommandLineW();
    if (cmd) {
        const wchar_t* hit = wcsstr(cmd, L"-userdir=");
        if (hit) {
            const wchar_t* v = hit + wcslen(L"-userdir=");
            /* 只取引号外或整段到空白/' -' 为止 */
            wchar_t tmp[LOADER_MAX_PATH];
            size_t i = 0;
            if (*v == L'"') {
                ++v;
                while (*v && *v != L'"' && i + 1 < LOADER_MAX_PATH) tmp[i++] = *v++;
            } else {
                while (*v && *v != L'-' && !is_space_w(*v) && i + 1 < LOADER_MAX_PATH) tmp[i++] = *v++;
            }
            tmp[i] = L'\0';
            if (i > 0) {
                loader_normalize_path(tmp);
                if (wcsncpy_s(out, out_cap, tmp, _TRUNCATE) == 0) return 1;
            }
        }
    }

    /* 2. %USERPROFILE%\Documents\Paradox Interactive\Stellaris */
    wchar_t profile[LOADER_MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, LOADER_MAX_PATH);
    if (n == 0 || n >= LOADER_MAX_PATH) return 0;

    if (swprintf_s(out, out_cap, L"%s\\Documents\\Paradox Interactive\\Stellaris", profile) <= 0) {
        out[0] = L'\0';
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* 扫描                                                                 */
/* ------------------------------------------------------------------ */

static int plugin_entry_cmp(const void* a, const void* b) {
    const PluginEntry* x = (const PluginEntry*)a;
    const PluginEntry* y = (const PluginEntry*)b;
    return _wcsicmp(x->dll_path, y->dll_path);
}

static int list_has_path(const PluginList* list, const wchar_t* path) {
    for (int i = 0; i < list->count; ++i) {
        if (_wcsicmp(list->items[i].dll_path, path) == 0) return 1;
    }
    return 0;
}

static void scan_mod_plugins(PluginList* list, const wchar_t* mod_dir, const wchar_t* mod_name) {
    wchar_t pattern[LOADER_MAX_PATH];
    if (swprintf_s(pattern, LOADER_MAX_PATH, L"%s\\plugins\\*.dll", mod_dir) <= 0) return;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return; /* 没有 plugins 目录是常态，不记日志 */

    /* 同一个 mod 内有多个 DLL 时按文件名排序，避免依赖 FindFirstFile 的返回顺序 */
    const int first_index = list->count;
    int found_here = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

        if (list->count >= LOADER_MAX_PLUGINS) {
            log_write(L"WARN     插件数超过上限 %d，忽略: %s", LOADER_MAX_PLUGINS, fd.cFileName);
            continue;
        }

        PluginEntry e;
        ZeroMemory(&e, sizeof(e));
        if (swprintf_s(e.dll_path, LOADER_MAX_PATH, L"%s\\plugins\\%s", mod_dir, fd.cFileName) <= 0) {
            continue;
        }
        if (wcsncpy_s(e.mod_name, 256, mod_name ? mod_name : L"", _TRUNCATE) != 0) {
            e.mod_name[0] = L'\0';
        }
        if (wcsncpy_s(e.mod_dir, LOADER_MAX_PATH, mod_dir, _TRUNCATE) != 0) {
            e.mod_dir[0] = L'\0';
        }

        if (list_has_path(list, e.dll_path)) {
            log_write(L"SKIP     %s (dup)", e.dll_path);
            continue;
        }

        list->items[list->count++] = e;
        ++found_here;
    } while (FindNextFileW(h, &fd));

    FindClose(h);

    if (found_here > 1) {
        qsort(list->items + first_index, (size_t)found_here, sizeof(PluginEntry), plugin_entry_cmp);
    }

    if (found_here > 0) {
        log_write(L"SCAN     %s -> %d 个 DLL", mod_dir, found_here);
    }
}

/* ------------------------------------------------------------------ */
/* 加载                                                                 */
/* ------------------------------------------------------------------ */

/*
 * 带 SEH 保护的 LoadLibraryExW。
 *
 * 为什么要包：插件的 DllMain 在 LoadLibraryExW 内部执行，它崩掉会直接带走
 * 整个游戏进程。这里把结构化异常（AV、非法指令、栈溢出等）拦下来，记一行
 * 日志后放弃这个插件，其他插件继续加载。
 *
 * 拦不住的情况要说清楚：
 *   - C++ 异常跨 DLL 边界（MSVC 的 /EH 与 CRT 版本不一致时），不是结构化异常
 *   - 插件自己起的线程之后崩掉，与本函数无关
 *   - 插件破坏堆或加载器内部状态，后续行为不可预测
 */
typedef struct {
    HMODULE module;
    DWORD   win32_error;    /* LoadLibrary 返回 NULL 时的 GetLastError */
    DWORD   except_code;    /* 非 0 表示 SEH 捕到了异常 */
} LoadOutcome;

static LoadOutcome safe_load_library(const wchar_t* path) {
    LoadOutcome r;
    r.module = NULL;
    r.win32_error = 0;
    r.except_code = 0;

    __try {
        r.module = LoadLibraryExW(path, NULL,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                  LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!r.module) r.win32_error = GetLastError();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        r.module = NULL;
        r.except_code = GetExceptionCode();
    }
    return r;
}

/* 带 SEH 保护的 ModPlugin_Init 调用。返回 -1 表示捕到异常。 */
static int safe_call_init(PFN_ModPlugin_Init pfn, HMODULE self) {
    int rc = -1;
    __try {
        rc = pfn(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        rc = -1;
    }
    return rc;
}

/* 对已加载的模块调用 ModPlugin_Init。供早期插件与延迟线程共用。 */
static void init_one_plugin(const PluginEntry* e, HMODULE h) {
    PFN_ModPlugin_Init pfn = (PFN_ModPlugin_Init)(void*)GetProcAddress(h, MODPLUGIN_INIT_NAME);
    if (!pfn) {
        log_write(L"LOAD     %s [%s] OK (no %s)", e->dll_path, e->mod_name, L"ModPlugin_Init");
        return;
    }

    SetEnvironmentVariableW(MODLOADER_ENV_MODNAME, e->mod_name);
    int rc = safe_call_init(pfn, h);
    if (rc == 0) {
        log_write(L"LOAD     %s [%s] OK (init)", e->dll_path, e->mod_name);
    } else if (rc < 0) {
        log_write(L"CRASH    %s [%s] (exception in ModPlugin_Init, plugin dropped)",
                  e->dll_path, e->mod_name);
    } else {
        log_write(L"INITFAIL %s [%s] rc=%d", e->dll_path, e->mod_name, rc);
    }
}

/* 加载一个 DLL，读取其加载策略。
 * 返回模块句柄；late_out 置 1 表示交给延迟线程初始化。 */
static HMODULE load_one_plugin(const PluginEntry* e, int* late_out) {
    if (late_out) *late_out = 0;

    LoadOutcome lo = safe_load_library(e->dll_path);
    if (lo.except_code != 0) {
        log_write(L"CRASH    %s (exception 0x%08lX in DllMain, plugin dropped)",
                  e->dll_path, lo.except_code);
        return NULL;
    }
    if (!lo.module) {
        log_write(L"LOADFAIL %s (GetLastError=%lu)", e->dll_path, lo.win32_error);
        return NULL;
    }

    HMODULE h = lo.module;

    /* 读可选加载策略声明。未导出 = 早期同步（现有插件行为不变）。 */
    PFN_ModPlugin_LoadPolicy policy =
        (PFN_ModPlugin_LoadPolicy)(void*)GetProcAddress(h, MODPLUGIN_LOADPOLICY_NAME);
    if (policy) {
        int want_late = 0;
        __try { want_late = policy(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { want_late = 0; }
        if (want_late) {
            if (late_out) *late_out = 1;
            log_write(L"POLICY   %s [%s] WAIT_WINDOW", e->dll_path, e->mod_name);
            return h; /* 不在这里 Init，交给延迟线程 */
        }
    }

    init_one_plugin(e, h);
    return h;
}

/* 延迟线程：等游戏可见窗口 + 2 秒，再初始化所有 late 插件。
 * 持有自己独立的 PluginList 副本，避免loader_run 返回后 list 被释放。 */
static BOOL CALLBACK find_game_window(HWND hwnd, LPARAM lparam) {
    wchar_t title[512];
    int n = GetWindowTextW(hwnd, title, 512);
    HWND* out = (HWND*)lparam;
    if (n > 0 && wcsstr(title, L"Stellaris")) {
        *out = hwnd;
        return FALSE;
    }
    return TRUE;
}

static DWORD WINAPI late_init_thread(LPVOID param) {
    PluginList* list = (PluginList*)param;

    for (;;) {
        HWND wnd = NULL;
        EnumWindows(find_game_window, (LPARAM)&wnd);
        if (wnd && IsWindowVisible(wnd)) break;
        Sleep(250);
    }
    Sleep(2000);

    log_write(L"LATE     窗口就绪，开始初始化延迟插件");
    for (int i = 0; i < list->count; ++i) {
        const PluginEntry* e = &list->items[i];
        if (!e->late_init || !e->module) continue;
        init_one_plugin(e, e->module);
    }
    log_write(L"LATE     延迟插件初始化完成");
    free(list);
    log_shutdown();
    return 0;
}

/* ------------------------------------------------------------------ */
/* 主流程                                                               */
/* ------------------------------------------------------------------ */

/*
 * 真正的扫描 + 加载。返回值只用于日志；调用方拿不到就说明初始化失败。
 *
 * 由 WinMain detour 调用，此时 CRT 的 _initterm 已结束、游戏还没开始跑，
 * 因此这里可以放心起线程、LoadLibrary 别的 DLL。
 */
static void loader_run(void) {
    wchar_t userdir[LOADER_MAX_PATH];
    if (!get_userdir(userdir, LOADER_MAX_PATH)) {
        return;
    }

    wchar_t logdir[LOADER_MAX_PATH];
    if (swprintf_s(logdir, LOADER_MAX_PATH, L"%s\\logs", userdir) <= 0) return;

    log_init(logdir);
    log_write(L"==== mod_loader 启动 ====");
    log_write(L"userdir  = %s", userdir);
    SetEnvironmentVariableW(MODLOADER_ENV_LOGDIR, logdir);

    wchar_t dlc_load[LOADER_MAX_PATH];
    if (swprintf_s(dlc_load, LOADER_MAX_PATH, L"%s\\dlc_load.json", userdir) <= 0) {
        log_shutdown();
        return;
    }

    wchar_t* json = (wchar_t*)malloc(LOADER_JSON_MAX * sizeof(wchar_t));
    if (!json) {
        log_write(L"ERROR    内存不足");
        log_shutdown();
        return;
    }

    if (loader_read_text_file(dlc_load, LOADER_JSON_MAX, json, LOADER_JSON_MAX) < 0) {
        log_write(L"ERROR    dlc_load.json 读取失败: %s", dlc_load);
        free(json);
        log_shutdown();
        return;
    }

    wchar_t (*mods)[LOADER_MAX_PATH] = (wchar_t(*)[LOADER_MAX_PATH])malloc(
        LOADER_MAX_MODS * LOADER_MAX_PATH * sizeof(wchar_t));
    if (!mods) {
        log_write(L"ERROR    内存不足");
        free(json);
        log_shutdown();
        return;
    }

    int mod_count = loader_parse_enabled_mods(json, mods, LOADER_MAX_MODS);
    free(json);

    if (mod_count > LOADER_MAX_MODS) {
        log_write(L"WARN     enabled_mods 有 %d 项，超过上限 %d，只处理前 %d 项",
                  mod_count, LOADER_MAX_MODS, LOADER_MAX_MODS);
        mod_count = LOADER_MAX_MODS;
    }
    log_write(L"mods     = %d enabled", mod_count);

    PluginList* list = (PluginList*)malloc(sizeof(PluginList));
    if (!list) {
        log_write(L"ERROR    内存不足");
        free(mods);
        log_shutdown();
        return;
    }
    ZeroMemory(list, sizeof(PluginList));

    for (int i = 0; i < mod_count; ++i) {
        wchar_t mod_dir[LOADER_MAX_PATH];
        wchar_t mod_name[256];
        if (!loader_resolve_mod_dir(userdir, mods[i], mod_dir, LOADER_MAX_PATH, mod_name, 256)) {
            log_write(L"mod[%d]   = %s -> (解析失败)", i, mods[i]);
            continue;
        }
        log_write(L"mod[%d]   = %s -> %s", i, mod_name, mod_dir);
        scan_mod_plugins(list, mod_dir, mod_name);
    }
    free(mods);

    if (list->count == 0) {
        log_write(L"结果     = 没有发现任何插件 DLL");
        free(list);
        log_write(L"==== mod_loader 结束 ====");
        log_shutdown();
        return;
    }

    /*
     * 严格按播放集顺序逐个加载：先 enabled_mods[0] 的 plugins，再 [1]，以此类推。
     *
     * 顺序是语义的一部分：插件之间有 hook 冲突时，播放集里排在前面的先进入进程、
     * 先装 hook。改这里是改用户可见的行为，不要加排序。
     */
    log_write(L"插件清单 = %d 个，按播放集顺序依次加载", list->count);
    int late_count = 0;
    for (int i = 0; i < list->count; ++i) {
        int late = 0;
        list->items[i].module = load_one_plugin(&list->items[i], &late);
        list->items[i].late_init = late;
        if (late) late_count++;
    }

    if (late_count > 0) {
        /* 拷贝一份只含延迟插件的列表交给线程 */
        PluginList* copy = (PluginList*)malloc(sizeof(PluginList));
        if (copy) {
            ZeroMemory(copy, sizeof(PluginList));
            for (int i = 0; i < list->count; ++i) {
                if (list->items[i].late_init) {
                    copy->items[copy->count++] = list->items[i];
                }
            }
            HANDLE th = CreateThread(NULL, 0, late_init_thread, copy, 0, NULL);
            if (th) {
                log_write(L"LATE     线程已起，等待游戏窗口（%d 个延迟插件）", late_count);
                CloseHandle(th);
            } else {
                log_write(L"ERROR    CreateThread 失败，延迟插件不会初始化");
                free(copy);
            }
        }
    }

    log_write(L"==== mod_loader 结束 ====");
    free(list);
    /* 有延迟线程时不能 log_shutdown：它之后还要写日志。
     * 延迟线程跑完后由它自己关闭日志。 */
    if (late_count == 0) log_shutdown();
}

/* ------------------------------------------------------------------ */
/* DllMain                                                             */
/* ------------------------------------------------------------------ */

static int is_stellaris_exe(void) {
    wchar_t path[LOADER_MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, path, LOADER_MAX_PATH);
    if (len == 0 || len >= LOADER_MAX_PATH) return 0;
    const wchar_t* base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    return _wcsicmp(base, L"stellaris.exe") == 0;
}

static int force_requested(void) {
    wchar_t buf[8];
    DWORD n = GetEnvironmentVariableW(L"MODLOADER_FORCE", buf, 8);
    return n > 0 && buf[0] == L'1';
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        if (!is_stellaris_exe() && !force_requested()) return TRUE;

        /*
         * 同步加载，全部做完才返回。
         *
         * 为什么必须同步、必须在这里：有些插件（如 StellarisFTL）在它自己的
         * DllMain 里就装 WinMain hook，然后在那个 detour 里做真正的初始化。
         * 如果本 loader 改成「先 hook WinMain、在自己的 detour 里才 LoadLibrary」，
         * 那么插件装 hook 时 WinMain 已经被调用过，它的 detour 永远不会触发 ——
         * 插件看起来加载成功，功能却完全不生效，且日志里只有「hook OK」。
         *
         * DllMain 返回后游戏才继续初始化并最终调用 WinMain，所以这里做完就
         * 保证了所有插件都赶在 WinMain 之前。
         *
         * 在 DllMain 里用 CRT 是安全的：DLL 的 CRT 初始化在本函数之前完成。
         * 受限的是「不能调用游戏引擎函数」（引擎还没初始化），本 loader 只用
         * Win32 API 与自身逻辑，不碰引擎。
         */
        loader_run();
    }
    return TRUE;
}
