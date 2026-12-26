---
id: D3D-PRES-AFBC
title: AFBC 主表面
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/AfbcPrimary.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/panfrost/win32_umd_common/pan_wddm_display.h
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/ResourceModifier.h
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_resource.h
  - mesa:src/gallium/frontends/d3d10umd/common/AfbcPrimary_test.cpp
  - mesa:src/panfrost/lib/kmod/meson.build
  - mesa:src/panfrost/lib/tests/test-layout.cpp
---
# AFBC 主表面

主表面与可显示资源显式建成 16×16、SPARSE、YTR 的 AFBC。本模块定下四件事：哪一种资源有资格按 AFBC 建，AFBC 的 WSI 行距、头长、数据区偏移与总长从哪里取，建、开资源时私有数据与 `winsys_handle` 怎样填，以及 AFBC 资源在拷贝、交帧与直接翻转上的规则。四个量都由 panfrost 自己的布局初始化计算，前端不再另算尺寸；HDR10 输出以 AFBC 为前提。AFBC 缺省打开，不需要放任何文件；仅有关闭开关，见下文"开关"一节。

## 职责

| 项 | 做什么 |
|---|---|
| 资格判定 | 判运行时建资源请求是否属于可显示的二维颜色表面，逐项给出第一条不满足的条件；带 UAV 绑定的资源（与 panfrost 自选 AFBC 的 `valid_binding` 一致：显式修饰符的 AFBC 资源绑成图像时 UAV 写进影子副本，扫描读不到）与窗口 BitBlt 交换链的后备缓冲不按 AFBC 建 |
| 修饰符 | 定线性与 AFBC 两个修饰符常量，AFBC 只认一种 |
| 布局量 | 按 pipe 格式、宽、高与修饰符向 panfrost 取 WSI 行距、头长、数据区偏移与总长 |
| 尺寸口径 | 把算例写成内核与 mesa 单测共用的同一组数，避免两侧公式分叉 |
| 建资源 | 开关没有关且资格成立时，`RKG_SURF_PRIV` 的 `Modifier`、`Pitch`、分配长度与导入的 `winsys_handle` 按 AFBC 填；`R10G10B10A2_UNORM` 这时进可显示类与可扫描主表面 |
| 打开 | 只收线性与 AFBC 两种修饰符；AFBC 按同一份模板重算行距与总长，格式不在七种内、分配短于总长或修饰符不认识时拒绝并写原因 |
| 开关 | 缺省开。两个关闭来源：进程环境变量 `RK_UMD_AFBC_PRIMARY` 恰好为 `0`（进程内读一次，开与关都写一行日志），与内核经适配器私有信息的报告（打开适配器时取一次，建资源时按资源种类合判）：主表面类（不共享、带非间接主表面描述的 dwm 主表面）看"某个口的桌面窗口不是 Cluster 窗口"，其余可显示资源（应用的翻页模型交换链缓冲等可显示缓冲与 dwm 的交换链缓冲）另看"某个有叠加池的口的第一层叠加窗口不是 Cluster 窗口" |
| 拷贝选路 | `CopyResource` 与 `CopySubresourceRegion` 只调驱动的 `resource_copy_region`，AFBC 由驱动处理；`_Blt` 与拷贝式轮换在任一端是 AFBC 时改用 GPU blit |
| GPU 交帧的源 | BitBlt 交换链的 GPU 交帧仅接线性源。窗口 BitBlt 交换链的后备缓冲按线性建，AFBC 打开时仍经 GPU 交帧；其余 AFBC 源落 GDI 读回 |
| 直接翻转 | 快照包含修饰符，行距按修饰符计算，格式族加 `R10G10B10A2`；修饰符不同时拒绝 |

- 不负责：panfrost 的 AFBC 渲染、采样与解压，归 Gallium 一侧。
- 不负责：主表面的判定与切换显示模式，见[主表面与切换显示模式](../primary-mode/README.md)（`D3D-PRES-PRIM`）。
- 不负责：系统把主表面地址写进扫描寄存器，见[翻页](../../../display/scanout/flip/README.md)。
- 不负责：呈现路线与交帧的实现，见[flip 与合成交换链](../flip-swapchain/README.md)、[blit 交换链](../blt-swapchain/README.md)；本模块仅定 AFBC 资源在这些路线上的规则。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 建资源时按哪条路径分配、私有数据怎样填 | [跨进程共享资源](../../resources/shared-resources/README.md) |
| 分配落在第几段、内核按哪个公式核对表面描述 | [分配与段](../../../kmd/memory/allocations/README.md) |
| AFBC 叠加平面的寄存器写法 | [Cluster 的 AFBC](../../../display/mpo/cluster-afbc/README.md) |
| 呈现路线与交帧的实现 | [flip 与合成交换链](../flip-swapchain/README.md)、[blit 交换链](../blt-swapchain/README.md) |
| 直接翻转的内核侧核对 | [直接翻转](../../../display/present/independent-flip/README.md) |
| panfrost 自选修饰符与 AFBC 压缩算法 | Gallium 一侧，见 `src/panfrost/lib/` |

## 开关

AFBC 缺省打开。开关仅用于回退：关着时可显示的二维资源一律按线性建，建资源、私有数据与分配大小都与线性路径相同，`R10G10B10A2_UNORM` 不可扫描。

答案由两半合出（`UmdPolicy.h` 的纯函数 `AfbcPrimaryWanted`），判定次序固定：

1. 环境变量一半：设了 `RK_UMD_AFBC_PRIMARY` 且值恰好为 `0` 的进程按线性建。空串、`00`、` 0`（带空格）、`1` 与其它取值都按缺省开处理，写错的值不会把 AFBC 悄悄关掉。
2. 内核报告一半：打开适配器时经 `UMDRIVERPRIVATE` 的 `VERSION` 应答取适配器私有信息的 `hw.flags`（`Adapter.cpp` 的 `AdapterQueryAfbcScanout` 记进进程内状态，接口见[适配器私有信息](../../../kmd/uapi/adapter-private-info/reference.md)）。按资源种类分两种判定（下文"按资源种类分两位"）。查询失败、载荷不含硬件事实或没有 `KNOWN` 位（旧驱动，`flags` 只有 0x1、0x2）时按内核没有报告处理，保持原来的缺省。

