# GPU 设备节点的检查

本文件写表怎么编译和核对。检查全部在电脑上做，不访问开发板。脚本是 `tools/build-ssdt.ps1`。

## 命令

```
pwsh -NoProfile -File tools\build-ssdt.ps1
```

结果：末行 `RESULT: OK`，退出码 0。任一项不成立时末行 `RESULT: FAIL`，脚本抛错，退出码非 0。

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Source` | `<仓库根目录>\acpi\gpu0-ssdt.asl` | 要编译的 ASL 源文件 |
| `-OutDir` | `<仓库根目录>\acpi\out` | 产物目录；生成驱动包时由 `tools/build.ps1` 指到 `driver\build\ssdt` |
| `-Distro` | `Ubuntu-24.04` | 运行 `iasl` 的 WSL 发行版 |
| `-ThermalTest` | 不启用 | 另编 `_PSV` 锁存初始温度加 3 °C 的音频表；输出目录必须在缺省 `acpi\out` 之外 |

- 需要 WSL 里装有 `iasl` 20230628。版本不同只警告，不断言失败。
- 每次运行先删自己的旧产物，再重新生成。
- 正常产物六个：`ACPITABL.DAT`、`ACPITABL-audio.DAT`、两份 `gpu0-ssdt*.dsl`、`SHA256SUMS`、`build-ssdt.log`。

## 检查分组

| 分组 | 查什么 |
|---|---|
| 源文件静态检查 | 没有 SCMI；缺省表仅声明 `\_SB.TADC`，音频表另声明 `\_SB.DMA2` |
| 编译 | `iasl -we` 编译，要求 `0 Errors, 0 Warnings, 0 Remarks` |
| 表头 | 签名 `SSDT`、长度等于文件长度、全部字节和为 0、revision 2、OEM ID 与 Table ID、编译器 `INTL` |
| GPU0 设备 | 恰一个 `Device (GPU0)` 与一个 `_CRS`；`_HID`、`_UID`、`_CCA`；二十三块 `Memory32Fixed` 的基址与长度；三十一路中断的属性与 GSIV |
| 显示节点已删除 | 全表没有 `Device (DSP0)`、没有 `"RKCP3006"` |
| 两个 GPU 内存域 | 域地址与长度、九个字段的偏移、`Field` 属性；`GPU0` 恰两个域，缺省表恰六个域（`WWS0` 三个、`TZG0` 一个），音频表另有两个 I2S 域 |
| 固件依赖与禁词表 | 四个共有设备无 `External`、`_DEP`、`_DSM`；缺省全表仅一条 `External (\_SB.TADC)`，`_DEP` 与 `_DSM` 仅在 `TZG0`。全表无 SCMI 与 `_PS0/_PS3/_PR0/_PR3/_RST/_DSW`，`GPU0` 另无 `_STA/_INI`；缺省表恰一个 `_STA`（`HRX0`）与一个 `_INI`（`WWS0`） |
| GPU 温控区 | 恰一个 `TZG0`，设备包仅 `\_SB.GPU0`，触发点与参数、Microsoft 温控 UUID、传感器内存域和方法；两张正常表的温控区逐字相同 |
| 方法 | 六个方法的顺序、参数个数、`Serialized`、方法体逐行等于脚本里的期望文本 |
| 回编 | 反汇编再编一次，AML 与 `ACPITABL.DAT` 逐字节相同 |

二十三块 `Memory32Fixed` 的期望值按 `_CRS` 顺序固定：`0xFB000000/0x00200000`、`0xFDD90000/0x00004200`、`0xFDE80000/0x00020000`、`0xFDEA0000/0x00020000`、`0xFED60000/0x00010000`、`0xFED70000/0x00010000`、`0xFDD95000/0x00001000`、`0xFDC38000/0x00000800`、`0xFDC70000/0x00000800`、`0xFDCA0000/0x00000600`、`0xFDBD0000/0x00006000`、`0xFDBDF000/0x00000080`、`0xFDBE0000/0x00006000`、`0xFDBEF000/0x00000080`、`0xFDC48000/0x00000800`、`0xFDB50000/0x00001000`、`0xFDB90000/0x00000500`、`0xFDBA0000/0x00010000`、`0xFDE50000/0x00004000`、`0xFDD97E00/0x00000200`、`0xFDB60000/0x00001000`、`0xFDB70000/0x00001000`、`0xFDBB0000/0x00001000`。三十一路 `Interrupt` 依次是 124、125、126、188、127、128、140、141、133、131、132、136、134、135、129、130、151、150、161、162、154、153、156、155、158、157、160、159、146、147、149。

## GPU 温控区

脚本对两张正常表均核对 `\_TZ.TZG0`：

- 恰一个温控区，`_TZD` 包内仅 `\_SB.GPU0`，两张表的整个温控区逐字相同。
- `_PSV` 为 `0x0DFE`（85 °C）；`_TC1` 为 2、`_TC2` 为 3、`_TSP` 为 10（1 s）。
- `_DEP` 为方法，`_DSM` 使用 UUID `14d399cd-7a27-4b18-8fb4-7cb7b9f4e500`。
- 本区 `TSRG` 的地址为 `0xFEC00000`、长度 `0x30`，字段 `PTMP` 位于 `0x2C`，宽 32 位；`_TMP` 只读该字段。

测试变体通过临时输出目录构建：

```powershell
pwsh -NoProfile -File tools\build-ssdt.ps1 -ThermalTest -OutDir tmp\thermal-test
```

结果：正常两表之外另有 `ACPITABL-tztest.DAT`，源编译三项全零，反汇编 `_PSV` 为方法。脚本在生成产物前拒绝缺省 `acpi\out` 目录，包含相对路径和尾随分隔符的同目录写法。

在 `acpiexec 20230628` 中分别单独加载两张正常表，不提供固件 DSDT；`-fv 0` 把模拟的内存域初值设为 0。命令（`<表>` 换成表的 WSL 路径，例如 `<仓库 WSL 路径>/acpi/out/ACPITABL.DAT`；括号内 16 字节是上述 UUID 的缓冲形式，`[ ]` 是空包）：

```powershell
wsl -d Ubuntu-24.04 -- /usr/bin/acpiexec -fv 0 -b 'execute \_TZ.TZG0._DEP;execute \_TZ.TZG0._DSM (cd 99 d3 14 27 7a 18 4b 8f b4 7c b7 b9 f4 e5 00) 0 0 [ ];execute \_TZ.TZG0._DSM (cd 99 d3 14 27 7a 18 4b 8f b4 7c b7 b9 f4 e5 00) 0 2 [ ];execute \_TZ.TZG0._PSV;execute \_TZ.TZG0._TMP' <表>
```

求值判据如下：

| 对象与参数 | 结果 |
|---|---|
| `_DEP` | 空 `Package` |
| `_DSM`：上述 UUID、修订 0、功能 0、空包 | 单字节 `Buffer` `0x01` |
| `_DSM`：上述 UUID、修订 0、功能 2、空包 | 单字节 `Buffer` `0x00` |
| `_PSV` | `0x0DFE` |
| `_TMP` | `0x091C`（2332，即 −40 °C；模拟码值为 0） |

表加载与上表各对象的求值不得报错或警告。带音频节点的表在数据对象初始化时没有 `ACPI Error`：四个音频节点的 `_DEP` 是方法，`\_SB.DMA1` / `\_SB.DMA2` 只在 `CondRefOf` 成立的分支里解析，单独加载时不会去解析这些名字（核对方法见下节）。缺省表初始化时没有任何错误。测试表在命令末尾再加一次 `execute \_TZ.TZG0._PSV`，两次 `_PSV` 均应为 `_TMP` 加 30；初值码为 0 时为 `0x093A`（2362）。

### 音频节点的 `_DEP`

四个音频节点（`I2H0`、`I2H1`、`I2D0`、`HRXA`）的 `_DEP` 是方法（`I2D0` 依赖 `\_SB.DMA1`，其余三个节点依赖 `\_SB.DMA2`）。单独载入带音频节点的表并对四条求值：

```powershell
wsl -d Ubuntu-24.04 -- /usr/bin/acpiexec -fv 0 -b 'execute \_SB.I2H0._DEP;execute \_SB.I2H1._DEP;execute \_SB.I2D0._DEP;execute \_SB.HRXA._DEP' <音频表>
```

结果：表载入不报错，四条各返回空 `Package`——名字空间里没有 `\_SB.DMA1` 与 `\_SB.DMA2`，`CondRefOf` 不成立。

再编一张桩表补上这两个设备，与音频表一起载入，核对条件成立的分支：

```powershell
wsl -d Ubuntu-24.04 -- /usr/bin/iasl -we dma-stub.asl
wsl -d Ubuntu-24.04 -- /usr/bin/acpiexec -fv 0 -b 'execute \_SB.I2H0._DEP;execute \_SB.I2H1._DEP;execute \_SB.I2D0._DEP;execute \_SB.HRXA._DEP' <音频表> dma-stub.aml
```

桩表的全部内容（桩表与它的 AML 都是临时文件，不入库）：

```
DefinitionBlock ("dma-stub.aml", "SSDT", 2, "RKCP  ", "RKDMATST", 1)
{
  Scope (\_SB) {
    Device (DMA1) {
      Name (_HID, "TEST0001")
    }
    Device (DMA2) {
      Name (_HID, "TEST0002")
    }
  }
}
```

结果：`I2D0._DEP` 返回一项引用 `\_SB.DMA1`，其余三条各返回一项引用 `\_SB.DMA2`。

- 温控区的温度来源、固件依赖和换表步骤见 [ACPI 表](../README.md#GPU%20温控区)。
- 开发板上应有散热接口成功查询与 Windows 限频/恢复日志，判据见[温控测试](../../../kmd/power/thermal/testing.md#Windows%20温控区)。

## 改 ASL 之后

- 改了方法体，要同步脚本里的 `$ExpectedMethods`。这是故意的双重录入。
- 断言会抓错：把窗口顺序调换、改基址或长度、加回 `DSP0` 或 `"RKCP3006"`、改 `_UID`、改 `_CCA`，都有对应项失败。
- 表头与设备名也被核对，改 OEM ID 或 `_HID` 会让检查失败。

## 开发板测试

1. 装包含本表的驱动包，重启开发板。

   结果：`ACPI\RKCP3005\0` 存在且状态正常；`ACPI\RKCP3006\1` 不存在（`CM_PROB_PHANTOM` 的 PnP 记录不算设备存在）。

2. 看内核日志的 `start device: display windows from the ACPI resource list`、`gamma LUT window` 与 `video: window vdec0` 三行。

   结果：五块窗口的基址与长度与表一致；表的第 7 块给出 Gamma 窗口时另有一行 Gamma 取自资源表；第 8 块给出 vdec0 窗口时另有一行 `video: window vdec0 <pa>/<len> from the ACPI resource list`（行文与逐项含义见[视频资源并入 GPU 节点](../merge-video/README.md)）。

3. 切片 `INS-ACPI-GPU:audio-dep`（同目录 `board-checks.psd1`，预算 30 s）：`acpi` 一步先比对 `System32\ACPITABL.DAT` 与包内 `{pkg}\ACPITABL.DAT` 的 SHA-256 及写入时刻，已与包内相同且早于本次开机时经 `SkipIf` 跳过整板重启；否则整板重启一次。随后核对 `ACPI\RKCP3005\0`、`ACPI\RKCP3003\5`、`ACPI\RKCP3003\6`、`ACPI\RKCP3009\0` 为 `OK`（`ACPI\RKCP3003\4` 允许不在，在时须 `OK`）、`hdmirxaud-kernel.log` 有 `pl330dma interface ready on \DosDevices\DMA2 (request 21)`，并按挂在 `ACPI\RKCP3005\0` 下、EDID CTA 扩展块声明基本音频且对应 I2S 节点为 `OK` 的在场显示器数（`HDMI-AUDIO-SINKS`）动态判定 `HDMI-ENDPOINTS >= HDMI-AUDIO-SINKS`（没有这类接收端时仅 `count` 项判 `SKIP` 并引读数）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 | 六块内存的表：五块显示窗口取自资源表，`ACPI\RKCP3006\1` 不存在，GPU 设备状态正常 |
| 2026-10-27 | 0.0.1027.1150 | 七块内存的表：五块显示窗口与 Gamma 窗口都取自资源表，`gamma LUT window from the ACPI resource list: 00000000fdd95000/1000` |
| 2026-11-22 | 30.0.1122.846 | 带 GPU 温控区的音频表（2920 字节）开机：GPU、HDMI 音频与 HDMI 输入设备正常，`ACPI\THERMALZONE\TZG0` 为 `OK`，系统查询到 GPU 的散热接口。测试表（2949 字节）开机同样正常，换回正常表后表的哈希与驱动包一致 |
