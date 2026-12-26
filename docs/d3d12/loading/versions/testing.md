# 版本协商的测试

本文件列单测的用例表、电脑上的检查与开发板上要看的日志行。接口与日志行原文见 [reference.md](reference.md)。

## 单测的用例

`tests/d3d12_versions_test.c`（`d3d12_versions_test.exe`）：经 `tests/d3d12_fake_rt.c` 打开适配器，放行门固定放行，日志走输出钩子。入参只有个数、数组指针与适配器句柄；报告值与开关取值按原样输入。

| 组 | 输入 | 期望 |
|---|---|---|
| 1 | 数组为空 | `S_OK`，`*puEntries == 9`，关键行 `supported 9 DDI versions (max 118, source default): 0x000c005000760000, 0x000c005000750000, 0x000c005000740000, 0x000c005000730000, 0x000c005000720000, 0x000c005000710000, 0x000c005000700000, 0x000c0050006f0000, 0x000c0050006e0000` |
| 2 | 数组长度 0 | `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`，不写数组、个数不改，没有关键行 |
| 3 | 数组长度 9 | `S_OK`，写入 `0x000C005000760000`、`0x000C005000750000`、`0x000C005000740000`、`0x000C005000730000`、`0x000C005000720000`、`0x000C005000710000`、`0x000C005000700000`、`0x000C0050006F0000`、`0x000C0050006E0000`，个数回 9 |
| 4 | 数组长度 10，连续两次成功调用 | `S_OK`，写入 9 个，第十个不动；关键行只有一行 |
| 5 | `puEntries` 为空 | `E_INVALIDARG`，写一行 `puEntries is NULL` |
| 6 | 开关 `0118`、`118` | 报 9 项，关键行的 `source` 是 `RK_D3D12_DDI_MAX`，没有原因行 |
| 6 | 开关 `0114` | 报 5 项，`source` 是 `RK_D3D12_DDI_MAX` |
| 6 | 开关 `0113`、`113` | 报 4 项，`source` 是 `RK_D3D12_DDI_MAX` |
| 6 | 开关 `0112`、`112` | 报 3 项，`source` 是 `RK_D3D12_DDI_MAX` |
| 6 | 开关 `0111`、`111` | 报 2 项，`source` 是 `RK_D3D12_DDI_MAX` |
| 6 | 开关 `0110`、`110` | 报 1 项（`0x000C0050006E0000`），`source` 是 `RK_D3D12_DDI_MAX` |
| 6 | 开关 `0109`、`0119`、`abc`、空串 | 按不设处理：报 9 项，`source` 是 `default`；各写一行 `switch RK_D3D12_DDI_MAX="<原文>"` 原因 |

`tests/d3d12_device_test.c`（`D12-LOAD-DEV`）：建设备的版本核对改为查表后的用例。

