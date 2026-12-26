# 设计

WDDM 1.3 一档的设备函数表怎么填、建设备怎么分派、9 个新槽分别怎么回答。

## 表结构

`D3DWDDM1_3DDI_DEVICEFUNCS` 比 `D3D11_1DDI_DEVICEFUNCS` 多 9 项，前部同名同序同偏移：

| 项 | 11.1 表 | 1.3 表 | 依据 |
|---|---|---|---|
| 前部 | 155 项 | 155 项，同名同序 | `[SDK: um/d3d10umddi.h:5052-5246、:5717-5871]` |
| 尾部新增 | — | `pfnUpdateTileMappings`、`pfnCopyTileMappings`、`pfnCopyTiles`、`pfnUpdateTiles`、`pfnTiledResourceBarrier`、`pfnGetMipPacking`、`pfnResizeTilePool`、`pfnSetMarker`、`pfnSetMarkerMode` | `[SDK: um/d3d10umddi.h:5235-5245]` |
| 换签名 | `pfnCheckMultisampleQualityLevels`（无 `Flags`）、`pfnRelocateDeviceFuncs`（11.1 表指针） | 前者多一个 `Flags`，后者参数是 1.3 表指针 | `[SDK: um/d3d10umddi.h:5021-5027、:4960-4961]` |

- 项数按本构建编入的成员数算，是 155 与 164。文档里常写的 157、166 把两处 `#ifdef D3D10PSGP`（`pfnResetPrimitiveID`、`pfnSetVertexPipelineOutput`）也算上了；这两个槽在本构建的 WDK 头里没有编入，`d3d10umddi.h` 也不定义 `D3D10PSGP`。`static_assert(sizeof(...))` 核的是实际项数。
- 运行时是同一口径：11.1 路径已在开发板上运行过；同一份 x64 DLL 在电脑上运行 `-swdll` 时，`RK_UMD_DDI` 不设与 `13` 两档的 `-cs` / `-pipe` 结果逐项相同。`13` 建设备后运行时调用了 1.3 签名的 `CheckMultisampleQualityLevels`（日志先写 1.3 表与 155 + 9 项，随后是多重采样查询），说明运行时按 164 项的 1.3 表取槽。
- 前部同序由 `DeviceFuncsWddm.cpp` 的 `static_assert(offsetof(...))` 逐组核对：高频段起止、中频段起止、低频段起点、10.x 段尾、10.1 段起、11.0 段起、11.1 段起与表尾，共十处；`sizeof(D3D11_1DDI_DEVICEFUNCS)` 与 `offsetof(D3DWDDM1_3DDI_DEVICEFUNCS, pfnUpdateTileMappings)` 相等，整表多 9 个指针。

## 填表

1. `CreateDevice` 先按整张 1.3 表的大小 `memset` 清零。不能只靠 `FillDeviceFuncs11_1` 的清零：那条路径按接口选 11.0 / 11.1 表的大小清，1.3 表尾部的 9 个指针盖不到。
2. 调 `Device.cpp` 的 `FillDeviceFuncs11_1` 填 155 项。它按 11.1 表的成员类型逐项赋值，编译器核签名；与 10.0 表签名相同的项照旧用 10.x 实现，11.x 变签名与新增的项已经在用对应签名的实现，没有把旧函数强转进新槽。
3. 覆盖两个换签名的槽，再补 9 个新槽。填表语句赋给 1.3 表的成员类型，编译器逐项核签名。
4. 11.0 / 11.1 接口仍只调 `FillDeviceFuncs11_1`，表的大小与内容与接口升到 1.3 之前逐项相同。

`pfnRelocateDeviceFuncs` 的适配函数是空实现，与 11.1 的那个同：本驱动不重定位设备函数表。`pfnCheckMultisampleQualityLevels` 的适配按 `Flags` 分：

| `Flags` | 处理 |
|---|---|
| 0 | 转 10.x / 11.x 的实现，答案与旧接口逐值相同 |
| `D3DWDDM1_3DDI_CHECK_MULTISAMPLE_QUALITY_LEVELS_TILED_RESOURCE`（0x1） | 平铺资源的查询。按格式与采样数回答：1 与 4 个采样下可用的格式回 1 档，其余回 0 档并写一行原因 |
| 其它位 | 未定义取值，回 0 档并写一行原因 |

## 9 个新槽

能力类型 136（平铺资源）在平铺档上报 Tier 1（见下面的"能力类型 136、137"）。9 个新槽里 7 个平铺入口都已接上平铺实现（含各自的拒绝路径），两个标记入口是不做事的空实现。标记入口的作用是保险：被调到时不崩溃、日志写出类型与标志、不改变资源状态 `[参考: mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp 文件头]`。

| 槽 | 行为 | 日志要点 |
|---|---|---|
| `pfnUpdateTileMappings` | 已接上：区域与范围按 `TileMapping.h` 的纯函数解析，块到地址段按 `TileLayout.h` 算，映射表与页表经 panfrost 的平铺地址入口更新；失败时把映射表恢复原状 | 拒绝与页表更新失败时写资源、字段与取值；成功不写日志 |
| `pfnGetMipPacking` | 已接上：按资源上记的打包 mip 数与打包块数回答两个出参；没有打包 mip（含平铺缓冲与标准块资源）时两个出参都是 0 | 非平铺资源被查询时写一行原因，仍回 0 |
| `pfnCopyTileMappings`、`pfnCopyTiles`、`pfnUpdateTiles`、`pfnTiledResourceBarrier`、`pfnResizeTilePool` | 已接上：`CopyTileMappings` 把源映射拷到目的并支持失败回滚；`CopyTiles`、`UpdateTiles` 经 CPU 按 64 KiB 块拷贝或更新；`TiledResourceBarrier` 提交待执行批次并加内存屏障；`ResizeTilePool` 增长/缩小池并按引用收回段 | 拒绝与失败时写资源或池、字段与取值；成功不写日志 |
| `pfnSetMarker`、`pfnSetMarkerMode` | 记日志后不做事 | 类型与标志 |

