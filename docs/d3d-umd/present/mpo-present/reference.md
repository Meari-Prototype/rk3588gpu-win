# 用户态叠加呈现的开关与日志

本文件只列本模块的开关、日志行与返回码。纯逻辑与内核调用见 [design.md](design.md)。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `RK_UMD_MPO` | 恰好 `0` = 关；其它 = 开 | 开 | 进程内第一次需要叠加回答时读一次 |
| `C:\rock5t\rk_umd_mpo_off.txt` | 存在且不是目录 = 关 | 不存在 | 同上 |
| DLL 同目录的 `rk_umd_mpo_off.txt` | 存在且不是目录 = 关 | 不存在 | 同上 |

- 次序：环境变量 → 固定路径 → DLL 同目录。任一处判关即关，先命中的写进日志。
- 读一次就记住，改文件要重开进程才生效。dwm 来自 winlogon，设不了环境变量，用文件关。
- 内核另有一个多平面开关 `Mpo`，缺省 1。本开关开着、内核开关为 0 时，能力与核对按内核的答案转（1 个平面，只放行单平面）。

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `mpo switch:` | 开或关、来源、首次读取的调用点、这一档的说明 | 进程内第一次需要叠加回答时，开与关都打 |
| `mpo kernel: gdi32 export <名字> is missing` | 缺的那个导出名、gdi32 的句柄 | 缺任何一个用到的导出时，一次 |
| `GetMultiplaneOverlayCaps #n: reporting 0 planes, switch off (…)` | 开关来源、`hDevice`、`VidPnSourceId` | 开关关时 |
| `GetMultiplaneOverlayCaps #n: kernel max_planes=… max_rgb=… overlay_caps=0x… max_yuv=… stretch=… shrink=… -> MaxPlanes=… NumCapabilityGroups=… hDevice=… VidPnSourceId=… (nt=0x…)` | 内核的五个出参、`MaxYUVPlanes`、折出的 `MaxPlanes` 与组数、NTSTATUS | 内核返回成功时 |
| `GetMultiplaneOverlayCaps #n: reporting 0 planes: <原因>` | 原因（缺导出时带导出名）、NTSTATUS、`VidPnSourceId` | 内核没有成功时 |
| `GetMultiplaneOverlayGroupCaps #n: kernel overlay_caps=0x… stretch=… shrink=… max_yuv=… -> GroupIndex=… NumPlanes=… OverlayCaps=0x… StereoCaps=0x… hDevice=… VidPnSourceId=…` | 内核的能力位、倍率与 `MaxYUVPlanes`、这一组的五个字段 | D3D 运行时查询组能力且回答成功时（开发板实测没有出现过；出现时记下读数） |
| `GetMultiplaneOverlayGroupCaps #n: 0 planes: <GroupIndex 越界或没有能力组> (kernel <原因>, max_planes=… max_rgb=… max_yuv=…, nt=0x…) NumCapabilityGroups=… hDevice=… VidPnSourceId=… GroupIndex=…` | 原因、内核的平面数、`MaxYUVPlanes` 与 NTSTATUS、折出的组数 | 组号越界、开关关或内核查询失败时 |
| `mpo kernel: display adapter luid=…:… NumOfSources=… (kmod pan_wddm_kmod_find_display_adapter)` | 要查询的适配器的 LUID 与显示源个数 | 按采样，第一次取适配器时 |
| `CheckMultiplaneOverlaySupport #n: Supported=FALSE, switch off (…)` | 开关来源、`VidPnSourceId`、平面数 | 开关关时 |
| `CheckMultiplaneOverlaySupport #n: Supported=FALSE, plane count … out of range` | 平面数、`pPlaneInfo`、`VidPnSourceId` | 平面数不在 1～8 或平面表为空 |
| `CheckMultiplaneOverlaySupport #n: Supported=FALSE, plane N (layer N) hResource=… has no KMT allocation` | 平面号、层号、`hResource`、`VidPnSourceId` | 某个平面没有分配句柄 |
| `CheckMultiplaneOverlaySupport #n: Supported=FALSE, plane N (layer N) SubResourceIndex=M` | 平面号、层号、子资源号、`VidPnSourceId` | 某个平面的子资源号不是 0 |
| `CheckMultiplaneOverlaySupport #n: Supported=FALSE, plane N (layer N) YCbCrFlags=0x… format=… names no color space` | 平面号、层号、`YCbCrFlags` 的取值、资源格式、`hDevice`、`VidPnSourceId`、平面数；原因（xvYCC 或未定义的位，与呈现同一口径） | 某个 YUV 平面的 `YCbCrFlags` 换不出颜色空间，未调内核 |
| `CheckMultiplaneOverlaySupport #n: Supported=… kernel Supported=… FailingPlane=… TryAgain=… nt=0x…` | 最终答案、内核的答案、第一个失败的平面、重试位、NTSTATUS | 内核调用返回后 |
| `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… <短名> source=… planes=… kmt_hDevice=0x… plane0_hResource=0x…: <该看什么>` | NTSTATUS 原值与短名（`STATUS_INVALID_HANDLE`、`STATUS_INVALID_PARAMETER`、`unknown status`）、显示源、平面数、核对用的 KMT 设备句柄、第一个平面交的管理句柄，行尾一句说明这一侧缺哪个正品句柄 | 核对调用本身回非 0 时；按采样，D3D11 与 D3D9 共用这一处（`MpoKernel.cpp` 的 `MpoKernelCheck3`） |
| `CheckMultiplaneOverlaySupport #n: Supported=FALSE: <原因>` | 原因（缺导出时带导出名）、NTSTATUS、`VidPnSourceId`、平面数 | 内核入口缺失、适配器或设备打不开、枚举不到适配器 |
| `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED, switch off (…)` | 开关来源、`VidPnSourceId`、平面数 | 开关关时 |
| `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED, <原因>: plane N (layer M) …` | 原因、平面号、层号（`LayerIndex` 的原值）、`hResource`、`Enabled`、`hAllocation`、`SubResourceIndex`、`format`、`YCbCrFlags`、平面数 | 清单不合格 |
| `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED, no pfnPresentMultiplaneOverlayCb …` | 回调表、`VidPnSourceId`、平面数 | 运行时没给回调 |
| `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED, no runtime hContext …` | `VidPnSourceId`、平面数 | 取不到渲染上下文 |
| `PresentMultiplaneOverlayCb ok\|FAILED #n:` | HRESULT、`hRTDevice`、`pDXGIContext`、`hContext`、分配数、平面数 | 回调返回后 |
| `PresentMultiplaneOverlay #n: plane order differs from layer order, allocations handed over in plane-table order, hr=0x… PresentPlaneCount=… VidPnSourceId=…: [i] layer L enabled E hAllocation=0x… …` | 回调的 HRESULT、平面数、`VidPnSourceId`；每个平面的下标、层号（`LayerIndex` 原值）、是否开着、交出的分配句柄 | 回调返回后，平面表里有开着的平面层号不等于下标时；单独计数 |
| `PresentMultiplaneOverlay #n: yuv planes, hr=0x… PresentPlaneCount=… VidPnSourceId=…: [i] layer L format F ycbcr 0x… color space … …` | 回调的 HRESULT、平面数、`VidPnSourceId`；每个开着的 YUV 平面的下标、层号、资源格式、`YCbCrFlags` 与换算出的颜色空间 | 回调返回后，平面表里有开着的 YUV 平面时；单独计数 |
| `CheckMultiplaneOverlayColorSpaceSupport #n: Supported=… Format=… ColorSpace=…` | 答案、资源格式、颜色空间；不收时行尾写两类的收下集合 | 1.4 表的颜色空间核对入口被调用时 |

