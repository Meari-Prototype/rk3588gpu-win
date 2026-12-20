# 程序与 dwm

本文件记录程序一侧的系统组件怎样为程序选本项目的用户态驱动：系统 opengl32 怎样选 OpenGL ICD，dxgkrnl 怎样回答 `KMTQAITYPE_UMOPENGLINFO` 查询，以及不同架构的进程读哪套注册值；Vulkan 加载器单独一个组件，见 [Vulkan 加载器与 ICD](../vulkan-loader/README.md)。每条写条件、系统的行为、对驱动的要求和依据。

- 文档号：`EXT-DWM`。

## 映像与依据的写法

| 映像 | 版本 | 来源 |
|---|---|---|
| `opengl32.dll` | 10.0.26100.9278，x64 | 编译电脑 `C:\Windows\System32` |
| `gdi32.dll` | 10.0.26100.8328，x64 | 同上 |
| `gdi32full.dll` | 10.0.26100.9711，x64 | 同上 |
| `dxgkrnl.sys` | ARM64，版本见 [dxgkrnl](../dxgkrnl/README.md#映像版本) | 开发板 |

- "依据"里写二进制与函数名，没有函数名时写"opengl32 的反汇编"这样的二进制名，指对上表映像的反汇编。
- 本文件的结论按上表版本得出。换版本要重新核对。
- 开发板上是 ARM64 版 opengl32。下面 opengl32 的结论来自 x64 版，ARM64 版未核实。

## 系统 opengl32 怎样选 ICD

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 每个进程只选一次 | 第一次调 `wglChoosePixelFormat`、`wglDescribePixelFormat`、`wglSetPixelFormat` 或 `wglSwapBuffers` | 用这次的 HDC 选 ICD，结果存进全局变量，之后不再选，不按 HDC 或 LUID 区分 | 程序的第一个 GL 窗口要在本项目适配器的显示器上，否则整个进程都是 GDI Generic | opengl32 的反汇编 |
| 取适配器 | 任何情况 | 经 gdi32 的 `D3DKMTOpenAdapterFromHdc` 取 HDC 所属的适配器 | — | opengl32 的反汇编 |
| 间接显示适配器 | `KMTQAITYPE_ADAPTERTYPE` 带 `IndirectDisplayDevice` | 用 `DisplayConfigGetDeviceInfo` 类型 -2 取另一个 LUID，改开那个适配器 | — | opengl32 的反汇编 `[推断: 那个 LUID 是配对的渲染适配器]` |
| 混合显卡 | 带 `HybridIntegrated` 或 `IndirectDisplayDevice` | 枚举全部适配器，经 `dxdbhelper` 按 GPU 偏好挑一个 | 本项目适配器不报告这两位，不进这条 | opengl32 的反汇编 `[SDK: shared/d3dkmthk.h:2372]` |
| 取 ICD 名 | 获得适配器 | `D3DKMTQueryAdapterInfo(KMTQAITYPE_UMOPENGLINFO)`，长度 0x210 | 由 dxgkrnl 回答，见下一节 | opengl32 的反汇编 `[SDK: shared/d3dkmthk.h:1845-1850、:2359]` |
| 空名也视为成功 | 查询返回成功 | 不再回退；WDDM 路径不读 `OpenGLDrivers` 注册表键 | 适配器返回空名时，系统 opengl32 只能用 GDI Generic | opengl32 的反汇编 |
| 字段去向 | 同上 | 名字截到 0x103 个字符；`Flags` 作 ICD 标志；`Version` 作驱动版本，传给 `DrvValidateVersion` | — | 同上 |
| 回退 | 无法获得适配器或查询失败 | 用主显示设备的 DC 再试；仍失败时取 `EnumAdapters2` 的第一个适配器 | — | opengl32 的反汇编 |
| 非 WDDM 驱动 | 没有 WDDM 适配器 | `ExtEscape(OPENGL_GETINFO = 0x1101)` 取名，再查 `OpenGLDrivers\<名>` | — | opengl32 的反汇编 `[SDK: winddi.h:562]` |
| GLOn12 映射层 | 装了 `Microsoft.D3DMappingLayers_8wekyb3d8bbwe` | 按兼容数据库定模式：模式 2 先于原生 ICD 加载 `OpenGLOn12.dll`；模式 1 在原生 ICD 失败后才用 | 开发板装了它时，本项目的 ICD 可能被优先加载 | opengl32 的反汇编 |
| 最后的回退 | 以上都没有 ICD | 读 `OpenGLDrivers\MSOGL` 子键；仍没有就用 GDI Generic、GL 1.1 | — | opengl32 的反汇编 |
| 会话与远程 | 任何会话 | 没有按会话、远程桌面或窗口站跳过 ICD 的判断 | — | opengl32 的反汇编 |
| 加载 | 获得名字 | `LoadLibraryExW(名字, 0, LOAD_WITH_ALTERED_SEARCH_PATH)`；错误码 0x57 时退回 `LoadLibraryW` | 写 DriverStore 全路径。裸名按普通搜索顺序找，找不到 DriverStore 里的文件 | opengl32 的反汇编 `[推断]` |
| 驱动更新中 | 结果携带 LUID | 查 `KMTQAITYPE_CHECKDRIVERUPDATESTATUS`，更新进行中就放弃 | — | opengl32 的反汇编 `[SDK: shared/d3dkmthk.h:2368]` |
| 必需导出 | 加载后 | 取 18 个 `Drv*` 名字，另取 `DrvValidateVersion`、`DrvSetCallbackProcs`。缺必需项就放弃这个 ICD | 必需：`DrvCreateContext` 或 `DrvCreateLayerContext` 之一、`DrvDeleteContext`、`DrvSetContext`、`DrvReleaseContext`、`DrvValidateVersion`；`OpenGLFlags` bit0 为 1 时另加 `DrvDescribePixelFormat`、`DrvSetPixelFormat`、`DrvSwapBuffers` | opengl32 的反汇编 |
| 版本握手 | 同上 | 调 `DrvValidateVersion(OpenGLVersion)`，返回 0 就放弃；opengl32 自己不设下限 | 返回非 0 | opengl32 的反汇编 |
| 回调 | 同上 | `DrvSetCallbackProcs(9, …)` | — | opengl32 的反汇编 |
| 标志位 | `OpenGLFlags` | bit0 = 1：像素格式与交换经 ICD 的 `Drv*`；bit0 = 0：经内核的 `GdiDescribePixelFormat`、`GdiSwapBuffers`。bit1 = 1：调 `DrvSwapBuffers` 前不调 `glFinish`。其余位未见到使用 | 至少设 1 | opengl32 的反汇编 |
| 像素格式编号 | `wglDescribePixelFormat`、`wglSetPixelFormat` | ICD 的格式排在前面，36 个 generic 格式排在后面；上限是两者之和 | ICD 格式不带 `PFD_GENERIC_*` 位 | opengl32 的反汇编 |
| SwapBuffers | 程序调 `SwapBuffers(hdc)` | gdi32 的桩 → gdi32full 用 `LoadLibraryExA("OPENGL32")` 取 `wglSwapBuffers` → 窗口格式号不超过 ICD 格式数时调 `DrvSwapBuffers` | — | gdi32full、opengl32 的反汇编 |
| 取适配器的实现 | `D3DKMTOpenAdapterFromHdc` | 实现在 gdi32，直接进 `win32u!NtGdiDdDDIOpenAdapterFromHdc` | — | gdi32 的反汇编 |

## dxgkrnl 怎样回答 UMOPENGLINFO

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 长度 | 查询类型 2 | `PrivateDriverDataSize` 必须是 0x210，否则返回 `0xC000000D` | — | dxgkrnl `DxgkQueryAdapterInfoImpl` |
| 数据来自渲染适配器 | 任何适配器 | 读"渲染适配器"对象里缓存的名字、版本、标志；名字长度为 0 时返回成功、空串 | — | dxgkrnl `DxgkQueryAdapterInfoImpl` |
| WOW64 进程 | 进程是 WOW64 | 改读 `*Wow` 那一组缓存；WOW64 判定来自 `PsGetProcessWow64Process` | 32 位程序要用 OpenGL，INF 要写 `*Wow` 值 | dxgkrnl `DxgkQueryAdapterInfoImpl`、`DXGPROCESS::Initialize` |
| 完整适配器与只渲染适配器 | 适配器自己有渲染对象 | 渲染适配器是自己 | 值写在自己的软件键 | dxgkrnl `DxgkpGetPairingAdapters` |
| 只显示、非 IDD（KMDOD） | 适配器没有渲染对象，也不是间接显示 | 查询转给 WARP 适配器 | 在 KMDOD 上写值无效 | dxgkrnl `DxgkpGetPairingAdapters`、`DXGGLOBAL::SetWarpAdapter`；开发板实测：KMDOD 行返回 umdname d3d10warp.dll |
| IDD | 间接显示适配器 | 查询转给它配对的渲染适配器 | 值写在渲染适配器（GPU）的软件键 | dxgkrnl `DxgkpGetPairingAdapters`；编译电脑实测：能返回名字的 display-only 适配器是 IDD 虚拟适配器 |
| 什么时候读注册表 | 适配器初始化 | `DXGADAPTER::Initialize` 调 `DpiGetAdapterInfo` 读一次 | 改值后要重启设备才生效 | dxgkrnl `DXGADAPTER::Initialize`、`DpiGetAdapterInfo` |
| KMDOD 不读 | 驱动用 `DxgkInitializeDisplayOnlyDriver` 初始化 | 驱动扩展的标志置 1，用户态驱动与 OpenGL 的值整段跳过 | 用 `DxgkInitialize` 初始化的驱动才会被读 | dxgkrnl `DpiGetAdapterInfo`、`DpiInitializeEx` |
| 另两道跳过 | WARP；驱动名是 `\Driver\VirtualRender` 或 `\Driver\VirtualComputeAccelerator` | 前者只填 `d3d10warp.dll`；后者整段跳过 | — | dxgkrnl 的反汇编 `[推断: 前一道是 WARP 的标志]` |
| 读哪个键 | 同上 | 设备软件键（`PLUGPLAY_REGKEY_DRIVER`） | INF 用 `HKR` 写 | dxgkrnl `DpiGetAdapterInfo`、`DpiGetRegistryPathFromPDO` |
| 值名 | 同上 | `OpenGLDriverName`、`OpenGLVersion`、`OpenGLFlags`；`OpenGLDriverNameWow`、`OpenGLVersionWow`、`OpenGLFlagsWow`。没有 x64 变体 | x64 模拟进程读原生值，见"不同架构的进程" | dxgkrnl 映像里的值名字符串；映像里另有 `UserModeDriverNameX64` 一串 |
| 值类型 | 同上 | 名字收 REG_SZ 与 REG_MULTI_SZ（只取第一个串），其它类型返回 `0xC0000024`；三个数值要 REG_DWORD；名字非空才读数值 | — | dxgkrnl 的反汇编 |
| 组件化写法 | 名字以 `#` 开头 | 改读子键 `OpenGL` 里的 `DriverName`、`DriverNameWow` 与数值 | — | dxgkrnl 的反汇编 `[SDK: shared/d3dkmthk.h:1841-1843]` |
| 路径 | 同上 | 不检查、不改写，也不要求在 DriverStore | 写全路径 | dxgkrnl `UpdateUMDPathsWithComponentizedLocation` 不读写 OpenGL 字段 |

## Vulkan 加载器

Vulkan 加载器（`vulkan-1.dll`）怎样读注册值找 ICD、按适配器枚举物理设备、zink 怎样用它，见 [Vulkan 加载器与 ICD](../vulkan-loader/README.md)。

## 不同架构的进程读哪套注册值

| 进程 | D3D 用户态驱动 | OpenGL ICD | Vulkan | 依据 |
|---|---|---|---|---|
| ARM64 原生 | `UserModeDriverName` | `OpenGLDriverName` 一组 | `VulkanDriverName` | dxgkrnl `DxgkQueryAdapterInfoImpl` |
| x64 模拟 | `UserModeDriverName`，指向 ARM64X 转发 DLL | `OpenGLDriverName` 一组（dxgkrnl 没有 OpenGL 的 x64 值），映像要能被 x64 进程加载 | `VulkanDriverName`（加载器用 `IsWow64Process`，x64 模拟进程为 FALSE） | `[推断: x64 模拟进程不是 WOW64，读与 ARM64 原生相同的一组值]` |
| x86（WOW64） | `UserModeDriverNameWow` | `OpenGLDriverNameWow` 一组 | `VulkanDriverNameWow` | dxgkrnl `DxgkQueryAdapterInfoImpl` |

- 本项目的 INF 怎样写这组值，见[驱动的 INF](../../install/package/inf/README.md)；x64 模拟进程加载的转发 DLL 见[用户态转发](../../../umdfwd/README.md)。
- Vulkan 加载器按进程架构选值，见 [Vulkan 加载器与 ICD](../vulkan-loader/README.md)。

## 未核实的事项

- ARM64 版 opengl32 的选 ICD 流程。
- `DisplayConfigGetDeviceInfo` 类型 -2 的结构与正式名字；`dxdbhelper` 序号 100、101、102 的语义。
- 开发板旧路径上，虚拟显示器的配对渲染适配器是不是本项目 GPU。
- 开发板装没装 `Microsoft.D3DMappingLayers`。
- dxgkrnl 在什么情况下用 `UserModeDriverNameX64`。

## 术语

| 术语 | 定义 |
|---|---|
| ICD | 可安装客户端驱动。OpenGL 的 ICD 由系统 opengl32 加载，Vulkan 的由加载器 `vulkan-1.dll` 加载 |
| GDI Generic | 系统 opengl32 自带的软件实现，只有 GL 1.1 |
| KMDOD | 只显示的内核驱动，用 `DxgkInitializeDisplayOnlyDriver` 初始化 |
| IDD | 间接显示驱动，由 IddCx 框架承载，画面由配对的渲染适配器合成 |
| WOW64 | 64 位 Windows 上运行 32 位程序的子系统 |
| ARM64X | 同时含 ARM64 与 ARM64EC 两个视图的映像，ARM64 进程与 x64 模拟进程都能加载 |