### 按资源种类分两位

VOP2 只在 Cluster 窗口解 AFBC，Esmart 窗口按线性读。可显示资源由哪个窗口扫描，取决于它是哪一种资源：dwm 主表面由各口的桌面窗口扫描；应用的全屏缓冲由 dwm 先放到叠加平面，由池的第一层叠加窗口扫描，也可能在层 0 由桌面窗口扫描。两种窗口的能力不同：`DeskCluster` 没有 bit1 时第二个口的桌面是 ESMART0（扫不了 AFBC），它的第一层叠加却是 CLUSTER1（能扫）；`DeskCluster` 缺省 3 时两个口的桌面都是 Cluster，池的第一层叠加也是 Cluster（第一个口 CLUSTER3、第二个口 CLUSTER0）。因此内核报两组位，用户态按资源种类挑一组：

| 种类（`AfbcResourceKind`） | 资源 | 怎样认出 | 判定（`UmdPolicy.h`） | 看的位 |
|---|---|---|---|---|
| `SCANOUT_PRIMARY` | dwm 主表面（独占全屏应用的主表面同属这一类） | 不共享、带非间接主表面描述：`MiscFlags` 不带 `SHARED`，`pPrimaryDesc` 非空且 `Flags` 不带 `INDIRECT`（开发板实测 `MiscFlags` 0x20000、`BindFlags` 0xa8、带主表面描述）；分类给私有标志 `F_SCANOUT` 0x8，内核把它记成 dwm 主表面 | `AfbcPrimaryWanted` | `KNOWN` 与 `SCANOUT`：每个口的桌面窗口都是 Cluster 窗口 |
| `DISPLAYABLE` | 应用的可显示缓冲 | 其余可显示候选：翻页模型交换链缓冲（开发板实测 `MiscFlags` 0x20002、`BindFlags` 0xa8、带主表面描述 `Flags` 0x1），合成交换链缓冲与共享可显示纹理；分类给私有标志 `F_DISPLAYABLE \| F_NO_CPU_VISIBLE` 0x21，内核把它记成可显示分配 | `AfbcDisplayableWanted` | 先看上一行两位；再看 `OVL_KNOWN` 与 `OVL_SCANOUT`：每个有叠加池的口，池的第一层叠加窗口都是 Cluster 窗口 |
| `DISPLAYABLE` | dwm 的交换链缓冲 | 没有主表面描述（开发板实测 `MiscFlags` 0x0、`BindFlags` 0xa8） | `AfbcDisplayableWanted` | 同上一行：它是直接翻转询问里的一方，修饰符必须与应用的可显示缓冲相同 |

- 种类由 `AfbcResourceKindFor(MiscFlags, 有无主表面描述, 描述 Flags)` 给出，与分配私有标志的分类是同一条判定（`IsScanoutPrimary`，即 `SharedAllocPlanFor` 的主表面类）：用户态按哪一组位建、内核把这块分配记成哪一种，两边一致。`AfbcWantedFor(种类, …)` 按种类挑判定。
- 不能只按有没有主表面描述分：翻页模型交换链缓冲同样带主表面描述，只是共享。按描述分会把它当成 dwm 主表面、按桌面窗口一件判成 AFBC，在第一层叠加窗口是 Esmart 窗口的口上，叠加核对随即以 `an afbc plane needs a cluster window` 拒绝这个平面。改前的开发板实测：内核按寄存器现值回答 `hw.flags` 0x25f（第二个口的第一层叠加是 ESMART0），`d3d11probe -mpo` 的 960×540 叠加交换链缓冲仍按 AFBC 建（分配长度 0x205f80 是 AFBC 总长），层 1 被拒，取证行写 `kind displayable allocation`。种类因此写成 `enum class`，`UmdPolicy.h` 用 `static_assert` 核对它不能由 `bool` 隐式换来，调用方传不进一个"有没有描述"的布尔量。0x25f 是 CLUSTER0 归 VP0 时的旧读数（改前内核读寄存器现值回答），内核改按"目标 2 不在已提交拓扑"的布局回答之后不再出现，同一块板上是 0x3f。
- 内核没有报告 `OVL_KNOWN`（旧驱动）时，`AfbcDisplayableWanted` 的答案与 `AfbcPrimaryWanted` 相同，行为与只有一组位时一样。
- 有 `OVL_KNOWN` 没有 `OVL_SCANOUT` 时，`hw.flags` 的 bit 7..6 是第一个不满足的口号、bit 11..8 是它的第一层叠加窗口编号；原因串写出口号与窗口名，例如 `kernel: port 1 overlay window ESMART0 is not a cluster window`。位与字段的定义、窗口编号到名字的表在两个前端共用的 `src/panfrost/win32_umd_common/pan_wddm_display.h` 第六节（`pan_wddm_afbc_app_kernel_allows`、`pan_wddm_display_window_name`），与内核契约头 `driver/rk3588gpu_uapi.h` 同值，`Adapter.cpp` 用 `static_assert` 核对。
- 代价：内核按"每个有叠加池的口"回答，不按当前接着的口、也不按目标 2 在不在已提交拓扑回答（这个答案在打开适配器时读一次，之后显示拓扑可以变）。目标 2 进拓扑时 CLUSTER0 回去作它的桌面，第二个口的第一层叠加换成 ESMART0，应用缓冲在第二个口进不了叠加层、由 dwm 合成：两笔按"不在"回答的代价只是这段时间里第二个口的应用缓冲失去 AFBC 的带宽节省，呈现在两种回答下相同（都是合成）。dwm 主表面不受影响，仍按 AFBC 建。
- D3D12 用户态驱动没有 dwm 主表面，可显示资源（交换链缓冲）全按 `pan_wddm_afbc_app_kernel_allows` 判，见 [D3D12 的可显示资源](../../../d3d12/present/displayable/README.md)。

