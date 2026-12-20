# 虚拟机进程的权限与优先级的测试

- 文档号：`VRT-KPV-PROC`。

本文件写本模块的主机单测、上板看哪两行日志、判据是什么，以及验证记录。两处判定与日志原文见 [README.md](README.md)。

## 主机单测

判定是 `driver/vmpolicy.h` 里的 `RkgPvAdminGranted` 与 `RkgPvSkipImagePrioMap`，都是仅头文件的 `static __inline`。单测编进主机自测的 `hosttest_core`。

1. 在仓库根目录编译并运行主机自测。

   ```
   pwsh -NoProfile -File test\run-core.ps1
   ```

   结果：`compile: ok (0 warnings)`；末行 `RESULT: PASS`。
2. 看 `=== summary` 里的 `VRT-KPV-PROC vm-process` 一行，必须是 `<n> passed, 0 failed`。

组覆盖什么（`test/hosttest_core.c` 的 H42 组）：

| 情形 | 判据 |
|---|---|
| 非虚拟机进程 + 令牌不是管理员 | 管理员位为假 |
| 非虚拟机进程 + 令牌是管理员 | 管理员位为真，与不做本模块收紧时相同 |
| 只有 `VirtualMachineProcess` 或只有 `VirtualMachineWorkerProcess`，令牌是管理员 | 管理员位一律为假 |
| 两个标志都有，令牌是管理员 | 管理员位一律为假 |
| 跳过按映像名的映射 | 分类 0 不跳；分类 1、2、3 都跳 |
| 位字段传非 1 的非零值 | 仍按虚拟机进程处理 |
| 取不到进程对象（按分类 0 传） | 结果与只按令牌判的结果逐字相同 |
| 两行日志"只记第一次" | 第一次回真、第二次回假，两个原因各占一位 |

改了内核代码还要运行一次正式构建，两个变体 0 错误 0 警告。

## 开发板测试

工具：`tools\virt\run-in-guest.ps1` 在来宾里运行一个建 D3D 设备的程序，宿主上看内核日志。

1. 来宾启动、PowerShell Direct 可用之后，在来宾里运行一次 D3D 测试程序。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name d3d11 -Probe <包里的 d3d11probe.exe>
   ```

   结果：末行 `RESULT exit=<n>`。
2. 在宿主上找建设备那一行。

   结果：`ddi: create device %p: VM process, admin rights not granted (process %p, class %u, name %wZ, token admin %u, pid %p); later VM devices are only counted #%ld`。
3. 在宿主上找建上下文那一行。

   结果：`ddi: create context on device %p: VM process, image-name priority map skipped (process %p, class %u, name %wZ); later VM contexts are only counted #%ld`。
4. 运行一轮回归，确认非虚拟机进程的行为没变。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1
   ```

   结果：末行 `RESULT: PASS (0 failed step(s))`，退出码 0。

判据：

- 建设备那一行里的 `token admin 1` 说明宿主的令牌判"是管理员"。同一行的 `name=` 是来宾进程的名字。来宾进程的调用在宿主 vmmem 上下文里执行 `[推断]`；这种情况下管理员位仍为假，是本模块要看到的结果。
- 两行各只写第一次。`#N` 只在第一次那一行出现，日志不随来宾建设备次数增长。
- 非虚拟机进程不受影响：管理员进程的诊断类 Escape 仍然放行，非管理员进程仍然被拒（`driver/escape.c` 的 `RkgDxgkEscape` 权限段）。
- 回归 0 失败说明宿主的普通程序仍然能建上下文与提交。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1606 | 第 1～3 步通过：来宾 `csrss.exe` 建设备时一行 `VM process, admin rights not granted`，来宾 `dwm.exe` 建上下文时一行 `image-name priority map skipped`。第 4 步整套回归没有运行 |
