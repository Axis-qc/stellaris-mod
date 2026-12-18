#pragma once

#include <windows.h>

#define LOADER_MAX_MODS      256
#define LOADER_MAX_PLUGINS   128
#define LOADER_MAX_PATH      1024
#define LOADER_JSON_MAX      (64u * 1024u)
#define LOADER_MODFILE_MAX   (16u * 1024u)

typedef struct {
    wchar_t dll_path[LOADER_MAX_PATH];
    wchar_t mod_name[256];
    wchar_t mod_dir[LOADER_MAX_PATH];
    HMODULE module;      /* LoadLibrary 后的句柄，延迟插件由延迟线程使用 */
    int     late_init;   /* 1 = 等游戏窗口后再调用 ModPlugin_Init */
} PluginEntry;

typedef struct {
    PluginEntry items[LOADER_MAX_PLUGINS];
    int count;
} PluginList;

/* 读整个文件到宽字符缓冲。返回实际字符数，失败返回 -1。 */
int loader_read_text_file(const wchar_t* path, DWORD max_bytes, wchar_t* out, size_t out_cap);

/* 从 key="value" 形式里取 value。找到返回 1。 */
int loader_extract_quoted(const wchar_t* text, const wchar_t* key, wchar_t* out, size_t out_cap);

/* 解析 dlc_load.json 的 enabled_mods 数组，结果写进 out（每项一个相对或绝对路径）。 */
int loader_parse_enabled_mods(const wchar_t* json, wchar_t out[][LOADER_MAX_PATH], int max);

/* 把 / 转 \，去掉首尾空白。 */
void loader_normalize_path(wchar_t* path);

/* 由相对 mod 路径 (.mod 文件) 解析出 mod 目录绝对路径。失败返回 0。 */
int loader_resolve_mod_dir(const wchar_t* userdir, const wchar_t* mod_rel, wchar_t* out_dir,
                           size_t out_cap, wchar_t* out_name, size_t name_cap);
