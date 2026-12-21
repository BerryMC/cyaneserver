# 原版一致性缺口清单

对照 Minecraft / Spigot 1.12.2 源码审计已实现部分的偏差。**每修完一条把状态改为 `已修` 并注明 commit**，不要删除条目（保留审计痕迹）。

- 审计基准：`build/rfg/minecraft-src/java/net/minecraft/`（Forge 反编译）+ `jars/spigot/spigot-1.12.2.jar`
- 严重度：**P0** = 数据丢失/玩家可见的破缺；**P1** = 机制与原版不同；**P2** = 数值/文本差异
- 状态：`待修` / `进行中` / `已修`

统计：**待修 39 条、已修 38 条、阻塞 1 条**（`python3 tools/vanilla_progress.py` 自动核对）。

---

## 已修（保留记录）

| ID | 内容 | commit |
|---|---|---|
| STORAGE-01 | 区块写 `LightPopulated=1` 但 SkyLight 全 0，Spigot 载入后全黑且永不重算 | `44e3c6f` |
| MOB-01 | `kHostileTypes={39,40,51}` 中 39/40 未注册，夜间只刷骷髅 | `44e3c6f` |
| NET-01 | SharedFlags 疾跑位写 `0x01`（=着火），应为 `setFlag(3)=0x08` | `44e3c6f` |
| NET-02 | 爆炸记录偏移用 `floor`，原版用 `(int)` 向零截断，负坐标偏 1 格 | `44e3c6f` |
| CONTAINER-01 | 容器窗口把物品拖到窗外直接删除（`slotClick(-999)` 应掉落） | `c0e94c5` |
| CMD-01 | `/op` `/deop` 要求 level 4，原版 3 | `44e3c6f` |
| CMD-02 | `/say` 无权限，原版 level 1 | `44e3c6f` |
| CMD-03 | `/kill` 无参不校验权限，原版整条 level 2 | `44e3c6f` |
| CMD-04 | `/gamemode c`/`1` 静默失败（命令层认简写、执行层只认全名） | `44e3c6f` |
| CMD-05 | `/time set -1` 生效；`query day` 文本；`/seed` 方括号；`/deop` 文本 | `44e3c6f` |
| COMBAT-01 | 玩家无受伤无敌帧，围殴伤害成倍叠加 | `44e3c6f` |
| CONTAINER-02 | `slot_click` 补齐 mode 2/3/4/6（换位/复制/丢弃/收集） | `4329bdd` |
| CONTAINER-03 | QUICK_CRAFT 拖拽状态机（开始/加槽/结束，均分与每槽一个） | `4329bdd` |
| CONTAINER-04 | 背包窗口改用同一 `slot_click`，mode 0..6 全部生效 | `4329bdd` |
| CONTAINER-05 | 创造 CLONE 改为从服务端槽复制并限 64，不再采信客户端 count | `4329bdd` |
| CONTAINER-06 | ConfirmTransaction 改用 slotClick 返回值（含数量）比对 | `4329bdd` |
| CONTAINER-07 | 容器→背包 QUICK_MOVE 改为 reverse（从热区栏末尾往前填） | `4329bdd` |
| CONTAINER-08 | 容器装满时余量留在源槽，不再继续在背包内搬动 | `4329bdd` |
| LOOT-01 | 未知条件改为恒假（不再当成满足）；新增 entity_properties(on_fire) | `21d956b` |
| LOOT-02 | `set_damage` 独立 Kind + `item::max_damage` 表，按比例磨损 | `21d956b` |
| LOOT-04 | 空池保留（仍消耗 rolls 随机数） | `21d956b` |
| LOOT-05 | `set_count` 不截断，按堆叠上限拆堆 | `21d956b` |
| LOOT-06 | `killed_by_player` 支持 `inverse` | `21d956b` |
| SYS-01 | 天气状态 + `updateWeatherBody` 周期 + ChangeGameState 1/2/7/8；`/weather` 实装 | `d54bb8d` |
| SYS-02 | `/difficulty` 实装 + ServerDifficulty 广播 + 和平清除敌对生物 | `d54bb8d` |
| SYS-03a | **GameRules 类型被 level.dat 加载降级成 String**（已修，`loadFromNBT` 不 clear） | `e87b27a` |
| SYS-03b | `/gamerule` 实装（列表/查询/设置/布尔校验/未知规则） | `e87b27a` |
| SYS-03c | `keepInventory` 接入死亡掉落；`doMobSpawning` 接入自然刷怪 | `e87b27a` |
| SYS-03d | `reducedDebugInfo` 变化广播 EntityStatus 22/23 | `e87b27a` |
| CONTAINER-09 | 盔甲自动装备 + 盾牌进副手（`item::equipment_slot`，分支顺序同原版） | `b2aa085` |
| CONTAINER-10 | THROW 前置（光标须为空）与 -999 右键只丢 1 个 | `b2aa085` |
| CONTAINER-11 | 熔炉窗口把物品拖到窗外直接删除（同 CONTAINER-01 根因） | `b2aa085` |
| COMBAT-02 | 攻击冷却 `damage *= 0.2 + f2²*0.8` + `item::attack_speed` 表 | `b2aa085` |
| AI-01 | `door_open` 不再被排除出 seen 集合（可穿过开着的门）+ `can_enter_doors_` 开关 | `d5bb6ac` |
| AI-02 | 生物上台阶 0.6 + `EntityMoveHelper` 起跳条件与 0.42 初速 | `d5bb6ac` |
| AI-04 | 苦力怕引信 3 格起爆 / 7 格维持，且不再要求视线 | `d5bb6ac` |
| AI-03 | 经验球物理（0.98 摩擦/-0.9 反弹）、8 格吸附、6000 tick 寿命 | `5180473` |

