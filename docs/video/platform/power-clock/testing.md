# 电源域与时钟的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-PLAT-PWR` | 快照解码、"能否上电"与"能否访问"判定（含 `0x14C = 0x0000F3F8` 场景：只有 `0x14C` 是开发板实测读数，`Repair`、`Idle` 与 `GATE_CON(44)` 为由域状态推出的构造值）、编码核 0 能否下电（核 1 已断电才通过；核 1 的断电请求没有置、repair 位仍为 1、快照无效各拒绝一例）、拒绝原因行只记第一次与原因变化时重写的判定（`RkgVidChkLogAgain`）、GPLL 核对、目标分频、上电与下电步骤表的每一步、执行器的每个超时分支与回退 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-PLAT-DIAG` | Escape `VIDEO_PROBE` 的布局（入参 8 字节、出参 360 字节的偏移、失败阶段常量、三行快照的平铺顺序）与模式 1 只读探测的 11 个寄存器偏移与读数判定（见下） | 同上 |
| `VID-PLAT-PWR venc chain` | 编码核 0 的上电链逐笔写序（核 0 上电表 6 笔、第 5 步 3 笔、第 6 步清中断与清状态 2 笔、两组打开分页 10 笔、两组 `INT_MASK` ← 3 的 2 笔，共 23 笔）；第 6 步的表只有两笔不读回的写、没有轮询步，整条链不写 `0x014`（不请求安全清除）；`0x02C` 按开发板实测冻结在 `0x00000000` 时链照样走完；第 6 步失败只下电核 0 | 同上 |
| `VID-PLAT-PWR switch` | 开关 `VideoEnable` 的三个取值、没有这个值与非法值换算成"这一次要不要上电"（`RkgVidSwitchPlan`）：0 与没有值时不上电也不记日志、1 上电、取值 2 先写回 0 并刷新（两步都成功才上电，写回 0 失败与刷新失败各判一例）、3 与 `0xFFFFFFFF` 按 0 处理；上电链七个失败阶段各要关什么（`RkgVidUpFailPlan`）：第 1、2 步没有电源与分页要收，第 3～6 步只下电，第 7 步还要关闭两组分页 | 同上 |
| `test_kmd_vidpwr`（kshim） | PMU1、CRU、IEP2、RGA0、JPEGE 与 vdec0 窗口的寄存器模型（写使能协议、PD_VDPU/PD_RGA30/PD_RKVDEC0 上下电派生位、空闲握手、软复位、IOMMU 命令与状态位），覆盖 IEP2 探测各模式、按需上电 `OnDemandArm` 后探测放行与运行/切换/`RtpmHold` 拒绝、下电屏蔽与引用释放失败、JPEGE 上电链回退（低速段放失败与 `MMU_BROKEN` 保留引用）、`VideoJpegeCores = 0x2` 仅核 1 经公共段与低速段完整上下电、按需上电中途失败隔离，以及乱序上电序列（RGA0+IEP2 先上电得 `0x14C = 0x0000F3F8` 后 vdec0 复用段表上电、IEP2 先/vdec0 后以及 vdec0 先/IEP2 后、vdec0 先下电核对 `VdpuRefs`/`VdpuLows` 引用计数）。PMU/CRU 初值与版本读数取开发板实测；`test_vid_pwr.c` 中 `0xF3F8` 一例只有 `0x14C` 是开发板读数，其余为构造值。打开分页失败之后的补关与"CRU 复位清掉一组 IOMMU"两支只靠核对代码 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_vidpwr` |

单元测试按原样输入下列开发板读数（开发板实测），再加全开、全关两组设想值：

| 输入组 | 读数 | 期望 |
|---|---|---|
| Windows 冷启动的 PMU | `0x10C` = `0x00000000`、`0x118` = `0x00000FFF`、`0x120` = `0x00000FFF`、`0x14C` = `0x0000FFF9`、`0x180` = `0x0000FFF9`、`0x290` = `0xFFFF8001` | `PD_VCODEC` 与 `PD_RGA31` 上电（`0x290` bit15 为 1），其余视频域断电；配上 Linux 空闲时的 CRU 读数后"能否上电"通过、"能否访问"在项 1 不通过 |
| Linux 空闲时的 PMU | `0x10C` = `0x000013FF`、`0x118` = `0x00081FFF`、`0x120` = `0x00081FFF`、`0x14C` = `0x0000FFFF`、`0x180` = `0x0441FFFF`、`0x1A0` = `0`、`0x1F0` = `0xBE0000F1`、`0x1F8` = `0x41FFFF0E`、`0x290` = `0xFEDF0001` | `PD_VCODEC` 断电，"能否上电"不通过，原因写 `PD_VCODEC`（项 2，`0x14C` = `0x0000FFFF`） |
| Linux 空闲时的 CRU | `CLKSEL_CON(89)` = `0x300`、`(90)` = `0x1801`、`(91)` = `0x1`、`(98)` = `0x21`、`(99)` = `0x101`；`GATE_CON(40)` = `0x3FF`、`(44)` = `0xFFAA`、`(45)` = `0x1FFF`；`SOFTRST_CON(40)` = `0`、`(44)` = `0`；`GPLL_CON0` = `0xC6`、`GPLL_CON1` = `0x42`、`GPLL_CON2` = `0xFFFF0000`、`MODE_CON0` = `0x544` | 解码出 786、594、1000、594、750、396、198 MHz（`aclk_rkvdec0_root` = AUPLL、`aclk_vdpu_low_root` = `clk_400m_src`）；GPLL 核对通过 |
| Windows 运行中的 PMU 与 CRU | `0x10C` = `0`、`0x118` = `0x00000FFE`、`0x120` = `0x00000FFE`、`0x14C` = `0x0000FFF8`、`0x180` = `0x0000FFF8`、`0x1A0` = `0`、`0x1F0` = `0xFF0007FF`、`0x1F8` = `0x00FFF800`、`0x290` = `0xFFFF8003`；`CLKSEL_CON(89)` = `0x8100`、`(90)` = `0x1801`、`(91)` = `0x1`、`(98)` = `0x21`、`(99)` = `0x160`；`GATE_CON(40)`～`(45)`、`SOFTRST_CON(40)`～`(45)` 都是 `0`；GPLL 与 `MODE_CON0` 同上一行 | 域状态与冷启动相同（`PD_VCODEC`、`PD_RGA31` 上电）；vdec0 的十个门控都未关闭；`aclk_jpeg_decoder_root` 的源是 SPLL，频率未确认，解码为 0；"能否上电"通过、"能否访问"在项 1 不通过 |

- Windows 冷启动时只取到了 PMU 的六个寄存器；单测里 `0x1A0`、`0x1F0`、`0x1F8` 先按 Linux 空闲时的读数占位（两项判定不用它们），CRU 配 Linux 空闲时的一组。冷启动的这三个寄存器与 CRU 的读数取得之后，替换占位值。
- 拒绝原因行的判定 `RkgVidChkLogAgain`（`video_calc.h`，`video_hw.c` 写"能否上电"拒绝行前调用）另有四例：第一次拒绝写原因行；同一原因（项、寄存器组、偏移与读数都不变）第二次只计数不写行；不满足的项变化后重写一行；寄存器组变化后重写一行。各原因取自上表读数组的真实判定输出。
- 模式 1 的读数判定 `RkgVidProbeReadsOk`（[rk-iommu 的"只读探测"](../../iommu/rk-iommu/README.md#只读探测)的判据）与 11 个寄存器的窗口内偏移另有 10 例：11 个偏移逐个对照表上的物理地址（窗口基址 `0xFDC38000`）；产品号为 `0` 与 `0xFFFFFFFF`、两组 `STATUS` 为 `0xFFFFFFFF` 各判无效并回报第一个无效项（项、窗口内偏移与读数）；其余八个寄存器取 `0xFFFFFFFF` 不影响判定（复位后的期望值没有资料，不判）。开发板第 5 步取得真实读数后，回填进[验证记录](#验证记录)再定其余判据。
- 开关的单测另用开发板实测的状态码作真实输入：开机早期（会话管理器之前）`ZwFlushKey` 返回 `STATUS_REGISTRY_IO_FAILED`（`0xC000014D`，见 `driver/dispout_calc.c` 的同一段说明）。驱动按 `NT_SUCCESS` 判两步，单测按同一判据把状态码换成布尔值，核对"写回 0 成功、刷新失败"的结果是本次不上电。
- 执行器的单测用模拟寄存器（模拟器按 PMU 与 CRU 的写协议应答：写使能、repair 与 chain 位、空闲握手、内存电源镜像）：上电成功一例（板冷启动起始，内存复位不走到）、下电成功一例、内存仍上电时上电成功一例（内存复位走到）；上电 18 笔与下电 10 笔写的偏移、写值与写使能逐笔核对；上电 12 个与下电 6 个轮询点各超时一例，核对失败步号、期望值、最后读数与回退执行的写入序列；读回核对失败与三种回退范围（下电第 7 步、第 6～7 步、第 1～7 步）各一例；回退也失败记为"失效"两例。成功序列之后把模拟寄存器读回快照，"能否访问"与"能否上电"两项判定再各核对一次。

## 开发板测试

测试使用诊断探测，入口与输出见[诊断](../diagnostics/reference.md)。第 3 步起写 PMU 与 CRU，出错时整机可能停止响应，需要有人在场以便断电。

1. 安装驱动包与测试 ACPI 表，重启。
2. 在内核日志中找 `video: snapshot` 两行（PMU、CRU 各一行），记下 PMU 与 CRU 的读数。

   结果：`PD_VCODEC` 上电，`PD_VDPU`、`PD_RKVDEC0` 断电；"能否上电"为通过。

3. 确认当前没有视频单元在运行（按需上电下开机或空闲 100 ms 后所有视频组件均在 F1、单元已断电，可直接探测，不必关闭各单元开关；探测结束后单元仍断电且 F1 记账不变），运行一次仅上电下电的探测：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 video probe 0
   ```

   结果：`result 0x00000000`；上电后的快照显示两个域上电、vdec0 的九个门控打开。开机后第一次探测，下电后的快照与上电前不同：两个域回到断电，`0x10C` 的 bit6、bit8 保持为 1，`GATE_CON(40)`、`(44)`、`(45)` 由固件留下的全开变为关闭，五个选源与分频寄存器保持目标值。从第二次起，下电后的快照与上电前相同。

