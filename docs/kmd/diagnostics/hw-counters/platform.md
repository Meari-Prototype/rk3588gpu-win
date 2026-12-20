# Mali 硬件性能计数器的平台事实

本文件写 CSF 固件全局接口里的性能计数器字段与握手、一个样本的布局、本板 G610 的块数，以及计数器名的来源。驱动怎样使用这些事实见 [design.md](design.md)。

- 文档号：`KMD-DIAG-HWC`。

## 依据所用的第三方源码

依据标注里的两份源码不在本仓库，来源与版本见下表。

| 名称 | 依据里的写法 | 工作区里的目录 | 来源与版本 |
|---|---|---|---|
| Arm kbase（Valhall CSF 驱动） | `kbase/<文件>` | ext-src\rockchip-kernel-bifrost\drivers\gpu\arm\bifrost\ | `https://github.com/rockchip-linux/kernel` 分支 `develop-6.1`，只检出这个目录；提交与 `ref/rockchip-kbase/SOURCE.txt` 记的相同 |
| mesa 26.3 | `mesa 26.3.0-rc2/<文件>` | 无（不在 ext-src 里） | mesa 26.3.0-rc2 发布包，取法见[外部资料根](../../../external/ext-src.md)第 12 节 |

mesa 26.3 的 `src/panfrost/perf/database/` 是 Arm 硬件计数器库 libGPUCounters 的计数器数据库的副本，MIT 许可 `[参考: mesa 26.3.0-rc2/src/panfrost/perf/database/README.md:1-9]`。

## 全局接口里的字段

字段偏移与上游 panthor 的结构一致，panthor 只定义字段，不使用 `[参考: linux/panthor/panthor_fw.h:194-277]`。各字段的含义取自 kbase。

