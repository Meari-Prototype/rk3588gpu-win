# 色彩变换矩阵的设计

本文件写怎样把系统送来的 3×4 色彩变换合成进 VOP2 的 3D 查找表与 1D Gamma 查找表。系统的规则、矩阵的运算顺序与硬件事实见 [platform.md](platform.md)。

## 能否实现 3×4 语义

VOP2 的 3D 查找表能实现 3×4 矩阵变换的语义。3×4 变换是去 Gamma 之后的线性矩阵运算，线性函数是三维查找表可精确表达的特例：在网格点上求值后，三线性插值对线性函数在整个立方体内都等于函数本身。去 Gamma 的非线性部分由 1D Gamma 表承担，两张表可同开且寄存器独立。因此矩阵不必放在 3D 表之后的另一级，3D 表自身即可承载矩阵，1D 表提供它之前的线性输入。误差来自 1D 表降采样、表项量化与定点舍入，属于精度范围，不是语义无法实现。

## 合成方法

### 输入

- 类型 4 的数据缓冲 49 204 字节，字段的字节布局与值域见 [platform.md](platform.md)。
- 核对类型、数据指针与 `DataSize` 之后才换算。`DataSize` 不是 49 204 时拒绝，输出缓冲一个字节都不写。
- 矩阵元素、`ScalarMultiplier` 与 `LookupTable1D` 的分量都是 `float`。矩阵元素与 `ScalarMultiplier` 解成有符号 S15.16 定点：SDK 与文档没有限定它们的值域，色域转换矩阵含负系数与大于 1 的系数；NaN、无穷与绝对值不小于 32 768 的值拒绝。`LookupTable1D` 的分量是 [0, 1] 的查找表值，NaN、无穷与超出 [0, 1] 的值拒绝。拒绝时核对与换算返回原因码与第一个坏元素在数据里的 32 位字号，输出缓冲一个字节都不写；判据只在 `driver/dispout_ctm_calc.c` 一处，日志按回出的字号写出元素位置与原值。

### 3D 表

3D 表承载 `ColorMatrix3x4` 与 `ScalarMultiplier`。网格边长 N 取 9 或 17，网格点按线性输入值均匀划分，第 i 级的值取 i / (N − 1)。对每个网格点 (r, g, b) 求：

```
out_c = S × (M[c][0] × r + M[c][1] × g + M[c][2] × b + M[c][3])   c = 0, 1, 2
```

其中 M 是 `ColorMatrix3x4`，S 是 `ScalarMultiplier`。结果夹到 [0, 1]，量化成每通道 12 位，按 [platform.md](platform.md) 的打包格式写进 DMA 缓冲。项索引按 R 变化最快、B 最慢排列。

矩阵是线性函数，网格点上的取值经三线性插值后与直接求值一致，因此这一步不引入插值误差。

### 1D 表

1D Gamma 表承载 `LookupTable1D`。把 4096 项均匀重采样成 1024 项，每项的三个分量分别转成 10 位表项，格式与 `RkgDispCalcGammaRampToLut`（`driver/dispout_calc.c`）的输出一致。第 i 项取 4096 项里的第 i × 4095 / 1023 项。1D 表负责去 Gamma，把编码的输入值转成线性值，供 3D 表在其上作矩阵运算。

### 定点

内核不做浮点运算。`float` 按 IEEE 754 位型解成定点，1.0 等于 65536：矩阵元素与 `ScalarMultiplier` 用 `RkgDispCtmFloatS16`（有符号 S15.16），1D 表分量用 `RkgDispCtmFloatUnit`（[0, 1] 的无符号 Q16），都在 `driver/dispout_ctm_calc.c`。网格点求值在整数域有符号进行：各系数乘输入之和是 Q32，乘 `ScalarMultiplier` 时按高低 32 位分两段相乘，结果不溢出 64 位，最后夹到 [0, 1]。与 `RkgDispRampFloatToQ16`（`driver/dispout_calc.c`）的区别是 NaN、无穷与越界的值拒绝，不夹到边界。

### 恒等判定

`ColorMatrix3x4` 为单位矩阵、`ScalarMultiplier` 为 1.0 且 `LookupTable1D` 为线性斜坡时，两张表都可关闭，行为与没有色彩变换时逐项相同。恒等 1D 表用 `RkgDispCalcGammaRampIsIdentity`（`driver/dispout_calc.c`）核对。

## 纯函数

纯函数在 `driver/dispout_ctm_calc.c`，原型与类型在 `driver/dispout_ctm.h`。两个文件不包含 `ntddk.h` 与 `rk3588gpu.h`，可在电脑上编译（主机单测见 [testing.md](testing.md)）。内核不做浮点运算：`float` 只读 IEEE 754 位型，换算与求值都在整数域。

