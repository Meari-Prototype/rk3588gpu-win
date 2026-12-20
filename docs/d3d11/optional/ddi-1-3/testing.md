# 测试

编译期核对、单测、探针与电脑上的 `-swdll` 运行；最后写已知限制。

## 编译期核对

`DeviceFuncsWddm.cpp` 的 `static_assert` 与前部偏移、尾部起点、整表项数绑定；`Device.cpp` 的 `static_assert` 把 `UmdPolicy.h` 的接口值常量与 WDK 宏绑定；`DxgiFns.cpp` 的 `DXGI_TABLE_MATCH` 把 10.0～1.3 各档的 DXGI 判法与 WDK 宏同判（2.x 接口不判：`DxgiTableFor` 本阶段只到 1.3，而 WDK 的 `IS_DXGI1_4_BASE_FUNCTIONS` 已属 1.4 表，2.x 建设备被拒，见 [设计](design.md)）。表结构或接口值漂移时编不过，不需要运行时判据。项数另有运行时同口径的证据：11.1 路径已在开发板上运行过；同一份 x64 DLL 在电脑上运行 `-swdll`，`RK_UMD_DDI` 不设与 `13` 两档的 `-cs` / `-pipe` 结果逐项相同；`13` 建设备后运行时调用了 1.3 签名的 `CheckMultisampleQualityLevels`（见"电脑上的 `-swdll`"）。

## 单测

- mesa 单测（`mesa\build.ps1 -Arch x64 -Test`）：124 条，`Ok: 123  Fail: 0  Skipped: 1`。`UmdPolicy_test` 新增第 43 节，覆盖类型 136 的应答（平铺档、软件屏与 FL 11_0 以下）、`DataSize` 小于结构时的写回，以及 `FORMAT_SUPPORT_TILED` 的格式判据；类型 136、137 的应答值另在第 18 节逐值核对。
- 着色器单测与探针编译不在本次改动的自测范围内。

## 探针

全部离屏运行，不建窗口。

| 命令 | 结果 |
|---|---|
| `fl11probe -warp -opt -fl 11_1` | `RESULT pass=8 fail=0 skip=0 exit=0 fl=11_1`；本项目设备一项只打印（`opt_caps`），WARP 参照组通过 |
| `fl11probe -warp -rep -fmt -f111 -fl 11_1` | `RESULT pass=20 fail=0 skip=0`，逐行与开工基线相同（只有适配器 LUID 因开机不同） |

## 电脑上的 `-swdll`

用公共自测 4 的 x64 DLL（`mesa/out/<时间>-x4umd/x64/libgallium_d3d10.dll`，`source.txt` 的 `src` 是 `mesa\src\mesa-26.0.8`、`arch` 是 `x64`），设 `RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`，运行 `-swdll <DLL> -rep -fl 11_1`：

| `RK_UMD_DDI` | 结果 | 设备接口 | 应用侧 `D3D11_OPTIONS1` |
|---|---|---|---|
| `111`（当时的缺省） | `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1` | `Interface=0x000b000f`（9 项） | `TiledResourcesTier=0 MinMaxFiltering=0 ClearViewAlsoSupportsDepthOnlyFormats=0 MapOnDefaultBuffers=0` |
| `13` | `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1` | `Interface=0x000b0010`（10 项），`WDDM1.3 DDI device (FL 11_1)` | `TiledResourcesTier=1 MinMaxFiltering=0 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1` |
| `26` | `RESULT pass=1 fail=1 skip=5 exit=1 fl=none`：`TEST device_created FAIL dut hr=0x80004005` | `CreateDevice: Interface=0x000b0027`，`WDDM2.6 DDI device (FL 11_1)`；设备建成后运行时在软件 KMT 路径失败（见"已知限制"） | 无设备，未查询 |

- `111` 与 `13` 两档都通过 `device_created` 与 `rep_levels` / `rep_options`，`fl=11_1`；不设（缺省 26）按已知限制失败。
- `13` 档的驱动日志有 `CreateDevice: WDDM1.3 DDI device (FL 11_1)` 与 `using the WDDM 1.3 DDI device funcs table`，行样见 [接口](reference.md)。
- `ClearViewAlsoSupportsDepthOnlyFormats` 在接口 1.3 上为 1：运行时的判据是类型 136 的回答 `& 1`，不是接口版本。驱动日志同一进程内有 `GetCaps: D3D11.1 caps type=136 words=1 w0=0x1 w1=0x0`；`MinMaxFiltering` 同理由类型 136 的回答 `& 6` 推出，Tier 1 的回答是 0x1，仍为 0。

## 类型 136、137 的实测

`13` 档用 `-swdll <DLL> -opt -fl 11_1`（同一套环境变量）可以在应用侧读到这两类的下游字段：

```
    opt_caps dut D3D11_OPTIONS1 TiledResourcesTier=1 MinMaxFiltering=0 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
    opt_caps dut D3D11_OPTIONS2 TiledResourcesTier=1 MapOnDefaultTextures=0 StandardSwizzle=0 UnifiedMemoryArchitecture=0
    opt_caps dut MARKER_SUPPORT Profile=0
```

驱动日志的回答（同一进程内多次建设备，行样一致）：

```
GetCaps: Type=136 DataSize=4
GetCaps: D3D11.1 caps type=136 words=1 w0=0x1 w1=0x0
GetCaps: Type=137 DataSize=4
GetCaps: D3D11.1 caps type=137 words=1 w0=0x0 w1=0x0
```

- 类型 136 回 `TiledResourcesSupportFlags=0x1`（Tier 1），类型 137 回 `MARKER_TYPE_NONE`；两类的 `DataSize` 都是 4 字节。软件屏与 FL 11_0 以下类型 136 回 `w0=0x0`。
- 运行时不查询这两类时不产生这两行：接口 11.1 的驱动日志只有 128、129、131、132、134 五类。

## 已知限制

- 接口档 `20`、`21`、`22`、`26`（含缺省 26）在电脑上用 `-swdll`（`D3D_DRIVER_TYPE_SOFTWARE`）无法创建设备，回 `0x80004005`。驱动一侧已经收下 2.x 接口并填好表；失败在软件设备的 KMT thunk 路径：`D3DKMTQueryAdapterInfo` 对 `KMTQAITYPE_WDDM_2_0_CAPS`（Type 24）回 `STATUS_NOT_IMPLEMENTED`，临时应答后又在软件 KMT provider 的 2.0 trim 通知上取到空槽。修复要改软件 thunk 与导出表，不在本模块范围。硬件适配器走 gdi32 / KMD，不受这条路径影响，2.0 / 2.6 的建设备与能力字段由上板判。
- 7 个平铺入口都已接上（含各自的拒绝路径），两个标记入口是不做事的空实现；能力类型 136 在平铺档上报 Tier 1，137 回 `NONE`。运行时上报了 Tier 1 之后可能调到平铺入口，拒绝路径记日志并回 `E_OUTOFMEMORY`，成功路径不改日志。调用时的日志与原因见 [接口](reference.md)。
- 1.3 设备上带 `TILED_RESOURCE` 位的多重采样查询按格式与采样数回答（1 与 4 个采样下可用的格式回 1 档）；实现见 [平铺池与平铺资源 › 接口](../../../d3d11/optional/tiled-objects/reference.md)。
