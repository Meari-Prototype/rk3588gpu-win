# 渲染类 Escape 的排障

- 文档号：`KMD-UAPI-RESC`。

本文件按“现象、原因、检查方法、处理”列出这条通道上会遇到的问题。日志行与返回码的含义见 [reference.md](reference.md)。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 用户态报 `vm state: not usable` 并给出设备丢失，但作业已经完成 | 用户态从信封偏移 0 读 `rkgpu_panthor_vm_get_state`，读到的是信封本身，判成故障 | 看内核日志里该次 `0xC04` 的 `status` 是否为 0；用 `kmtprobe state` 看出参是否被改写 | 用户态改从偏移 32 读结构（`RKGPU_ESC_ARGS_OFFSET`） |
| Vulkan 或 D3D 程序无法启动，日志报 `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)` | 引擎不在 `READY`，`0xC00` 回 `ENODEV` | 用 `gpudiag engine info` 看 `engine_state` 与 `hw_state` | 先跑 `gpudiag bringup` 启动引擎，再启动程序 |
| 温循环或休眠恢复之后，冒烟测试回 `esc_status=0xC0000184`，Vulkan 报 `VK_ERROR_INITIALIZATION_FAILED`、`no RK3588 WDDM adapter`，重启 GPU 设备才恢复 | 引擎状态与 rundown 不一致：状态已是 `READY`，rundown 仍是收掉的；要引擎的码全部回 `ENODEV` | 找 `engine: escape entry refused: state is READY but the rundown is completed` 一行；同一次温重启后 `0xE01` 计数仍能取到 | 调 `gpudiag engine start` 重开 rundown；恢复与挂起失败的回退也会重开。两者都做不到时重启 GPU 设备 |
| `gpudiag engine start` 或 `engine reset` 回 `EACCES` | `0xCC0` 是管理级：创建设备的进程必须是提升的管理员 | 看内核日志的 `escape ENGINE_CTL refused` 一行 | 从提升的管理员命令行重跑 |
| `0xC0A` 回 `EINVAL` | 没带 `hContext`、句柄不属于本设备、或对象是系统上下文（没有组） | 用 `kmtprobe state` 看回读的哨兵是否原样保留 | 调用时传 `D3DKMT_ESCAPE.hContext`；系统上下文上不要发这个码 |
| `0xC0B` 回 `EBUSY` | 该进程的 tiler 堆槽位已用完 | 看内核日志里同进程已建的 heap 数 | 先销毁不用的堆再建 |
| `0xCC0` 回 `EBUSY` 且日志有 `engine_ctl op N: CtlLock busy` | 另一个引擎操作或复位持有 `CtlLock` | 看同时段是否有复位或 TDR | 稍后重试；`timeout_ms` 调大也只在 4 s 以内 |
| 调用失败且内核日志有 `escape: unknown code 0x...` | 码表里没有这个码：用户态与驱动的版本不一致 | 比对用户态头文件的 `RKGPU_ESC_*` 与驱动的码表 | 用同一份 `rk3588gpu_wddm.h` 重编用户态 |
| 调用失败，`GetLastError` 是 `ERROR_REVISION_MISMATCH` | 信封的 `abi` 不是 5 也不是 4 | 比对两边的 `RKGPU_WDDM_ABI_VERSION` | 重编用户态，或换回配套的驱动包 |
| 虚拟机里的程序调用失败，日志有 `refused at VM guest: VM process may only send codes marked for guests` | 虚拟机进程只能发码表里带来宾属性 `RKGPU_ESCF_GUEST` 的码，本段是 `0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`、`0xC41` 六个 | 日志里写出码名、码表属性、进程名与虚拟机 GUID | 按码表的来宾属性调整调用方；给码加这一位前要重新核对用户态驱动实际发出的码 |
| 虚拟机里的程序调用失败，日志有 `secure VM may only send DriverKnownEscape escapes` | 调用方属于安全虚拟机，发的码不带 `DriverKnownEscape`；安全虚拟机只允许带这个标志的 Escape | 日志里写出码名、进程名与虚拟机 GUID | 安全虚拟机上的用户态驱动要按系统的要求发 Escape |
| `0xC0C` 回 `EINVAL` | `handle` 不是本进程 `0xC0B` 返回的 id，或 `pad` 非 0 | 比对内核日志里 heap 建立时打印的 id | 用 `0xC0B` 返回的 `handle` 原值销毁 |
| `0xC41` 回 `EINVAL`，日志 `reason context` | 没带 `hContext`，或句柄不属于这个 `hDevice` 的设备 | 看日志行的 `context %p` 是否为非零、与 `ddi: create context` 行打出的上下文指针是否一致 | 调用时把 `D3DKMT_ESCAPE.hContext` 填成交帧用的那个上下文 |
| `0xC41` 回 `EINVAL`，日志 `reason system-context` 或 `null-context` | 登记只收普通上下文：系统上下文与空上下文都不交帧 | 看该上下文的 `create context` 行 `flags` | 改成在应用的渲染上下文上登记 |
| `0xC41` 回 `EINVAL`，日志 `reason fields: ...` | 载荷本身不合格，后面跟着字段级原因与整份载荷的原值 | 按 `field` 一项对 [reference.md](reference.md) 的 `0xC41` 字段表 | 按字段表改用户态填的值 |
| `0xC41` 返回成功，但交帧仍被拒、日志有 `app-context blt` | 登记进了别的上下文，或交帧路线的条件不满足 | 比对登记行的 `context %p` 与 Present 行的 `context %p` | 用同一个上下文；登记与交帧必须是同一个 `RKG_CONTEXT` |
| 停设备的 `present blt reg counts` 行里 `reject` 有数但程序一切正常 | 程序在系统上下文或空上下文上试过登记 | 看 `ctx(0)`、`system(1)`、`null(2)`、`fields(3)` 四格哪一格非零 | 只有 `fields` 非零才需要改用户态载荷；另外三格是调用对象不对 |
| 日志里有 `present blt reg counts` 却一行登记都没有 | 计数跨程序累计，之前跑过的程序留下过登记或拒绝 | 看 `regs`、`overwrite`、`clear`、`reject` 四格 | 按 `context %p` 找对应那一次；计数只在停设备时输出 |

> 管理级 Escape 的失败不一定是权限问题。先看信封 `status` 是 `EACCES` 还是别的码，再看内核日志。