| 区 | 偏移 | 字段 | 谁写 | 含义 | 依据 |
|---|---|---|---|---|---|
| 控制区 | `0x18` | `perfcnt_size` | 固件，主机只读 | `[15:0]` 是一个样本里硬件块的字节数，`[31:16]` 是固件块的字节数，单位都是 256 字节 | `[参考: kbase/csf/mali_kbase_csf_registers.h:1876-1897]` |
| input | `0x00` bit5 | `GLB_REQ.PRFCNT_ENABLE` | 主机 | level 位：置 1 打开计数器，清 0 关闭 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:621-625、:645-648]` |
| input | `0x00` bit6 | `GLB_REQ.PRFCNT_SAMPLE` | 主机 | toggle 位：翻一次请求一个样本 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:680-686]` |
| input | `0x00` bit24 | `GLB_REQ.PRFCNT_THRESHOLD` | 固件翻 ack | 事件位：环里未取走的样本到达阈值 | `[参考: kbase/csf/mali_kbase_csf.c:2864-2877]` |
| input | `0x00` bit25 | `GLB_REQ.PRFCNT_OVERFLOW` | 固件翻 ack | 事件位：环已满，样本丢失 | `[参考: kbase/csf/mali_kbase_csf.c:2879-2890]` |
| input | `0x24` | `perfcnt_as`（kbase 名 `GLB_PRFCNT_JASID`） | 主机 | 环形缓冲所在的地址空间；kbase 写 MCU 的地址空间 0 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:414、:581]` |
| input | `0x28` | `perfcnt_base`（64 位） | 主机 | 环形缓冲的 GPU 虚拟地址 | 同上 `:582-585` |
| input | `0x30` | `perfcnt_extract` | 主机 | 读取位置：主机读完样本后写入，交还环的位置 | 同上 `:716-720` |
| input | `0x40` | `perfcnt_config` | 主机 | `[7:0]` 环形缓冲的样本数，`[9:8]` 计数器组（0 是主组） | `[参考: kbase/csf/mali_kbase_csf_registers.h:1860-1874]` |
| input | `0x44` | `perfcnt_csg_select` | 主机 | 参与计数的 CSG 位图；kbase 写全部 CSG | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:598-599]` |
| input | `0x48`～`0x5C` | `perfcnt_fw/csg/csf/shader/tiler/mmu_l2_enable` | 主机 | 六类块各自的使能掩码 | 同上 `:590-596` |
| output | `0x14` | `perfcnt_status` | 固件 | 计数器状态。kbase 不读它，各位的含义未查到 | `[参考: kbase/csf/mali_kbase_csf_registers.h:259]` |
| output | `0x18` | `perfcnt_insert` | 固件 | 写入位置：固件每写完一个样本加 1 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:700-703]` |

- 位号与偏移见 kbase 的寄存器表 `[参考: kbase/csf/mali_kbase_csf_registers.h:188、:222-233、:259-260、:1363-1376、:1438-1451]`。
- `perfcnt_extract` 与 `perfcnt_insert` 都是只增不减的 32 位计数，不是环内下标。环内下标等于位置与 `样本数 - 1` 按位与，这一算法要求样本数是 2 的幂 `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:765-777]`。
- 控制区的 `perfcnt_size` 由 kbase 在固件启动后与 `group_num` 一同读取 `[参考: kbase/csf/mali_kbase_csf_firmware.c:1266]`。

## 握手

1. 打开：主机写 `perfcnt_as`、`perfcnt_base`、`perfcnt_extract = 0`、六个使能掩码、`perfcnt_csg_select`、`perfcnt_config`，置 `GLB_REQ.PRFCNT_ENABLE`，写全局门铃寄存器（doorbell 0）`[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:576-625]`。
2. 打开完成：`GLB_ACK` 的 bit5 变成与 req 相同 `[参考: kbase/csf/mali_kbase_csf.c:2851-2862]`。
3. 采样：主机把 `GLB_REQ` 的 bit6 翻成与 ack 相反，写全局门铃寄存器。`GLB_ACK` 的 bit6 变成与 req 相同时，样本在环里，`perfcnt_insert` 已计入这个样本 `[参考: kbase/csf/mali_kbase_csf.c:2840-2849]`。
4. 取样本：主机读位置 `extract`～`insert - 1` 的样本；读完把这些位置上每块的使能掩码清 0，再把 `perfcnt_extract` 写成 `insert` `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:765-806]`。
5. 事件：`THRESHOLD`、`OVERFLOW` 出现时，主机把 ack 的这一位写回 req，下一次事件才会再报告。kbase 收到 `OVERFLOW` 后关闭计数器 `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:2105-2121]`。
6. 关闭：清 `GLB_REQ.PRFCNT_ENABLE`，写全局门铃寄存器 `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:645-648]`。

另外三条规则影响读数：

- 固件每采一个样本就把硬件计数器清零，样本里的值是相对前一个样本的增量；kbase 把多个样本直接相加 `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:316]`、`[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:712-717]`。
- 主机没有请求时，固件也会写样本，例如进入保护模式之前。kbase 的看门狗每 1 s 检查一次，`perfcnt_insert` 没变时才自己请求一个样本 `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:41-45、:851-860、:1975-1979]`。
- 退出保护模式后的第一个样本里，前端块的使能掩码恰好是 1，这个样本的值没有意义 `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:642-648]`。

## 环形缓冲

| 规则 | 依据 |
|---|---|
| 样本数是 2 的幂；kbase 缺省 128 个 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:358-360]`、`[参考: kbase/mali_kbase_defs.h:141]` |
| GPU 虚拟地址 2 KiB 对齐；kbase 固定放在 `1 << 32` | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:43、:362-364]` |
| 映射进 MCU 的地址空间 0，属性为 GPU 可写、不可执行、不缓存 | 同上 `:393-399` |
| 一个样本的字节数 = `perfcnt_size` 的硬件部分 + 固件部分 | 同上 `:306` |

## 样本布局

一个样本由若干个块组成，块的顺序是：

1. 固件块：只在 `perfcnt_size` 的固件部分不为 0 时有，1 个或 `1 + group_num` 个。
2. 前端块 1 个。
3. tiler 块 1 个。
4. L2 与 MMU 块，每个 L2 切片 1 个。
5. 着色器核心块，个数是 `shader_present` 最高置位位的位号加 1。不存在的核也占一块，内容不写。

依据：`[参考: kbase/hwcnt/mali_kbase_hwcnt_gpu.c:192-256]`、`[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:442-468]`、`[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:297-304]`。

块的格式：

| 项 | 规则 | 依据 |
|---|---|---|
| 块大小 | 64 个 32 位值，共 256 字节。架构 11.x.7 起改读 `PRFCNT_FEATURES` 寄存器 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:272-292]`；mesa 对架构 10 及以下取 64 `[参考: mesa 26.3.0-rc2/src/panfrost/lib/pan_props.c:170-173]` |
| 块头 | 前 4 个值。`[0]`、`[1]` 是时间戳的低、高 32 位，`[2]` 是本块的使能掩码，`[3]` 的含义未查到 | `[参考: kbase/hwcnt/mali_kbase_hwcnt_gpu.h:36-48]`、`[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:939-940]` |
| 计数器 | 下标 4～63 | 同上 |
| 使能掩码的位 | bit n 管值 `[4n, 4n+3]`，四个值里有一个要就置位 | `[参考: kbase/hwcnt/mali_kbase_hwcnt_gpu.h:335-371]` |
| 必开的位 | kbase 对每类块都至少打开 bit0（块头）与 bit1 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:411-424]` |
| 块里没有数据 | 样本里本块使能掩码的 bit1 为 0；着色器核心块为 0 表示核下电 | 同上 `:48`、`:566-575`、`:658-661` |

## 本板的取值

| 项 | 值 | 依据 |
|---|---|---|
| `GPU_ID` | `0xA8670005`，架构 10.8：块大小固定 256 字节，没有 `PRFCNT_FEATURES` | 开发板实测 |
| 接口版本 | `0x01050000` | 开发板实测 |
| `perfcnt_size` | `0x19`：硬件部分 `0x19 × 256 = 6400` 字节，固件部分 0 | 开发板实测 |
| `shader_present` | `0x50005`：核 0、2、16、18 存在，最高位号 18，着色器核心块 19 个 | 开发板实测 |
| `GPU_MEM_FEATURES` | `0x301`：L2 切片数 = `[11:8] + 1` = 4 | 开发板实测；换算 `[参考: mesa 26.3.0-rc2/src/panfrost/lib/pan_props.c:14-18]` |
| `group_num` | 8 | 开发板实测 |

按上节的布局，本板一个样本是 1 + 1 + 4 + 19 = 25 块，25 × 256 = 6400 字节，与 `perfcnt_size` 的硬件部分相等。没有固件块。块数相等说明本板的样本布局与 kbase 的布局一致 `[推断]`。

## 计数器名与下标

- 本仓库的 mesa 26.0.8 把 G610 的计数器表记作 `TVIx`，`src/panfrost/perf/` 里没有这一份，G610 没有计数器名 `[参考: mesa/src/mesa-26.0.8/src/panfrost/model/pan_model.c:88]`。
- mesa 26.3 把 G610（`PAN_PROD_ID(10, 8, 7)`）的计数器表记作 `G710` `[参考: mesa 26.3.0-rc2/src/panfrost/model/pan_model.c:95]`。
- Arm 的计数器数据库有 `Mali-G710.xml`，没有 `Mali-G610.xml` `[参考: mesa 26.3.0-rc2/src/panfrost/perf/meson.build:5-23]`。
- 因此本模块按 Mali-G710 的硬件布局解释 G610 的计数器下标。G610 与 G710 同为架构 10.8，两者的下标是否逐个相同未在开发板上验证 `[推断]`。

Mali-G710 硬件布局里每类块有名字的下标个数 `[参考: mesa 26.3.0-rc2/src/panfrost/perf/database/hardwarelayout/Mali-G710.xml]`：

| 块 | 有名字的下标 |
|---|---|
| 前端 | 35 个 |
| tiler | 23 个 |
| L2 与 MMU | 45 个 |
| 着色器核心 | 57 个 |

判断"可用"时看的几个计数器，含义取自同名计数器在 G78 表里的说明：

| 块 | 下标 | 名字 | 含义 | 依据 |
|---|---|---|---|---|
| 前端 | 4 | `GPU_ACTIVE` | GPU 有任意工作在排队的周期数 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/perf/G78.xml:8]` |
| tiler | 4 | `TILER_ACTIVE` | tiler 有工作在排队的周期数 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/perf/G78.xml:33]` |
| 着色器核心 | 4 | `FRAG_ACTIVE` | 核在处理片元工作的周期数 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/perf/G78.xml:100]` |
| 着色器核心 | 22 | `COMPUTE_ACTIVE` | 核在处理非片元工作（计算、顶点）的周期数 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/perf/G78.xml:117]` |
| 着色器核心 | 53 | `SHADER_CORE_ACTIVE` | 核在处理任意工作的周期数 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/perf/G78.xml:148]` |

G78 表里 `GPU_ACTIVE` 的下标是 6，G710 表里是 4；本模块的下标一律按 G710 表，G78 表只用来取含义。

## 术语

| 术语 | 定义 |
|---|---|
| 样本 | 固件一次写进环形缓冲的全部块，字节数等于 `perfcnt_size` 解出的大小 |
| 块 | 样本里一个硬件单元的 64 个 32 位值：4 个块头加 60 个计数器 |
| 环形缓冲 | 主机分配、映射进 AS0 的一段内存，能放 2 的幂个样本 |
| 读取位置、写入位置 | `perfcnt_extract`、`perfcnt_insert`：只增不减的 32 位样本计数 |
| 全局门铃寄存器（doorbell 0） | 写入后，固件处理全局接口的请求 |