| 函数 | 输入 | 输出 |
|---|---|---|
| `RkgDispCtmCheck` | 类型、`DataSize`、数据指针 | 结果码，顺序为类型 → 数据指针 → `DataSize` |
| `RkgDispCtmDecodeMatrix` | 类型 4 的数据缓冲 | 12 个矩阵元素与 `ScalarMultiplier` 的 Q16 值 |
| `RkgDispCtmGrid` | 端口号 | 网格边长：第一个口 17、第二个口 9 |
| `RkgDispCtmWords` | 网格边长 | 3D 表缓冲的 32 位字数：9 为 1 460、17 为 9 828 |
| `RkgDispCtmBuild3D` | Q16 矩阵、网格边长 | 整张 3D 表 |
| `RkgDispCtmBuild1D` | 类型 4 的数据缓冲 | 1024 项 10 位表，格式同 `RkgDispCalcGammaRampToLut` |
| `RkgDispCtmIsIdentity` | Q16 矩阵、1024 项表 | 1 = 两张表都可以关闭 |
| `RkgDispCtmSnapCtrl` | 3D 表控制寄存器的值 | 清掉两位使能后的值：快照写回与执行层关表都用它 |
| `RkgDispCtmCtrlInstall` | 3D 表控制寄存器的值 | 装表那一笔：置两位使能，其它位保留 |
| `RkgDispCtmCtrlIdle` | 3D 表控制寄存器的值 | 提交生效之后：只清 `cubic_lut_update_en` |
| `RkgDispCtmCtrlCheck` | 写前值、读回值 | 1 = 使能位在、位 0、位 2、位 8 以外的位与写前相同 |
| `RkgDispCtmPortAction` | 口是否在出帧、是否关表请求、表是否开着 | 写寄存器、只记待装或不动 |
| `RkgDispCtmResultClass` | 执行层结果码 | 按目标入口的归类：成功、不支持或失败 |

结果码 0～6 与 `RKG_DISP_RAMP_*` 同值，另加 7（值越界）。类型 0、1 返回缺省斜坡，类型 5 返回不支持，类型 2、3 与其它值返回"不是矩阵"。`RkgDispCtmReason` 给出英文名，供日志与单测共用。

### 3D 表

网格点的值取 i / (N − 1)，N 为 9 或 17。两者都能整除 65 536，网格点的 Q16 值没有舍入误差。每个网格点按 `out_c = S × (M[c][0] × r + M[c][1] × g + M[c][2] × b + M[c][3])` 求值，其中 r、g、b、M、S 都是 Q16。结果先夹到 [0, 1]，再量化成 12 位：`(Q16 × 4095 + 32768) / 65536`。项索引 = b × N² + g × N + r，R 变化最快。

打包按 [platform.md](platform.md) 的厂商格式：两个表项占 16 字节，前三个 32 位字放两项的 12 位分量，第 4 个字写 0；项数为奇数时最后一项单独占 16 字节，第一个字放完整的 R、G 与 B 的低 8 位，第二个字放 B 的高 4 位。9³ 与 17³ 都是奇数，最后一项都走单独打包。

### 1D 表

第 i 项取源表的第 i × 4095 / 1023 项，除法取整数商。两端正好取到第 0 项与第 4095 项，因此恒等斜坡降采样后仍是恒等表。三个分量各按 `(Q16 × 1023 + 32768) / 65536` 量化成 10 位，再用 `RkgDispCalcGammaPack` 打包，与现有 Gamma 表的表项逐位相同。

只核对被取到的 1024 项：未被取到的源项不参与输出，其中的 NaN 或越界值不影响结果。

### 快照写回

第一个口的快照写回要带 3D 表控制寄存器一项，写回时 3D 表一定关闭。寄存器在 VP 块内的偏移是 +0x10，`cubic_lut_en` 是位 0，`cubic_lut_update_en` 是位 2；清这两位、保留其它位的纯函数只有一个：`driver/dispout_ctm_calc.c` 的 `RkgDispCtmSnapCtrl`（主机单测 `hosttest_ctm`）。这一项只在开关 `ColorTransform` 为 1 时计入项表（`RkgDispCalcSnapCtmSet`），开关为 0 时项数与内容与没有这一项时逐项相同。取快照之后 `RkgDispCtmSnapForceOff` 把保存值按 `RkgDispCtmSnapCtrl` 清掉两位使能，因此整组写回写进去的一定是关闭值。板上实测 VP2 的 `DSP_CTRL` 读回 `0x0000000F`，这一项不在本模块的写回项里，值不变。

