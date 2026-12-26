# 抓帧与回放的驱动支持的测试

本文件写着色器注释、应用特定驱动状态与按 GPU 地址重建的单元测试、电脑上的探针结果、上板时要核对的项与验证记录。流程见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)，外部规则见 [platform.md](platform.md)。

## 单元测试

命令里的 `<mesa 工作树>` 与 `<构建目录>` 取本任务所在的工作树，例如 `mesa\src\mesa-26.0.8` 与 `mesa\build\f-d12-x64`。每个目标编完直接运行 exe，不运行整档测试。每组的命令由目标名代入下面两条，D3D12 的目标在 `src\panfrost\d3d12\` 下，PanVK 的目标在 `src\panfrost\vulkan\` 下：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "<目标>"
<构建目录>\src\panfrost\d3d12\<目标>.exe
```

| 组名 | 覆盖内容 | 目标 |
|---|---|---|
| `D12-INTG-TOOL (shader comment)` | 两次调用约定：空缓冲回 `S_OK` 并写所需数；容量 1 与 264 回 `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`、写回所需数、缓冲不动；容量 265 写出且末尾为 0。计算管线状态的注释所需 265 个字符，图形管线状态 318 个，文本逐字与期望相同。三种拒绝（计数为空、句柄为空、不是建成的对象）各回 `E_INVALIDARG`。`RK_D3D12_SHADER_ASM` 只认恰好 `"1"`，快照的置位与清位 | `d3d12_shader_comment_test` |
| `D12-DXIL-HOOK`（反汇编参数） | 用例 12：同一条 `cs_wave`（根 UAV `u0`，二进制非空）分别以 `capture_ir=false`、`true` 经 `panvk_d3d12_internal_shader_compile` 编出，用记录型的 `struct panvk_d3d12_comment_sink` 调 `panvk_d3d12_internal_pipeline_describe`：两次都有一行段头与统计，前者 `assembly` 回调收到 `NULL`，后者收到非空文本 | `d3d12_shader_compile_test` |
| `D12-CACH-SHC`（组 10：桥的反汇编开关与段数） | 经整表拷贝 `d3d12_device_backend_panvk` 的后端表：`d3d12_shader_comment_set_asm_capture(true)` 之后经 `shader_compile` 编出 `cs_root_constants`、经 `pipeline_describe` 取回有反汇编；置回 `false` 再编一次没有反汇编，用例结束时快照置回 `false`。段数为 `D3D12_SHADER_COMMENT_STAGES + 1` 的段表交给 `d3d12_device_backend_panvk.shader->pipeline_describe`：回 `E_FAIL`、写一行 `stage table holds at most 5`、sink 一次也不调 | `d3d12_shader_cache_test` |
| `D12-LOAD-DDI (fill)` | 设备核心表第 83 项装上真函数，其余项与桩的对照不变 | `d3d12_ddi_tables_test` |
| `D12-LOAD-CAPS` | 能力 1087 回答 `RecreateAtTier=1 (TIER_1)`；能力 1094 回答 `Supported=TRUE`，`DataSize` 少 1 字节时拒绝；按数据大小回答的结构与摘要 | `d3d12_caps_test` |
| `D12-LOAD-DDI`（0113 档与应用特定驱动状态） | 第 125～127 项是本档的入口；取大小 48；缓冲 48 与 64 字节时写出的 48 字节与脚本计算的 `9119b441…524b4153 01000000 00000000 00000000` 逐字节相同、多出的部分不动；缓冲 47 字节与空指针回 `E_INVALIDARG`；状态入口按设备对象回 2、3、4，设备句柄为空回 4。建设备时取数据块经假回调：同一块回 `USED`，查询类型是 2、缓冲 64 字节；GUID 改一字节、格式版本改为 2、工作区位图非 0、只有 32 字节都回 `IGNORED`；`E_NOT_SUFFICIENT_BUFFER` 回 `IGNORED`；`D3DDDIERR_NOTAVAILABLE`、`E_INVALIDARG`、`E_FAIL` 回 `NOT_SPECIFIED`；任何结果都不换成 `UNKNOWN`（1）；回调表缺这一项回 `NOT_SPECIFIED` 并写原因。匹配标识：类型 1 全 0 回 `UNRECOGNIZED`，本驱动的头回 `COMPATIBLE_WITH_DEVICE`，版本数据改为 2 回 `INCOMPATIBLE_VERSION`，空指针回 `UNRECOGNIZED`；类型 0 与表外类型 2 回 `UNSUPPORTED_TYPE` | `d3d12_ddi_tables_test` |
| `D12-ADV-RT (rtas)` | 光线追踪开关打开时类型 1 仍按应用特定驱动状态回答，不调后端的光线追踪标识；表外类型 2 回 `UNSUPPORTED_TYPE` | `d3d12_cmd_rtas_test` |
| `D12-MEM-GVA (merge)` | 运行时预留范围的取整、裁剪与合并：一条对齐的范围、不对齐的起点与大小、重叠、相邻、乱序、跨地址堆起点、跨地址堆终点、整条在堆外、长度为 0、终点回绕、覆盖整窗、重复范围各一例，0 条输入；逐例核对输出条数、每条的起止与丢弃原因。数值取开发板实测的地址堆 `[0x102000000, 0x200000000)` | `d3d12_resource_rules_test` |
| `D12-MEM-HEAP (create at)` | 按给定地址建堆的判定：对齐、地址堆起点、地址堆终点、地址堆末尾的 64 KiB、4 MiB 对齐、终点回绕各一例，逐例核对结论与原因短语；堆大小取堆描述 `ByteSize=262144` 与 `Alignment=65536` 经取整函数得出。经假后端：`CreateAtVirtualAddress=0x110000000` 的堆与缓冲的 GPU 地址都是该值，`memory_import_at` 调用一次、`memory_import` 0 次；地址已占用时分配被拆、计数回到原值 | `d3d12_heap_test` |
| `D12-PVK-DEV (two ledgers)` | 主地址堆与预留池两本账：预留之后两个堆的 `free_size`；从预留池取址成功、同一地址再取失败、跨过预留范围边界失败、预留范围之外从主地址堆取成功；释放按地址退回池与主地址堆；预留与已分配地址相交时两个堆与表都不变；表为空时与只有主地址堆的路径相同；两条预留范围的判定（主地址堆、预留池、跨界、空隙） | `panvk_va_replay_test` |
| `D12-MEM-BUF (object)`、纹理资源的描述校验 | 缓冲描述带非 0 的 `CreateAtVirtualAddress` 不再被规则拒绝，其余字段的拒绝与之前相同；放置缓冲的地址与堆地址加偏移不等时回 `E_INVALIDARG`，原因写 `does not match the heap address`；纹理带非 0 地址回 `E_INVALIDARG`，原因写 `is not 0 (only heaps and buffers can be created at a given GPU virtual address)`；`D3D12DDI_RESOURCE_TYPE` 每个取值与一个表外值各一遍，只有缓冲进入建立路径 | `d3d12_resource_test`、`d3d12_texture_rules_test` |
| `D12-LOAD-DEV` | 建设备时复制并合并 `pReserveRanges`：假后端的 `address_reserve` 收到的条数与参数、建成行 `2 requested, 1 after merging, 1 reserved`、堆外的范围写丢弃行；预留不成不使建设备失败；参数为空的行 | `d3d12_device_test` |

