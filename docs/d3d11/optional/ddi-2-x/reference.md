# 接口

WDDM 2.0～2.6 四档的接口值、表内容、新槽、能力类型、DXGI 表、开关与日志行。

## 接口值

| 档 | 接口值 | 构建号 | 上报的原值 | 开关取值 |
|---|---|---|---|---|
| 2.0 | `0x000b0020` | 9 | `0x000b002000090000` | `RK_UMD_DDI=20` |
| 2.1 | `0x000b0022` | 2 | `0x000b002200020000` | `RK_UMD_DDI=21` |
| 2.2 | `0x000b0023` | 5 | `0x000b002300050000` | `RK_UMD_DDI=22` |
| 2.6 | `0x000b0027` | 4 | `0x000b002700040000` | `RK_UMD_DDI=26` |

- 接口值是 `(11 << 16) | minor`，minor 依次是 32、34、35、39 `[SDK: um/d3d10umddi.h:7815、:7865、:7879、:7915]`；上报的原值是接口值左移 32、构建号左移 16（`UmdPolicy.h` 的 `DDI_SUPPORTED_D3DWDDM2_x`）。
- 版本表按上限追加：`111` 报 7 项，`13` 报 8 项，`20` 报 9 项，`21` 报 10 项，`22` 报 11 项，`26` 报 12 项；缺省 26。低档各项仍全部列出，运行时挑最高。完整次序见[设备创建 › 接口版本表](../../../d3d-umd/loading/device-creation/reference.md)。
- 2.0 的构建号在 WDK 头里经历 5～9 几次改写，最终宏是 9；运行时是否收录 2.0 的旧原值不影响判据（它按接口值与构建号两个数判，见[设计](design.md)的"运行时判据"）。

## 表内容

| 段 | 2.0（168） | 2.1（170） | 2.2（174） | 2.6（176） |
|---|---|---|---|---|
| 公共前部（与 11.1 表同名同序） | 155 | 155 | 155 | 155 |
| 1.3 新增的 9 项 | 9 | 9 | 9 | 9 |
| 2.0 新增 4 项 | 4 | 4 | 4 | 4 |
| 2.1 同步令牌 2 项 | — | 2 | 2 | 2 |
| 2.2 着色器缓存会话 4 项 | — | — | 4 | 4 |
| 2.6 扫描输出 2 项 | — | — | — | 2 |
| 换签名的槽 | 12 | 13 | 14 | 15 |

- "换签名的槽"逐档含 `pfnRelocateDeviceFuncs`（每档的参数类型不同），2.0 另有 11 个（五组视图/状态/查询的 10 项加 `pfnFlush`）。
- 项数按本构建编入的成员数算。含 `#ifdef D3D10PSGP` 的头文件口径是 170/172/176/178；本构建不定义 `D3D10PSGP`，`static_assert(sizeof(...))` 核的是 168/170/174/176。
- 表里没有空槽。

### 2.1 的两个同步令牌入口

| 入口 | 签名要点 | 行为 |
|---|---|---|
| `pfnAcquireResource` | `(HDEVICE, HRESOURCE, HANDLE hSyncToken)`，资源可为空 | 先 `Flush`，再把令牌与本设备的渲染上下文交给 `pfnAcquireResourceCb`，运行时在这个上下文上排 GPU 等待 |
| `pfnReleaseResource` | 同上 | 先 `Flush`，再交给 `pfnReleaseResourceCb`，运行时在这个上下文上排信号 |

参数与内核回调 `D3DDDIARG_SYNCTOKEN` 的 `hResource` / `hSyncToken` 对应 `[SDK: um/d3d10umddi.h:6083、:6290-6291；um/d3dumddi.h:2923-2927]`。取用理由见[设计](design.md)的"2.1 的两个同步令牌入口"。

### 2.2 的四个着色器缓存会话入口

`pfnCalcPrivateShaderCacheSessionSize`（回私有区大小：一个运行时会话句柄）、`pfnCreateShaderCacheSession`、`pfnDestroyShaderCacheSession`、`pfnSetShaderCacheSession` 的实现与生命周期见 [运行时着色器缓存 › 接口](../shader-cache/reference.md)。签名见 `[SDK: um/d3d10umddi.h:6299-6302]`。

### 2.6 的两个扫描输出入口

| 入口 | 签名要点 | 行为 |
|---|---|---|
| `pfnQueryScanoutCaps` | `(…, HRESOURCE, UINT Subresource, VidPnSourceId, UINT PlaneIdx, D3DWDDM2_6DDI_SCANOUT_FLAGS *pFlags)` | 按资源布局填标志：AFBC 资源 `UNPREDICTABLE_TIMING`（4），线性资源 `NONE`（0）；记一行原因 |
| `pfnPrepareScanoutTransformation` | `(…, HRESOURCE, UINT Subresource, VidPnSourceId, UINT PlaneIdx, D3D10_DDI_RECT *pSubRect)` | 提交设备上未提交的命令（不等 GPU），记一行原因；资源与呈现状态不变 |

