# 设备丢失的设计

本文件写检测链怎样接起来、为什么加粘滞位与补查栅栏、重建失败之后怎么办、映射失败时怎么办，以及几处取舍。

## 检测链

1. 置位。只有两条路：
   - 提交、GPU 等或 GPU 信号失败后，`csf_check_ctx_state_and_reinit`（`pan_csf.c`）查组状态：查不到组状态记未知复位；组还能用记无复位；组含致命故障或超时按有无罪标记记有罪或无罪复位。
   - 等栅栏得到设备丢失时，`panfrost_fence_finish`（`pan_fence.c`）记未知复位，且只在当前是无复位时才写，不覆盖更高级别。
2. 读取。`get_device_reset_status`（`pan_csf.c`）返回当前值并把状态清回无复位。
3. 发现。检查点（`State.h`）先（可选）查一次栅栏，再读复位状态；读到非无复位就上报。
4. 上报。检查点置粘滞位，写一行含检查点名的日志，经 `pfnSetErrorCb` 上报设备移除。

- 组状态查不到时按未知复位处理：TDR 之后这个查询本身会失败，不能因此当成设备还好。
- 组故障、VM 还能用而设备完好时重建上下文，不判整卡丢失；设备已被系统置成错误态时不重建，按设备丢失上报（见"组故障与设备置错"一节）。

## 组故障与设备置错

页错误之后系统对原设备做的事，与本驱动在组状态带回致命故障时怎么办，是两条并行的规则：

- 系统一侧：驱动上报的页错误不带 `ADAPTER_RESET_REQUIRED`、`ENGINE_RESET_REQUIRED`、`FATAL_HARDWARE_ERROR`（`docs/kmd/recovery/page-faults/design.md`），没有 TDR，也没有整卡复位；但系统还是把出事的这个 D3DKMT 设备置成了错误态。系统约定是 `DXGK_INTERRUPT_DMA_PAGE_FAULTED` "should be raised when a GPU encounters an error condition that requires OS to perform a recovery action, such as putting the running packet device in error or resetting the GPU" [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\ne-d3dkmddi-_dxgk_interrupt_type.md:89-91]，图形内核收到后 "initiates an engine reset on the faulting engine and puts the faulty context/device in error" [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\access-to-non-resident-allocation.md 第 20 行附近]（原文写 "context/device"，没有写清是哪一级）。错误态挂在 D3DKMT 设备上：用户态此后在该设备上的提交回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（0xC01E0200，"GPU exception is detected on the given device. The device is not able to be scheduled." [SDK: shared/ntstatus.h:17574-17580]）。开发板实测：组页故障那一笔之后，`D3DKMTSubmitCommand` 回 0xC01E0200，设备句柄上没有调用回 `STATUS_DEVICE_REMOVED`，也没有 TDR 行；重建上下文里的建组在内核返回成功，系统层回 `0xC0000017`，重建失败。
- 驱动一侧：组状态带回致命故障或超时时，先按下面的次序判定（判定次序是 `pan_csf_lost_plan.h` 的纯函数，单测 `pan_csf_lost_plan` 逐行锁住）：
  1. 组状态不带致命故障与超时：上下文还能用，不重建（无复位）。设备状态的查询只在组真故障时发生。
  2. VM 不可用而设备已移除：按未知复位上报（`kernel-device-removed`），不重建。
  3. VM 可用而设备已被系统置错（`pan_kmod_dev_query_removed` 为真，wddm 后端的移除与置错共用这一个粘滞位）：按有罪或无罪上报（原因串 `kernel-device-in-error`），写一行 `Group became unusable and the system put the kernel device in the error state: the context is not re-initialized (the device is lost)`，不重建。重建建不进去：开发板实测建组回 `0xC0000017`。
  4. 其余（组故障、设备完好）：重建上下文。组故障而设备没有被置错时重建的语义保留：那是 Linux panthor 与本驱动硬件调度路径共有的行为。
