# 直接翻转与多平面能力的测试

上级：[直接翻转与多平面能力](README.md)。判定的条件见 [design.md](design.md)，上板要读的日志行见 [reference.md](reference.md)。

## 主机单测

三个单测都在套件 `d3d12` 里，x64 档运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir mesa\build\pres-x64
```

| 名称 | 文件 | 覆盖 |
|---|---|---|
| `D12-PRES-DFLIP` | `src/panfrost/d3d12/tests/d3d12_dflip_rules_test.c` | 直接翻转候选的判定 |
| `D12-PRES-DXGI` | `src/panfrost/d3d12/tests/d3d12_dxgi_test.c` | 三个叠加入口经两版表调用 |
| `D12-PRES-FLIP (rules)` | `src/panfrost/d3d12/tests/d3d12_present_rules_test.c` | 平面数的折算、源号范围与格式表 |

### `D12-PRES-DFLIP` 的取值

- 六个可显示格式 × 四种尺寸（64×64、1366×768、1920×1080、3840×2160）。每个组合按开发板实测的堆描述（`Flags=0x36` 含 `PRIMARY`、`ByteSize=327680`、`Alignment=65536`）与资源描述（`ResourceType=3`、`Flags=0x11`、`Layout=1`）算一份计划，核对布局类别、行距、私有标志、表面描述与结论。行距的期望值是写进的数字：

| 格式 | 布局 | 64×64 | 1366×768 | 1920×1080 | 3840×2160 |
|---|---|---|---|---|---|
| `B8G8R8A8_UNORM`、`_SRGB` | AFBC | 256 | 5504 | 7680 | 15360 |
| `R8G8B8A8_UNORM`、`_SRGB` | AFBC | 256 | 5504 | 7680 | 15360 |
| `R10G10B10A2_UNORM` | AFBC | 256 | 5504 | 7680 | 15360 |
| `R16G16B16A16_FLOAT` | 线性 | 512 | 11008 | 15360 | 30720 |

- dwm 打开这份缓冲后在询问里看到的字段（`d3d12_displayable_dflip_resource`）：`present`、`has_allocation`、格式原值、宽高、行距（等于计划的行距）、mip、层数、采样数、`target` 为 2，修饰符按布局（AFBC 为 0x0800000000000051，线性为 0）；私有数据的 `MiscFlags` 0x20002、`BindFlags` 0xa8。
- 共用询问 `pan_wddm_dflip_check` 对同一份缓冲的回答与候选一致：`B8G8R8A8` 族、`R8G8B8A8` 族与按 AFBC 建的 `R10G10B10A2_UNORM` 回通过、是候选；`R16G16B16A16_FLOAT` 回"不能扫描"、不是候选。
- 询问的对端：1920×1080 `B8G8R8A8_UNORM`，应用一份按 AFBC、dwm 一份按线性，两种布局行距都是 7680，询问回 `PAN_WDDM_DFLIP_MODIFIER`；两份都是线性时回通过；带 `IMMEDIATE` 回立即翻页一项，其余查询位不影响；1366 宽的 AFBC 一对（行距 5504）回通过。
- 三种不合格：计划本身不可显示（堆没有 `PRIMARY` 标志）、私有标志不是 0x21（`plain` 档）、表面描述不过 `RkgSurfValidate`（AFBC 行距多 64 字节、线性行距 64）。每种核对原因串；行距为 0 时询问先以"行距取不到"拒；另核计划为空与原因出参为空不崩。
- 线性档的 8 位格式仍是候选（1366 宽行距 5632、1920 宽 7680），线性档与带 `UNORDERED_ACCESS` 的 10 位格式不是；`primary` 档结论不变；两个类别的名字与内核的翻页分类名相同。
- 缺省档与内核的 AFBC 回答：档位未设即 `primary`；内核回答取开发板实测的 `hw.flags` 0x7（不允许 AFBC）时 1920×1080 `B8G8R8A8_UNORM` 按线性建、行距 7680、置 `PRIMARY`，与 dwm 的线性主表面询问回通过、是候选；内核允许 AFBC（0xF）时按 AFBC 建，与线性的 dwm 主表面在修饰符一项回 `FALSE`；10 位在不允许 AFBC 时按线性建、不是候选。

`D12-PRES-DISP`（`src/panfrost/d3d12/tests/d3d12_displayable_test.c`，[可显示资源](../displayable/README.md)的单测）另核缺省档的计划：开发板实测的 1920×1080 `B8G8R8A8_UNORM` 交换链缓冲在内核允许 AFBC 时为 AFBC、行距 7680、大小 8486400、私有标志 0x21、`allocation_primary` 1、`VidPnSourceId` 0；内核 `hw.flags` 0x7 时为线性、行距 7680、私有标志 0x21、`allocation_primary` 1、仍是候选；对照档 `allocation_primary` 0；256×256 `R8G8B8A8_UNORM` 置 `PRIMARY`；`R16G16B16A16_FLOAT` 线性、私有标志 0；取不到内核回答时线性、原因串非空；两个前端共用的 `pan_wddm_afbc_primary_kernel_allows` 按 D3D 用户态驱动 `AfbcPrimaryWanted` 现有单测的全部输入逐值相同；经建立入口时 `pfnAllocateCb` 收到 `PRIMARY` 位与源号 0，日志写出 AFBC 降级行与布局的来源，分配信息入口按同一个回答取线性。

## 开发板

上板步骤与 `-dflip` 的画面见[图形探针](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`）。本模块要看的一行是每个交换链缓冲建出时的 `displayable resource:` 行，末尾的 `direct flip=` 给出候选。应用缓冲进入直接翻转有两条路，都视为进入：dwm 把它直接翻到层 0；dwm 关掉层 0、把它放上叠加层，之后以独立翻转翻到叠加层（多平面叠加缺省打开时，开发板实测采用后一条）。

