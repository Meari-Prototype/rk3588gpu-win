# 上下文与提交私有数据的测试

- 文档号：`KMD-UAPI-SPRIV`。

本文件写两份私有数据的测试手段、开发板判据与验证记录。字段与返回码见 [reference.md](reference.md)。

## 主机单元测试

- KMD-UAPI-SPRIV submitclass（`test/hosttest_core.c` 的一节，跑 `test\run-core.ps1`）：核 `driver/dispout_calc.c` 的 `RkgDispCalcSubmitClass` 与两个原因串函数。输入取开发板上实际收到的值与记录的形状：dwm 的 Present 空包（提交标志 0x2、DMA 0、UMD 段 0、头 `'DBLT'`）、用户态普通提交（提交标志 0、DMA 464、KMD 与 UMD 都 336、头 `'SKGR'`）、呈现记录（DMA 88 或 528、UMD 段 0、头 `'SKGR'`、`Flags` 0x0002），另有魔数对但标志不对、两个标志同时置、版本不符、头读不全、`ContextSwitch`、DMA 与 UMD 段都为 0 这些分支。
- 命令与结果：`pwsh -NoProfile -File test\run-core.ps1`；最后一行 `RESULT: PASS`，KMD-UAPI-SPRIV 一节无失败。
- 结构大小由共享头的编译期断言保证。

## 开发板测试

测试工具是 `kmtsmoke`，它按真实路径建上下文、提交、等 fence。

1. 跑不带参数的模式，看 `RESULT PASS`。这一步覆盖 `RKG_CTX_PRIV`（队列数 1）与 `RKG_SUB_PRIV`（一条子队列）。

   ```
   C:\rock5t\drivers\rk3588gpu\<包>\kmtsmoke-arm64.exe -Timeout 5000
   ```

   结果：`RESULT PASS`，退出码 0。

2. 跑 `-DryRun`，只建到 `CreateContextVirtual` 就拆除。

   ```
   C:\rock5t\drivers\rk3588gpu\<包>\kmtsmoke-arm64.exe -DryRun
   ```

   结果：`RESULT PASS`；这一步单独判 `RKG_CTX_PRIV` 是否被接受。

3. 跑 `-Submits 16` 与 `-Contexts 8 -Submits 16`，覆盖多次提交与多个上下文各一份私有数据。

   ```
   C:\rock5t\drivers\rk3588gpu\<包>\kmtsmoke-arm64.exe -Timeout 5000 -Submits 16
   C:\rock5t\drivers\rk3588gpu\<包>\kmtsmoke-arm64.exe -Timeout 5000 -Contexts 8 -Submits 16
   ```

   结果：两条都 `RESULT PASS`。

4. 需要多队列时加 `-Queues <k>`（1～8），覆盖 `QueueIndex`、每队列环长与优先级。

   ```
   C:\rock5t\drivers\rk3588gpu\<包>\kmtsmoke-arm64.exe -Queues 3 -Submits 4
   ```

   结果：`RESULT PASS`；`QueueCount` 超过本板 CS 槽数时预期被拒，工具记 INFO 不记 FAIL。

- 第 1、2、3 步由回归脚本 `tools/run-stage2-t4b.ps1` 依次执行。
- 内核日志侧的核对点：建上下文出现 `sched: wddm group ... built`，提交出现 `ddi: submit fence ... queue submission(s)`（每个上下文前 32 次逐次都有，之后每 1024 次一行）。
- 呈现记录入队后，摘要行的后缀是 ` (present blt)`；停设备时 `present blt submit counts` 行的 `record` 是入队次数、`null` 是 Present 空包数、`bad` 应为 0。
- `RKG_SUB_QUEUE` 的 `FenceGpuVa`、`FenceValue` 只在用户态误填时才出现 `W` 行；正常路径没有这一行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1016 | `kmtsmoke` 的 `-DryRun`、单次提交、16 次提交、8 上下文各 16 次提交全部通过 |
| 2026-10-11 | 0.0.1011.324 | 3 队列与 8 队列的建上下文各一次，一次提交带 3 条独立的流，`QueueIndex` 非 0 的路径都通过 |
