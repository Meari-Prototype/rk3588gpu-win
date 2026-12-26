# 接收端 HDCP 能力探测的设计

本文件写三个微模块的流程、解码判定、加锁规则与设计选择。寄存器与地址见 [platform.md](platform.md)。

## 概述

探测分三层，只传结构与计数。`DSP-PROT-SINK-DDC` 经本口的 I2CM 读三处寄存器，把原始读数、读到的字节位、两个计数与用时填进 `RKG_DISP_HDCP_PROBE`（`driver/dispout_mode_k.h`）。`DSP-PROT-SINK-DEC` 是纯函数，按读数与失败原因解出 HDCP 1.x、中继器与 2.2，并归出结果码。`DSP-PROT-SINK-ESC` 把结果填入 Escape 出参 `rkgpu_disp_hdcp`，并处理端口号非法与没有显示上下文两种情况。传输层不认识结果码，解码层不访问硬件。

## DSP-PROT-SINK-DDC 逐字节读三个状态字节

### 触发条件

当管理级诊断 Escape `0xE05` 带合法的端口号时，`RkgDispHdcpQuery` 调用 `RkgDispDdcHdcpRead` 读取一趟。插拔、启动、换模式与每帧翻页的路径不调用。

### 流程

1. 入口检查：端口号必须是本驱动的显示口；端口 0 按 `FirstPortModeset` 开关放行；有显示源；端口表里有本口的 HDMI 基址（`RkgDispDdcXferStart`）。
2. 映射本口的控制器窗与 SYS_GRF，过 `CMU_STATUS` 时钟守卫（三路时钟没全开时一个高位偏移都不访问），查 HPD。
3. 获得本口的 DDC 锁，做 I2CM 初始化（软复位、清 `FM_EN`、清完成与 NACK 位、放开并记下中断屏蔽原值）。
4. 本口 I2CM 要初始化（初始化含软复位）时，先读一笔本从机的 `0x40`，结果丢弃，等 1 ms 再清操作位与完成位。这一笔叫吸收传输。I2CM 软复位之后的第一笔在数据进读数寄存器之前就报告完成，不吸收时读到的 Bcaps 是上一次 DDC 读留下的字节。字节读出错、软复位之后，重试之前同样先吸收一笔。两个口相同（`RkgDispDdcXferStart`、`RkgDispDdcFlush`、`RkgDispDdcRecover`）。现象、机理与板上确认步骤见 [HDMI 2.0 高码率 › platform.md 的软复位之后的第一笔](../../hdmi/hdmi20-tmds/platform.md#软复位之后的第一笔)。
5. 按 `0x40` Bcaps（1 字节）、`0x00`～`0x04` Bksv（5 字节）、`0x50` HDCP2Version（1 字节）的顺序逐字节读。I2CM 一次读一个字节，每字节前查一次 HPD（`RkgDispDdcReadByte`）。
6. 收尾：中断屏蔽恢复原值、清操作位、放锁、解映射（`RkgDispDdcXferStop`）。
7. 写一行结果日志，内容是结果码、1 的个数、三处读数的原值、两个计数与用时。

吸收传输的 NACK 与超时不计入本次探测的计数，结果码只按真正的读判定（`RkgDispDdcFlush`）。显示器没有 HDCP 端口时，吸收传输与真正的读都不应答，结果仍是 `no-hdcp-port`：吸收传输之后等满 1 ms 并清掉完成位，真正的读从空闲的总线开始 `[推断]`。未验证：第二个口没有接过不带 HDCP 端口的显示器。

Bcaps 读不到就停止，后面两个不读；Bksv 读不全记“部分”；`0x50` 读不到只把 HDCP 2.2 记“未知”，整次仍算成功。Bksv 读不全时 `0x50` 仍按序尝试（`RkgDispDdcHdcpRead`）。

### 并发与加锁

- IRQL：PASSIVE。读字节在超时与 NACK 之后用 `KeDelayExecutionThread` 等待。
- 一次探测全程持本口的 DDC 锁，从 I2CM 初始化到收尾；入口检查、映射与收尾后的解码不持锁（`RkgDispDdcXferStart`、`RkgDispDdcXferStop`）。
- 锁序：持 `Disp->Lock` 时可以取得 DDC 锁，持 DDC 锁时不许取得 `Disp->Lock`。探测只持 DDC 锁，与读 EDID、SCDC 读写同一条规则（`driver/dispout_state.h` 的 `DdcLock` 注释）。
- 同一时刻本口只有一次 I2CM 传输：4K60 下的 SCDC 守护、读 EDID 与探测互相等锁。一次探测约 3 ms，本口要初始化时另加一笔吸收传输约 1.5 ms。显示器以 NACK 应答时约 35 ms（三次尝试各等 10 ms，每次重试前多一笔吸收传输）`[推断]`。超时路径每次尝试最多 20 ms，整次受 2 s 上限约束。

## DSP-PROT-SINK-DEC 解码与结果码

### 触发条件

传输层读完之后，`RkgDispDdcHdcpRead` 用读到的字节位、失败原因与两个计数调用 `RkgDispCalcHdcpResult`。Escape 查询体另调用三个解码函数填出参。

### 流程

1. `RkgDispCalcHdcpKsvOnes` 数 Bksv 五个字节里 1 的个数（0～40）。
2. `RkgDispCalcHdcp14` 判 40 位里恰好 20 个 1。
3. `RkgDispCalcHdcpRepeater` 取 Bcaps bit6；`RkgDispCalcHdcpKsvFifoReady` 取 bit5。
4. `RkgDispCalcHdcp22` 按 `0x50` 是否读到与 bit2 给出“否、是、未知”三档。
5. `RkgDispCalcHdcpResult` 按判定次序归结果码：Bcaps 没读到时先看失败原因（只有 NACK = 没有 HDCP 端口，HPD 低、端口 0 被拒、本口没就绪各归各的，其余按超时）；Bcaps 读到而 Bksv 不全 = `partial`；Bcaps 与 Bksv 都到 = `ok`。
6. `RkgDispCalcHdcpResultName` 给出日志与诊断工具用的固定英文名。

### 结果判定

| 结果码 | 什么时候给出 |
|---|---|
| `ok` | Bcaps 与 Bksv 都读到；`0x50` 缺也算，HDCP 2.2 记“未知” |
| `no-hdcp-port` | 第一个字节 Bcaps 只因 NACK 失败（一次超时都没有）：`0x3A` 上没有 HDCP 端口 |
| `partial` | Bcaps 读到，Bksv 五个字节没读全 |
| `ddc-timeout` | 字节级超时：单字节重试到顶或超过整次 2 s 上限 |
| `hpd-low` | 传输前或传输中 HPD 低，显示器没接或正在拔 |
| `port-refused` | 端口 0 被开关或访问检查拒绝 |
| `bad-port` | 端口号不是本驱动的显示口 |
| `not-ready` | 没有显示源、端口表没有基址、窗口没映射上、时钟没开 |

`no-hdcp-port` 只认 NACK：显示器上有 HDCP 端口时第一个字节不会超时，混进超时就按 `ddc-timeout` 报告 `[推断]`。分类本身是纯函数，读到的字节组合与失败原因逐档可查（`RkgDispCalcHdcpResult`）。

### 并发与加锁

纯函数，任意 IRQL，不访问硬件、不加锁。

## DSP-PROT-SINK-ESC 诊断 Escape 与出参

### 触发条件

当应用或诊断工具发送管理级 Escape `0xE05 DISP_HDCP` 时，`RkgEscDispHdcp`（`driver/escape.c`）取出 8 字节入参并调用 `RkgDispHdcpQuery`。

### 流程

1. 检查出参长度够 64 字节；不够返回 `STATUS_BUFFER_TOO_SMALL`，同一个原因只写第一次。
2. 没有显示上下文时清零出参，`result` 记 `not-ready`，返回成功；同一个原因只写第一次。
3. 端口号不是 0 或 1 时返回 `STATUS_INVALID_PARAMETER`，写一行 `E` 说明端口号；这一条不写结果 `I` 行。
4. 其余端口调用 `RkgDispDdcHdcpRead` 读一趟，把结果、读数位、1 的个数、原值、计数与用时填入出参，再用纯函数解出 `hdcp14`、`repeater`、`hdcp22`。

### 并发与加锁

PASSIVE。Escape 层不持有 DDC 锁，也不访问硬件；读一趟由传输层加锁。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 按需读，不自动读 | 读显示器 HDCP 端口对显示器是外部访问，显示器异常时画面可能中断一次；诊断才需要 | 插拔或启动时自动读一遍 | 维护者决定 |
| 只读三处寄存器 | 写 `0x60` 等寄存器会开始认证；判能力只需要这三处，Linux 也只读它们 | 读满 `0x00`～`0x8F` | `[网页: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_hdcp.c]` |
| 不返回 Bksv 原值 | Bksv 是每台显示器唯一的标识，可用来跟踪；只计算 1 的个数就够判 HDCP 1.x | 日志或出参带原值 | 维护者决定 |
| 端口 0 与读 EDID 同一规则 | 第一个口接远程通道，白名单是它的安全边界，探测不加新偏移、不采用 SCDC 那条例外 | 为探测另开口子 | 维护者决定 |
| 复用 SCDC 那套传输架子 | 入口检查、时钟守卫、锁与 I2CM 初始化收尾完全同构；两个从机地址只有取值不同 | 探测另写一套映射与锁 | 维护者决定 |
| 软复位之后先吸收一笔，读本从机的 `0x40`（两个口相同） | 探测的第一笔 Bcaps 就是软复位之后的单字节读，不吸收会取到旧字节；读同一从机的只读寄存器，访问的仍只有表里三处；吸收那一笔的数据万一迟到、被下一笔取走，取到的也是 Bcaps | 读 SCDC 的 `0x01` 来吸收：不声明 SCDC 的显示器不应答，还多访问一个从机 | 维护者决定 |
| 吸收传输不受测试开关控制 | `HdmiTestMask` 的诊断位与去掉吸收的对照位只给 SCDC，探测按需调用，没有对照的需要 | 探测也读这两位 | 维护者决定 |
| 解码放纯函数 | 主机单测直接调用，不用上板；Escape 的出参逐字段有出处 | 判定散在传输代码里 | 维护者决定 |

## 依赖

- 显示器管理（`DSP-MON`）：I2CM 的寄存器、时间约束与 DDC 锁的用法在那里查明，探测复用同一套传输，因此它完成之前无法在开发板上验证。见 [EDID 读取 › platform.md](../../monitors/edid/platform.md)。
- 其余依赖：无。

## 术语

| 术语 | 定义 |
|---|---|
| HDCP 端口 | 显示器 HDCP 接收端在 DDC 上的寄存器组，I2C 从机地址 `0x3A` |
| NACK | I2C 从机不应答：总线上没有这个从机，或它当前不应答 |
| 结果码 | 探测结果的固定英文短名，八个取值见上面的结果判定表 |
| 吸收传输 | I2CM 软复位之后先发的一笔读，结果丢弃，早到的完成位落在这一笔上 |