| 输入 | 期望 |
|---|---|
| `Interface=0xC0050`、`Version=0x6E0000`（开发板实测） | 建成，`dev->ddi_build == 110`，`dev->interface == 0xC0050`、`dev->version == 0x6E0000` |
| `Version=0x006F0000`（0111） | 建成，`dev->ddi_build == 111`，随后拆掉 |
| `Version=0x00700000`（0112），回调表给 19 项的 `_0112` | 建成，`dev->ddi_build == 112`，`dev->create_native_fence_cb` 是回调表第 19 项，`dev->open_native_fence_cb` 为 NULL，建成行写 `corelayer callbacks 112` |
| `Version=0x00710000`（0113），回调表给 19 项的 `_0112` | 建成，`dev->ddi_build == 113`，`create_native_fence_cb` 记下第 19 项、`open_native_fence_cb` 为 NULL（0113 档的回调版本与 0112 相同） |
| `Version=0x00720000`（0114），回调表给 19 项的 `_0112` | 建成，`dev->ddi_build == 114`，两个原生栅栏回调的记法与 0113 档相同 |
| `Version=0x00730000`（0115），回调表给 19 项的 `_0112` | 建成，`dev->ddi_build == 115`，`create_native_fence_cb` 记下第 19 项、`open_native_fence_cb` 为 NULL（0115 档的回调版本与 0112 相同） |
| `Version=0x00740000`（0116），回调表给 20 项的 `_0116` | 建成，`dev->ddi_build == 116`，两个原生栅栏回调都记下（第 19、20 项） |
| `Version=0x00750000`、`0x00760000`（0117、0118），回调表给 20 项的 `_0116` | 建成，`ddi_build` 各记 117、118，两个回调的记法与 0116 档相同 |
| 0110 档，回调表按 0062 的前缀给，尾项放可分辨的函数 | 建成，两个原生栅栏回调字段都是 NULL（不读第 19、20 项），建成行写 `corelayer callbacks 62` |
| `Version=0x00770000`（0119，表里还没有） | `E_INVALIDARG`，原因行 `… is not in the reported version table` |
| `Version=0x006D0000`（0110 以下） | 同上 |
| `Interface=0xC0040` | 同上，原因行写出 `Interface=0x000c0040 Version=0x006e0000` |
| `Interface=0x000C004F`（只测 `pfnCalcPrivateDeviceSize`） | 不拒绝，只写一行取值；同一原因只写第一次 |

`tests/d3d12_ddi_tables_test.c`（`D12-LOAD-DDI (fill)`）：

| 输入 | 期望 |
|---|---|
| `state.build = 110`，设备核心表 992 字节（x64） | `S_OK`，没有 `fill before device creation` 行 |
| `state.build = 112`，设备核心表 1000 字节 | `S_OK`，119 个同型项与 0110 档的表逐项相同，第 39、40 项是本档的两个栅栏入口，第 59、60、75、124 项是 0111 档的入口 |
| `state.build = 113`，设备核心表 1024 字节（x86 512） | `S_OK`，119 个同型项与 0110 档的表逐项相同，第 39、40 项是 0112 档的两个栅栏入口，第 59、60、75、124 项是 0111 档的入口，第 125～127 项是本档的三个应用特定驱动状态入口 |
| 同上，表大小 1000 字节在 0110 档下、992 字节在 0112 档下 | `E_INVALIDARG`，期望大小按档取 |
| 1024 字节在 0110 与 0112 档下，992 与 1000 字节在 0113 档下 | `E_INVALIDARG`，期望大小按档取（0112 与 0113 的表大小不同） |
| `state.build = 114`，命令列表表 600 字节（x86 300） | `S_OK`，36 个同型项与 0110 档的基表同一成员相同，39 个换型项是应用句柄入口；加 8 字节在 0110 与 0114 两档下都回 `E_INVALIDARG`（两档的命令列表表大小相同） |
| `state.build = 115`，设备核心表 1024 字节 | `S_OK`，表按 0113 版装（第 39、40 项是 0112 档的栅栏入口，第 59、60、75、124 项是 0111 档的入口，第 125～127 项是 0113 档的三个入口）；1000 字节回 `E_INVALIDARG` |
| `state.build = 116`，设备核心表 1024 字节 | `S_OK`，119 个同型项与 0110 档的表逐项相同，第 39、40 项是本档的两个 `_0116` 栅栏入口，第 59、60、75、124～127 项与 0115 档相同；1000 字节回 `E_INVALIDARG` |
| `state.build = 117`、`118`，设备核心表 1024 字节 | `S_OK`，填出的表与 0116 档逐字节相同 |
| `state.build = 0`，设备核心表 992 字节 | `S_OK`，写一行 `fill before device creation, using 0110 layout`；表内容与建设备之后填的逐字节相同 |

