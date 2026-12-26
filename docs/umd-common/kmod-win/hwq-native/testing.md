# 硬件队列的测试

- 文档号：`UMC-KMOD-HWQ`。

本文件写本模块现有的单测、怎么运行、覆盖了什么、没覆盖什么，以及上板核对项。设计见 [design.md](design.md)，结构、返回码与日志行见 [reference.md](reference.md)。

## UMC-KMOD-HWQ-TEST-RUN 怎么运行

单测只在 x64 主机上编译与运行（arm64 交叉档不能跑 `meson test`）。源码树缺省 `mesa\src\mesa-26.0.8`，构建目录缺省 `mesa\build\x64`，已配置的构建目录增量可用：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test
```

结果看 `mesa/build/x64/meson-logs/testlog.txt`。本模块的用例全部在 `panfrost` 套件里，也可只跑一个：

```
meson test -C mesa/build/x64 pan_wddm_kmod_hwq --print-errorlogs
```

最后一次运行的汇总：`Ok: 93  Fail: 0  Skipped: 1`。跳过的用例与硬件队列无关。

## UMC-KMOD-HWQ-TEST-UNIT 单测

### pan_wddm_kmod_hwq_test.c

覆盖共用部分：设备建立时的能力查询、建上下文带 flags、硬件队列随上下文建毁。假传输表（`struct pan_wddm_xport`）记录收到的 `D3DKMT_CREATECONTEXTVIRTUAL` 与 `D3DKMT_CREATEHWQUEUE`，按用例回返回码；Escape 不填输出区（`DEV_QUERY` 全 0 即成功）。用真的 `pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_kmod.c`。

| 用例 | 输入 | 检查 |
|---|---|---|
| 打开（N = 1） | 能力原始值 `0x3`（`HwSchSupported=1`、`HwSchEnabled=1`、`HwSchEnabledByDefault=0`，开发板实测） | 建设备只查一次 `KMTQAITYPE_WDDM_2_7_CAPS`，设备结论为打开；建上下文 `Flags.Value = 0x10`；建一条队列，`hHwContext` 是上下文句柄、`Flags.Value = 0`、私有数据 16 字节 `RKG_HWQ_PRIV`（`Magic`、`Version`、`Flags = 0`、`Priority` 与 `RingSize` 取第一个队列）；记录里的队列句柄、栅栏句柄、CPU 地址、GPU 地址与回填值相同；拆组时先拆队列、后拆上下文，记录被清掉 |
| 打开（组 4107 的 N = 3） | `queue_count = 3`，三条队列都是优先级 1、环长 65536（开发板实测）；三个硬件队列进度栅栏取驱动日志里的第一条与另外两条可区分的值 | 建三条队列，`hHwContext` 都是上下文句柄、`Flags.Value = 0`、私有数据逐条 `RKG_HWQ_PRIV` 且优先级/环长逐条来自参数；记录有 3 条队列，各自的队列句柄、栅栏句柄、CPU 与 GPU 地址正确；没有提交过时信号只在最后一条队列上发一次，不等别的队列 |
| 三条队列的优先级与环长逐条取参数 | 三条队列的优先级 1/2/3、环长 0x10000/0x20000/0x4000 | 三次建队列的私有数据逐条等于对应参数（只取第 0 条时失败） |
| 按 `QueueIndex` 提交 | 开发板组 4107 的一次组提交：`0x1fffdf380+8`（队列 0）、`0x1fffdf540+8`（队列 1）、`0x1fff98000+320`（队列 2）、`0x1fffa8000+1544`（VT，队列 0）、`0x1fff88000+1208`（fragment，队列 1） | 每条流一次队列提交，`hHwQueue` 是流 `QueueIndex` 那条队列；进度值按各队列自己的计数器递增（队列 0：1、2；队列 1：1、2；队列 2：1）；`RKG_SUB_PRIV` 的 `QueueCount = 1`、`Flags = 0`、`LatestFlush = 0`、`QueueIndex`/`StreamAddr`/`StreamSize` 与流相同；`NumPrimaries = 0`、`WrittenPrimaries = NULL` |
| GPU 等待广播 | 两个非 0 值对象（`0x777`/5、`0x778`/9） | 三条队列各收到一次同样的等待包：队列句柄各是自己的，对象与点值相同 |
| GPU 信号汇合 | 信号对象 `0x777`、值 7；此前队列 0/1 各提交到进度 2、队列 2 到 1 | 先在最后一条队列上收到一次等待（对象是队列 0/1 的进度栅栏句柄，值各 2），再收到一次信号（广播队列数 1、队列是最后一条、对象与值正确）；顺序是先等后信号 |
| 系统拒绝一次队列提交 | 队列 1 已到进度 2；一条流 `0x1fff88000+1208`（队列 1），假入口依次返回 `0xC0000002`（`STATUS_NOT_IMPLEMENTED`）与 `0xC000000D`（`STATUS_INVALID_PARAMETER`）。`0xC0000002` 是内核实际返回的码：内核 DDI 入口 `RkgDxgkSubmitCommandToHwQueue`（`driver/hwq.c`）经 `RkgHwqDdiReturn`（`driver/hwq_calc.c`）把所有拒绝都折成这一个码交给 dxgkrnl。`0xC000000D` 是 dxgkrnl 自身核对参数失败时可能返回的码 [推断]。开发板上没有拒绝记录 | 两次提交都返回失败，`HwQueueProgressFenceId` 都是 3，队列 1 的计数器仍是 2，队列 0/2 不变；随后的信号（对象 `0x774`、值 10）在最后一条队列上等队列 1 到 2；之后一次成功的提交仍取 3，计数器到 3，再一次信号等队列 1 到 3 |
| 次选呈现被拒（三队列） | 接上一行：队列 0 已到 2；`pan_wddm_kmod_group_hw_queue_present` 的呈现回调连续两帧回 `0xC0000002`（开发板实测的底层返回码），再一次回 0 | 两帧的回调都收到队列 0 的句柄与 3，计数器保持 2；只读取队列句柄不改计数器；随后的信号（对象 `0x773`）在最后一条队列上等队列 0 到 2，不等到不了的 3；随后队列 0 的提交取到 3；被接受的呈现取 4、计数器到 4，信号改等 4；组号为 0、回调为空、设备为空时不调回调 |
| 拆组逆序 | 三队列的组 | 拆队列的调用顺序是队列 2、1、0，全部拆完再拆上下文，记录被清掉 |
| 建第 3 条队列失败 | 第 3 次 `D3DKMT_CREATEHWQUEUE` 回 `0xC0000022` | 已建的两条按逆序（队列 1、0）拆掉，再拆上下文，返回 `-EACCES`；记录表没有残留；调用前出参填 `0xDEADBEEF`，返回后出参为 0 |
| 记录表满（三队列） | 已有 64 个三队列的组，再建第 65 个 | 第 65 个的三条队列按逆序拆掉，再拆上下文，返回 `-1`，出参为 0；前 64 个记录不受影响，全部拆除后记录表为空 |
| 未打开（系统没开） | 能力原始值 `0x1`（只 `HwSchSupported`）与 `0x0` | 设备结论为未打开；`Flags.Value = 0`，不建队列 |
| 查询失败 | `KMTQAITYPE_WDDM_2_7_CAPS` 回 `0xC0000001` | 按未打开处理；建上下文与未打开相同 |
| 传输没有建队列入口 | 设备结论为打开，`create_hw_queue` 为 NULL（自建假传输） | 按未打开处理：`Flags.Value = 0`，不建队列 |
| 建队列失败（N = 1） | `D3DKMT_CREATEHWQUEUE` 回 `0xC0000022` | 上下文被拆掉，返回 `-EACCES`，出参为 0；记录表没有残留 |
| 建队列时设备移除（N = 1） | `D3DKMT_CREATEHWQUEUE` 回 `0xC00002B6` | 上下文被拆掉，返回 `-ENODEV`，出参为 0；记录表没有残留 |
| 记录表满（N = 1） | 已有 64 个组，再建第 65 个 | 第 65 个的队列与上下文都被拆掉，返回 `-1`，出参为 0；前 64 个记录不受影响 |
| 未打开的提交、GPU 等与 GPU 信号 | 未打开的设备建一个组，提交一条流、等一个对象、发一次信号 | 假 KMT 传输记下的 `D3DKMT_SUBMITCOMMAND`（含 336 字节 `RKG_SUB_PRIV`）、`D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU`、`D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU` 与按改动前填法重建的结构整块 `memcmp` 相同；不走队列（队列提交、队列等待、队列信号的调用数都是 0）；指针字段按记录值对齐，指针目标另行比对 |

未打开与"传输没有建队列入口"两组做整结构比对：按改动前的填法生成 `D3DKMT_CREATECONTEXTVIRTUAL`（含指针字段按记录值对齐、`hContext` 取回填值），与假传输收到的结构 `memcmp` 全等；`RKG_CTX_PRIV` 的 104 字节另做一次 `memcmp`。打开只在比对基准上把 `Flags.Value` 改成 `0x10`，其余字节必须相同。

输入取开发板实测值：适配器句柄 `0x40000100`、设备句柄 `0x40000140`、上下文句柄 `0x40000300`、LUID `0xFB5387`（kmtsmoke 打开适配器、建设备、建上下文后的打印）；硬件队列回填的进度栅栏句柄 `1073742528`、CPU 地址 `0xFFFF9102F2510040`、GPU 地址 `0x800000000040`（驱动日志的建队列行）。组 4107 的第一条队列用驱动日志的进度栅栏句柄 `1073745280`、CPU 地址 `0xFFFF8D847D630080`、GPU 地址 `0x800000000080`，另两条按同一布局给可区分的值（`1073745281`/`0xFFFF8D847D6300C0`/`0x8000000000C0`、`1073745282`/`0xFFFF8D847D630100`/`0x800000000100`）。队列句柄本身没有在板上打印，用设想值；两档未打开的能力值按 SDK 的位定义各输入一遍。

### pan_wddm_xport_d3dddi_test.c

覆盖回调传输本身：建设备、建组、提交、拆组、组句柄映射；还覆盖能力探测与硬件队列五项。假回调表按用例回可编程的 HRESULT，记录的入参结构在写回出参之前留存。

| 用例 | 输入 | 检查 |
|---|---|---|
| 探测得到打开 | 第一次建上下文回 `E_FAIL`（折成 `0xC0000001`），第二次成功 | 一共两次建上下文：`Flags.Value` 依次 `0`、`0x10`；设备结论为打开；建一个队列，`hHwContext` 是运行时上下文句柄、`Flags.Value = 0`、私有数据 16 字节 `RKG_HWQ_PRIV`；提交走 `pfnSubmitCommandToHwQueueCb`（`hHwQueue` 64 位原值、进度值 1、私有数据 336 字节 `RKG_SUB_PRIV`）；GPU 等与信号走队列回调；拆组顺序为队列、上下文 |
| 探测得到未打开 | 第一次建上下文即成功 | 只有一次调用，`Flags.Value = 0`；不建队列；提交、GPU 等与信号仍走 `pfnSubmitCommandCb` 等四个回调 |
| 两次都失败 | 前两次建上下文都回 `E_FAIL` | 返回 `-1`（第一次的错误码）；两次调用的 `Flags.Value` 为 `0`、`0x10`；状态回到未确定；下一次建组重新探测（再两次调用）并成功 |
| 回调缺项 | 五项里 `pfnSubmitSignalSyncObjectsToHwQueueCb` 为 NULL | 建设备后结论即为未打开；建组只有一次调用、`Flags.Value = 0`；不建队列；提交走 `pfnSubmitCommandCb` |
| 呈现取队列 | 打开的设备建组后按运行时上下文 HANDLE 查 | 只读返回队列句柄，不取号；未知句柄与拆组后返回 false |
| 次选呈现被拒 | 呈现回调依次回 `0xC0000002`（次选回调的底层入口 `DxgkSubmitPresentBltToHwQueue` 恒回这个码，开发板实测）、`E_FAIL`、`0xD0000002`（`HRESULT_FROM_NT` 的折法 [推断]）；运行时交给前端的 HRESULT 没有在板上记录，三种各输一遍 | 每次回调都收到 64 位队列句柄与进度值 1，计数器保持 0；随后的提交取到 1；空句柄、未知句柄与空回调不调回调 |
| 次选呈现被接受 | 提交之后呈现回调回 0 | 回调收到 2，计数器到 2；随后的提交取到 3 |
| 回调在登记表锁之外 | 另一线程里的次选呈现回调停住（最多 5 s），回 `0xC0000002`；第一次停住时主线程试取 `rt_devs_lock`，第二次停住时另一线程摘掉设备的登记 | 回调停住期间 `rt_devs_lock` 可取；计数器保持原值；摘登记的线程在回调返回之后才返回，之后按运行时上下文查不到队列；两次回调都是被放行而不是等到超时 |
| 建队列失败 | 建队列回调回成功但不填 `hHwQueue` | 建组返回 `-1`；刚建的上下文被拆掉；记录表没有残留（呈现查不到队列） |
| 并发首次建组 | 两个线程同时建组；第一个线程的 `Flags=0` 调用在假回调里停住 | 状态为探测中时第二个线程不调建上下文（计数仍为 1），在 `hw_sch_lock` 上等结论；放行后一共三次调用，`Flags.Value` 依次 `0`、`0x10`、`0x10`；两个组各建一个队列 |

未打开时的整结构比对在本文件做（验收要点 1）：按改动前的填法重建 `D3DDDICB_CREATECONTEXTVIRTUAL`、`D3DDDICB_SUBMITCOMMAND`、`D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMGPU`、`D3DDDICB_SIGNALSYNCHRONIZATIONOBJECTFROMGPU` 与 `RKG_CTX_PRIV`（104 字节）、`RKG_SUB_PRIV`（336 字节），与假回调记下的结构整块 `memcmp`；指针字段取记录值对齐，指针目标在调用当时拷出后另做一次。打开时同一组用例只在比对基准上把建上下文的 `Flags.Value` 改成 `0x10`，其余字节相同。

### PresentHwq_test.cpp（`d3d10umd_present_hwq`）

覆盖 D3D 用户态驱动呈现时选哪个回调（`src/gallium/frontends/d3d10umd/d3d11/PresentHwq.h` 的 `DxgiHwqCallbackReadable`、`SelectPresentHwqCallback`、`CallbackState` 与 `PathLogDue`）。只包含头文件，不依赖 D3D 运行时；注册在 `src/panfrost/lib/kmod/meson.build`，属 `panfrost` 套件。

| 用例 | 输入 | 检查 |
|---|---|---|
| 接口门槛 | 开发板实测的接口 `0x000b0027`（缺省 WDDM 2.6）、`0x000b000f`（D3D11.1）、`0x000b0010`（WDDM 1.3）；`0x000a0002`（D3D10.1）；门槛两侧 `0x000b0024`～`0x000b0026`；0 与全 1 | 单队列入口自 `0x000b0025` 起读，广播入口自 `0x000b0026` 起读；`0x000b0027` 两项都读，`0x000b000f` 与 `0x000a0002` 都不读 |
| 指针组合 | 接口 `0x000b0027` 下两个指针的四种组合 | 广播非 NULL 时取广播；只有单队列非 NULL 时取单队列；两项都 NULL 时回 `CB_PRESENT_CB`（用 `PresentCb`）；组没有队列记录时四种组合都回 `CB_PRESENT_CB`，原因 `REASON_NO_HW_QUEUE` |
| 路径说明行 | 同一台设备三条路各进入多次；另一台设备 | 每台设备每条路只在第一次返回真，两台设备互不影响 |
| 日志状态 | 门槛以上非 NULL、NULL，门槛以下 | 状态依次为 1、0、2 |

### 其它相关单测

- `pan_wddm_kmod_vm_sync_test.c`：VM 时间线的监视栅栏原语。原有的用例建组时不打开硬件调度（未打开路径，不变）；新增一组打开时的用例，见下表。
- `pan_wddm_kmod_paging_test.c`：分页栅栏的记账与 GPU 侧等待。原有的用例同样只走未打开路径；新增一组打开时的用例。

两组打开时的用例都另建一个设备：把回调传输的表复制一份，只把硬件队列五项换成假入口，再用同一个传输上下文建设备；设备状态直接置为打开。能力探测本身在 `pan_wddm_xport_d3dddi_test.c` 里按 design.md 的规则覆盖（假回调给返回码），这两组不重复。

| 用例 | 文件 | 输入 | 检查 |
|---|---|---|---|
| 经队列提交 | `pan_wddm_kmod_vm_sync_test.c` | 一条流（地址 `0x10000`、24 字节，开发板实测的队列提交 dma）；进度栅栏 CPU 地址指向真内存 | 每条流一次队列提交：`hHwQueue` 是记录里的队列句柄（按 32 位截断），进度值依次为 1、4、5（系统推进到 3 时取 4，系统回到 0 时仍取 5）；`RKG_SUB_PRIV` 的 `Magic`、`Version`、`QueueCount = 1`、`Flags = 0`、`LatestFlush = 0`、`StreamAddr`/`StreamSize` 与流相同；`NumPrimaries = 0`、`WrittenPrimaries = NULL`；未打开的 `pfnSubmitCommandCb` 不调 |
| 队列上的 GPU 等与信号 | `pan_wddm_kmod_vm_sync_test.c` | 两个非 0 值对象（`0x777`/5、`0x778`/9）；信号对象 `0x777`、值 7 | 等待收到 2 个对象与对应点值、队列句柄按 64 位原值传；信号收到的广播队列数为 1、第 0 项是队列句柄、`Flags.Value = 0`、1 个对象；未打开的 `WaitFromGpu` / `SignalFromGpu` 不调；组拆掉后等待改走上下文那一路、队列计数不动 |
| 分页点的 GPU 等 | `pan_wddm_kmod_paging_test.c` | 自建 VM 与 BO，Map 回分页点 12 | 分页栅栏对象 `0x52`、值 12 进队列等待；未打开的 `WaitFromGpu` 不调 |
| 上下文时间线屏障 | `pan_wddm_kmod_paging_test.c` | 屏障栅栏 `0x777`、值 3 | 信号排在队列上（一个广播队列、一个对象、值 3），CPU 等待仍在监视栅栏上（`pfnWaitForSynchronizationObjectFromCpuCb` 加一）；未打开的 `SignalFromGpu` 不调 |

这四组打开时的用例都用 `queue_count = 1` 的组；三条队列的提交路由、等待广播、信号汇合与逆序拆除在 `pan_wddm_kmod_hwq_test.c` 的组 4107 用例里。

未打开的一侧同样有整结构比对，两条路径各一份：`pan_wddm_kmod_hwq_test.c` 在假 KMT 传输上比对 `D3DKMT_SUBMITCOMMAND`、`D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU`、`D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU`；`pan_wddm_kmod_paging_test.c` 在回调传输上比对 `D3DDDICB_SUBMITCOMMAND`（含 336 字节 `RKG_SUB_PRIV`）、`D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMGPU`、`D3DDDICB_SIGNALSYNCHRONIZATIONOBJECTFROMGPU`。两者都把结构按改动前的填法重建后整块 `memcmp`，指针字段取记录值对齐，指针目标另行比对。

这四组用例的队列句柄取设想值 `0x51`（开发板日志没有打印用户态的队列句柄）；假入口交出的 64 位句柄带非 0 高 32 位（`0xFFFF910200000051`），用来证明记录与传递不截断。进度栅栏的句柄 `1073742528`、CPU 地址 `0xFFFF9102F2510040`、GPU 地址 `0x800000000040` 与进度值从 1 起是开发板实测（驱动日志的建队列与队列提交行）。

## UMC-KMOD-HWQ-TEST-GAP 没有覆盖的

| 项 | 原因 |
|---|---|
| 经硬件队列提交、GPU 侧等待与信号在真实内核上的行为 | 主机没有硬件队列对象；单测用假传输核对结构、顺序与进度值，真实推进与乱序完成只能上板核对 |
| 三条队列并行时 PanVK 子队列之间的前向等待 | 需要真内核与真固件；主机单测只核对提交按 `QueueIndex` 路由、等待广播、信号汇合，跨子队列的推进只能上板核对 |
| 在一条队列上等另一条队列的进度栅栏（信号前的汇合等待） | 系统是否接受这种对象与队列的组合没有在开发板上跑过，见 design.md 的"依据与未确认项" |
| 队列上的 GPU 等与信号的排序与完成 | 同上一行；内核没有实现这两个 DDI，见 design.md 的"依据与未确认项" |
| 探测在真实 D3D 运行时下的结论 | 主机单测用假回调给返回码；真实运行时是否接受带 `HwQueueSupported` 的上下文只能上板核对 |
| 呈现经队列回调 | 在 D3D 用户态驱动前端，主机单测没有 D3D 运行时；选哪个回调由 `d3d10umd_present_hwq`（`PresentHwq.h` 的 `SelectPresentHwqCallback`）覆盖，回调结构的填法、运行时的返回码与回退只能上板核对。kmod 一侧的取号、调用与存回计数器由上面的"次选呈现被拒"各组覆盖 |
| 进度栅栏值单调递增、乱序完成 | 需要真内核推进栅栏，主机上没有硬件队列对象 |
| 记录表满之后继续建组 | 表满的第 65 个已覆盖；满表后不拆除已有组再建新组的行为没有单独用例 |
| 多线程同时建组、拆组与提交 | 并发首次建组（探测中另一个线程等结论）有用例；拆组与提交同时进行没有用例，并发约定见 design.md 的"并发与加锁" |

## UMC-KMOD-HWQ-TEST-BOARD 上板核对项

本模块的改动只在系统打开硬件调度时生效；未打开时应与改动前相同。上板时按下列项判读，取值与日志行见 [reference.md](reference.md#UMC-KMOD-HWQ-REF-LOG%20日志行)。

| 条件 | 核对 |
|---|---|
| `HwSch` 不设 | Vulkan 三架构、`d3d11probe -clear`、`d3d9probe -clear`、`clprobe -loader` 各通过一次；日志里 `HwSchEnabled=0`，建上下文不带 `HwQueueSupported`，没有建队列行 |
| `HwSch = 1` | 设备日志有 `hardware scheduling caps: ... HwSchEnabled=1`；dwm 的上下文带 `HwQueueSupported` 建成；每个组按基础队列数建 N 条 `D3DKMT_CREATEHWQUEUE`（PanVK 3 条、D3D 与 OpenCL 1 条），日志的 `queue 0..N-1` 优先级与环长逐条对参数；拆除按逆序拆队列、再拆上下文；60 秒内没有 `0x117`、`0x116` |
| `HwSch = 2`（一次性打开，驱动加载时写回 0，本次加载内声明并启用硬件调度） | `vkgfx` 三架构 `pass=6`、`vkcompute` 两架构 `pass=3`、`clprobe -loader` ARM64 与 x86 `pass=6`、`d3d11probe` 缺省 `pass=8`；内核日志没有 `job timeout`，没有持续超过 1 s 的 `stall kick`；每个 Vulkan 组的日志有 3 条 `queue 3/4/5 added (hw queue)`（基础队列 0..2 之后的 3 个号），一次提交的 5 条流按 `queue_index` 分到三条队列，进度值按队列各自递增 |
| `HwSch = 2`，失败现象（用于识别旧实现） | 组里只有一条硬件队列（CS = 基础队列数），一次提交的 8 个包全在同一个 CS 上；第 7 个包停在流内的 `SYNC_WAIT`，第 8 个包不开始；固件反复 `stall kick ... firmware re-evaluates SYNC_WAIT`，5 s 后 `job timeout ... killing the group`；用户态先报设备丢失 |
| `HwSch = 2` 再回到关闭 | 重启 GPU 设备后同一组探针结果与 `HwSch` 不设时相同；提交、等待、信号与拆除的调用与改动前相同 |
| `HwSch = 1`，队列建失败 | 日志有 `hw queue create failed (nt=..., hcontext=..., queue i of N, priority=..., ring=..., private=16 bytes); the i queue(s) already created and the context are destroyed`，随后该组不存在；同一原因只出现一次全文，设备拆除时汇总计数 |
| `HwSch = 1`，经队列提交与等待 | 上层每次提交在驱动日志里按流各出现一条队列提交行，`queue index` 是流的 `QueueIndex`，每条队列的进度值从 1 起各自加一；没有 `submit to hw queue failed` 与 `wait/signal/join on hw queue failed` 行；应用栅栏、VM 时间线与分页点的 GPU 等广播到组里的每条队列；60 秒内没有 `0x117`、`0x116` |
| `HwSch = 1`，提交与拆组并发 | 记录已被删掉时日志有 `submit to hw queue failed: the group has no hardware queue at that index (...)`，同一原因只有一行全文 |
| `HwSch = 2`，BitBlt 交换链（`d3d11probe -window 600 1`，会话 1） | `RESULT pass=7 fail=0`；应用 `Present` 回 `S_OK`，不是 `0x087a0001`；用户态驱动日志有 `Present path blt: ... cb=dxgi.SubmitPresentToHwQueue (hardware queue callback selected)`，`queue` 非 0，`interface=0x000b0027`；`Present path flip` / `Present path comp` 行同样写 `table=dxgi` |
| `HwSch` 不设，同一程序 | 7 项全过；`Present path` 行写 `cb=PresentCb (hardware scheduling off: the group has no hardware queue)`、`queue=0000000000000000` |
| `HwSch = 1`，D3D11 窗口程序在会话 1 连续呈现约 600 帧 | 走次选回调时每条呈现路径只有一行 `Present(hwq) <flip/blt/comp> FAILED #1: cb=dxgi.SubmitPresentBltToHwQueue hr=0x...; falling back to pfnPresentCb`；呈现期间与之后没有 `D3DKMTWaitForSynchronizationObjectFromCpu failed`、`pan_wddm_fence: CPU wait stopped`、`pan_wddm_fence: join on hw queue failed`、`pan_wddm_kmod: submit to hw queue failed` 行；画面正常 |
| `HwSch` 删除后重启 | 回到第一行的状态；没有硬件队列相关日志 |