4. 连续运行 20 次：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 video probe 0 20
   ```

   结果：20 次全部成功，没有 `E` 行。

5. 运行一次读寄存器的探测，再连续运行 20 次：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 video probe 1
   ```

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 video probe 1 20
   ```

   结果：产品号寄存器不是 `0` 也不是 `0xFFFFFFFF`；两组 IOMMU 的 `STATUS` 不是 `0xFFFFFFFF`；20 次的读数相同。

6. 运行 GPU 冒烟测试，确认 GPU 不受影响：

   ```
   kmtsmoke-arm64.exe -LongMs 6000
   ```

   结果：通过，内核日志没有新的 `E` 行。

> 警告：第 3～5 步整机停止响应时，需要手动断电重启。探测不在启动设备时自动执行，重启后驱动不会再访问视频单元。取回日志文件，最后一行是出错前的步骤。

## 开发板测试：生命周期接线

第 1 步起在启动设备时自动为视频单元上电，写 PMU、CRU 与 vdec0 窗口；出错时整机可能停止响应，需要有人在场以便断电。开始前 `VideoEnable` 设 0（没有这个值时按缺省上电），每一步都在前一步通过之后执行。

1. 设一次性的开关，重启 GPU 设备（不重启整机）：

   ```
   reg add "HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters" /v VideoEnable /t REG_DWORD /d 2 /f
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

   结果：内核日志有 `video: switch 2 from Parameters\VideoEnable: value written back to 0 and flushed …` 与 `video: power-on chain done:` 两行，后者带产品号、两组 `STATUS` 与 `DTE_ADDR`；注册表里 `VideoEnable` 已是 0。