驱动包要能在硬件上建出 D3D12 设备。每步取回探针输出、D3D12 驱动日志、dwm 的 D3D 用户态驱动日志与内核日志。

1. 缺省档：不设 `RK_D3D12_DISPLAYABLE`，设 `Parameters\FlipTrace` 为 1 并重启 GPU 设备，管理员运行 `tools/board/dflip-trace.ps1`，同时运行 `d3d12probe -dflip -seconds 28`（arm64，进程环境含 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`）。通过的读数：
   - `displayable resource:` 行 `allocation PRIMARY=yes`、`priv flags=0x00000021`、`mode=primary`、`direct flip=displayable allocation`；
   - 事件有 `Pinning_Stop hr=0x0`，并有 `IndependentFlipTransition Entering=true` 或 `ETWGUID_DIRECTFLIP_TRANSITIONEVENT` 的 `fDirectFlip=1`；
   - 停设备时的翻页诊断里应用缓冲的分配以"可显示分配"出现在层 0 或叠加层；
   - Linkr 画面为整屏深灰底与沿中线移动的绿色方块（[探针的画面](../../testing/probe-graphics/README.md)）。
   结束后 `FlipTrace` 改回 0 并重启 GPU 设备。
2. 对照：同一包、同一录法运行一次 `d3d11probe -dflip`，记它走层 0 还是叠加层。两者走同一层为通过；不同时把两份转储与事件计数写进本节。
3. AFBC：`DeskCluster` 为 1（第二个口桌面在 Esmart 窗口）时 `displayable resource:` 行 `layout linear (afbc source: mode primary, kernel forbids AFBC, hw flags 0x7: …)`；删去 `DeskCluster`（缺省 3）并重启 GPU 设备后 `layout afbc (afbc source: mode primary, kernel allows AFBC, …)`。两种都按第 1 步运行一次探针，`Present` 全为 0。
4. 改到公共路径的回归：两个架构 `RK_D3D12_LEVEL=11_0 d3d12probe -present` 末行与上一包相同（8/0）。
5. 层 0 直接翻转的对照：`Parameters\Mpo` 设为 0、重启 GPU 设备，按第 1 步运行一次；记 dwm 日志的 `CheckDirectFlipSupport11_1 … pSupported=` 行与转储的 `dwm primary surface -> displayable allocation`。不进入时把原文写进本节。结束后删去 `Mpo` 并重启 GPU 设备。

判读：`displayable resource:` 行的候选不是 `displayable allocation` 时，括号里就是第一项不合格的字段；按 [design.md](design.md) 的三项条件与 `RK_D3D12_DISPLAYABLE` 的档位查计划。`allocation PRIMARY=no` 时 dwm 不固定缓冲（[platform.md](platform.md) 的"dwm 固定缓冲的条件"）。候选是 `displayable allocation` 而询问回 `FALSE` 时查两份缓冲的尺寸、修饰符与行距（格式与布局本身已由候选判过）；`layout` 后括号里的布局来源说明是档位还是内核的回答定的布局。询问回 `TRUE` 而不进直接翻转时查内核的段与固定缓冲的核对（[直接翻转](../../../display/present/independent-flip/troubleshooting.md)）。层 0 的翻页诊断看不见叠加层上的翻页：进入叠加层时看 dxgkrnl 的 `IndependentFlip` 事件与内核 `disp.mpo: flip3` 行里应用缓冲所在的层。

## 已验证与未验证

- 已验证（退役前板上）：两项翻转能力回 `Supported=1`、`GpuDisplay` 为 1；`Mpo`、`HwSch` 与 `FlipTrace` 注册值不存在；应用缓冲与 dwm 缓冲的 `MiscFlags`、`BindFlags`；私有标志 0x21 的段行。退役前 `ScanSegMB` 为 128 时类型 19 回 0（[直接翻转](../../../display/present/independent-flip/testing.md)）；该开关已随扫描段退役删除。
- 已验证（开发板）：不置 `PRIMARY` 时 dxgkrnl 记 `CheckMultiPlaneOverlayFail`、不固定；置 `PRIMARY` 时 dwm 固定三个缓冲，关层 0、把应用缓冲放上叠加层 1（CLUSTER3），之后 `IndependentFlip` 324 次（[platform.md](platform.md) 的"查证结论"）。
- 已验证（开发板）：缺省档置 `PRIMARY`、内核不许 AFBC 时选线性之后，D3D12 进入叠加层 1 的独立翻转，D3D11 走同一层；`Mpo` 为 0 时进入层 0 直接翻转（见下表）。
- 未验证（开发板）：内核允许 AFBC（删去 `DeskCluster`）时的 `layout afbc` 与这时的翻转；`R8G8B8A8` 族与 10 位 AFBC 的实际询问回答；三个叠加入口在 D3D12 下会不会被调用。上板按上面的日志行取回，取值写进本节与 [platform.md](platform.md)。

| 日期 | 驱动包 | 档位 | 结论 |
|---|---|---|---|
| 2026-11-17 | 30.0.1117.130 | `seg2`（当时的缺省） | 不进入：`CheckMultiPlaneOverlayFail`，没有固定与转变 |
| 2026-11-17 | 30.0.1117.130 | `primary` | 进入叠加层上的独立翻转：`Pinning_Stop hr=0x0`、`IndependentFlipTransition Entering=true`、`IndependentFlip` 324 次（`PlaneIndex=1`） |
| 2026-11-17 | 30.0.1117.1631 | 缺省（置 `PRIMARY`） | 进入叠加层 1 的独立翻转：缓冲 `allocation PRIMARY=yes`、`layout linear`（内核 flags 0x7 不许 AFBC）；`Pinning_Stop hr=0x0`、`IndependentFlipTransition Entering=true … Plane=1`、`IndependentFlip` 360 次；停设备 `layer1_displayable=476`。同一录法下 D3D11 `-dflip` 也走叠加层 1（`IndependentFlip` 184 次，`layer1_displayable=187`） |
| 2026-11-17 | 30.0.1117.1631 | 缺省，`Mpo` = 0 | 进入层 0 直接翻转：`ETWGUID_DIRECTFLIP_TRANSITIONEVENT … fDirectFlip=1`、`Pinning_Stop hr=0x0`；dwm `CheckDirectFlipSupport11_1 #1: pSupported=TRUE (compatible)`；停设备 `layer0_displayable=506` |