- 环境变量只对设了它的进程生效，dwm 的环境变量改不了：要比较线性与 AFBC 时，在测试进程里设这个环境变量运行探针；要让 dwm 的主表面退回线性，用内核报告那一半（桌面窗口不在 Cluster 上的情形，见[Cluster 窗口写表](../../../display/mpo/cluster-afbc/design.md)）。
- 环境变量那一半在进程内第一次建可显示资源时读一次，之后使用缓存；改开关后要重启进程。内核报告那一半在每次打开适配器时覆盖，建资源时取当前值。
- 关闭 AFBC 后 10 位资源无法扫描。

日志写在本进程的用户态驱动日志 `C:\rock5t\tmp\d3d10umd-<进程号>.log`（见[诊断与开发板辅助 › 证据放哪](../../../testing/helpers/README.md#证据放哪)），不进测试程序的标准输出；开发板切片要读这几行时从这个文件取，写法见[截屏与录屏的测试](../screen-capture/testing.md)"开发板判据"。打开适配器时写读回答的一行；建第一个可显示候选时读环境变量并写一行，开与关都写；内核报告把答案压低或解除时另写一行，结果或 `hw.flags`/原因任一变化即写（三者全同才不重复）：

| 日志行 | 含义 |
|---|---|
| `OpenAdapter: afbc scanout read: object=UMDRIVERPRIVATE VERSION reply payload=<n> hw flags 0x<x>` | 打开适配器时读到了内核的回答，取值变了才再写；载荷短于 168 字节时行尾另写 `(the payload has no hw facts: AFBC follows the env default)` |
| `OpenAdapter: afbc scanout not read: object=UMDRIVERPRIVATE VERSION reply hr=0x<x> payload=<n> magic=0x<x> -> the kernel did not report, AFBC primary follows the env default` | 查询失败或应答不是本驱动的，按内核没有报告处理（同一对 `hr`、`payload` 只写第一次） |
| `afbc primary: on (env RK_UMD_AFBC_PRIMARY=(unset)): eligible displayable 2D resources are created as AFBC` | 没有设环境变量 |
| `afbc primary: on (env RK_UMD_AFBC_PRIMARY=<值>): …` | 设了环境变量但不是恰好 `0` |
| `afbc primary: off (env RK_UMD_AFBC_PRIMARY=0): displayable resources are created linear, 10-bit resources are not scannable` | 由环境变量关闭 |
| `afbc primary: off (kernel hw flags 0x<x>: a port's desktop window is not a cluster window): displayable resources are created linear, 10-bit resources are not scannable` | 由内核报告关闭，括号里是该次应答的 `hw.flags` 与原因 |
| `afbc primary: on (kernel hw flags 0x<x>): eligible displayable 2D resources are created as AFBC` | 内核报告解除（例如重启 GPU 设备后桌面回到 Cluster 窗口），之前写过 off 行时 |
| `afbc displayable: off (kernel hw flags 0x<x>: port <n> overlay window <名字> is not a cluster window): application displayable buffers and dwm swap chain buffers are created linear, 10-bit resources are not scannable` | 应用的可显示缓冲与 dwm 的交换链缓冲由内核报告关闭：第 `<n>` 个口的第一层叠加窗口不是 Cluster 窗口；dwm 主表面不受这一行影响。当前内核的两个口第一层叠加都是 Cluster 窗口（第二个口是 CLUSTER0），这一行只在旧内核上出现 |
| `afbc displayable: off (kernel hw flags 0x<x>: a port's desktop window is not a cluster window): …` | 这一类缓冲因桌面窗口一件关闭（与 dwm 主表面同一原因） |
| `afbc displayable: on (kernel hw flags 0x<x>): eligible application displayable buffers and dwm swap chain buffers are created as AFBC` | 这一类缓冲由内核报告解除，之前写过 off 行时 |

内核报告了 `OVL_KNOWN` 时两种资源各记各的日志状态：`afbc primary:` 行只说主表面类（dwm 主表面），`afbc displayable:` 行只说可显示资源一类，同一进程两行可以并存。没有报告（旧内核）时两种资源的答案相同，共用一份状态，只写 `afbc primary:` 一行，与只有一组位时相同（`UmdPolicy.h` 的 `AfbcLogSlotFor`）。应用进程里通常只有可显示资源：内核报告叠加窗口一件不满足时它写 `afbc primary: on (env …)`（环境变量那一行）与 `afbc displayable: off (…)` 两行，后一行才是它的交换链缓冲的答案。

环境变量的判定是 `UmdPolicy.h` 的纯函数 `AfbcPrimarySwitchOn`；两半的合判是同文件的 `AfbcPrimaryWanted`（主表面类）与 `AfbcDisplayableWanted`（其余可显示资源），`AfbcWantedFor` 按资源种类挑一个，种类由 `AfbcResourceKindFor` 给出；`Resource.cpp` 的 `CurrentAfbcPrimary(种类)` 取进程内状态、合判并写日志，`AfbcPrimaryPlanFor` 先判可显示候选，再按 `MiscFlags` 与主表面描述求种类。`Adapter.cpp` 读到回答与查询失败各写一行（上表前两行），都不影响打开适配器。

### 窗口 BitBlt 交换链的后备缓冲

窗口 BitBlt 交换链的后备缓冲不扫描。它的内容只经两条路读出：GPU 交帧的拷贝程序与 GDI 读回，两条路都按线性内存读。按 AFBC 建省不下扫描带宽，还会使这类帧失去 GPU 交帧、改为 GDI 读回。因此这类缓冲按线性建，原因串是 `windowed bitblt back buffer: the gpu copy route and gdi readback read linear memory`。

`AfbcPrimaryPlanFor` 用 `WindowedBltBackBufferFor` 填这一项，三个条件都成立时为真：

1. `UmdPolicy.h` 的 `IsBltModelBuffer(MiscFlags, BindFlags)` 成立：不共享、带 `BIND_PRESENT`。
2. 建资源请求没有主表面描述（`pPrimaryDesc` 为空）。
3. 资源的 `MiscFlags` 不为 0（走到这里的资源都走自建共享分配）。

第 3 条用于排除 dwm 的交换链缓冲。它同样不共享、带 `BIND_PRESENT`、没有主表面描述，但它是直接翻转询问里的一方，修饰符必须与应用的可显示缓冲相同；开发板实测它的 `MiscFlags` 为 0x0，应用的 BitBlt 后备缓冲是 0x8（`DISCARD_ON_PRESENT`）。

开发板实测的建资源标志与结果（第 3 行是第 1 行的标志加上设想的主表面描述）：

| 资源 | `MiscFlags` / `BindFlags` | 主表面描述 | 结果 |
|---|---|---|---|
| 应用的窗口 BitBlt 后备缓冲（`B8G8R8A8_UNORM` 1920×1080） | 0x8 / 0xa0 | 无 | 线性 |
| ANGLE 的窗口交换链（`R10G10B10A2_UNORM` 1152×648） | 0x8 / 0xa0 | 无 | 线性 |
| 同一组标志、带主表面描述 | 0x8 / 0xa0 | 有 | 判定不变 |
| flip 模型与合成交换链 | 0x20002 / 0xa8 | 不参与（资源共享，第 1 条不成立） | 判定不变 |
| dwm 与开始菜单的共享面 | 0x2 / 0xa8 | 无 | 判定不变 |
| dwm 的主表面 | 0x20000 / 0xa8 | 有 | 判定不变 |
| dwm 的交换链缓冲 | 0x0 / 0xa8 | 无 | 判定不变 |

- 限制：别的进程按 `MiscFlags` 0x0、带 `BIND_PRESENT`、没有主表面描述建的窗口 BitBlt 后备缓冲与 dwm 的交换链缓冲分不开，仍按 AFBC 建，它的帧落 GDI 读回，画面正常。

## AFBC 布局

四个量由 `pan_resource_wddm.c` 的 `panfrost_afbc_primary_layout` 计算：内部按二维、单 mip、单层、单采样建一个 `pan_image`，用 `pan_image_layout_init` 初始化 AFBC 布局，再取 WSI 行距、头长、数据区偏移与整面长度 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:34-52]、[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:69-180]。修饰符不是本模块认的那一种、格式不能作 AFBC、宽高为 0、没有 panfrost 屏或布局初始化失败时，函数返回对应的拒绝原因，出参不写。软件档没有这份实现，由调用方的空桩返回失败。

