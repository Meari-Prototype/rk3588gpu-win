# D3D12 回调传输的测试

本文件写本模块在电脑上的检查与验证记录。路由表与核心层一侧各项调哪一个回调见 [design.md](design.md)，上板才查得清的项见 [platform.md](platform.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `Fail: 0` 与退出码 0；`panfrost` 套件里的 `pan_wddm_xport_d3dddi` 与 `pan_wddm_xport_d3d12` 两条都通过 |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；改动与新建的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| Vulkan 驱动不变 | `pwsh -File mesa\build.ps1 -Arch arm64 -Src <mesa 工作树> -BuildDir <不带 -D3d12 的构建目录>`，再对 `vulkan_panfrost.dll` 运行 `dumpbin /exports` | 退出码 0；导出名称、序号、序号基与条数逐行与改动前相同；文件大小与各节大小不变 |
| 改动的编译单元 0 警告 | 用 `ninja -C <构建目录> -t commands` 取该目标的原命令，末尾加 `/WX` 另编一遍 | 每个编译单元退出码 0、warning 行数 0 |

- 构建档本身是 `warning_level=1`、`werror=False`，构建日志里没有 warning 不等于 0 警告。查改动过的编译单元时按第四行做：命令的其余参数与构建档逐字相同，只把警告升成错误。改动只在头文件里时，把包含该头文件的编译单元一并纳入。
- `/WX` 覆盖 29 个编译单元：x64 的 `-D3d12` 档 13 个、ARM64 的 `-D3d12` 档 7 个、ARM64 主档 9 个。`pan_wddm_xport.h` 也被 6 个测试单元包含：`pan_wddm_kmod_bo_import_test.c`、`pan_wddm_kmod_paging_test.c`、`pan_wddm_kmod_umdetw_test.c`、`pan_wddm_kmod_vm_sync_test.c`、`pan_wddm_priv_msg_test.c`、`pan_wddm_xport_d3dddi_test.c`。这些单元 `#include` 传输的 `.c`，经它间接包含该头。这 6 个单元不在 29 个之内，原因：该头的改动只有声明，不改变这些单元的代码生成。
- `d3d10_panfrost.c` 与 `pan_wddm_xport_dxcore.c` 同样包含 `pan_wddm_xport.h`，但在这三个构建目录里没有编译，因此不计入 29 个：前者只在 `-D3d10umd` 档编，后者只在非 Windows 的 Linux 来宾档编。
- 构建目录 `b-arm64` 开了 `rusticl`，`mesa\build.ps1` 的 PATH 里没有 `rustc` 时编译失败（`CreateProcess failed`）。运行之前把 `%USERPROFILE%\.cargo\bin` 加进 PATH。

## 单测覆盖什么

`pan_wddm_xport_d3d12`（`pan_wddm_xport_d3d12_test.c`，只在 x64 主机运行）用假设备回调表与假核心层回调表记录收到的首参与参数，覆盖：

- 建设备：`0022`、`0050`、`0062` 三个版本各建一次，上下文里记下的版本与必备四项逐个对上；`0022` 版的表在建硬件队列一项的位置给一个非 0 的值，上下文里必须是 NULL，证明没有读表外内存；建设备一行写出建硬件队列走哪一套。四个版本的结构与成员取自 SDK 头文件 `[SDK: um/d3d12umddi.h:2624-2653、4874-4905、7178-7218、8606-8647]`，前缀里 `pfnAllocateCb` 与 `pfnCreateHwQueueCb` 的偏移在编译期核对。
- 拒绝建设备：`0003` 版（原因行写版本与缺的 `pfnAllocateCb`、`pfnDeallocateCb`）；必备四项逐项为 NULL（原因行写表名、版本与回调名）；版本取 `0x0000`、`0x0004`、`0x0040`、`0x0070`、`0x0100`；核心层回调表、输出参数、设备回调表为 NULL；设备回调表的 15 个必备入口逐项为 NULL，每次只报缺的那一项、同一项第二次只计数。每次都核对一次回调都不发。
- 开发板实测的两张表：核心层 `0062` 表的建拆分页队列为 NULL，设备回调表的建分配与拆分配为 NULL，其余非 NULL。设备照样建成，分配走核心层、分页队列与驻留走设备回调表；核心层其余不调的项（驻留、逐出、让出、收回）置 NULL 也不影响。
- 路由表逐入口：建拆分配走核心层、首参是运行时设备句柄；让出、收回、建拆分页队列、驻留、Escape、GPU 地址映射与经硬件队列提交走设备回调表，首参是运行时设备句柄（Escape 是运行时适配器句柄），收回与驻留的分页队列是调用方结构里的内核分页队列；建上下文在区段内走核心层、首参是区段句柄；建硬件队列在区段结束之后仍以该上下文记下的命令队列句柄调核心层，`hHwContext` 是运行时上下文句柄，指针宽的队列句柄经出参交回；拆上下文以记下的句柄调核心层。核心层里本模块不调的项各给一个计数桩，计数必须为 0。
- 建硬件队列的回退：`0022` 版与核心层 `0062` 表这一项为 NULL 时经设备回调表建，原因行写出版本与 `has no` 或 `has NULL`；上下文未登记（组 id 0、已拆）时拒绝且不调回调。
- 拆硬件队列的两条路：核心层 `pfnCreateHwQueueCb` 建的队列拆入口直接返回成功、一次也不调设备回调表的 `pfnDestroyHwQueueCb`（失败计数 `hwq_destroy_fail_calls` 仍为 0，每设备首拆日志有 `is not destroyed here` 与 `managed by the runtime`）；`pfnCreateHwQueueCb` 缺失时经设备回调表建的旧式队列仍转发，真被拒绝时计数加一。
- 区段：区段外建上下文、主线程持有区段时另一个线程建上下文、区段登记 NULL 句柄，各返回 `STATUS_INVALID_PARAMETER` 且不调运行时，原因行写 `NodeOrdinal`、`EngineAffinity` 与原因；两个区段先后各建一个，拆除各用各的句柄；区段不可嵌套；没有区段时调 `end` 写一行原因后忽略；两个线程各开区段建 20 个，每次的首参与按组 id 记下的句柄都不串。
- 其余拒绝分支：建分配缺分配数组、让出的优先级为 0 与 5（判据在回调传输）、组句柄表满（区段内第 65 个上下文用区段句柄拆掉，回 `STATUS_INSUFFICIENT_RESOURCES`）、拆未登记的上下文、组句柄映射里有而记录表里没有的上下文。
- 返回码折算：`E_OUTOFMEMORY`、`E_INVALIDARG`、`DXGI_ERROR_DEVICE_REMOVED`（`0x887A0005`）、`E_PENDING` 四种返回，核心层一侧五项按本模块的折算，设备回调表一侧四项按回调传输的折算。`0x8007000E` 与 `0x887A0005` 是开发板日志里出现过的原始码。
- 未映射的 `HRESULT` 的日志：同一个码只写第一次，不同的码各写第一次；两个线程同时折算 12 种没出现过的码各 2000 轮，去重表记满 8 项为止、表里的码互不相同；表满之后新出现的码每次都写（不登记），表内的码仍只写第一次。
- 设备回调表一侧的转发：GPU VA 预留的首参与 `hAdapter`、回调为 NULL 时回 `PAN_WDDM_NT_ENTRY_ABSENT`；页表更新在设备回调表缺 `pfnUpdateGpuVirtualAddressCb` 时由回调传输写一行原因并拒绝。
- 建拆：设备的硬件调度状态按设备回调表的硬件队列五项齐全与否取值；两个运行时适配器句柄各得一份地址池；释放 NULL 传输上下文不崩。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | —（未上板） | x64 单测 `Ok: 126`、`Fail: 0`、`Skipped: 1`、退出码 0（与改动前同为 126 条：用例在既有的那一条里扩充，未新增测试条目）；ARM64 构建退出码 0，`rk3588gpu_umd12.dll` 仍为 81,920 字节、导出只有 `OpenAdapter12`（RVA `0x1188`）；改动的编译单元加 `/WX` 重编，x64 十三个、ARM64 的 `-D3d12` 档七个、ARM64 主档九个，退出码 0、0 警告。 |
| 2026-11-06 | —（未上板） | 不带 `-D3d12` 的 ARM64 档（`mesa\build\b-arm64`）编一次：退出码 0；`vulkan_panfrost.dll` 的导出名称、序号与序号基、条数与改动前逐行相同，文件大小 17,843,200 字节不变；1 号导出的 RVA 由 `0xD118` 移到 `0x11CD0`（该导出是 `.text` 里的函数，代码布局变化后位置移动），2、3 号的 RVA 不变。 |
| 2026-11-06 | —（未上板） | 未映射的 `HRESULT` 与 `RK_D3D12_KTCB` 的非法取值按取值分别写：单测输出里 `HRESULT 0x8007000E` 与 `HRESULT 0x887A0005` 各一行，四个非法取值各一行；x64 单测 `Ok: 126`、`Fail: 0`、`Skipped: 1`、退出码 0；ARM64 构建退出码 0，`rk3588gpu_umd12.dll` 仍为 81,920 字节、导出与各节大小逐行不变；改动的两个编译单元加 `/WX` 重编，x64 两个、ARM64 的 `-D3d12` 档一个、ARM64 主档一个，退出码 0、0 警告。 |
| 2026-11-07 | —（未上板） | 按本次配置要用的表判缺项之后的单测：`pan_wddm_xport_d3d12` 输出 `PASS (0 checks failed)`、退出码 0，`meson test` 的 `d3d12` 套件 `Ok: 14 / Fail: 0`；两个架构 `-D3d12` 构建退出码 0，改动的两个编译单元无编译警告（链接 `vulkan_panfrost.dll` 时有一行既有的 `lld-link: warning: ignoring unknown argument '-Wl,-Bsymbolic'`，与本次改动无关）。 |
| 2026-11-07 | 30.0.1107.1908 | 未通过：设备回调表缺两项的错误不再出现；两个架构、`RK_D3D12_KTCB` 设与不设、`RK_D3D12_SHADER_MODELS_6_0_ONLY=1` 都停在建设备第 1 步，原因行为核心层回调表（版本 `0x0062`）的 `pfnCreatePagingQueueCb` 与 `pfnDestroyPagingQueueCb` 为空 |
| 2026-11-09 | 30.0.1109.127 | 通过（建设备路径）：两个架构与 `RK_D3D12_KTCB=1` 每次建设备只有一个 kmod 设备（`using the caller-supplied WDDM kmod device`，没有按 LUID 另开的 `hardware scheduling caps` 行）；分页队列的建、毁与驻留走运行时设备回调，其余 7 项走核心层回调（`core-layer callbacks version 0x0062`）；整窗经回调预留 `[0x100000000, 0x200000000)`，地址堆 `[0x102000000, 0x200000000)`；`unmaps inside the reserved GPU VA … nt=0x00000000`；没有 `hRTPagingQueue is NULL`。这些行由 mesa 写在进程的标准错误输出里，不在用户态驱动日志文件里 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