---

## P0 — 数据丢失 / 玩家可见的破缺

| ID | 区域 | 位置 | 原版参照 | 问题 | 状态 |
|---|---|---|---|---|---|
| LOOT-03 | 战利品 | `loot_table.hpp` 注册表 | `SetNBT` | `enchant_randomly` / `enchant_with_levels` 已生效（附魔表 + ItemStack 附魔载荷已补齐）；`set_nbt` 仍为 Noop（缺完整 ItemStack NBT） | 基本完成 |
| COMBAT-03 | 战斗 | `combat_rules.hpp` | `EntityPlayer.java:1396-1500` | 爆击/疾跑击退/横扫全部实现（含音效），fallDistance 与逐 tick 位移由移动包维护 | 已修 `977c48c` |
| AI-11 | 经验球 | `src/net/xp_orb.cpp` | `EntityXPOrb.java:239`、`EntityPlayer.java` | 拾取冷却 xpCooldown 已实现（拾取置 2、每 tick 递减，同周期每人只吃一个）；新增 xp_orbs_respect_pickup_cooldown | 已修 |
| SYS-03e | 规则 | `server.cpp` | `GameRules.java` | doTileDrops / doMobLoot / mobGriefing 已接线；其余 13 条对应的功能尚未实现 | 部分 `c055ece` |
| GEN-01 | 群系 | `gen_layer_chain.hpp` | `GenLayer.java:22-88` | 19 个 GenLayer 全部实现，且 `ChunkGeneratorOverworld` 的四处群系查询已切到链上（`5991005`） | 已修 `5991005` |
  Hills 已于 `9f74c79` 完成。仍缺 BiomeEdge / Shore，卡在尚未建模的机制上：
  · **变异体表**：`Biome.getMutationForBiome(id)` = `fromId(id + 128)`，但只有部分群系有变异体，
    需要在表里标明"无变异"以复现原版返回 null 的分支
  · **群系类等价**：`GenLayer.biomesEqualOrMesaPlateau` 用 `getBiomeClass()` 比较，
    即同一 Java 类视为等价（desert 与 desert_hills 不同类，但 mesa_rock/mesa_clear_rock 同类等价），
    需要一张"类族"表才能忠实实现
  · BiomeEdge 还需要**温度类别表**：邻居谓词 `b(a,b)` 在群系类不等价时，
    退化为比较 `getTempCategory()`，且 MEDIUM 与任何类别都算匹配
  · Shore 另需 `c(int)`/`d(int)` 两个谓词与丛林特例、`Biome.getBiome` 映射、WorldType 分支，以及把生成器从自创 sin/cos 气候函数切到 GenLayer 链 | 进行中 |
| GEN-02 | 装饰 | `world.hpp` populate 级联 | `Chunk.java:1041-1070` | 完成：`terrain_populated` 标志、四向级联、矿脉/装饰移入 populate、原版种子派生、写穿邻区块、首次访问铺 3×3 生成半径。特征本身仍按局部坐标生成，跨边界靠 spill 回调（`5302201`/第 3 步） | 已修 |
| GEN-03 | 结构 | `gen_target.hpp` / `gen_dungeon.hpp` / `gen_desert_well.hpp` | `MapGenStructure` 全家族 | 已完成：散落结构放置判定、`StructureBoundingBox` 相交、地牢（开凿，缺箱子/刷怪笼）、沙漠水井。**仍缺**：矿井/要塞/神殿/海底神殿/府邸/下界要塞/末地城/村庄，以及地牢的箱子与刷怪笼 | 进行中 |

---

## P1 — 机制与原版不同

| ID | 区域 | 位置 | 原版参照 | 问题 | 状态 |
|---|---|---|---|---|---|