- 7 个平铺入口都不再"记日志后不做事"：`UpdateTileMappings` 改映射表与页表，`GetMipPacking` 回答打包 mip 的两个出参，其余五项见上表；只有两个标记入口保留"记一行原因后不做事"的语义 `[参考: mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp 的 TiledUpdateTileMappings、TiledGetMipPacking、TiledCopyTileMappings、TiledCopyTiles、TiledUpdateTiles、TiledResourceBarrier、TiledResizeTilePool]`。
- 平铺入口的拒绝路径向运行时回 `E_OUTOFMEMORY`：资源不是平铺资源、映射表或页表更新失败、平铺池或区域不合法时记一行原因并回这个码，与建资源的写法一致；上报了 Tier 1 之后运行时会调这些入口，日志足够定位。成功路径不写日志。
- 日志限频：每个入口前 3 次全打，之后每 1024 次一行（`Debug.h` 的 `d3d10umd_log_slot`）。

## 能力类型 136、137

两类能力由 `UmdPolicy.h` 的纯函数 `D3D11CapsAnswer` 回答，`Adapter.cpp` 的 `GetCaps` 把应答拷进运行时给的结构；`DataSize` 小于 4 字节时不写，仍回 `S_OK`（与其它类型同一写法）。

| 类型 | WDK 名称 | 应答结构 | 值 | 依据 |
|---|---|---|---|---|
| 136 | `D3DWDDM1_3DDICAPS_D3D11_OPTIONS1` | `D3DWDDM1_3DDI_D3D11_OPTIONS_DATA1::TiledResourcesSupportFlags` | `D3DWDDM1_3DDI_TILED_RESOURCES_TIER_1_SUPPORTED`（0x1）：平铺资源 Tier 1；软件屏与 FL 11_0 以下回 0 | `[SDK: um/d3d10umddi.h:7218、:7362-7369、:7372-7375]` |
| 137 | `D3DWDDM1_3DDICAPS_MARKER` | `D3DWDDM1_3DDI_MARKER_TYPE` | `D3DWDDM1_3DDI_MARKER_TYPE_NONE`（0） | `[SDK: um/d3d10umddi.h:7219、:7377-7379、:5035-5039]` |

- 类型 136 在平铺档上报 Tier 1，不是"没有回答"：运行时据此把应用侧的 `D3D11_FEATURE_DATA_D3D11_OPTIONS1` 中 `TiledResourcesTier` 与 `ClearViewAlsoSupportsDepthOnlyFormats` 填 1，`MinMaxFiltering` 仍为 0（Tier 2 才报）。其中 `ClearViewAlsoSupportsDepthOnlyFormats` 由类型 136 回答的 `& 1` 推出，不按接口版本决定；接口是 11.1 还是 1.3 结果相同，实测见 [测试](testing.md)。
- 平铺档是接口不低于 1.3、报告的最高档到 11_0 及以上（缺省 11_1；与类型 129 的计算位用同一个"11_0 报不报"的判定，见[功能等级上报](../../feature-level/reporting/README.md)）且不是软件屏；软件屏（`RK_D3D10_SW=1`）与最高档在 10_x 时回 0。
- 类型 137 同理：回 `NONE` 之后应用侧的 `D3D11_FEATURE_DATA_MARKER_SUPPORT::Profile` 为 0。
- 类型 136 报 Tier 1 之后，137 不变；最小与最大值过滤仍不报（归 [最小值与最大值过滤](../minmax-filter/README.md)）。

## 建设备分派

`CreateDevice` 的接口 `switch` 增加 `D3DWDDM1_3_DDI_INTERFACE_VERSION` 一档：

- `is11_x` 与新的 `is13` 都置真：1.3 接口建的设备与 11.x 一样是 11.x 家族的设备（`Device::d3d11`、`Device::fl101` 的口径不变）。
- 收的条件是回退开关没开、D3D11.1 接口开关开着、`RK_UMD_DDI` 的上限不低于 `13`。上限用 `d3d10umd_ddi_limit` 现读，与 `GetSupportedVersions` 同一口径。
- 表分派：`is13` 调 `FillDeviceFuncsWddm1_3`，`is11_x` 调 `FillDeviceFuncs11_1`，10.x 走原来的 10.0 填表。
- 接口行与选表行各写一行日志，行样见 [接口](reference.md)。

WDDM 2.0 及更高的接口值（`0x000b0020` 起）在本阶段还没有表：这类 `CreateDevice` 会单独写一行拒绝原因（表未接、开关上限是多少），而不是落进通用的拒绝行，免得被当成开关问题。接口值常量写在 `UmdPolicy.h`，`Device.cpp` 用真实 WDK 宏 `static_assert` 核对。

## DXGI 基础表

`DxgiTableFor` 对接口 `>= 0x000b0010` 判 1.3。收 1.3 接口后 `CreateDevice` 填 1.3 表的全部 18 项：`pfnGetMultiplaneOverlayGroupCaps`、两个保留槽、`pfnPresent1`（取第一个面转 `_Present`）、`pfnCheckPresentDurationSupport`（最接近值 0/0）。`DXGI_TABLE_MATCH` 只判到 1.3：2.0 起的接口值在 WDK 里已属 `IS_DXGI1_4_BASE_FUNCTIONS` 的 1.4 表，而 `DxgiTableFor` 本阶段仍给 1.3 表，2.x 建设备在 `CreateDevice` 被拒；接 1.4、1.5 表时再补这档断言与判法。