## 执行层

执行层在 `driver/dispout_ctm.c`，状态结构 `RKG_DISP_CTM` 在 `driver/dispout_ctm.h`，`RKG_DISP` 只加一个 `Ctm` 成员。开关 `ColorTransform`（缺省 1）由注册表写 0 时全部入口直接返回：不分配缓冲，也不读写任何 3D 表寄存器，能力位不报，快照项表与日志与没有本模块时逐项相同。

### 缓冲

每个口一块 3D 表缓冲，显示上下文建立时（`RkgDispCreate` 映射 VOP2 之后、`RkgDispStart` 取快照之前）分配，停止与销毁时（`RkgDispDestroy`）释放。

| 口 | 网格 | 项数 | 缓冲长度 | 物理地址要求 |
|---|---|---|---|---|
| 第一个口（VP2） | 17×17×17 | 4 913 | 39 312 字节 | 连续、4 GiB 以下、4 KiB 对齐 |
| 第二个口（VP1） | 9×9×9 | 729 | 5 840 字节 | 同上 |

分配用 `MmAllocateContiguousNodeMemory`，先试 `PAGE_READWRITE | PAGE_NOCACHE`（DMA 读的缓冲不用写合并，且 `KeMemoryBarrier` 在 ARM64 上不刷新写合并缓冲），失败再试 `PAGE_WRITECOMBINE`；取到的物理地址不是 4 KiB 对齐或越过 4 GiB 时释放并记为失败。清零用 `CsfNcZero`，不用 `memset`。分配失败只让这个口的 CTM 不可用（`Available` = 0），写原因（端口、字节数、返回的地址与契约），能力位由 `RkgDispCtmAvailable` 报 0。

`3d_lut_mst` 写缓冲的扫描地址（报告第 4.2 节）：`vop_mmu` 没就绪时写缓冲的物理地址；就绪后是自管的 IOVA，第一个口 `0x00410000`、第二个口 `0x00420000`，每口 13 页（`0xD000` 字节），整个 3D 表区间是 `0x0041_0000`～`0x0042_CFFF`，缓冲的页在每次装表时映射进 VOP 的页表（`RkgVopMmuSelfMap`，同一组页重写表项、幂等，表重建之后照样对上）。映射失败时这一次装表一笔寄存器都不写，矩阵留作待装，结果码 `RKG_DISP_CTM_NO_MAPPING`，日志写出端口、物理地址与字节数。销毁显示上下文释放缓冲之前把这一段改指驱动哑页（`RkgVopMmuSelfUnmap`，在 `RkgDispCtmDestroy` 里、由 `RkgDispDestroy` 调用），之后 VOP2 扫到这段地址读到的是清零页。

### 装表

装表与关表都是 PASSIVE，调用方持 `Disp->Lock`。"口能不能写"的判定和 Gamma 表共用 `driver/dispout_color.c` 的 `RkgDispColorPortState`。VOP2 寄存器的读写经 `driver/dispout_vop2.c` 的访问层：写用 `RkgDispVop2WriteReg`，读改写的底值用 `RkgDispVop2ReadCached`，提交之后的读回核对用 `RkgDispVop2ReadReg`。

先判口的状态（`RkgDispCtmPortAction`）：口不在出帧——VP 待机（`DSP_CTRL` bit31，不取影子寄存器），或显示器电源关着而 VP 不在待机（没有像素时钟，`CFG_DONE` 不会自清）——时一个寄存器与缓冲都不写，只把矩阵留作待装（`Pending` = 1），返回 `RKG_DISP_CTM_STANDBY`，按目标的入口按成功处理。唤醒后的重装按缓存写表。

口在出帧时按厂商 `vop2_crtc_atomic_cubic_lut_set` 的写序装表，表开着也不先关 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5044-5103]：

