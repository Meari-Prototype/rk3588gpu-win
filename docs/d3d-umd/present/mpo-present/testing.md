# 用户态叠加呈现的测试

## 单元测试

| 测试 | 覆盖什么 |
|---|---|
| `d3d10umd_mpo_present` | 开关三处的判定与次序；内核能力折成 DXGI 能力（含开关关、调用失败、只报 YUV、超过 8 个平面；内核报告 YUV 平面时 2 个能力组，组 0 是 `min(MaxRGBPlanes, 8)` 个 RGB 平面、组 1 是 `min(MaxYUVPlanes, 8)` 个 YUV 平面，组 1 的能力位加 `YUV`、内核没报 `StretchYUV` 时放大倍率 1.0，没有 YUV 平面时与改动之前逐项相同）；三族九个格式与 NV12、YUY2 报叠加位、P010 与 AYUV 不报，`OverlayFormatSupportBit` 只在 11.x 设备且开关开时回 `0x8000`；平面属性的每个枚举取值（含"未定""未指定"）、核对标志只带翻转两位（不带 `STATIC_CHECK`）；核对结果的八种组合；叠加颜色空间（0～24 与 CUSTOM 逐个取值按四种格式核对；`YCbCrFlags` 的 0、1、2、3、4、5、7 逐个换颜色空间，xvYCC 与未定义的位换不出来；核对与呈现共用的换算按平面格式取值：NV12 带限幅加 BT.709 得 8、带 xvYCC 换不出来，RGB 平面写 0）；呈现清单（单平面、两平面、开关关、平面数越界、没有分配句柄、子资源非 0；只提层 1、只提层 2、层号对调都放行并标出层号与下标不同，分配照平面表的次序；每平面的颜色空间：RGB 写 0、NV12 与 YUY2 按 `YCbCrFlags` 换算、1.4 给的 `ColorSpace` 原样用、xvYCC 整次拒绝） |

- 视频格式的完整应答（视频能力位或上叠加位）在 `d3d10umd_umd_policy` 第 49 节：NV12 `0xE0` → `0x80E0`、`0xC0` → `0x80C0`，YUY2 `0xE0` → `0x80E0`、`0xC0` → `0x80C0`，P010、AYUV 不变；10.x 设备或开关关时与视频能力位逐位相同。输入取开发板实测（NV12 `0xE0`、YUY2 `0xC0`）。
- 注册在 `src/panfrost/lib/kmod/meson.build`，suite 是 `panfrost`，只在 x64 host 运行。
- 真实输入：平面属性按 SDK 把每个枚举的"未定""未指定"取值都输入一遍；平面个数与层号用板上读数：第 3 版单平面翻页（平面数 1、层号 0）；dwm 只换叠加层的呈现（平面数 1、层号 1、`hAllocation=0x40006440`）；dwm 把应用缓冲放上叠加层的第一帧（两项，层 0 关、层 1 开）。三组都是开发板实测。能力的取值：第一个口内核改动后的期望值为 `MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 1 OverlayCaps 0x74`；开发板实测现值为第一个口 `MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 0 OverlayCaps 0x54`、第二个口 `MaxPlanes 2 MaxRGBPlanes 2 MaxYUVPlanes 0 OverlayCaps 0x54`（`mpo caps:` 行）。
- 运行方法：`pwsh -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\<目录>`。结果：`Ok: 52`、`Fail: 0`，其中 `d3d10umd_mpo_present: all passed`。
- 三个入口本身要设备与运行时回调，没有单测，靠上板日志判。

## 上板测试

上板用探针 `d3d11probe -mpo`：它先打每个输出的 `IDXGIOutput2::SupportsOverlays` 与 `IDXGIOutput3::CheckOverlaySupport`，再建一个可能被放到叠加平面上的窗口。

判据：

