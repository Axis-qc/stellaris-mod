#pragma once

/*
 * 插件与 loader 之间的唯一约定。
 *
 * plugins 目录下的每个 DLL 必须导出 ModPlugin_Init，否则 loader 只记日志跳过，
 * 不会调用它。这样 mod 里随手放的第三方 DLL（lua51.dll 之类）不会被误当成插件。
 *
 * 调用时机：loader 在主线程之外新起的线程里，LoadLibraryExW 成功之后立刻调用。
 * 此时进程的加载器锁已经释放，插件可以在 ModPlugin_Init 里安全地创建线程、
 * 加载别的 DLL、做耗时初始化。不要把这些活放在插件自己的 DllMain 里。
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef int (__cdecl *PFN_ModPlugin_Init)(HMODULE self);

/* 可选：插件导出此函数声明加载策略。
 * 返回 1 = 等游戏可见窗口出现后再调用 ModPlugin_Init；
 * 未导出或返回其它值 = 沿用早期同步加载（现有插件的默认行为）。
 */
typedef int (__cdecl *PFN_ModPlugin_LoadPolicy)(void);
#define MODPLUGIN_LOADPOLICY_NAME "ModPlugin_LoadPolicy"

#ifdef __cplusplus
}
#endif

#define MODPLUGIN_INIT_NAME "ModPlugin_Init"

/*
 * loader 在调用 ModPlugin_Init 之前设置的两个环境变量，插件用
 * GetEnvironmentVariableW 读取：
 *
 *   MODLOADER_LOGDIR  — 日志目录绝对路径，插件要写日志就往这里写
 *   MODLOADER_MODNAME — 本插件所属 mod 的 name 字段，可能为空串
 */
#define MODLOADER_ENV_LOGDIR  L"MODLOADER_LOGDIR"
#define MODLOADER_ENV_MODNAME L"MODLOADER_MODNAME"
