# 板上实测值

本文件汇总本板（Radxa ROCK 5T）的 Mali-G610 与 CSF 固件实测值。每行标来源日志或代码常量；不同批次固件的值可能不同。

- 文档号：`EXT-MALI-BRD`。

## GPU 与 CS 能力

| 项 | 值 | 依据 |
|---|---|---|
| `GPU_ID` | `0xA8670005`（Mali-G610 r0p0） | 开发板实测 |
| mesa 架构版本 | 10（`GPU_ID` 高 4 位；mesa 对新式 GPU 取 `gpu_id >> 28`，型号表里 10 是 Valhall 的 G610、G310） | `[参考: mesa/src/mesa-26.0.8/src/panfrost/model/pan_model.h:87-104、pan_model.c:88-99]` |
| `shader_present` | `0x0000000000050005` | 开发板实测 |
| `AS_PRESENT` | `0xFF` | 开发板实测 |
| `GPU_MMU_FEATURES` | `0x00002830` | 开发板实测 |
| `GPU_COHERENCY_PROTOCOL` | 31（NONE） | 开发板实测 |
| L2 行大小 | 64 字节（`L2_FEATURES` 低 8 位为 6） | 开发板实测 |
| CSG 槽数 / CS 槽数 | 8 / 8 | 开发板实测 |
| 每 CS 工作寄存器 / scoreboard / 非保留 | 96 / 8 / 4 | 开发板实测 |
| `CS0 features` | `0x7085F` | 开发板实测 |

## 中断

| 项 | 值 | 依据 |
|---|---|---|
| 翻译后的向量 | 2823 / 2567 / 2311 | 开发板实测 |
| 翻译后的 IRQL | 11 / 10 / 9 | 同上 |
| 引擎启动后的屏蔽值 | GPU `0x00020103`、MMU `0x00000001`、JOB `0xFFFFFFFF` | 开发板实测 |
| 三路各触发一次 | `fired=1`，延迟 4 / 7 / 8 µs | 开发板实测 |

## 固件与共享段

| 项 | 值 | 依据 |
|---|---|---|
| 接口版本 | `v1.5.0`（`0x01050000`） | 开发板实测 |
| `instr_features` | `0x71` | 同上 |
| `input_va` / `output_va` | `0x04002000` / `0x04006000` | 同上 |
| `group_num` / `group_stride` | 8 / `0xA0` | 同上 |
| `stream_num` / `stream_stride` | 8 / `0xC` | 同上 |
| CSG0 挂起缓冲 / 保护挂起缓冲 | `0x6400` / `0x6400`，`features` 为 0 | 同上 |
| `CNTFRQ` | 24 MHz | 同上 |
| `ack_irq_mask` | `0x400050E` | 同上 |
| 镜像大小 | 282624 字节 | 开发板实测 |
| entry 数 / 段数 | 24 / 8（其中 1 个 PROT 段跳过） | 同上 |
| 要装载的字节 | `0xE0000`（896 KiB） | 同上 |
| build info | `95a25d71030715381f33105394285e1dcc860a65` | 开发板实测 |

## 耗时

| 项 | 值 | 依据 |
|---|---|---|
| MCU 启动到 `GLOBAL_IF` | 34 µs（轮询） | 开发板实测 |
| MCU 启动（中断模式） | 86 µs、102 µs | 开发板实测 |
| CFG 应答 | 约 3 ms | 开发板实测 |
| PING 往返 | 14～15 µs（轮询，单次） | 开发板实测 |
| 软复位 | 4946～5438 µs | 开发板实测 |
| L2 上电 | 4.2～4.8 ms | 开发板实测 |
| 组 SUSPEND ack | 105～448 µs（一次日志 59 次） | 开发板实测 |
| 组 SUSPEND ack（另一批） | 141 µs | 开发板实测 |
| RESUME ack | 86～121 µs | 开发板实测 |

## 术语

| 术语 | 定义 |
|---|---|
| GSIV | ACPI 分配的全局系统中断向量 |
| 翻译后的向量 | 系统在 `TranslatedResourceList` 里返回给驱动的向量 |
| ack | 固件对请求的应答位 |