公式（16×16、SPARSE、不平铺、每像素 32 位，G610 是 v10）[推断]：Wb = ⌈宽 ÷ 16⌉，Hb = ⌈高 ÷ 16⌉；头的行距 = Wb × 16 字节；头长 = Wb × Hb × 16；数据区偏移 = 头长按 128 向上对齐；数据区长 = Wb × Hb × 1024；总长 = 数据区偏移 + 数据区长；`RKG_SURF_PRIV.Pitch` 写 panfrost 的 WSI 行距 = Wb × 64 字节 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_afbc.h:348-430]。`R10G10B10A2_UNORM` 同为每像素 4 字节，布局与 `B8G8R8A8_UNORM` 逐字节相同。

算例（开发板实测的宽高，内核与 mesa 的单测抄同一组数）[推断]：

| 宽×高 | WSI 行距 B | 头长 B | 数据区偏移 B | 总长 B |
|---|---|---|---|---|
| 1920×1080 | 7 680 | 130 560 | 130 560 | 8 486 400 |
| 3840×2160 | 15 360 | 518 400 | 518 400 | 33 696 000 |
| 2560×1440 | 10 240 | 230 400 | 230 400 | 14 976 000 |
| 1280×720 | 5 120 | 57 600 | 57 600 | 3 744 000 |
| 1366×768 | 5 504 | 66 048 | 66 048 | 4 293 120 |
| 17×17 | 128 | 64 | 128 | 4 224 |
| 16×16 | 64 | 16 | 128 | 1 152 |

内核的核对口径：修饰符是 `0x0800000000000051`；DXGI 格式是上面七种之一；单 mip、单层、单采样；`Pitch` 等于 Wb × 64；分配长度不小于总长（不要求相等，分配按 4 KiB 取整）。

## 建与打开

建资源在 `Resource.cpp` 的 `CreateSharedResource`。资源走自建共享分配（`CreateResourceWithLayout` 求一次 `shared_path`，交给 `AfbcPrimaryPlanFor`）且是可显示候选（带 `BIND_PRESENT`、带主表面描述或带 `SHARED_DISPLAYABLE`）、按它的资源种类开关没有关（上文"开关"）、资格成立时，`AfbcPrimaryPlanFor` 调 `panfrost_afbc_primary_layout` 取四个量，计划里记下 `wanted`、行距、总长、头长与数据区偏移。建分配时：

- `RKG_SURF_PRIV.Pitch` 写 WSI 行距（Wb × 64），`Modifier` 写 `0x0800000000000051`，`SampleCount` 写 1（DDI 的 `SampleDesc.Count` 为 0 时按单采样算）。
- `RKG_ALLOC_PRIV2.Size` 与 `winsys_handle.size` 写总长，`winsys_handle.stride` 写 WSI 行距，`winsys_handle.modifier` 写同一个修饰符。
- 分类用 `UmdPolicy.h` 的 `SharedAllocPlanFor`，输入里 `afbc` 为真：`R10G10B10A2_UNORM` 这时进可显示类，主表面描述不回 `NO_SCANOUT`。
- 建成功写一行 `CreateSharedResource #n: AFBC primary …`（尺寸、DXGI 格式、修饰符、行距、头长、数据区偏移、总长），同一行按 `SharedLogSlot` 限频。资格不成立、形状不成立或布局失败时按线性建，并写一行原因（同一原因只写第一次）。