| AI-05 | 目标 | `mob_manager.cpp` | `EntityAITarget.shouldContinueExecuting` | 已按原版重写：超距立即放弃；范围内看不见累计 unseenTicks（>60 放弃）；看得见清零；新目标需 canEntityBeSeen | 已修 `882ef76` |
| AI-06 | 近战 | `mob_manager.cpp` | `EntityAIAttackMelee` | 挥击不再要求视线 | 已修 `6291733` |
| AI-07 | 骷髅 | `mob_manager.cpp` | `AbstractSkeleton.java:49` | 射箭冷却 20；取消飞行中箭的 100 tick 自毁 | 已修 `20869e4` |
| AI-08 | 动物 | `mob_manager.cpp` | `EntitySheep.onSheared` | 爱心 600；羊毛 1+rand(3) 且带颜色。仍缺繁殖/幼崽 | 部分 `fdde09b` |
| AI-09 | 掉落 | `mob_manager.cpp` | `EntityLivingBase.java:435` | 经验只在 recentlyHit>0 时掉落，且受 doMobLoot 门控 | 已修 `97df028` |
| AI-10 | 碰撞 | `blocks.hpp:186-250`、`physics.hpp:156-170` | `getCollisionBoundingBox` | 碰撞体按整格，半砖/楼梯/耕地/灵魂沙都当满方块 | 待修 |
| CMD-06 | 命令 | `command.cpp:380-431` | `EntitySelector.java:44`、`CommandHandler.java:69-91` | 无选择器参数（`type=/name=/r=/dx=/team=/score_*`）与多实体展开 | 待修 |
| CMD-07 | 命令 | `command.cpp:554-564` | `CommandGive.java:56-72` | `/give` 数量 clamp 1..64、忽略 dataTag、反馈用注册名 | 待修 |
| CMD-08 | 命令 | `command.cpp:582-596` | `CommandClearInventory.java:173-221` | `/clear` 忽略 item/data/maxCount，无“只统计”模式 | 待修 |
| CMD-09 | 命令 | `command.cpp:292-298` | `CommandTP.java:76-81`、`CommandBase.java:454-505` | `/tp` 不支持 `~` 相对坐标、无 ±30000000/±4096 校验、无 yaw/pitch | 待修 |
| CMD-10 | 命令 | `command.cpp:241-253` | `CommandGameMode.java:54-68` | 缺 `gameMode.changed` 通知（改别人模式时对方收不到）；success 文本发给本人（原版不发） | 待修 |
| CMD-11 | 命令 | `command.cpp:646-651` | `CommandSaveAll.java:215-231` | `/save-all` 忽略 `flush`（无 fsync） | 待修 |
| CMD-12 | 命令 | `command.cpp:270-277` | `CommandDefaultGameMode.java:195-205` | `/defaultgamemode` 只发消息，不改默认模式 | 待修 |
| SYS-04 | 边界 | `world_border.hpp` | `WorldBorder.java`、`CommandWorldBorder.java` | 死代码，从未接入；`SPacketWorldBorder` 无发送点 | 待修 |
| SYS-05 | Boss | `boss_info.hpp` | `BossInfoServer.java:148-263` | 死代码；`BossBar(0x0C)` 无发送点；用 entity id 而非 UUID | 待修 |
| SYS-06 | 刷怪 | `mob_manager.cpp:1071-1166` | `WorldEntitySpawner.java:34-118` | 周期 200 vs 每 tick + 400 tick 成群；上限“全局 5” vs 70×区块/289；只在地表；亮度硬阈值 | 待修 |

---

## P2 — 数值 / 文本差异

| ID | 区域 | 位置 | 原版参照 | 问题 | 状态 |
|---|---|---|---|---|---|
| GEN-04 | 群系表 | `biome.hpp:37,39,47,48` | `Biome.java:567,571,584,585` | stone_beach 高度变化 0.3（应 0.8）；jungle base 0.125（应 0.1）；id 38/39 名称与高度错位 | 待修 |
| GEN-05 | 装饰次数 | `chunk_generator.hpp:429-469` | `BiomeJungle/Savanna/Taiga/Forest` | 丛林树 12（应 50）、草 12（应 25）；草原草 8（应 20）；深色森林应 `-999` | 待修 |
| GEN-06 | 花草 | `vegetation.hpp:34` | `WorldGenFlowers.java:27` | 16 次（应 64），且只认 grass 不认泥土/灰化土 | 待修 |
| GEN-07 | 矿脉 | `feature/ores.hpp` | `WorldGenMinable.java:34-37` | 已改为世界坐标 + 中心 +8，并按原版跨区块写入（读取仅本区块） | 已修 |
| GEN-08 | 湖 | `chunk_generator.hpp:389-409` | `ChunkGeneratorOverworld.java:439-459` | 熔岩湖 1/80（应 1/8）；水湖 y 固定扫描、缺 desert_hills 排除、坐标缺 +8 | 待修 |
| GEN-09 | 泉 | `chunk_generator.hpp` | `BiomeDecorator.java:352-366` | 抽取顺序与范围逐项对齐：水泉 nextInt(16)+8 / nextInt(248)+8 / nextInt(i17)；熔岩泉 nextInt(16)+8 / nextInt(nextInt(nextInt(240)+8)+8)；改为世界坐标 | 已修 |
| GEN-10 | 洞穴 | `map_gen.hpp:211-237` | `MapGenCaves.java:203-220,326-360` | `digBlock` 白名单缺 159/172/110，缺“上方非水”与 `foundTop` 复原 | 待修 |
| GEN-11 | 下界洞 | `map_gen.hpp:289-314` | `MapGenCavesHell.java:43,112,126-146` | 缺 `nextInt(6)==0`→0.92 分支、缺岩浆检测、`y≤31` 自创填岩浆（原版只放空气） | 待修 |
| GEN-12 | 地表 | `chunk_generator.hpp:279-282` | `Biome.java:330-340,361-365` | 缺“沙→砂岩”续接、缺冷群系 ICE/WATER 分支、噪声源单层而非 4 层 | 待修 |
| GEN-13 | 装饰缺失 | `chunk_generator.hpp` | `BiomeDecorator.java:131-152,210-330` | 无沙盘/黏土盘/砾石盘、枯木、蘑菇、藤蔓、西瓜、双高草 | 待修 |
| GEN-14 | 超平坦 | `dim_generators.hpp:19-34` | `ChunkGeneratorFlat.java:108-137` | 不设 seaLevel、不写群系、无装饰与结构 | 待修 |
| NET-03 | 协议 | `connection_login.cpp:172` | `SPacketJoinGame.java:69-76` | 缺 hardcore 位（`gameType | 8`） | 待修 |
| NET-04 | 协议 | `connection_login.cpp` | `SPacketJoinGame.java:69-76` | JoinGame 的 difficulty 改为发世界难度（新增 ConnectionContext::difficulty），reducedDebugInfo 改为发同名 gamerule | 已修 |
| NET-05 | 协议 | `chunk_codec.hpp:18-24,69-75` | `BlockStateContainer.java:44-56` | palette>256 时仍写调色板前缀（应切全局调色板、无前缀） | 待修 |
| NET-06 | 协议 | `packet_writers.hpp:173-175` | `SPacketSoundEffect.java:32-34` | 音效坐标量化到方块中心（原版用精确位置） | 待修 |
| NET-07 | 协议 | `play_fields.hpp:43` | `SoundCategory.java:11-20` | 所有音效都用 BLOCKS(4)；生物应 HOSTILE(5)、玩家应 PLAYER(7) | 待修 |
| CMD-13 | 文本 | `command.cpp` 多处 | `en_us.lang` | usage 缺 `Usage: ` 前缀；`Unknown command` 文案；权限句多句号；`/help` 硬编码假列表 | 待修 |
| SYS-07 | 状态 | `status.cpp:14-23` | `MinecraftServer.java:747-758` | 玩家列表 JSON 缺 `players.sample` | 待修 |

