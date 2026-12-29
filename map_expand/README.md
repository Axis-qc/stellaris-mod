# 银河与星系空间扩展
**Galaxy & Star System Space Expansion**

突破《群星》原版银河地图与星系内部空间的坐标范围限制，为更大规模的银河布局和星系结构提供更充足的空间。

### 功能介绍

**1. 银河地图坐标扩展**
- 原版坐标范围：±500
- 扩展后坐标范围：±1000
- 单轴坐标范围扩大至原来的 2 倍。

**2. 星系内部空间扩展**
- 原版最大直径：500
- 扩展后最大直径：10000
- 突破原版星系内部空间直径限制，为行星、恒星及其他天体提供更大的布局空间。

### 关于本 Mod

本 Mod 修改的是游戏实际使用的空间坐标范围，而不是简单缩放地图或放大天体模型。

银河地图与星系内部空间分别进行扩展，让游戏能够容纳更大范围的空间布局。

### 操作教程

1. 把本 Mod 文件夹根目录的 `version.dll` 复制到群星游戏根目录，与 `stellaris.exe` 同级。不复制这个文件，插件不会生效。
2. 在启动器里启用本 Mod。
3. 把本 Mod 排在加载顺序最下面。排在前面会导致战争迷雾无法正常清除。

### 源码位置

- 本 Mod 内容：https://github.com/Axis-qc/stellaris-mod/tree/main/map_expand
- 银河地图坐标扩展（br_render_domain.dll）：https://github.com/Axis-qc/stellaris-mod/blob/main/mod_loader/plugins/br_render_domain/br_render_domain.c
- 星系内部空间扩展（br_space_limit.dll）：https://github.com/Axis-qc/stellaris-mod/blob/main/mod_loader/plugins/br_space_limit/br_space_limit.c
- 代理 DLL 本体（version.dll）：https://github.com/Axis-qc/stellaris-mod/blob/main/mod_loader/src/version_proxy.c
- 插件加载器：https://github.com/Axis-qc/stellaris-mod/blob/main/mod_loader/src/loader.c