- 管线状态的两块私有内存按日志里的地址 `0x0000011FCA650000` 与 `0x0000011FCA651000` 固定映射，期望文本里的地址逐字相同。
- 计算段取语料 `cs_empty`，图形段取 `gfx_vs_position` 与 `gfx_ps_constant`；`d3d12_shader_comment_test` 的注释文本经假后端。真后端（PanVK）在电脑上只验反汇编的有无（上面 `D12-DXIL-HOOK` 与 `D12-CACH-SHC` 组 10 两行，假 kmod 设备上的真编译），反汇编与统计的具体文本在开发板上验证。
- 回放工具交回数据块的回调结果还没有开发板读数；单测按规范的三种结果、数据块大于缓冲与一个其余失败值各输入一遍，期望的 48 字节由脚本按 `uuid5(NAMESPACE_URL, "urn:rk3588gpu:d3d12:application-specific-driver-state")` 与格式版本 1 计算得出。
- 运行时尚未在开发板上交过预留范围与非 0 的 `CreateAtVirtualAddress`：单测按规范的"不对齐、重叠"与头文件取值各输入一遍，另输入开发板实测的地址堆 `[0x102000000, 0x200000000)`、堆 262144 字节与对齐 65536、探针缓冲 65536 字节、抓帧时堆顶的 64 KiB 范围 `0x1FFFF0000`。

