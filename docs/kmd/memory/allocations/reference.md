# 分配与共享的接口

## 五个分配 DDI

| DDI | 首参 | 作用 | 返回 |
|---|---|---|---|
| `DxgkDdiCreateAllocation` | `hAdapter` | 建分配簿记对象，填 `DXGK_ALLOCATIONINFO` 的出参 | `SUCCESS`、`INVALID_PARAMETER`、`NO_MEMORY` |
| `DxgkDdiDestroyAllocation` | `hAdapter` | 放创建引用；`DestroyResource` 只记日志 | 参数为空以外恒 `SUCCESS` |
| `DxgkDdiDescribeAllocation` | `hAdapter` | 回标准分配或共享表面的宽高格式 | `SUCCESS`、`NOT_SUPPORTED`、`INVALID_PARAMETER` |
| `DxgkDdiOpenAllocation` | `hDevice` | 取回 `RKG_ALLOC`，建设备侧引用 | `SUCCESS`、`INVALID_PARAMETER`、`NO_MEMORY` |
| `DxgkDdiCloseAllocation` | `hDevice` | 放设备侧引用 | 参数为空以外恒 `SUCCESS` |

- 五个入口都是 PASSIVE `[SDK: d3dkmddi.h:4002-4011、:4215-4234、:4130-4139、:1274-1283、:1293-1302]`。
- DDI 挂表在 `ddi.c`，入口先经日志包装。
- 标准分配的私有数据 DDI 见[标准分配的接口](../standard-allocations/reference.md)。

## 分配级私有数据

`RKG_ALLOC_PRIV2` 由 UMD 放在 `DXGK_ALLOCATIONINFO.pPrivateDriverData`，大小 48 B。

| 字段 | 偏移 | 含义 | 校验 |
|---|---|---|---|
| `Base.Magic` | 0 | `'AKGR'` = `0x414B4752` | 必须相等 |
| `Base.Version` | 4 | 2 | 1 没有尺寸字段，拒绝 |
| `Base.Flags` | 6 | `RKG_ALLOC_PRIV_F_*` | 不拒绝未知位；本驱动只认 `0x1`、`0x2`、`0x4`、`0x8`、`0x10`、`0x20`、`0x40`、`0x80` |
| `Base.BoFlags` | 8 | 第一段 `RKGPU_PANTHOR_BO_*` 原值 | 只记诊断 |
| `Base.ExclusiveVmSeq` | 16 | 独占 VM 序号 | 仅 `F_EXCLUSIVE` 时抄进对象 |
| `Base.Label` | 24 | UMD 标签指针 | 只记日志，不解引用 |
| `Size` | 32 | 请求字节数 | `> 0`，按 4 KiB 取整不溢出 |
| `Alignment` | 40 | 0 表示 4 KiB | 0 或 2 的幂且 `>= 4 KiB` |
| `Reserved` | 44 | 0 | 必须为 0 |

- 私有数据指针为空、长度小于 `RKG_ALLOC_PRIV` 或小于 `RKG_ALLOC_PRIV2` 都拒绝。
- 标志：`F_NO_CPU_VISIBLE`（0x1）单独出现时只记录；`F_EXCLUSIVE`（0x2）供页表更新核对 VM 序号；`F_UNCACHED`（0x4）供页表更新选属性；`F_SCANOUT`（0x8）与 `F_SCANOUT_TEST`（0x10）决定段；`F_DISPLAYABLE`（0x20）参与段选择与初始优先级；`F_HISTORY_BUFFER`（0x40）是历史缓冲，见下面"上报给 VidMm 的字段"的例外一行；`F_SHARE_KMD`（0x80）要求后备存储与内核共享，见[与内核共享后备存储](../shared-backing-store/reference.md)（`KMD-MEM-BSTOR`）。

## 上报给 VidMm 的字段