1. `RkgDispCtmBuild3D` 把整张表写进缓冲。
2. `KeMemoryBarrier`：缓冲写完对 DMA 可见。
3. 写全局 `SYS_AXI_LUT_CTRL` 的 `lut_dma_rid` 与 `lut_dma_en`。第一个口（VP2）的请求号是 `0xC`，第二个口（VP1）是 `0xD`。
4. 写本口 `3d_lut_mst` = 缓冲的扫描地址：未就绪时是物理地址，`vop_mmu` 就绪后是本口的自管 IOVA（`0x00410000` / `0x00420000`，页表在这个口第一次装表时映射好）。
5. 读改写本口 `3d_lut_ctrl`，置 `cubic_lut_en` 与 `cubic_lut_update_en`，保留其它位（`RkgDispCtmCtrlInstall`）。
6. 第 3～5 步的三笔连同本口 `CFG_DONE` 经 `RkgDispVop2CommitSync` 在中断同步里一笔写出，再按 100 ms 预算、5 ms 一步轮询提交位自清。调用方有不在 WDK 第二级同步里的入口（热插拔线程、显示器上电、恢复、Escape），这样另一个处理器上的翻页写到一半的窗口表不会被这一笔 `CFG_DONE` 提交。
7. 读回 `3d_lut_ctrl`（`RkgDispCtmCtrlCheck`）：两位使能都必须在，位 0、位 2、位 8 以外的位必须与写前一致。更新位不自清，因此它必须还在（依据见 [platform.md](platform.md) 的“`cubic_lut_update_en` 由软件置位与清位”）；位 2 没读回说明这一笔没落进影子寄存器，按没装上处理。位 8 在装表生效后由硬件置起（开发板实测写 `0x215`、读回 `0x315`），不参与比较，比较掩码是 `driver/dispout_ctm_calc.c` 的 `RKG_DISP_CTM_3D_LUT_CMP_MASK`，位 8 的依据见 [platform.md](platform.md)。不合格时原因行写出是使能位 0 没读回、更新位 2 没读回，还是其它位变了。
8. 清更新位、保留使能位（`RkgDispCtmCtrlIdle`），底值取第 5 步的写入值而不是读回值，读回里硬件置起的位 8 不写回；不另写 `CFG_DONE`：这一笔随本口下一次提交生效。硬件不自清这一位，清的是本驱动；这一笔落下之后寄存器里是 `0x211` 这类值，生效值（影子）到本口下一次提交才换成更新位为 0 的那一份。厂商同样在之后没有颜色变化的提交里清这一位 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16606-16618]。

全程只有一次提交与一次轮询。表开着时直接改写缓冲，插值器不会读到写了一半的表：3D 表的插值在 VOP 内部的 LUT 存储器上做，系统内存里的缓冲只是这张表的装载源——`3d_lut_ctrl` 的位 3 选装载方式（0 = 由 AXI 从内存取，1 = 由 AHB 逐项写进 LUT）、位 2 是装载请求 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13135-13170]，`3dlut_mst` 是“3D_LUT memory start address”（装载源地址）[参考: 同文件:13210-13217]；手册按网格给出的存储器面积每一档都乘 2（17×17×17 的 `0.1742*2`），与 Gamma 表用乒乓双表避开“单口存储器换表要关表”是同一手法 [参考: §7.4.7.4，同文件:1868-1876]。因此装载只发生在本口带 `cubic_lut_update_en` 的那一次提交，而第 1 步的缓冲在那之前已经写完并经内存屏障；清更新位（第 8 步）把装载窗口收到这一次提交。厂商同样在表开着时原地改写缓冲，而且它的更新位在两次颜色变化之间一直挂着 1 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5078-5102、:16606-16618]：若硬件按电平每帧重取，厂商自己的每次换表都会读到半张表，与它能用矛盾。开发板的复核判据见 [testing.md](testing.md)；万一测出半张表，补法是把缓冲分成两块交替，但第一个口一张表已占自管 IOVA 的 10 页（39 312 字节，每口只有 13 页），两块放不下，要先放宽这段地址（`driver/dispout_calc.h` 与 VOP 页表，属另一路改动）。

失败时写原因（端口、控制寄存器的写前值、写入值与读回值、轮询次数与耗时），矩阵留作待装，下一次点亮或换模式再试：

- 提交位没有自清：影子寄存器里的新值还挂着，口恢复出帧后按这一笔生效，因此记为表开着、不另写关表。
- 读回不合格：清两位使能、提交并读回，记为表关着。

### 关表与重装

关表清 `cubic_lut_en` 与 `cubic_lut_update_en`，连同本口 `CFG_DONE` 经中断同步写出，再读回；表本来就没开时一笔不写。口不在出帧时一笔不写：表开着（按软件记录判，待机的口读回不可信）时记一个关表请求，唤醒后的重装把表关掉。建显示上下文时同样只清出帧的口；不在出帧的口的控制寄存器带使能位时记关表请求。

重装挂在 `RkgDispColorEvent` 已有的端口点亮、换模式（含失败后的写回与 10 秒重写回）与显示器电源恢复事件上：这些事件之后硬件可能已经丢了表，按缓存的矩阵重写一遍。停止设备与交回固件之前由同一个事件层的 `STOP` 关表。显示器电源恢复的末尾按本次唤醒 3D 表有没有写过（`InstallCount` 与 `ReinstallCount` 之和有没有变）决定补不补一次重装，与 Gamma 表分开判，一次唤醒不把同一张表写两遍。

