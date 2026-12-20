# 显存让出与收回的排障

现象、原因、检查方法与处理。日志行原文见 [reference.md](reference.md)，规则见 [design.md](design.md)。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `offer refused, … nt=0xC000000D INVALID_PARAMETER (still mapped, or the runtime rejected the handle)` | 这块 BO 还带 `Lock2` 常驻 CPU 映射，VidMm 对在用计数非 0 的让出返回 `0xC000000D`；或者传给 VidMm 的分配句柄无效 | 看同一事件的 `bo=`、`alloc=` 与 `size=`；确认调用方在让出前是否已解除映射 | 让出前先解除映射（`wddm_bo_drop_cpu_map_locked`）。本行按"没让出"处理，`offered` 不变，CPU 指针已失效，再用 CPU 要重新映射 |
| `offer refused, … nt=0xC000000D` 出现在重复收回的路径 | 这块 BO 没在已让出状态，VidMm 拒掉收回请求 | 看 `reclaim ignored, … was not offered` 是否同时出现 | 按失败处理，BO 保持已让出标记；调用方释放这块 BO |
| `offer refused, no runtime offer callback, dev=…` | 运行时给的回调表里没有让出回调，两个槽位都是空 | 看 `CreateDevice`（`Device.cpp`）列出的五个让出与收回回调的有无 | 本层返回 `0xC0000002`，让出请求不生效。要确认驱动报告的接口版本是否让运行时给出 DXGI 1.2 表 |
| `offer refused, priority=%u out of 1..4, n=%u` | 让出的优先级不在 1～4，传输层挡下，没调回调 | 看这一行的 `priority=` 与请求里的 `Priority=` | 调用方按合法优先级（1～4）重新请求 |
| `panfrost: offer refused, rsc=… slot=… is shared, the resource is left resident` | 这个资源含导入的共享 BO，另一个进程或另一个资源还在用，驱动无法判断该不该让出 | 看这一行的 `slot=` 是哪个槽位 | 整单拒绝，资源保持驻留。应用要换资源，或先解除共享关系 |
| `reclaim failed, … stays offered` | 收回返回非 0 且不是 `STATUS_PENDING`，没有已受理与有效分页 fence 的依据 | 看这一行的 `nt=`，同一事件的 BO 级行写明是 `INVALID_PARAMETER`、`DEVICE_REMOVED` 还是其它 | BO 保持已让出；panfrost 一侧把内容按已丢弃处理。要再用这块 BO 先收回 |
| `pan_wddm_kmod: reclaim refused, … has no VM to record the paging fence, stays offered` | 收回成功但找不到记分页 fence 的 VM，分页点没有地方记录 | 看这块 BO 是否已绑定 VM | 按失败处理，BO 保持已让出；等它绑到 VM 之后再收回 |
| `pan_wddm_kmod: reclaim returned STATUS_PENDING …` | VidMm 已清除让出状态，换入仍在分页队列上 | 看 `paging_fence=` 是否非 0，销毁时的 `reclaim_pending` 是否增加 | 已受理，无需再收回。后续提交在 GPU 上等这个分页 fence |
| `reclaim result out of range, alloc=… index=… value=… treated as DISCARDED` | 回调返回的逐分配结果不是 `D3DDDI_RECLAIM_RESULT` 的取值 | 看 `value=` 的实际取值 | 按 `DISCARDED` 处理，内容当作无效 |
| `reclaim failed, legacy ReclaimAllocationsCb returned hr=0x8000000A E_PENDING without PagingFenceValue …` | 运行时只给了最早的收回回调，这一版不返回分页 fence，pending 没有可等的点 | 看 `CreateDevice` 的回调有无行里 `pfnReclaimAllocations2Cb` 与 `pfnReclaimAllocations3Cb` 是否为空 | 按失败处理，fence 出参为 0，BO 保持已让出 |
| `submit refused, bo=… alloc=… is offered to VidMm, reclaim it before using it again` | 已让出的 BO 被批次引用，提交前被挡下，`SubmitCommand` 没有发出 | 看同一事件更早的 `… is offered to VidMm and referenced by a batch` 行里的 `bo=` 与 `alloc=` | 先收回这块 BO，再提交这批命令 |
| `OfferResources refused, Priority=… out of 1..4, no BO was offered, hr=0x80070057` | 应用请求的优先级越界，DXGI 入口整单拒绝 | 看这一行的 `Priority=` 与 `Resources=` | 应用换用 1～4 的优先级；驱动不动任何 BO |
| `OfferResources refused, pResources[%u]=… has no resource` | 句柄解析不到资源。交换链缓冲的身份经 `RotateResourceIdentities` 轮换过 | 看这一行的下标与句柄，和 `OfferResources #… unresolved=` 一起看 | 整单没有让出，返回 `E_INVALIDARG`。应用按当前身份重新请求 |
| `pan_wddm_kmod: PAN_WDDM_OFFER_MIN_BYTES="%s" is not a size, using the default 1048576-byte offer threshold` | 环境变量不是数字：空串、带单位、带尾巴、溢出、首字符不是数字 | 看这一行引号里的原值 | 返回缺省值 1 MiB，让出正常。要改阈值就写十进制或 `0x` 开头的十六进制 |
| 设备销毁时的 `offer stats …` 整行不出现 | 七项计数全为 0，没有发生过 BO 缓存的让出与收回 | 先确认这个进程是不是 PanVK（它不调可驱逐钩子），再确认 `PAN_WDDM_OFFER_MIN_BYTES=0` 是否设过 | 不需要处理。判应用级让出要看 `OfferResources #…` 行，不看这一行 |
| 设备创建日志的表版本串写着 `offer/reclaim not wired yet`，而让出入口已经响应请求 | 这一串在 `UmdPolicy.h`，没有跟着本模块更新 | 以 `OfferResources #…` 与 `ReclaimResources #…` 的行为为准 | 按 [reference.md](reference.md) 的日志行判读，不看这一串 |