---

## 本轮（多 agent 并行）完成

| 子系统 | 文件 | 状态 |
|---|---|---|
| 命令补全 | `src/game/command.cpp`（1024 → 4600 行） | 57+ 条原版命令：xp/effect/summon/setblock/fill/tellraw/me/kick/ban/whitelist/worldborder/particle/playsound/stopsound/title/trigger/spreadplayers/replaceitem/entitydata/blockdata/testfor*/clone/compare/stats/debug/locate/function/reload/scoreboard |
| 耐久 | `item/durability.hpp` | unbreaking、mending、挖方块/攻击/护甲受击消耗、破损处理 |
| 铁砧 | `item/anvil.hpp` + `connection_anvil.cpp` | 修复/合并/重命名、Too Expensive、MC\|ItemName 改名通道 |
| 药水 | `item/potion.hpp`（833 行） | MobEffect 全表、PotionType 全表、CustomPotionEffects NBT |
| 酿造 | `net/brewing_store.hpp` + `connection_brewing.cpp` | 配方表、400 tick 进度、烈焰粉燃料、窗口属性 |
| 计分板 | `game/scoreboard.hpp/cpp`（1485 行） | objectives/scores/teams/displaySlots、getSortedScores、存档 NBT |
| 生物 | `mob_types.hpp` / `mob_manager.cpp` | 女巫（投掷药水、魔法减伤 ×0.15）、潜影贝（peek 状态机、关闭免疫箭矢）、村民（职业/交易表） |
| 刷怪笼 | `world/spawner.hpp` | MobSpawnerBaseLogic 逐行转写（延迟区间、玩家范围、同类上限、落点公式） |
| ItemStack NBT | `item/item_stack.hpp` + `loot_*` | 通用 NBT 载荷、深度比较、set_nbt 的 mergeNbt |
| 药水效果下发 | `connection_effect.cpp` | SPacketEntityEffect/RemoveEntityEffect |
| 经验等级 | `player_hub.hpp` + `/xp <n>L` | 直接增减等级并同步 |

顺带修掉的既有 bug：
- 命令表漏了 weather/whitelist/worldborder/xp 四条（分派里有、表里没有 → "Unknown command"）
- `/ti` 补全因新增 `/title` 需要两条；补全参数时 `args.size()-1` 下溢导致 `/kill ` 无候选
- `resolve_targets` 的"找不到实体"文案写成裸 token，应为 `Entity 'x' cannot be found`
- `scoreboard players remove` 被误实现成"删除条目"（原版是减分，删除是 `reset`）
- `std::ranges::stable_sort` 在 ASan 下触发 alloc-dealloc-mismatch，改为"距离→原下标"全序排序

## 整类未实现（不在上表逐条列）

红石（线/中继器/比较器/活塞）、维度旅行（下界门/末地门）、计分板与 `CommandResultStats`、成就/进度、附魔与药水、`ItemStack` NBT 子系统、光照引擎、约 30 条原版命令（`/gamerule` `/worldborder` `/scoreboard` `/effect` `/xp` `/fill` `/setblock` `/summon` `/tellraw` `/me` `/kick` `/ban` …）、`MapGenRavine`。

---

## 修复顺序

1. **CONTAINER-02..06**（物品丢失/复制，最伤玩家，范围可控）
2. **LOOT-01..06**（掉落全错，集中在 loot 层）
3. **SYS-01/02/03**（天气/难度/规则接线，命令目前是空壳）
4. **COMBAT-02 + AI-01..04**（战斗与 AI 手感）
5. **GEN-01/02/03**（GenLayer 链 + populate + 结构，工作量最大，需要改生成架构）
6. **CMD-06..12**（选择器与命令补全）
7. 其余 P2

## 审计中排除的误报

- 「`replaceBiomeBlocks` 存在 x/z 转置 quirk」——**不成立**。按 `ChunkPrimer.getBlockIndex` 与 `NoiseGeneratorSimplex.add` 的填充序推导，群系索引、depth 索引、写入坐标三者在 `(j,i)` 上一致，只是写法绕。

## 已知偏差：地牢出现率

地牢已按原版接入 populate（`dungeonChance=8`，偏移 `+8`），但 8×8 区块
实测未出现苔石（地牢的唯一产物）。原因是原版开口判定要求四壁在房间高度上
恰好有 1..5 个两格高的空气开口，即必须有洞穴在此处穿过；我们的洞穴密度
比原版低，导致该条件几乎不满足。