打开在 `OpenResource`。修饰符只认线性与 AFBC 两种，其余拒绝。AFBC 时用同一个 `panfrost_afbc_primary_layout` 按私有数据里的格式、宽高与修饰符重算布局，然后核四件事：`surf->Format` 是七种 AFBC 主表面格式之一；单 mip、单层、单采样；`Pitch` 等于布局给出的 WSI 行距；分配级 `RKG_ALLOC_PRIV2.Size` 不小于总长。任一项不成立就回 `E_OUTOFMEMORY` 并写原因。`winsys_handle.size` 给总长，`modifier` 给私有数据里的值。

kmod 的 D3D 打开档（`pan_wddm_kmod_shared_priv_check_d3d_open`）目前只认线性修饰符。前端把修饰符清零后交给它核其余字段（魔数、版本、mip 与层数、采样数、行距对齐），AFBC 的修饰符与总长由前端自己核；两份核对合起来覆盖同一组字段。

## 拷贝、交帧与直接翻转

AFBC 资源的修饰符由 `ResourceModifier.h` 的 `ResourceModifierOf` 查询（交帧选路、直接翻转询问与资源布局查询共用这一份）：它调用 panfrost 屏的 `resource_get_param` 取 `PIPE_RESOURCE_PARAM_MODIFIER`。软件档、屏没有这个参数或查询失败时按线性（0）处理。是不是 AFBC 按修饰符族判（`AfbcPrimary.h` 的 `ModifierIsAfbcFamily`：高 12 位是 ARM 厂商号 0x08 与 AFBC 类别 0），不只认主表面用的 `MODIFIER_AFBC` 一个值：panfrost 自选的 AFBC 还可能带 SPLIT、TILED 等位 `[参考: include/drm-uapi/drm_fourcc.h 的 DRM_FORMAT_MOD_ARM_CODE；src/panfrost/lib/pan_format.h 的 drm_is_afbc]`。

### 拷贝

