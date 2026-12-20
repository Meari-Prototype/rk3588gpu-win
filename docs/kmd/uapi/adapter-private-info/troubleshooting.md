# 适配器私有信息的排障

- 文档号：`KMD-UAPI-APRIV`。

本文件列适配器私有信息的现象、原因、检查方法、处理。日志行原文见 [reference.md](reference.md#日志)。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `kmtprobe open` 报 `FAIL step=qai_umdriverprivate nt=0x00000000 magic=0x00000000 want=0x514B4752` | 查询返回成功但应答缓冲没被写：问到了别的适配器（WARP 或显示适配器），本驱动没收到 | 看同一段的 `INFO step=qai_version` 里有没有 `payload_at`；再看内核日志有没有 `qai: type 0 (UMDRIVERPRIVATE)` | 指定正确的适配器（`-Adapter <luid>`）；确认 GPU 内核驱动已启动 |
| 日志 `qai:   UMDRIVERPRIVATE: bad header magic 0x%08x version %u type %u (from In ...)`，返回 `0xC000000D` | 请求头魔数或版本不对：用户态用了另一份共享头，或缓冲里残留数据 | 日志里 `version` 与 `RKG_QAI_PRIV_VERSION`（1）比；`from In` 表示头取自输入缓冲 | 用同一份 `driver/rk3588gpu_wddm.h` 重编用户态；缓冲先清零 |
| 日志 `bad header magic 0x00000000 ... (from Out ...)` | 输出缓冲里已有非零数据，且没有输入头，驱动不按无头处理 | 看日志末的 `Out %p %u bytes`；确认调用方把缓冲清零 | 调用方在发查询前清零缓冲 |
| 类型 0 返回 `0xC00000A3`（`STATUS_DEVICE_NOT_READY`），日志 `started 0` | 在启动设备之前查询 `DEVICE_INFO` 或 `DEV_QUERY` | 看日志细节行的 `started` 字段 | 这个阶段只查 `VERSION`（识别用）；计数与查询等到设备启动后经 Escape `0xC80`、`0xC00` 取 |
| 类型 0 返回 `0xC0000184`（`STATUS_INVALID_DEVICE_STATE`） | 引擎在复位中、已挂起或已丢失，`DEV_QUERY` 拒绝 | 日志 `started 1` 但 `DEV_QUERY` 失败；看引擎状态相关行 | 等复位完成或恢复引擎后再查；持续失败按[故障与恢复](../../recovery/README.md)处理 |
| 类型 0 返回 `0xC0000023`（`STATUS_BUFFER_TOO_SMALL`） | 输出缓冲不足 20 字节，或载荷空间不足子类型大小 | 日志 `out` 是 dxgkrnl 给的大小原值 | 输出缓冲至少 172 字节（20 + 152）；要读 GPU 号与核掩码至少 188 字节（20 + 168）；`DEVICE_INFO` 要 196 字节 |
| 每次查询都出现 `no header from dxgkrnl ... answering VERSION` | 正常：WDDM 2.6 下本类型是纯输出，输入不会传进来 | 返回码是成功、`payload out 168`（给 172 字节缓冲的用户态是 `payload out 152`） | 不是故障，不要按它改用户态 |
| 读不到 GPU 号与核掩码（`PayloadSize` 是 152，或 `flags` 没有 `RKGPU_ADAPTER_HW_F_VALID`） | 输出缓冲不足 188 字节；或设备尚未启动，驱动尚未读到硬件 | 看应答头的 `PayloadSize` 与偏移 176 的 `flags` | 缓冲给到 188 字节以上；设备启动之后再查 |
| 识别到多个“回答 `QKGR`”的适配器 | 间接显示适配器把查询转发给渲染适配器；同名的适配器也会命中 | 看 `kmtprobe open` 的 `render=`、`display=`、`sources=` | 按适配器类型的 `render=1` 选渲染适配器，不要只看魔数 |