2. 视频在运行时探测与 GPU 的功能（按需上电下先提交视频上下文或作业让单元处于运行态，再调 `video probe 0` 才会返回忙；空闲 100 ms 断电回 F1 后探测直接可用）：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 video probe 0
   kmtsmoke-arm64.exe -LongMs 6000
   ```

   结果：有单元仍在运行或正在切换时 `result 0x80000011`（`STATUS_DEVICE_BUSY`）、`stage 0`；无单元在运行时探测直接返回 `result 0x00000000`；冒烟测试通过；两个口的桌面正常；`gpudiag state` 的 `NotOurs` 不增长。

3. 再重启一次 GPU 设备：日志先有 `video: power-off chain done:` 一行（`chains up 1, down 1`），之后没有上电行——开关已是 0，视频保持关闭；`video probe 1` 恢复可用。

4. 设 `VideoEnable` = 1，重启开发板：开机日志有 `video: switch 1 …` 与 `video: power-on chain done:`，桌面正常，第 2 步的冒烟与计数检查通过；再重启一次 GPU 设备，日志里先有下电行、后有上电行。

5. 设 `VideoEnable` = 0，重启 GPU 设备：视频关闭，`video probe 1` 可用，日志里有一行 `video: switch 0 from Parameters\VideoEnable: the video unit stays off (the default is on)`，没有链路行。删掉这个值时按缺省上电，见"开发板测试：缺省开"一节。

> 警告：任何一步整机停止响应时，需要手动断电重启。重启后驱动不会自动再为视频单元上电——第 1 步起开关先写回 0，取值 1 时改成 0（删掉这个值会按缺省再上电）。取回日志文件，最后一行是出错前的步骤。

## 开发板测试：编码核 0 的上电链

写编码核与它的两组 IOMMU，需要有人在场以便断电。开始前 `VideoEnc` 设 0（没有这个值时按缺省上电）。

1. 设一次性的开关，重启 GPU 设备：

   ```
   reg add "HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters" /v VideoEnc /t REG_DWORD /d 2 /f
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

   结果：内核日志有 `video: venc power-on chain done:` 一行（带产品号、两组 `STATUS` 与 `DTE_ADDR`），没有 `venc-soft-reset … failed` 与 `venc power-on chain failed at stage 6`；第 6 步的写前行只有 `0x028` 与 `0x02c` 两笔，没有 `0x014`；注册表里 `VideoEnc` 已是 0。

