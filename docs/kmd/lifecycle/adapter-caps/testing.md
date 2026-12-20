# 适配器能力报告的测试

- 文档号：`KMD-LC-CAPS`。

## 主机单测

`driver/qai.c` 直接读写 WDDM 结构，不编进主机自测。查询里可单测的是纯函数：

- 光圈段描述符取值（基址、长度、标志位）的用例归光圈段模块，见[光圈段与 vop_mmu 映射](../../memory/scanout-segment/testing.md)。
- 2.9～3.2 新类型 34～46 的回答方式 `RkgQaiAnswerInfo`（在 `driver/ddilevel.h`）由 `KMD-LC-CAPS` 判：类型 33～48 × 级别 27 与 32，另加 0、28～31、33 六档看引入级别的边界，以及表外的 3、32、47、48、`0xFFFFFFFF`。
- 无上下文呈现能力位的取值 `RkgDdiLevelContextlessPresent`（在 `driver/ddilevel.h`）由 `KMD-LC-CAPS` 判：位值（`MiscCaps` 的位 0）、起始版本（2.4）、级别 27、29、30、31、32 五档（本仓库不出 2.8 档）× 挂 / 不挂 `DxgkDdiPresent`，以及 0、23、24、28、33 五个不在五档里的级别。输入取 HLK 第一轮的实际取值：接口级别 30（`WDDMVersion` 0x3000，原文 `Driver version is 3000`）与"这一位为 0"的失败结论。
- 跨适配器资源能力位的取值 `RkgDdiLevelCrossAdapterResource`（在 `driver/ddilevel.h`）由 `KMD-LC-CAPS` 判：位值（`MemoryManagementCaps` 的位 4）、起始版本（1.3）、用户态查询 22 的位 5（`0x20`）、级别 27、29、30、31、32 五档与 0、23、24、28、33 五个不在五档里的级别。输入取 HLK 第二轮的实际取值：接口级别 30（`WDDMVersion` 0x3000）、`SupportCrossAdapterResource` 为 0 的失败结论与失败值 `0xc0000001`。
- 驱动上报的光标能力字 `PointerCaps`（`RKG_DISP_CPTR_CAPS`）的位值由显示自测的 `D42` 判（`test\run-disp.ps1`）：三位与 `DXGK_POINTERFLAGS` 同值，3.2 档的 `CursorDoesNotSupportXorBlendWithMultiPlaneOverlay` 报 1 的依据正是这三种像素的转换能力。

运行：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`KMD-LC-CAPS new query types`、`KMD-LC-CAPS caps contextless present` 与 `KMD-LC-CAPS caps cross adapter resource` 三节 `0 failed`，hosttest 的末行 `RESULT: PASS`，脚本的末行 `SELFTEST-CORE: PASS`。

## 开发板测试

工具：`kmtprobe` 的 `open` 与 `counters` 两步，回归脚本 `tools/run-stage2-t4b.ps1`。

1. 装包并重启 GPU 设备。

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：内核日志有 `I qai: type 29 (WDDMDEVICECAPS) in 4 out 4 -> 0x00000000`，启动过程中逐类型各一行。
2. 运行探针的 `open` 一步，读查询结果。

   ```
   kmtprobe open
   ```

   结果：`step=qai_adaptertype`、`qai_driverversion`、`qai_driver_description`、`qai_umdrivername`、`qai_umdriverprivate` 五行都是 `PASS`；私有信息应答 `magic=0x514B4752 version=1 type=1 payload=152`。`qai_driverversion` 的值是编译级别对应的 WDDM 版本（`KMT_DRIVERVERSION_WDDM_*`），缺省级别 30 期望 3000 [推断]。
3. 运行 `counters` 一步，读诊断 Escape `0xE01` 的查询计数表。

   ```
   kmtprobe counters
   ```

   结果：`qai_table nonzero=13`；未知类型表只有 `type=47 count=1`。
