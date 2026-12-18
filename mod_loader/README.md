# stellaris-mod-loader

让已启用 mod 的 `plugins\` 目录里的 DLL 被加载进 Stellaris 进程。

把 `version.dll` 放进游戏根目录一次，之后加插件只需往 mod 里放 DLL，启用 mod 即生效。

## 安装

1. `version.dll` 复制到 `stellaris.exe` 同目录
2. 给某个 mod 加原生扩展：在该 mod 目录下建 `plugins\`，把 DLL 放进去
3. 启动游戏

日志：`%USERPROFILE%\Documents\Paradox Interactive\Stellaris\logs\mod_loader.log`

卸载：删掉 `version.dll`。

## 扫哪些 DLL

只扫每个已启用 mod 的 `<mod_path>\plugins\*.dll`，不扫 mod 根目录。

已启用 mod 列表来自 `<userdir>\dlc_load.json`（启动器的播放集）。顺序按数组顺序收集后按全路径字符序排序，保证多次启动一致。

## 插件

`plugins\` 下的 `.dll` 全部加载。要 loader 调初始化就导出 `ModPlugin_Init`：

```c
#include "plugin_api.h"

__declspec(dllexport) int __cdecl ModPlugin_Init(HMODULE self) {
    return 0;
}
```

不导出也加载，只是 loader 不调任何东西。适合自带代理逻辑、加载即生效的 DLL。

日志区分四种结果：

```
LOAD     ...\a.dll [mod] OK (init)                 有导出，调用成功
LOAD     ...\b.dll [mod] OK (no ModPlugin_Init)    无导出，仅加载
INITFAIL ...\c.dll [mod] rc=1                      有导出，返回非 0
CRASH    ...\d.dll [mod] (exception ..., dropped)  崩了，被拦下
```

`ModPlugin_Init` 在 loader 的 `DllMain` 里同步调用。可以 malloc、读文件、`LoadLibrary` 别的 DLL、起线程。不能调游戏引擎函数，那时引擎还没初始化。

loader 会设置两个环境变量供插件读取：

| 变量 | 内容 |
|---|---|
| `MODLOADER_LOGDIR` | 日志目录绝对路径 |
| `MODLOADER_MODNAME` | 本插件所属 mod 的 `name` 字段 |

### 加载时机的约束

如果插件自己在 `DllMain` 里装 `WinMain` hook、在主线程 detour 里做初始化（StellarisFTL Overhaul 就是这种），它必须在 `WinMain` 被调用之前进入进程。本 loader 在 `DllMain` 里同步加载完再返回，满足这个条件。加载时机不能推迟到 `WinMain` detour 之后，否则这类插件的 detour 永不触发，表现是加载成功但功能无效。

## 构建

```
build.bat
```

产物在 `build\`：`version.dll`、`probe.dll`、`crashprobe.dll`、`host.exe`。

需要 Visual Studio 2022 的 MSVC x64 工具集与 Windows SDK。`/MT` 静态链接，游戏目录不需要 VC 运行时。

构建脚本自己定位 MSVC 与 SDK 并设置 `INCLUDE` / `LIB` / `PATH`，不调 `vcvars64.bat`。

## 验证

不开游戏：

```
build\host.exe build\version.dll
```

在 `%TEMP%` 造假用户目录、假 `dlc_load.json`、两个假 mod 与假 `plugins\`，加载 `version.dll` 后校验 17 个转发导出、扫描链路、加载顺序、插件初始化。12 项断言，退出码 0 即全过。

开游戏：

`probe.dll` 放进任意已启用 mod 的 `plugins\`，加载后往 `mod_loader_probe.log` 写一行。

`crashprobe.dll` 故意写空指针验证崩溃兜底，预期结果是进程不死、日志出现 `CRASH ... plugin dropped`、排在后面的插件照常加载。验完删掉它。

## 边界

不做安全校验，任何人往 `plugins\` 放 DLL 都会被加载。

崩溃兜底只覆盖 `LoadLibraryExW` 与 `ModPlugin_Init` 这两处。插件自己起的线程之后崩、插件破坏堆或加载器状态、C++ 异常跨 DLL 边界，这些都拦不住。

加载后不 `FreeLibrary`，不支持热卸载。

只认 `stellaris.exe`。`MODLOADER_FORCE=1` 可强制，仅供测试。

sideload 方式，杀软可能报。

## 结构

```
src/loader.c              DllMain、用户目录、扫描、加载、SEH 兜底
src/loader.h
src/log.c/h               日志，UTF-8，线程安全，超 4 MB 轮转
src/version_proxy.c       17 个导出转发到系统 version.dll
src/plugin_api.h          插件约定
probe/probe.c             正常探针
probe/crashprobe.c        崩溃探针
test/host.c               离线验证器
scripts/gen_exports.ps1   生成 linker /EXPORT 别名列表
build.bat                 构建
```

## 常量

| 项 | 值 |
|---|---|
| `LOADER_MAX_MODS` | 256 |
| `LOADER_MAX_PLUGINS` | 128 |
| `LOADER_MAX_PATH` | 1024 |
| `LOADER_JSON_MAX` | 64 KB |
| `LOADER_MODFILE_MAX` | 16 KB |
| 日志轮转阈值 | 4 MB |

## 许可

MIT