只记待装的请求由 `RkgDispCtmStore` 处理：不写寄存器与缓冲；表开着时使能位留在寄存器里。唤醒后的重装按缓存写表，缓存的是关表请求时把表关掉。显示器电源恢复的步骤进行中 `PortPowerOff` 仍是 1，其中的重装也只记待装，由恢复末尾的补装写进去。每个口只写第一行日志 `disp.ctm: … stored, no register written: <口的状态> …`，之后只加 `StoreCount`。

同一内容的重装只写第一行日志，之后只计数：装表入口在矩阵与缓存相同、表开着且没有待装请求时不写寄存器，只加 `SameCount`；事件重装必须重写（硬件可能已经丢了表），但内容相同时只加 `ReinstallCount`、只写第一行。

### 日志

装表成功写一行：端口、VP、网格、矩阵前两行的 8 个 Q16 值、装表前表开没开、控制寄存器的写前值/写入值/读回值/清更新位之后的值、轮询的次数与耗时。失败写 `W` 行，写明端口、步骤、控制寄存器的取值与轮询结果。同一（端口，结果码）只写第一次，之后只加计数。

## 接入

开关 `ColorTransform`（`REG_DWORD`，显示上下文建立时读一次，缺省 1，缺省值常量 `RKG_DISP_DEF_COLOR_TRANSFORM` 在 `driver/dispout_regs.h`）决定本模块是否接入系统接口。没写时取 1，写非 0 值按 1 处理，按下面的规则接入；写 0 时能力位、类型判据与写清单与没有本模块时逐项相同。

`RkgDispCreate` 读到开关后写一行启动日志，开与关都写，括注是取值的来源（`default` 或 `registry`）：

- 为 1：`disp: ColorTransform 1 (default): a 3D LUT buffer is allocated per reported port, the 3x4 matrix capability is reported, and the table is reinstalled after light-up, mode set and display power restore`。
- 为 0：`disp: ColorTransform 0 (registry): no 3D LUT buffer, the 3x4 matrix capability is not reported`。

显示开关 `GpuDisplay` 为 0 时这一行不写：这时开关不读注册表，`RkgDispCtmCreate` 不分配缓冲，系统也不调显示接口。

### 能力位

`DXGK_DRIVERCAPS` 的 `GammaRampCaps` 与 `ColorTransformCaps` 是同一个联合。显示开着、Gamma 窗口已映射、开关 `GammaLut` 不为 0 时先置 `Gamma_Rgb256x3x16` 与 `Gamma_Dxgi1`（`0x3`）；`ColorTransform` 为 1 且至少一个口有 3D 表缓冲时再加 `Transform_3x4Matrix`（`0x4`）。`Transform_3x4Matrix_WideColor`（`0x8`）与 `Transform_3x4Matrix_HighColor`（`0x10`）不报：VOP2 不能扫描广色域与高色深主表面，报这两位会让系统换主表面格式。系统看到 `0x4` 后把类型 4 当作目标的最高能力矩阵类型，见 [platform.md](platform.md) 的“系统改送类型 4 的条件”。

### 类型 4

`RkgDispCalcGammaRampCheck`、`RkgDispCalcTgtGammaPlan`、`RkgDispTargetGamma` 与 VidPn 路径的 `RkgDispCalcPathFieldCheck` 在开关为 1 时接受类型 4。`RkgDispTargetGamma` 按以下顺序处置：

1. 核对类型、数据指针与 `DataSize`（49 204 字节）。开关为 0 时类型 4 仍按“本批不支持”拒绝，日志与起点逐项相同。
2. 用 `RkgDispCtmDecodeMatrix` 解矩阵、`RkgDispCtmBuild1D` 把 1D 表降到 1024 项。矩阵与缩放的 NaN、无穷或超出 S15.16 的值、1D 表的 NaN、无穷或超出 [0, 1] 的值拒绝，返回 `STATUS_INVALID_PARAMETER`，`TgtGamma`、`GammaCur` 与寄存器都不写；日志写第一个坏元素的位置与原值（同一原因只写第一次）。
3. 用 `RkgDispCtmIsIdentity` 判恒等。恒等时两张表都关，画面与没有色彩变换时相同。
4. 按目标处置：目标已连接、口不在待机、Gamma 窗口可用时先装 1D 表，再调 `RkgDispCtmInstall` 装 3D 表；目标未连接、口在待机或窗口不可用时 1D 表只存不装，3D 表仍按本口尝试（待机时由 CTM 执行层留作待装）。
5. 3D 表不可用的口（开关为 1 但缓冲没分配或端口不在 `PortMask`）返回 `STATUS_NOT_SUPPORTED`，日志写目标号、端口号、`ColorTransform`、`Available` 与 `Allocated`。提交超时、读回不一致与值越界返回 `STATUS_UNSUCCESSFUL` 或 `STATUS_INVALID_PARAMETER`。