已确认机制可用：dungeon_can_succeed_in_real_terrain 在真实地形上 4000 次直接
调用可以成功开凿，说明预检与开凿本身没有问题；稀疏发生在"开口条件"的命中率上。

量级推算：populate 每个区块 8 次尝试，8×8 区块共 512 次，实测 0 次成功，
而直接探测表明成功率低于 1/1000（原版约 1.5%）。差两个数量级。已逐行核对
MapGenCaves 的全部参数与算法，**均与原版一致**：
  · range = 8（MapGenCavesHell 为 10）
  · 条数 nextInt(nextInt(nextInt(15)+1)+1)，nextInt(7) != 0 → 0
  · 初值 nextInt(16) / nextInt(nextInt(120)+8) / 长 1.0+rand*6.0
  · 外层半径 0.5/1.5、pitch *= 0.92/0.7、f1 *= 0.9、f *= 0.75、正弦包络
  · 内层归一化椭圆 d10²+d8²<1、d9>-0.7、d10²+d9²+d8²<1
  · canReplaceBlock：stone/dirt/grass/sand/gravel/sandstone/red_sandstone/snow
因此稀疏不是洞穴算法造成的，嫌疑转向地形本身（岩层厚度/高度分布）。
实测数据（种子 424242）：
  · y∈[1,60) 的空气占比 0.69%（含洞穴，量级正常）
  · populate 中地牢成功 1 次 / 144 区块（1152 次尝试 ≈ 0.087%），原版约 1.5%
  · 直接对真实地形调用 generate_dungeon 可成功，说明逻辑无误
结论：地牢机制正确但出现率约为原版的 1/17，差距来自开口条件（需洞穴恰好
穿过四壁）在本地形下的命中率。已在 dungeons_generate_in_populate 里以
"144 区块至少 1 次"作为确定性回归基线。

在此之前不改开口判定——它是原版行为，不该为了"看起来有地牢"而放宽。

## 已知偏差：生物 AI 的随机源

`mob_manager.cpp` 里的 `rng()` 是未播种的全局 `mt19937`（`std::random_device` 初始化），
而原版 AI 的随机都取自 `world.rand`（由世界种子派生）。后果有两个：

1. 同一世界重放时生物行为不可复现；
2. 依赖生物游走的测试可能跨次运行不稳定（已遇到一次：僵尸绕出测试墙）。

已修：服务器在拿到世界种子后调用 `net::set_ai_rng_seed(seed)`，AI 随机源
与 world.rand 一样跟随世界种子；新增 mob_ai_is_reproducible_with_seeded_rng
验证同种子下 60 tick 后位置完全一致。

## GEN-03 的资产前提

模板类结构（村庄、林地府邸、末地城、化石、雪屋、海底废墟等）在原版里由
`data/structures/**.nbt` 模板驱动，本仓库不含这些资源文件（`vanilla/` 只有
反编译源码）。因此这些结构若要实现，需要先引入原版结构模板资产。

不依赖模板、可用代码生成的结构：废弃矿井、要塞、海底神殿、下界要塞、
地牢、沙漠水井——这些可以继续按现有方式逐个实现。

## 资产：已从原版 server.jar 提取

`assets/minecraft/` 下现有（由 `unzip jars/vanilla/server.jar 'assets/minecraft/*'` 得到）：

| 目录 | 数量 | 用途 |
|---|---|---|
| `recipes/` | 432 个 JSON | 合成配方，`CraftingRegistry::load_json_directory` 加载，全部命中 |
| `structures/` | 113 个 NBT | 结构模板（endcity / fossils / igloo / mansion） |

配方已完全切换到 JSON，支持 `crafting_shaped`（含水平镜像）与
`crafting_shapeless`，原料按 `(item, data)` 匹配、未指定 data 时为通配 32767，
多候选原料（`key` 为数组，最多 16 个）也已支持。

熔炼与燃料同为硬编码（`FurnaceRecipes` / `TileEntityFurnace`），已由
`tools/extract_furnace.py` 抽成 `furnace_table.hpp` + `furnace_fuel.hpp`：
82 条熔炼（含 16 色带釉陶瓦与鱼类循环）、13 条显式燃料，
以及 Material.WOOD 的 39 个方块、木质工具/门/船/弓等类型分支。
`config/furnace.toml` 已删除，配方系统不再依赖任何 TOML。

**结构模板读取器已实现**（`structure_template.hpp`）：
- `load(path)` 读 gzip NBT，解析 size / palette / blocks（对应 `Template.read`）
- `resolve_state()` 把 palette 的 (Name, Properties) 映射为 `id<<4|meta`：
  · 无属性 → meta 0
  · `color` → EnumDyeColor 的 metadata（16 色）
  · `variant` → 各方块枚举（planks / wooden_slab / stone_slab / stone_slab2）
  · `log` / `log2` → BlockPlanks 枚举（log2 减 4）再叠加 `axis` 位
  · 楼梯 `facing`+`half` → `(top?4:0) | (5 - facing 索引)`
  · `axis` → x=4 / z=8 / y=0
  · 无法识别的组合退回 meta 0
- 名字/id 表由 `tools/extract_block_states.py` 从源码生成（254 个方块）

**模板放置已实现**（`template_place.hpp`）：
- `transform_pos()` 逐行对应 `Template.transformedBlockPos`：先镜像后旋转
  （LEFT_RIGHT 翻 z、FRONT_BACK 翻 x；CW90=(−z,x)、CCW90=(z,−x)、180=(−x,−z)）