- 命令列表表同样按档取 600 字节（0110～0113 档是 0108 版、0114 档是 0114 版，两版大小相同）；0110 与 0114 两档的用例在 `case_ddi_build_0114`、`case_fill_all` 与 `case_sizes` 覆盖。
- 0114 档（`case_ddi_build_0114`）：`state.build = 114` 时命令列表表 600 字节（x86 300）通过；36 个同型项与 0110 档的基表同一成员相同，39 个换型项非空且与基表同一槽位不同；0110 档两次填出的表逐字节相同（0114 档的加入不改 0110 档）；加 8 字节在 0110 与 0114 两档下各回 `E_INVALIDARG`。应用句柄入口的换算、深度边界的 NaN 与首次调用日志在 `tests/d3d12_ddi_bypass_test.cpp`（`d3d12_ddi_bypass_test.exe`）。
- 0112 档（`case_ddi_build_0112`）：`state.build = 112` 时设备核心表 1000 字节（x86 500）通过；119 个同型项与 0110 档的表逐项相同；两个栅栏换型项指向 `d3d12_ddi_0112_pfnCalcPrivateFenceSize` 与 `d3d12_ddi_0112_pfnCreateFence`，三个建资源入口与 `pfnGetTextureLayouts` 指向 0111 档的入口；1000 字节在 0110 档下、992 字节在 0112 档下各回 `E_INVALIDARG`。
- 0113 档（`case_ddi_build_0113`）：`state.build = 113` 时设备核心表 1024 字节（x86 512）通过；119 个同型项与 0110 档的表逐项相同；两个栅栏入口指向 0112 档的入口，三个建资源入口与 `pfnGetTextureLayouts` 指向 0111 档的入口，第 125～127 项指向本档的三个入口。三个入口的答复：大小回 48；取状态在缓冲为 48 字节时逐字节写出期望的数据块并回 `S_OK`（日志 `wrote 48 of 48 bytes, return S_OK`），缓冲 64 字节时只写前 48 字节，缓冲 47 字节或为空时回 `E_INVALIDARG`、缓冲不动；状态在设备句柄为空时回 `NOT_SPECIFIED`（4）并写原因，有设备时原样交回建设备时定下的 `USED`（2）、`IGNORED`（3）或 `NOT_SPECIFIED`（4）。1024 字节在 0110 与 0112 档下、992 与 1000 字节在 0113 档下各回 `E_INVALIDARG`。
- 0112、0116 的建栅栏入口（`case_core_0112_fence_entries`，在 `tests/d3d12_fence_test.c`）：`FenceType` 0（监视栅栏）经 0112 与 0116 两个入口各建一次，保存的两个 GPU 地址与标志同 0110 档同一参数建出的栅栏；`FenceType` 取 1、2、3 各拒绝一次（`E_INVALIDARG`，私有内存清零），原因行按取值各写一次、再次调用不再写；私有大小取 0、1、2、3 都回监视栅栏的大小，1、2、3 的原因行各写一次；描述为空时回 0 与 `E_INVALIDARG` 并写 `pArgs is NULL`。
- 0115～0118 档（`case_ddi_build_0116`）：`state.build = 115` 时核心表 1024 字节（x86 512）通过，119 个同型项与 0110 档的表逐项相同，第 39、40 项指向 `d3d12_ddi_0112_pfnCalcPrivateFenceSize` 与 `d3d12_ddi_0112_pfnCreateFence`；`state.build = 116` 时同大小通过，第 39、40 项指向 `d3d12_ddi_0116_pfnCalcPrivateFenceSize` 与 `d3d12_ddi_0116_pfnCreateFence`；`state.build = 117` 与 `118` 时填出的表与 0116 档逐字节相同；1000 字节（0111 与 0112 版的大小）在 0115 与 0116 档下各回 `E_INVALIDARG`。
- 0115 起的隐含堆标志（`d3d12_heap_rules.h`、`d3d12_resource.c`）在 `tests/d3d12_heap_rules_test.c` 与 `tests/d3d12_heap_test.c`（见[堆的测试](../../memory/heaps/testing.md)）；1095 与平铺资源层级在 `tests/d3d12_caps_test.c`（见[能力回答的测试](../caps/testing.md)）。
- 0111 档（`case_ddi_build_0111`）：填表前直接调三个换型入口，各回 0、`E_INVALIDARG` 与"无法给出"，并写一行正文为 `the 0111 device core table has not been filled (the base entries are not recorded)` 的原因（原因键是 `core table not filled`，每个入口只写一次）；`state.build = 111` 时设备核心表 1000 字节（x86 500）通过，121 个同型项与 0110 档的表逐项相同，三个换型项与 `pfnGetTextureLayouts` 指向 0111 的入口；1000 字节在 0110 档下、992 字节在 0111 档下各回 `E_INVALIDARG`；0110 档填出的表与基表逐字节相同。
- 三个换型入口的换算（`case_core_0111_entries`，在 `tests/d3d12_resource_test.c`）：三组描述（缓冲 `Width=65536`、二维 256×256 `R8G8B8A8_UNORM`、行主序 16×16）经 0109 与 0111 两套入口的分配信息逐字节相同，建出的资源的地址、大小与偏移相同；`Layout` 取 0、1、2、3、4、`0x100`，GUID 之外的分配信息相同，GUID 在三个入口各拒绝一次并各写一行原因（同一入口只写一次）。
- 1089、1090、1092、1093、1094、1095 的回答在 `tests/d3d12_caps_test.c`（见[能力回答的测试](../caps/testing.md)）。

