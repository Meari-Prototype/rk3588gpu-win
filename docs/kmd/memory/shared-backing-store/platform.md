# 共享后备存储的系统行为

本文件写 Windows 一侧对本模块的核对与调用条件，取自 26100 的 dxgkrnl / dxgmms2 反汇编与 triage 串，每条注明是反汇编查明还是推断。驱动侧的判定与流程见 [design.md](design.md)。

## 特性开关

- 3 号 `KMD_SIGNAL_CPU_EVENT` 与 5 号 `SHARE_BACKING_STORE_WITH_KMD` 在 26100 的内部支持判定里不改写，描述表两行都是 `min 1, max 1`、系统支持 = 1、默认启用 = 1，两号没有静态依赖。能打开与否取决于驱动是否报支持（`SupportedByDriver` = 1、`SupportedOnCurrentConfig` = 1），版本区间含 1，不是实验特性。
- dxgkrnl 自己不核 5 号是否打开，调 `SetAllocationBackingStore` 之前也不查。驱动必须自己守"先问系统、打开才置位、才挂接"的次序：`StartDevice` 查询一次，结果存 `Dev->Bstor.OsEnabled`；为 0 时建分配拒绝带新位的请求、DDI 回 `STATUS_NOT_SUPPORTED`。（反汇编查明）
- 5 号在特性表里必须恒报支持（版本 1～1），否则系统不会为它查询驱动。特性表本身归接口升级模块。

## 建分配

- `Flags2.ShareBackingStoreWithKmd` = 1 时，dxgmms2 的建分配路径要求段集合只含光圈段、且分配是共享，否则拒绝建分配（triage "…should be set only for shared aperture only allocations"）。（反汇编查明）
- `Flags2` 的上限 `0x40` 在 dxgkrnl 一侧核对，与现行文档一致；`0x1` 满足。
- `ExistingSysMem` 没有专门的拒绝。这类分配没有节视图，不会调到本模块的 DDI，所以不可能有后备存储地址。（推断）
- 结论：驱动按 `Flags.Resource` 判"是否共享"是近似，真正的共享由系统独立核；判定只用来拒绝明显不满足的请求（例如非共享、段集合不止光圈段）。

## pBackingStore 是什么

- 它是节对象经 `MmMapViewInSystemSpace` 得到的系统空间视图，在 `DxgkDdiCreateAllocation` 之后交来。没有用 MDL 锁页，所以可分页，驱动只能在 PASSIVE（至多 APC）访问。（反汇编查明）
- 地址按页对齐、大小是分配的 `Size`（4 KiB 取整后）。驱动记下地址，不做映射与访问；访问只经取用函数。

## 生命周期

- 系统在分配让出并被丢弃提交时解除视图，不调任何 DDI；`Reclaim` 重新提交时以新地址再调一次 `SetAllocationBackingStore`。驱动必须以最近一次给的指针为准，每次覆盖保存的值。（反汇编查明；与实际行为需要上板核对）
- 这与"`pBackingStore` 有效到 `DestroyAllocation`"的说明页不一致。本驱动按实际行为处理：覆盖地址、不另建节点；视图只在一次 PASSIVE 段落内用完，读经 `MmCopyMemory`、写之前先核对读（见 [design.md](design.md#访问规则)）。
- 解除视图的那一刻没有可以依靠的 DDI：让出与丢弃提交不调驱动；`NOTIFY_RESIDENCY` 只发给带 `ExplicitResidencyNotification` 的分配，这一位只能与 `AccessedPhysically` 同置，共享后备存储的分配两者都不带。（反汇编与 WDK 的分配标志说明）
- 含 `Lock2` 映射的分配让出被拒，用户态得到 `0xC000000D`、`offered=0`（开发板实测，见[系统规则 › 让出](../../../external/dxgkrnl/paging-segments.md)）。调用方在访问期间保持 `Lock2` 映射，视图就不会被丢弃提交解除。
- 销毁分配时系统不会再给地址，本模块只负责摘链。
- 用户态的销毁请求不立即到达驱动。显存管理器缺省异步推迟销毁："VidMm asynchronously defers allocation destruction in a safe manner that is both nonblocking for the calling thread" `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/allocation-usage-tracking.md:12]`。`D3DKMTDestroyAllocation2` 的 `Flags` 为 0 时调用先返回，系统稍后才调 `CloseAllocation` 与 `DestroyAllocation`。开发板实测观察到的次序：探针销毁之后的查询在 `CloseAllocation` 之前；`CloseAllocation`、`DestroyAllocation` 与摘链三行之后紧接着是 `destroy device`。系统何时调这两个 DDI（是否一定等到销毁设备）没有查到文档，只观察到这一次的次序。
- 在这之前驱动收不到任何 DDI。链上的节点因此保留到 `DestroyAllocation`，取用方在这段时间里仍能按 `Label` 找到这块分配。这是系统规定的次序，不是驱动漏摘。
- 调用方需要在调用返回时已经销毁的，置 `D3DDDICB_DESTROYALLOCATION2FLAGS` 的两位：`AssumeNotInUse`（不等此前排队的命令）与 `SynchronousDestroy`（"wait until surface memory is reclaimed by the operating system"）`[SDK: shared/d3dukmdt.h:579-592]` `[参考: ext-src/ms-ddi-deallocate/ns-d3dukmdt-_d3dddicb_destroyallocation2flags.md]`。`SynchronousDestroy` 返回时系统已经调过 `DestroyAllocation`，由内存回收的说法推断（推断），以开发板上 `kmtprobe bstor` 的日志次序核对。

## 失败

- 驱动回失败时建分配失败；`Reclaim` 时回失败则 `Reclaim` 失败。（反汇编查明）

## 要上板才能定的项

1. 现包 3.0 与 3.2 档各运行一次 `kmtprobe features`，记 3、5 两行原文（预计现包 `Enabled` = 0；本驱动报支持之后 `Enabled` = 1、`Version` = 1）。
2. 共享给内核的分配：kd 里对 `pBackingStore` 跑 `!pte` 确认可分页；做 Offer → `D3DKMTTrimProcessCommitment` → Reclaim，看 `SetAllocationBackingStore` 是否第二次、地址是否变化。
3. 现包基线：`gpudiag log -All` 里 `ddi: SetAllocationBackingStore` 行与 `stop device:` 的 `new ddi counts` 一行（现包上应为 0，说明这个特性还没有任何分配走过）。
