# Training Rate

**GTA VI 1.0.2.1 (Xbox Series) · VODKA native mod · 训练属性倍率 / 不衰退开关**  
**Progress multipliers & optional Strength/Cardio no-decay toggle**

> **中文**：自定义 Strength（生命值）/ Cardio（体力）/ Focus（专注）的训练进度获取倍率；可选的 `no_decay` 开关让 Strength、Cardio 在停止训练后也不会掉进度、掉等级或掉最大生命值/体力。
>
> **English**: Custom progress multipliers for Strength (max health), Cardio (max stamina), and Focus. The optional `no_decay` toggle keeps Strength and Cardio from losing progress, levels, or their max-health/stamina rewards when you stop working out. No VISE is required; single-player offline only.

**中文** | [English](#english)

---

## 中文

这是给 **Windows + VODKA + GTA VI 1.0.2.1（Xbox Series 版）** 用的原生 mod。**正确的安装位置是 VODKA 安装目录下的 mods 文件夹**（例如 `D:\vodka\mods`）：把压缩包解压后，把里面的文件直接放进这个 mods 文件夹。

- **不要**放进 VODKA 根目录（例如 `D:\vodka`）。
- **不要**在 mods 里再多套一层文件夹（不要变成 `D:\vodka\mods\TrainingRate-VODKA-native\TrainingRate.asi`）。

**不需要 VISE。**

- **属性获取倍率**：自定义 Strength、Cardio、Focus 的训练进度倍率。
- **不衰退开关**（v1.2.0+）：开启后，Strength（最大生命值）和 Cardio（最大体力）不会因为错过 workout window 或长期不训练而掉进度、掉等级、掉最大生命值/体力。Focus 在原版就不衰退。

> 仅支持 GTA VI Xbox Series **1.0.2.1**（构建号 `1794606036` / `0x6AF783D4`）。仅单人离线使用；不包含任何游戏文件。

### 安装

1. 打开本仓库的 **Releases**，下载 `TrainingRate-VODKA-native.zip`（也可以直接使用仓库里的 `dist/vodka-native/`）。
2. 解压后，把下面这些文件**直接**复制到 VODKA 安装目录下的 `mods` 模组文件夹（例如 `D:\vodka\mods`）：
   - `TrainingRate.asi`
   - `TrainingRate.ini`
   - `ViceHook.dll`
   - `ViceHook-LICENSE.txt`、`ViceHook-NOTICE.md`（许可要求保留）
   
   放好后的目录结构应该是这样（`D:\vodka\mods` 只是一例）：

   ```text
   D:\vodka\mods\
   ├─ TrainingRate.asi
   ├─ TrainingRate.ini
   ├─ ViceHook.dll
   ├─ ViceHook-LICENSE.txt
   ├─ ViceHook-NOTICE.md
   └─ ...
   ```

   不要在 `mods` 里保留外层 `TrainingRate-VODKA-native` 文件夹。也可以在 VODKA 启动器的 Mods 页面点“打开文件夹”，那里打开的就是正确的 `mods` 文件夹。
3. 重新启动 VODKA，确认 Mods 页的 **原生模组** 开关是打开的，然后启动游戏。

如果 `mods` 里已经有一个 `ViceHook.dll`（例如装过 Kerosene），**只保留一个**；其余文件照常放。不要同时安装 VISE 版和 VODKA 原生版。

游戏对脚本的版本号很敏感：版本不匹配时 mod 只会写日志并待机。

### 配置 `TrainingRate.ini`

配置文件在 `TrainingRate.asi` 同目录。默认内容：

```ini
[rates]
health = 2.0
stamina = 2.0
focus = 2.0

[features]
no_decay = true
```

- `health`：Strength（最大生命值）获取倍率；别名 `strength`
- `stamina`：Cardio（最大体力）获取倍率；别名 `cardio`
- `focus`：Focus（专注）获取倍率
- 倍率范围 `1.0` ~ `20.0`；`1.0` = 原版，低于 1 按 1 处理
- 可选按角色覆盖，未写的键继承 `[rates]`：

```ini
[jason]
health = 3.0

[lucia]
focus = 2.0
```

- `no_decay = true`：Strength / Cardio **不衰退**。`false` = 游戏原版锻炼窗口衰退机制。
- 改完保存即可，约 1 秒内自动重读，不用重启游戏；只影响之后重新计算的进度。
- 示例：一次原本 +10% 的训练，`stamina = 2.0` 时显示并计入 +20%。

#### `no_decay` 做了什么

游戏里 Focus 本来就不会掉；会掉的是 Strength（最大生命值）和 Cardio（最大体力）。错过 workout window 时，游戏会：

1. 清空当前级进度；
2. 扣掉一次已完成训练次数；
3. 次数扣成负数时降一级，并收回该级带来的最大生命值/体力。

`no_decay = true` 时，mod 会把游戏自己的窗口到期计时器（Strength 类型 1、Cardio 类型 0）和 Strength 未完成训练计时器（类型 5）的到期日期推迟到远未来，让上述扣减分支不触发；休息和下一轮窗口仍按游戏状态机工作，正常训练与升级不受影响。高等级窗口关闭时游戏可能把已完成次数 3→2，mod 会把上一份正常状态恢复回来。

开启期间 Fitness App 里 Strength/Cardio 的窗口倒计时会显示得非常长（相当于窗口一直开着），这是预期结果。关闭 `no_decay` 后 mod 会把原计时器日期写回，恢复游戏原版衰退。

`TrainingRate.timers.txt` 是 mod 自动生成的计时器保护状态文件（记录原日期），不要手动编辑。

### 怎么看是否生效

看 `mods` 文件夹里的 `ViceHook.log`。正常启动时应有：

```text
training-rate: initialized v1.2.2 (... game build 1794606036)
training-rate: config loaded [rates] ... | [features] no_decay=true
training-rate: FITNESS table found (N progress rows)
training-rate: no-decay: Strength/Cardio decay guard active
training-rate: no-decay: Lucia training timers readable (...)
training-rate: no-decay: Lucia Strength window close timer (type 1) deferred ... -> ...
```

倍率生效时会出现类似：

```text
training-rate: FITNESS table key=0x072B3FF4 (Jason) type=3 (Focus) x5.00 thresholds [100,200,500] -> [20,40,100]
```

如果看到 `FITNESS table ...` 但阈值没有变化，或 `no-decay: ... timers not readable` / `could not write`，请附上日志排查。

### 构建

需要 MSVC x64（VS 2022 Build Tools 的 `cl.exe`、`lib.exe`）。ViceHook SDK 头文件和库已放在 `vendor/vicehook/`。

```powershell
.\build.ps1 -SkipVise
```

会先编译并运行 `tests\test_core.cpp`（171 项检查），然后生成 `dist\vodka-native\TrainingRate.asi`。本项目只提供 VODKA 原生版本；旧的 VISE 变体（`src\plugin.cpp`、`dist\vise\`、`vmod_src\`）不再维护，也不会打进发布包。

### 许可与致谢

- 本 mod 源代码：MIT，见 [LICENSE](LICENSE)。
- `ViceHook.dll` 与 `vendor/vicehook/`：ViceHook（0x000NULL/vicehook，MIT），附 `ViceHook-LICENSE.txt` 与 `ViceHook-NOTICE.md`。
- `ScriptCharacterPhysique` 记录布局、story VM 锚点及训练奖励字段的公开研究来自 **ACDevkit/Kerosene** 与 **letilav0/VISE**（MIT），许可全文见 [vendor/kerosene-LICENSE](vendor/kerosene-LICENSE) 与 [vendor/vise-LICENSE](vendor/vise-LICENSE)。
- 具体的 1.0.2.1 FUNCTION 表 / 训练计时器 / 游戏脚本逻辑是在 GTA VI 1.0.2.1 的反编译脚本（LeonidaPedia 的 openrage 脚本清单）上分析的。

本 mod 与 Rockstar Games、Take-Two 或 VODKA 项目无隶属关系；请使用正版游戏。

---

## English

A native mod for **Windows + VODKA + GTA VI 1.0.2.1 (Xbox Series)**. **The correct destination is the mods folder inside your VODKA installation** (for example `D:\vodka\mods`): extract the archive and put its files directly into that mods folder.

- **Do not** put them in the VODKA root folder (for example `D:\vodka`).
- **Do not** add another subfolder inside mods (do not end up with `D:\vodka\mods\TrainingRate-VODKA-native\TrainingRate.asi`).

**No VISE is required.**

- **Progress multipliers**: customise how fast Strength, Cardio and Focus earn training progress.
- **No-decay toggle** (v1.2.0+): when enabled, Strength (max health) and Cardio (max stamina) no longer lose points, levels, or their max-health/max-stamina rewards because a workout window was missed or you stopped training. Focus never decays in the base game.

> Supports **GTA VI Xbox Series 1.0.2.1** only (build `1794606036` / `0x6AF783D4`). Single-player offline use only. No game files are included.

### Installation

1. Open **Releases** in this repository and download `TrainingRate-VODKA-native.zip` (or use `dist/vodka-native/` in the repository).
2. Extract the archive, then copy these files **directly** into the `mods` folder inside your VODKA installation (for example `D:\vodka\mods`):
   - `TrainingRate.asi`
   - `TrainingRate.ini`
   - `ViceHook.dll`
   - `ViceHook-LICENSE.txt`, `ViceHook-NOTICE.md` (required by the licence)

   The resulting layout should look like this (`D:\vodka\mods` is just an example):

   ```text
   D:\vodka\mods\
   ├─ TrainingRate.asi
   ├─ TrainingRate.ini
   ├─ ViceHook.dll
   ├─ ViceHook-LICENSE.txt
   ├─ ViceHook-NOTICE.md
   └─ ...
   ```

   Do not keep an extra `TrainingRate-VODKA-native` folder inside `mods`. You can also use VODKA launcher's Mods page "Open folder" button: it opens the correct `mods` folder.
3. Restart VODKA, make sure **Native mods** on the Mods page is enabled, then start the game.

If a `ViceHook.dll` already exists in `mods` (for example from Kerosene), keep **only one** copy. Do not install the old VISE variant together with the VODKA native version.

The game is strict about script versions: on a different build the mod only writes a log line and stays idle.

### Configuration — `TrainingRate.ini`

The file sits next to `TrainingRate.asi`. Default content:

```ini
[rates]
health = 2.0
stamina = 2.0
focus = 2.0

[features]
no_decay = true
```

- `health`: Strength (max health) progress multiplier; alias `strength`
- `stamina`: Cardio (max stamina) progress multiplier; alias `cardio`
- `focus`: Focus progress multiplier
- Range `1.0` – `20.0`; `1.0` = vanilla, values below 1 are treated as 1
- Optional per-character overrides; omitted keys inherit `[rates]`:

```ini
[jason]
health = 3.0

[lucia]
focus = 2.0
```

- `no_decay = true`: Strength / Cardio **do not decay**. `false` = the game's normal workout-window decay.
- Save the file and it is reloaded within about one second; no game restart is needed. Only progress calculated afterwards is affected.
- Example: an activity that normally gives +10% gives and displays +20% with `stamina = 2.0`.

#### What `no_decay` does

Focus never decays in the base game. What decays is Strength (max health) and Cardio (max stamina). When a workout window is missed, the game:

1. clears the current level's progress;
2. subtracts one completed workout;
3. if the workout count goes negative, drops one level and removes that level's max-health/max-stamina reward.

With `no_decay = true`, the mod moves the due dates of the game's own window-close timers (Strength type 1, Cardio type 0) and the Strength unfinished-workout timer (type 5) far into the future, so those deduction branches do not fire. Rest and the next window still work through the game's own state machine; normal training and level-ups are unaffected. If the high-level window-closing branch caps completed workouts from 3 to 2, the mod restores the previous good state.

While the toggle is on, the Strength/Cardio workout-window countdown in the Fitness app will look extremely long (effectively always open). This is expected. Turning `no_decay` off writes the original timer dates back and restores the vanilla decay behaviour.

`TrainingRate.timers.txt` is a small state file generated by the mod to remember the original timer dates. Do not edit it by hand.

### Checking that it works

Look at `ViceHook.log` in the `mods` folder. A normal start should show:

```text
training-rate: initialized v1.2.2 (... game build 1794606036)
training-rate: config loaded [rates] ... | [features] no_decay=true
training-rate: FITNESS table found (N progress rows)
training-rate: no-decay: Strength/Cardio decay guard active
training-rate: no-decay: Lucia training timers readable (...)
training-rate: no-decay: Lucia Strength window close timer (type 1) deferred ... -> ...
```

When the multipliers are active you will also see lines such as:

```text
training-rate: FITNESS table key=0x072B3FF4 (Jason) type=3 (Focus) x5.00 thresholds [100,200,500] -> [20,40,100]
```

If the `FITNESS table ...` lines appear but the thresholds do not change, or you see `no-decay: ... timers not readable` / `could not write`, include the log when asking for help.

### Building

Requires MSVC x64 (VS 2022 Build Tools, `cl.exe` and `lib.exe`). The ViceHook SDK headers and library are in `vendor/vicehook/`.

```powershell
.\build.ps1 -SkipVise
```

This first builds and runs `tests\test_core.cpp` (171 checks), then produces `dist\vodka-native\TrainingRate.asi`. Only the VODKA native variant is provided now. The old VISE variant (`src\plugin.cpp`, `dist\vise\`, `vmod_src\`) is not maintained and is excluded from the release.

### Licence and credits

- This mod's source code: MIT, see [LICENSE](LICENSE).
- `ViceHook.dll` and `vendor/vicehook/`: ViceHook (0x000NULL/vicehook, MIT); see `ViceHook-LICENSE.txt` and `ViceHook-NOTICE.md`.
- Public research on the `ScriptCharacterPhysique` record layout, story-VM anchors and training reward fields comes from **ACDevkit/Kerosene** and **letilav0/VISE** (MIT). Full licence texts: [vendor/kerosene-LICENSE](vendor/kerosene-LICENSE) and [vendor/vise-LICENSE](vendor/vise-LICENSE).
- The 1.0.2.1 FUNCTION table, training timers and game script logic were analysed from the GTA VI 1.0.2.1 decompiled scripts (LeonidaPedia's OpenRage script listing).

This mod is not affiliated with Rockstar Games, Take-Two, or the VODKA project. Use a legitimate copy of the game.

---

PortWatch repository verification: portwatch-verify-0e3l679fogs1
