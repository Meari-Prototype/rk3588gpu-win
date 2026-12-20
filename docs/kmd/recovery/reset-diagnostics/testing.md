# 复位诊断信息的测试

本文写本模块的主机自测、开发板测试、验证记录与未覆盖项。

## 1. 单元测试

- 主机自测不覆盖本模块的 DDI 本体：`test/` 下的用例不引用 `reset.c`，也不直接调用 `CollectDbgInfo`。`[推断]`
- 环读取函数 `GpuLogRead` 没有单独的用例。
- 第二版入口的载荷判定是纯函数（`RkgHwqTdrPlan`），由主机单测的硬件调度组覆盖。

## 2. 开发板测试

1. 装入驱动包，确认引擎是 `READY`。

   ```
   gpudiag engine info
   ```

2. 制造一次 TDR。注入原因 1 后提交一个有时限的作业。

   ```
   gpudiag engine fault 1
   kmtsmoke.exe -Timeout 10000
   ```

   结果：日志出现 `I ddi: CollectDbgInfo reason 0x141 buffer …`；`ResetEngine` 之后出现 `reason 0x117` 的第二次调用。

3. 取驱动日志并检查三件事。

   ```
   Get-Content C:\rock5t\gpu\logs\rk3588gpu-kernel.log -Tail 400
   ```

   结果：
   - 两条 `CollectDbgInfo` 行，`buffer` 长度非 0。
   - 没有 `CollectDbgInfo at irql …: log not copied` 行（表示调用在 PASSIVE）。
   - 没有 `cannot allocate the 16 KiB CollectDbgInfo staging buffer` 行。

4. 跑整套回归。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1
   ```

   结果：故障注入与 TDR 两步 PASS，全程没有 `0xD1` 蓝屏。

5. 重启设备，让 StopDevice 把环写进文件，核对 DDI 计数。

   ```
   pnputil /restart-device /instanceid "<设备实例 ID>"
   ```

   结果：`I diag: stop device: ddi counts: … CollectDbgInfo=2 …`。

> 注意：`CollectDbgInfo` 行出现在 TDR 窗口里。用 `pnputil /restart-device` 之后的日志偏移取窗口时，这些行会在窗口之前。

## 3. 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-10 | 0.0.1010.2233 | `-Hang` 触发 `0xD1`；kd 栈定位到 `CollectDbgInfo → GpuLogRead` 写分页缓冲 |
| 2026-10-11 | 0.0.1011.9 | `-Hang` 不蓝屏；同一次 TDR 里 `CollectDbgInfo` 调用两次，均在 PASSIVE；后续正常链 PASS |
| 2026-10-11 | 0.0.1011.35 | `-Hang` 的 TDR 中两次调用，`BufferSize` 16 MiB |
| 2026-10-21 | 0.0.1021.1139 | 回归的注入与 TDR 全程无 `0xD1`，诊断通路未回退 |

## 4. 未覆盖项

| 项 | 状态 |
|---|---|
| IRQL 高于 PASSIVE 的调用 | 未观察 |
| 高于 DISPATCH 的调用 | 未观察 |
| 暂存区分配失败 | 未观察 |
| 忙标志被占用 | 未在板上构造 |
| `pBuffer` 为空或 `BufferSize` 为 0 | 未在板上构造 |
| `BufferSize` 小于 16 KiB | 未在板上构造 |
| `Reason` 不是 TDR 的两码 | 未观察 |
| 拷贝内容的完整性（16 KiB 边界、环回绕） | 未逐字节核对；只确认长度与行格式 |
| 第二版入口与 TDR 载荷 | 未在板上观察 |
