# 直接翻转、叠加与呈现时长的测试

本文件写纯逻辑的单测、探针 `d3d9probe -mpo` 与开发板判据。入口本身要设备、运行时回调与内核，单测只覆盖结构换算与共用函数的调用，入口的行为靠上板日志判。

## 单元测试

单测是 `D3D9Mpo_test.cpp`，程序名 `d3d10umd_d3d9_mpo_test`，注册在 `src/panfrost/lib/kmod/meson.build` 的 `panfrost` 套件，只在 x64 主机档运行。六组输入：

| 组 | 输入 | 对照物 |
|---|---|---|
| 平面属性 | 标志 0x0～0x7 与全 1；旋转 0～5 与全 1；混合 0～2 与全 1；拉伸质量 0～3 与全 1；RGB 与 NV12、YUY2 平面的 `YCbCrFlags` 逐值（0、1、2、3、4、7、8 与全 1）；视频帧格式 0、1、2 与全 1 | 同一输入的合法取值与 `MpoPresent.h` 的同名换算逐项相同；0 是"未定"，落成恒等或双线性，越界值另置标记；视频帧格式不影响换算 |
| 能力类型 47 | 内核 `MaxPlanes`/`MaxRGBPlanes` 为 3/3、1/1、0/0、5/3、9/9（`MaxYUVPlanes` 0 与 2）；调用失败（`NTSTATUS` 0xC0000001）；开关关；`DataSize` 8、4、16 | 答案与 `MpoPresent.h` 的 `CapsFor` 对同一输入逐项相同；`DataSize` 不等于 8 回 `E_INVALIDARG`，开关关与内核失败回 `E_NOTIMPL` |
| 能力类型 49 | 组号 0、1、2（2 越界）、开关关、调用失败、`DataSize` 17；内核能力位 0x54 | 三个数值字段与 `pan_wddm_mpo_group_caps_for_yuv` 相同；能力位换成 D3DDDI 的位后按项相同（D3DDDI 的 RGB、双线性、旋转取值与 DXGI 不同） |
| 核对平面表 | 一个平面子资源 0 有分配；子资源号 2、子资源数 2；资源在但没有分配；资源句柄为空；平面数 0 与 9；平面表为空；第二个平面不合格；YUV 平面的 `YCbCrFlags` 带 xvYCC | 原因枚举与第一个不合格的平面号；第一个合格平面的结论仍是合格；带 xvYCC 时原因是不带颜色空间 |
| 呈现清单 | dwm 只换叠加层的形态（一项、层号 1）；两项层号 0、1；一项关着；一项开着而分配为 0；开关关；平面数 0 与 9；平面表为空；子资源号 1；YUV 平面的 `YCbCrFlags` 带 xvYCC | 合格项与 `MpoPresent.h` 的 `BuildPresentList` 逐项相同；层号 1 的一项合格且标出层号与下标不同；子资源号照原值带出 |
| 直接翻转 | D3D9 格式 21、22、32、0、118，配 1920×1080、行距 7680、单级单层单采样、线性布局；两份不同格式；句柄为空；多采样；多级多层 | 答案与 `pan_wddm_dflip_check` 对换出的 DXGI 格式逐项相同；0 与 118 换不出 DXGI 值，按格式不能扫描拒绝 |

- 运行：`d3d10umd_d3d9_mpo_test.exe`，通过时末行 `d3d10umd_d3d9_mpo_test: PASS (0 checks failed)`，有失败时每项一行 `FAIL 文件:行: 条件` 并以非 0 退出。
- 真实输入：平面属性按 SDK 把每个枚举的"未定""未指定"取值各输入一遍（旋转 0、拉伸质量 0、视频帧格式 0、`YCbCrFlags` 0）。D3D9 一侧的叠加入口尚未在开发板上收到调用，运行时实际送来的 `VidPnSourceId`、`DataSize` 与平面属性取值按 SDK 头写；开发板收到调用后，把实收值补进本文件与单测。

## 上板测试

探针是 `d3d9probe -mpo`：在 D3D9 选中适配器对应的 DXGI 适配器上建两个 D3D11 设备，被测侧是功能等级 9_3（经 10Level9 层落到 D3D9 驱动接口），对照侧是 11_1/11_0/10_1（D3D11 一侧的同名入口）。不显示窗口、不交帧，合成交换链从不 Present；与 `-9on12`、`-warp` 互斥。运行：

