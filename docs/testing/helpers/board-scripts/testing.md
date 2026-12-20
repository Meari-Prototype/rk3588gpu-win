# 开发板辅助脚本的测试

- 文档号：`TST-HLP-SCRPT`。

本文件记电脑上的离线验证覆盖与开发板上的验证记录。各脚本的用法、判据与退出码见 [README](README.md)；板上代理的接口见 [reference.md](reference.md)。

## 电脑上的离线验证

### 板上代理

`board-agent.ps1` 里不依赖开发板硬件的动作（`now`、`umdmark`、`umdlogs`、`klen`、`kread`、`kread-gz`、`kjudge`、`-KeepHex` 筛行、`wait-klog` 增量读、`run-step` 步骤时限、`step-kill` 与参数核对）均通过离线回归验证，详见[回归测试脚本 › 判据运行器的离线验证](../../board/regression/testing.md#判据运行器的离线验证)。

### 按组件安装

`install-resident.ps1` 支持 `-DryRun` 演练按组件安装计划，不改系统、不连开发板。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1310 | `display-mode.ps1 -Query` 经 ssh 在两条路径上都进了会话 1：旧路径读到 `\\.\DISPLAY5`（虚拟显示器）1920×1080 60 Hz；新路径这次落到 Microsoft Basic Display Driver，读到 `\\.\DISPLAY1` 64 Hz。`-Rotate 90` 在后者上返回 `DISP_CHANGE_BADMODE`，退出码 1，有 `RESULT` 行。旋转生效未验证 |
| 2026-10-22 | 0.0.1022.1404 | `-Rotate 180` 返回 `DISP_CHANGE_SUCCESSFUL`，`changed=yes`、`orient=2`，但 Linkr 全黑：脚本这次没换宽高是对的（180° 尺寸不变），黑屏的原因是驱动返回的旋转与请求的不一致，见 [屏幕旋转的测试](../../../display/topology/rotation/testing.md) 的验证记录。`-Rotate 90` 仍返回 `DISP_CHANGE_BADMODE`，脚本没对换宽高 |
| 2026-10-22 | 0.0.1022.1515 | `-Rotate 90`、`-Rotate 270` 请求的是 1080×1920（脚本已对换），`request:` 一行输出成 `rotation 90 deg (dmDisplayOrientation 1) x1920`：宽度那一格的写法错了（`${($req.W)}` 不是子表达式），取值本身是对的。请求行改为 `1080x1920` |
| 2026-10-22 | 0.0.1022.1813 | `request:` 一行输出成 `rotation 90 deg (dmDisplayOrientation 1) 1080x1920`、`rotation 0 deg (dmDisplayOrientation 0) 1920x1080`。四种角度都返回 `DISP_CHANGE_SUCCESSFUL`、`changed=yes`，`RESULT` 行的 `after=` 与 Linkr 截图一致 |
