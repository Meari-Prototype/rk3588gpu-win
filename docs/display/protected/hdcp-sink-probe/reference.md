# 接收端 HDCP 能力探测的参考

本文件写触发探测的诊断 Escape、每次探测写的日志行、八个结果码的取值，以及诊断工具怎样读。一次探测的动作与判定见 [design.md](design.md)，寄存器与地址见 [platform.md](platform.md)，单测与板上步骤见 [testing.md](testing.md)。

## Escape 0xE05 DISP_HDCP

探测只由管理级诊断 Escape `0xE05 DISP_HDCP` 按需触发，码的权限与信封规则见 [诊断类 Escape](../../../kmd/diagnostics/diag-escapes/reference.md)。入参 8 字节：端口号（0 = 第一个口、1 = 第二个口）与一个填 0 的保留字段（`rkgpu_esc_hdcp_in`）。出参 64 字节 `rkgpu_disp_hdcp`，全部 32 位整数（`driver/rk3588gpu_wddm.h`）：

| 字段 | 含义 |
|---|---|
| `port` | 回显请求的端口号 |
| `result` | 结果码，取值见下一节 |
| `read_mask` | 这一趟实际读到的字节：bit0 = Bcaps（`0x40`）、bit1 = Bksv（`0x00`～`0x04`）、bit2 = HDCP2Version（`0x50`） |
| `ksv_ones` | Bksv 40 位里 1 的个数；Bksv 没读全时 0。Bksv 原值不进日志、不进出参、不保存：它是每台显示器唯一的标识，只计算 1 的个数就够判 HDCP 1.x |
| `bcaps` | Bcaps 的原值；没读到时 0 |
| `hdcp2_version` | HDCP2Version 的原值；没读到时 0 |
| `hdcp14` | 支持 HDCP 1.x（Bksv 40 位里恰好 20 个 1）：0 否、1 是 |
| `repeater` | Bcaps bit6 中继器：0 否、1 是 |
| `hdcp22` | 支持 HDCP 2.2（HDCP2Version bit2）：0 否、1 是、2 未知（`0x50` 没读到，不算失败） |
| `nacks`、`timeouts` | 这一趟真正那几笔读的 NACK 与超时次数；吸收传输不计入 |
| `elapsed_ms` | 这一趟用时（毫秒）；本口要初始化或出错重试时含吸收传输，每笔约 1.5 ms |
| `reserved[4]` | 恒 0 |

端口号与上下文的两个特殊情形：

- 端口号不是 0 或 1：Escape 返回 `STATUS_INVALID_PARAMETER`，驱动写一行 `E` 说明端口号的取值：`disp.ddc: hdcp query: port %u is not a display port (0 or 1)`。只写这一行 `E`、不写结果 `I` 行——端口号非法时没有探测可言，这是入口拒绝里唯一不写结果 `I` 行的例外（其余拒绝路径都写结果 `I` 行，`RkgDispHdcpQuery`，`driver/dispout_ddc.c`）。
- 没有显示上下文：Escape 仍返回成功，结果码是 `not-ready`，驱动写一行 `W`（同一个原因只写第一次）：`escape disp_hdcp: no display context (Dev->Disp is NULL), reporting result not-ready`（`RkgEscDispHdcp`，`driver/escape.c`）。

出参长度足够、端口合法且有显示上下文时，Escape 一律返回成功：显示器没有 HDCP 端口、读不全、被端口 0 的开关拒绝，都只在 `result` 里，不算 Escape 失败。

## 结果码

| 结果码 | 什么时候给出 |
|---|---|
| `ok` | Bcaps 与 Bksv 都读到；HDCP2Version 缺也算，`hdcp22` 记“未知” |
| `no-hdcp-port` | 第一个字节 Bcaps 只因 NACK 失败（一次超时都没有）：`0x3A` 上没有 HDCP 端口 |
| `partial` | Bcaps 读到，Bksv 五个字节没读全 |
| `ddc-timeout` | 字节级超时：单字节重试到顶或超过整次 2 s 上限 |
| `hpd-low` | 传输前或传输中 HPD 低，显示器没接或正在拔 |
| `port-refused` | 端口 0 被开关 `FirstPortModeset` 或访问检查拒绝 |
| `bad-port` | 端口号不是本驱动的显示口（Escape 层直接返回 `STATUS_INVALID_PARAMETER`） |
| `not-ready` | 没有显示源、端口表没有基址、窗口没映射上、时钟没开 |

