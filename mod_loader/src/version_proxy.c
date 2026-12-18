/*
 * version.dll 的转发层：17 个导出逐个转发到系统 version.dll。
 *
 * 三个非显然的点：
 *
 * 1) 不写 .def 转发器。MSVC 14.44 的 link.exe 不认 def 里的
 *    "名称=模块.函数" 别名形式（报 LNK2001 找不到本地符号），所以改成
 *    薄函数转发。
 *
 * 2) 不能直接用 GetFileVersionInfoA 这类名字定义函数——winver.h 已把它们
 *    声明成 WINBASEAPI（即 __declspec(dllimport)），同名定义会报 C2375。
 *    所以这里先用 pfx_ 前缀定义实现，再靠 linker 的 /EXPORT:原名=pfx_原名
 *    把导出名对上。见 build.bat。
 *
 * 3) 解析系统 DLL 时绝不能 LoadLibraryW(L"version.dll")——那会返回本模块
 *    自己的句柄，形成无限递归。必须用 LOAD_LIBRARY_SEARCH_SYSTEM32 或
 *    GetSystemDirectoryW 拼全路径，并校验结果确实来自系统目录。
 */

#include <windows.h>
#include <winver.h>

static HMODULE   g_sys_version = NULL;
static INIT_ONCE g_init_once   = INIT_ONCE_STATIC_INIT;

/*
 * 关键：必须排除「解析到我们自己」。
 *
 * 若直接用 LoadLibraryExW(L"version.dll", ...)，在 LOAD_LIBRARY_SEARCH_SYSTEM32
 * 未生效的系统上会按默认搜索顺序先命中 exe 同目录的版本——也就是本模块。
 * 那样 GetProcAddress 拿回的就是 pfx_ 开头的转发函数本身，调用即无限递归，
 * 表现为游戏进程 CPU 满载后卡死。
 *
 * 所以这里只接受「确实是系统目录下那份」的句柄，否则置 NULL 让转发函数直接失败返回。
 */
static int is_self_module(HMODULE h) {
    wchar_t self_path[MAX_PATH];
    wchar_t that_path[MAX_PATH];
    if (GetModuleFileNameW(NULL, self_path, MAX_PATH) == 0) return 0;
    if (GetModuleFileNameW(h, that_path, MAX_PATH) == 0) return 0;
    return _wcsicmp(self_path, that_path) == 0;
}

static int is_under_system_dir(HMODULE h) {
    wchar_t sys_dir[MAX_PATH];
    wchar_t that_path[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys_dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return 0;
    if (GetModuleFileNameW(h, that_path, MAX_PATH) == 0) return 0;
    size_t len = wcslen(sys_dir);
    return _wcsnicmp(that_path, sys_dir, len) == 0;
}

static BOOL CALLBACK init_sys_version(PINIT_ONCE once, PVOID param, PVOID* ctx) {
    (void)once;
    (void)param;
    (void)ctx;

    wchar_t path[MAX_PATH];
    HMODULE h = NULL;

    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n > 0 && n + 13 < MAX_PATH) {
        lstrcatW(path, L"\\version.dll");
        h = LoadLibraryExW(path, NULL,
                           LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!h) {
            h = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
    }

    /* 任何不来自系统目录的结果都不可信：宁可转发失败也不能自我递归 */
    if (h && (is_self_module(h) || !is_under_system_dir(h))) {
        h = NULL;
    }

    g_sys_version = h;
    return TRUE;
}

static FARPROC resolve(const char* name) {
    InitOnceExecuteOnce(&g_init_once, init_sys_version, NULL, NULL);
    if (!g_sys_version) return NULL;
    return GetProcAddress(g_sys_version, name);
}

/* ---- 17 个转发实现，统一 pfx_ 前缀 ---- */

DWORD WINAPI pfx_GetFileVersionInfoSizeA(LPCSTR f, LPDWORD h) {
    typedef DWORD (WINAPI *FN)(LPCSTR, LPDWORD);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoSizeA");
    return fn ? fn(f, h) : 0;
}

DWORD WINAPI pfx_GetFileVersionInfoSizeW(LPCWSTR f, LPDWORD h) {
    typedef DWORD (WINAPI *FN)(LPCWSTR, LPDWORD);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoSizeW");
    return fn ? fn(f, h) : 0;
}

DWORD WINAPI pfx_GetFileVersionInfoSizeExA(DWORD flags, LPCSTR f, LPDWORD h) {
    typedef DWORD (WINAPI *FN)(DWORD, LPCSTR, LPDWORD);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoSizeExA");
    return fn ? fn(flags, f, h) : 0;
}

DWORD WINAPI pfx_GetFileVersionInfoSizeExW(DWORD flags, LPCWSTR f, LPDWORD h) {
    typedef DWORD (WINAPI *FN)(DWORD, LPCWSTR, LPDWORD);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoSizeExW");
    return fn ? fn(flags, f, h) : 0;
}

BOOL WINAPI pfx_GetFileVersionInfoA(LPCSTR f, DWORD handle, DWORD len, LPVOID data) {
    typedef BOOL (WINAPI *FN)(LPCSTR, DWORD, DWORD, LPVOID);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoA");
    return fn ? fn(f, handle, len, data) : FALSE;
}

BOOL WINAPI pfx_GetFileVersionInfoW(LPCWSTR f, DWORD handle, DWORD len, LPVOID data) {
    typedef BOOL (WINAPI *FN)(LPCWSTR, DWORD, DWORD, LPVOID);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoW");
    return fn ? fn(f, handle, len, data) : FALSE;
}

BOOL WINAPI pfx_GetFileVersionInfoExA(DWORD flags, LPCSTR f, DWORD handle, DWORD len, LPVOID data) {
    typedef BOOL (WINAPI *FN)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoExA");
    return fn ? fn(flags, f, handle, len, data) : FALSE;
}

BOOL WINAPI pfx_GetFileVersionInfoExW(DWORD flags, LPCWSTR f, DWORD handle, DWORD len, LPVOID data) {
    typedef BOOL (WINAPI *FN)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoExW");
    return fn ? fn(flags, f, handle, len, data) : FALSE;
}

BOOL WINAPI pfx_VerQueryValueA(LPCVOID block, LPCSTR sub, LPVOID* buf, PUINT len) {
    typedef BOOL (WINAPI *FN)(LPCVOID, LPCSTR, LPVOID*, PUINT);
    FN fn = (FN)(void*)resolve("VerQueryValueA");
    return fn ? fn(block, sub, buf, len) : FALSE;
}

BOOL WINAPI pfx_VerQueryValueW(LPCVOID block, LPCWSTR sub, LPVOID* buf, PUINT len) {
    typedef BOOL (WINAPI *FN)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
    FN fn = (FN)(void*)resolve("VerQueryValueW");
    return fn ? fn(block, sub, buf, len) : FALSE;
}

DWORD WINAPI pfx_VerFindFileA(DWORD flags, LPCSTR file, LPCSTR win_dir, LPCSTR app_dir,
                                                    LPSTR cur_dir, PUINT cur_len, LPSTR dest_dir, PUINT dest_len) {
    typedef DWORD (WINAPI *FN)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT, LPSTR, PUINT);
    FN fn = (FN)(void*)resolve("VerFindFileA");
    return fn ? fn(flags, file, win_dir, app_dir, cur_dir, cur_len, dest_dir, dest_len) : 0;
}

