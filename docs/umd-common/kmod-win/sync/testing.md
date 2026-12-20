# 同步的测试

- 文档号：`UMC-KMOD-SYNC`。

## 单元测试

三个测试只注册在 x64 主机档（arm64 交叉档无法运行 meson test），suite `panfrost`，注册在 `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/meson.build`。

| 测试 | 覆盖 |
|---|---|
| `pan_wddm_kmod_vm_sync` | VM 时间线懒建；lock/unlock 点值；op 表的 `bo_wait` 返回失败、不进内核；按 VM 时间线的点 CPU 等的四路（按点等、快路径、TDR 饱和、超时）；快照三件套；VM 毁时栅栏毁（建过才毁）；DEFER 解绑零内核调用；fence 直读的 SEH 保护（不可访问页回 0、进程不死）；打开时的经队列提交（进度值只前进、`RKG_SUB_PRIV` 一条子队列）与队列上的 GPU 等/信号；队列信号包的 `Flags`：排队里没有更大的值时为 0，同一栅栏排过同样的值后（当前值小于要发的值）带 `AllowFenceRewind`，见 `pan_wddm_kmod_vm_sync_test.c` |
| `pan_wddm_kmod_paging` | MAP 后无 CPU 等待回调；分页点记账取 max（更小的后到点不覆盖）；查询对象与值；GPU 等带分页点；值 0 跳过；已完成、TDR 饱和、失败批不记都不重复等；`wait_from_cpu` 超时早退；`bo_wait(…, 0)` 纯读；上下文时间线屏障与诊断函数；BO 让出收回与提交拒绝；打开时的分页点 GPU 等与屏障信号排在组的硬件队列上，屏障信号按记账带 `AllowFenceRewind`；未打开时提交与 GPU 等的结构按改动前的填法重建后整块 `memcmp`（含 336 字节 `RKG_SUB_PRIV`），GPU 信号按二版结构的填法重建后整块 `memcmp`（上下文经广播数组携带、`Flags` 按记账），见 `pan_wddm_kmod_paging_test.c` |
| `pan_wddm_fence_share` | 老函数 `pan_wddm_fence_create` 传给 `D3DKMT` 的结构与改动前逐字相同（整结构 memcmp：`NoGPUAccess=1`、不共享）；可共享的建法多 `Shared` 与 `NtSecuritySharing`（`Flags` 0x83，整结构 memcmp），初值取开发板实测的 0；假函数按电脑实测的系统规则回状态码（`0x82`、`0x02`、`0x81` 建时回 0xC000000D，对象属性为 NULL 或栅栏不可共享时导出回 0xC000000D，`NoGPUAccess` 与建侧不一致时打开回 0xC000000D），只带 `NtSecuritySharing` 的旧填法在这里失败；按 NT 句柄打开的结构字段与 CPU 只读映射；开发板实测的 D3D12 共享栅栏按 `NoGPUAccess=1` 一次打开（句柄 0xC0002180、CPU 映射读到初值 0、GPU 地址 0，按 `=0` 那一次不被调用，销毁交回同一个句柄）；导出时 `D3DKMTShareObjects` 收的对象数、句柄、读写全权与只填 `Length` 的对象属性；不可共享的栅栏导出被拒；三个新增调用各输入一次失败返回并核对日志里的字段与返回码（建失败按开发板实测的 0xC000000D、初值 0）；回调传输下三项都拒绝且原因只写第一次；CPU 信号的结构：按开发板实测的取值（栅栏 0x40004A80、当前值 141、发 228）带 `AllowFenceRewind`，当前值 300 或 TDR 饱和值时 `Flags` 为 0；带名字与安全属性的导出 `Attributes` 恒为 0（`bInheritHandle` 为真也不带 `OBJ_INHERIT`）；已排队值在受理前执行又被倒回时补发；不带标志被拒、重发前记账已变大（假系统在拒绝时把记账改成 500）时登记"到 500"的等待并补发 500，记账没有更大的值时不登记；不带标志的补发被拒时带标志再补发 274 并写原因行；GPU 信号的结构（二版调用）：排 274 后发 228 带 `AllowFenceRewind`，排队里没有更大的值、当前值已到点或 TDR 饱和值时 `Flags` 为 0；建、CPU 信号、CPU 等待、GPU 等待、GPU 信号五个调用各输入一次 0xC000000D，核对失败行的调用名与字段（GPU 信号是二版调用名与广播个数，GPU 等待按开发板实测的两根栅栏与取值），同一状态码第二次不再写、第四次写累计次数，见 `pan_wddm_fence_share_test.c` |