- `transformed_size()`：90/270 度交换 X/Z
- `transform_state()`：楼梯按 facing 旋转/镜像并保留上/下半位；
  带 axis 的柱体按旋转交换 X/Z 轴；其余方块 meta 不变
- `place()`：原点 + 变换后坐标写入目标，跳过 structure_block 与空气

**化石已完全接入**（`gen_fossil.hpp`）：`WorldGenFossils.generate` 逐行对照——
区块种子随机源 `getRandomWithSeed(987234911)`、8 组脊柱/头骨模板、
骨架 integrity 0.9 + 矿石覆盖 0.1、`getZeroPositionWithTransform` 对齐、
埋深 `max(top-15-rand(10), 10)`；沙漠(2/17)与沼泽(6/134) 按 1/64 触发
（接在 `generate_decorations` 里）。实测 24×24 沙漠区块中能出现骨架。

**雪屋（igloo）已接入**（`gen_scattered.hpp`）：`MapGenScatteredFeature` 的
32 区块网格 + salt 14357617 判定起始点，冰原/冷针叶林触发；
`ComponentScatteredFeaturePieces.Igloo` 逐行对照——top 模板按
Rotation.values() 选朝向，50% 概率接 i = nextInt(8)+4 段 middle 纵向串联，
最后接 bottom；`connected_pos()` 对应 `Template.calculateConnectedPos`。

**沙漠神殿 / 丛林神庙 / 沼泽小屋已接入**：
`gen_desert_pyramid.hpp`、`gen_jungle_temple.hpp`、`gen_swamp_hut.hpp`，
逐个从 `ComponentScatteredFeaturePieces` 逐行转写。散落起始点按群系分派：
沙漠(2/17)→神殿、丛林(21/22)→神庙、冰原/冷针叶林(12/30)→雪屋。

**矿井 / 下界要塞 / 末地城已实现**：
- `gen_mineshaft.hpp`：Room/Corridor/Cross/Stairs 四种零件与完整生长逻辑，
  含 `canSpawnStructureAtCoords`（0.004 概率 + `nextInt(80) < max|chunk|`）；
  已接入主世界 populate
- `gen_nether_fortress.hpp`：14 种零件全实现，含权重淘汰与 112 格生长判定；
  仅在无下界维度时不会被调用
- `gen_end_city.hpp`：19 个模板组成的四类生成器（HOUSE_TOWER/TOWER/TOWER_BRIDGE/FAT_TOWER）
  与三层塔链；末地维度未实现，暂不接入

**已知偏差：结构放置的随机源与阶段**
原版把 `MapGenStructure.generate` 放在 `generateChunk` 阶段（洞穴/峡谷之后、装饰之前），
且各结构有自己的 `rand`；本项目在 `populate` 阶段用独立的 `structure_rand_` 跑结构，
装饰仍用 populate 的随机源。方块结果一致，但**跨结构的随机数序列与原版不同**，
因此同一 seed 下的结构布局不会与原版逐块对应。

**村庄 / 林地府邸 / 要塞已实现**：
- `gen_village.hpp`（2070 行）：StructureVillagePieces 全 12 类零件
  （水井/道路/各类房屋/农田/火把）、9 条权重的生长引擎、地形沉底、
  沙漠/热带草原/针叶林三套材质替换；已接入主世界（32 区块网格 + 群系过滤）
- `gen_woodland_mansion.hpp`（1728 行）：模板驱动的楼层网格 + 递归房间图，
  579 个组件、47 份模板、数据标记（箱子定向 + nextLong）
- `gen_stronghold.hpp`（1938 行）：12 种零件、权重表与 5 次重试、
  四种门、末地传送门框架（12 框架）

**选址逻辑已补齐**（`gen_structure_select.hpp`）：
- `mansion_start_chunk`：80 区块网格 + `World.setRandomSeed(..., 10387319)` 撒点 +
  半径 32 内全为黑森林（`areBiomesViable`）
- `stronghold_positions`：`generatePositions` 的 128 个环带位置
  （distance=32、spread=3 的递增逻辑、`findBiomePosition` 的 ±112 格搜索、
  环形角度与 `nextDouble` 抖动的顺序全部照抄）
- 两者都已接入主世界 populate，府邸与要塞会真实生成

**性能注意**：选址要采样大片区域，原先逐点调 `biome_at_block` 会重跑整条
GenLayer 链（实测 9ms/点，41 万次采样会让测试挂住）。现在用
`BiomeChain::biome_area()` 一次取回整块区域，调用方传 `AreaSampler`。

**下界与末地地形已改为原版实现**：
- `gen_hell_terrain.hpp`：7 个 `NoiseGeneratorOctaves`（16/16/8/4/4/10/16，构造顺序照抄）、
  `getHeights` 的 `cos(k*PI*6/17)*2` 密度曲线、`prepareHeights` 的四级插值、
  `buildSurfaces` 的表层与基岩分布；实测 0.71 ms/chunk
- `gen_end_terrain.hpp`：`NoiseGeneratorSimplex` 私有副本、`getIslandHeightValue`、
  3×33×3 高度场与三线性插值；子代理用 JDK 编译原版噪声类做 oracle，
  120 组 (seed, chunk) 逐方块 bit-identical
- 下界要塞已接进 `ChunkGeneratorHell`（prepareHeights → buildSurfaces → caves → bridge）

