# 着色器模型报告的故障排查

上级：[着色器模型报告](README.md)。本文件按"现象 → 原因 → 怎么查 → 处理"记录能力回答不一致导致的建设备失败。运行时规则见[运行时对能力的查询](../../loading/caps/platform.md)的"1005 之后的着色器模型一致性核对"。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `D12P-CREATE … hr=0x887a0020`；驱动日志在 `pfnGetCaps: Type=1005` 的回答之后紧接 `pfnDestroyDevice`，没有 1062 | 运行时核对着色器模型与能力字段是否一致。典型情况是 1012 最高为 6.5，而 1004 的 `AtomicInt64OnGroupShared=TRUE`；该字段要求 6.6，运行时在核心级与 `11_0` 上以 `0x887A0020` 终止建设备 | 先看有没有 `Type=1004 answer with shader model … does not pass the D3D12 runtime check` 自检行，再对照 1004 与 1012 的摘要。必要时设 `RK_D3D12_SM_TRUE=AtomicInt64OnGroupShared` 复现；用 `RK_D3D12_SM_FALSE` 按字段置假，用 `RK_D3D12_SM_MAX` 逐档向下截，定位触发拒绝的字段或档位 | 按运行时规则回答：GPU 支持且最高档不低于 6.6 时才把组共享 64 位原子报真；`Native16BitOps` 要求 6.2。不要为了放行字段而报告 GPU 达不到的档位。诊断开关只用于 A/B，不设开关时的回答必须自洽 |