## 电脑上的检查

在 mesa 工作树根：

```
python -I src/panfrost/d3d12/gen_ddi_members.py --wdk-um <WDK 28000 的 um 目录> --sdk-um <SDK 26100 的 um 目录>
python -I src/panfrost/d3d12/gen_ddi_members.py --check --wdk-um <同上> --sdk-um <同上>
```

末行分别是 `generated …` 与 `ok: … matches the generated content`，退出码 0。

单测按目标编出后直接运行：

```
& "<构建目录>\src\panfrost\d3d12\tests\d3d12_versions_test.exe"
& "<构建目录>\src\panfrost\d3d12\tests\d3d12_device_test.exe"
& "<构建目录>\src\panfrost\d3d12\tests\d3d12_ddi_tables_test.exe"
```

末行 `… : PASS (0 checks failed)`，退出码 0。

`d3d12_versions_test.exe` 另有一例开关取值长于 63 个字符：仍报 9 项、来源 `default`；原因行只写前 32 个字符（接受范围 110..118），同一原因只写一次。

Agility SDK 运行时的探针（装载方法见[设计](design.md#Agility%20SDK%20运行时的装载)）：

- `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe,d3d12probe-agility -Src <mesa 源码树>`（`arm64`、`x86` 同样各一次）：输出 `导出 0 个：(none)`（`d3d12probe`）与 `导出 2 个：D3D12SDKPath D3D12SDKVersion`（`d3d12probe-agility`），末行 `BUILD-TESTS PASS arch=<架构> programs=2 warnings=0 machine=<架构>`。导出与程序表不符时构建失败。
- 把运行时包 x64 的 `D3D12Core.dll`（包内 `build\native\bin\x64\`）放到 `mesa\tests\out\x64\D3D12\` 后，`d3d12probe-agility.exe -device -warp` 打印 `D12P loader core=<…>\mesa\tests\out\x64\D3D12\D3D12Core.dll sdk=620`，`d3d12probe.exe -device -warp` 打印 `D12P loader core=C:\WINDOWS\SYSTEM32\D3D12Core.dll sdk=none`；两者末行都是 `RESULT pass=1 fail=0 exit=0`。

## 开发板上要看

下面第一条（不设 `RK_D3D12_DDI_MAX`）与 Agility SDK 运行时一条写成切片 `D12-LOAD-VER:agility`（同目录 `board-checks.psd1`），不设任何环境变量（D3D12 缺省打开、功能级缺省 `11_0`），依次五步：

| 步 | 命令 | 取什么 |
|---|---|---|
| `corever` | 读包里 `D3D12\D3D12Core.dll` 的文件版本，打一行 `D3D12CORE file=<路径> version=1.<SDK 版本>.<…>` | SDK 版本号，作为 Agility 版 `D12P loader` 一行 `sdk=` 的期望值（打包时 `tools\build.ps1` 按同一写法核对） |
| `sys` | `d3d12probe.exe -device`（50 次建拆循环） | 末行 `fail=0`、`D12P loader` 一行落在 System32、`sdk=none`、内核日志干净；不取用户态驱动日志 |
| `sysver` | `d3d12probe.exe -device -loop 1` | 用户态驱动日志里系统运行时下的版本表一行与选的档 |
| `agility` | `d3d12probe-agility.exe -device -loop 1` | 末行 `fail=0`、`D12P loader` 一行落在探针目录的 `D3D12\` 下、`sdk=` 等于 `corever` 取出的版本号；用户态驱动日志里的版本表一行与选的档 |
| `draw` | `d3d12probe-agility.exe -draw` | 末行 `fail=0`、没有 `FAIL` 行、内核日志干净 |

- 两种运行时下的版本表一行都判 9 项、`max 118`、`source default`；运行时选的档只记录。
- 读版本表的两步只建拆一次：用户态驱动日志要打开详细开关，50 次建拆循环在两个适配器上建两百多台设备，详细日志约 31 MB、取回约 7 秒。50 次的循环只在系统运行时上运行一次，这一步不取用户态驱动日志。
- 预算 120 秒：改前同一切片实测 156.8 秒（两次 `-device` 各 60 秒、`-draw` 28 秒），改后估计约 110 秒。

- `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 运行探针，取 `C:\rock5t\tmp\d3d12umd-<进程号>.log`：
  - `pfnGetSupportedVersions: supported <个数> DDI versions (max <构建号>, source …)` 一行：报告的个数与生效上限。应为 9 项、`max 118`。
  - `pfnCreateDevice: device … Interface=… Version=…` 一行：运行时选的档，行末写出核心层回调的版本与两个原生栅栏回调。只认 0110 的运行时是 `Version=0x006e0000`，填表行里核心表是 `TableSize=992`，回调写 `corelayer callbacks 62`；认出 0111 时是 `Version=0x006f0000`，核心表是 `TableSize=1000`，回调仍是 62；认出 0112 时是 `Version=0x00700000`，核心表是 `TableSize=1000`，回调写 `corelayer callbacks 112`；认出 0113 时是 `Version=0x00710000`，核心表是 `TableSize=1024`，回调同样写 `corelayer callbacks 112`；认出 0114 时是 `Version=0x00720000`，核心表同样是 `TableSize=1024`，命令列表表是 `TableSize=600`（0114 版）；认出 0115 时是 `Version=0x00730000`，核心表 `TableSize=1024`、回调写 `corelayer callbacks 112`；认出 0116 时是 `Version=0x00740000`，核心表 `TableSize=1024`、回调写 `corelayer callbacks 116`；认出 0117、0118 时是 `0x00750000`、`0x00760000`，表与 0116 档相同。
  - 有没有 `adapter … DDI build: recorded 110`（或 `111`～`118`）与 `pfnFillDDITable: filled device core table, TableType=0 TableSize=<992、1000 或 1024>`。
  - 选到 0114 时应用若直接调用驱动，日志里有 `runtime bypass entry first used: <成员名>` 一行，每个入口只写第一次，之后不计数、不进汇总行。
- 设 `RK_D3D12_DDI_MAX=0110` 再运行一次：关键行的 `source` 应为 `RK_D3D12_DDI_MAX`，报告与其他行为不变；设 `0109`、`abc` 或长于 63 个字符的取值时应有一行原因，按不设处理。
- Agility SDK 运行时：同样的开关下运行包里的 `d3d12probe-agility.exe -device` 与 `-draw`（ARM64 在包根，x64 在 `probe-x64\`）。`D12P loader` 一行的路径应落在探针目录的 `D3D12\` 下、`sdk=` 等于包里 `D3D12\D3D12Core.dll` 文件版本的第二段；两组末行与系统运行时下的 `d3d12probe.exe` 相同。驱动日志里 `pfnGetSupportedVersions` 与 `pfnCreateDevice` 两行给出 Agility 运行时选的档与 VIDEO 版本，尚未上板，读数上板后补进本节。
- 现装运行时的最高构建号：未核实（只静态确认了运行时的文件版本）；运行时只识别到 0110 时，判据仍是"选 0110 时行为与起点逐字节相同"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-05 | 30.0.1205.146 | 通过：切片 `D12-LOAD-VER:agility`。系统运行时 `d3d12probe -device` 与 Agility 版 `d3d12probe-agility.exe -device` 都是 `RESULT pass=1 fail=0 exit=0`，Agility 版的 `D12P loader` 一行为 `core=<驱动包目录>\D3D12\D3D12Core.dll sdk=620`；`d3d12probe-agility.exe -draw` `RESULT pass=40 fail=0 exit=0` |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-LOAD-VER:agility`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_ddi_version.c`、`mesa:src/panfrost/d3d12/d3d12_ddi_version.h`、`mesa:src/panfrost/d3d12/d3d12_ddi_core_ver.c`、`mesa:src/panfrost/d3d12/d3d12_ddi_core_ver.h`、`mesa:src/panfrost/d3d12/d3d12_ddi_bypass.cpp`、`mesa:src/panfrost/d3d12/d3d12_ddi_bypass.h`、`mesa:src/panfrost/d3d12/d3d12_video_ddi_ver.c`、`mesa:src/panfrost/d3d12/d3d12_video_ddi_ver.h`、`mesa:src/panfrost/d3d12/gen_ddi_members.py`、`mesa:src/panfrost/d3d12/d3d12_ddi_members.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-load,d3d12-video` | `^meson test 退出码 0（明细：[^）]*）$` |
| `agility` | 切片 | `D12-LOAD-VER:agility` | — |

- `code` 取 [README.md](README.md)"代码位置"表里只为版本协商而有的文件：版本档表与开关、核心表各版的转换、0114 档的命令列表表、视频三张表的转换、成员名单的生成脚本与生成的名单，不含单测。不写进这一行的有：`d3d12_adapter.c`（[适配器入口](../adapter/README.md)）、`d3d12_device.c`（[设备创建与销毁](../device/README.md)）、`d3d12_ddi_tables.c` 与 `.h`（[函数表与未实现项](../ddi-tables/README.md)）、`d3d12_ext_features.c`（扩展特性登记表，各特性的模块共用），本模块只在这几个文件里各占几行。`gen_ddi_members.py` 与 `d3d12_ddi_members.h` 也写在函数表与未实现项的代码位置表里，`d3d12_ddi_core_ver.c` 也写在[抓帧与回放的驱动支持](../../integration/capture-replay/README.md)的表里，那些模块改动它们时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行两个套件：`d3d12-load` 含 `d3d12_versions_test`、`d3d12_device_test`、`d3d12_ddi_tables_test` 与 `d3d12_ddi_bypass_test`，`d3d12-video` 含 `d3d12_video_ddi_ver_test`；两个套件里别的单测失败时这一项同样不通过。写表时未实际运行 mesa 构建，末行按 `mesa/build.ps1 -Test` 的收尾行写。"电脑上的检查"里的 `gen_ddi_members.py --check` 要 WDK 与 SDK 的 `um` 目录，占位符给不出，本表不写。
- `agility` 即"开发板上要看"一节的五步，离屏，不需要有人在场。设 `RK_D3D12_DDI_MAX` 的几次运行不在判据文件里。