## 电脑上的探针结果

工具是 `mesa/tests/out/x64/d3d12probe.exe`。`-tools` 组不开窗口、不画任何东西，电脑上运行：

```
<工作树>\mesa\tests\out\x64\d3d12probe.exe -tools -warp
```

WARP 报告不支持应用特定驱动状态，也不支持按 GPU 地址重建，五项打 `SKIP` 并写原因。结果：

- `tools_caps` 的 `opt20_hr=0x00000000`、`recreate_at_tier=0`、`asds_hr=0x00000000`、`asds_supported=0`，`PASS`。
- `tools_ifaces` 的四个接口与 `buffer_hr` 都是 0，`alloc_hr=0x80004001`、`va=0`、`alloc_start=0`、`alloc_size=0`、`same=0`，`PASS`。
- `tools_asds` 的 `device_tools1_hr=0x00000000`、`state_hr=0x80004005`、`blob_bytes=0`、`head=-`、`blob_status=1`、`device5_hr=0x80004005`、`match=-1`、`supported=0`，`SKIP a1 reason=asds_not_supported`。
- `tools_asds_set` 打 `SKIP a1 reason=asds_not_supported`。
- `tools_recreate`、`tools_recreate_heap` 与 `tools_recreate_texheap` 各打 `SKIP a1 reason=recreate_at_tier_0`。
- 末行 `RESULT pass=2 fail=0 exit=0`。

子进程一项在电脑上单独运行过：`d3d12probe.exe -toolschild none 0x0:0x<WARP 的 LUID 低位>` 写出 `D12P-TOOLSCHILD mode=none … device_hr=0x00000000 … status=1`；`same` 一种的 `set_hr=0x80004005`（这台电脑没有打开开发者模式，WARP 也不支持这一项）；十六进制不合法时写 `bad_blob=` 并以退出码 1 结束。

`-tools -core -warp` 的各项都打 `SKIP` 与 `reason=core_level`。WARP 没有本驱动的适配器，这一组在电脑上只证明记录行、子进程与跳过路径可用；驱动一侧的取值在开发板上读。

## 上板时要核对的项

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

### 着色器注释（ARM64）

1. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_SHADER_ASM='1'; .\d3d12probe.exe -pso`：末行与上一包相同。
2. 运行同一会话里的 `-gfx`：末行与上一包相同。适配器打开的关键行末尾写 `shader_asm=1`。
3. 注释入口没有公开 API，开发板上只核建管线状态不受开关影响：`-pso` 与 `-gfx` 的末行 fail 为 0，驱动日志没有 `pfnRetrieveShaderComment` 的拒绝行。
4. PIX 抓帧里看到注释文本这一项没有自动判据，验证记录写"未验证"。PIX 的抓帧与回放判据见 [PIX 的测试](../../system-layers/pix/testing.md)。

### 工具接口、应用特定驱动状态与按 GPU 地址重建（ARM64，Agility 运行时）

前提：开发板已打开开发者模式（`SetApplicationSpecificDriverState` 与按地址重建的第二台设备都只在开发者模式下成功）。包里的 `d3d12probe-agility.exe` 装载包里 `D3D12\` 目录的运行时，运行时选驱动版本表里的最高一档。不设环境变量（D3D12 缺省打开、功能级缺省 `11_0`）。

```
.\d3d12probe-agility.exe -tools
```

切片 `D12-INTG-TOOL:tools` 运行两步，预算 70 秒。开发板实测整片 61.7 秒：`corever` 10.4 秒；`tools-agl` 49.4 秒，其中探针 20.4 秒、取回用户态驱动日志 22.6 秒、内核日志 6.4 秒。驱动日志取回了 7 个文件，探针的 3 个进程各一个，另 4 个来自开发板上常驻、在详细日志打开期间写过日志的其他进程。两步是：

1. `corever`：读包里 `D3D12\D3D12Core.dll` 的文件版本，打一行 `D3D12CORE file=<路径> version=<文件版本>`。文件版本是 `1.<SDK 版本>.<…>`（打包时 `tools\build.ps1` 按同一写法核对），切片从中取出 SDK 版本号，作为下面第 1 条 `sdk=` 的期望值。读不到文件版本时这一步判 `FAIL`，引用它的判据判 `INVALID`。
2. `tools-agl`：运行上面的命令，取回用户态驱动日志与内核日志。

期望（每个本驱动的硬件适配器各一组）：

1. `D12P loader core=…\D3D12\D3D12Core.dll sdk=<包里运行时的 SDK 版本号>`。运行时为每台设备选的档等于驱动版本表报告的生效上限：驱动日志 `pfnCreateDevice: … Interface=0x000c0050 Version=0x<构建号>0000` 的构建号（十六进制）等于 `pfnGetSupportedVersions: supported <项数> DDI versions (max <上限>, source <来源>): 0x000c0050…` 的上限（十进制；缺省的版本表是 118，对应 `Version=0x00760000`）。Agility 运行时认得驱动报告的全部构建号，所以选的就是上限。
2. `tools_caps`：`opt20_hr=0x00000000 recreate_at_tier=1 asds_hr=0x00000000 asds_supported=1`。驱动日志 `pfnGetCaps: Type=1087 … answer=RecreateAtTier=1 (TIER_1)` 与 `pfnGetCaps: Type=1094 DataSize=4 answer=Supported=TRUE`。
3. `tools_asds`：`state_hr=0x00000000 blob_bytes=48 head=9119b4417beee1578277a3836beba7be01000000000000000000000000000000 blob_status=4 match=0 supported=1`，`TEST tools_asds PASS`。驱动日志有 `pfnGetApplicationSpecificDriverState: device … wrote 48 of 48 bytes, return S_OK` 与类型 1 的 `return D3D12DDI_DRIVER_MATCHING_IDENTIFIER_COMPATIBLE_WITH_DEVICE (0)`。
4. `tools_asds_set`：三个子进程各一行 `D12P-TOOLS a<n> child <same|other|none> … exit=0x00000000 timeout=0`；三行 `test=tools_asds_set mode=same … status=2 want=2 readback=1`、`mode=other … status=3 want=3`、`mode=none … status=4 want=4`，`set_hr` 都是 `0x00000000`，`TEST tools_asds_set PASS`。子进程的驱动日志依次有 `QueryAdapterInfoCb2 (APPLICATIONSPECIFICDRIVERBLOB) hr=0x00000000 size=48 identifier=0, application specific driver blob status 2 (USED)`、`… size=48 identifier=2, … status 3 (IGNORED)` 与 `hr=0x8876086a size=… status 4 (NOT_SPECIFIED)`（`D3DDDIERR_NOTAVAILABLE`）。
5. `tools_recreate`：`stage=record` 行不出现（记录端成功时不打该行）；`stage=release` 行写 `want=0x<16 位>` 与 `alloc_size=65536` 一类大小，记录端的提交缓冲是应用堆，`want` 不小于 `0x200000000`（数据窗里）；`stage=replay` 行不出现（工厂、配置接口、`ReserveGPUVARangesAtCreate` 与 `CreateDevice` 都成功）；`stage=replay2 device_tools_hr=0x00000000 buffer_hr=0x00000000 want=<地址> got=<同一地址> same=1 removed=0x00000000`；`TEST tools_recreate PASS`。
6. `tools_recreate_heap`：`stage=release` 行写 `want=<地址>`（不小于 `0x200000000`）与 `alloc_size=65536`；`stage=replay2` 行写 `same=1 removed=0x00000000`，`want`、`got_heap` 与 `got_buffer` 都是同一个地址；`TEST tools_recreate_heap PASS`。
7. `tools_recreate_texheap`：只记录。两端的行都出现，`replay2` 行的 `same` 与 `removed` 记进验证记录；`TEST tools_recreate_texheap PASS` 只要求两端都建出堆并取到分配范围。
8. 末行 `RESULT pass=<n> fail=0 exit=0 skip=<n>`。`n` 等于"7 × 硬件适配器个数"：探针在每个硬件适配器上各运行七项子测试（`tools_caps`、`tools_ifaces`、`tools_asds`、`tools_asds_set`、`tools_recreate`、`tools_recreate_heap`、`tools_recreate_texheap`），每项打一行 `PASS` 时通过数加 1，打 `SKIP` 的一项不计入通过数与失败数。开发板上的硬件适配器都是本驱动的适配器。没有 `TEST … FAIL`。
9. 驱动日志：`pfnGetCaps: Type=1087 … answer=RecreateAtTier=1 (TIER_1)`；第二台设备建设备时有一行 `pfnCreateDevice: reserve ranges: 1 range(s) are rounded, sorted and merged over the whole GPU address space (data-window mode: …)`，PanVK 一侧有一行 `pan_wddm_kmod: reserved GPU VA data window #<k> [0x…, 0x…) at the requested address for VM (replay at a given GPU address)`（按地址开数据窗；第一台设备拆掉之后同一个窗还给了 VidMm）。这一行只在记录地址落在回放设备建设备时还没开的窗里时出现：回放设备建设备时照常先开数据窗 #1，记录地址也在 #1 时，`panvk_as_add_data_window_at` 发现窗已在数据堆里直接返回，这一行不出现、按地址开窗的路径没有走到（包 30.26.1226.941 板上就是这样，记录地址 `0x2fffd0000`），不算失败；第二台设备的建成行 `reserve ranges: 1 requested, 1 after merging, 1 reserved`；`pfnCreateHeapAndResource: create at GPU VA 0x<16 位> size 0x0000000000010000 (heap), hRTHeap=<句柄>, hResource=<句柄>`（地址与大小都按 16 位十六进制打印）；没有本模块新增的拒绝行。内核日志没有新的 `E` 行、页错误与超时恢复。

