# Flush 与等待的测试

## 单元测试

等待路径本身要真屏与内核；栅栏原语的 PC 单测在 kmod 侧，见 [同步的测试](../../../umd-common/kmod-win/sync/testing.md)。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `panfrost - mesa:pan_fence_wait` | 一次等待的判定（`pan_fence_wait.h` 的 `pan_fence_wait_verdict`，`panfrost_fence_finish` 调同一份）：点 0 视为完成；读数到点才算完成；等待回 0 而读数落后于点时不算完成；`-ENODEV`、读数饱和与快照带 `error` 按设备丢失。上下文栅栏的等待取得一次结果之后该做什么（`pan_context_fence_wait_action`）：到点、再等一轮、按失败返回。组故障后的重建调用序列：提交失败记标记、清理与 init 批的等待只按读数（`PAN_CONTEXT_FENCE_WAITER_SUBMITTED_WORK`）、前端的等待按设备丢失返回、重建成功之后的第一份快照带 `error` 而下一份干净。读数取开发板实测：Math 组的栅栏 460161 与 792923、提交 806368，init 批的信号点按"上一点加一" | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test` |
| `panfrost - mesa:pan_fence_sem` | 本进程建的信号量的取点（`pan_fence_sem.h`）：信号推到 `next` 之后加一；等待等 `next - 1`，`next <= 1` 时等第一次信号；按 OpenCL CTS `cl_khr_semaphore` 的调用序列（信号、等待、依赖等待的内核、主机等这次等待完成、下一轮信号）与开发板实测的 `semaphores_reuse` 挂住一组逐轮核对。按句柄导入的信号量由调用方给点；调用方没给取值时，驱动按同一份规则取点（`next`、`next - 1`）。因此单测只有本进程建的信号量这一组，调用方没给取值时的取点由同一份判定覆盖 | 同上 |
| `panfrost - mesa:pan_fence_life` | 快照的同步对象在最后一个引用放掉时做什么（`pan_fence_life.h` 的 `pan_fence_last_ref_action`）：普通提交快照放句柄持有者的引用；信号量与按 NT 句柄导入的栅栏关本地句柄；没有句柄时什么都不做。保留表（`pan_fence_keep`）：同一个快照只占一项、点取较大者；`point <= current` 的项放掉，`all` 时全部放掉；表扩容失败时不加引用。假后端记录每次建、开、关与引用的次数，句柄在操作执行之前被关掉算违规。句柄值取开发板实测：同步对象 0x40001500、导入来源 1911 | 同上 |
| `panfrost - mesa:pan_sync_account` | 跨进程同步与提交收尾的记账（`pan_sync_account.h`），四部分各按一次栅栏与一个命令队列的模型逐组断言：`fence_server_sync` 排等待之前先交出未提交的批次、读到饱和值时不排等待也不交出批次、排等待失败与读到饱和值都记上下文失败；`fence_server_signal` 的 GPU 信号失败时 CPU 先等上下文点到（5 秒上限），超时按组级失败先销毁组再推两条栅栏；提交收尾在提交成功而一次信号失败时仍按已提交记账、为本批的 BO 挂点、已排进 GPU 的 VM 点不再分给下一批；记过失败之后的收尾（重建成功补记复位状态、先销毁组再销毁 tiler heap）。返回码取开发板实测：系统按已排队值拒绝 0xC000000D 记为 -1、设备移除 0xC00002B6 记为 `-ENODEV`、CPU 等待超时 `-ETIMEDOUT`；点取开发板实测的 141、228、274 | 同上 |

## 开发板测试

工具：`mesa/tests/d3d11probe/d3d11probe.exe` 的 `-hang` 模式。它用挂死的片元着色器画一批，Flush 后做一次分配与一次暂存拷贝，再限时轮询设备移除原因 [参考: mesa/tests/d3d11probe/d3d11probe.c:1319-1350]。

### 组故障后的重建（OpenCL）

1. 写一个 OpenCL 内核，把全局缓冲指针加 `0x100000000` 后写入，使组发生页错误、进入 `FATAL_FAULT`；同一进程在同一条命令队列上随后再入队两个正常内核，各自读回。故障内核所在的那一批在故障发生前已经提交成功；随后第一个正常内核的提交才失败并触发重建，这一批作废；第二个正常内核在重建后的组上执行。
2. 打开用户态驱动日志与内核日志运行。
3. 判据：用户态日志依次出现 `Group became unusable, re-initializing context` 与 `panfrost_context_reinit: group …`，不出现 `csf_init_context: init batch fence wait failed (ret=-19 …)`；第一个正常内核的事件报 `CL_OUT_OF_RESOURCES`，第二个正常内核读回正确；内核日志在组销毁之后没有新的页错误行。故障内核那一批的事件状态不作判据。哪一批提交失败、触发重建，以板上用户态驱动日志为准。
4. 若查组状态的调用失败（日志为 `csf_wddm_group_get_state failed`，系统已判设备移除），这次运行不进重建，不能用来判这一项。

### 组级失败时销毁组是否返回

组级失败先调 `D3DKMTDestroyContext` 销毁组，再推栅栏。dxgkrnl 在 `D3DKMTDestroyContext` 里先等这个上下文已交出的作业做完，再调内核驱动。作业被一个永不满足的 GPU 等待扣住时，这些作业还在 dxgkrnl 调度器里、没有交到内核驱动，内核驱动的作业超时杀组管不到它们 [推断]；`D3DKMTDestroyContext` 是作废这些等待后返回，还是一直等，尚未验证。这一项查明它。

1. 一个进程建一个 OpenCL 上下文与命令队列。导入一个对端永不发信号的信号量（例如另一个进程建的 D3D11 共享栅栏或外部信号量，对端进程只建不发信号、保持存活），在这条队列上入队对它的等待（`clEnqueueWaitSemaphoresKHR`），再入队一个正常内核，`clFlush`。
2. 过 10 秒（大于 `TdrDelay` 2 秒加抢占的约 1 秒，也大于内核驱动的作业超时 5 秒），然后计时释放命令队列与上下文（`clReleaseCommandQueue`、`clReleaseContext`），各写一行开始与返回的时刻。打开用户态驱动日志与内核日志。
3. 注意：正常释放路径里 `csf_cleanup_context` 先等上下文栅栏，没有记过提交失败时不等时限；等待一直不返回时进程停在 CPU 等待，而不在 `D3DKMTDestroyContext`。停住时用调试器取提交线程的栈，栈顶在 `D3DKMTDestroyContext`（`pan_wddm_kmod_group_destroy` 之下）时才说明停在销毁组；栈顶在栅栏等待时，这次运行判不了这一项。这时改用一个直接调 D3DKMT 的小程序复现同一顺序：建上下文，`D3DKMTWaitForSynchronizationObjectFromGpu` 等一个永不发信号的栅栏，`D3DKMTSubmitCommand` 交一个作业，过 10 秒后计时调 `D3DKMTDestroyContext`（现有探针没有这一项，需要另行编写）。组级失败真正走到时，用户态日志有 `panfrost: group … stopped (…)` 一行，它在 `D3DKMTDestroyContext` 返回之后才写出。
4. 判据：
   - `D3DKMTDestroyContext` 在 10 秒内返回：dxgkrnl 作废了被扣住的等待。组级失败在调用线程上的停顿上限是 5 秒等待加销毁组的时间，可以去掉设计文档里这条限制。
   - 超过 120 秒仍不返回，栈顶在 `D3DKMTDestroyContext`：dxgkrnl 一直等被扣住的作业。组级失败超时之后提交线程仍会停在销毁组，这条限制成立，需要另行处理（例如销毁组之前先由 CPU 把被等的栅栏推到点，或改用别的停组方式）。
   - 进程退出时是否同样停住另记一行，不作判据。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-13 | `20261013-011441-x4umd` 的 ARM64 DLL | `hang draw + Flush` 一步 1.7 ms 返回，随后轮询判到设备移除，`pass=10 fail=0` |

- 这一项证明 Flush 不在 GPU 挂起时阻塞：等待被挪到后面的 CPU 拷贝。
- 设备移除的判定与上报见 [设备丢失的测试](../device-lost/testing.md)。
