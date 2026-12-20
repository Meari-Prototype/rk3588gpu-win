---
id: VID-VKV-ENC
title: 视频编码
paths:
  - mesa:src/panfrost/vulkan/panvk_video_enc.h
  - mesa:src/panfrost/vulkan/panvk_video_enc_rules.h
  - mesa:src/panfrost/vulkan/panvk_video_enc_session.c
  - mesa:src/panfrost/vulkan/panvk_video_enc_params.c
  - mesa:src/panfrost/vulkan/panvk_video_enc_cmd.c
  - mesa:src/panfrost/vulkan/panvk_video_enc_rc.c
  - mesa:src/panfrost/vulkan/panvk_video_enc_exec.c
  - mesa:src/panfrost/vulkan/panvk_video_enc_h264.c
  - mesa:src/panfrost/vulkan/panvk_video_enc_h265.c
  - mesa:src/panfrost/vulkan/panvk_video_physical.c
  - mesa:src/panfrost/vulkan/panvk_video_facts.cpp
  - mesa:src/panfrost/vulkan/panvk_video_rules.h
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.h
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_cmd_pool.c
  - mesa:src/panfrost/vulkan/panvk_video_cmd.c
  - mesa:src/panfrost/vulkan/panvk_video_cmd.h
  - mesa:src/panfrost/vulkan/panvk_video_layer.c
  - mesa:src/panfrost/vulkan/panvk_video_session.c
  - mesa:src/panfrost/vulkan/panvk_video_image.c
  - mesa:src/panfrost/vulkan/panvk_image.h
  - mesa:src/panfrost/vulkan/panvk_video_queue.c
  - mesa:src/panfrost/vulkan/panvk_video_queue.h
  - mesa:src/panfrost/vulkan/panvk_vX_query_pool.c
  - mesa:src/panfrost/vulkan/panvk_query_pool.h
  - mesa:src/panfrost/vulkan/panvk_query_copy.h
  - mesa:src/panfrost/vulkan/panvk_buffer.h
  - mesa:src/panfrost/vulkan/panvk_buffer.c
  - mesa:src/rockchip/venc/venc_h264.h
  - mesa:src/rockchip/venc/venc_h265.h
  - mesa:src/rockchip/venc/venc_rc.h
  - mesa:src/rockchip/venc/venc_layout.c
  - mesa:src/rockchip/venc/venc_h265_layout.c
  - mesa:src/rockchip/venc/venc_h264_ps.c
  - mesa:src/rockchip/venc/venc_h265_ps.c
  - mesa:src/rockchip/venc/venc_h264_vectors_data.h
---
# 视频编码

编码队列与 H.264、H.265 编码。

## 职责

- 负责：Vulkan 视频编码队列族与编码队列的创建、提交与拆除；编码会话与编码会话参数的建立、更新与取回；SPS、PPS（H.265 另有 VPS）被硬件不能照办的字段的覆盖与取回；物理设备的编码能力、编码视频格式、图像格式与质量级别查询；编码输入图像与编码 DPB 图像的布局；`vkCmdEncodeVideoKHR` 的录制与执行；H.264、H.265 的 StdVideo 参数到编码库外部参数集与一帧字段的换算；参考帧的逐帧核对；码率控制（`DISABLED`、`DEFAULT`、`CBR`、`VBR`）与单帧超标重编；编码反馈查询与结果状态查询的写入。
- 不负责：编码库本身（`src/rockchip/venc` 的写表、片头写法、结果判定与码率模型），只链接与调用；视频单元的节点、电源、时钟、寄存器窗口与专利开关（GPU 内核驱动）；视频上下文、提交、栅栏、32 位映射与 `0xE0A` 取结果的内核入口（`src/panfrost/lib/kmod` 的视频一层）；运行时的会话参数存放、参数集查找与写码流函数（`src/vulkan/runtime/vk_video.c`）；3D 命令缓冲的录制与提交；非 IDR 的 I 帧、B 帧、多参考、多片、长期参考、帧内刷新、量化图、AV1 编码与 10 位编码（不支持，见 [design.md](design.md) 的"限制"）。

## 代码位置

代码在 `src/panfrost/vulkan/`，编码库在 `src/rockchip/venc/`。编码的文件只在 Windows 档编，进 `libpanvk`。

| 文件 | 内容 |
|---|---|
| `panvk_video_enc.h` | 编码的公共头：会话的编码状态（会话锁、已初始化位、码率状态、参考状态、只编帧内时的会话内存绑定）、一帧的地址与 QP、写表与结果判定的接点表、记录的换算块头、编码反馈的出参。不包含编码库的头。 |
| `panvk_video_enc_rules.h` | 纯函数：编码 profile 的受理、一种格式报不报、能力数值与质量级别属性、H.264 与 H.265 的 `stdSyntaxFlags` 位。常量取编码库的配置界与码率上限。 |
| `panvk_video_enc_session.c` | 编码会话的建与拆、会话内存的需求与绑定、`RESET` 的会话状态。 |
| `panvk_video_enc_params.c` | SPS、PPS、VPS 的覆盖表与"改过"位图，`vkGetEncodedVideoSessionParametersKHR` 的取回与覆盖位。 |
| `panvk_video_enc_cmd.c` | `vkCmdEncodeVideoKHR` 的录制与录制期的拒绝、`CONTROL` 的码率与质量级别记录、覆盖位的片头比较。 |
| `panvk_video_enc_rc.c` | 码率参数到编码库 `VENC_RC_CFG` 的换算，`CONTROL`、帧开始、帧结束与重编、失败帧跳过五个接点。 |
| `panvk_video_enc_exec.c` | 工作线程执行一帧的十四步：取地址、码率、写表、提交、等待、取结果、判定、重编、参考推进与反馈；`CONTROL` 的执行。 |
| `panvk_video_enc_h264.c` | H.264 的换算（`VENC_H264_EXT_PS` 与一帧字段）、参考核对与参考状态推进、写表与结果判定接点。 |
| `panvk_video_enc_h265.c` | H.265 的换算（`VENC_H265_EXT_PS` 与一帧字段）、参考核对与参考状态推进、写表与结果判定接点。 |
| `tests/` | 十三个主机单测：`panvk_video_enc_rules`、`family`、`physical`、`image`、`queue`、`session`、`params`、`cmd`、`rc`、`exec`、`h264`、`h265`、`query`。 |