判读：`tools_asds_set` 打 `SKIP reason=developer_mode object=ID3D12Tools2 call=SetApplicationSpecificDriverState hr=…` 时先核开发者模式；`mode=same` 的 `status=4` 说明运行时没有把数据块交给驱动，看子进程驱动日志里 `QueryAdapterInfoCb2` 一行的 `hr`；`status=3` 看那一行的 `size` 与 `identifier`；`mode=other` 一行之前另有 `runtime_rejected=1` 时，运行时自己拒绝了 GUID 不同的数据块、没有交给驱动，探针按 `NOT_SPECIFIED` 判，`board-checks.psd1` 的 `agl.asds.other` 一条记为不符，把 `set_hr` 记进验证记录。`same=0` 且驱动日志有 `dropped: opening the 4 GiB data window at 0x… at its address failed` 时，回放的第二台设备开不了记录端那个数据窗：记下失败码与两台设备的 `reserved GPU VA window` 行，按"已知限制"第一条处理，判本项失败；有 `is outside the device's GPU address heap` 时后端没有报数据窗口径（退路单窗），回放的第二台设备换了首窗，同样按"已知限制"第一条处理。`tools_recreate_texheap` 的 `same=1` 说明只放纹理的堆在 `SetNextAllocationAddress` 之后也收到了地址；与"只建堆时的地址"的推断不符时把这组读数记进验证记录。

### 工具接口（系统运行时，ARM64）

```
.\d3d12probe.exe -tools
```

切片 `D12-INTG-TOOL:tools-sys` 运行这一条，只在同一批的 `tools` 一片判 `FAIL` 或 `INVALID` 时运行，用来分开是驱动的问题还是 Agility 运行时的问题。开发板实测 15.1 秒，预算仍写 70 秒：运行器按预算从短到长排切片、预算相同时保持文件里的次序，本片的预算不小于 `tools`，才排在它之后、读得到它的结论。

期望：末行 `RESULT pass=<n> fail=0 exit=0 skip=<n>`，没有 `FAIL` 行，内核日志干净；以下各项只记录。系统运行时选 0110，低于按地址重建的 DDI 0111 门槛：`tools_caps` 的 `recreate_at_tier=0`，`tools_recreate`、`tools_recreate_heap` 与 `tools_recreate_texheap` 都打 `SKIP reason=recreate_at_tier_0`；`tools_caps` 的 `asds_supported`、`tools_asds` 与 `tools_asds_set` 的结果记进验证记录（运行时选的档低于 0113 时运行时不查 1094，两项打 `SKIP reason=asds_not_supported`）。读数与预计不同时写进验证记录，不判失败。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
