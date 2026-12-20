# 驻留的测试

本文件写应用级驻留与逐出在电脑上的单测与上板时要核对的项。接口见 [reference.md](reference.md)，设计见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-MEM-RES (object)` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测（`tests/d3d12_residency_test.c`）经 `d3d12_ddi_area_memory` 装好 memory 一区的七个入口，用假后端与假运行时的核心层分配、驻留、逐出回调建出一个设备与两个堆（第二个堆上带一个提交缓冲）。设备与对象不需要真的适配器；分配句柄与运行时堆资源句柄取开发板实测的取值（见下面“真实输入”一组）。

## 单测的用例

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | memory 一区的七个入口非空；两个驻留入口指向 `d3d12_residency_make_resident` 与 `d3d12_residency_evict` |
| 对象换算与去重 | 两个不同的堆交两个分配（`0x40000740`、`0x40000741`）；同一个堆重复列出只交一次；资源与它所在的堆同时出现只交一次；只列资源时取所在堆的分配 |
| 分页队列与输出 | `pRTPagingQueue[0]` 原样交给核心层；`D3DDDI_MAKERESIDENT.hPagingQueue` 为 0；`PriorityList` 为空；`Flags` 取 0 与 3 原样交出 |
| 参数 | `NumAdapters` 取 0、1、2；`NumObjects` 取 0；描述为空、分页队列为空、栅栏值输出为空、对象数组为空 |
| 对象类型 | 25（堆）、34（缓冲资源）、24（已建成的描述符堆）与 27（查询堆）能处理；没建出的描述符堆、19（命令队列）回 `E_INVALIDARG`；空句柄、没建出的堆与资源；第二个对象不合格时整批拒绝 |
| 描述符堆 | 只有着色器可见堆时，驻留与逐出交内嵌堆的分配 `0x40000743`，让出与收回不调核心层，收回的 `pDiscarded` 为 `FALSE`，第一次让出写 `descriptor heap <地址> is not offered (it stays mapped for descriptor writes)`。CPU 侧、RTV、DSV 四个入口都不调核心层。与普通堆、缓冲资源混排时，驻留按列出的次序交两个分配，让出只交普通对象的分配。CPU 侧堆与着色器可见堆混排时只交着色器可见堆的分配。描述符堆与它的内嵌堆一起列出时只交一次 |
| 查询堆 | 只有查询堆、与普通堆混排、与着色器可见描述符堆混排，各经驻留、逐出、让出、收回一遍：四个入口都不调核心层，驻留与收回把栅栏值与等待位写 0，收回的 `pDiscarded` 为 `FALSE`；与普通堆混排时核心层只收到堆的分配，让出后堆仍记为已让出、收回仍按去重回填；与着色器可见描述符堆混排时驻留与逐出交内嵌堆的分配 |
| 回调返回值 | `S_OK`、`E_PENDING`、`E_OUTOFMEMORY`、`DXGI_ERROR_DEVICE_REMOVED`；`S_OK` 与 `E_PENDING` 的栅栏值、`WaitMask` 取值；失败时两个输出不变 |
| 逐出 | 两个堆交两个分配、`Flags` 原样；重复与资源加堆的去重；`NumObjects` 为 0；`S_OK`、`E_PENDING`、`E_OUTOFMEMORY` 与 `DXGI_ERROR_DEVICE_REMOVED` 原样交回；空描述、空数组、不认识的类型、回调表缺项 |
| 回调表缺项 | `pfnMakeResidentCb` 或 `pfnEvictCb` 为空时回 `E_FAIL` 并写原因 |
| 对象类型表 | 20（命令分配器）、40（命令池）、21（管线状态）、28（命令签名）四个入口都跳过、不调核心层，与堆混排时只交堆的分配；22（命令列表）、29（管线库）、42（状态对象）与枚举之外的 0、26 写 `object 1 Type=<取值> (unhandled type)` 并回 `E_INVALIDARG`，让出时不改 BO 状态；只有栅栏、查询堆、CPU 侧描述符堆与管线状态的一批，在四个核心层回调与后端都缺失时四个入口仍回 `S_OK`；堆、栅栏、资源、着色器可见描述符堆、重复的堆与另一个堆混成一批时，驻留交三个分配，让出交两个，收回按槽位逐对象回填 |
| 收回部分失败 | 三个堆让出之后收回，第二个堆的已让出位无法清除（假后端的收回失败注入）：其余两个清掉、第二个仍已让出，栅栏值与 `pDiscarded` 按原样写出，回 `E_FAIL`，日志写 `failed for 1 of 3 allocations (first hAllocation=0x40000741 ...)`；再收回一次清掉 |
| 真实输入 | 分配句柄形状 `hAllocation=0x40000740`；设备用 `Interface=0x000c0050`、`Version=0x006e0000`；两个堆资源句柄取 `0x40000741` 与 `0x40000743`；运行时队列句柄取一个非空哨兵。开发板实测的 `pRTPagingQueue[0]` 是运行时给的非空值（例如 `000002472E119250`），驱动原样交给核心层、不解读取值，非空哨兵与之同类；开发板实测的 `Flags` 是 0x1，在本组输入的 0 与 3 之外，由"分页队列与输出"一组的原样交出核对 |

- 两个参数结构的尺寸与字段位移用编译期断言核对：`D3DDDI_MAKERESIDENT` 的 `hPagingQueue`、`NumAllocations`、`AllocationList`、`PriorityList`、`Flags`、`PagingFenceValue`、`NumBytesToTrim`，与 `D3DDDICB_EVICT` 的四个字段。
- 枚举按“未定”“未指定”的取值输入：没有这一类字段；旗标另取 0 与两位都置的取值。
- 日志行只在第一次触发时写全文，用例在每组开头清日志，逐组核对原因行。

### 驻留归属的单测

驻留归属（[design.md](design.md) 的"驻留归属"）分三层核对，各用现有的回调桩计数：

| 层 | 单测 | 覆盖的内容 |
|---|---|---|
| kmod | `pan_wddm_kmod_paging_test`（`src/panfrost/lib/kmod/`）第 18 组 | 带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY` 导入的 BO：第一次映射、再映射、只改状态的让出与收回之后再映射，假 `pfnMakeResidentCb` 的计数都不变，也不进共享分配驻留管理；不带标志导入的 BO 与 `pan_kmod_bo_alloc` 建的 BO 第一次映射各调一次；带标志的自有导入经 `pan_wddm_kmod_bo_disown` 改为借来之后不补登记驻留管理，不带标志的补登记一次。分配句柄 `0x40000a40`、运行时堆资源句柄 `0x195911156A0` 取开发板实测值 |
| kmod（页表更新的退路） | `pan_wddm_kmod_update_va_test` 的 `test_fallback_runtime_residency` | 页表更新回调不可用时退回立即映射（平铺资源的瓦片池经过这一路径）：带标志导入的 BO 映射之后假 `MakeResident` 计数为 0；kmod 自建的 BO 第一次映射驻留一次，再映射不再驻留 |
| PanVK 内部接口 | `d3d12_panvk_device_test`（`D12-PVK-DEV`）的导入驻留一组 | 经 `panvk_d3d12_internal_memory_import` 在假 kmod 上导入：`runtime_residency` 为真时驻留回调计数不变，为假时加一；`panvk_d3d12_internal_memory_open` 计数不变 |
| 前端 | `d3d12_heap_test`、`d3d12_descriptor_heap_test`、`d3d12_root_signature_test` | 假后端记下 `memory:import` 的 `runtime_residency`：带运行时堆句柄的堆为真（含分配推迟到资源入口才导入的 PRIMARY 堆）、驱动内部的堆为假，建成行写 `residency=runtime` 或 `residency=kmod`；着色器可见描述符堆的内嵌堆为真；根签名静态采样器的内嵌内存为假 |