```
d3d9probe -mpo
```

三个架构（ARM64、x64、x86）各运行一次，判据：

1. 末行 `RESULT pass=n fail=0 exit=0 mode=mpo`。
2. `mpo_support`：两侧的 `IDXGIOutput2::SupportsOverlays` 取值相同。
3. `mpo_check`：`IDXGIOutput3::CheckOverlaySupport` 对 B8G8R8A8_UNORM、R8G8B8A8_UNORM、B8G8R8X8_UNORM、NV12 四个格式，两侧的返回码与标志相同。
4. `mpo_pdur`：64×64 两缓冲合成交换链的 `IDXGISwapChainMedia::CheckPresentDurationSupport`，请求 166667、83333 与 0 微秒，两侧的返回码与两个最接近值相同。两侧都取不到 `IDXGISwapChainMedia` 时记 SKIP。
5. `mpo_d9ex`：在隐藏焦点窗口上按 `D3DSWAPEFFECT_FLIPEX` 建一个 D3D9Ex 设备、查一次能力后销毁，设备 `hr` 为 0。
6. 被测侧无法创建 9_3 设备时第 2～4 项记 SKIP，并写清原因：说明功能等级 9_3 的设备没有落到 D3D9 驱动接口，见 [README.md](README.md) 的"谁会调这四个入口"。
7. D3D9 用户态驱动日志：没有这八个成员的 `unsupported … -> E_NOTIMPL` 行；能力类型 47、49 各有一行回答（显示源与取值），取值与同一进程 D3D 用户态驱动日志里 `GetMultiplaneOverlayCaps` 的取值相同。
8. 同一次运行里 D3D11 一侧不变：开机后 dwm 的 D3D 用户态驱动日志里 `GetMultiplaneOverlayCaps`、`CheckMultiplaneOverlaySupport`、`PresentMultiplaneOverlayCb ok` 三类行的格式与取值与改动之前相同，`mpo kernel: display adapter luid=…` 一行仍在。两边的内核查询用同一个 `MpoKernel.cpp`。
9. 核对调用本身失败时（`nt=` 非 0），两个前端的日志里各有一行 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… <短名> source=… planes=… kmt_hDevice=0x… plane0_hResource=0x…: <该看什么>`。`0xc0000008` 带 `STATUS_INVALID_HANDLE`，它是这条路唯一可能的结果（两个正品句柄在 UMD 内都取不到，见 [design.md](design.md) 的"没做与未验证"），不是平面属性不合；`0xc000000d` 带 `STATUS_INVALID_PARAMETER`，说明交上去的字段内核不收，按平面属性与内核同一时刻的 `disp.mpo: check source …` 行对账。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 判据 1～5 满足：`d3d9probe -mpo` 在 ARM64、x64、x86 上都是 `RESULT pass=7 fail=0`；9_3 与 11_x 两侧答案相同：`supported=1`，B8G8R8A8 与 R8G8B8A8 `flags=0x2`、B8G8R8X8 与 NV12 `0x0`，呈现时长三个请求都 `closest1=0 closest2=0`；`mpo_d9ex` 的 `device(FLIPEX) hr=0x00000000` |
| 2026-11-26 | 30.0.1126.737 | 判据 7 部分满足：D3D9 用户态驱动日志没有 `unsupported … E_NOTIMPL` 行。运行时只查询了 `D3D9`、`FORMATCOUNT`、`FORMATDATA`、`GAMMA`、`QUERYCOUNT`、`QUERYDATA` 几类能力，没有查询能力类型 47、49，这两类的回答仅由单测覆盖 |
| 2026-11-26 | 30.0.1126.737 | 判据 8 满足：dwm 的 D3D 用户态驱动日志在本包与上一包里都只有 `PresentMultiplaneOverlayCb ok #N: hr=0x00000000 … AllocationInfoCount=1 PresentPlaneCount=1 VidPnSourceId=0` 一类行（16 行与 18 行），格式相同；`GetMultiplaneOverlayCaps`、`CheckMultiplaneOverlaySupport` 与 `mpo kernel: display adapter` 在两包里都是 0 行，按"与上一包相同"判 |
