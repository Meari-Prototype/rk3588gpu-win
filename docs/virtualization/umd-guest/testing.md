# 用户态的来宾适配的测试

本文件写本中模块上板的共用步骤、四个小模块的测试入口与验证记录汇总。每个小模块自己的步骤、判据与验证记录见它的 `testing.md`。

## 共用步骤

四个小模块在同一次上板里验，下面几步是共用的。各模块的步骤穿插在共用步骤之间，先后写在各模块的文件里。

1. 生成驱动包。先生成三份 D3D 用户态驱动、Vulkan 包与 OpenCL 包，再用 `tools\build.ps1` 合成一包。
2. 装上驱动包，用原启动项重启。
3. 开虚拟机监控程序，重启一次。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 arm
   ```

   结果：`WINDOWS UP`；`hv-boot.ps1 status` 的末行报 `from=probe`。
4. 核对 `GpuPv` 为缺省（没有这个值或为 1，半虚拟化缺省开）。值为 0 时删去它，再重启 GPU 设备。

   ```
   reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v GpuPv
   reg delete HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v GpuPv /f
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：内核日志有 `start device: gpu-pv 1`。
5. 建虚拟机。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Vm
   ```
6. 各模块的步骤运行完之后收尾：删虚拟机，正常重启一次。`GpuPv` 保持缺省，不用删。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Remove
   ```

   结果：`hv-boot.ps1 status` 报 `from=original`、`original=Off`；来宾硬盘 `rk-guest.vhdx` 保留。

开工前先确认两件事：开虚拟机监控程序的那次启动可能停止响应或蓝屏；画面停止响应时要有人手动断电重启。全程不插拔线缆，来宾里的程序不出现在宿主屏幕上。

## 四个小模块的测试

| 小模块 | 主机测试 | 上板看什么 | 步骤、判据与验证记录 |
|---|---|---|---|
| D3D 用户态驱动 | `d3d10umd_umd_policy` | 宿主 `pv adapter: 0`、来宾 `pv adapter: 1`、注册表设值后 `fl=10_0` | [d3d/testing.md](d3d/testing.md) |
| kmod Windows 后端 | `pan_wddm_priv_msg` | 宿主内核日志里没有拒绝行，没有页错误 | [kmod/testing.md](kmod/testing.md) |
| Vulkan 与 OpenGL 的注册 | 无，判据都在板上 | 来宾 `LOADER` 三行、Vulkan 与 OpenGL 报出本 GPU、`clprobe` 通过 | [icd/testing.md](icd/testing.md) |
| INF 与驱动库 | 主仓库脚本自测 | 建盘计划里有 `C:\rock5t\tmp` 与整目录拷贝，没有往 `System32` 拷文件的步骤 | [inf/testing.md](inf/testing.md) |

判读与不判失败的情形写在各自的文件里。`vulkan-1.dll` 不在来宾时，Vulkan 两项记"缺加载器"。`wgltri` 在会话 0 里无法创建 WGL 上下文时，记原因。两者都不判失败。

## 不作通过条件

硬件认证测试的虚拟机一组、`WDDM2.7 - NonDX Paravirtualization` 六项，以及 `Verify run from driver store support and file versioning (Graphics Drivers)`。搭好 HLK 环境后加运行，结果写进对应小模块的验证记录。

## 验证记录

每个小模块一行，明细写在它的 `testing.md` 里。

| 小模块 | 日期 | 驱动包 | 结论 | 证据目录 |
|---|---|---|---|---|
| — | — | — | 尚无开发板验证记录。 | — |