- 设备是否丢失读 `pan_kmod_dev_query_removed`。wddm 后端在设备尚未被记成移除或置错时会为这次查询发一次 Escape（`pan_wddm_kmod_util.c` 的 `pan_wddm_kmod_dev_probe_removed`）；设备已被记成移除或置错时只读粘滞位，不发调用。查询发生在组故障之后的检查点（提交失败路径），不在提交的热路径上。
- 置错误态的那一次（`pan_wddm_kmod_util.c` 的 `pan_wddm_kmod_note_nt` 第一次收到 0xC01E0200），驱动经 `D3DKMTGetDeviceState` 补读一次设备状态并把读数接在原有那行之后：按 `D3DKMT_DEVICESTATE_EXECUTION`（期望 `D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT` = 7 [SDK: shared/d3dkmthk.h:4353-4364]）与 `D3DKMT_DEVICESTATE_PAGE_FAULT`（`PageFaultFlags`、`FaultErrorCode`、`FaultedVirtualAddress` [SDK: shared/d3dkmthk.h:4406-4414]）各查一次 [SDK: shared/d3dkmthk.h:5949]。查询按 `hDevice` 发，错误态挂在 D3DKMT 设备上 [推断]。导出缺失或查询失败写一行原因，不影响处置。这是"之后还能不能救回这台设备"的数据。

设备丢失之后同一进程能不能恢复，还没有定，候选三支待开发板数据回来后选（读数来自探针 `-groupfault` 的 `newctx` 一步）：

| 候选 | 做法 | 判定条件 |
|---|---|---|
| A | rusticl 在设备丢失后重建 screen 与 kmod 设备，新建的 `cl_context` 用新设备 | `newctx` 失败（新建的上下文用回旧设备），且 `kmtsmoke` 类测试证明同一进程新建的 D3DKMT 设备能建上下文并提交 |
| B | 内核对能隔离到单个组的页错误不让系统置错设备（上报方式另定） | 要先补参考：WDDM 是否允许不报 `DMA_PAGE_FAULTED`、HLK 是否检查；没有参考不选 |
| C | 维持现状（与 D3D 一致：设备丢失后由应用重建） | `newctx` 已经成功（新建的 `cl_context` 不受旧设备影响），或接受 OpenCL 在故障进程里不可恢复 |

## 为什么用粘滞位

- 上报只做一次：之后各入口按丢失后的路径处理，不再提交、不再上报。
- D3D 的 DDI 对同一设备是串行调用的，驱动没有声明可并发调用。因此一个普通布尔就够。
- 软屏没有复位状态钩子，检查点直接跳过，永不判丢。

## 检查点为什么补查栅栏

- 映射、非事件查询与 CPU 拷贝内部的等待经过 BO 等待。BO 等待得到设备丢失时只放行，不置复位状态。
- 当 TDR 之后不再有提交失败时，只看复位状态无法判到设备丢失。因此检查点在允许提交的入口先冲一次批取最后提交点的快照，再用超时 0 查一次栅栏，把 `-ENODEV` 补成复位状态。
- 查不是等：超时 0 只读值，不阻塞。
- 只有允许提交的检查点才补查：Map 的丢弃式与不覆盖写是热路径，查询没冲过时不补查。

## 重建

- 重建 = 清理 + 初始化（`pan_context.c` 的 `panfrost_context_reinit`）。
- 本上下文栅栏的等待分两类（`pan_fence_wait.h` 的 `pan_context_fence_waiter`）。前端与读回的等待见到"记过提交失败"的标记就报设备丢失：失败的那一批从未执行，当前点可能是上一次已到点的值。驱动自己等已经交到 GPU 的工作时只看栅栏读数（`panfrost_wait_context_submitted`）：拆上下文之前等最后一次成功提交的点，重建时等新组的 init 批。标记仍由下一份栅栏快照带走，重建不清它。
- 清理先等最后一次成功提交的点；记过提交失败时只等 5 秒（组故障时栅栏可能要等 TDR 才动），等不到也继续拆（`pan_csf.c` 的 `csf_cleanup_context`）。
- 建上下文（含重建）的失败路径放掉 OOM 处理程序的两块缓冲与其余 BO，并把组句柄、heap 句柄与 BO 指针清零（`csf_release_context_objects`）；init 批已经交出而等它失败时，init 命令流的 BO 留到销毁上下文时放（GPU 可能仍在读它）。
- 重建失败不杀进程：`is_init` 留假当"已丢失"标记。
- 已丢失时建批、打包 tiler 描述符、发绘制状态、交批都早退，不读已释放的 BO、不向已毁的组提交（`csf_ctx_is_lost`）。
- 故障注入开关 `PAN_WDDM_TEST_FAIL_REINIT`：取 `1` 或 `2` 时，进程内第一次提交成功后按真实的提交失败走一遍（经 `panfrost_context_note_failed_submit` 记失败，置 GUILTY，再重建），因为板上正常流程进不了重建。`1` 另让重建按失败处理，复现上下文丢失；`2` 的重建正常进行，复现"提交失败之后重建成功"。

