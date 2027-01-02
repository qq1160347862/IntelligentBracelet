# IntelligentBracelet · 智能手环

《求生之路 2》第一人称战术手环，适用于 Windows 版游戏和 L4N v2 插件接口。持枪时，左腕显示生命环、弹药和随身物品。抬腕后可以查看详细状态、方向和队友信息。

**1.5.3 · #1503002**　检视默认按手模自动选择骨距算法，也可强制使用 1.5.1 或 1.5.2 的算法。双持手枪伸手取物时，若检测到左枪已收到右手旁，手环仍会收回，恢复握枪后可以重新检视。

可在[开发日志](CHANGELOG.md)中按版本查阅新增功能、设置迁移和兼容性调整。

GitHub 仅公开源码、着色器、构建工具、测试和文档，不提供 DLL、安装包或游戏素材。自行编译请看[从源码构建](#从源码构建)。

## 首次安装与旧版升级

完全退出游戏。升级前将旧版手环 DLL 备份到插件目录之外，保留原有的 `IntelligentBracelet.ini`。根据文件类型选择一种安装方式。

- **使用安装包**　从可信来源取得的 `IntelligentBracelet.vpk` 实际为 ZIP。用 ZIP 解压工具打开，将包内的 `bin` 目录解压到含 `left4dead2.exe` 的游戏根目录。仅订阅工坊条目不会完成首次安装。
- **自行编译**　直接将生成的 DLL 放到下方路径。

检查插件目录中只保留一份手环插件，扩展名使用小写 `.dll`。

```text
Left 4 Dead 2\bin\neko\plugins\IntelligentBracelet.dll
```

启动游戏，打开 **L4N → 插件 → 智能手环 IntelligentBracelet → 诊断与重置 → 版本与更新**，确认显示 `1.5.3  #1503002`。DLL 已包含图标、字形和检视动作，无需另装 GMod、VManip 或更新程序。

## 语言与更新提示

首次使用或从旧版升级时，手环默认跟随游戏的 `cl_language`。简体、繁体中文游戏均使用现有中文文案，其他游戏语言使用英文。游戏语言暂不可读时保留最近一次识别结果，尚无结果时先显示中文。

| 设置 | 中文菜单 | English menu |
| --- | --- | --- |
| 语言 | 主页第 6 项「语言 / Language」 | Main menu → 6. Language / 语言 |
| 更新提示时长 | 诊断与重置 → 版本与更新 → 更新提示时长 | Diagnostics & Reset → Version & Updates → Update tip duration |
| 动态提示 | 外观与颜色 → 动态提示 | Appearance & Colors → Notifications |

选择 **中文** 或 **English** 后会回到对应语言的手环主页，更新状态和已经显示的手环提示也会切换。选择 **跟随游戏**（Match game）可恢复自动识别。语言偏好保存在手环自己的 INI，玩家姓名和自定义按键不变。

发现新版本、需要重启和更新异常的提示默认显示 **30 秒**，可设为 **5–120 秒**，每次可增减 1、5 或 30 秒。较新的更新状态覆盖前一条。调整提示时长不会改变战斗提示，也不会改变安装与回滚的确认期限。

**English**　The bracelet follows the game language by default. Select **English** or **中文** to override it, or **Match game** to switch back. Update notices last 30 seconds by default. You can set them to 5–120 seconds without changing the time allowed to confirm installation or rollback.

## 更新与回滚

手环默认在启动时检查本地订阅包 `left4dead2\addons\workshop\3867049601.vpk`。在 **诊断与重置 → 版本与更新** 中可以关闭 **启动时自动检查**，也可选择 **检查更新**。插件不会自行下载或安装更新。工坊 ID 仅指定检查目标，线上版本与可用性尚未核实。

- **安装更新** 仅在签名与内容校验通过、构建号更高时出现。选择后核对版本，在 30 秒内确认安装。插件会再次校验更新包，替换磁盘上的 DLL。**手动重启游戏后新版才生效。**
- **回滚上一版** 在新版首次启动收到图形设备就绪通知、且上一版备份有效时可用。选择后也须在 30 秒内确认并手动重启。只保留最近一次通过菜单更新前的版本。首次手动安装不生成回滚备份。
- **启动中断** 若新版已开始启动验证却未收到设备就绪通知，下次进入更新逻辑时会尝试恢复旧版。出现已回滚提示后再重启一次。通过启动验证后发生的故障不会触发自动回滚。

**手动恢复**　两次改名之间断电、DLL 无法加载或更新记录与备份冲突时，插件可能无法自行恢复。完全退出游戏，保留 `IntelligentBracelet.ini`，把手环 DLL 及其 `.old`、`.new`、`.pending`、`.trying`、`.good` 文件移到单独的备份目录。用可信安装包重新安装，或对照可信的 SHA-256 核实备份后，将 `IntelligentBracelet.dll.old` 复制回插件目录并改名为 `IntelligentBracelet.dll`。

## 操作

| 默认操作 | 效果 |
| --- | --- |
| 短按 MOUSE5 | 抬腕检视，再按一次收回 |
| 检视时按 MOUSE4 | 切换个人详情和队友页，再次检视时沿用上次页面 |
| 检视队友时滚动滚轮 | 浏览超过三人的列表，到达边界也不会换枪 |

在 **编辑按钮** 中重新绑定按键，在 **检视设置** 中切换点按或按住。旧配置的自定义按键和触发方式继续生效。换弹和部分武器动作会让手环收回。

**检视设置 → 检视位置 → 骨距算法** 每次点击切换一档，立即生效并保存。三个选项共用检视动作、走动晃动和双枪取物处理。

| 选项 | 计算方式 |
| --- | --- |
| 自动选择（默认） | 优先采用手模自带的静态偏移。遇到无效值、重复占位坐标或与绑定姿势明显矛盾的数据时，改用游戏中的骨骼相对位置。 |
| 强制旧版 | 固定使用 1.5.1 的静态偏移，适合在 1.5.2 才出现袖口拉伸的手模。 |
| 强制新版 | 固定使用 1.5.2 的运行时偏移，适合静态数据异常、自动选择仍有错位的手模。 |

从 1.5.2 升级时，原先开启「使用旧版骨距算法」会保留为「强制旧版」。关闭或未设置时改用「自动选择」。

**Inspection → Inspection Position → Bone offsets** cycles through **Auto** (default), **Force legacy** (1.5.1 static offsets) and **Force runtime** (1.5.2 in-game offsets). Auto uses static offsets when they are reliable and switches to runtime offsets for invalid, repeated placeholder or inconsistent bind data. Changes apply immediately and persist across restarts. Upgrading with the previous legacy option enabled preserves **Force legacy**. Otherwise the initial setting is **Auto**.

在 **检视设置 → 检视晃动** 中可分别控制走动和转动视角时的左手动作。

- **走动晃动** 默认开启。速度相同时，蹲走的幅度最小，静步次之，正常走最大。步频与幅度在水平速度达到 260 单位/秒时封顶。停步、离地或倒地时逐渐收稳。
- **随视角滞后时间** 默认同步 L4N 的开关、恢复时间和幅度。也可关闭，或切换到自定义并按 0.01 秒调整，范围为 0–0.50 秒。设为 0 时关闭滞后。手环只读取 L4N 参数，不会改写其设置。

### 界面与兼容性

- **个人详情** 显示实血、临时生命值、弹匣与备弹、特殊弹药、投掷物、医疗和药品栏，以及着火、胆汁等状态。
- **队友页** 显示圆形头像、生命环、名称和物品。倒地时头像上闪烁白色心电波形，红环显示剩余倒地生命值。死亡时头像变暗，显示常亮的心跳归零线和灰色空环，复活后恢复正常。支持普通替换模型和 L4Ns 头像，材质不可用时显示占位头像。没有其他幸存者时显示失联页。
- **动态提示** 同时最多显示五条。踩入 spitter 酸液会出现一条 WARNING，连续伤害会刷新同一条提示，最后一次收到伤害事件后 2 秒消失。中文模式保留「你击杀了tank」「你惊动了witch」等原有句式。英文模式同步切换警告、物品使用、击杀、更新和小贴士文案。小贴士可单独关闭。
- **渲染与分层** 可整体或分层调整位置、旋转和缩放。默认启用立体模式和 RmlUi + HLSL 质量渲染，也可选择兼容模式。质量管线初始化失败时自动回退，保留原有偏好。扫描线、粒子场等全息效果需要质量模式。

手环跟随左腕。部分替换武器的持枪姿势较低，常态弹药数字可能随手腕移出画面。可以抬腕查看，或在 **渲染与分层 → 详细信息** 调整位置。

若菜单里找不到手环，先检查插件路径、文件名大小写和 L4N 接口版本。若仅特定武器或手模显示异常，请在 **诊断与重置** 查看状态，反馈时附上模型或工坊链接、武器名称、当前渲染模式及复现步骤。自定义骨骼层级和第三方渲染插件组合可能影响显示。

**已知退出问题**　在 L4VK64 3.2.14、ReShade 6.7.3 和多插件组合下，游戏退出时可能返回 `0xC0000005`，独立渲染进程也可能生成 `SIGABRT` 转储。移除手环后仍有复现，原因尚未确定。详见[副本对照结果](VALIDATION.md#本次退出对照)。

## 从源码构建

准备 Windows、Visual Studio 2022 或兼容的 MSVC x86 C++ 工具链、Windows SDK（含 `fxc.exe` 和 `rc.exe`）、Python 3 和 PowerShell。中文提示字形需要 Windows 字体目录中的微软雅黑或黑体。插件构建目标为 **x86 / Direct3D 9**，使用 L4VK64 时仍加载到 32 位游戏进程。

1. 克隆源码，准备已安装 L4N 的《求生之路 2》。`-GameDir` 指向包含 `left4dead2.exe` 的根目录。首次构建从该目录读取 `bin\neko\plugins\l4n_plugin.h` 和游戏 VPK，生成本地 SDK 头文件副本及物品图标缓存。也可自行提供 `sdk\l4n_plugin.h`（插件接口 v2）。
2. 从自己有权使用的 [S.M.A.R.T. An Intelligent Bracelet](https://steamcommunity.com/sharedfiles/filedetails/?id=3122449676) 提取以下文件。`SMART` 可替换为任意单层目录名，保留其内部结构。

```text
素材/SMART/
├── materials/vgui/wrist/
│   ├── compass.png     circle.png     arrow.png     millennium.png
│   └── health.png      armor.png      frag.png      warning.png
├── models/weapons/bracelet/c_bracelet.mdl
└── resource/fonts/jovanny lemonad - bender.ttf
```

3. 在仓库根目录执行以下命令，按实际安装位置修改路径。测试环境使用 Python 3.14。

```powershell
python -m pip install Pillow numpy vpk
$game = 'D:\SteamLibrary\steamapps\common\Left 4 Dead 2'
.\build.ps1 -Test -GameDir $game
```

编译结果位于 `dist\1.5.3\IntelligentBracelet.dll`。若同目录已有签名安装包，普通构建改写到 `dist\1.5.3-local\`，以保留与签名包匹配的 DLL。构建脚本不会启动游戏或安装插件。无可用 D3D9 设备时可追加 `-SkipGpu`，此时不会验证 GPU 渲染。首次构建完成后，日常编译可直接运行 `.\build.ps1`。更多检查和已知限制见[测试记录](VALIDATION.md)。

新增或修改玩家可见文案时，同一项改动应同时交付中英文。菜单标签与更新状态在源码中成对声明。手环提示在 `tools/tip_art.py` 按 `src/tip_types.h` 顺序维护，构建时检查双语条目、字符支持和英文布局。请同时验证质量模式和兼容模式。

### 签名与打包

普通编译和测试无需正式签名私钥。`-Test` 包含[隔离更新测试](VALIDATION.md#隔离更新测试)，也可单独运行 `.\build.ps1 -UpdateLab`。测试密钥、模拟包和专用 DLL 仅用于本地验证，不能用作正式更新。

维护者在持有原签名私钥的 Windows 账户下运行 `.\build.ps1 -ReleasePackage`。此参数自动启用 `-Test`，生成 `dist\<版本号>\IntelligentBracelet.vpk`。包内只有 `bin/neko/plugins/IntelligentBracelet.dll`，签名和清单位于 ZIP 注释中。重新打包可能导致校验失败。

`src/update_public_key.inc` 只包含正式公钥。私钥由当前 Windows 用户的 DPAPI 保护，保存在本机 `.signing/IntelligentBracelet.p256.dpapi`，不进仓库。新机器缺少原私钥时不能签发既有插件信任的更新，构建脚本不会自动生成替代密钥。

### 源码目录

| 目录 | 内容 |
| --- | --- |
| `src/` | L4N 入口、输入和游戏数据采样、骨骼姿态、帧队列、D3D9 渲染与 HLSL |
| `src/ui/` | 表盘、详情、队友卡片、动态提示和特效 |
| `tools/` | 本地资源转换、布局预编译、测试样本生成与画面对照 |
| `tests/` | 模块测试、宿主模拟、D3D9 预览和回退验证 |
| `sdk/` | [Motion Vector、Reactive Mask、UI Mask 接口](sdk/OUTPUTS.md)，按需输出 |

## 来源与许可

原创代码及文档由 Yulily 以 [MIT 许可证](LICENSE) 发布。以下依赖及素材保留各自的许可和权利归属。

- [RmlUi](https://github.com/mikke89/RmlUi) 6.3 Core 随源码提供，见 [RmlUi 许可](vendor/RmlUi/LICENSE.txt)和[容器库许可](vendor/RmlUi/Include/RmlUi/Core/Containers/LICENSE.txt)。
- 手环设计、图形与检视动作源自 GMod 的 [S.M.A.R.T. An Intelligent Bracelet](https://steamcommunity.com/sharedfiles/filedetails/?id=3122449676)。本项目已获原作图形和检视动画的使用授权。Bender 字体由 Jovanny Lemonad 设计，中文提示使用本机系统字体。
- 物品图标轮廓来自 Valve 的《求生之路 2》。游戏内头像由当前挂载的游戏资源或 MOD 提供。L4N 接口头文件由本地安装提供。

原作资源、游戏数据、字体及其衍生内容不在本项目的 MIT 授权范围内。字体、物品图标等其他素材的再分发权限，以及工坊对这种原生插件打包方式的许可，均尚未确认。
