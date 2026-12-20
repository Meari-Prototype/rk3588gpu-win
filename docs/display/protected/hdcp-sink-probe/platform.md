# HDCP 端口的硬件事实

本文件记显示器 HDCP 端口的 I2C 地址、三个状态寄存器、探测不访问的寄存器与时间。I2CM 主机本身的寄存器、窗口与时序见 [EDID 读取 › platform.md](../../monitors/edid/platform.md)，探测与读 EDID、读写 SCDC 用同一套寄存器。

## 从机地址与寄存器

HDCP 接收端挂在显示器的 DDC（I2C）总线上，7 位从机地址是 `0x3A`（8 位写法 `0x74`/`0x75`）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/include/drm/display/drm_hdcp.h 的 DRM_HDCP_DDC_ADDR]`。

探测只读下表三处，按 Bcaps、Bksv、HDCP2Version 的顺序逐字节读（`RkgDispDdcHdcpRead`，`driver/dispout_ddc.c`）。I2CM 软复位之后（两个口）先多读一次 `0x40` 并丢弃（吸收传输，原因见 [design.md 的逐字节读三个状态字节](design.md#DSP-PROT-SINK-DDC%20逐字节读三个状态字节)），读的仍是下表里的寄存器（`RkgDispDdcFlush`）。

| 偏移 | 名称 | 长度 | 判定 |
|---|---|---|---|
| `0x40` | Bcaps | 1 字节 | bit6 = 中继器，bit5 = KSV FIFO 就绪；其余位只报告原值 |
| `0x00` | Bksv | 5 字节 | 40 位里恰好 20 个 1 才是有效的 HDCP 1.x 密钥选择向量，据此判“支持 HDCP 1.x” |
| `0x50` | HDCP2Version | 1 字节 | bit2 = 支持 HDCP 2.2 |

- Bksv 有效性（20 个 1）的判定照 Linux i915 的 `intel_hdcp_is_ksv_valid` `[网页: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_hdcp.c]`。
- HDCP2Version 只看 bit2，照 Linux i915 的 `intel_hdmi_hdcp2_get_capability`；读到的原值另行报告 `[网页: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_hdmi.c]`。
- Bcaps 其余位的含义工作区没有 HDCP 规范原文可核对，只报告原值。

## 不访问的寄存器

| 偏移 | 名称 | 不访问的理由 |
|---|---|---|
| `0x10` | Aksv | 发送端的密钥选择向量，认证时由发送端写入，读它没有意义 |
| `0x18` | An | 认证用的随机数，由发送端写入 |
| `0x60` | HDCP 2.x 写消息口 | 往这里写 AKE_Init 就开始 2.x 认证 |
| `0x70` | 接收状态 | 2.x 认证过程的状态 |
| `0x80` | HDCP 2.x 读消息口 | 认证消息的读出口 |

以上清单按各寄存器的用途确定；Linux 的 i915 判能力时也只读上面表里的三处 `[推断]`。

- 控制器自带的 HDCP 引擎寄存器不访问：`HDCP2LOGIC_CONFIG0` 一组（`0x8E0`～`0x8E8`）与 HDCP 1.4 的 `0x900`～`0x938`。点亮时驱动只把 `HDCP2LOGIC_CONFIG0` 置旁路，其余从不访问（`driver/dispout_hdmiqp.c`）`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:169-187]`。
- 探测只写偏移指针，不写数据字节：I2CM 的一笔是“先写一字节偏移、再读”的组合传输，与读 EDID 相同（`RkgDispDdcReadByte`）`[网页: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_hdmi.c 的 intel_hdmi_hdcp_read]`。
- 速度沿用读 EDID 的标准速度；每字节轮询 50 µs、单字节 20 ms、重试 3 次、NACK 后等 10 ms、整次 2 s 截止，7 个字节约 3 ms（时间约束见 [EDID 读取 › platform.md 的时间约束](../../monitors/edid/platform.md#时间约束)）。标准速度下读 HDCP 端口没有额外的时序要求 `[推断]`。第二个口每笔吸收传输另加约 1.5 ms：等完成位，再等满 `RKG_DISP_DDC_SETTLE_US`（1 ms）。

## 应用访问不到这条路径

- 微软要求支持 HDCP 的驱动在 I2C 接口里拒绝 HDCP 地址 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_i2c_receive_data_from_display]`。
- 本驱动不提供 I2C 接口（接口查询对 `{2564AA4F-…}` 返回不支持），探测只经管理级诊断 Escape 触发。开发板实测：该 GUID 的接口查询返回 `0xc00000bb`。

## 端口 0 的约束

- 读 HDCP 与读 EDID 同一规则：开关 `FirstPortModeset` 为 0 时拒绝，非 0（缺省 1）时正常访问，用的偏移都在 hdmi0 的访问白名单里，不加新偏移（`RkgDispDdcXferStart`、`RkgDispDdcAccess`）。
- 第一个口只在三路时钟（`CMU_STATUS`）全开时读取；时钟没全开时读改写 `0xB0` 以上的偏移会蓝屏（`RkgDispDdcXferStart`）。
- 开关的取值与生效时机见 [注册表开关](../../../kmd/diagnostics/registry/reference.md)。

## 开发板实测值

| 口 | 显示器 | `result` | `ksv-ones` | `bcaps` | `hdcp2ver` | 判定 | 次数与时间 |
|---|---|---|---|---|---|---|---|
| 第二个口 | Pixio PX27U Wave | `ok` | 20 | `0x80` | `0x04` | 支持 HDCP 1.x 与 2.2，不是中继器 | 1080p60 连续 10 次、4K60 下 3 次，读数都相同；`nacks=0`，0～5 ms |
| 第一个口 | Linkr 1080P60 | `ok` | 20 | `0xd8` | `0xd8` | 支持 HDCP 1.x，报告是中继器，不报 HDCP 2.2 | 1 次；`nacks=6`，92 ms |

- 第二个口的 `bcaps` 在连续探测与 4K60 下 SCDC 守护同时读两种情况下都是 `0x80`，前一笔 DDC 读的末字节不同，因此不是旧字节。
- 第一个口的 `bcaps` 与 `hdcp2ver` 是同一个值，且只读了 1 次。这个口没有吸收传输，无法判断其中是否有旧字节 `[推断]`。

同一 I2CM 的 `I2CM_INTERFACE_CONTROL0` 原值与两次读取有开发板实测值，见 [EDID 读取 › platform.md 的开发板实测值](../../monitors/edid/platform.md#开发板实测值)。

## 术语

| 术语 | 定义 |
|---|---|
| HDCP | 高带宽数字内容保护，HDMI 等接口上的链路加密 |
| Bksv | HDCP 1.x 接收端的密钥选择向量，5 字节，有效值恰好 20 个 1 |
| Bcaps | HDCP 1.x 接收端的能力寄存器 |
| HDCP2Version | HDCP 2.x 接收端在 HDMI 上的版本寄存器，bit2 表示支持 2.2 |
| DDC | 显示数据通道，显示器上的 I2C 总线 |
| I2CM | HDMI 控制器内的 I2C 主机 |
