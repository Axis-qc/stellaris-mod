# TODO


## 利维坦复苏冷却（2026-10-02 用户明确暂缓）

- [ ] 利维坦被摧毁后，当前是下一年年初直接补发，没有冷却。计划加固定冷却年数：需要新增 `lev_<TYPE>_revive_cooldown` 国家变量，摧毁时记账（`on_ship_destroyed_victim` 或年度检查里比对）、年度检查里做倒计时，冷却未满不补发。
  - 文件：`common/scripted_effects/lev_grant_effects.txt` 的 `lev_revive_one`
  - 前置问题：需要先确认「摧毁」能否可靠识别到具体是哪一只利维坦（舰船销毁钩子的作用域与舰种读取）。


## bio_ship（生物舰船组）兼容衍生问题（2026-08-25 排查发现）

- [ ] A. 星舰科技第一层门槛对齐：`tech_br_arkship_construction` 前置为 `OR(tech_cruisers, tech_harbingers)`（巡洋级），比原版方舟舰 `OR(tech_destroyers, tech_weavers)`（驱逐级）高一档。普通玩家需研究到巡洋才能解锁星舰工程学；bio 玩家需研究到 tech_harbingers。是否对齐原版门槛待定。
  - 文件：`common/technology/br_arkship_spinal_tech.txt` L21-26

- [ ] B. 探索奖励事件 bio 兼容：`events/reward_exploration_events.txt` 用 `has_technology = tech_titans/battleships/cruisers/destroyers` 做船型门控，bio 玩家这些科技永远 false → 泰坦/战列/巡洋/驱逐选项被 factor=0 排除，奖励船型锁死护卫级；且 `random_owned_design = { is_ship_size = battleship }` 对 bio 玩家找不到设计。需给 bio 玩家配 OR 生物科技替代（tech_weavers/harbingers/stingers）。
  - 文件：`events/reward_exploration_events.txt` L177-232

- [ ] C. 大逃杀/PVE 初始化 `give_technology = tech_corvettes` 对 bio 无效：`events/br_level_events.txt` L29-32，bio 玩家 potential 不满足，科技给了也不产生效果。bio 玩家靠生物舰船科技链造舰，影响小，是否处理待定。
  - 文件：`events/br_level_events.txt` L29-32


## 民生两层系统（并入自银河自由市场）

### 待实机确认

十五个 upkeep 块都没有 trigger。原版的多 upkeep 块全部带 trigger，没有裸多块先例；若引擎取最后一块而非累加，阶层层只有平民那三行生效。合成一个阶层缩放变量可同时规避这个风险。

国家层 upkeep 缺 is_ai = no，行星割让后 AI 照扣 upkeep 但拿不到 buff。

### 逆思潮代价

非平等思潮选平等档，精英与专家不满；平等思潮选阶层档，劳工与平民不满。代价用事件动态施加，按月读 has_ethic 判当前思潮。政策组的 potential 不写思潮限制，只写 is_ai = no，否则威权国家连选项都看不到。

### 发不起时降档

判定指标是资源满足率，不是账面 trade 余额。

降档逐星判断，首都星与边疆星财政不同，不要在国家层面统一降。降完后给玩家一个可见提示。

### 待定

平民层的消费已经由玩家人口维护费覆盖，最低保障要不要单独再给一条，没有结论。

稀有资源要不要接进民生，没有结论。

合金缺引擎消耗出口，当前挂在陆军建造速度上，等民间武装或其他消耗方补上再定。