前端不为 AFBC 另选拷贝路线。`ResourceCopy`、`ResourceCopyRegion` 只调驱动的 `resource_copy_region`；DXGI 的 `_Blt`、`_Blt1`、拷贝式轮换（`RotateByCopy`）与 hDst 呈现共用 `DxgiFns.cpp` 的 `CopySubresourceForPresent`，同格式、不拉伸时同样调 `resource_copy_region`，见 [blit 交换链 › `_Blt`](../blt-swapchain/design.md#D3D-PRES-BLT-BLIT%20_Blt)。panfrost 映射 AFBC 资源时先 blit 到线性的暂存资源再映射，`resource_copy_region` 对 AFBC 资源读写的结果正确 `[参考: src/gallium/drivers/panfrost/pan_resource.c 的 panfrost_ptr_map]`；驱动先走 GPU 拷贝时连这一次往返也省去。

### GPU 交帧

BitBlt 交换链的 GPU 交帧由内核在应用队列上执行拷贝程序，拷贝程序按线性内存读写。`PresentBltGpuSourceOk(src_afbc)` 在源不是 AFBC 时返回真；源是 AFBC 时 `_Present` 不直接交这一帧，先 blit 进驱动的线性中转分配再交（`resolve_present_cb`，原因 `PRESENT_STAGE_AFBC`，见 [blit 交换链 › 多重采样的后备缓冲](../blt-swapchain/design.md#D3D-PRES-BLT-MSAA%20多重采样的后备缓冲)）。改前这一帧落 GDI 读回；dwm 的桌面复制交换链（`0x0 / 0xa8`）在内核报告 `AFBC_OVL_SCANOUT` 时按 AFBC 建，它的帧没有窗口，GDI 读回交不出去、回错，dwm 随即重建设备，桌面复制失效（开发板实测）。

- 窗口 BitBlt 交换链的后备缓冲按线性建（见上文"窗口 BitBlt 交换链的后备缓冲"），AFBC 打开时这类帧仍选这条路。
- 仍会遇到 AFBC 源的情形：源不是按上文三个条件判出的窗口 BitBlt 后备缓冲，例如带主表面描述的缓冲。
- 线性 10 位源仍可经过这条路。
- 源是 AFBC 时写一行 `PresentStage #n: AFBC source decompressed to linear (… format=… src=0x…/0x… …)`（每种中转原因第一次）。改前写 `PresentGpu #n: not selected: source is AFBC …`，帧落 GDI 读回。

### 直接翻转

直接翻转询问的判定是 `UmdPolicy.h` 的 `CheckDirectFlipSupportFor`，`DirectFlipResource` 带修饰符。`DirectFlipSnapshot` 取修饰符（`PIPE_RESOURCE_PARAM_MODIFIER`）与行距（`PIPE_RESOURCE_PARAM_STRIDE`），线性与 AFBC 都取 panfrost 布局给出的值：AFBC 是 WSI 行距（Wb × 64），线性是布局的行距。

与 AFBC 有关的三项条件：

1. 修饰符必须相同，不同时返回 `DFLIP_MODIFIER`（`modifier differs (linear vs AFBC)`）。1920 宽的线性与 AFBC 布局行距都是 7680，只比行距分不开。
2. 格式必须相同。
3. 格式在这种布局下要能扫描（与共享分配分类同一条判定 `FormatScanoutOkFor`）：`R10G10B10A2_UNORM` 只在 AFBC 时能扫描，线性 10 位返回 `DFLIP_NOT_SCANNABLE`。

`CheckDirectFlipSupport11_1` 的日志在 `r1`、`r2` 两组取值里各有一个 `mod=` 字段。

## 代码位置

| 内容 | 位置 |
|---|---|
| 资格判定、修饰符常量、打开核对 | `src/gallium/frontends/d3d10umd/common/AfbcPrimary.h` 的 `EligibilityFor`、`WindowedBltBackBufferFor`、`FormatOk`、`EligibilityName`、`SampleCountFor`、`OpenCheckFor` |
| 开关的判定与环境变量名 | 同目录 `UmdPolicy.h` 文件末尾的 `AfbcPrimarySwitchOn`、`D3D10UMD_AFBC_PRIMARY_SWITCH_ENV` |
| 两半的合判 | 同目录 `UmdPolicy.h` 的 `AfbcPrimaryWanted`（两位常量 `PV_QAI_HW_F_AFBC_KNOWN` / `_AFBC_SCANOUT`）、`AfbcDisplayableWanted`（另两位 `PV_QAI_HW_F_AFBC_OVL_KNOWN` / `_AFBC_OVL_SCANOUT`）与按资源种类挑判定的 `AfbcWantedFor` |
| 资源种类 | 同目录 `UmdPolicy.h` 的 `AfbcResourceKind`、`AfbcResourceKindFor`；与分配分类共用的主表面类判定 `IsScanoutPrimary` |
| 两个前端共用的内核一半、窗口名表 | `src/panfrost/win32_umd_common/pan_wddm_display.h` 第六节的 `pan_wddm_afbc_primary_kernel_allows`、`pan_wddm_afbc_app_kernel_allows`、`pan_wddm_afbc_overlay_why`、`pan_wddm_display_window_name` |
| 内核报告的读取 | 同目录 `Adapter.cpp` 的 `AdapterQueryAfbcScanout`、`d3d10umd_adapter_afbc_qai` |
| 开关的读取、合判与日志行 | 同目录 `Resource.cpp` 的 `CurrentAfbcPrimary` |
| 建资源计划与建分配 | `src/gallium/frontends/d3d10umd/Resource.cpp` 的 `AfbcPrimaryPlanFor`、`CreateSharedResource` |
| 打开 | 同目录 `Resource.cpp` 的 `OpenResource` |
| 分类与可扫描格式 | 同目录 `UmdPolicy.h` 的 `FormatScanoutOkFor`、`SharedAllocPlanFor` |
| 交帧的规则、直接翻转 | 同目录 `UmdPolicy.h` 的 `PresentBltGpuSourceOk`、`CheckDirectFlipSupportFor` |
| 修饰符查询与调用点 | `ResourceModifier.h` 的 `ResourceModifierOf`；`AfbcPrimary.h` 的 `ModifierIsAfbcFamily`；`Resource.cpp` 的 `DirectFlipSnapshot`、`CheckDirectFlipSupport11_1`；`DxgiFns.cpp` 的 `_Present`（交帧选路）；`DeviceFuncsWddm.cpp` 的 `GetResourceLayoutWddm2_0` |
| AFBC 布局的四个量与拒绝原因 | `src/gallium/drivers/panfrost/pan_resource_wddm.c` 的 `panfrost_afbc_primary_layout`、`panfrost_afbc_primary_status_name`；声明在 `pan_wddm_frontend.h` |
| 资格判定、打开核对与拷贝/翻转规则的单测 | `src/gallium/frontends/d3d10umd/common/AfbcPrimary_test.cpp`，登记在 `src/panfrost/lib/kmod/meson.build` 的 `d3d10umd_afbc_primary` |
| 布局算例的单测 | `src/panfrost/lib/tests/test-layout.cpp` 的 `AFBCLayout.PrimaryExamplesB8G8R8A8`、`PrimaryExamplesR10G10B10A2`、`PrimaryModifierAndFormat` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`、`src/gallium/drivers/panfrost/` 与 `src/panfrost/lib/tests/`。

## 测试

- `AfbcPrimary_test.cpp`：七种格式与 `DXGI_FORMAT_UNKNOWN`（0）逐个输入，DXGI 格式 0～130 全值逐项核对；四种用法、CPU 访问的 0/1/2/3 与表外位、绑定枚举的 0 与九个单独位及组合、mip/层/采样与宽高的 0 与常见取值逐项核对；再按格式 × 绑定 × CPU 访问 × 形状的矩阵核对每条拒绝原因。开发板实测的可显示缓冲（`MiscFlags` 0x20002、0x20000、0x2、0x8，`BindFlags` 0xa8、0xa0，1920×1080、3840×2160、1366×768）原样输入一遍。`SampleCountFor` 的 0 归一、可扫描格式（六个 32 位 RGB 与 10 位只在 AFBC 时）逐个输入；打开核对按七组算例的行距与总长核对长度正好、少 1、按 4 KiB 取整，再输入线性、SPLIT、TILED、32×8 与无效修饰符五种坏值。
- `AfbcPrimary_test.cpp` 的 `test_switch`：没有设置与 `0` 两种取值，以及空串、`1`、`00`、` 0`、`0 `、`off` 六种按缺省开的取值，逐个核对；另核环境变量名的字面量。
- `AfbcPrimary_test.cpp` 的 `test_wanted`：`AfbcPrimaryWanted` 的判定次序逐格核对——环境变量关、旧内核（开发板实测 `flags=0x00000003`）、有 `KNOWN` 没有 `SCANOUT`（原因串的字面量）、两位都在、查询失败与载荷不含 hw（0、152、167）；`flags` 的其余组合（`0x0`、`0x8`、`0xC`、带高位位）与 `why` 为 `NULL` 的用法。
- `AfbcPrimary_test.cpp` 的 `test_displayable_wanted`：`AfbcDisplayableWanted` 与 `AfbcWantedFor` 逐格核对——旧内核 `hw.flags` 0xF（开发板实测，`DeskCluster` 缺省 3）两种资源都许可；旧内核 0x7 应用缓冲与改前一样不许可；改前内核在同一块板上按寄存器现值回答的 0x25F（池按开发板实测：第一个口第一层叠加 CLUSTER3、第二个口 ESMART0）应用缓冲不许可、原因串 `kernel: port 1 overlay window ESMART0 is not a cluster window`，dwm 主表面仍许可（现在内核按"目标 2 不在已提交拓扑"的布局回答 0x3F，0x25F 作为旧读数的一组输入保留）；dwm 的交换链缓冲（没有主表面描述）与应用缓冲同一答案；0x3F 两种都许可；桌面一件先判（0x37）；第一个口 ESMART3（0x91F）与表外窗口编号（0xF5F）的原因串；环境变量关、查询失败与载荷不含 hw。
- `AfbcPrimary_test.cpp` 的 `test_resource_kind`：开发板实测的建资源请求与内核回答原样输入，走种类、总答案与资格三步。请求有四组：`d3d11probe -mpo` 的 960×540 叠加交换链与 `-dflip` 的 1920×1080 全屏交换链（都是 `MiscFlags` 0x20002、`BindFlags` 0xa8、主表面描述 `Flags` 0x1）、dwm 的交换链缓冲（0x0、0xa8、没有描述）、dwm 的主表面（0x20000、0xa8、带描述；描述的 `Flags` 开发板上没有记下，取 0x1，0 与 0x2 另核）；回答有两组：改前内核的 `hw.flags` 0x25F 与只有 `OVL_KNOWN`、口 1、ESMART0 的 0x250。期望前三组按线性建（原因串 `kernel: port 1 overlay window ESMART0 is not a cluster window`、日志记第 1 格），dwm 主表面按 AFBC 建；四组的资格都成立，种类与 `SharedAllocPlanFor` 的主表面类一致。另有 SDK 未定取值（描述 `Flags` 0、0x2、`INDIRECT`、全 1，`MiscFlags` 全 1）与 6 × 2 × 5 个组合上两处分法逐格一致。按有没有主表面描述分（改前的分法）时这组用例失败。
- `AfbcPrimary_test.cpp` 的 `test_windowed_blt`：上文"窗口 BitBlt 交换链的后备缓冲"一节表中开发板实测的标志按原样输入，三个条件用 `IsBltModelBuffer`、主表面描述有无与 `MiscFlags` 是否为 0 计算。核对两组窗口 BitBlt 后备缓冲被拒且原因是这一项，其余各组通过；三个条件的八种组合；另有条件不满足时先返回那一条；原因串的字面量。
- `AfbcPrimary_test.cpp` 的 `test_bind`：绑定带 UAV（`BIND_PRESENT | BIND_UNORDERED_ACCESS` 与 0x1a8）不合格。
- `test-layout.cpp`：七组算例 × `B8G8R8A8_UNORM` 与 `R10G10B10A2_UNORM` 两种格式，逐个核对 WSI 行距、头长、数据区偏移与总长；另核对修饰符字面量、SPLIT/TILED/32×8/INVALID 四种变体都不等于它，两种算例格式能作 AFBC 而 `PIPE_FORMAT_NONE` 不能。
- `AfbcPrimary_test.cpp` 的 `test_copy_and_flip_rules`：DXGI Blt 的拷贝选路四种组合；GPU 交帧的源（线性放行、AFBC 拒绝）；直接翻转按开发板实测的一对（1920×1080、`B8G8R8A8`、两份都按 AFBC 建、WSI 行距 7680）判通过；修饰符不同返回 `DFLIP_MODIFIER`；10 位两份都按 AFBC 建通过、都线性返回 `DFLIP_NOT_SCANNABLE`。直接翻转的其余条件在 `UmdPolicyPresent_test.cpp` 第 24 节。
- 三项都只在 x64 主档的 `meson test` 里运行：ARM64 与 x86 档不执行 mesa 单测。

开发板判据（尚未运行）：不设开关，`DeskCluster` 缺省已为 3，重启后用户态日志应有 `afbc primary: on (env RK_UMD_AFBC_PRIMARY=(unset)): …` 与 `CreateSharedResource #n: AFBC primary 1920x1080 dxgi fmt 87 modifier 0x0800000000000051 … size 8486400`；内核日志两个口切到 AFBC、读回一致，降级与拒绝 0 行；`gpudiag rphys` 读 CLUSTER2 的 `CLUSTER_CTRL` bit1 为 1、`AFBCD_CTRL` 为 `0xD4`，CLUSTER1 同样；纯色判读通过（红蓝没有对调）；`d3d11probe -dflip` 与 `-mpo` 末行 `RESULT` 通过；`display-mode.ps1` 把第一个口换到 1280×720 再换回，每次之后纯色判读通过。对照：在探针进程设 `RK_UMD_AFBC_PRIMARY=0` 运行 `d3d11probe -dflip`，该进程的用户态日志应有 `afbc primary: off (env RK_UMD_AFBC_PRIMARY=0): …`，没有该进程的 `AFBC primary` 建资源行。可见画面的安全要求见[显示安全](../../../testing/display-safety.md)。

按资源种类分两位的开发板判据是切片 `D3D-PRES-CAPT:dflip-overlay`（[截屏与录屏的测试](../screen-capture/testing.md)"开发板判据"，含判读表）：`DeskCluster` 不设（缺省 3），两个口扩展、主屏在第二个口时，在主屏上各运行一次 `d3d11probe -dflip` 与 `-mpo`，探针进程的用户态日志有 `OpenAdapter: afbc scanout read: … hw flags 0x3f`、没有 `afbc displayable: off` 一行，应用与 dwm 的交换链缓冲都有 `CreateSharedResource #n: AFBC primary` 一类按 AFBC 建的建资源行，内核日志没有 `an afbc plane needs a cluster window`，`-dflip` 第 2、3 段与 `-mpo` 的呈现方式里有 `overlay`。dwm 主表面仍按 AFBC 建：读数在 dwm 的用户态日志（`CreateSharedResource #n: AFBC primary` 的主表面行）与叠加核对放行行里层 0 的布局，切片不另判。只用第一个口时应用缓冲同样按 AFBC 建（第一个口的第一层叠加一直是 CLUSTER3）。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 建资源日志出现 `format is not an AFBC primary format` | 格式不在七种之内，或传入了 `DXGI_FORMAT_UNKNOWN` | 看同一行日志里的格式、宽高与绑定 | 改用七种格式之一；仍按线性建是预期行为 |
| 建资源日志出现 `modifier is not 0x0800000000000051` | 修饰符带 `SPLIT`、`TILED`、32×8 或无效 | 看日志里的修饰符取值 | 扫描分配只认那一种修饰符；panfrost 自选的修饰符不能交给 VOP2 |
| 布局量与算例表不一致 | panfrost 的布局公式或 arch 变了 | 运行 `panfrost` 套件的 `panfrost_tests`，看 `AFBCLayout.Primary*` 三项 | 先查公式，再决定改前端还是改 panfrost；两侧算例必须是同一组数 |
| 分配长度小于总长 | 分配按 4 KiB 取整时少计了头长与数据区 | 看总长、分配长度与 `Pitch` | 总长按 数据区偏移 + 数据区长 计算，分配长度向上取整 |
| `OpenResource #n: AFBC pitch … != layout WSI pitch …` | 私有数据的 `Pitch` 与布局给出的 WSI 行距不一致 | 看行里的两个行距、宽高与格式 | 创建方按 `panfrost_afbc_primary_layout` 的 WSI 行距写 `Pitch`；私有数据跨进程，按不可信输入拒绝 |
| `OpenResource #n: AFBC allocation check failed: allocation is shorter than the AFBC layout` | 分配级 `RKG_ALLOC_PRIV2.Size` 小于布局总长 | 看行里的分配长度与总长 | 创建方按总长定分配大小；分配按 4 KiB 取整后应不小于总长 |
| 设了环境变量，日志仍是 `afbc primary: on` | 值不是恰好 `0`，或进程在设环境变量之前已经读过开关 | 看 `afbc primary:` 一行括号里的取值 | 值写 `0`；改后重启进程 |
| 某个进程没有按 AFBC 建，日志是 `afbc primary: off (env RK_UMD_AFBC_PRIMARY=0)` | 这个进程设了关闭开关 | 看该进程的环境变量 | 去掉环境变量后重启进程 |
| 某个进程没有按 AFBC 建，日志是 `afbc primary: off (kernel hw flags 0x…: a port's desktop window is not a cluster window)` | 内核报告某个口的桌面窗口不是 Cluster 窗口，AFBC 主表面在 Esmart 窗口上扫不出来 | 看内核日志的 `qai: afbc scanout` 一行的口号与窗口号，`gpudiag disp` 的 `desktop` 字段核对两个口的桌面窗口；第一个口在 ESMART2 时找 `port 0 desktop switch skipped (takeover)` 与 `port 0 desktop stays on esmart2` 两行的原因 | 第一个口的桌面记录在接管时就换到 CLUSTER2（VP2 不出帧时只移记录，见[10 位主表面扫描的设计](../../../display/hdr/argb10-scanout/design.md)的"桌面窗口的来源"）；整组写回把它移回 ESMART2 之后由换模式第 6 步移回，那段时间里打开适配器的进程按线性建，dwm 下一次打开适配器时按 AFBC 建；`DeskCluster` 没有 bit0 或换窗前置不满足时按线性建是对应的正确回退 |
| 应用的全屏缓冲按线性建，日志是 `afbc displayable: off (kernel hw flags 0x…: port <n> overlay window <名字> is not a cluster window)`，dwm 主表面仍是 AFBC | 内核按寄存器现值回答，而那个口的第一层叠加窗口不是 Cluster 窗口。旧读数是 0x25f（第二个口 ESMART0，CLUSTER0 归 VP0 的时候）：内核改按"目标 2 不在已提交拓扑"的布局回答之后，两个口的第一层叠加都是 Cluster 窗口，这一行只在旧内核上出现 | 看内核日志的 `qai: afbc overlay scanout` 一行与启动时的 `disp.mpo: port <n> pool ok: … overlay <窗口>` 一行；`hw.flags` 是 0x25f 一类带口号与窗口编号的旧读数时，内核不是当前版本 | 换当前内核；旧内核上这是预期行为，线性缓冲能进入独立翻转，dwm 主表面不受影响 |
| 内核已回答线性（`qai: afbc overlay scanout 0: port <n> overlay window <名字> … user mode creates application displayable buffers linear`），应用的交换链缓冲仍按 AFBC 建，叠加核对以 `an afbc plane needs a cluster window` 拒绝层 1 | 用户态没有读到回答（按缺省许可），或这块缓冲被分到了主表面类 | 应用进程的用户态日志：有没有 `OpenAdapter: afbc scanout read` 一行与它的 hw flags、`afbc displayable:` 一行、`CreateSharedResource #n: displayable surface` 一行的 `Misc`、`Bind` 与 `pPrimaryDesc`；内核取证行的 `pid` 与 `kind` | 没读到回答时按 `not read` 一行的 `hr` 与 `PayloadSize` 查查询；分错类时按 `AfbcResourceKindFor` 对照请求的三个字段。判读表见[截屏与录屏的测试](../screen-capture/testing.md)"开发板判据" |
| `PresentGpu #n: not selected: source is AFBC (modifier 0x0800000000000051), the gpu copy route reads linear memory` | 源是 AFBC，GPU 交帧的拷贝程序按线性内存读写 | 看行里的修饰符、格式与尺寸；看建资源日志里这份缓冲的 `MiscFlags`、`BindFlags` 与 `pPrimaryDesc` | AFBC 源改走中转之后的包不再出现这一行：AFBC 源改走中转，写 `PresentStage #n: AFBC source decompressed to linear`。旧包上出现时源是带主表面描述或 `MiscFlags` 为 0x0 的缓冲（dwm 的交换链缓冲），帧落 GDI 读回；窗口不明（1.6.1 表）时 GDI 也交不出去，`_Present` 回 `DXGI_DDI_ERR_UNSUPPORTED`，dwm 重建设备，桌面复制失效 |
| 建资源日志出现 `windowed bitblt back buffer: the gpu copy route and gdi readback read linear memory` | 资源是窗口 BitBlt 交换链的后备缓冲，按线性建 | 看同一行的 `bind`、`misc` 与 `primary desc` | 预期行为，不需要处理；这类帧经 GPU 交帧 |
| `CheckDirectFlipSupport11_1 … modifier differs (linear vs AFBC)` | 两份资源的修饰符不同 | 看行里两份资源的 `mod=` | 两份资源用同一种布局；1920 宽时线性与 AFBC 的行距都是 7680，不能仅比行距 |

## 依赖与被依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：[呈现与全屏](../../../d3d9/present/README.md)（`D9-PRES`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）、[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：职责、修饰符、资格判定、布局量、代码位置与测试。