DWORD WINAPI pfx_VerFindFileW(DWORD flags, LPCWSTR file, LPCWSTR win_dir, LPCWSTR app_dir,
                                                    LPWSTR cur_dir, PUINT cur_len, LPWSTR dest_dir, PUINT dest_len) {
    typedef DWORD (WINAPI *FN)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT, LPWSTR, PUINT);
    FN fn = (FN)(void*)resolve("VerFindFileW");
    return fn ? fn(flags, file, win_dir, app_dir, cur_dir, cur_len, dest_dir, dest_len) : 0;
}

DWORD WINAPI pfx_VerInstallFileA(DWORD flags, LPCSTR src_file, LPCSTR dest_file,
                                                       LPCSTR src_dir, LPCSTR dest_dir, LPCSTR cur_dir,
                                                       LPSTR tmp_file, PUINT tmp_len) {
    typedef DWORD (WINAPI *FN)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT);
    FN fn = (FN)(void*)resolve("VerInstallFileA");
    return fn ? fn(flags, src_file, dest_file, src_dir, dest_dir, cur_dir, tmp_file, tmp_len) : 0;
}

DWORD WINAPI pfx_VerInstallFileW(DWORD flags, LPCWSTR src_file, LPCWSTR dest_file,
                                                       LPCWSTR src_dir, LPCWSTR dest_dir, LPCWSTR cur_dir,
                                                       LPWSTR tmp_file, PUINT tmp_len) {
    typedef DWORD (WINAPI *FN)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT);
    FN fn = (FN)(void*)resolve("VerInstallFileW");
    return fn ? fn(flags, src_file, dest_file, src_dir, dest_dir, cur_dir, tmp_file, tmp_len) : 0;
}

DWORD WINAPI pfx_VerLanguageNameA(DWORD lang, LPSTR buf, DWORD cch) {
    typedef DWORD (WINAPI *FN)(DWORD, LPSTR, DWORD);
    FN fn = (FN)(void*)resolve("VerLanguageNameA");
    return fn ? fn(lang, buf, cch) : 0;
}

DWORD WINAPI pfx_VerLanguageNameW(DWORD lang, LPWSTR buf, DWORD cch) {
    typedef DWORD (WINAPI *FN)(DWORD, LPWSTR, DWORD);
    FN fn = (FN)(void*)resolve("VerLanguageNameW");
    return fn ? fn(lang, buf, cch) : 0;
}

/* GetFileVersionInfoByHandle 是 version.dll 的非公开导出（序号 2），winver.h 无声明。
   x64 下前 4 个参数走 RCX/RDX/R8/R9，按 4 参数签名原样转发即可。 */
BOOL WINAPI pfx_GetFileVersionInfoByHandle(HANDLE h, DWORD a, DWORD b, LPVOID c) {
    typedef BOOL (WINAPI *FN)(HANDLE, DWORD, DWORD, LPVOID);
    FN fn = (FN)(void*)resolve("GetFileVersionInfoByHandle");
    return fn ? fn(h, a, b, c) : FALSE;
}