类型 2、3 与类型 4 交替送来时按系统口径处置：类型 4 是 dxgkrnl 内部的规范矩阵表示，带矩阵与 1D 表；类型 2、3 只是 1D 斜坡，不带矩阵。因此收到类型 0、1、2、3 时把本口的 3D 表关掉，收到类型 4 时按上面的步骤重装两张表。开关为 0 时不做这一步，行为与起点逐项相同。

### 诊断 Escape

`DISP_CTM`（`0xE09`，管理级 + Level 2）是第一个口没有用户态矩阵入口时的测试入口。开关 `ColorTransform` 为 0 时返回 `STATUS_NOT_SUPPORTED` 并写原因；目标号只收 0、1，预设号只收 0、1、2、3。驱动按预设造一份类型 4 结构，经与类型 4 同一个 `RkgDispTargetGamma` 入口装表（预设 0、1、2 的 1D 表恒等，预设 3 的 1D 表每通道不同）：

| 预设 | 矩阵与 1D 表 | 期望主色（预设 0～2 输入 `0x203040`，预设 3 输入青色 `0x00FFFF`） |
|---|---|---|
| 0 | 单位矩阵，两张表关闭 | `20 30 40` |
| 1 | R←G、G←B、B←R，1D 表恒等 | `30 40 20` |
| 2 | 三行对角元 0.5，1D 表恒等 | `10 18 20` |
| 3 | R←G、G←B、B←R，1D 表 R、G 恒等、B 恒为 0 | 1D 表在前大红 `FF 00 00`；3D 表在前明黄 `FF FF 00` |

预设 3 是[3D 表与 1D 表的先后](#3D%20表与%201D%20表的先后)的判据预设：通道轮换矩阵与每通道不同的 1D 表不可交换，青色底在两种次序下一红一黄。表值只取 0 与 1，不受网格插值与 1D 表量化影响，在场的人一眼能分开，回读就能定次序。构造在 `driver/escape.c` 的 `RkgEscCtmPresetOrder`（不并进 `RkgDispCalcCtmPreset`：那个纯函数的契约与单测只认预设 0～2）。

出参写类型 4 入口的 `NTSTATUS`、端口与 VP、3D 表执行层最后一次结果码、控制寄存器读回、表是否开着，以及读回是否与预设相符。工具入口是 `kmtprobe ctm <目标> <预设>`，输出一行 `CTM ...`，含 `status`、`ctm`、`ctrl`、`table_on` 与 `readback`；预设 3 另打一行 `CTM ORDER ...`，写出两种次序各自的期望主色。判据读这三个出参：`status` 为 0（类型 4 入口受理）、`table_on` 为 1（`cubic_lut_en` 读回置起，3D 表当真了）、`readback` 为 `ok`（表状态与预设相符）；1D 表由同一个入口装，内核日志另有 `disp.color: gamma table installed …` 一行。出参布局不变（40 字节，`sizeof(rkgpu_esc_disp_ctm_out)`），加预设号不改长度。权限、入参、码表与出参布局见 [诊断 Escape 的接口与日志](../../../kmd/diagnostics/diag-escapes/reference.md) 的 0xE09 一节。

## 插值误差

| 来源 | 量级 | 说明 |
|---|---|---|
| 3D 表的矩阵部分 | 无插值误差 | 线性函数的三线性插值等于函数本身 |
| 1D 表 4096 项降为 1024 项 | 按 i × 4095 / 1023 取源项 | 去 Gamma 曲线在相邻取样点之间按线性近似 |
| 3D 表项量化 | 12 位，误差不超过 1/4096 | 每个输出分量存 12 位 |
| 1D 表项量化 | 10 位，误差不超过 1/1024 | 与现有 Gamma 表的表项位宽相同 |
| Q16 定点舍入 | 一次换算不超过 1/65536 | 浮点解成定点时截断 |

把去 Gamma 折叠进 3D 表时，非线性曲线改由三线性插值近似，误差随网格密度变化，17×17×17 的误差小于 9×9×9。

## 两个口的网格

| 口 | 视频端口 | 网格 | 项数 | 缓冲长度 |
|---|---|---|---|---|
| 第一个口 | VP2 | 17×17×17 | 4 913 | 39 312 字节 |
| 第二个口 | VP1 | 9×9×9 | 729 | 5 840 字节 |

两个口按各自的网格边长分别生成表，装表时按口取对应的缓冲与寄存器偏移。VP3 没有 3D 表，本驱动不用它。

## 3D 表与 1D 表的先后

VOP2 的参考里没有一处写明 3D 表相对 1D Gamma 表的先后，查过的四处都不给次序：

- 手册 §7.1 的功能清单按口把后处理模块列成「Color bar → BCSH → 3D_LUT → CSC → Gamma → Dither down」，像是数据通路的次序 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:42-128]。
- 手册 §7.2 框图一节却把三个模块点成「gamma, BCSH, 3D-LUT」，是枚举不是次序，与上一处相反 [参考: 同文件:358-361，TRM 第 789 页]。
- 手册 §7.4.7.5 只说 3D 表是 1D 表能力的扩展（"form a 3×3 matrix of three 1D LUTs"），不放在管线位置上 [参考: 同文件:1878-1905，第 818～819 页]。
- 厂商与主线源码都不写这一句：装 1D 表与装 3D 表是两个互不引用的函数，`gamma`、`cubic`、`before`、`after`、`pipeline` 都在 `ext-src/rockchip-kernel-vop2/` 与 `ext-src/linux-mainline-vop2/` 搜过 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4955-5103、:16606-16620]。