前两个测试都把回调传输的实现文件直接 include 进来，用假运行时回调表；栅栏与分页栅栏的 CPU 映射指向真实内存，直读与 TDR 判定才能读到值，见 `pan_wddm_kmod_vm_sync_test.c`、`pan_wddm_kmod_paging_test.c`。第三个测试把 `pan_wddm_fence.c` 带进 TU，只把 `D3DKMTShareObjects` 与 `D3DKMTOpenSyncObjectFromNtHandle2` 两个 SDK 入口换名成假函数——它们没进传输表，失败返回只能这样输入，见 `pan_wddm_fence_share_test.c`。

运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test
```

结果：`panfrost - mesa:pan_wddm_kmod_vm_sync OK`、`panfrost - mesa:pan_wddm_kmod_paging OK`、`panfrost - mesa:pan_wddm_fence_share OK`。

## 电脑上的重放

桌面自测 `mesa/tests/wddm_sync_test.c` 在电脑的真实 WDDM 适配器上调用本模块的原语（编法写在文件头）。其中 `test_replay_host_signal` 重放一致性测试 `timeline_semaphore.device_host` 的主机信号：

- 适配器：第一块能不带私有数据建 D3DKMT 上下文的适配器。Intel UHD Graphics 770 与 Microsoft Basic Render Driver 可以；打开硬件调度的适配器（例如 NVIDIA）建上下文回 `0xC0000001`，跳过。没有可用的适配器时这一组写 `SKIP`。
- 系统规则：排"等 228、发 274"后，直接调 `D3DKMTSignalSynchronizationObjectFromCpu` 发 228（`Flags` 为 0）回 `0xC000000D`，栅栏停在 141；经 `pan_wddm_fence_signal_from_cpu` 发 228 成功，上下文放行到 274。
- 12 轮：主线程按开发板的顺序在一个上下文上排 24 个提交的 GPU 等待与信号，主机线程逐轮等读操作的点、发主机的点。全部放行，时间线停在 1890。
- 结构断言：主机线程第一次 CPU 信号的 `hDevice` 是建栅栏的设备、`ObjectCount` 为 1、句柄是这根时间线、值 228、调用时当前值 141、`Flags` 为 0x4。

不带 `AllowFenceRewind` 的原语在同一重放里复现开发板的现象：`cpu_signal … value=228 current=141` 之后是 `nt=0xC000000D` 的失败行，之后只剩每 5 秒一行的 `cpu_wait … value=2 current=0`。

`test_replay_gpu_signal` 重放 GPU 信号那一半：同一块适配器上建两个上下文，A 排"等 228、发 274"，B 在 GPU 上发 228：

- 系统规则：直接调一版 `D3DKMTSignalSynchronizationObjectFromGpu` 发 228（结构没有 `Flags`）回 `0xC000000D`，栅栏停在 141。
- 经原语在 B 上发 228：二版调用带 `AllowFenceRewind` 放行，A 的等待满足、继续前进到 274；B 再发 355（排队里没有更大的值，`Flags` 为 0）正常放行，时间线到 355。
- 结构断言：原语第一次 GPU 信号（B 的 228）收到的二版结构 `Flags` 为 0x4、`BroadcastContextCount` 为 1 且广播数组第 0 项是 B 的上下文、调用时当前值 141；A 的 274 与 B 的 355 两次调用的 `Flags` 取决于记账表里的残留值，断言只核对放行与广播数组的上下文。

共享栅栏的参数规则用一个直调 D3DKMT 的探针在电脑上核对：枚举全部适配器，每个适配器建一个设备，按六种 `Flags` 组合（`0x80`、`0x82`、`0x83`、`0x03`、`0x02`、`0x81`）各建一次监视栅栏；建成的分别以 NULL 与只填 `Length` 的对象属性调 `D3DKMTShareObjects`，导出成功的再按 `NoGPUAccess=1` 与 `Flags=0` 各打开一次。只建、导出、打开、销毁同步对象，不提交 GPU 工作。结果写在 [dxgkrnl 的监视栅栏规则](platform.md)。

## 开发板验证

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-10 | 0.0.1010.2233 | 监视栅栏的 CPU 等待在开发板上通过（kmtsmoke 的 SMOKE-14：`wait_from_cpu` 到点，当前值读到） |
| 2026-10-15 | 0.0.1014.1455（wddm）、0.0.1014.1712（disp） | 上下文时间线屏障（引入理由见 [design.md › 上下文时间线屏障](design.md#上下文时间线屏障)）：IDD 消费端 CPU 拷贝读到没画完的帧 |
| 2026-10-23 | 0.0.1023.1254 | `vkcompute` 的三项计算测试全过（栅栏、信号量经 `vk_wddm_sync` 采用本模块原语） |
| 2026-10-30 | 0.0.1030.956 | `clinterop` 的 `extsema` 在两个架构上 PASS：OpenCL 按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 导入 D3D11 运行时建的栅栏，两个方向互发互等 |
| 2026-11-13 | 30.0.1112.2355 | 共享栅栏第一次在开发板上建：OpenCL 一致性测试 `cl_khr_semaphore` 组 18 项失败，驱动日志 18 次 `pan_wddm_fence_create_shared failed: nt=0xC000000D`，当时的建法 `Flags` 为 0x82（不带 `Shared`）。建法改为 0x83 后待复测 |
| 2026-11-17 | 30.0.1117.1405 | `extsema` 两个架构 PASS，OpenCL 一致性测试 `cl_khr_semaphore` 组 27/27，`clprobe -semloop 1000` 前后句柄数差 0；2026-11-13 那一行的"待复测"到此已有读数 |
| 2026-11-26 | 30.0.1126.122 | D3D12 运行时建的共享栅栏（硬件调度关闭）：建成行写 `fence value 0x0` 与 `the runtime did not map a GPU address for this fence`；对它的 NT 句柄直调 `D3DKMTOpenSyncObjectFromNtHandle2`，`NoGPUAccess=1` 回 0、`hSyncObject=0xc0002180`，`NoGPUAccess=0` 回 0xC000000D、`hSyncObject=0x0` |
| 2026-11-27 | 30.0.1127.640 | `vkinterop -ext d3d12` 的 `d3d12_fence` 两个方向 PASS（D3D12 建、Vulkan 导入；Vulkan 建、D3D12 `OpenSharedHandle` 打开）。硬件调度打开时（2026-11-28，30.0.1128.908）同样 PASS |
| 2026-11-30 | 30.0.1130.324 | `vk-<架构>-d3d12.result` 记 `RESULT pass=19 fail=0 partial=0 exit=0`，含 D3D12 子进程建、Vulkan 父进程导入的 `s_d3d12_fence_xproc` |
| 2026-12-04 | 30.0.1204.2212 | `share-interop` 切片通过：ARM64、x64、x86 三个架构的 `clinterop` 各有 `TEST extsema PASS`、`TEST extsema12 PASS`、`TEST extsemaexp PASS`（OpenCL 导入 D3D11 与 D3D12 的栅栏、OpenCL 建可导出信号量由 D3D11 打开），末行都是 `RESULT pass=12 fail=0 skip=19 exit=0`；外部栅栏等待与导出信号量取值的修复随这一包上板 |

共享栅栏的开发板判据是同目录 `board-checks.psd1` 的切片 `UMC-KMOD-SYNC:share-interop`，由 `tools/ci/board-run.ps1` 读取：步骤 `cli` 是 `PerArch`，按板上备好的探针架构（ARM64、x64、x86）各运行一次 `clinterop -loader`，设环境变量 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`，超时 180 秒，并取该步期间的内核日志。`mesa/tests/build-tests.ps1` 的 x86 程序表含 `clinterop`，三个架构都编得出这一份程序（包里有 x86 的 OpenCL 与 D3D12 实体，32 位进程经 ARM64X 垫片装载）。切片写了 `Parts = @('opencl')`：`extsema` 一组要本驱动的 OpenCL 实现，包里没有 `opencl` 部分（`dev` 档缺省不带）时该切片判 `INVALID`，不判 `FAIL`。判据如下，改动判据时同时改那一份文件。