1. 内核注册表 `Mpo` = 0 时，`GetMultiplaneOverlayCaps` 行带内核返回的 1 个平面（只有桌面）；核对行对单平面返回 `TRUE`、两个以上返回 `FALSE`。用户态照内核的答案转，不另判。
2. `Mpo` = 2（探测档）时，`GetMultiplaneOverlayCaps` 行带内核的 `max_planes`、`max_rgb`；折出的 `MaxPlanes` 取两者的小值。核对行带平面数与内核答案。
3. 看有没有 `CheckMultiplaneOverlaySupport` 被系统调过（行在日志里），以及 `kernel Supported` 与 `nt=`。`nt=` 非 0 时先找同一时刻的 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… …` 一行（D3D11 与 D3D9 共用，`MpoKernel.cpp`），它把原值、短名与两个句柄都写出来：
   - `0xc0000008`（`STATUS_INVALID_HANDLE`）：内核不认识这次调用里的某个句柄。行里的 `kmt_hDevice=` 是核对现建的设备，`plane0_hResource=` 是分配句柄；运行时那个设备的 KMT 句柄在 UMD 内取不到、普通分配也没有资源句柄，两个正品都拿不到（见 [design.md](design.md) 的"没做与未验证"）。这个码说明这条路走不通，不是平面属性不合；改用运行时设备句柄与改用资源句柄都不在用户态驱动能做的范围内。
   - `0xc000000d`（`STATUS_INVALID_PARAMETER`）：UMD 交的字段内核不收（平面数、某个属性取值或标志）；把 `nt`、平面属性与内核同一时刻的 `disp.mpo: check source …` 行一起记下来。
   - 其它值：行尾写 `unknown status`，原值照抄，与内核日志同一时刻的行对照后记下来。
   - 0：内核返回成功，看 `kernel Supported` 判结果。
4. 有没有 `PresentMultiplaneOverlay` 或 `PresentMultiplaneOverlayCb` 行：前者说明系统经叠加呈现入口交帧（缺省 2.6 接口下是 `PresentMultiplaneOverlay1` 转入的同一入口），后者说明这一帧交出去了。
5. 全屏程序（`d3d9probe -fsblack`）运行时，dwm 的用户态日志：
   - 没有 `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED` 行；
   - 有 `plane order differs from layer order … hr=0x00000000 PresentPlaneCount=1 …: [0] layer 1 enabled 1 hAllocation=0x…` 行；
   - 同一时刻内核有一条第 3 版翻页行 `1 plane(s) in the call`，`plane 0: layer 1 enabled 1`，`addr` 是程序两份共享主表面之一的地址（该次运行集合变化行里层 1 的 `addr`）。地址对得上，说明运行时按下标把分配配回了平面表。
6. 日志里出现 `GetMultiplaneOverlayGroupCaps` 行：缺省 2.6 接口取得 1.6.1 表，表里有这一槽；出现这一行说明运行时调用了组能力入口。内核按第一个口（桌面窗口 CLUSTER2）报 `MaxYUVPlanes 1` 时组 0 应为 `NumPlanes=3 OverlayCaps=0xa2`、组 1 应为 `NumPlanes=1 OverlayCaps=0xe2`；第二个口与缺省布局只有组 0（`OverlayCaps=0xa2`），组 1 越界。记下读数按分配来源核对。
7. `mpo kernel: display adapter luid=` 行的 LUID 与 kmod 的 `pan_wddm_kmod: display adapter is adapter[…] … luid=` 行相同，并且是本驱动的 GPU 适配器（不是虚拟显示器的宿主）。
8. 叠加能力与格式位：第一个口（桌面窗口 CLUSTER2）的 `GetMultiplaneOverlayCaps` 行应带 `MaxYUVPlanes=1`、折出 `MaxPlanes=3 NumCapabilityGroups=2`；第二个口与缺省布局为 `NumCapabilityGroups=1`。探针记下的 `CheckOverlaySupport(NV12)` 与 `CheckOverlayColorSpaceSupport(NV12, 8)` 只作记录，是否收下由内核判。
9. NV12 的叠加位与解码交换链：会话 1 运行 `d3d11probe -dswap -seconds 2`（画面见 `docs/testing/board/graphics-probes/README.md` 的 `-dswap` 一节）。探针进程的用户态日志有 `CheckFormatSupport: fmt=103 DXGI_FORMAT_NV12 fl101=1 -> caps=0x80e0`；探针有 `dswap swapchain …` 行，`TEST dswap` 不是 `SKIP hr=0x80070057 reason=CreateDecodeSwapChainForCompositionSurfaceHandle`；至少一个输出的 `CheckOverlaySupport(NV12)` 的 `flags` 非 0。`-seconds 2` 只够约 5 次交帧，`TEST dswap` 可能因 `too few presents` 判 `FAIL`，这种情况只说明秒数不够。

> 注意：第 3、4 条决定叠加呈现这条路通不通，不是本模块单方面能改的（dwm 的叠加策略没有公开）。结论写进验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-08 | 30.0.1108.1907 | dwm 每一帧都经 `pfnPresentMultiplaneOverlay`（`PresentMultiplaneOverlayCb ok` 行）。全屏程序运行时，dwm 只换叠加层的呈现（`PresentPlaneCount=1`，`plane 0 (layer 1)`）被按"层号不等于下标"拒绝，dwm 记 `0x8898008D`、退出独立翻转并重建设备，事件记录约 11 秒内 7 轮。改为不判层号之后待复测（第 5 条） |
| 2026-11-08 | 30.0.1108.1954 | 通过：三个架构 `d3d9probe -fsblack` 都是 `frames=38～40`、`fills 0`，`fb_loop`、`fb_scanout` 通过，内核段 `visible 0` 0 行；dwm 用户态日志 `UNSUPPORTED 0`、`DestroyDevice 0`，有 3 行 `plane order differs from layer order … hr=0x00000000 PresentPlaneCount=1 VidPnSourceId=1: [0] layer 1 enabled 1`；事件记录 `0x8898008D` 0 次；内核的单平面翻页 `plane 0: layer 1 enabled 1 … window CLUSTER3 … addr da196000` 与 `da97f000` 交替，二者是程序的两份共享主表面；叠加打开期间读显示状态，得 `overlay CLUSTER3 … win_en 1 … window pa 0xDF899000, scanned pa 0xDF899000`，同一时刻 Linkr 截图是探针画的深灰。运行时按数组下标把分配配回平面表，叠加层上的画面正确上屏 |
