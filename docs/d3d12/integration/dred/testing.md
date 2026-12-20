# DRED 与页错误信息的测试

本文件写自动面包屑在电脑上的自测与开发板上要核对的项。设计见 [design.md](design.md)。

## 电脑上的自测

工具是 `mesa/tests/out/x64/d3d12probe.exe`，带 `-hang -dry -warp`。`-dry` 把死循环改成 4096 次的有界循环，设备不会移除，其余各步仍然运行。

1. 构建 x64 的探针：`pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Src <mesa 工作树>`，末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`。
2. 运行：

   ```
   <工作树>\mesa\tests\out\x64\d3d12probe.exe -hang -dry -warp
   ```

3. 判：
   - `step=dred_settings` 为 `PASS`，`breadcrumbs=forced_on page_fault=forced_on`：这一进程里用 `D3D12GetDebugInterface` 取到设置接口并打开了自动面包屑。
   - `step=existing_heaps`、`step=wbi_support`、`step=open_existing_heap` 各为一行 `INFO`，不计入 `pass` 与 `fail`。WARP 上的取值：
     - `existing_heaps`：`hr=0x00000000 supported=1`。
     - `wbi_support`：`hr=0x00000000 flags=0x0000000f`；`flags` 是 `D3D12_COMMAND_LIST_SUPPORT_FLAGS` 的位，`0x0f` 为 `DIRECT`、`BUNDLE`、`COMPUTE`、`COPY` 四位。
     - `open_existing_heap`：`qi_hr=0x00000000 hr=0x00000000 bytes=65536 size=65536 type=4 cpu_page=3 pool=1 flags=0x00000421`；`type=4` 是 `CUSTOM`，`cpu_page=3` 是 `WRITE_BACK`，`pool=1` 是 `L0`，`flags` 的 `0x400`、`0x20`、`0x1` 是 `ALLOW_SHADER_ATOMICS`、`SHARED_CROSS_ADAPTER`、`SHARED`。
   - `step=breadcrumbs` 为 `PASS`，`hr=0x887a0022`、`not_removed=1`：设备没有移除，`GetAutoBreadcrumbsOutput` 返回 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`。`nodes=0 found=0` 是这一条的伴随读数，没有 `node=` 行。
   - 末行 `RESULT pass=9 fail=0 exit=0`。
4. 应用移除设备的一条：

   ```
   <工作树>\mesa\tests\out\x64\d3d12probe.exe -hang -dry -remove -warp
   ```

   判：
   - `step=remove_device` 为 `PASS qi_hr=0x00000000 called=1`。
   - `step=removed_reason` 为 `INFO`，WARP 上为 `hr=0x887a0005 name=device_removed`；说明页没有写 `RemoveDevice` 之后的取值，不判定。
   - `step=breadcrumbs` 为 `PASS`，`hr=0x00000000`（设备已进入移除状态，取得到输出）。WARP 上 `nodes=0 found=0 count=0 last=0 op=-1 removed_by_app=1`，没有 `node=` 行：运行时只为检测到移除时仍未完成的 GPU 工作串节点，移除时列表已执行完（[design.md](design.md) 的"应用移除设备"一节）。因此电脑上核对不到按名字匹配这一步。
   - 末行 `RESULT pass=9 fail=0 exit=0`。
5. 参数检查：`-hang -remove -warp` 与 `-remove -warp` 退出码 2，stderr 写 `d3d12probe: -remove requires -hang -dry`。

## 开发板上要核对的项

驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`；内核日志用 `gpudiag log`。

### 取证（设备不移除）

自动面包屑为空时，先在设备未移除的时段取三项诊断，判读原因在运行时还是在驱动。软件调度、桌面静止，不做整卡复位：

1. 运行 `$env:RK_D3D12=1; $env:RK_D3D12_VERBOSE='1'; .\d3d12probe.exe -hang -dry`（两个适配器）。取回探针输出、详细档驱动日志与同一时段的内核日志。
2. 读以下几处：
   - 探针的 `existing_heaps`、`wbi_support`、`open_existing_heap` 三行，与电脑上 WARP 的三行对照。
   - 详细档日志里 `d12p_hang_list` 录制期间有没有 `pfnWriteBufferImmediate: command list … mode=<1|2> written` 行（模式 1、2 是 `MARKER_IN`、`MARKER_OUT`；详细档对每次成功的立即写入写一行），有没有 `write buffer immediate` 的原因行。
   - `open_existing_heap` 前后的 `pfnCreateHeapAndResource` 行与原因行，以及内核日志里同一时刻的建分配行与错误行。
3. 按下表判读，结论写进 [design.md](design.md) 与 [platform.md](platform.md)：

   | 探针与日志 | 说明 | 此后的动作 |
   |---|---|---|
   | `supported=0`，没有运行时插入的立即写入 | 运行时没有记录面包屑 | 查运行时判定 `EXISTING_HEAPS` 的条件（必要时反汇编或 ETW），再补支持已有系统内存堆的改动 |
   | `supported=1`，有 `MARKER_IN`/`MARKER_OUT` 的立即写入 | 运行时在记录，节点为空另有原因 | 整卡复位时段加详细档再运行一次，看移除之前立即写入是否执行 |
   | `open_existing_heap` 失败，驱动与内核日志都没有对应的行 | 失败在运行时或 dxgkrnl | 同一命令下用 `wpr -start GPU` 采一份 `Microsoft-Windows-DxgKrnl`（采法见 [dxgkrnl 的其他](../../../external/dxgkrnl/other.md) 第 64、73 行） |
   | `open_existing_heap` 失败，内核日志有 `W ddi: GetStandardAllocationDriverData … gdi type 7 -> 0xc000000d` 或 `std alloc query … rejected` | GPU 内核驱动拒绝了跨适配器堆的描述 | 按拒绝行的字段与取值对照[标准分配的设计](../../../kmd/memory/standard-allocations/design.md#跨适配器分配) |
   | 内核日志有 `std alloc … cross-adapter gdi type 7 heap`，`open_existing_heap` 仍失败 | 标准分配与建分配已通过，失败在其后（用户态驱动的 `pfnOpenHeapAndResource`、dxgkrnl 的建分配核对或映射） | 读同一时刻的 `pfnOpenHeapAndResource: opened heap rejected` 行；没有时按上一行采 ETW |

4. 已有堆一路走通时，内核日志依次有（`ddi:` 包装行开机后前 16 次逐条，之后每 256 次一条；`std alloc` 两行每次都写）：`I ddi: GetStandardAllocationDriverData … type 4 65536x1 fmt 0 gdi type 7 -> 0x00000000` 两行（第一行缓冲为 `0000000000000000`、`pitch 0`；第二行带缓冲、`pitch 65536`），随后 `std alloc %p (#%ld) created: type 4 65536x1 fmt 0 pitch 65536 size 10000 seg 1 …` 与 `std alloc %p (#%ld): cross-adapter gdi type 7 heap (existing system memory, format UNKNOWN): flags2 5 (cpuvis 1 cached 1 permanent-sysmem 0) priv flags 4 (gpu uncached) set 1`。

5. 同一次运行的详细档驱动日志，已有堆在用户态驱动里走通时依次有：
   - `pfnCalcPrivateOpenedHeapAndResourceSizes: args: … NumAllocations=1; … resource private data … size=0; allocation private data size=88`；
   - `pfnOpenHeapAndResource: opened: hAllocation=0x… hKMResource=0x… source=cross-adapter heap heap(ByteSize=65536 Flags=0x00000004 MemoryPool=0 CPUPageProperty=2 …) resource=buffer|none …`；`resource=buffer` 说明运行时给了资源私有内存，`none` 说明没有给，两者都记入记录；
   - 详细行 `allocation private flags=0x0004 no CPU mapping=no`；
   - 随后一行 `pfnMakeResident`，换算出的分配句柄是上面的 `hAllocation`（运行时驻留打开的堆）；WPR 的 GPU 档开着时，这块分配有 `VidMmMakeResident ResidencyCount=1`，没有第二条由 kmod 取的引用。
   - 自动面包屑：之后的命令列表录制期间有 `pfnWriteBufferImmediate … mode=1|2 written` 行，目的地址落在打开的堆的 GPU 地址范围里。
   - "打开时第一项分配的私有数据是内核驱动写的 88 B、资源级私有数据为 0 B"在设计中是推断（参考的微软样例该段被 `#if 1` 禁用），上板逐项核对：走通时看第一条的 `resource private data … size=0` 与 `allocation private data size=88`；打开被拒时，`pfnOpenHeapAndResource: opened heap rejected:` 行中应有原文 `allocation PrivateDriverDataSize=88 magic=0x414b4752`。`88` 与 `0x414b4752` 是标准分配的私有数据（字段名以 `RKG_STD_ALLOC_PRIV.` 开头时对照[共享堆与资源的参考](../../sharing/shared-resources/reference.md)）；其它取值说明运行时交来的不是内核驱动在标准分配查询里写的数据，记下原文交设计核对。

### 整卡复位

- 普通时段：`d3d12probe.exe -hang -dry` 的九步 `PASS`，`step=breadcrumbs` 的 `hr` 是 `0x887A0022`，内核日志在这段时间里没有 `tdr:` 行。
- 单独时段（会让 GPU 整卡复位，前提与次数见[设备移除与恢复的测试](../device-removed/testing.md)的"B 段"）：
  1. `.\d3d12probe.exe -hang`（缺省超时 10000 ms），记下进程号。
  2. `step=breadcrumbs` 的判据：`qi_hr` 与 `hr` 都成功，`found=1`，`count` 不为 0，`last` 不小于 1 且小于 `count`，`op=6`（`DISPATCH`）；即完成条数之后的第一项是没有完成的那次派发。不通过时取这一行之前的每条 `node=` 行，按 [troubleshooting.md](troubleshooting.md) 第一行的"怎么查"判定归属：名字落在 A 还是 W、节点是不是这张列表、`count` 与 `last` 的取值。
  3. `step=removed_reason` 为 `0x887A0005`、`0x887A0006`、`0x887A0007` 之一。
  4. `step=page_fault` 为 `INFO`，记下 `hr` 与 `page_fault_va`；这一项不计入通过与否。
- 应用移除设备（普通时段，不会让 GPU 复位）：`.\d3d12probe.exe -hang -dry -remove`（两个适配器）。只记录读数：`remove_device`、`removed_reason`、`breadcrumbs` 三行与全部 `node=` 行。开发板上 `RemoveDevice` 之后的读数还没有基线；若有 `d12p_hang_list` 的节点行，记下名字落在 `list_a` 还是 `list_w`。

## 开发板切片

上面“整卡复位”的普通时段一项写成同目录 `board-checks.psd1` 的切片 `dred-dry`，由判据运行器 `tools\ci\board-run.ps1` 运行：`d3d12probe -hang -dry`，进程设 `RK_D3D12=1` 与 `RK_D3D12_VERBOSE=1`，不写开关、不重启 GPU 设备。`-dry` 把死循环换成有界循环，设备不进入移除状态、桌面不黑屏；探针只离屏计算。要设备真移除的一段（会让 GPU 整卡复位）不写成切片，见上面“整卡复位”一节与[设备移除与恢复的测试](../device-removed/testing.md)的 B 段。

| 切片 | 运行 | 通过 |
|---|---|---|
| `dred-dry` | `d3d12probe -hang -dry`（两个适配器各九步） | 没有 `FAIL` 行，末行 `RESULT pass=18 fail=0 exit=0`；`dred_settings` 一步 `PASS`；`breadcrumbs` 一步 `PASS` 且 `hr=0x887a0022`、`not_removed=1`；内核日志干净 |

- 判据行原文：`D12P-HANG a%u step=%s %s`（`d3d12probe_hang.h` 的 `d12p_hang_result`，第三段是 `PASS`、`FAIL` 或 `INFO`），详情接在其后。
- `dred_settings` 的原文：`hr=0x%08lx breadcrumbs=%s page_fault=%s`，两端都打开时是 `hr=0x00000000 breadcrumbs=forced_on page_fault=forced_on`。判据 `settings` 要求整行成立：面包屑与页错误的判据都靠这一步在建设备之前打开设置。
- `breadcrumbs` 在 `-dry` 时的原文：`qi_hr=0x%08lx hr=0x%08lx nodes=%u found=%d not_removed=%d`，判据 `not-removed` 要求 `hr=0x887a0022`（`DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`）与 `not_removed=1`：设备没有移除时运行时交不出面包屑，这是运行时的口径，不是驱动的缺口。
- `existing_heaps`、`wbi_support`、`open_existing_heap`、`fence_wait`、`page_fault` 五行只记录（判据 `diagnostics` 与 `page-fault`）：探针对前三项判 `INFO`，取值与电脑上的 WARP 读数对照用，见上面“取证”与“验证记录”。
- 详细档驱动日志里运行时插入的立即写入行（`pfnWriteBufferImmediate: command list …: pParams[i] mode=<n> written`）只记录（判据 `wbi`，来源是驱动流 `d3d12umd`）：开发板上有的包一行都没有、有的包有，原因还没有依据（[platform.md](platform.md) 的第 3 项）。
- 一个适配器九步：`dred_settings`、`device`、`hang_submit`、`fence_wait`、`dry_value`、`removed_reason`、`breadcrumbs`、`release`、`recover`（`fence_after_removed` 与 `submit_after_removed` 在 `-dry` 时判 `INFO skipped=dry`，不计数）；电脑上 WARP 一个适配器是 `RESULT pass=9 fail=0 exit=0`，开发板两个适配器是 `pass=18`。

### 没补的项

- 页错误时的分配信息（`GetPageFaultAllocationOutput` 交出的分配、地址与历史）不写成判据：这项数据由运行时交出，`driver/` 与 mesa 的 d3d12 侧都没有入口（[README.md](README.md) 的“不负责”与“限制”），探针的 `page_fault` 一步也只打印 `qi_hr`、`hr` 与 `page_fault_va`，不取分配链表。要判它先把探针这一步改成打印 `pHeadPageFaultNode` 链表的分配地址与历史，并在一次真实的页错误之后运行（会让 GPU 复位，与“整卡复位”同一前提）。
- 面包屑内容（`count`、`last` 与停住时的操作码）要设备真被移除才有数据，写成切片会让 GPU 整卡复位；这一段已在[故障检测](../../../kmd/recovery/fault-detection/board-checks.psd1)的 `hang-removed` 与 `hang-removed-hws` 两个切片里判过（`step=fence_after_removed`、`step=removed_reason`，`breadcrumbs` 只记录），本模块不另造一片。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1134 | `d3d12probe -hang -dry`：两个适配器 `dred_settings` 都是 `forced_on`，`breadcrumbs` 返回 `0x887a0022`（未移除时取不到输出），符合预期。`d3d12probe -hang`（设备确实移除，`removed_reason` 为 `0x887a0006`）：两个适配器的 `breadcrumbs` 都是 `qi_hr=0x00000000 hr=0x00000000 nodes=0 found=0 count=0 last=0 op=-1`，取输出成功但一个节点也没有，没有满足"最后一个操作为 6（`DISPATCH`）"；`page_fault` 为 `hr=0x00000000 page_fault_va=0x0`。自动面包屑为空的原因待查。 |
| 2026-11-18 | 30.0.1118.1717 | 详细档 `d3d12probe -hang -dry`：两个适配器各 9 步 `PASS`（`RESULT pass=18 fail=0 exit=0`）。三项诊断两个适配器相同：`existing_heaps` `supported=1`；`wbi_support` `flags=0x0000000f`；`open_existing_heap` `qi_hr=0x00000000 hr=0x80070057 bytes=65536 mem=1`。驱动日志里没有对应打开已有堆的建堆调用，`E_INVALIDARG` 出自运行时；电脑上 WARP 同一步建成 64 KiB 的堆。运行时录制时没有插入面包屑的立即写入（没有 `mode=1`、`mode=2` 的 `written` 行）。运行时拒绝打开已有系统内存堆的条件未查明。 |
| 2026-11-25 | 30.0.1125.1200 | 详细档 `d3d12probe -hang -dry` 两个架构：`open_existing_heap` 两个适配器都是 `qi_hr=0x00000000 hr=0x00000000 bytes=65536`，`RESULT pass=18 fail=0`，满足；用户态驱动日志有 `pfnOpenHeapAndResource: opened: … source=cross-adapter heap`，没有拒绝行。真实移除设备时自动面包屑有没有内容未运行 |
| 2026-11-29 | 30.0.1129.255 | `d3d12probe -hang`（两个适配器都 `removed_reason` 为 `0x887a0006`，第 2 个适配器走整卡复位）：`breadcrumbs` 两个适配器都是 `qi_hr=0x00000000 hr=0x00000000 nodes=1 found=0 count=0 last=0 op=-1`。运行时交出 1 个节点，探针当时只按 A 名字匹配，没有找到；`count=0 last=0 op=-1` 是缺省值。用户态驱动日志里 `d12p_hang_list` 录制期间有运行时插入的 `pfnWriteBufferImmediate … MARKER_OUT … written` 行（值 0～4）。节点的名字与计数未打印，归属待下一包的 `node=` 行判定 |
| 2026-11-29 | 电脑（WARP） | `-hang -dry -remove -warp`：`remove_device` `PASS`，`removed_reason` `INFO hr=0x887a0005`，`breadcrumbs` `PASS hr=0x00000000 nodes=0`，`RESULT pass=9 fail=0 exit=0`。列表执行完之后移除，没有节点 |
| 2026-11-29 | 30.0.1129.954 | 通过。三轮 `d3d12probe -hang`：两个适配器 `removed_reason PASS hr=0x887a0006`，`breadcrumbs PASS … nodes=1 found=1 count=4 last=3 op=6`，`history=46,7,15,6 op_at_last=6 match=1`；30.0.1129.801 上第 1 轮读数相同 |
