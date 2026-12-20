# 间接执行的状态参数的故障排查

上级：[间接执行的状态参数](README.md)。本文件按"现象 → 原因 → 怎么查 → 处理"记录改列表状态的间接执行出过的问题。一条命令的录制次序见 [design.md](design.md) 的"逐实例属性的起始实例修正"，探针与判读见 [testing.md](testing.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `d3d12probe -istat` 的 `istat_vb` 与 `istat_instance` 两项不通过：`TEST istat_vb FAIL pair=0 first=3,48 mismatch=481 (direct and indirect differ)`、`TEST istat_instance FAIL pair=0 first=18,29 mismatch=533 (direct and indirect differ)`，运行行都是 `drawn=0`；改根参数、索引缓冲与计数的各项通过，WARP 上全部通过 | 两项的签名都改写了带逐实例属性的顶点槽（探针的输入布局里 `OFFSET` 在槽 1、逐实例），每条命令都派发起始实例修正内核。内核是计算作业，与 `IDVS` 共用 0～39 号暂存寄存器；它派发在 `prepare_draw` 写完这些寄存器之后，派发处只把图形状态置脏，`RUN_IDVS` 随后读到的是内核的资源表、推常量与着色器，什么也画不出 | 驱动日志有 `commands executed with state arguments: ... vertex buffer slots 0x...` 且没有拒绝行时，补丁表与前端无误；看录制次序：`panvk_vX_cmd_draw.c` 的间接绘制体里，内核派发之后、计算屏障与 `RUN_IDVS` 之前有没有再走一遍 `prepare_draw` | 内核派发之后按置脏的状态再走一遍 `prepare_draw` 重写寄存器；这一遍驱动集沿用内核改过的那一份（间接执行状态的 `keep_vs_driver_set`），不重新打包 |
