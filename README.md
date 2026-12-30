# IntelligentBracelet · 智能手环

《求生之路 2》第一人称战术手环，适用于 Windows 版游戏和 L4N v2 插件接口。持枪时，左腕显示生命环、弹药和随身物品。抬腕后可以查看详细状态、方向和队友信息。

**1.4.0 正式版 · 仅发布源码**

仓库包含插件源码、着色器、构建工具和测试。构建需要在本机准备原作资源和游戏文件，具体步骤见[从源码构建](#从源码构建)。公开版本不提供 DLL 或游戏素材下载。

## 使用

退出游戏后，将编译出的 `IntelligentBracelet.dll` 放到以下位置，确保文件扩展名为小写 `.dll`。

```text
Left 4 Dead 2\bin\neko\plugins\IntelligentBracelet.dll
```

升级时保留同目录的 `IntelligentBracelet.ini`，并移走其他版本的手环 DLL。重新启动游戏，打开 **L4N → 插件 → 智能手环 IntelligentBracelet**。运行时图标、字形和检视动作已包含在本地编译的 DLL 中，无需另装 GMod、VManip 或手环 VPK。

| 默认操作 | 效果 |
| --- | --- |
| 短按 MOUSE5 | 抬腕检视，再按一次收回 |
| 检视时按 MOUSE4 | 切换个人详情和队友页，再次检视时沿用上次页面 |
| 检视队友时滚动滚轮 | 浏览超过三人的列表，到达边界也不会换枪 |

在 **编辑按钮** 中重新绑定按键，在 **检视设置** 中切换点按或按住。旧配置的自定义按键和触发方式继续生效。换弹和部分武器动作会让手环收回。

### 界面与兼容性

- **个人详情** 显示实血、临时生命值、弹匣与备弹、特殊弹药、投掷物、医疗和药品栏，以及着火、胆汁等状态。
- **队友页** 显示圆形头像、生命环、名称、物品和倒地标记。支持普通替换模型和 L4Ns 头像，材质不可用时显示占位头像。没有其他幸存者时显示失联页。
- **动态提示** 同时最多显示五条，涵盖救援、危险、物品使用、特感击杀和空闲小贴士。小贴士可单独关闭。
- **渲染与分层** 可整体或分层调整位置、旋转和缩放。默认启用立体模式和 RmlUi + HLSL 质量渲染，也可选择兼容模式。质量管线初始化失败时自动回退，保留原有偏好。扫描线、粒子场等全息效果需要质量模式。

手环跟随左腕。部分替换武器的持枪姿势较低，常态弹药数字可能随手腕移出画面。可以抬腕查看，或在 **渲染与分层 → 详细信息** 调整位置。

若菜单里找不到手环，先检查插件路径、文件名大小写和 L4N 接口版本。若仅特定武器或手模显示异常，请在 **诊断与重置** 查看状态，反馈时附上模型或工坊链接、武器名称、当前渲染模式及复现步骤。自定义骨骼层级和第三方渲染插件组合可能影响显示。

**已知退出问题**　在 L4VK64 3.2.14、ReShade 6.7.3 和多插件组合下，游戏退出时可能返回 `0xC0000005`，独立渲染进程也可能生成 `SIGABRT` 转储。移除手环后仍有复现，原因尚未确定。详见[副本对照结果](VALIDATION.md#游戏副本测试)。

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

输出位于 `dist\1.4.0\IntelligentBracelet.dll`。构建脚本不会启动游戏或安装插件。无可用 D3D9 设备时可追加 `-SkipGpu`，此时不会验证 GPU 渲染。首次构建完成后，日常编译可直接运行 `.\build.ps1`。更多检查和已知限制见[测试记录](VALIDATION.md)。

## 1.4.0 的变化

该版沿用 1.3.0-dev 的界面、动画、菜单和 INI。输入、模型采样、姿态与检视时间轴分别维护状态，切页键与游戏按键共用时减少重复触发。队友页展开前分批预读头像，画面队列只复制有效队友行。设备重置后可重新尝试质量渲染。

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
- 手环设计、图形与检视动作源自 [S.M.A.R.T. An Intelligent Bracelet](https://steamcommunity.com/sharedfiles/filedetails/?id=3122449676)。Bender 字体由 Jovanny Lemonad 设计，中文提示使用本机系统字体。
- 物品图标轮廓来自 Valve 的《求生之路 2》。游戏内头像由当前挂载的游戏资源或 MOD 提供。L4N 接口头文件由本地安装提供。

原作资源、游戏数据、字体及其衍生内容不在本项目的 MIT 授权范围内。分发自行编译的 DLL 前，请确认对其中包含的素材拥有相应的分发权限。
