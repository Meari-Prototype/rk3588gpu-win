# 同步对象的测试

本文件写同步对象在主机与开发板上的测试方法、验证记录。模块的做法见 [README.md](README.md) 与 [design.md](design.md)。

## 单元测试

- `vk_wddm_sync_fence`（`src/panfrost/vulkan/tests/vk_wddm_sync_fence_test.exe`，套件 `panvk`）覆盖本模块的同步类型表次序、栅栏类型的奇偶编码与 Win32 回调、移动时记账随句柄移交；逐项内容见 [Win32 外部内存与同步的测试](../win32-external/testing.md#单测与覆盖)。
- 底座原语的单测归 [kmod Windows 后端 › 同步](../../../umd-common/kmod-win/sync/testing.md)（`UMC-KMOD`）：`pan_wddm_kmod_vm_sync`、`pan_wddm_kmod_paging`、`pan_wddm_fence_share` 覆盖监视栅栏的建毁、CPU 映射与 TDR 判定、分页栅栏、共享句柄、已排队信号值的记账与 `AllowFenceRewind` 的条件。
- 本模块的提交顺序与等待换算由开发板测试覆盖。

## 开发板测试

1. 运行计算的三项测试，确认栅栏与信号量经 `vk_wddm_sync` 走完了建、信号、CPU 等待。

   ```
   vkcompute
   ```

   结果：`RESULT pass=3`，退出码 0。

2. 运行一致性测试的时间线组。

   ```
   deqp-vk --deqp-case=dEQP-VK.synchronization.timeline_semaphore.*
   ```

   结果：通过，或按 [troubleshooting.md](troubleshooting.md) 的"读 `timeline_semaphore.device_host` 的超时"一节定位。这一组不通过时不要用 `PANVK_DEBUG=sync` 取证，它会让提交不再重叠。

3. 让一次提交失败或等待 TDR，确认设备丢失按监视栅栏饱和值上报。

   结果：`vkWaitSemaphores`、`vkGetFenceStatus` 返回 `VK_ERROR_DEVICE_LOST`，队列的后续提交持续返回同一个结果。TDR 窗口与重建设备的步骤见 [设备丢失的测试](../../commands/device-lost/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-23 | 0.0.1023.1254 | `vkcompute` 的三项计算测试全过；栅栏、信号量与分页点经 `vk_wddm_sync` 与 kmod 同步原语走通 |
| 2026-10-29 | 0.0.1029.1513 | `synchronization.timeline_semaphore.device_host` 与 `synchronization2` 的同名组每条都一直等到超时；设 `PANVK_DEBUG=sync` 时通过。摘掉"本队列自己先发后等"的等待后仍超时 |
| 2026-11-02 | 0.0.1102.407 | CPU 信号在当前值小于要发的值时带 `AllowFenceRewind` 之后，两组跑到底，没有超时：`synchronization2` 通过 600/956、失败 8，`synchronization` 通过 601/957、失败 8。失败的 8 条都是几何着色器读 64×64×8 `r32_sfloat` 三维图像的内容不对，与同步无关。`vkcompute` ARM64 与 x64 三项全过 |
| 2026-11-06 | 30.0.1106.1358 | 时间线信号量 5752 条：`Pass` 5747、`NotSupported` 5，GPU 信号被拒 0 次 |