标志的三个位是 `TRANSFORMATION_REQUIRED = 1`、`TRANSFORMATION_DESIRED = 2`、`UNPREDICTABLE_TIMING = 4` `[SDK: um/d3d10umddi.h:6521-6527]`；本驱动不置前两位，只按布局置 `UNPREDICTABLE_TIMING`。判定与原因串见 [扫描变换与前缓冲渲染 › 参考](../../../d3d-umd/present/scanout-transform/reference.md)。

## 能力类型

| 类型 | WDK 名称 | 结构 / 应答 | 本驱动的值 |
|---|---|---|---|
| 143 | `D3DWDDM2_0DDICAPS_D3D11_OPTIONS2` | `D3DWDDM2_0DDI_D3D11_OPTIONS2_DATA` | 0 |
| 145 | `D3DWDDM2_0DDICAPS_MEMORY_ARCHITECTURE` | `D3DWDDM2_0DDI_MEMORY_ARCHITECTURE_CAPS` | 0、0（本阶段） |
| 146 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT_SETS` | `DeviceDependentSwizzleCount`、`SupportsStandardSwizzle64KTile` | 0、0 |
| 147 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT`（旧结构） | `D3DWDDM2_0DDI_DEVICE_DEPENDENT_SWIZZLE_LAYOUT_CAPS` | 全 0 |
| 149 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT` | `D3DWDDM2_0DDI_TEXTURE_LAYOUT_CAPS` | 全 0 |
| 150 | `D3DWDDM2_0DDICAPS_SWIZZLE_PATTERN` | `D3DWDDM2_0DDI_SWIZZLE_PATTERN_DESC` | 全 0 |
| 151 | 当前 WDK 未定义枚举名 | — | 全 0 |
| 152 | `D3DWDDM2_0DDICAPS_D3D11_OPTIONS3` | `D3DWDDM2_0DDI_D3D11_OPTIONS3_DATA` | 0 |
| 153 | `D3DWDDM2_0DDICAPS_GPUVA_CAPS` | `D3DWDDM2_0DDI_GPUVA_CAPS_DATA` | 40 |
| 154 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT1` | 逐布局查询 | 全 0 |
| 155 | `D3DWDDM2_2DDICAPS_SHADERCACHE` | `D3DWDDM2_2DDI_SHADERCACHE_DATA` | 1（请求运行时缓存） |
| 156 | `D3DWDDM2_2DDICAPS_TEXTURE_LAYOUT` | `D3DWDDM2_2DDI_TEXTURE_LAYOUT_CAPS`（16 字节） | 全 0 |
| 157 | `D3DWDDM2_2DDICAPS_SWIZZLE_PATTERN` | `D3DWDDM2_2DDI_SWIZZLE_PATTERN_DESC`（232 字节） | 全 0 |

- 应答由 `UmdPolicy.h` 的纯函数 `Wddm20CapsAnswer` 给出，`Adapter.cpp` 的 `GetCaps` 把可放下的 DWORD 数拷进出参；其余部分保持 `GetCaps` 入口按 `DataSize` 的清零值。
- `DataSize` 小于结构、小于 4 字节时为 0 个 DWORD，没有越界写。
- 类型 156 在任何 `DataSize` 下都回 `S_OK`（`GetCaps` 的返回值与类型无关）；返回错误码会把建设备判成失败 `0x887a0020`。
- 类型 155 的 1 见[运行时着色器缓存](../shader-cache/reference.md)；类型 145、152 的应答见[设计](design.md)的"能力应答"。

## DXGI 基础函数表

| 接口 | 表版本 | 项数 |
|---|---|---|
| `>= 0x000b0020`（2.0） | 1.4 | 21 |
| `>= 0x000b0022`（2.1 起） | 1.5 | 22 |

- 1.4 的新项是 `pfnTrimResidencySet`、`pfnCheckMultiplaneOverlayColorSpaceSupport`、`pfnPresentMultiplaneOverlay1`；1.5 换让出槽并加 `pfnReclaimResources1` `[SDK: um/dxgiddi.h:737-791]`。
- 取舍见[设计](design.md)的"DXGI 基础函数表"：驻留集收下不动、颜色空间查询回 `FALSE` 并写原因、多平面叠加转 1.2 入口、收回走资源级路径并按 `D3DDDI_RECLAIM_RESULT` 回 OK。

## 开关