两种顺序都能实现 3×4 语义（[platform.md](platform.md) 的"3×4 变换的运算顺序与值域"：系统要求先查 `LookupTable1D`、再乘矩阵）：

| 顺序 | 1D 表 | 3D 表 | 代价 |
|---|---|---|---|
| 1D 表在 3D 表之前 | `LookupTable1D` 去 Gamma | 线性矩阵加 `ScalarMultiplier` | 1D 表降到 1024 项的降采样误差 |
| 3D 表在 1D 表之前 | 恒等或承担再 Gamma | 网格点上先查 `LookupTable1D` 再乘矩阵 | 去 Gamma 曲线由三线性插值近似，误差随网格密度变化 |

现实现按第一种顺序生成表，板上读数确认硬件也是这个次序（1D 表在 3D 表之前），定稿：第一个口（VP2）装新预设 3 后整屏由青变大红（包 `30.26.1213.251`，目读）；第二个口（VP1）用旧预设 3（1D 表 x、x²、x³，纯色 `0x203040`）经 Linkr 截帧，主色 `8 4 31`，对上 1D 在前的 `09 04 20`（包 `30.26.1213.151`）。选第一种顺序的理由：系统的类型 4 语义要求先查 `LookupTable1D`、再乘矩阵（[platform.md](platform.md) 的"3×4 变换的运算顺序与值域"），第一种顺序直接对上这个语义，第二种要把去 Gamma 折进网格点、由三线性插值近似那条曲线，误差随网格密度变化；定性之前不动实现。审定顺序不需要采集器，看画面回读即可：装一组"通道轮换矩阵 + 每通道不同的 1D 表"，两种顺序给出的颜色完全不同——青色 `0x00FFFF` 在第一种顺序下是大红 `FF 00 00`，在第二种顺序下是明黄 `FF FF 00`（推导与判法见 [testing.md](testing.md) 的"3D 表与 1D 表的先后"）。1D 表必须每通道不同：通道无关的单调曲线与通道轮换矩阵可交换，两种顺序在画面上一样，判不出来。实测为第二种时，把去 Gamma 折进 3D 表的网格点求值、1D 表改填恒等表，改动只在 `driver/dispout_ctm_calc.c` 的两个建表函数与 `driver/dispout_ctm.c` 的调用点。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用 3D 表承载 3×4 矩阵 | 矩阵跨通道混合，1D 表做不到；3D 表能表达任意三输入三输出映射 | 用 1D 表逐通道缩放近似矩阵 | [platform.md](platform.md) 与 [推断] |
| `LookupTable1D` 降到 1024 项接现有 Gamma 表 | 现有 Gamma 表是 1024 项 10 位表，复用它的装表与重装路径 | 另建 4096 项 1D 表 | [Gamma 查找表的设计](../../color/gamma-lut/design.md) |
| 内核不做浮点，用 Q16 定点 | 内核浮点运算受限，换算收在纯函数里便于单测 | 在内核里用 `float` 求值 | [Gamma 斜坡接口的参考](../../color/gamma-ramp/reference.md) |
| 网格点按线性输入值均匀划分 | 线性矩阵的三线性插值无误差 | 按编码值划分网格 | [推断] |
| 恒等时关闭两张表 | 与没有色彩变换时的写清单、能力位与日志逐项相同 | 恒等时装恒等表 | 维护者决定 |
| 两口各按自己的网格生成 | VP2 是 17³、VP1 是 9³，项数与缓冲长度不同 | 两口共用同一张表 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3034-3092] |

