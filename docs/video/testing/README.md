---
id: VID-TEST
title: 视频测试与验证
paths: []
---
# 视频测试与验证

解码探针、寄存器对照测试台、一致性码流测试、编码探针、回归与应用验证覆盖视频的验证。探针与一致性测试共用解析器与 MD5 口径。寄存器对照测试台在电脑上编 MPP 的解析器与 HAL，逐寄存器比较。边界：各功能模块自己的单元测试归各模块；回归脚本的其它步骤归测试与诊断工具。各探针与验证工具已实现，验证记录见各微模块的 testing.md；限制见各微模块的边界一节。

## 下级模块

<!-- docs-tree:begin -->
- [解码探针](vdecprobe/README.md)（`VID-TEST-VDEC`）：vdecprobe：内置码流、直接提交、读回 CRC，逐格式扩展。
- [寄存器对照测试台](reg-oracle/README.md)（`VID-TEST-ORCL`）：电脑上编 MPP 的解析器与 HAL，同一码流逐寄存器比较；MPP 不进仓库。
- [一致性码流测试](conformance/README.md)（`VID-TEST-CONF`）：按帧 MD5 对照的一致性码流运行器。
- [编码探针](vencprobe/README.md)（`VID-TEST-VENC`）：vencprobe：编码后用软件解码算 PSNR。
- [D3D12 视频探针](d3d12probe-video/README.md)（`VID-TEST-D12V`）：d3d12probe 的视频组：经 D3D12 视频接口核对能力、解码、编码、视频处理与队列查询，另有不访问 GPU 的纯逻辑组。
- [Vulkan 视频探针](vkvdec/README.md)（`VID-TEST-VKV`）：vkvdec：经 Vulkan 视频接口核对能力、同步与逐帧解码结果，离屏、只用 Vulkan 加载器。
- [回归与应用验证](apps/README.md)（`VID-TEST-APPS`）：回归一步；Media Player、Edge、Chrome；WebRTC 与录屏编码。
<!-- docs-tree:end -->
