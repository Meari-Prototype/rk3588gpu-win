---
id: CMP-RCL-BPORT
title: 上游修复回移
paths:
  - mesa:src/gallium/frontends/rusticl/core/kernel.rs
  - mesa:src/gallium/frontends/rusticl/core/memory.rs
  - mesa:src/gallium/frontends/rusticl/mesa/util/queue.rs
  - mesa:src/gallium/frontends/rusticl/api/event.rs
  - mesa:src/gallium/frontends/rusticl/core/context.rs
  - mesa:src/gallium/frontends/rusticl/core/platform.rs
  - mesa:src/gallium/frontends/rusticl/api/memory.rs
  - mesa:src/gallium/frontends/rusticl/core/device.rs
  - mesa:src/gallium/frontends/rusticl/api/device.rs
  - mesa:src/gallium/frontends/rusticl/mesa/pipe/screen.rs
  - mesa:src/gallium/frontends/rusticl/api/kernel.rs
  - mesa:src/gallium/frontends/rusticl/mesa/compiler/nir.rs
---
# 上游修复回移

mesa 26.0.8 到 26.2.5 之间 rusticl、gallium panfrost 与 Mali 编译器的修复：哪些回移、哪些不回移。

- 本目录的文件：`README.md`（本文件）、`design.md`（回移清单与判据）、`testing.md`（怎样验证一条回移、验证记录）。

## 职责

- 负责：跟踪 mesa 26.0.8 到 26.2.5 之间 rusticl 与 panfrost 的上游修复，把与本项目 Windows 移植相关的改动回移进来。
- 负责：维护 [回移清单](design.md)，每条写明 26.2.x 的出处、修的问题与判定。
- 不负责：本项目为 Windows 收口的原创改动，分别归 [POSIX 收口](../posix/README.md)、[设备探测](../device-probe/README.md)、[目标库与导出](../target/README.md)与 [panfrost 计算能力](../panfrost-caps/README.md)。

## 方法

本地 mesa 仓库只有一个导入提交，它是 26.0.8 的源码包，没有上游历史，因此不能 cherry-pick，只能按函数移植。清单的每条按三步做：

1. 在 26.3.0-rc2 的发布说明里取条目标题原文与版本。
2. 在 26.2.5 的源码里找到改动的函数，记下文件与行号。
3. 与本项目 mesa 源码树上同名函数逐行比对，判定"回移""已有"或"不回移"。

26.1.0 重写了 Mali 编译器与图像下发。26.2.5 里很多改动所在的文件在 26.0.8 不存在，例如 `bi_repair_ssa.c`、`pan_nir_lower_tex.c`、`pan_nir_lower_image.c`。这类条目判"不回移"并写明原因：要先做几千行的重构，不属于本模块的范围。

回移按改动的文件分三块：rusticl 运行时、rusticl 编译与内核、gallium panfrost 与 Mali 编译器。清单按这三块分节。

## 与其他小模块的关系

- 回移改的是 rusticl 与 gallium panfrost 的既有代码。为 Windows 收口的改动归上面列的四个小模块。两边的改动落在同一函数时，保留 Windows 的行为，并在回执里写明。
- 回移的判据是一致性测试（OpenCL CTS）。哪条修复对应哪个测试组，见清单的"影响"列。在开发板上怎样核对，见 `testing.md`。
- 回移后要重出 OpenCL 的两档 DLL，构建方法见 [OpenCL 构建](../../opencl-build/README.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 构建](../../opencl-build/README.md)（`CMP-BLD`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[AI 推理验证](../../ai-inference/README.md)（`CMP-AI`）、[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[OpenCL 测试与一致性](../../opencl-testing/README.md)（`CMP-CTS`）
<!-- docs-tree:deps:end -->