**末地城已接入**（`gen_end_placement.hpp`）：
`getYPosForStructure`（按朝向取四角、`findGroundBlockIdx` 取最小高度）、
`isIslandChunk`（`x²+z² > 4096` 且岛高 `>= 0`）、`canSpawnStructureAtCoords`
（20 区块网格 + salt 10387313 + 网格内两次 `nextInt(9)` 取平均 + `y >= 60`）。

**下界传送门（算法层）已实现**：
- `gen_portal_shape.hpp`：`BlockPortal.Size` 逐行转写（下探定底、两侧扩张、
  黑曜石整圈校验、宽 1..21 / 高 3..21 的限制、`portalBlockCount` 用于防止重复点亮），
  以及 `try_spawn_portal`（先试 X 轴再试 Z 轴）
- `gen_portal_travel.hpp`：`Teleporter.placeInExistingPortal`（±128 格按列扫描、
  取最近）与 `makePortal`（两轮净空搜索 + y=70 兜底 + 建 2×3 门框）
- 打火石点黑曜石已接通：`ItemFlintAndSteel` 的顺序（先 offset(face) 点火，
  再用 `try_spawn_portal` 点亮）

**维度切换已实现**：
- `World::set_hell_generator`：下界用独立生成器，区块只驻留内存（不写 region）
- `Server` 启动时创建下界 `World`，与主世界共用种子
- 连接侧：`dimension_`、`portal_cooldown_`、`switch_dimension()`（清空区块缓存 +
  发 Respawn）、`travel_through_portal()`（坐标 8:1 缩放 → `place_in_portal` →
  切维度 → 位置包 → 重发视距内区块）
- 站在传送门方块里即触发（对齐 `onEntityCollidedWithBlock`），落点后有 5 秒冷却

**下界存档已分维度**：下界是独立的兄弟目录 `<level-name>_nether`（**Spigot 布局**，
不是原版的 `world/DIM-1`；末地对应 `<level-name>_the_end`，见
`game::dimension_world_dir`），
与主世界互不覆盖；容器/熔炉/掉落物/生物 store 也按维度独立，
切换维度时连接的 `context_` 指针随之切换（否则下界开的箱子会写进主世界同坐标的容器）。

**末地维度已接入**：<level-name>_the_end 独立世界目录、独立的 World/store/
WorldPersistence，`set_end_generator` 用末地地形 + 末地城；
走进末地传送门（方块 id 119）会切到末地并在落点铺 5×5 黑曜石平台
（`Teleporter.placeInPortal` 的末地分支）。

三个维度的 level.dat 都会各写一份（Spigot 每个世界目录都有独立的 level.dat）。

**末地中央基座与返回门已实现**（`gen_end_podium.hpp`）：
`WorldGenEndPodium` 逐行转写（半径 3.5 的黑曜石/末地石台阶、中心 4 格黑曜石柱、
四根朝向火把、`activePortal` 时中心填末地传送门方块）。
末地 chunk (0,0) 附近生成时以 `active=false` 落地；`World::activate_end_exit_portal()`
重刷为激活态（供末影龙死亡后调用）。走进末地传送门方块会回到主世界出生点。

**末影龙已实现**（`world/dragon.hpp` + `net/boss_bar.hpp`）：
- `PhaseList` 11 个阶段的 `doLocalUpdate`（盘旋/俯冲/降落/起飞/栖息扫描/攻击/喷火/冲锋/垂死/悬停）
- `initPathPoints` 三圈 24 个盘旋点 + `neighbors` 位图 + A* `findPath`（PathHeap）
- 飞行移动逐行对应 `onLivingUpdate`（爬升钳制、转向限速、速度阻尼）
- 伤害规则：非头部 /4+min(d,1)；静止阶段箭矢 0 伤害；致死锁 1 血进 DYING；
  静止累计受伤超 25% 起飞
- 死亡序列 200 tick，经验总和恰为原版的 `i`（首杀 12000 / 复杀 500）
- Boss 血条（`SPacketUpdateBossInfo` 六种操作 + 标志位）
- 末地生成时自动在 (0,128,0) 放龙；击杀后激活返回门并放龙蛋

**末地水晶 / 龙息云 / 折跃门已实现**：
- `world/end_spikes.hpp`：10 根黑曜石柱（半径 42 一圈，半径 2+l/3、高度 76+l*3，
  l 为种子洗牌）、铁栏杆笼（guarded）、柱顶基岩；`generate_end_gateway` 折跃门
- `world/end_crystal.hpp`：水晶治疗（每 10 tick +1 血、32 格内最近）、
  摧毁规则（无敌/来自龙不处理，否则引爆半径 6）、治疗水晶被毁 → 头部 10 点爆炸伤害、
  龙息云（半径 3→7、持续 600、每 10 tick 结算）
- 水晶可被玩家攻击（`handle_play_use_entity` 非生物分支），摧毁后移除实体并引爆

**仍未实现**：龙息弹的飞行实体（现在直接落到目标点生成龙息云）、
末地水晶的光束渲染、`Teleporter.destinationCoordinateCache`、龙的重生序列
（需要 4 个水晶 + 200 tick 的 DragonSpawnManager）。

**战利品表已接线**（`loot_table.hpp` + `tools/extract_loot_tables.py`）：
- 从 `server.jar` 提取 82 张表到 `assets/minecraft/loot_tables`（配置键 `loot_table_dir`）
- 服务器启动载入全部表，三套维度的 `ContainerStore` 共享同一份只读表集
- 结构生成期通过 `gen::LootSinkScope`（作用域 sink）登记 `(pos, table, seed)`，
  seed 来自生成 RNG 的 `rand.nextLong()`（对齐 `TileEntityChest.setLootTable`）