- 所有行都走统一采样：前 3 条全打，之后详细模式每 60 条一条、缺省每 1024 条一条。每帧成功不写日志。
- `mpo switch:` 的首行每个进程最多一行，不受采样影响；`mpo kernel:` 里只有缺导出那一行每个进程最多一行，选适配器那一行按采样打。

## 返回码

| 入口 | 条件 | 返回 |
|---|---|---|
| 五个 | 参数为空 | `E_INVALIDARG`（`0x80070057`） |
| 核对 | 设备已判丢失 | `D3DDDIERR_DEVICEREMOVED`，`Supported=FALSE` |
| 能力 | 任何最终结果 | `S_OK`（0 个平面也是返回成功） |
| 核对 | 开关关、取不到内核回答、内核返回不支持、平面没有分配句柄、子资源号非 0、`YCbCrFlags` 换不出颜色空间 | `S_OK`，`Supported=FALSE` |
| 组能力 | 组号越界、没有能力组、开关关 | `S_OK`，五个字段全 0 |
| 颜色空间核对 | 任何最终结果 | `S_OK`，`Supported` 写答案 |
| 呈现 | 设备已判丢失 | `D3DDDIERR_DEVICEREMOVED` |
| 呈现 | 开关关、清单不合格、没有回调、没有上下文 | `DXGI_DDI_ERR_UNSUPPORTED`（`0x887b0002`） |
| 呈现 | 回调返回 | 回调的 HRESULT 原样 |

内核回的 `nt` 里，`0xc0000008` 是 `STATUS_INVALID_HANDLE`：核对用的设备句柄与交上去的分配句柄都不是内核要的那个。它不是平面属性不合，判据是 `mpo kernel: CheckMultiPlaneOverlaySupport3 …` 那一行，含义与处理见 [README.md](README.md) 的排障表与 [design.md](design.md) 的"没做与未验证"。