判读用户态驱动日志时逐份读取完整内容：程序仍在运行时日志文件被占用，读取会失败；读取失败的文件要写明，不能沿用上一份文件的内容计数。

驱动包生成步骤见[驱动包构建](../../../install/package/build/README.md)；本文件不重复。

## UMC-KMOD-HWQ-TEST-SLICE 开发板切片

切片 `UMC-KMOD-HWQ:hwsch-on`（判据文件 `board-checks.psd1`）从开发板的当前状态运行：不改开关、不重启，两个探针都离屏，无人值守。

1. 前提：`vkgfx`（ARM64，从电脑上的探针产物目录传到板上）的能力查询行报 `HwSchEnabled=1`。`HwSch` 缺省为 1，是否启用由系统定；读不到这一值（系统没有打开，或板上把 `HwSch` 显式写成 0）时整片判 INVALID，后面的步骤不运行。
2. D3D 一路的探测：`d3d11probe` 缺省运行一次，末行 `fail=0`；程序输出里有 `pan_wddm_kmod: hardware scheduling enabled for device … (Flags=0 was refused with 0xC0000001, the retry with HwQueueSupported succeeded)`，即系统拒绝不带 `HwQueueSupported` 的上下文时，运行时回的 HRESULT 经 `rt_hr_to_nt` 折成 `0xC0000001`。折成别的码时探测不重试、建组失败，`D3DKMTCreateContextVirtual(group) failed (nt=…)` 一行写出那个码，判 FAIL。另判没有探测失败、建队列失败、队列提交失败与队列上的等待、信号、汇合失败的行。第一次被拒的那一行（`context create with Flags=0x0 … returned nt=…`）只记录。
3. Vulkan 一路的跨队列汇合：`vkgfx` 末行 `fail=0`、没有 `TEST … FAIL`；内核日志有 `ddi: create context … (wddm group <n>) on device … queues 3 qs …`（PanVK 的组三条队列；硬件调度下运行时经带 `HwQueueSupported` 的 `CreateContext` 建组，不经 `DxgkDdiCreateHwContext`，开发板实测 30.26.1212.1519）。图形提交的流落在队列 0 与 1，GPU 信号之前在最后一条队列上等前两条队列的进度栅栏（`pan_wddm_fence.c` 的汇合一步）；系统受理时没有 `pan_wddm_fence: join on hw queue failed`，也没有队列上的等待、信号与提交失败的行。两步的内核日志都没有 E 级行、页错误与超时恢复。

