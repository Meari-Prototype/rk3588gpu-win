# 温断电与温重启的排障

- 文档号：`KMD-HIB-WARM`。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 温循环或休眠恢复之后 `SMOKE-03 INFO step=gpu_info ... esc_status=0xC0000184`，Vulkan 报 `VK_ERROR_INITIALIZATION_FAILED` 与 `no RK3588 WDDM adapter`，D3D 也无法创建设备，直到重启 GPU 设备 | 渲染入口要求 `Eng->Rundown` 可用。温断电用 `ExWaitForRundownProtectionRelease` 收掉它；若恢复只把状态改回 `READY` 而没有重开 rundown，入口一直拒 | 看 `D escape PANTHOR_DEV_QUERY -> 0xc0000184` 与它前面最近的 `engine: resumed (SUSPENDED -> READY ...)`。出现 `W engine: escape entry refused: state is READY but the rundown is completed` 就是这一条 | 恢复与挂起失败的回退在置回 `READY` 之前调 `ExReInitializeRundownProtection` |

- 同一时刻 `0xE01` 计数快照仍能取到：它只读内核内存里的 `RKG_DIAG` 快照，不访问寄存器、不经过引擎的 rundown。“计数能取、查询不行”说明问题在引擎的 rundown，不在硬件。
- 温重启成功后的查询结果与温循环之前相同：`gpu_id`、`shader_present`、`tiler_present` 都不变，Vulkan 与 D3D 能建出设备。
- 温重启失败退回冷路径时另有 `power D0: warm resume FAILED at <步骤名> status 0x<status>` 与 `power D0: kept memory released ...` 两行，按步骤名定位失败的那一步；步骤表见 [reference.md](reference.md)。