4. 跑整轮回归。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1
   ```

   结果：`RESULT: PASS`。

判据：

- 启动日志里 `DRIVERCAPS`、`PHYSICALADAPTERCAPS`、`GPUMMUCAPS`、`PAGETABLELEVELDESC`、`QUERYSEGMENT4` 五类都返回 `0x00000000`。
- 查询计数表的必问项都非 0；未知类型只有 47。
- 每次查询的 `in`、`out` 字节数与该结构的大小一致；系统给的入出长度见[询问的入出长度](../../../external/dxgkrnl/adapter-startup.md#询问的入出长度)，本驱动量到的数字见 [platform.md 第 4 节](platform.md#4.%20开发板实测的输出长度)。
- 没有类型在启动序列里返回 `0xC00000BB` 以外的失败码；回归脚本只容忍 24/25/26/47 的 `0xc00000bb`。
- 显示路径下 `DISPLAY_DRIVERCAPS_EXTENSION` 与 `DISPLAYID_DESCRIPTOR` 都返回 0，否则系统在事件 549 停下。
- 级别 32 的包：34 第一次被问时日志写 `success` 与 40 位地址，35 写 `success` 与"没有 IOMMU 能力"；36～46 若被问，第一次各写一行 `not supported` 与原因，之后只在 `qai counts` 里计数，未知类型表里没有它们。这一条要在级别 32 的包上板后才能确认，未验证。
- `DRIVERCAPS` 日志行的 `misc caps` 位 0 为 1（显示变体，实现了 `DxgkDdiPresent`），只计算变体为 0；空上下文下的翻转类呈现仍然返回成功，内核日志没有新的 `E` 行。HLK 第二轮这一项已作为 `Msg` 通过。
- `DRIVERCAPS` 的 `MemoryManagementCaps` 位 4（`0x10`，`CrossAdapterResource`）为 1；用户态查询 22 的 `SupportCrossAdapterResource`（位 5）随之为 1。HLK 的 `WDDM2.4 Mandatory Caps` 第二轮在 `main.cpp` 第 69 行判这一位为 0（失败值 `0xc0000001`）；这一位为 1 时该测试应通过，未验证。
- 级别 32 的包：`misc caps` 的位 8（`0x100`，`CursorDoesNotSupportXorBlendWithMultiPlaneOverlay`）为 1，前提是同一轮日志有 `qai: DRIVERCAPS pointer caps 0x7` 那一行（报告了硬件光标）；没有那一行时为 0。这一条要在级别 32 的包上板后才能确认，未验证。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-09 | 0.0.1009.529 | 只计算变体装后 VidMm 初始化蓝屏 `0x7E`；`PHYSICALADAPTERCAPS` 的句柄是 0 |
| 2026-10-09 | 0.0.1009.1121 | 句柄填 `StartDevice` 的 `DeviceHandle`、页表段号 0：启动序列里各类型都返回 0，两趟段查询步长 104 |
| 2026-10-20 | 0.0.1020.1102 | 退役前板上读数：第 2 段预留成功后 `QUERYSEGMENT4` 首趟回 2 段，第二趟按 104 字节步长写两条描述符 |
| 2026-10-21 | 0.0.1021.2323 | 15 个类型的入出长度与返回码符合预期；未知类型只有 47；24/25 被周期询问；显示路径下 16/20 返回 0 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-LC-CAPS[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/qai.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `caps-base` | 切片 | `KMD-LC-CAPS:caps-base` | — |
| `caps-level32` | 切片 | `KMD-LC-CAPS:caps-level32` | — |

- `源码` 只写 `driver/qai.c`。`driver/ddilevel.h` 是各模块共用的头文件，写进这一行之后任何模块改它都会让本模块的读数变旧；这一行的取值由 `unit` 的 `KMD-LC-CAPS` 判。
- `unit` 运行整份核心主机自测，`KMD-LC-CAPS` 是其中的三节；别的节失败时这一项同样不通过。
- `caps-base` 在 base 档的包上整板重启，读启动查询行与 `DRIVERCAPS` 的 `misc caps`、`pointer caps` 两条细节行，再读 `kmtprobe counters` 的查询计数表。`caps-level32` 在 `wddm32` 档的包上做同样的事，另判类型 34～46 与 `MiscCaps` 位 8；需使用对应档位的驱动包运行，测完后装回基线包。
- 两个切片都整板重启而不用 `restart-gpu`：`qai: type …` 每个驱动加载只写一次，重启设备之后不再写这些行。整板重启后驱动重新加载，才有这一次启动的逐类型行。
- 跨适配器资源能力位（`MemoryManagementCaps` 位 4 与用户态查询 22 的位 5）没有探针或日志行可读，本表不判；HLK 的 `WDDM2.4 Mandatory Caps` 验证归 `TST-HLK-*`。只计算变体的 `misc caps` 位 0 为 0 同样没有板上读数：板上装的是显示变体，这一取值由 `KMD-LC-CAPS` 的“不挂 `DxgkDdiPresent`”一档覆盖。
