# 测试

编译期核对、单测、三架构构建、探针与电脑上的 `-swdll` 运行；最后写已知限制。

## 编译期核对

- `DeviceFuncsWddm.cpp` 的 `static_assert(offsetof/sizeof)` 逐档核对：2.0 表的 12 个换签名槽与 4 个新项、2.1 表的两个新项、2.2 表的四个新项、2.6 表的两个新项；每一档的新项起点等于前一档的 `sizeof`，整表差值等于新项指针大小之和；2.1/2.2/2.6 的接口值常量与 WDK 宏同判。
- `Device.cpp` 的 `static_assert` 核对 2.0、2.2、2.6 核心层回调结构的前缀同序（`pfnSetErrorCb` 都在偏移 0），2.2 的四个着色器缓存回调紧接 2.0 的前部，2.6 的扫描输出查询回调紧接 2.2 的前部。
- `Adapter.cpp` 的 `static_assert` 核对类型 154～157 与 `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT1`、`D3DWDDM2_2DDICAPS_SHADERCACHE`、`D3DWDDM2_2DDICAPS_TEXTURE_LAYOUT`、`D3DWDDM2_2DDICAPS_SWIZZLE_PATTERN` 同值；156 的应答结构大小是 16 字节；2.1/2.2/2.6 的接口值常量与 WDK 宏同判。
- `DxgiFns.cpp` 的 `DXGI_TABLE_MATCH` 把 2.0、2.1、2.2、2.6 与更高 major 的 DXGI 表判法与 WDK 宏同判。

表结构、结构大小或接口值漂移时编不过，不需要运行时判据。

## 单测

- mesa 单测（`mesa\build.ps1 -Arch x64 -Test`）：134 条，`Ok: 133  Fail: 0  Skipped: 1`。
- `UmdPolicy_test`：5750 个检查全过。本模块新增的检查覆盖：
  - 能力类型 128～158 与 200 逐个输入：11.1 的七类与 2.0 起的十二类各由对应的应答函数回答，空档与表外类型两边都不回答，出参保持原值；表外类型的调用点保持 `GetCaps` 已清零的缓冲区并回 `S_OK`。
  - 类型 154、156、157 的应答值全 0；155 的 `RequestRuntimeShaderCache` 为 1；156 的结构大小 16 字节。
  - `DataSize` 比结构小：对每个类型输入 0、3、4、8、12、16、96、104、232 字节，写回的 DWORD 数取 `DataSize / 4` 与 2 的较小值，类型 153 只有 `DataSize >= 4` 才写 40；没有越界写。
  - 2.0 入口的上下文类型（`Wddm20ContextTypeServed`）：0（所有上下文，开发板实测 dwm 冲批带的值）与 1（3D）收下；2、4、8、3、5、`0xF`、`0xFFFFFFFF` 拒绝；两个常量取 0 与 1（与 WDK 的 `D3DWDDM2_0DDI_CONTEXTTYPE_ALL`、`_3D` 同值，由 `DeviceFuncsWddm.cpp` 的 `static_assert` 核对）。
  - 呈现参数 `pDXGIContext` 的形态（第 44 节）：板上两档接口判出 1.2、1.5 表，板上 1.2 表的地址判为内核呈现结构，1.5 表的序号 1、2、3 判为不透明值；不透明上下文下共享面的帧走 `shared_present_cb`，用例见 [flip 与合成交换链的测试](../../../d3d-umd/present/flip-swapchain/testing.md)；BitBlt 模型帧的选路见 [blit 交换链的测试](../../../d3d-umd/present/blt-swapchain/testing.md)。
  - 接口版本表每档的条数与次序：111 / 13 / 20 / 21 / 22 / 26 分别为 7 / 8 / 9 / 10 / 11 / 12 项，前 7 项与起点逐项相同，尾项按 1.3、2.0、2.1、2.2、2.6 的次序；缺省 26（不设即 12 项），三处关闭开关（环境变量 111、两处 `rk_umd_ddi111.txt`）的优先次序与命中后回到 7 项；回退开关与 D3D11.1 接口开关的 6 种组合仍只报 3 或 6 项。

## 构建

三个架构都从 `mesa\src\mesa-26.0.8` 增量构建，改动与新建的文件 0 警告：

