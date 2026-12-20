# 让出与收回的测试

本文件写应用级让出与收回在电脑上的单测与上板时要核对的项。接口见 [reference.md](reference.md)，设计见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-MEM-RES (object)` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| kmod 的 BO 状态位 | 同上 | `panfrost - mesa:pan_wddm_kmod_paging` 一行 `OK`；第 17 组用例核对只改状态的两个入口 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| Vulkan 主档 | `pwsh -NoProfile -File mesa\build.ps1 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；`vulkan_panfrost.dll` 的导出与基线逐行相同 |

单测（`tests/d3d12_residency_test.c`）经 `d3d12_ddi_area_memory` 装好 memory 一区的九个入口，用假后端与假运行时的核心层分配、住留、逐出、让出、收回回调建出一个设备与三个堆（第三个堆 CPU 能映射；第二个堆上带一个提交缓冲）。分配句柄与运行时堆资源句柄取开发板实测的形状（见下面“真实输入”一组）。

## 单测的用例

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | memory 一区的九个入口非空；两个让出与收回入口指向 `d3d12_residency_offer` 与 `d3d12_residency_reclaim` |
| 让出的优先级 | `Priority` 取 0（`NONE`）与 5 回 `E_INVALIDARG`、不调核心层；1～4 接受，优先级原样交给核心层 |
| 让出的对象 | 两个堆交两个分配（`0x40000740`、`0x40000741`）；资源与它的堆同时出现只交一次；空描述、空数组、不认识的对象类型、空句柄、没建出的堆 |
| 让出的映射计数 | 还在映射的堆回 `E_INVALIDARG`，日志写出 `map count=1` |
| 让出后的映射 | 让出成功之后 `pfnMapHeap` 回 `E_INVALIDARG`；收回成功之后可以重新映射 |
| 让出的回调结果 | 核心层回调取 `S_OK`、`E_PENDING`、`E_OUTOFMEMORY`、`DXGI_ERROR_DEVICE_REMOVED`；`S_OK` 让出成功；其余按失败处理，堆不算已让出，刚让出的 BO 按 `memory:reclaim` 回滚；回调表缺 `pfnOfferAllocationsCb` 时回 `E_FAIL` |
| 收回的输出 | `S_OK` 与 `E_PENDING` 的栅栏值、`WaitMask`（0 与 1）；`pDiscarded` 逐对象回填：两个分配一真一假，三个堆按真、假、真混合；资源与它的堆同时出现时两个对象得到同一个结果；失败时栅栏值、等待位与 `pDiscarded` 都不变 |
| 收回的状态 | 受理之后两个堆都不再算已让出；失败之后仍算已让出，并写出一行原因 |
| 收回的参数 | `NumAdapters` 取 0、1、2；`NumObjects` 取 0；描述为空、分页队列为空、栅栏值输出为空、`pDiscarded` 为空、对象数组为空、不认识的对象类型；回调表缺 `pfnReclaimAllocations2Cb` 时返回 `E_FAIL` |
| 收回部分失败 | 三个堆让出之后收回，第二个堆清不掉已让出位：其余两个清掉，栅栏值与 `pDiscarded` 按原样写出，回 `E_FAIL` 并写出失败个数与第一个失败的堆（单测 `D12-MEM-RES (object)`） |
| 真实输入 | 分配句柄形状 `hAllocation=0x40000740`（第二个、第三个按调用次序 `0x40000741`、`0x40000742`）；设备用 `Interface=0x000c0050`、`Version=0x006e0000`；三个堆资源句柄取 `0x40000741`、`0x40000743`、`0x40000745`；运行时队列句柄取一个非空哨兵（开发板未记录该项的实测取值） |
| kmod 的 BO 状态位 | `pan_wddm_kmod_paging_test.c` 第 17 组：带映射让出先丢 `Lock2`、重复让出回 `ALREADY`、已让出的 BO 进批次被拒、收回清位且不记 VM 分页点、收回后同一提交仍然发出、空参数返回失败并写原因 |

- 参数结构与核心层结构的尺寸、字段位移用编译期断言核对：`D3D12DDIARG_OFFERRESOURCES` 的三个字段、`D3D12DDIARG_RECLAIMRESOURCES_0001` 的七个字段、`D3D12DDICB_OFFERALLOCATIONS` 与 `D3D12DDICB_RECLAIMALLOCATIONS2`。
- 枚举按“未定”“未指定”的取值输入：`D3DDDI_OFFER_PRIORITY_NONE` 单独一遍。
- 日志行只在第一次触发时写全文，用例在每组开头清日志与假回调的记录，逐组核对原因行。

## 开发板上的检查

设备建成之后，让出与收回入口在开发板上可用：`d3d12probe -mem` 的让出与收回子测试在设备建成后运行。建设备失败时运行时停在函数表的桩上（[设备创建与销毁](../../loading/device/README.md)），不调用任何内存入口，上板只核对建设备路径不受本模块影响。

`d3d12probe -mem` 的让出与收回子测试在设备建成之后运行（`D12-DXIL` 之后）。判据：

- 让出之后同一块堆的 `MapHeap` 回 `E_INVALIDARG`，收回之后重新可映射。
- 收回的 `pDiscarded` 与文件内容一致：丢弃时按无效处理，完好时读回内容不变。
- 用户态驱动日志里第一次让出与第一次收回各有一行，说明走的是运行时的核心层回调、kmod 只改 BO 状态；收回那行的分页队列句柄非空。
- 内核日志没有页错误与超时恢复。
- kmod 的分页点不因收回而前进：D3D12 的收回栅栏属于运行时分页队列。