## 丢失之后

- 不再提交：提交只会被设备移除拒掉（`Device.cpp` 的 Flush 检查点）。
- 拆设备不再冲批，正常拆屏；新建的设备采用全新路径，不受影响（`Device.cpp` 的 DestroyDevice）。
- 查询按已完成返回，应用不会在轮询里转不停；Present 返回设备移除；映射按原样提供（`Query.cpp`、`DxgiFns.cpp`、`Resource.cpp`）。
- 丢失后新排进的批不提交也不清理，占着的缓冲与资源引用留到进程退出。

## 映射失败

当设备被移除后，内核对新建分配与映射到 CPU 都返回 `STATUS_DEVICE_REMOVED`（`0xC00002B6`）。AFBC 与 AFRC 布局的纹理无法直接映射，`panfrost_ptr_map`（`pan_resource.c`）须先创建一份线性暂存资源，因此在这一步失败。当映射路径对失败断言时，宿主进程会退出。因此，映射路径上的失败一律使映射返回 NULL，进程继续运行。

- 返回 NULL 的失败点：传输对象无法分配；暂存资源无法创建；暂存资源或资源自身的 BO 无法映射到 CPU；分块布局的 CPU 中转缓冲无法分配。
- 清理：释放暂存资源、资源引用与传输对象，把传出的传输对象置空。调用方据此不再 unmap，也不保留失败的传输对象。
- 日志：每个原因在进程内第一次出现时写一行，写出资源、分配句柄、D3D 资源句柄、格式、布局、映射范围、字节数、返回码与设备是否已被移除；之后仅计数。行的格式见 [reference.md](reference.md)。
- 上报：前端的 `ResourceMap` 经 `MapFailed`（`Resource.cpp`）检查设备丢失：已丢失时上报 `D3DDDIERR_DEVICEREMOVED`，未丢失时返回 `E_FAIL`。`ResourceCopyRegion` 经 `util_resource_copy_region` 拷贝，映射失败时该函数写一行日志并跳过这次拷贝，设备丢失由下一个检查点上报。
- 带最小值与最大值缓存的索引缓冲拒绝直接、持久的写映射，同样返回 NULL 并写一行原因。

## 依赖的原因

判丢的两条路都要从别的模块取信号：一条查组状态，一条取等栅栏的返回值。组状态的查询未定型时，检查点没有可读的复位状态。当 `panfrost_fence_finish` 不把丢失作为返回值传给前端时，检查点在 Flush 等入口只能看到已完成的结果。本模块依赖 `D3D-GAL-PANF`（组状态查询）与 `D3D-GAL-FLUSH`（`panfrost_fence_finish` 的返回值把丢失传上来）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只在两条路置复位状态 | 其余失败路径无法取得可信的丢失信号，置位会误报丢失。因此只有查组状态与等栅栏两条路置位。 | 每次内核调用失败都置位 | `csf_check_ctx_state_and_reinit`、`panfrost_fence_finish` |
| 读完即清零 | 一个状态只上报一次，避免重复上报。因此 `get_device_reset_status` 读后清回无复位。 | 保留到设备销毁 | `get_device_reset_status` |
| 前端加粘滞位 | 丢失是终态；上报后运行时只来解绑与销毁类入口。因此上报一次后各入口按丢失后路径处理。 | 每次检查点都上报 | `State.h` 的检查点 |
| 检查点用超时 0 补查 | BO 等待得到丢失只放行不置状态，只看复位状态判不到；阻塞等栅栏会引入新的等待。因此允许提交的入口先冲批再超时 0 查栅栏。 | 阻塞等栅栏 | `State.h` 的检查点 |
| 重建失败不 assert | 遇到断言会直接终止宿主进程；丢失改由后续检查点上报。因此清零句柄、`is_init` 留假。 | 断言失败 | `panfrost_context_reinit` |
| 映射失败返回 NULL，不 assert | 设备被移除后创建暂存资源失败是运行期结果；断言会使资源管理器等宿主进程退出。因此映射返回 NULL，由前端按设备丢失上报。 | 断言暂存资源创建成功 | `panfrost_ptr_map` |
| 失败后把传出的传输对象置空 | 传输对象在失败后仍非空时，`u_transfer_helper` 会代为 unmap 并写回未写过的暂存内容，d3d10umd 再次映射同一子资源时会断言。因此释放后置空。 | 返回 NULL 但保留传输对象 | `panfrost_ptr_map_fail` |
