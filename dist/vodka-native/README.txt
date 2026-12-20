Training Rate v1.2.2 — GTA VI 1.0.2.1 (Xbox Series) / VODKA native mod
训练属性获取倍率 + 力量/有氧不衰退开关
Progress multipliers + optional Strength/Cardio no-decay toggle
====================================================================

中文说明 (Chinese)
--------------------------------------------------------------------

功能：
- 自定义 Strength（最大生命值）/ Cardio（最大体力）/ Focus（专注）的训练进度倍率。
- [features] no_decay = true 时，Strength / Cardio 即使长期不训练也不会掉进度、
  掉等级或掉最大生命值/体力。Focus 在原版不会衰退，不受此开关影响。
- 仅支持 GTA VI Xbox Series 1.0.2.1；仅单人离线；不包含游戏文件。

安装：
重要：正确的安装位置是 VODKA 安装目录下的 mods 子文件夹（例如 D:\vodka\mods），
不是 VODKA 根目录（例如 D:\vodka）。把本文件夹（README.txt 和 TrainingRate.asi
所在的这一层）里的全部文件直接复制到这个 mods 文件夹。
不要在 mods 里多保留一层 TrainingRate-VODKA-native 子文件夹，也不要放进 VODKA 根目录。
1. 关闭游戏和 VODKA 启动器。
2. 把本文件夹里的全部文件（TrainingRate.asi、TrainingRate.ini、ViceHook.dll 和
   许可证文件等）直接复制到 VODKA 安装目录下的 mods 模组文件夹（例如 D:\vodka\mods；
   也就是启动器 Mods 页显示的“模组文件夹”）。如果解压后多了一层
   TrainingRate-VODKA-native 文件夹，请进去复制里面的文件，不要复制外层文件夹。
3. 重新启动 VODKA，确认 Mods 页的“原生模组”开关是打开的，然后启动游戏。
   ViceHook-LICENSE.txt 和 ViceHook-NOTICE.md 也请一起保留。
   如果 mods 里已有 ViceHook.dll（例如装过 Kerosene），只保留一个。

   放好后的目录结构应该是这样：
       D:\vodka\mods\
       ├─ TrainingRate.asi
       ├─ TrainingRate.ini
       ├─ ViceHook.dll
       ├─ ViceHook-LICENSE.txt
       ├─ ViceHook-NOTICE.md
       └─ ...

配置（TrainingRate.ini）：
    [rates]
    health = 2.0      ; Strength -> 最大生命值（力量）
    stamina = 2.0     ; Cardio   -> 最大体力（跑步机等有氧）
    focus = 2.0       ; Focus    -> 专注 / 慢动作瞄准

    [features]
    no_decay = true   ; true = 力量/有氧不衰退；false = 游戏原版

1.0 = 原版获取速度，2.0 = 两倍，范围 1.0 ~ 20.0。改完保存约 1 秒内自动重读，
不用重启游戏。别名：strength = health，cardio = stamina；也支持 [jason] /
[lucia] 分角色覆盖，没写的键继承 [rates]。
一次原本 +10% 的训练，倍率为 2.0 时会显示并计入 +20%。

no_decay 的作用：
游戏里 Focus 本来就不会衰退；Strength/Cardio 有 workout window。错过窗口时，
游戏会清空当前级进度、扣一次已完成训练；次数扣成负数时降一级，并收回该级的
最大生命值/体力奖励。no_decay=true 时 mod 会把游戏自己的窗口到期计时器
（Strength 类型 1、Cardio 类型 0）和 Strength 未完成训练计时器（类型 5）的日期
推迟到远未来，让扣减分支不触发；正常休息、窗口与训练照常运行。高等级窗口关闭
时游戏可能把已完成次数 3→2，mod 会恢复上一份正常状态。
- 开启后 Fitness App 里 Strength/Cardio 的窗口倒计时会变得非常长（相当于一直
  开着），这是预期结果。
- 开启期间会自动生成 TrainingRate.timers.txt 记录计时器原日期，不要手动改。
- 把 no_decay 改回 false 后，约 1 秒内会把原日期写回并恢复游戏原生衰退。
- v1.2.1/v1.2.2 修复了游戏持续给窗口计时器累加时间时日期溢出的问题。

怎么看生效（ViceHook.log）：
    training-rate: initialized v1.2.2 (... game build 1794606036)
    training-rate: config loaded [rates] health=2.00 stamina=2.00 focus=5.00 | [features] no_decay=true
    training-rate: game image 0x... (build 1.0.2.1) - mod active
    training-rate: no-decay: Strength/Cardio decay guard active
    training-rate: no-decay: Lucia training timers readable (...)
    training-rate: FITNESS table key=0x072B3FF4 (Jason) type=3 (Focus) x5.00 thresholds [100,200,500] -> [20,40,100]
type 0=Cardio、1=Strength、3=Focus；thresholds 右边是改写后的阈值。
如果看到 timers not readable、could not write 或没有 no-decay 行，请附日志排查。

