# 帧提交与同步的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `pan_wddm_kmod_video_test` | 视频提交之前等分页点的判定次序（没有待等的点、点已完成、需要 GPU 等）；GPU 等待排队失败时退回 CPU 等；同一分页栅栏的点合并；按分页队列与按设备删除记录；表满 | 在 x64 测试构建目录运行 `pan_wddm_kmod_video_test.exe`，末行 `RESULT PASS` |

## 开发板测试

- 工具：VLC（会话 1，硬件解码）、`vdecprobe`。
- 步骤：硬件解码开关打开后，一边播放一边调整 VLC 窗口大小，再正常关闭 VLC。
- 判据：
  - 内核日志里 `hit an IOMMU fault` 0 行。
  - 视频上下文销毁时的汇总行 `video: paging waits before video submits on this context: gpu=<n> cpu-fallback=<n> cpu-timeout=<n> unusable-record=<n>` 中，`gpu` 大于 0，`cpu-timeout` 为 0。
  - 汇总行只在视频上下文正常销毁时写出；强行结束进程时没有这一行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-19 | 30.0.1119.2157 | 通过（视频提交之前 GPU 等分页点）：调整 VLC 窗口大小 3 个周期后正常关闭，汇总行 `gpu=429 cpu-fallback=0 cpu-timeout=0 unusable-record=0`；探针与 VLC 同时解码、大窗口拖动与调整大小的内核日志里 IOMMU 页错误都是 0 行。只拖动窗口时 `gpu=0`，因为拖动不重建视频面，提交时分页点都已完成 |