汇合一步受理时不写行，只有失败时写一行，所以第 3 条判的是"三条队列的组提交了图形工作、做了 GPU 信号，且没有失败行"。三条队列乱序完成时进度值不回退一项仍只能读内核日志的进度栅栏行，切片不判。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module UMC-KMOD-HWQ:hwsch-on`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_fence.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c`、`mesa:src/gallium/frontends/d3d10umd/d3d11/PresentHwq.h` | — |
| `hwsch-on` | 切片 | `UMC-KMOD-HWQ:hwsch-on` | — |

- `code` 取建上下文与探测、建队列与提交、队列上的等待与信号、回调传输与呈现选回调四处。`pan_wddm_fence.c` 也在[同步](../sync/testing.md)判据表的 `源码` 行里，两个模块改它时彼此的读数都变旧；能力查询所在的 `pan_wddm_kmod.c` 是设备与显存等模块共用的大文件，不写进来。
- 本表暂不列 `L2` 行：单测在 mesa 的 x64 构建目录里运行，命令见"怎么运行"一节。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-03 | 0.0.1103.242（每个组的每条子队列各建一条硬件队列） | `HwSch` 不设：`vkgfx` 三架构、`vkcompute` 两架构、`clprobe -loader` ARM64 与 x86、`d3d11probe` 缺省全部通过。`HwSch = 2`：`vkcompute` 两架构 `pass=3`、`d3d11probe` 缺省 `pass=8`；`clprobe -loader`（ARM64）建两个各带一条硬件队列的组，系统同时挂起两组后，内核驱动的固件优先级重排 20 个请求都没有确认，判引擎故障、整卡复位，原因在内核驱动，见[优先级档位](../../../kmd/hw-scheduling/priority-bands/README.md)；`vkgfx` 未测到。另见：重启 GPU 设备之后 x86 `clprobe -loader` 在建好上下文与队列后停住（与是否打开硬件调度、是否启用虚拟显示器无关；开机后第一次运行通过） |
| 2026-11-14 | 30.0.1114.907、30.0.1114.1043 | `HwSch` = 2：`d3d11probe -window 600 1` 的 `window_frames` 失败（Blt 模型交出 600 帧，屏幕取色仍是窗口初始的深灰 `64,64,64`），`win_flip_seq`、`win_flip_disc` 通过；控制台有 `hardware scheduling enabled for device`，没有一行 `Present(hwq)`，也没有 CPU 等待失败、等待停止、汇合失败与队列提交失败的行；两个包相同。不设 `HwSch`：7 项全过。补充判读：打开时 Blt 窗口的 600 次 `Present` 都返回 `0x087a0001`（`DXGI_STATUS_OCCLUDED`），不打开时都是 `0x00000000`；内核日志里应用的上下文带 `HwQueueSupported` 建成、建了硬件队列、拷贝程序登记成功，但没有一帧 Blt 类 `Present`。5 份用户态驱动日志中 3 份读取失败（文件被占用），计数沿用了上一份文件；"`both ... NULL`"一行没有计入。因此"没有一行 `Present(hwq)`"不能作为结论。 |
| 2026-11-14 | 30.0.1114.1221（Blt 路改用 DXGI 回调表的硬件队列呈现回调） | 不通过，原因在内核驱动。`HwSch` = 2：用户态驱动日志有 `Present path blt: … cb=dxgi.SubmitPresentToHwQueue (hardware queue callback selected) … queue=<非 0> table=dxgi interface=0x000b0027`，dwm 的合成路写 `cb=PresentCb … table=device`；CPU 等待失败、等待停止、汇合失败与队列提交失败的行为 0。帧到了内核驱动的 `DdiPresent`（`Present #1 (blt/fill gpu copy) … STATUS_SUCCESS`），随后这份 DMA 交给应用的硬件队列，被内核的提交核对拒绝（`private 336 bytes … priv flags 2 … STATUS_INVALID_PARAMETER`），见[硬件队列提交](../../../kmd/hw-scheduling/hwq-submit/testing.md)。`d3d11probe -window 600 1` 卡在第一次 `Present`，213 s 后超时（`exit=4`）。不设 `HwSch` 一项没有测成：GPU 设备在前一项之后停在 `Stopped`。全部 5 份用户态驱动日志都读成功 |