建堆到运行时驻留之间没有 GPU 访问（design.md 的同一节），不需要"建堆后 GPU 初始化、完成后逐出一次"的用例。

## 开发板上的检查

设备建成时，两个架构各运行一次 `RK_D3D12=1 d3d12probe -mem`。`mem_resident` 子测试的判据：

- `Evict` 再 `MakeResident` 之后，缓冲内容不变。
- 用户态驱动日志里第一次驻留与第一次逐出各有一行，说明走的是运行时的分页队列；没有 `hRTPagingQueue is NULL` 一类错误行。
- 内核日志没有页错误与超时恢复。
- 运行时堆的驻留计数与用量：同时录 WPR 的 GPU 档（`mem.etl`），按用户态驱动日志建成行的 `hAllocation` 与 `residency=runtime` 找到同一设备分配，核对：
  - `VidMmMakeResident` 依次为 `ResidencyCount=1`（运行时建立时驻留，`Flags=CantTrimFurther`）→ 应用逐出 `VidMmEvict ResidencyCount=0` → 应用驻留 `ResidencyCount=1`；没有 kmod 分页队列上 `Flags=0` 的那一次。
  - `VidMmProcessUsageChange`：第一次驻留时用量加 65536；应用逐出之后有一条用量减 65536（或对应的 `EvictAllocation` / `PagingOpSysmemUncommit`）；再次驻留时加回。
  - 用户态驱动日志里 kmod 写一行 `is made resident by the D3D12 runtime`，`residency=kmod` 的分配（命令池、查询池）在 ETW 里仍只有 kmod 分页队列上的那一次驻留。
