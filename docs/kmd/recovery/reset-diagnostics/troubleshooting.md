# 复位诊断信息的排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| TDR 开始时 `0xD1` 蓝屏，栈在 `RkgDxgkCollectDbgInfo → GpuLogRead → memcpy` | 自旋锁下直接写系统的分页 `pBuffer` | 看蓝屏参数里的地址是否落在系统缓冲；栈里是否有 `GpuLogRead` | 当前实现经非分页暂存区中转，只在 PASSIVE 写 `pBuffer` |
| 日志里有 `CollectDbgInfo at irql …: log not copied (paged pBuffer)` | 系统在高于 PASSIVE 的 IRQL 调本 DDI | 看该行的 IRQL 值 | 设计如此，诊断缓冲里没有日志。用日志文件或注册表 `SavedLog` 补现场 |
| 日志里有 `CollectDbgInfo re-entered: staging buffer busy, log not copied` | 另一个零级 DDI 调用正在用暂存区 | 看相邻的 `CollectDbgInfo` 行 | 设计如此。那一次少了日志，下一次调用仍然 |
| 分配的缓冲里日志很少或为空 | `BufferSize` 小，或环里内容少，或暂存区为空 | 看同一行的 `buffer … bytes`；看是否有暂存区分配失败的 `W` 行 | 换用日志文件。暂存区失败只在 StartDevice 记一次 |
| 缓冲前 16 KiB 有日志，后面全是 0 或旧数据 | 驱动只写前 16 KiB | 看 `BufferSize` 是否远大于 16 KiB | 正常。按 16 KiB 截取 |
| `BucketingKey` 与本次复位原因不符 | 它在 `ResetFromTimeout` 之前取走，获得的是上一次复位的原因 | 看日志里的 `tdr: ResetFromTimeout` 与 `pre-reset (reason N)` | 以日志为准 |
| 第一次 TDR 的 `BucketingKey` 是 0 | 设备对象分配时清零，开机后没有发生过复位 | 看 `gpudiag engine info` 的 `resets` | 正常 |
| `pExtension` 为空 | 系统没有请求扩展信息 | 看调用参数 | 驱动跳过扩展字段，日志仍然拷贝 |
| `CollectDbgInfo` 计数在 TDR 后没有增加 | 本次 TDR 的日志窗口取在调用之后，或系统没有调本 DDI | 看窗口起点与 `I ddi: CollectDbgInfo` 行；`ddi counts` 行在 StopDevice 打 | 重取包含 TDR 时刻的日志窗口 |
| 高 IRQL 时那条 `I` 行也没有 | IRQL 高于 DISPATCH 时 `GpuLog` 直接丢弃 | 看是否有相邻的 DDI 日志 | 正常。只能靠 `pExtension` 与系统转储 |
| 硬件调度下报文提示 `TDR payload: size … < …, not read` | 系统给的载荷长度不足 | 看该行的 `TdrType` 与两个长度 | 按第一版处理，日志仍然拷贝；升级系统后重试 |