1. `TEST extsema12 PASS`：D3D12 建栅栏、OpenCL 导入，以及 OpenCL 建可导出信号量、D3D12 打开，两个方向都等与发。第二段里 D3D12 在 CPU 上推栅栏值、OpenCL 等这一份导出信号量，判的是"栅栏由两侧驱动的信号量按栅栏等，不按 OpenCL 自己记的状态等"。
2. `TEST extsemaexp PASS`：OpenCL 建可导出信号量，D3D11 的 `ID3D11Device5::OpenSharedFence` 打开它，两个方向都等与发。
3. 内核日志没有 E 级的行，也没有页错误与超时恢复事件。

只记录的读数有两项：末行 `RESULT pass=<n> fail=<m> skip=<k> exit=<e>`；用户态驱动日志的 `pfnCreateFence: fence … created` 一行，写出运行时给不给 D3D12 建的栅栏映射 GPU 地址。`clinterop` 的其余各项不出自本模块，不按它们的失败数判定。

已有的判据：`cl_khr_semaphore` 组单独运行，`Fail` 0，驱动日志里没有 `pan_wddm_fence_create_shared failed`。

TDR 时 dxgkrnl 把被 TDR 上下文的监视栅栏置 UINT64_MAX、已挂的 CPU 等待被立即"满足"，这是系统行为不是本模块的验证项，见 [dxgkrnl 的监视栅栏规则](platform.md)。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module UMC-KMOD-SYNC:share-interop` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/lib/kmod/pan_wddm_fence.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_fence.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites kmod` | `^meson test 退出码 0（明细：[^）]*）$` |
| `share-interop` | 切片 | `UMC-KMOD-SYNC:share-interop` | — |

