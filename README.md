我的群星mod合集
https://steamcommunity.com/workshop/filedetails/?id=2948655488

repairable Star Eater

更强的领袖

领袖培养小飞地

提高天灾触发倍率

ban掉合成女王 no Synthetic Queen

增加舰队指挥上限和海军上限

寰宇主宰

行政容量显示

帝国规模 科研修改 行政容量

禁止ai建造居住站

领袖等级图标（最高100级）

增加领袖等级上限

舰队阵型和防御平台（原版用）

血更厚的主宰

行星首府增加领袖容量（+1版）

行星首府增加领袖容量

舰队阵型以及防御平台阵型（6x 10x）

主宰强化

8x主宰

无限巨构法令

行星基地

真正の肃正协议

## 稀疏克隆：只检出自己负责的 mod

仓库内含多个 mod，完整克隆约 445 MB 的 .git 与 393 MB 检出内容，其中贴图（.dds）约 296 MB。只想改其中一个 mod 时用稀疏克隆，不必下载其余文件。

```bash
git clone --filter=blob:none --sparse https://github.com/Axis-qc/stellaris-mod.git
cd stellaris-mod
git sparse-checkout set stellaris_godie
```

`--sparse` 克隆后工作区只有 README 等根目录文件，`git sparse-checkout set` 指定要检出的目录。以 stellaris_godie 为例，克隆加检出合计约 43 MB、532 个文件。

目录名含空格或加号时直接写，不用转义：

```bash
git sparse-checkout set 'Special Effects Beautification'
git sparse-checkout set 'LX_+1'
```

已检出的目录会保留，追加另一个 mod 用 add：

```bash
git sparse-checkout add 8x
git sparse-checkout list
```

提交与推送跟普通克隆一样，远端为 origin/main，改完直接 commit、push 或开 PR。查看未检出的文件用 `git show HEAD:<别的mod>/<路径>`。

退回完整检出：

```bash
git sparse-checkout disable
```

该命令会把仓库其余文件全部拉回本地（约 440 MB），网络不稳时可能报 RPC failed 或 early EOF，重跑一次即可。

`--filter=blob:none` 依赖服务端支持，GitHub 支持；不加该参数的普通克隆是完整下载。sparse-checkout 只影响本地检出范围，不构成任何权限限制，改了别的目录照样推得上去。