> 警告：整机停止响应时，需要手动断电重启。开关已先写回 0，重启后驱动不会再为编码核上电。

## 开发板测试：按需上电

上板判据 `VID-PLAT-PWR:on-demand`（[board-checks.psd1](board-checks.psd1)），离屏，约 4.5 分钟（270 s），不看 `HwSch`（硬件调度时视频节点仍走软件调度、照常按需上电）。

1. 删开关之前先读一次 `gpudiag video units` 与板上当前 `Parameters\VideoJpege`、`VideoJpegeCores`、`VideoRga`、`VideoRgaCores`（及持久状态键中的同名覆盖值），按驱动同样的换算规则（取值 2 按本次启动内核日志里最近一条该开关的决定行区分当次消费刷盘的开、此前已消费写回 0 或刷盘失败的关，仅在取不到本次启动日志时跳过该核；`VideoRgaCores` 未选核 0 时核 1 也按关）动态推出四颗副核（`8 VEPU121-1`、`9 VEPU121-2`、`10 VEPU121-3`、`12 RGA3-1`）的期望开关状态，核对逐核与 `gpudiag video units` 输出是否带 `switch off` 一致（`CORE-PRE-CHECK total=4 ok=… skip=… mismatch=0`）。
2. 在服务键及其各子键（参数键与持久状态键）里找 `VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoJpege`、`VideoRga`、`VideoIep`，把找到的值记进板上的还原文件 `C:\rock5t\tmp\vid-on-demand-restore.txt` 后删掉（保留 `VideoLegacy`、`VideoJpeg`、`VideoJpegeCores`、`VideoRgaCores` 等板上原值），核对这六个值一个都不剩（`VDEF left 0`）。上一次中途退出留下的还原文件不覆盖。
3. 重启 GPU 设备。内核日志要有六行 `video: switch absent from Parameters\<值名>: powering …`（`VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoJpege`、`VideoRga`、`VideoIep`）与 `vdec: nodes <N> (`（含节点 0，`<N>` 由第 4 步按板上实际开关与核掩码动态推出，缺省全开时为 12），没有 `E` 级的 `video` 行。启动设备不再上电，所以这时没有上电链完成行。
4. 读 `gpudiag video units`：`query` 行是 `<ms> ms after start, N unit(s), 0 powered, 0 ready`，`0 VDPU381` 一行是 `no conclusion yet; no conclusion yet, not powered`——单元有开关、有节点，按需上电之前不写结论；核对删开关后四颗副核的状态（`CORE-SUB-CHECK ok=4 mismatch=0`），并按板上全部影响节点数的开关与核掩码（`HwSch`、`VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoLegacy`、`VideoJpeg`、`VideoJpege`、`VideoJpegeCores`、`VideoRga`、`VideoRgaCores`、`VideoIep`；第二引擎 `VideoDec1`、`VideoEnc1` 与 `RGA3-1` 不占节点序）推出 `BOOT-NODES-EXPECT n=<N>`，核对 `restart-a:klog` 的 `vdec: nodes <N> (` 与 `gpudiag video units` 的 `table <N> video node(s)` 一致。
5. 在任何单元上电前跑 `vdecprobe.exe -d3d11caps`：核对 D3D11 解码能力在 0 个单元上电时即报出 H.264（`INFO  caps_profiles: profile[…] H.264 …`、`TEST caps_profiles … PASS` 与 `RESULT pass=… fail=0 exit=0`），内核日志没有各单元 `power-on refused` / `vdpu get refused` / `could not be powered on` / `video unit <n>: not ready:` 与 `E` 级 `video` 行。该组里的 `caps_limits` 子项会建解码器触发一次 vdec0 上电，随后等 2 s（驱动自管的空闲时限是 `RKG_VID_RTPM_IDLE_MS` = 100 ms）再读 `gpudiag video units`，核对全部回到 `0 powered`。
6. 乱序上电（确定性占位）：先在脚本进程内预热 `gpudiag.ps1`，再后台启动 `vdecprobe.exe -rga3 -load 30`（每 5 ms 提交 128×64 RGA3 拷贝持续 30 s，占住 RGA3-0、RGA3-1 与共享父域 `PD_VDPU`）；等到 `INFO load: rga3 active` 且 `gpudiag video units` 实读到 `11 RGA3-0` 为 `powered`（`OOO-RGA-HOLD powered=True`）之后立即运行 `vdecprobe.exe -h264` 与 `vdecprobe.exe -iep2`，并等占位负载自然跑满以完成末次护栏与逐字节读回核对并输出 `RESULT`（同时记录 `OOO-TIMING` 各阶段用时）。三路探针都 `RESULT pass=… fail=0 … exit=0`，内核日志命中 `video: vdec0 power-on: common segment held (refs 0x…), segment table`（`refs` 含 RGA3-0 位 `0x800`），且没有各单元 `power-on refused` / `vdpu get refused` / `could not be powered on` / `video unit <n>: not ready:` 与 `E` 级 `video` 行；随后读 `gpudiag video units`，`0 VDPU381` 有 `ready in <ms> ms` 且 `up >= 2`（`d3d11caps` 一次加乱序一次），`11 RGA3-0`、`12 RGA3-1` 与 `13 IEP2` 各自有 `ready in <ms> ms` 与 `up >= 1`。
7. 等 2 s 空闲后再读一次 `gpudiag video units`：`query` 行是 `… 0 powered, …`，`0 VDPU381`、`11 RGA3-0`、`12 RGA3-1` 与 `13 IEP2` 都回到 `not powered` 且 `down >= 1`。`VideoRtpm` 取缺省 0 时组件不报给系统，按需上电与驱动自管的空闲照常（`RkgVidRtpmModeEffective`）。
8. 按还原文件写回原值，再重启 GPU 设备。写回之前板上没有这六个值时，同样按缺省按需上电。

