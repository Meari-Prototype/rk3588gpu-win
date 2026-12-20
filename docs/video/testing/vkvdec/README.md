---
id: VID-TEST-VKV
title: Vulkan 视频探针
paths:
  - mesa/tests/vkvdec/vkvdec.c
  - mesa/tests/build-tests.ps1
---
# Vulkan 视频探针

vkvdec：经 Vulkan 视频接口核对能力、同步与逐帧解码结果，离屏、只用 Vulkan 加载器。

## 职责

- 负责：在离屏、无窗口的条件下核对本驱动报出的视频扩展、视频解码队列族与四种编码的能力；核对视频队列与 3D 队列之间的时间线与二值信号量同步；用内置向量逐帧解码四种编码并比对摘要；核对 10 位段、错误码流与多会话；输出每项一行 `TEST` 与末行 `RESULT`。
- 不负责：生成码流与参照（向量来自 `mesa/tests/vdecprobe` 的头文件，本程序只包含、不编译其中的源文件）；给出驱动是否正确的完整结论（摘要相同只说明这一段的解码结果一致，一致性测试、性能与长时间压力由别处安排）；编码的接口；在屏幕上绘制任何内容。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/vkvdec/vkvdec.c` | 探针的全部实现：加载器与入口、选设备、能力查询、四种编码的向量解析与 StdVideo 填写、一次解码的组织、读回与摘要、同步、错误码流与多会话。 |
| `mesa/tests/build-tests.ps1` | 构建入口。程序表里的 `vkvdec` 一条给出目录、包含路径与依赖；只编 x64 与 ARM64，x86 档不含它。 |
| `mesa/tests/vdecprobe/` | 向量与解析头。探针只包含头文件，不编译其中的源文件。 |

## 依赖

- Vulkan 加载器 `vulkan-1.dll`。程序运行时用 `LoadLibraryW` 装载它，全部入口经 `vkGetInstanceProcAddr` 与 `vkGetDeviceProcAddr` 取，不链接 Vulkan 导入库。
- `mesa/tests/vdecprobe` 的四份向量头与四份解析头：H.264 的 `vdecprobe_vectors.h`、`vdecprobe_h264.h`，HEVC 的 `vdecprobe_hevc_vectors.h`、`vdecprobe_hevc.h`，VP9 的 `vdecprobe_vp9_vectors.h`、`vdecprobe_vp9.h`，AV1 的 `vdecprobe_av1_vectors.h`、`vdecprobe_av1.h`。
- 运行时的系统库只有 `vulkan-1.dll` 与 Windows 的一般系统库；不链 d3d11、dxgi、mfplat 等导入库。

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责、代码位置与依赖。
- [design.md](design.md)：离屏与加载器、选设备、六组测试的组织、向量与摘要口径、跳过规则。
- [testing.md](testing.md)：构建命令、各组的命令与判据、开发板步骤与验证记录。