- `code` 取 [README.md](README.md)"代码位置"表里本项目新增的监视栅栏原语与共享栅栏两个文件，不含单测。`pan_wddm_kmod.c`（VM 时间线与分页栅栏记账）与传输层的 `pan_wddm_xport.h`、`pan_wddm_xport_kmt.c`、`pan_wddm_xport_d3dddi.c` 是 kmod 后端的公共文件，设备与显存、任务提交等模块都改它们，不写进来。`pan_wddm_fence.c` 也写在设备丢失、硬件队列与原生栅栏、Vulkan 的同步等模块的代码位置表里，那些模块改动它时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档的 x64 构建目录）里运行 `kmod` 套件，上面"单元测试"一节的 `pan_wddm_kmod_vm_sync`、`pan_wddm_kmod_paging` 与 `pan_wddm_fence_share` 都在其中；套件里别的单测失败时这一项同样不通过。末行按 `mesa/build.ps1 -Test` 的收尾行写。"电脑上的重放"（`mesa/tests/wddm_sync_test.c`）要电脑上能建 D3DKMT 上下文的真实适配器，结果随适配器而变，本表不写。
- `share-interop` 即"共享栅栏的开发板判据"三条：每个探针架构各运行一次 `clinterop -loader`，离屏，无人值守。切片要包里带 `opencl` 部分，缺这一部分时判 `INVALID`。
