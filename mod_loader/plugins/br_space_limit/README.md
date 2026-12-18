# br_space_limit

把群星星系内的可移动范围从 ±500 坐标放大到 ±10000 坐标。

星系内空间与银河大地图共用同一套坐标。银河是 1000×1000×10 的盒子，X/Y 各限 ±500（wiki Map modding 原文：`the map in Stellaris is a box 1000x1000x10. From -500 to 500 but in a Z direction only from -5 to 5`），setup_scenarios 各档 radius 最大 450、官方注释写 `should be less than 500`。这个盒子在引擎里写死，defines 没有对应项，只能改代码。

## 改哪一处

鼠标右键选点的唯一出口是 RVA `0x10660B0`（4.6.2 build 9281）。它把屏幕坐标反投影成世界坐标，返回前把算出的 X/Y 两轴各自独立夹到 ±50000000（定点 ×1e-5 即 ±500 坐标）。两轴独立处理，所以边界是正方形而不是圆。

```c
// 归一化屏幕坐标，反投影，除以相机缩放得定点坐标
local_a0 = (screenX*2)/viewportW - 1.0;
local_9c = 1.0 - (screenY*2)/viewportH;
FUN_141d1a8c0(this, &local_a0, &local_b8, &local_ac);

// 两轴各自夹取
if (lVar4 < -50000000)      local_88 = -50000000;
else if (50000000 < lVar4)  local_88 = 50000000;
```

四处立即数构成两组 XY，每组一上界一下界：

| RVA | 编码 | 作用 |
|---|---|---|
| `0x01066266` | `B8 80 F0 FA 02`（mov eax, 50000000） | X 上界 |
| `0x01066270` | `48 C7 C1 80 0F 05 FD`（mov rcx, -50000000） | X 下界 |
| `0x0106638A` | `B8 80 F0 FA 02` | Y 上界 |
| `0x01066394` | `48 C7 C1 80 0F 05 FD` | Y 下界 |

## 为什么改 69 处而不是 4 处

只改 `0x10660B0` 那 4 处，玩家右键四个方向都能突破，但脚本效果在新区域会失效：`set_location`、`create_ambient_object` 等接收坐标的效果仍会被夹回 ±500。所以同时放宽了其余坐标路径。

69 处的归属：

| 函数 RVA | 身份 | 处数 |
|---|---|---|
| `0x3E1990` | `SmoothClampToLimits`，只被 `effect_impl_spawn_system.cpp` 调用，管 spawn_system/move_system | 6 |
| `0x9D01D0` | 纯坐标钳制 L1 | 1 |
| `0xA88360` | `galaxy_generator.cpp` 银河生成 | 8 |
| `0xA89D30` | 银河生成辅助（为对象找位置） | 10 |
| `0xA9A800` | 坐标夹取，操作 `+0x4D0` / `+0x4D8` | 10 |
| `0xA9AC90` | 坐标夹取，操作 `+0x10` / `+0x18` | 10 |
| `0x186B5A0` | `effect_impl.cpp` 的 `set_location` | 5 |
| `0x1896DF0` | `create_ambient_object` 的坐标参数 | 4 |
| `0x10660B0` | 屏幕坐标反投影后的夹取，**玩家选点的唯一出口** | 4 |
| `0x19631B0` | 坐标拷贝加夹取 | 8 |

函数名是 Ghidra 的 `FUN_xxx`，身份靠反编译里的 `.cpp` 路径与日志字符串判定。

## 参数

| 项 | 值 | 说明 |
|---|---|---|
| `COORD_SCALE` | 100000 | 1 坐标 = 100000 定点值 |
| `OLD_LIMIT` | 50000000 | 原版夹取阈值，写入前用它校验目标位置 |
| `TARGET_LIMIT` | 10000 | 目标上限，坐标单位 |
| 实际写入的定点值 | 1000000000 | `TARGET_LIMIT × COORD_SCALE` |
| 补丁处数 | 69 | `g_sites[]` 的长度 |

`TARGET_LIMIT` 的语义是每轴半径，所以实际范围是 20000×20000 的正方形，不是 10000 边长。

安全上限：`ClampToSystemBoundary` 判越界时算 `x²+y²` 用 int64 存。当前 1e9 定点值时两轴平方和约 2×10^18，占 2^63（9.22×10^18）的 21.7%。理论上限 `sqrt(2^63/2) ÷ 1e5 ≈ 21474` 坐标，超过会溢出回绕。

另一个隐性限制是浮点精度：引擎若有用 float32 存坐标的地方，1e9 时分辨率只剩约 60 单位，极端放大下可能出现物体抖动。

## 实现要点

补丁表存的是 PE 映像 RVA（已含 `.text` 的 `VirtualAddress` 0x1000），而 `text_start` 已指向节起点，读写得用 `text_start + (rva - text->VirtualAddress)`。直接加 `rva` 会整体错位一个节偏移，读到无关字节，54 处全部 SKIP 且日志里的「当前值」是 `-1709929144` 这类数字。

每处在写入前先读当前 imm32 与 `OLD_LIMIT` 比对，不等就跳过并记日志。这样游戏版本变化、地址失效都不会改坏内存，只在日志里留 SKIP 记录。

改完 `FlushInstructionCache` 并还原内存页属性。

日志写在 `%USERPROFILE%\Documents\Paradox Interactive\Stellaris\logs\br_space_limit.log`，正常输出：

```
START    目标上限=±10000（定点值 ±1000000000），待改 69 处
RESULT   改写 69 处，跳过 0 处，共 69 处，±50000000 -> ±1000000000
DONE
```

## 游戏更新后怎么重定位

1. 用 `br_space_probe\find_pairs.exe` 扫新 exe，列出所有 `±50000000` 的 `cmp`/`mov` 位置
2. 用 Ghidra 反编译 `0x10660B0` 附近的函数，确认屏幕坐标反投影逻辑还在
3. 按上文九个函数的身份重新筛出坐标路径，更新 `g_sites[]`
4. 离线校验：逐处读文件字节，确认等于 `±50000000`
5. 进游戏测四个方向

反编译工程与脚本的位置见 `rea-work/`（Ghidra 工程 1.6 GB，脚本 `DumpAll.java` / `DecompByAddr.java` 等）。

## 实测记录

| 版本 | 处数 | 结果 |
|---|---|---|
| 初版（RVA 偏移 bug） | 54 | 改写 0 处，全部 SKIP |
| 修复偏移后 | 54 | 两个方向突破，两个方向仍受限 |
| 补全编码形式 | 118 | 四个方向全部突破 |
| 精简到坐标路径 | 65 | 四个方向全部受限 |
| 加回 `0x10660B0` | 69 | 四个方向全部突破 |

65 处那版全部受限，说明 `0xF5FA30`、`0x10660B0` 里的夹取才是玩家路径必经的。`0xE5FA30` 加回后无变化，判定为无关（它的字符串是 `.ai_weight` 与 `component_template.`，属组件或 AI 权重逻辑）。

## 边界

只对 4.6.2 build 9281 验证过。`g_sites[]` 里的 RVA 是这一版的硬编码值，换版本必须重扫。

`±50000000` 这个常量被多个系统复用，同一批里还有存档、读档、MD5、mod 管理等无关用途。本插件只改坐标路径，不动那些。
