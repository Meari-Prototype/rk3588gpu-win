# HDMI 音频驱动：缺省 ACPI 表的设计

本文件写社区音频驱动所需 I2S 节点随测试 ACPI 表缺省安装的选择、回退方式与依据。节点资源、时钟和社区驱动补丁见 [HDMI 音频驱动](README.md) 与 [HDMI 音频的设计 › ACPI 节点的放置](../design.md#ACPI%20节点的放置)。

## 缺省表的选择

`rk3xi2sbus` 需要 `\_SB.I2H0` 与 `\_SB.I2H1` 两个 ACPI 节点，才能为两个 HDMI 口分别枚举 `csaudiork3x` 使用的音频设备。因此，驱动包缺省安装包含这两个节点的表，不再要求安装后手工换表。

| 阶段 | 含 `I2H0`、`I2H1` | 不含这两个节点 |
|---|---|---|
| `tools/build-ssdt.ps1` 的产物 | `ACPITABL-audio.DAT`，1886 字节 | `ACPITABL.DAT`，1264 字节 |
| `tools/build.ps1` 生成的包内文件 | `ACPITABL.DAT` | `ACPITABL-no-audio.DAT` |
| 安装脚本的选择 | 缺省 | 给出 `-NoAudioNodes` |

- 两张包内表都列入 `SHA256SUMS`，`build-info.txt` 记录各自的 SHA-256。
- `tools/install-gpu.ps1` 与 `tools/install-resident.ps1` 的选择一致。
- 不论选择哪张表，目标文件都是 `System32\ACPITABL.DAT`，下一次开机时生效。
- 系统表与选中的包内表哈希相同时，安装脚本不修改系统表。
- 系统表不同时，保留备份后停止或经 `-SsdtReplace` 替换的规则不变。常驻安装仅在 GPU 内核驱动核对通过后换表，并透传 `-NoAudioNodes`。
- 需要撤去两个音频节点时，重新运行安装脚本并给出 `-NoAudioNodes`。恢复缺省表时，不带该开关重新安装。

## 可以缺省安装的依据

带音频节点的表曾触发 `0x124` 异步总线错误。定位结果是 GPU 内核驱动读取只写寄存器 `AUDIO_INTERFACE_CONTROL0`（`0x82C`）引起整机复位，其余 12 项音频寄存器的读取安全。现行驱动不读 `0x82C`，也不读会挂住总线的 `0x040`。寄存器方向与定位过程见 [HDMI 音频 › 新表下启用 GPU 设备时的总线错误](../platform.md#新表下启用%20GPU%20设备时的总线错误)。

开发板实测表明，带两个音频节点的表在以下三种情形下不复位：

1. GPU 设备停用时开机，再启用 GPU 设备。
2. 带这张表重启，GPU 设备随开机启用。
3. 重启 GPU 设备。

三种情形下，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK，两个 HDMI 口各有一个播放端点。缺省安装的完整判据另含一次冷开机，见 [测试 › 缺省 ACPI 表的开发板判据](testing.md#缺省%20ACPI%20表的开发板判据)。

限制：上述结果不覆盖冷开机；冷开机须单独验证。

术语见 [HDMI 音频 › 术语](../platform.md#术语)。