共用文件里的编码一支：

| 文件 | 内容 |
|---|---|
| `panvk_video_physical.c` | 编码能力与质量级别查询、编码视频格式与图像格式查询、编解码操作位。 |
| `panvk_video_facts.cpp` | 视频事实的读取：适配器键的四个开关（含 `VideoEncodeH264`、`VideoEncodeHevc` 两个编码开关）与 `0xE08 VIDEO_STATE` 的读数；编码与解码两个方向共用这一份。 |
| `panvk_video_rules.h` | 报告计划（`panvk_video_plan` 的编码两位）、开关名与 profile 受理的纯函数；就绪位与 `RK_VK_VIDEO` 叠在编码行上。 |
| `panvk_physical_device.c`、`panvk_physical_device.h` | 队列族的族表（族号到种类）、编码族属性、视频查询里编解码两组的就绪位。 |
| `panvk_device.h` | 队列族的种类枚举与换算函数声明。 |
| `panvk_vX_physical_device.c` | 三个编码扩展的报出。 |
| `panvk_cmd_pool.c` | 编码族与解码族的池都给视频命令缓冲的 `ops`。 |
| `panvk_video_cmd.c`、`panvk_video_cmd.h` | 记录种类 `ENCODE`、`CONTROL` 与 `BEGIN_CODING` 的载荷、活动查询栈、覆盖位与换算钩子。 |
| `panvk_video_layer.c` | 入口层按族的种类装层，装 `vkCmdEncodeVideoKHR`。 |
| `panvk_video_session.c` | 会话的建、拆、取内存需求、绑内存与三个会话参数入口按操作类型分到编码一支。 |
| `panvk_video_image.c`、`panvk_image.h` | 编码 DPB 图像的布局、建图像核对与图像摘要；编码输入复用解码图像的布局。 |
| `panvk_video_queue.c`、`panvk_video_queue.h` | 编码队列的角色表（`MAIN`、`SHADOW_ENC`）、按字节数的提交、`ENCODE` 与 `CONTROL` 的执行分支。 |
| `panvk_vX_query_pool.c`、`panvk_query_pool.h` | 编码反馈查询池与多报告的存储、读取与复位。 |
| `panvk_query_copy.h`、`csf/panvk_vX_cmd_query.c` | 3D 队列的查询结果拷贝（按反馈值的个数搬字，带 `WITH_STATUS` 时搬状态字）。 |
| `panvk_buffer.h`、`panvk_buffer.c` | 缓冲记下绑定的内存对象与偏移，供码流的 32 位视频地址取用。 |

编码库的下列文件只链接与调用，不改：

| 文件 | 内容 |
|---|---|
| `src/rockchip/venc/venc_h264.h`、`venc_h265.h` | 外部参数集入口（`venc_h264_ext_ps`、`venc_h265_ext_ps`）、写表（`venc_h264_build_ext`、`venc_h265_build_ext`）、结果判定（`venc_h264_finish_ext`、`venc_h265_finish_ext`）、码率结果（`venc_h264_rc_result`、`venc_h265_rc_result`）、布局与配置界。 |
| `src/rockchip/venc/venc_rc.h` | 码率模型的配置、帧决定、结果与五个入口。 |
| `src/rockchip/venc/venc_layout.c`、`venc_h265_layout.c` | 重建帧四块的大小（DPB 图像布局的来源）。 |
| `src/rockchip/venc/venc_h264_ps.c`、`venc_h265_ps.c` | 库自写参数集时各字段的取值（覆盖表的依据）。 |
| `src/rockchip/venc/venc_h264_vectors_data.h` | 开发板导出的 H.264 写表向量（单测的真实输入）。 |

## 依赖

本模块在 Windows 档编进 `libpanvk` 静态库，Vulkan 驱动与 D3D12 用户态驱动各链接一份。构建依赖：

- `idep_rkvenc`：`src/rockchip/venc` 的编码库。外部参数集入口、写表、结果判定、布局与码率模型都在这里；本模块只包含它的头并调用，不改它的文件。
- `src/panfrost/lib/kmod` 的视频一层：视频上下文、提交（带 `table_bytes`）、组栅栏、32 位映射、`0xE0A` 取结果与出参核对。本模块只调用，不修改。
- 运行时的 `src/vulkan/runtime/vk_video.c`：会话参数的深拷贝与模板合并、按编号查找 StdVideo 参数集、把参数集写成码流、profile 组合的约束。本模块只实现覆盖与取回的驱动一侧。

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责、代码位置与依赖。
- [design.md](design.md)：现行设计：能力与门槛、队列族号、队列与执行、图像、会话与参数集覆盖、码率、参考核对、反馈、限制与设计选择。
- [platform.md](platform.md)：本模块引用的规范规则与原文、本机路径，以及编码库与内核共享头的事实。
- [reference.md](reference.md)：能力表、覆盖表、日志行、入口与结构、参考脚本的期望值。
- [testing.md](testing.md)：单测、探针命令、开发板步骤与验证记录。
- [troubleshooting.md](troubleshooting.md)：故障现象、原因与处理。