| 架构 | 命令 | 结果 | 产物 |
|---|---|---|---|
| ARM64 | `mesa\x4-panfrost.ps1 -D3d10umd -Arch arm64 -BuildDir mesa\build\a-arm64` | 退出码 0，`FAILED 行：共 0` | `mesa\out\20261108-031148-x4umd\arm64\` |
| x64 | 同左，`-Arch x64 -BuildDir mesa\build\a-d3d-x64` | 退出码 0，`FAILED 行：共 0` | `mesa\out\20261108-031040-x4umd\x64\` |
| x86 | 同左，`-Arch x86 -BuildDir mesa\build\a-x86` | 退出码 0，`FAILED 行：共 0` | `mesa\out\20261108-031133-x4umd\x86\` |

- `Adapter.cpp`、`Device.cpp`、`DeviceFuncsWddm.cpp` 与单测没有警告。
- 三个构建的 `source.txt` 的 `dirty` 为 5：本模块的五个文件在构建时尚未提交，这些产物不用于生成驱动包。

## 探针

全部离屏运行，不建窗口。

| 命令 | 结果 |
|---|---|
| `fl11probe -warp -opt -fl 11_1` | `RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1`；`opt_caps` 对非本项目设备只打印 |
| `fl11probe -warp -rep -fmt -f111 -fl 11_1` | `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`，20 行 `TEST` 与开工基线逐行相同（只有适配器 LUID 因开机不同） |

## 电脑上的 `-swdll`

用公共自测 4 的 x64 DLL（`mesa/out/20261109-025435-x4umd/x64/libgallium_d3d10.dll`，`source.txt` 的 `src` 是 `mesa\src\mesa-26.0.8`、`arch` 是 `x64`、`head=6eb55cff`、`dirty=7`；这份产物带着 7 个未提交的改动，不是干净产物），设 `RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`，运行 `-swdll <DLL> -rep -fl 11_1`：

| `RK_UMD_DDI` | 结果 | 设备接口 |
|---|---|---|
| 不设（缺省 26） | `RESULT pass=1 fail=1 skip=5 exit=1 fl=none`，`TEST device_created FAIL dut hr=0x80004005` | `CreateDevice: Interface=0x000b0027 Version=0x00040000`，`WDDM2.6 DDI device (FL 11_1)`，日志 `reporting 14 versions` |
| `111` | `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1`，`TEST device_created PASS` | `CreateDevice: Interface=0x000b000f Version=0x0000000a`，日志 `reporting 9 versions` |
| `13` | `RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1`，`TEST device_created PASS` | `CreateDevice: Interface=0x000b0010 Version=0x00010000`，`WDDM1.3 DDI device (FL 11_1)`，日志 `reporting 10 versions` |
| `26` | 同缺省 26 | `CreateDevice: Interface=0x000b0027 Version=0x00040000`，`WDDM2.6 DDI device (FL 11_1)`，日志 `reporting 14 versions` |

- 缺省 26 与显式 `26` 经过同一条路径：版本表 12 项、`CreateDevice` 收 2.6、类型 156 的回答是 `GetCaps: WDDM 2.0 caps type=156 DataSize=16 words=2 w0=0x0 w1=0x0`，该行之后建设备继续走到核心层。失败发生在软件 KMT thunk 路径（见"已知限制"），不在本模块的填表与能力应答。
- `111` 与两处关闭文件命中时回到 7 项、`Interface=0x000b000f`，`fl=11_1` 与改动前相同；`13` 档的版本表 8 项、`CreateDevice` 收 1.3、`MapOnDefaultBuffers=1`；类型 136 由 `w0=0x0` 改为 `w0=0x1`（平铺资源 Tier 1，应用侧 `TiledResourcesTier=1`）。
- 同一份日志里还回答了 143、151、152、155 四类：143、151、152 是 `w0=0x0`，155 现在回 `w0=0x1`（请求运行时缓存，见 [运行时着色器缓存](../shader-cache/reference.md)）。类型 145 的应答见[统一内存与默认资源映射](../uma-map-default/README.md)。
- 开发板上的运行时版本是 `System32\d3d11.dll` 10.0.26100.9457 与 `SysWOW64\d3d11.dll` 10.0.26100.9278，不是电脑上反汇编所用的 10.0.26100.9711。能力字段的最终判据以上板后 `opt_caps` 的实测值为准。

## 开发板

| 日期 | 结果 |
|---|---|
| 2026-11-08 | 不通过。缺省 26 档开机后 LogonUI 崩溃：故障模块 `rk3588gpu_umd_arm64.dll`（时间戳 `0x6af0f17f`）偏移 `0x8b3e4`，符号化为 `_Present` 内联的取窗口一步，指令 `ldr x25,[x8,#8]`，`x8` 是 `pDXGIContext`；同一次开机 dwm 的叠加呈现收到 `pDXGIContext=0000000000000001`、`…02`、`…03`，旧档是 `000000FD70CFD0E8`。dwm 日志有 `FlushWddm2_0 #1: REJECT object=… field=ContextType value=0: only 3D contexts are implemented`；`fl11probe -cs -uav -sm5 -pipe` 的 `cs_stats` 与 `so_stat_stream` 报 `hr=0x8007000e`。之后改为[设计](design.md)"2.0 入口的上下文类型"与"DXGI 基础函数表"两节的做法 |
| 2026-11-09 | 30.0.1109.957：不通过。缺省 26 档下 LogonUI 不再崩溃，但开机后任务栏不出；三个架构的 `d3d9probe -tri` 停在读屏一步（`TIMEOUT: no result after 20000 ms (stuck in step 'tri_screen'?)`），`-fsblack` 停在 `fr_window`；运行期间相隔 8 秒的两张截图相同，dwm 仍在响应。dwm 日志里共享面的帧是 `Present1 … hDst=0000000000000000 … Flags=0x1`、`path=gdi_readback src=0x2/0xa8`、`PresentContext … opaque runtime value with DXGI table 1.5`、`PresentMiss … shared surface … -> S_OK`，叠加呈现仍是 `PresentMultiplaneOverlayCb ok`。放 `rk_umd_ddi111.txt` 退回 11.1 接口后同一包 `-tri` `pass=17 fail=0`、`-fsblack` `pass=14 fail=0`。之后改为不透明上下文的共享面帧交 `pfnPresentCb`，见[设计](design.md)"DXGI 基础函数表" |
| 2026-11-09 | 30.0.1109.1144：通过。删接口关闭文件后重启，缺省 2.6 档下 `logonui=0`、`explorer=1`，应用事件 1000 为 0，Linkr 截图是桌面且有任务栏；D3D9 三个架构 `-clear` `pass=7`、`-tri` `pass=17`、`-share` `pass=9`、`-fsblack` `pass=14`，都是 `fail=0`；中模块回归 `d11-opt-regress.ps1` `RESULT: PASS (0 failed step(s))`，13 步全部 PASS；内核 E 0、页错误 0、超时恢复 0 |

## 已知限制

- 接口档 `20`、`21`、`22`、`26`（含缺省 26）在电脑上用 `-swdll`（`D3D_DRIVER_TYPE_SOFTWARE`）无法创建设备，回 `0x80004005`。驱动一侧已经收下 2.x 接口并填好表；失败在软件设备的 KMT thunk 路径：`D3DKMTQueryAdapterInfo` 对 `KMTQAITYPE_WDDM_2_0_CAPS`（Type 24）回 `STATUS_NOT_IMPLEMENTED`，临时应答后又在软件 KMT provider 的 2.0 trim 通知上取到空槽。修复要改软件 thunk 与导出表，不在本模块范围。硬件适配器走 gdi32 / KMD，不受这条路径影响，2.0 / 2.6 的建设备与能力字段由上板判。
- 2.2 的着色器缓存会话入口已接上，类型 155 回 1；运行时缓存的实际命中要在能建 2.2 设备的运行时上看（上一条的软件设备无法创建 2.2 设备）。
- 2.6 的扫描输出入口返回不支持；本驱动的显示路径没有扫描时变换。
- 类型 145 回 `UMA` = TRUE、`CacheCoherent` = FALSE；类型 152 在几何着色器模拟开着且屏按硬件回答时回 TRUE、`RK_GS=0` 或软件屏时回 FALSE，见[设计](design.md)的能力表。
