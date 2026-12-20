# MCU 启动与全局接口的测试

本文件写本模块的主机自测、开发板测试入口、判据和验证记录。

- 文档号：`KMD-FW-BOOT`。

## 主机自测

主机自测编译驱动同一份 `csffw.c`，覆盖本模块的纯逻辑部分：

| 组 | 覆盖什么 |
|---|---|
| 控制区校验 | `CsfGlbCheck` 在镜像自带的共享段数据上通过（`instr_features` 为 `0x71`）；`group_num` 越界、input/output VA 越界或跨段尾、CSG0 `stream_num` 小于 8、CSG1 字段与 CSG0 不同、CS1 `features` 与 CS0 不同都会被拒，且 `BadGroup`/`BadStream` 指对位置 |
| 定时器换算 | `CsfConvTimeout`：24 MHz 下 10000 µs 得 `0xEB`、800 µs 得 `0x13`；频率为 0 得 `0xFFFFFFFF`（GPU 计数器源） |
| `req` 位操作 | `CsfToggleReqs` 翻转 bit8（`0x48E` 与 `0x58E` 互换）；`CsfUpdateReqs` 把 ack 的 bit26 写入 req（`0x48E` 到 `0x0400048E`）；初始化的 update 加 toggle 组合得 `0x48E` |

在电脑上编译并运行自测，需要 MSVC x64、python 与 `firmware/mali_csffw.bin`。

```
pwsh -NoProfile -File test\run.ps1
```

结果：`test\out\compare.txt` 最后一行的差异数为 0；`test\out\hosttest.txt` 里没有 `FAIL`。

启动失败现场用到的两个纯函数（`driver/mcupt.c` 的 `McuPtVerify`、`McuPtFaultDecode`）在内核主机单测的 KMD-FW-BOOT 组里：

| 组 | 覆盖什么 |
|---|---|
| KMD-FW-BOOT 页表核对 | 按开发板实测的地址建表（根表 `0xefaf6000`，入口段 VA 0 → `0xefb1a000`，共享段 VA `0x04000000` → `0xefbce000`）：一致；L1 或 L3 描述符为 0 时停在该级；L3 指向别的页时报物理地址不符；L2 表描述符指向池外时报指向池外 |
| KMD-FW-BOOT 故障位判读 | 开发板实测的失败现场（`MMU RAWSTAT 00010000`、`GPU_FAULTSTATUS 0`、AS0 `FAULTSTATUS 0`）判为 AS0 命令完成、无故障；bit0 或只有 `FAULTSTATUS` 判为 AS0 页错误；`GPU_FAULTSTATUS` 异常 `0x80` 按 JASID 分出 MCU 与用户地址空间 |

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：末行 `SELFTEST-CORE: PASS`。

启动、门铃与等应答都访问硬件，只能上板测试，见下。

## 开发板测试

工具是 `tools/gpudiag.ps1`，经 Escape 发诊断码，需要管理员。

1. 重启显示设备，让 `StartDevice` 重跑 bringup。首次启动的 MCU 只能由 `StartDevice` 或回到 D0 的 bringup 触发，没有诊断码。

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：驱动日志出现 `fw: MCU_CONTROL = AUTO`、`fw: MCU booted after`、`glb: init`、`glb: CFG request acked` 四行。

2. 引擎在 READY 时先停引擎，否则 PING 被拒。

   ```
   pwsh -NoProfile -File tools\gpudiag.ps1 engine stop
   ```

3. 发三次 PING。

   ```
   pwsh -NoProfile -File tools\gpudiag.ps1 ping -Count 3
   ```

   结果：每次都是 `acked`，并打印往返微秒数。

4. 读一次控制区，核对版本与布局。

   ```
   pwsh -NoProfile -File tools\gpudiag.ps1 mcu 0x04000000 32
   ```

   结果：第一个字是 `0x01050000`。

5. 整卡复位之后重启一次，核对复位之后固件仍能启动。按 TDR 测试的[造整卡复位](../../recovery/tdr/testing.md#造整卡复位)把开关 `EngineReset` 写 0 并重启 GPU 设备，运行 `d3d12probe -hang`（`RK_D3D12=1`；开发板上一次运行整卡复位两次），等日志有两行 `tdr: RestartFromTimeout done`。再把 `EngineReset` 改回 1，重启 GPU 设备一次：这一次重启既是要测的复位之后的启动，也让开关恢复生效。多轮时每轮之间隔至少 60 s（`TdrLimitTime` 内第 6 次整卡复位蓝屏 `0x117`）。

   结果：`fw: MCU booted after`、`start device: engine reset 1`，问题码 0；没有 `E fw:`、`E BROKEN` 与 `active fault … cleared by force reset`。

## 判据

| 判据 | 期望 |
|---|---|
| MCU 启动 | 1 s 内出现 `JOB_INT_RAWSTAT` 的 bit31，日志有 `fw: MCU booted` |
| `MCU_STATUS` | 记进日志即可，不作判据 |
| 控制区版本 | `0x01050000` |
| 控制区布局 | 校验通过，日志有一行 `glb: input_va` |
| CFG 应答 | 100 ms 内出现 `glb: CFG request acked` |
| PING | 每次 `acked`；驱动日志的 `acked after` 为十几微秒，工具的 `elapsed` 约 11 ms（含 Escape 往返与日志读取） |
| 无故障 | `MCU_STATUS` 不为 3；`MMU_INT_RAWSTAT` 低 16 位为 0 |
| 停机 | `MCU_STATUS` 到 2，`halt_status` 为 0 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-13 | 未查到 | 启动成功；控制区版本 `v1.5.0`、布局与镜像一致；3 次 PING 全部应答，单次 14～15 µs（轮询） |
| 2026-10-21 | 未查到 | 开机 bringup 里 MCU 34 µs 启动（轮询），CFG 应答在 3 ms 内到齐，均为 `by poll` |
| 2026-11-29 | 30.0.1129.801 | 失败：整卡复位返回之后 3.4 ms，显示 IOMMU 组 0 越界读页错误（IOVA `0xa4f3e140`），停机交回时组 0 由强制复位清零（`status 0x0000020b`）；之后重启 GPU 设备，`Failed to boot MCU (status=enabled) within 1000 ms`，`MCU_STATUS=1`、`GPU_STATUS=00000001`、`RAWSTAT mmu=00010000`，无页错误、无总线错误，AS0 页表核对两段 `match`。同一驱动包普通重启 GPU 设备 10 次全部启动成功 |
| 2026-11-29 | 30.0.1129.954 | 通过。整卡复位 3 轮（`d3d12probe -hang`，`HwSch` 为 0）之后重启 GPU 设备，三轮 `fw: MCU booted after 35 us`、`42 us`、`35 us (by poll)`，问题码 0，`E fw:`、`E BROKEN` 与 `active fault … cleared by force reset` 0 行。普通重启 GPU 设备：30.0.1129.801 上 10 次、本包 3 次，每次 `MCU booted`、问题码 0 |

本板取到的首次启动记录都是 `by poll`：`StartDevice` 的 bringup（工具发不出启动请求）。中断模式（`by irq`）的记录来自复位后的重启，见[平台规则](platform.md#本板实测值)与[固件重载的测试](../reload/testing.md)；`by irq` 下的 PING 与 CFG 应答没有单独记录。回到 D0 的启动也没有记录，见[固件重载的平台规则](../reload/platform.md#本板实测)。