- 首次打开箱子时按 `LootTable.fillInventory` 填充：
  `getEmptySlotsRandomized` + `shuffleItems`（含拆堆）+ `Collections.shuffle`
- 已接表：地牢 `simple_dungeon`、沙漠神殿 `desert_pyramid`、丛林神庙 `jungle_temple`、
  下界要塞 `nether_bridge`、要塞 `stronghold_corridor/crossing/library`、
  林地府邸 `woodland_mansion`、雪屋 `igloo_chest`、村庄铁匠铺 `village_blacksmith`、
  末地城 `end_city_treasure`

顺带修掉的三处既有 bug：
- `chest_state` 用 `EnumFacing.getHorizontalIndex()` 算箱子 meta，而 1.12.2
  `BlockChest.getMetaFromState` 是 `FACING.getIndex()`——只有 north 恰好相同，
  south/west/east 全部错位（府邸）
- 府邸的生产路径走 `TemplateStore` + `StoreModels`，拿不到 tile entity 的
  data marker，导致箱子/Mage/Warrior 都不落地；改为常驻 `MansionPack`
- 府邸与末地城的随机源只按世界种子初始化，同一世界所有结构（及其箱子种子）
  完全相同；补上 `MapGenStructure.generate` 的逐区块重播种
  （`gen::structure_seed(world_seed, chunk_x, chunk_z)`）

**附魔系统已实现**（`item/enchantment.hpp` + `item/enchant_random.hpp`）：
- `Enchantment.REGISTRY` 全 30 项（id 0..10 / 16..22 / 32..35 / 48..51 / 61..62 / 70..71），
  含 weight/rarity、maxLevel、`min = base + per*(l-1)`、`max = min + span`、宝藏标记
- `EnumEnchantmentType.canEnchantItem` 全 11 类 + 子类 canApply 覆盖
  （斧吃伤害类、剪刀吃效率、荆棘任意盔甲、耐久任意可损坏物品）
- `isCompatibleWith`：伤害类互斥、同类保护互斥（摔落保护例外）、
  精准采集↔时运、无限↔经验修补、冰霜行者↔深海探索者
- `buildEnchantmentList`（addRandomEnchantment）逐行转写：
  附魔能力修正 → 浮动 → `getEnchantmentDatas` → 加权挑选 → `nextInt(50) <= level` 迭代叠加
- `calcItemStackEnchantability`（附魔台三档等级）
- `ItemStack` 新增共享载荷 `ItemExtra`（shared_ptr，拷贝只加引用计数），
  网络 slot 的 `ench` NBT 双向读写；附魔物品不再堆叠
- 战利品表 `enchant_randomly` / `enchant_with_levels` 已从 Noop 转为真正生效
  （书会转成附魔书 403）

**附魔台已实现**（`item/enchant_table.hpp` + `src/net/connection_enchant.cpp`）：
- `ContainerEnchantment.onCraftMatrixChanged` 逐行转写：书架加成采样
  （3×3 相邻列、跳过中心、两格都须空气；正/对角方向的 half-step 采样点）、
  `xpSeed` 播种三档等级、`levels[i] < i+1 → 0`
- 窗口属性 0..9 全量下发（三档等级 / xpSeed&-16 / 附魔 id 提示 / 提示等级）
- 受理条件（青金石 ≥ id+1、等级 ≥ id+1 且 ≥ levels[id]、创造模式免）
- 施加附魔（书转附魔书 403、附魔后重掷 xpSeed、播 block.enchantment_table.use）
- 开窗/关窗/点击/Shift 移入的完整槽位映射（台面 2 格 + 背包 36 格）

**附魔效果已接**（`item/enchant_combat.hpp`）：
- 伤害类：锋利 `1 + max(0,lvl-1)*0.5`、亡灵杀手/节肢杀手 `lvl*2.5`（按生物类别）
- 保护类：按来源给权重（全 1×、火/爆炸/弹射 2×、摔落 3×），
  走 `CombatRules.getDamageAfterMagicAbsorb`（clamp 0..20，× (1-m/25)）
- 荆棘：`0.15*lvl` 概率反伤 `1+rand(4)`（>10 级为 `lvl-10`）
- 击退附魔 `+lvl*0.5`、火焰附加 `80*lvl` tick、横扫比例 `1-1/(lvl+1)`
- 效率：`speed += lvl²+1`（仅对有效工具）
- 生物掉落改走 `entities/*.json`（`killed_by_player` 由 `recentlyHit` 提供），
  内建 `MobType::drops` 降级为表缺失时的兜底

**仍未实现**：耐久消耗与耐久附魔/经验修补（当前工具根本不会掉耐久）；
铁砧（合并/命名/修复）；`set_nbt`（ItemStack 完整 NBT）；
水下呼吸/水下速掘/深海探索者/冰霜行者；
生物掉落仍走 `mob_types.hpp` 的内建表而非 `entities/*.json`；
矿车箱（`abandoned_mineshaft` 的 `EntityMinecartChest`）因缺矿车实体未接；
`structure_template.hpp` 的 `resolve_state` 不解析 chest 的 `facing` 属性
（雪屋/末地城模板箱朝向落到 meta 0）；
刷怪笼 TileEntity、村民/女巫/潜影贝实体。
纯代码生成的结构（地牢、沙漠水井、矿井、要塞等）不受此限制，可以继续做。
