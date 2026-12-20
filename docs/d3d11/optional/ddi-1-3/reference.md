# 接口

WDDM 1.3 一档的接口值、表内容、入口、日志行与开关。

## 接口值

| 项 | 值 | 依据 |
|---|---|---|
| 接口值 | `0x000b0010` | `D3DWDDM1_3_DDI_INTERFACE_VERSION`，`[SDK: um/d3d10umddi.h:7797]` |
| 构建号 | 1 | `D3DWDDM1_3_DDI_BUILD_VERSION` |
| 上报的原值 | `0x000b001000010000` | 接口值左移 32、构建号左移 16（`UmdPolicy.h` 的 `DDI_SUPPORTED_D3DWDDM1_3`） |
| 开关取值 | `RK_UMD_DDI=13` | 见下面的"开关" |

- 版本表在 11.1 之后追加这一项，共 10 项（`GetSupportedVersions` 的 `reporting 10 versions`）。低档各项仍全部列出，运行时挑最高。
- 下一档接口值是 `0x000b0020`（`D3DWDDM2_0_DDI_INTERFACE_VERSION`，构建号 9）。2.0 及更高的各档表由 [WDDM 2.x 接口表](../ddi-2-x/README.md)负责，`CreateDevice` 按接口档上限选填；上限不够或接口高于 2.6 时拒绝，原因见[接口 › 日志](../ddi-2-x/reference.md#日志)。

## 表内容

`D3DWDDM1_3DDI_DEVICEFUNCS`，`[SDK: um/d3d10umddi.h:5052-5246]`。

| 段 | 项数 | 处理 |
|---|---|---|
| 前部（与 11.1 表同名同序） | 155 | 由 `FillDeviceFuncs11_1` 填，含 11.0 新增段的桩与后续换成真实现的入口 |
| `pfnCheckMultisampleQualityLevels` | 1 | 1.3 签名（多一个 `Flags`），适配函数在 `Flags` 为 0 时转旧实现 |
| `pfnRelocateDeviceFuncs` | 1 | 1.3 签名（参数是 1.3 表指针），空实现 |
| 平铺资源 | 7 | 7 项都已接上平铺实现（`pfnUpdateTileMappings`、`pfnCopyTileMappings`、`pfnCopyTiles`、`pfnUpdateTiles`、`pfnTiledResourceBarrier`、`pfnGetMipPacking`、`pfnResizeTilePool`），含各自的拒绝路径 |
| 标记入口 | 2 | 不做事：`pfnSetMarker`、`pfnSetMarkerMode` |

- 表里没有空槽：155 项前部全部有实现或桩；尾部 9 项里 7 个平铺入口都已接上、两项标记入口不做事。
- 平铺资源 7 项的参数结构是 `D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE`、`D3DWDDM1_3DDI_TILE_REGION_SIZE` 与三个范围数组（`pRangeFlags`、`pTilePoolStartOffsets`、`pRangeTileCounts`）`[SDK: um/d3d10umddi.h:4898-4930、:4963-4975]`。
- `pfnCheckMultisampleQualityLevels` 的 `Flags` 只有一位：`D3DWDDM1_3DDI_CHECK_MULTISAMPLE_QUALITY_LEVELS_TILED_RESOURCE = 0x1` `[SDK: um/d3d10umddi.h:4951-4954]`。
- `pfnSetMarkerMode` 的类型枚举是 `D3DWDDM1_3DDI_MARKER_TYPE`（`NONE`、`PROFILE`）`[SDK: um/d3d10umddi.h:5035-5039]`。

## 能力类型

| 类型 | WDK 名称 | 结构 / 应答 | 本驱动的值 |
|---|---|---|---|
| 136 | `D3DWDDM1_3DDICAPS_D3D11_OPTIONS1` | `D3DWDDM1_3DDI_D3D11_OPTIONS_DATA1::TiledResourcesSupportFlags`（`DataSize` 4 字节） | `D3DWDDM1_3DDI_TILED_RESOURCES_TIER_1_SUPPORTED`（0x1）：平铺资源 Tier 1；软件屏与 FL 11_0 以下回 0 |
| 137 | `D3DWDDM1_3DDICAPS_MARKER` | `D3DWDDM1_3DDI_MARKER_TYPE`（`DataSize` 4 字节） | `D3DWDDM1_3DDI_MARKER_TYPE_NONE`（0） |

- 136 回答的位是 `D3DWDDM1_3DDI_TILED_RESOURCES_TIER_1_SUPPORTED` `0x1` 与 `..._TIER_2_SUPPORTED` `0x2` `[SDK: um/d3d10umddi.h:7362-7369]`；本驱动只置 Tier 1，不置 Tier 2。
- 137 的枚举只有 `NONE` 与 `PROFILE` `[SDK: um/d3d10umddi.h:5035-5039]`；本驱动回 `NONE`，即不支持时间戳标记。
- 两类的应答都在 `UmdPolicy.h` 的 `D3D11CapsAnswer` 里；应用侧看到的字段见 [设计](design.md) 的"能力类型 136、137"。

## DXGI 基础表

接口 `>= 0x000b0010` 时给 1.3 版（18 项）`[SDK: um/dxgiddi.h:710-730]`。相对 1.2 表多 `pfnGetMultiplaneOverlayGroupCaps`、两个保留槽、`pfnPresent1`、`pfnCheckPresentDurationSupport`。多平面叠加仍不支持，保留槽填 `_DxgiReserved`。

## 开关

- `RK_UMD_DDI`：进程环境变量，只认 `111`、`13`、`20`、`21`、`22`、`26`。不设时缺省 26（报 12 项）；`111` 是关闭开关（报 7 项，只到 11.1）。
- 只在 D3D11.1 接口开关开着、回退开关没开时追加 1.3 及更高的项；另有两处关闭开关 `C:\rock5t\rk_umd_ddi111.txt` 与 DLL 同目录的 `rk_umd_ddi111.txt`，读法与优先次序同 D3D11.1 接口的关闭开关。
- 建设备的上限与上报同一口径：`CreateDevice` 收 1.3 接口要求接口档不低于 `13`。
- 一个适配器内 `d3d11`（接口开关）只读一次，`RK_UMD_DDI` 每次 `GetSupportedVersions` 与 `CreateDevice` 现读。

## 日志

行样取自电脑上的 `-swdll` 运行（`RK_UMD_FL11=1`、`RK_UMD_DDI=13`、`RK_D3D10_FAKE_SCREEN=pan10`）：

```
OpenAdapter10_2: ACCEPT process fl11probe.exe (default) #1
GetSupportedVersions: ddi switch: on -> interface ceiling 13 (env RK_UMD_DDI=13; the ceiling applies only while the D3D11.1 interface switch is on)
GetSupportedVersions: reporting 10 versions
GetSupportedVersions:   [9] 0x000b001000010000
CreateDevice: Interface=0x000b0010 Version=0x00010000 Flags=0x00000006
CreateDevice: WDDM1.3 DDI device (FL 11_1)
CreateDevice: using the WDDM 1.3 DDI device funcs table (155 shared entries + 9 new slots: tiled entries implemented, markers no-op; CheckMultisampleQualityLevels has the 1.3 signature)
CreateDevice: DXGI base table 1.3 (1.2 entries + Present1/CheckPresentDurationSupport, MPO unsupported)
```

| 行 | 什么时候出现 |
|---|---|
| `GetSupportedVersions: ddi switch: on -> interface ceiling <档>` | 每次判定（缺省 26、环境变量选档或关闭文件命中），前 3 次与档位变化时 |
| `CreateDevice: WDDM1.3 DDI device (FL …)` | 收了 1.3 接口 |
| `CreateDevice: using the WDDM 1.3 DDI device funcs table (…)` | 同上，写表的段与桩 |
| `CreateDevice: REJECT Interface=0x… (the requested higher-version device funcs table is not implemented; …)` | 接口高于 2.6 时；2.x 各档的拒绝原因与行样见 [WDDM 2.x 接口 › 日志](../ddi-2-x/reference.md#日志) |
| `CheckMultisampleQualityLevels #n: REJECT tiled-resource MSAA query (…)` | 1.3 设备上带平铺位的多重采样查询 |
| `GetCaps: D3D11.1 caps type=136 words=1 w0=0x1 w1=0x0` | 接口 1.3 上运行时询问类型 136，每建设备一次；平铺档报 Tier 1，软件屏或 FL 11_0 以下为 `w0=0x0` |
| `GetCaps: D3D11.1 caps type=137 words=1 w0=0x0` | 同上，类型 137 |
| `CopyTiles #n: REJECT resource=… field=Flags value=0x… limit=0x7: exactly one copy direction and the optional NO_OVERWRITE are allowed` 等 | 平铺入口的拒绝路径被调到；只记一行日志，映射表与平铺池不变 |
| `SetMarker #n: no-op: timestamp markers not supported (…)` | 标记入口被调到 |

- 日志限频：每个入口前 3 次全打，之后每 1024 次一行（`Debug.h` 的 `d3d10umd_log_slot`）。