## 板上纯色判读的期望像素值

开发板判据第 6 步在第一个口依次装三个 `kmtprobe ctm` 预设，每次之后对纯色画面 `0x203040`（R 32、G 48、B 64）截图判读主色。三个预设的 1D 表都取恒等斜坡，矩阵偏移列都为 0；恒等 1D 表不引入去 Gamma 或再 Gamma 的非线性，本文件"合成方法"一节的公式 `out_c = S × (M[c][0] × r + M[c][1] × g + M[c][2] × b + M[c][3])` 因此退化为线性矩阵直接作用在通道值上。公式里的 r、g、b 是归一化到 [0, 1] 的通道值，输出再按同一比例还原成 8 位，归一化与还原的系数相消，因此可直接在 8 位通道值上按同一形式计算 `out_c = S × (M[c][0] × R + M[c][1] × G + M[c][2] × B)`，R、G、B 为 8 位输入值，M 为 `ColorMatrix3x4`，S 为 `ScalarMultiplier`，偏移列为 0 故略去。结果按 [platform.md](platform.md) 夹到 [0, 1] 并量化成每通道 12 位；线性函数的三线性插值无误差，量化误差在判据允许的每通道差不超过 8 之内。

| 预设 | `kmtprobe` 命令 | 矩阵（行主序） | 期望主色（十六进制） | 期望主色（十进制） |
|---|---|---|---|---|
| 1 通道轮换 R←G、G←B、B←R | `kmtprobe ctm 0 1` | `ColorMatrix3x4` 取 R←G、G←B、B←R，S = 1 | `30 40 20` | 48 64 32 |
| 2 全通道 × 0.5 | `kmtprobe ctm 0 2` | 三行对角元均为 0.5，S = 1 | `10 18 20` | 16 24 32 |
| 0 恒等并关表 | `kmtprobe ctm 0 0` | 单位矩阵，两张表关闭 | `20 30 40` | 32 48 64 |

逐项代入：预设 1 的三通道为输入的 G 48、B 64、R 32；预设 2 为 32 × 0.5 = 16、48 × 0.5 = 24、64 × 0.5 = 32；预设 0 关闭两张表，输出等于输入。三行都与"合成方法"一节的公式一致。预设 0 是关表后的恒等状态，把画面还原到基线，不是变换预设。

## 约束与待核实

- 3D 表与 1D Gamma 表的先后未查明：手册的两处清单互相矛盾、厂商与主线源码不写这一句（查过的四处见“3D 表与 1D 表的先后”）。现实现按“1D 表在前”生成表；判据是把通道轮换矩阵与每通道不同的非线性 1D 表一起装上去看画面回读（`kmtprobe ctm 0 3`，两种顺序的期望颜色至少差 12 个量化级），判法见 [testing.md](testing.md)。上板核实后定稿，实测为“3D 表在前”时按上一节改成把去 Gamma 折进网格点。
- `cubic_lut_update_en` 不由硬件自清（已定）：手册只把它写成 3D 查找表的更新使能（0 = 关闭、1 = 打开），没有自清的说法[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13135-13170]；厂商装表时置 1、之后由软件在别的提交里清 0，从不轮询这一位 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5100-5102、:16606-16618]；开发板实测写 `0x215` 读回 `0x315`，位 2 仍在。装表因此按软件置位与清位，读回核对也要求位 2 仍在（`RkgDispCtmCtrlCheck`），缺它按没装上处理。
- 表开着时改写缓冲不会读到半张表（已定，依据见“装表”末段）：3D 表在 VOP 内部的 LUT 存储器上插值，系统内存里的缓冲只是装载源，装载发生在本口带更新位的那一次提交，清更新位把窗口收住；存储器面积每一档乘 2，与 Gamma 表的乒乓双表同一手法。开发板复核判据（两个预设交替装、画面不许出现第三种颜色或横向接缝）见 [testing.md](testing.md)。
- 系统下发类型 4 的完整触发链与典型矩阵值未确认，见 [platform.md](platform.md) 的"待核实"。

## 依赖

- 依赖 [颜色与 Gamma](../../color/README.md)（`DSP-CLR`）：1024 项 1D Gamma 表由 Gamma 查找表维护，本设计沿用它的装表与重装路径。
- 依赖 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)：3D 表的 DMA 缓冲、寄存器与提交按该处的地址约束与写读语义处理。
- 被 [线路格式与 HDR](../README.md) 依赖：色彩变换矩阵是自动颜色管理与广色域输出的前置能力。