判定在 `RkgDispCalcHdcpResult`（`driver/dispout_calc.c`）。

## 日志行

日志格式见 [内核日志](../../../kmd/diagnostics/kernel-log/README.md)。每次探测（端口合法且有显示上下文）写一行 `I`：

```
disp.ddc: port 1 hdcp probe: result ok ksv-ones 20 bcaps 0x80 hdcp2ver 0x04 nacks 0 timeouts 0 3 ms
```

结果码、Bksv 的 1 的个数、Bcaps 与 HDCP2Version 的原值、两个计数与用时都在这一行里。样例行的 `3 ms` 按 7 个字节估算，没有上板实测。第二个口在 I2CM 软复位之后先发一笔读 `0x40` 的吸收传输，实际用时多约 1.5 ms。吸收传输的 NACK 与超时不计入 `nacks`、`timeouts`（`RkgDispDdcFlush`）。吸收的原因：软复位之后的第一笔早报告完成，不吸收时 Bcaps 是上一次 DDC 读留下的字节，细节见 [design.md 的逐字节读三个状态字节](design.md#DSP-PROT-SINK-DDC%20逐字节读三个状态字节)。测试开关 `HdmiTestMask` 的 bit10（诊断行）与 bit11（去掉吸收传输）只作用于 SCDC：探测不写 `scdc diag` 行，也不能去掉吸收传输（`RkgDispDdcXferMode`）。

入口各拒绝路径另有自己的行，按来源分四类：

- 端口 0 被开关拒绝、没有显示源、端口表没有基址：每次调用写一行 `W`，不去重、不计数（`RkgDispDdcXferStart`）。
- 窗口没映射上、HPD 低、时钟没全开：按口按原因只写第一次，之后只计数（`RkgDispDdcXferFail`、`RkgDispDdcXferLevel`）。
- 出参不足 64 字节、没有显示上下文：只写第一次，不计数（`RkgEscDispHdcp`）。
- 端口号非法：每次调用写一行 `E`（`RkgDispHdcpQuery`）。

| 情形 | 级别 | 行里写什么 |
|---|---|---|
| 出参不足 64 字节 | W | 出参字节数与该结构大小 |
| 端口号不是 0 或 1 | E | 端口号与取值（不写结果 `I` 行的例外，见本文件的 Escape 0xE05 一节） |
| 没有显示上下文 | W | 设备上下文为空、结果 `not-ready` |
| 端口 0 被开关拒绝 | W | 开关 `FirstPortModeset` 的取值与端口 0 的放行值 |
| 没有显示源、端口表没有基址 | W | 端口号与原因 |
| 窗口没映射上、HPD 低 | E | 端口、偏移、字段 `bytes`、请求的字节数与原因 |
| 时钟没全开 | E | 端口、偏移、`cmu_status` 与未开的时钟位 |

字节级失败只体现在结果码与 `I` 行的 `result`、`nacks`、`timeouts` 字段，不另写失败行：`RkgDispDdcReadByte` 把原因记进 `D->Fail`，NACK 另加 `D->Nacks`、超时另加 `D->Timeouts`；`RkgDispDdcHdcpRead` 不调用 `RkgDispDdcXferFail`，`DdcHdcpFailCount` 也不增加。

## 诊断工具怎样读

`gpudiag.ps1 hdcp` 发送这个 Escape 并把出参打成一行，缺省只读第二个口，`-Port 0` 才读第一个口（第一个口接远程通道 Linkr，只在明确给出时读取）。用法、每格含义与模拟样例见 [诊断工具](../../../testing/helpers/diag-tools/reference.md#hdcp%20的用法与读数)的 hdcp 一节。板上判读步骤与验证记录见 [testing.md](testing.md)。

## 术语

| 术语 | 定义 |
|---|---|
| 结果码 | 探测结果的固定英文短名，八个取值见上面的结果码表 |
| Escape | 应用经内核图形接口发给驱动的私有诊断调用，`0xE05` 是本模块的码 |
| 出参 | Escape 写回给调用方的结果结构，这里指 64 字节的 `rkgpu_disp_hdcp` |