| 字段 | 值 |
|---|---|
| `Size` | 请求尺寸向上取整到 4 KiB |
| `Alignment` | 私有数据的对齐；0 时为 4 KiB |
| `PreferredSegment.SegmentId0` | 1（光圈段），见[段的选择](design.md#段的选择) |
| `SupportedReadSegmentSet`、`SupportedWriteSegmentSet` | `0x1`（光圈段） |
| `EvictionSegmentSet` | 0 |
| `PhysicalAdapterIndex` | 0 |
| `hAllocation` | `RKG_ALLOC*` |
| `AllocationPriority` | 初始优先级：主表面与能扫描的可显示分配 HIGH（`0xA0000000`），其余 NORMAL（`0x78000000`），见[初始优先级](design.md#初始优先级) |
| `FlagsWddm2.CpuVisible` | 光圈段分配恒 1 |
| `FlagsWddm2.Cached` | 0（CPU 映射为写合并） |
| `FlagsWddm2.PermanentSysMem` | 测试分配 1；主表面与能扫描的可显示候选 0；其余资源分配 0、其余 1 |
| `FlagsWddm2.AccessedPhysically` | 主表面、能扫描的可显示候选与 `F_SCANOUT_TEST` 置 1 |
| `FlagsWddm2.ExplicitResidencyNotification` | 仅 `F_SCANOUT_TEST` 置 1 |
| 其余 `FlagsWddm2` 位 | 0 |

- 带 `F_HISTORY_BUFFER`（0x40）的分配是历史缓冲，上报表是上面几行的例外：`FlagsWddm2` 只报 `HistoryBuffer`（`0x00004000`）与 `CpuVisible`（`0x00000001`），值 `0x00004001`，其余位为 0（`PermanentSysMem`、`Cached`、`AccessedPhysically`、`ExplicitResidencyNotification` 也清 0）；读/写段集合只有第 1 段（`0x1`）；私有标志并入 `F_UNCACHED`，GPU 侧不缓存。与 `F_SCANOUT`、`F_SCANOUT_TEST`、`F_DISPLAYABLE`、`F_NO_CPU_VISIBLE` 同置，或建成资源分配（`Flags.Resource` = 1，`CreateShared` 也只有这一位）时拒绝，回 `STATUS_INVALID_PARAMETER` 并写原因。头布局与用户态的写法见[历史缓冲的布局与分配](../../diagnostics/perf-data/reference.md)。

## 描述出参

| 字段 | 值 |
|---|---|
| `Width`、`Height` | 标准分配取创建时记的值（= 显示模式的宽高 = 该源 VidPn 源模式的 `PrimSurfSize`，转 90°/270° 时也不对换）；共享表面取 UMD 放的值 |
| `Format` | `D3DDDIFORMAT` 数值 |
| `MultisampleMethod` | 0 个采样、0 级质量 |
| `RefreshRate` | 标准分配类型 1 回创建时记的值；共享表面按分配的宽高找当前提交模式，回它的 `VSyncFreq`；显示开关不设时回 0/0 |
| `PrivateDriverFormatAttribute` | 0 |
| `Rotation` | 回 `-1`（`0xFFFFFFFF`），表示不报 |

- 普通 UMD 分配、没有合格 `RKG_SURF_PRIV` 的分配、不认识的句柄回 `STATUS_NOT_SUPPORTED`。
- 共享表面以前恒回 0/0。系统把 `RefreshRate` 分母 0 当错误：记一条诊断事件并回 `0xC000000D`，这次模式设置失败。因此共享表面必须回非 0 的值。
- 取值按分配记录的宽高，不按句柄（句柄里没有源号）：先在源表里找提交过这个模式的源，再在该源允许连的目标模式表里找同尺寸的模式，计算出与 VidPn 报的目标模式、监视器源模式同一组 `VSyncFreq`。找不到时回 60/1。
- 标准分配类型 1 仍用创建时记的值；普通 UMD 分配仍回 `STATUS_NOT_SUPPORTED`。两个显示开关都为 0 时显示上下文为空，仍回 0/0。
- 旋转回 -1 的原因见[共享表面的描述](design.md#kmd-mem-alloc-surf-共享表面的描述)。
- 主表面（标准分配类型 1）与共享主表面每一条描述都记一行 `alloc: describe …`（宽、高、格式、刷新率、旋转与 `Flags`），普通分配前 16 条逐条、之后每 256 条一条。

## 资源级私有数据与共享表面

`RKG_SURF_PRIV` 由 UMD 放在 `DXGKARG_CREATEALLOCATION.pPrivateDriverData`，大小 56 B。

| 规则 | 不合格的原因串 |
|---|---|
| 魔数 `'TKGR'`、版本 1 | `bad magic / version` |
| `Flags`、`Reserved` 为 0 | `flags / reserved field not 0` |
| 宽高 1..16384 | `width / height 0 or above the limit` |
| 单 mip、单数组元素、单采样 | `not a single-mip, single-element, non-MSAA surface` |
| 格式在转换表内 | `DXGI format not known to the KMD` |
| 修饰符是 `RKG_SURF_MOD_LINEAR`（0）或 `RKG_SURF_MOD_AFBC`（`0x0800000000000051`） | `modifier not known to the KMD` |
| 线性：行距 `>= 宽 × 每像素字节` 且 `<= 16384 × 16` | `pitch below width x bytes-per-pixel or above the limit` |
| 线性：行距 × 高 `<=` 分配大小 | `pitch x height does not fit the allocation` |
| AFBC：格式是七种之一（87、88、28、29、91、93、24） | `DXGI format cannot be AFBC` |
| AFBC：行距 `=` `⌈宽 ÷ 16⌉ × 64` | `pitch is not Wb x 64 for AFBC` |
| AFBC：分配大小 `>=` AFBC 总长 | `allocation is shorter than the AFBC total size` |

- 认得的 DXGI 格式：B8G8R8A8、B8G8R8X8、R8G8B8A8（含 sRGB 变体）、R10G10B10A2、B5G6R5、B5G5R5A1、R8、A8、R16G16B16A16 UNORM/FLOAT、R32G32B32A32_FLOAT。其中能按 AFBC 建的只有七种：B8G8R8A8、B8G8R8X8、R8G8B8A8 及三者的 sRGB 变体、R10G10B10A2。
- 格式转换按内存布局等价，不是微软的官方对照表 `[推断]`。
- 修饰符常量在 `rk3588gpu_wddm.h`；AFBC 尺寸公式与七组算例见[设计](design.md#afbc-布局的核对与去向)。`RkgSurfValidate` 的出参含 `Layout`（0 线性、1 AFBC）。
- `Modifier` = 0 而核对不合格只不描述、创建仍成功；`Modifier` 不为 0 而核对不合格回 `STATUS_INVALID_PARAMETER` 拒建，并写原因。
- 只在 `NumAllocations == 1` 时看这份数据：`Flags.Resource` 置位时一律看；设备分配（`Flags` 全 0）只在数据以 `RKG_SURF_PRIV_MAGIC` 开头时看。

## 日志

前 16 次逐条 `I`，之后 `D`；计数按对象个数，不按进程。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `alloc %p (#%ld): created %u/%u: size … (asked …, in-size …) align … (in …) seg %u sets r/w %x e %x flags2 %x (cpuvis %u) priv flags %x bo %x excl %llx label %llx` | `I`/`D` | 一个分配建成；带请求尺寸、入参原值、段、段集合、`FlagsWddm2`、私有标志 |
| `alloc: create %u/%u rejected: %s …` | `W` | 私有数据不合格；`%s` 是 `RkgAllocParsePriv` 给出的原因串。`F_SCANOUT_TEST` 在 `vop_mmu` 未就绪时另按固定文本拒绝 |
| `scanout test alloc %p (#%ld): segment %u only, accessed physically, explicit residency …` | `I` | 测试分配放在光圈段 |
| `alloc: create %u/%u: FlagsWddm2.AccessedPhysically 1 -> 0 and ExplicitResidencyNotification %u -> 0 (primary %u, displayable %u, format %u, priv flags %x, pid %p): the vop_mmu page table is not built (vop_mmu ready %u), so the aperture segment has no table to map pages into; the allocation goes to the implicit system memory segment and cannot be scanned out; later ones are only counted` | `W` | `vop_mmu` 的页表没建，本应置 `AccessedPhysically` 的分配（主表面、格式可扫描的可显示候选）改为不置；只写第一次，之后只计数 |
| `alloc %p (#%ld): scanout primary: segment %u only, cpu visible / not cpu visible, not accessed physically …` | `I`/`D` | 主表面的段与可见性上报；3.0 档主表面可按规则不报 `CpuVisible` |
| `std alloc %p (#%ld) created: type %u %ux%u fmt %u pitch %u size %llx seg %u cpu-visible …` | `I` | 标准分配建成 |
| `surf alloc %p (#%ld) created: %ux%u dxgi fmt %u -> d3dddi fmt %u pitch %u chroma at %llx size %llx (from RKG_SURF_PRIV, resource\|device priv %u bytes) pid %p` | `I`/`D` | 共享表面带上了描述；`chroma at` 是两平面格式（NV12，d3dddi fmt 842094158 = `'NV12'`）的色度起点，单平面为 0；括号里按 `Flags.Resource` 写 `resource`（资源分配）或 `device`（带 `RKG_SURF_PRIV` 魔数的设备分配，例如 D3D12 的 Blt 呈现中转资源） |
| `alloc %p (#%ld): open %u/%u on device %p (pid %p) as %p: dxg 0x%x, flags 0x%x (create), private %u bytes, ref %ld (opened %ld)` | `I`/`D` | 一次设备侧打开；`(create)` 是 dxgkrnl 的 Create 型打开 |
| `alloc %p (#%ld): close %u/%u on device %p as %p (opened on %p): ref %ld before (closed %ld)` | `I`/`D` | 一次关闭 |
| `alloc %p (#%ld): destroy %u/%u (ref %ld before; destroyed %ld)` | `I`/`D` | 放创建引用 |
| `alloc %p (#%ld): freed in %s (size %llx, resident %ld; freed %ld of %ld created)` | `I`/`D` | 引用归零、对象释放 |
| `alloc %p: shared surface not described (#%ld): %s …` | `W`/`I` | 线性修饰符（0）没有资源级数据记 `I`，有但不合格记 `W`；前 16 次逐条，之后每 256 次一条。NV12 不合格时原因串是 `NV12 surface is not linear`、`NV12 width / height not even`、`NV12 pitch below width or above the limit`、`NV12 luma + chroma planes do not fit the allocation`；P010 等其余 YUV 格式仍是 `DXGI format not known to the KMD` |
| `alloc %p: shared surface rejected: %s (modifier %llx, dxgi fmt %u, %ux%u, pitch %u, size %llx); STATUS_INVALID_PARAMETER, later refusals are only counted` | `W` | `Modifier` 不为 0 而核对不合格，拒建 `STATUS_INVALID_PARAMETER`；每种原因第一次（原因串变化时再写一行）写出分配、修饰符、格式、行距、分配大小与 `RkgSurfValidate` 的原因串 |
| `alloc: shared surface rejected %ld times (last: %s)` | `D` | 同一原因再次被拒的累计次数，每 64 次一行；`%s` 是本次的原因串 |
| `alloc: open … dxg handle 0x%x -> %p (acquire, release %p) is not ours` | `W` | 取的句柄不是本驱动分配 |
| `alloc: destroy … unknown handle %p (ignored)` | `W` | 不认识的销毁句柄 |
| `alloc %p (#%ld): destroyed twice (ignored)` | `W` | 同一句柄重复销毁 |
| `alloc %p (#%ld): destroy not counted to a process: … (owner %p, owner pid %p, current pid %p; skipped %ld)` | `W` | 归属进程已销毁或建时没记到 |
| `alloc %p: WDDM %s: scanout primary (priv flags %x, segment set %x) reported without CpuVisible: …` | `I` | 3.0 起主表面不报 `CpuVisible`，只记第一次 |
| `alloc %p (#%ld): notify_residency resident %u pa %llx seg %u (#%ld)` | `I`/`D` | 驻留通知的簿记结果 |
| `alloc: notify_residency #%ld: handle %p is not ours …` | `W`/`D` | 外来句柄的驻留通知 |
| `ddi: DescribeAllocation #%ld … -> 0x%08x (%s): %ux%u fmt %u refresh %u/%u` | `I`/`W` | 成功行 `%s` 是 `standard` 或 `shared surface`；失败行 `%s` 可能是 `plain UMD allocation` 或 `handle not ours` |
| `alloc: describe #%ld %p (%s%s) flags 0x%x: %ux%u fmt %u refresh %u/%u rotation %ld` | `I` | 返回值逐项一次记全，`rotation` 是回给系统的 `D3DDDI_ROTATION`（-1 = 不报）；第二个 `%s` 在主表面与共享主表面上写 ` main` |
| `ddi: <DDI 名> -> 0x%08x` | `W` | 任一分配 DDI 返回失败；Describe 除外，它有自己的成功/失败行 |

## 计数器

0xE01 的 `alloc` 块（48 B）给出下列累计值，键名与停止日志的 `alloc counts` 行相同。

| 键 | 含义 |
|---|---|
| `created` | 建成的 `RKG_ALLOC` 个数 |
| `destroyed` | 收到 Destroy 并放创建引用的个数 |
| `freed` | 引用归零、真正释放的个数 |
| `opened` | 建成的设备侧引用个数 |
| `closed` | 放掉的设备侧引用个数 |
| `rejected` | 分配级私有数据不合格、`Modifier` 不为 0 的共享表面描述不合格，或 `F_SCANOUT_TEST` 在 `vop_mmu` 未就绪时被拒的分配个数 |
| `bad_handle` | Destroy/Open/Close 遇到不认识的句柄 |
| `resident_on`、`resident_off` | 本驱动分配的驻留通知次数 |
| `residency_foreign` | 外来句柄的驻留通知次数 |

同一组计数另按进程记在 `RKG_PROCESS` 里，供设备查询按进程显示。

## 开关

- 本模块没有自己的注册表开关。`GpuDisplay` 由显示输出模块读入并缓存，本模块只读结果。