开关值不存在时按缺省开、显式写 0 时不打开这两条，由 `test/core` 的纯函数单测覆盖，上板不再单独验证。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-05 | 0.0.1105.158 | 通过：`video probe 0` 1 次加 20 次、`video probe 1` 1 次加 20 次全部 `result 0x00000000`，内核日志没有 `E` 行。产品号寄存器 `0x53813F05`；两组 IOMMU：`DTE_ADDR` 0、`STATUS` `0x00000018`（idle、replay-empty）、`PAGE_FAULT_ADDR` 0、`INT_STATUS` 0、`AUTO_GATING` `0x80000003`；20 次读数相同。重启 GPU 设备后再读相同。`kmtsmoke-arm64.exe -LongMs 6000` 通过，Linkr 与切换前相差 0 |
| 2026-11-17 | 30.0.1117.130 | 编码核 0 的上电链不通过：`VideoEnc` = 2 时第 6 步（当时为软复位）请求安全清除之后 `0x02C` 恒为 `0x00000000`，1000 次轮询 bit2 不置起，`venc power-on chain failed at stage 6 (0xc0000185)`，链按设计下电，系统正常。现行的第 6 步不做软复位 |
| 2026-11-18 | 30.0.1118.1901 | 编码核 1 的上电链通过：`VideoEnc1` = 2 时 `I video: venc1 power-on chain done: hwid 0x50603312, group 0 status 0x00000019 dte 0x049ac100, group 1 status 0x00000019 dte 0x049ac100`，在编码核 0 的链之后，没有失败、回退与跳过行；重启后 `VideoEnc1` 读回 `0x0`。中断与窗口取自 ACPI（`venc1 gsiv 136`、两组 IOMMU `gsiv 134`、`135`；窗口 `fdbe0000/6000`、IOMMU `fdbef000/80`）。两次停止设备都是编码核 1 先下电，没有失败行；内核日志 E 行 0 |
| 2026-11-19 | 30.0.1119.653 | VDPU121 的上电链与低速段通过。探测模式 0：上电前 `GATE_CON(44)` `0xFCAA`（低速段 bit1、5 关），上电后 `0xFC88`（bit1、5、8、9 开，`SOFTRST_CON(44)` bit8、9 为 0），下电后 `0xFF88`（bit8、9 关，低速段仍开），读完之后放用低速段，`GATE_CON(44)` 回到 `0xFFAF`；每次探测取用、放用各一行，都执行了表；三次之后 `PD_VDPU` 已断电。`VideoLegacy` = 2：上电链在 vdec0 之后、低速段取用之后完成，节点 5 个、第 4 个是 `VDPU121`；开关写回 0，下一次重启不再上电。`VideoLegacy` = 1：解码与编码探针结论与不开时逐条相同，VDPU121 两路中断计数 0；停止设备时它在编码核之后、AV1 与 vdec0 之前下电，之后放用低速段。只开 `VideoLegacy`（`VideoEnable` = 0）：公共段单独为它上电，`LegNode` 为 1；停止设备时放用低速段在公共段下电之前，`PD_VDPU` 断电。 |
| 2026-11-24 | 30.0.1124.1226 | IEP2 的上电链通过。探测模式 0：第一次上电前 `GATE_CON(45)` `0x01BF`，上电后 `0x018F`（bit4～6 开），`CLKSEL_CON(99)` `[12:7]` 为 `0x02`，`SOFTRST_CON(45)` bit4～6 为 0；下电后 `0x01FF`，三次探测之后 `PD_VDPU` 已断电。`VideoIep` = 2：`video: iep2 power-on chain done: version 0x20075708, force-reset polls 1` 在其余单元的链之后；开关写回 0，下一次重启不再上电。`VideoIep` = 1：停止设备时 IEP2 的下电链在其余单元之前完成，没有失败行。只开 `VideoIep`（`VideoEnable` = 0）：公共段与低速段都由 IEP2 的链取得（`vdpu power-on done (refs 0x2000)`、`vdpu-low get done: unit 13, refs 0x00 -> 0x2000, table up ran`）；停止设备时先放低速段、再放公共段（`vdpu power-off done`）。再开 `VideoLegacy`：VDPU121 先取两段，IEP2 取低速段时 `table not run`；停止设备时 IEP2 放用不执行表，低速段由最后一个使用者 VDPU121 放（只有一行 `table down ran`），之后 `PD_VDPU` 断电。 |