本 mod 代码 MIT；ViceHook.dll 为 MIT（附 ViceHook-LICENSE.txt / ViceHook-NOTICE.md）；
记录布局等公开研究来自 ACDevkit/Kerosene 与 letilav0/VISE（MIT，许可全文见
ThirdParty-Kerosene-LICENSE.txt 与 ThirdParty-VISE-LICENSE.txt）。
与 Rockstar Games、Take-Two 或 VODKA 无隶属关系；请使用正版游戏。


English
--------------------------------------------------------------------

What it does:
- Custom progress multipliers for Strength (max health), Cardio (max stamina)
  and Focus.
- With [features] no_decay = true, Strength and Cardio no longer lose progress,
  levels, or their max-health/max-stamina rewards when you stop training.
  Focus never decays in the base game and is not affected by this switch.
- GTA VI Xbox Series 1.0.2.1 only. Single-player offline only. No game files
  are included.

Installation:
Important: the correct destination is the mods subfolder inside your VODKA
installation (for example D:\vodka\mods), not the VODKA root folder (for
example D:\vodka). Copy all the files at this level (the folder containing
README.txt and TrainingRate.asi) directly into that mods folder.
Do not keep an extra TrainingRate-VODKA-native subfolder inside mods, and do
not put the files in the VODKA root folder.
1. Close the game and the VODKA launcher.
2. Copy all files from this folder (TrainingRate.asi, TrainingRate.ini,
   ViceHook.dll and the licence files) directly into the mods folder inside
   your VODKA installation (for example D:\vodka\mods). If your extractor
   produced an extra TrainingRate-VODKA-native folder, copy the files inside
   it instead, not the outer folder.
3. Restart VODKA, make sure the Native mods switch is on, then start the game.
   Keep ViceHook-LICENSE.txt and ViceHook-NOTICE.md with the files.
   If a ViceHook.dll already exists in mods (e.g. from Kerosene), keep only one.

   The resulting layout should look like this:
       D:\vodka\mods\
       ├─ TrainingRate.asi
       ├─ TrainingRate.ini
       ├─ ViceHook.dll
       ├─ ViceHook-LICENSE.txt
       ├─ ViceHook-NOTICE.md
       └─ ...

Configuration (TrainingRate.ini):
    [rates]
    health = 2.0      ; Strength -> maximum health
    stamina = 2.0     ; Cardio   -> maximum stamina
    focus = 2.0       ; Focus    -> Combat Focus / slow-motion aim

    [features]
    no_decay = true   ; true = Strength/Cardio never decay; false = vanilla

1.0 = normal gain, 2.0 = twice, allowed range 1.0-20.0. Saving the file reloads
it within about a second; no game restart is needed. Aliases: strength = health,
cardio = stamina. Optional [jason] / [lucia] sections override [rates].
An activity that normally gives +10% progress gives and displays +20% at 2.0.

What no_decay does:
Focus never decays. Strength and Cardio have a workout window; missing it makes
the game clear the current-level progress and subtract one completed workout.
If the count goes negative, the game drops a level and removes that level's
max-health/max-stamina reward. With no_decay = true, the mod moves the due dates
of the game's own window-close timers (Strength type 1, Cardio type 0) and the
Strength unfinished-workout timer (type 5) far into the future, so those
deduction branches do not fire. Rest, workout windows and normal training keep
working. At high levels the closing branch can cap completed workouts from 3
to 2; the mod restores the previous good state.
- While the switch is on, the Strength/Cardio workout-window countdown in the
  Fitness app looks extremely long (effectively always open). This is expected.
- TrainingRate.timers.txt is generated while the switch is on to remember the
  original timer dates. Do not edit it by hand.
- Setting no_decay to false writes the original dates back and restores vanilla
  decay within about a second.
- v1.2.1/v1.2.2 fix date overflow when the game keeps adding elapsed time to
  the window timers.

Checking the log (ViceHook.log):
    training-rate: initialized v1.2.2 (... game build 1794606036)
    training-rate: config loaded [rates] ... | [features] no_decay=true
    training-rate: game image 0x... (build 1.0.2.1) - mod active
    training-rate: no-decay: Strength/Cardio decay guard active
    training-rate: no-decay: Lucia training timers readable (...)
    training-rate: FITNESS table key=0x072B3FF4 (Jason) type=3 (Focus) x5.00 thresholds [100,200,500] -> [20,40,100]
Type 0 = Cardio, 1 = Strength, 3 = Focus. The right-hand thresholds are the
values after patching. If you see "timers not readable", "could not write" or
no no-decay lines, include the log when asking for help.

This mod's source is MIT. ViceHook.dll is MIT with ViceHook-LICENSE.txt and
ViceHook-NOTICE.md included. Record-layout research credits: ACDevkit/Kerosene
and letilav0/VISE (MIT); full licence texts are in ThirdParty-Kerosene-LICENSE.txt
and ThirdParty-VISE-LICENSE.txt. Not affiliated with Rockstar Games, Take-Two or VODKA.
Use a legitimate copy of the game.
