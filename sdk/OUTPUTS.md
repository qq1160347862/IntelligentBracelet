# IntelligentBracelet · D3D9 输出接口 V1

供同进程的 x86 视觉插件使用。接口只描述手环覆盖的像素。场景运动、角色全身和独立的游戏 HUD 都由接入方另行处理。这里约定手环端的数据格式，后续双方再确认实际取图时机、图像缩放和抗锯齿方案。

## 三个可独立请求的输出

| 请求字段 | D3D9 格式 | 数据含义 |
| --- | --- | --- |
| `motion` | `D3DFMT_G16R16F` | R、G 为带符号的 ΔU、ΔV，等于上一帧 UV 减去当前帧 UV。左上为原点，V 向下。使用整张目标纹理的归一化坐标。 |
| `reactive` | `D3DFMT_A8R8G8B8` | R 为 0 到 1 的动态变化权重，越高表示越应减少历史画面的影响。新出现或内容变化的部件按可见透明度写入，稳定部件的基础权重为 1/8，特效按下文规则调整。 |
| `ui` | `D3DFMT_A8R8G8B8` | R 为 0 到 1 的手环可见覆盖率，含背景字、阴影、抗锯齿边缘、粒子及扫描波。多层透明度累积。 |

两种遮罩都读红通道，关闭 sRGB 解码。三路输出在有效绘制时各自清零，手环以外为零。运动矢量按绘制顺序保留最上层有效片元的值。需要像素单位时，分别将 R 和 G 乘以目标宽和高。例如手腕向右平移 40 像素，宽 640 时 ΔU 约为 -0.0625。手环直接使用游戏提供的投影矩阵，未单独去除第三方加入的投影抖动。

运动按内圈刻度、指南针、虚血、实血与箭头、状态信息、分隔线和弹药区分别跟踪。每个部件用局部坐标和上帧投影求位移，阴影保留各自的偏移。数字或图标更换时用部件级内容变化提高 Reactive Mask 权重。此权重是手环内部的估计，未针对特定时域算法标定。

### 1.2.0 的特效处理

导出函数、结构体和三种纹理格式沿用 V1。调用方可以继续使用 1.1.1 的头文件。

- 环轨和层间粒子按槽位和生成代数匹配，保留上帧四个顶点的位置，覆盖手腕移动、粒子绕行及短线旋转。连续匹配时动态权重为 0.78。新生成、重用、上一帧缺失或模拟时间不连续的粒子写零运动，动态权重为 1。
- 悬浮微粒和扩散波纹写零运动，动态权重为 1。以上权重都乘以实际透明度。粒子和波纹在原界面下方绘制，仍受可用的手臂深度遮挡。
- 细扫描线和扫过界面时的提亮只改变颜色，保留原部件运动。明亮部件的动态权重下限按扫描线强度和局部波峰提升。黑色底纹不参与提亮。UI Mask 复用颜色通道的覆盖计算。

## 请求条件与调用顺序

1. 用 [ib_outputs.h](ib_outputs.h) 的函数指针类型，在已经由 L4N 加载的 `IntelligentBracelet.dll` 上按名称解析三个 `__cdecl` 导出。DLL 卸载后丢弃指针。请在同一 D3D9 渲染线程上调用，避免在手环绘制过程中重入。
2. 每个通道由调用方提供独占的 `IDirect3DSurface9*`，不用的填 `nullptr`。可以使用 `CreateRenderTarget`，也可以用带 `D3DUSAGE_RENDERTARGET` 的二维纹理的第 0 级。使用同一设备、`D3DPOOL_DEFAULT`、非多重采样，与提交及绘制时的 RT0 等宽等高。各面必须不同，不能是交换链后台缓冲。提交至完成前不要将这些纹理绑定为采样源或渲染目标。
3. 在当前帧手环绘制之前调用 `IB_RequestOutputsV1`，建议在场景开始前。每个 Present 周期最多接收一份有效请求，至少指定一个通道。V1 面向单视图和单一接入方。设备尚未绑定时可在下一帧重试。多重采样或多渲染目标正在使用时会拒绝辅助输出。
4. 由手环在首个有效的质量模式绘制后写入。通过 `IB_GetOutputStatusV1` 查询最近一次被接受的请求。正常深度绘制时可在手环完成后读取，同一设备按命令顺序采样即可。若手环走备用路径，可能直到 Present 时才绘制。查询仍为 `IB_PENDING` 时跳过本次消费，避免在渲染线程等待。状态会保留至新请求或重置。
5. 请求入队时手环临时持有目标引用。写完、失败、取消、无绘制的 Present、设备重置、换图或正常卸载时释放。调用方保留自己需要的引用，并在重置前释放自己持有的默认池资源。可用 `IB_CancelOutputsV1(frameId)` 撤销帧号匹配且仍在等待的请求，撤销后可重新提交。