- `RK_UMD_DDI`：进程环境变量，只认 `111`、`13`、`20`、`21`、`22`、`26`。不设时缺省 26（报 12 项）；`111` 是关闭开关（报 7 项，只到 11.1）。
- 另有两处关闭开关，读法与优先次序同 D3D11.1 接口：`C:\rock5t\rk_umd_ddi111.txt`、DLL 同目录的 `rk_umd_ddi111.txt`。次序是环境变量 → 固定路径 → DLL 同目录，前面的赢；环境变量设成不认得的值时按不设处理并限频写一行原因。
- 只在 D3D11.1 接口开关开着、回退开关没开时追加 2.x 的项。
- 建设备的上限与上报同一口径：收 2.0 / 2.1 / 2.2 / 2.6 接口分别要求接口档不低于 `20` / `21` / `22` / `26`。
- 一个适配器内 `d3d11`（接口开关）只读一次，`RK_UMD_DDI` 每次 `GetSupportedVersions` 与 `CreateDevice` 现读。

## 日志

行样取自电脑上的 `-swdll` 运行（`RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`）：

```
GetSupportedVersions: ddi switch: on -> interface ceiling 26 (env RK_UMD_DDI=26; the ceiling applies only while the D3D11.1 interface switch is on)
GetSupportedVersions: reporting 14 versions
GetSupportedVersions:   [10] 0x000b002000090000
GetSupportedVersions:   [11] 0x000b002200020000
GetSupportedVersions:   [12] 0x000b002300050000
GetSupportedVersions:   [13] 0x000b002700040000
```

| 行 | 什么时候出现 |
|---|---|
| `GetSupportedVersions: ddi switch: on -> interface ceiling <档>` | 每次判定（缺省 26、环境变量选档或关闭文件命中），前 3 次与档位变化时 |
| `GetSupportedVersions: reporting <n> versions` | 每次询问版本表 |
| `CreateDevice: WDDM2.x DDI device (FL …)` | 收了对应档的接口 |
| `CreateDevice: using the WDDM 2.x DDI device funcs table (…)` | 同上，写公共前部的项数与本档的新槽 |
| `CreateDevice: REJECT Interface=0x… (the requested higher-version device funcs table is not implemented; …)` | 接口高于 2.6 |
| `CreateDevice: REJECT Interface=0x… (a WDDM 2.x device requires fl101 to be enabled; …)` | 回退开关关着 |
| `CreateDevice: REJECT Interface=0x… (a WDDM 2.x device requires d3d11 to be enabled; …)` | D3D11.1 开关关着 |
| `CreateDevice: REJECT … (the WDDM 2.x interface exceeds the configured RK_UMD_DDI limit; …)` | 接口档不够 |
| `CreateDevice: REJECT object=… field=pWDDM2_xUMCallbacks …` | 核心层回调缺 `pfnSetErrorCb` |
| `GetCaps: WDDM 2.0 caps type=156 DataSize=16 words=2 w0=0x0 w1=0x0` | 询问 143～157 中本阶段回答的类型，每建设备一次（156 是必须回答成功的那一类） |
| `AcquireResource #n: resource=… token=… context=… -> pfnAcquireResourceCb hr=0x…` | 2.1 设备上 `ID3D11DeviceContext4::Wait` 或交帧前取用缓冲（限频；回调失败时每次都写） |
| `ReleaseResource #n: resource=… token=… context=… -> pfnReleaseResourceCb hr=0x…` | 交帧后放开缓冲（同上） |
| `AcquireResource #n: SKIP object=… field=<DeviceLost、回调名或 runtime context> value=… resource=… token=…: <原因>` | 令牌没有交给运行时（限频；`ReleaseResource` 同样）：设备已丢失、回调为空，或纯软件构建没有运行时上下文 |
| `CreateShaderCacheSession #n: session=… rtSession=… recorded` | 2.2 设备上建缓存会话（限频）；其余会话事件见 [运行时着色器缓存 › 接口](../shader-cache/reference.md) |
| `QueryScanoutCaps #n: … flags=0x… reason="…"` | 2.6 设备上询问扫描输出，按资源布局回答（每种回答第一次全写，之后每 1024 次一行汇总；字段与原因串见 [扫描变换与前缓冲渲染 › 参考](../../../d3d-umd/present/scanout-transform/reference.md)） |
| `PrepareScanoutTransformation: no transformation is reported for this resource; …` | 2.6 设备上要求准备扫描变换，驱动只提交未提交的命令 |

- 拒绝行写对象（设备、资源、会话）、字段与取值，同一个原因之后只计数。
- 各桩的行限频：前 3 次全打，之后每 1024 次一行。类型 153 的应答行 `w0=0x28`；全 0 的类型 `w0=0x0`。