- 打开的堆（共享堆、已有系统内存堆）同样不由 kmod 驻留：打开之后第一次提交引用它时内核日志没有页错误；ETW 里该分配在打开后有一次运行时队列上的驻留。
- 另两类驻留归运行时的分配，同一份 `mem.etl` 按同样的方法核对 `ResidencyCount`，改动之后都应为 1 → 0 → 1（运行时驻留 → 应用逐出 → 应用驻留），没有 kmod 分页队列上 `Flags=0` 的那一次：
  - 打开的共享堆：建立方建共享堆、打开方经 `OpenSharedHandle` 打开，打开方对它 `Evict` 再 `MakeResident`。分配按打开方日志 `pfnOpenHeapAndResource: opened:` 行的 `hAllocation` 找。
  - 着色器可见描述符堆：按日志里内嵌堆的建成行（`residency=runtime`）的 `hAllocation` 找，应用对描述符堆 `Evict` 再 `MakeResident`。
- 打开的堆依赖运行时驻留，以下两项上板核对，任一项不符即说明打开的堆在第一次提交时可能没有驻留：
  - 用户态驱动日志中，`pfnOpenHeapAndResource` 成功之后有一行 `pfnMakeResident`，换算出的分配句柄是打开的那块分配（运行时在打开时驻留它）。
  - 第一次驻留的分页栅栏在首个引用这块分配的提交之前完成：ETW 中这次 `VidMmMakeResident` 返回的 `PagingFenceValue`，早于首个引用它的提交所等待的分页栅栏值；或该提交之前分页队列已经推进到这个值。内核日志在这次提交前后没有页错误。

## 开发板实测

两个架构（ARM64、x64），`RK_D3D12=1 d3d12probe -mem`，缺省等级（当时驱动缺省报核心级）：

- 结果：`RESULT pass=16 fail=0 exit=0`；`mem_resident` 一行 `evict_hr=0x00000000 make_hr=0x00000000 … mismatch=0`。
- 第一次驻留：`pfnMakeResident: 1 objects map to 1 allocations, the request goes through the runtime paging queue pRTPagingQueue[0]=<非空值>, hPagingQueue in D3DDDI_MAKERESIDENT is 0, Flags=0x1`。
- 第一次逐出：`pfnEvict: 1 objects map to 1 allocations, evicted through the runtime core layer, Flags=0x1, kmod is not called`。
- `mem_budget`：两个适配器在子测试前后的读数都相同，两次运行也相同。

| 分组 | `budget` | `usage` |
|---|---|---|
| `local` | 5577662567 | 0 |
| `non_local` | 0 | 0 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-17 | 30.0.1117.130 | 两个架构 `RK_D3D12=1 d3d12probe -mem` 都是 `RESULT pass=16 fail=0 exit=0`；驻留与逐出各经运行时的分页队列与核心层交 1 个分配；`mem_budget` 两个适配器前后都是 `local budget=5577662567 usage=0`、`non_local budget=0 usage=0`；内核日志没有页错误与超时恢复。运行时堆的驻留计数未核对 |
| 2026-11-25 | 30.0.1125.1200 | 满足。两个架构 `RK_D3D12=1 d3d12probe -mem` 都是 `RESULT pass=16 fail=0`，`mem_resident` 的 `evict_hr=0x00000000 make_hr=0x00000000 … mismatch=0`。DxgKrnl ETW：`mem_resident` 的分配在两个适配器上 `ResidencyCount` 依次为 1 → 0 → 1（运行时建堆后驻留、应用逐出、应用驻留），逐出时进程用量 10641408 → 10575872 字节（少 65536），驻留后回到 10641408。kmod 内部的 BO 不受影响：`-qry` 两个架构 `pass=8 fail=0`，与 30.0.1124.1226 相同；`-draw` 两个架构与 x86 `pass=38 fail=0`（30.0.1124.1226 为 30/4，差别来自共享资源的修复） |