## C++ 调用示意

```cpp
#include "ib_outputs.h"

// 在模块加载完成后解析一次。DWORD 和指针按 x86 ABI 传递。
HMODULE ib = GetModuleHandleW(L"IntelligentBracelet.dll");
if (!ib) return;
auto request = reinterpret_cast<IB_RequestOutputsV1Fn>(GetProcAddress(ib, "IB_RequestOutputsV1"));
auto query = reinterpret_cast<IB_GetOutputStatusV1Fn>(GetProcAddress(ib, "IB_GetOutputStatusV1"));
auto cancel = reinterpret_cast<IB_CancelOutputsV1Fn>(GetProcAddress(ib, "IB_CancelOutputsV1"));
if (!request || !query || !cancel) return;

// 帧开始时提交。device 和三个目标由调用方管理。
IB_OutputRequestV1 r{sizeof(r), 0, frameId, device, motionRT, reactiveRT, uiRT};
if (request(&r) != IB_OK) return;

// 同一帧稍后的渲染阶段再查询。此处示例要求三路全有。
IB_OutputStatusV1 s{};
s.size = sizeof(s);
if (query(&s) == IB_OK && s.frameId == frameId && s.result == IB_OK &&
    s.written == (IB_MOTION | IB_REACTIVE | IB_UI)) {
    // 此时可采样两张遮罩。仅在 s.historyValid 为 1 时使用运动历史。
}
```

## 状态和历史

- 结构体采用 8 字节对齐上限。x86 请求体为 32 字节，状态体为 24 字节。两个 `size` 字段都由调用方设置。`frameId` 从非零值开始，按实际呈现帧递增。镜头切换或外部时域历史重置时，用 `IB_RESET_HISTORY` 请求重新开始。
- 请求返回 `IB_OK` 表示已受理。查询返回 `IB_OK` 表示成功取得状态。读取图像前必须同时核对 `frameId`、`result == IB_OK` 和 `written` 位掩码。已经完全被深度遮挡的有效绘制可以成功并输出全零。
- `IB_SKIPPED` 表示没有可用的质量绘制，包括空帧、隐藏所有层、兼容模式和自动回退。`IB_CANCELLED` 表示取消或重置。跳过及主动取消不清理旧图，接入方应忽略旧内容。
- 负值依次表示参数错误（`IB_INVALID_ARGUMENT`）、忙或重复提交（`IB_BUSY`）、设备未就绪（`IB_UNAVAILABLE`）、目标不兼容（`IB_BAD_TARGET`）或输出过程失败（`IB_GPU_ERROR`）。失败时即使部分目标已写入也要丢弃整组输出。被拒绝的请求不会替换此前已受理的请求。
- `historyValid` 仅在 Motion Vector 使用连续历史时为 1。首次请求、帧号不连续、整帧无请求、仅取 UI 后恢复、模型校验值变化、布局或深度路径切换、视口或目标尺寸更改、设备重置等情况下重新积累历史。冷启动的运动目标为零。
- 默认无请求时沿用原来的颜色绘制。辅助着色器按需创建，跨帧只保留部件变换、粒子位置、内容摘要和必要的绘制缓存，无全屏历史图或 CPU 像素回读。连续请求复用缓存，首个空闲 Present 回收。只请求 UI 时直接使用原顶点流，无需计算运动。每个请求的通道最多增加一次几何绘制，冷启动的运动目标只清零。
