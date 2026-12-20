# 进程地址空间的测试

## 主机自测

`vamap.c` 是纯逻辑，编译进主机自测 `hosttest_core`。组名 `KMD-MEM-VM vamap`。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`KMD-MEM-VM vamap` 一组全部通过，总结果 `SELFTEST-CORE: PASS`。

覆盖内容：

- 区间树：2000 个区间乱序插入、随机删除、查表、AVL 一致性（结构核对函数只在自测里）。
- 区间分配器：最低地址首次适配、对齐、地址顶端不回绕、MCU 窗口放 31 个 2 MiB 块。

硬件访问的判定在头文件 `driver/vmgate.h` 里，由主机自测 `KMD-MEM-VM vm hw gate` 覆盖（与内核同一份代码）：`Tdr.Active` × `Tdr.Stage` 0～8 × `Tdr.Failed` × 引擎状态（含不认识的值 5）× 上电 × 判死 × 地址空间已启用的全表，与三条规则逐行比对；另按 `RkgDxgkResetFromTimeout` 与 `RkgResetSteps` 的步骤次序回放一轮整卡 TDR 的 11 个时刻，核对复位线程在 ②③④ 里不放页、⑤～⑦ 里只改簿记、清理期起照常写硬件（开发板实测的完成行 `stage 4` 是复位拆在两个 DDI 时的取值，现在是 `stage 7`）。

`vm.c` 的其余部分没有主机测试，只能上板验证。AS 命令的等待逻辑在头文件 `driver/mmuwait.h` 里，由主机自测 `KMD-MEM-VM mmu wait` 覆盖（与内核同一份代码）：`AS_ACTIVE` 一直为 1 时只等一次、只请求一次复位，之后的命令不等待直接跳过，复位清标记后恢复正常；另测"慢而不卡"的等待（写诊断行、最多 8 行）与写命令之后才超时。输入按开发板 Superposition 那一段回放（`AS_STATUS` `00000001`、AS1 与 AS5、183 个分页包），并核 TLB 失效没做成时那个分页包要等到复位之后才报完成。

用户 AS 停用的步骤次序在 `driver/mmuwait.h` 的 `RkgMmuAsDisableRun` 里，由主机自测 `KMD-MEM-VM mmu as disable` 覆盖（与内核同一份代码）：替身回调按调用次序记下步骤与收到的 AS 号，核对三步都成功时次序是关中断位、置 `UNMAPPED`、清缓存；置 `UNMAPPED` 失败时不清缓存、`Unmapped` 为 0；清缓存失败时 `Unmapped` 仍为 1；两步都会失败时只调到置 `UNMAPPED`；三个结论名非空、互不相同、纯 ASCII。AS 号取开发板实测的出错 AS2（`E vm: unhandled page fault in AS2 (vm 66) at va 0000000000000000: status 047002c2`）与最后一个用户 AS 槽 7。

## 开发板测试

### 工具与命令

| 工具 | 命令 | 看什么 |
|---|---|---|
| `kmtsmoke` | `kmtsmoke-arm64.exe -Fault` | 用户 AS 页错误、杀组、`DMA_PAGE_FAULTED`、fence 带错退役 |
| `kmtsmoke` | `kmtsmoke-arm64.exe -Contexts 8 -Submits 16` | 多组绑槽时 AS 复用 |
| `kmtsmoke` | `kmtsmoke-arm64.exe -Kill 6 -Contexts 8 -Submits 16` | 多进程并发，VM 与 AS 的建毁与引用计数 |
| `kmtprobe` | `kmtprobe-arm64.exe state -All` | Escape 0xC04 的应答 |

### 判据

- `-Fault` 后内核日志出现 `vm: unhandled page fault` 与 `pagefault: DMA_PAGE_FAULTED`，肇事 fence 以错误码退役；故障进程的原设备已被系统置成错误态、不可再用，继续可用的是测试里新打开的设备（读法见 `docs/d3d-umd/gallium/device-lost/platform.md`）。
- 页错误后组状态查询返回 `state = 0x2 (FATAL_FAULT)`。
- `state -All` 的成功项返回 `state = USABLE`，`vm_id` 非 0 与不带上下文的两项返回参数错误。
- `-Kill` 轮结束后，诊断计数里 context、kobj、process、leaf 计数平衡。
- 多进程并发时日志出现 `bound: ... AS7`，说明 AS7 也被用上。
- 进程数多于 7 时出现 `vm: AS<n> recycled from vm ...`，说明 LRU 回收生效。
- 用户 AS 的停用：`-Fault` 之后依次有 `E vm: unhandled page fault in AS<n>`、`I vm: AS<n> -> UNMAPPED done (page fault)`、`I vm: AS<n> disable: flush caches (GPU_CMD …) done (page fault)`、`W sched: group … FATAL_FAULT`，`UNMAPPED` 一行在清缓存一行之前、AS 号相同；之后的正常链通过；没有 `vm: AS<n> -> UNMAPPED FAILED`、`flush caches … TIMEOUT` 与 `AS_ACTIVE bit stuck` 行。
- 重启 GPU 设备（`pnputil /restart-device <实例>`）3 次：停设备时若有用户 AS 在槽，`vm: AS<n> -> UNMAPPED done (engine stop)` 在同一 AS 的清缓存行之前；没有用户 AS 在槽时没有这两行，只记录。
- 换出槽（进程数多于 7）时，`D vm: AS<n> -> UNMAPPED done (slot recycle)` 与清缓存行在 `vm: AS<n> recycled from vm ...` 之前。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 0.0.1011.127 | 三个状态查询用例通过；`-Fault` 走通页错误链 |
| 2026-10-11 | 0.0.1011.203 | `-Fault -GroupState` 返回 FATAL_FAULT，设备可用 |
| 2026-10-11 | 0.0.1011.35 | `-Kill 6` 多进程并发，诊断计数平衡 |
| 2026-10-11 | 0.0.1011.1215 | 16 通道并发：AS7 分配成功，AS1～AS7 均有回收再分配记录 |
| 2026-10-21 | 0.0.1021.2124 | 删掉不可用状态后：成功项返回 `state=0(USABLE)`，另两项照旧拒绝；`-Fault -GroupState` 通过 |
| 2026-10-21 | 0.0.1021.2245 | 成功项返回 `state=0(USABLE)`，探针提示文字改为"驱动不再保存不可用标志" |
| 2026-10-21 | 0.0.1021.1139 | 页错误 → 杀组 → `DMA_PAGE_FAULTED` → fence 带错退役 |

## 未覆盖项

- AS 槽全部用完且 LRU 为空（`STATUS_DEVICE_BUSY`）没在开发板上触发。
- `AS_ACTIVE` 超时与 AS0 页错误没在开发板上触发。
- `DestroyProcess` 时组仍在 CSG 槽上的路径没在开发板上触发；日志中没有查到 `process destroyed while groups are still on CSG slots`。
- 内核映射泄漏的 'E' 日志没在开发板上出现。
