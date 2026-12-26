# 旧格式解码的测试

上级：[旧格式解码](README.md)。设计见 [旧格式解码的设计](design.md)。

本文件写旧格式解码在电脑上的单测与开发板测试的判据。解码器状态、公共层的块与结束帧、能力表、两侧接线与探针的判据分别在 [解码器状态](../decoder/testing.md)、[视频前端公共层](../core/testing.md)、[能力表](../caps/reference.md)、[解码探针](../../testing/vdecprobe/testing.md)；本文件只写旧格式接入自己的部分。

## 单元测试

纯逻辑与着色器两份都登记在 mesa 源码树（`d3d10umd_video_native_state` 在 `src/rockchip/vcore/meson.build`，套件 `rkvcore`；`d3d10umd_video_native_nir` 在 `src/panfrost/lib/kmod/meson.build`，套件 `panfrost`），只在 x64 主机上运行，不需要安装本驱动。在 `rk3588gpu-win` 目录下运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "d3d10umd_video_native_state_test d3d10umd_video_native_nir_test"
```

| 组名 | 被测的部分 | 与旧格式拷贝有关的覆盖 |
|---|---|---|
| `d3d10umd_video_native_state` | `VideoNativeState.h` | 线性字节下标与 CPU 参照取样（176 × 144 的四个参考点：0、25343、25344 与 38014，色度的 Cr 是 +1 字节）；1920 × 1080 的最大下标 3,125,759 小于 FrameSize 3,133,440；两次绘制的规划（亮度 1920 × 1080、色度 960 × 540，176 × 144 与 48 × 48 的最小档）；源块装不下（176 × 144 的块配 352 × 288 的目标，需要 50,863、源只有 40,960）、宽高为 0、行距放不下一行的拒绝与原因字段名；奇数尺寸收下（开发板实测 vp8-own-006 是 175 × 143 的帧，布局按对齐后的 176 × 144：Pitch 176、ChromaOffset 25344、FrameSize 40,960，亮度画 175 × 143、色度画 88 × 72，最大下标 38,015）。期望值取自参考脚本算出的布局与取样下标（脚本与输出不入库） |
| `d3d10umd_video_native_nir` | `VideoNativeNir.h` | 片元着色器的下标算式经常量折叠与 `nativeSample` 逐点相同（176 × 144 一块假数据，每字节取下标的低 8 位，亮度 144 行、色度 72 行全扫）；亮度、色度 2 个变体用板上 Mali-G610 的 gpu_id 照 gallium panfrost 建片元着色器状态与编缺省变体的次序编出机器码（系统值与资源下标两步用驱动的同一份实现），途中在驱动断言 `first_ubo_is_default_ubo` 的同一处核这一位；编完核 `Pitch`（亮度、色度两个变体）与 `ChromaOffset`（色度变体）确实被推入 FAU，机器码没有常量的内存读 |

## 开发板测试

拷贝本身的绘制（texel buffer 视图的建立、两次绘制、3D 状态的保存与还原、绘制计数与日志）在电脑上没有可运行的绘制单测（电脑上没有本驱动的适配器），由解码探针的 `-d3d11legacy` 与 DXVA2 的四组（`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8`）覆盖（判据见 [解码探针的测试](../../testing/vdecprobe/testing.md)）：两接口解出的 NV12 与同一码流经直接提交组解出的原生缓冲换算成 NV12 之后逐字节相同，拷贝算式或绘制的任何差错都会破坏逐字节相同。

用户态日志判据（第 2 步开旧格式之后）：

- 没有拷贝的拒绝行（规划、视图、建立、保存、绘制各原因的第一行与计数）。
- 拆设备时的合计行 `video: native copy totals …` 里成功次数等于已解帧数。

关掉主解码单元时的报出与解码是切片 `VID-D11V-LEGCY:vdec0-off`（同目录 `board-checks.psd1`）：运行器写 `Parameters\VideoEnable` = 0 并重启 GPU 设备（`VideoLegacy` 为缺省 1），组末写回原值再重启一次。会话 0 运行 `vdecprobe -d3d11legacy`，控制台会话运行 `vdecprobe -d3d9mpeg2`，两步的探针都 `fail=0`、`exit=0`、退出码 0，内核日志干净；探针退出后按进程号取用户态驱动日志的能力汇总行（D3D11 一侧是 `video: caps summary`，D3D9 一侧前缀 `d3d9ddi:`），判 `video-enable=0`、节点映射里 `VDPU381=0` 而 `VDPU121` 非 0，六个旧格式 profile 在 `reported` 里，H.264、HEVC 两行、VP9 两行与 AV1 在 `not-reported` 里且原因是 `node-unavailable`（D3D9 一侧判 MPEG-2 报出与 H.264、AV1 两行的原因）。期望由能力表的规则推出（[能力的参考](../caps/reference.md)里“被报出要同时满足四条”的第 3 条：VDPU121 的六行只看本单元有节点，另四种格式要 vdec0 在运行）。D3D9 一侧的 VP8 有 `-d3d9vp8` 组（18 段逐段一项），本切片只跑 MPEG-2 的一组，VP8 的读数另取。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-19 | 未上板 | 电脑上 x64 单测：`VideoNativeState: pass=41 fail=0`、`VideoNativeNir_test: OK (663 checks)`；同批公共单测（能力、解码器状态、格式、10 位、公共层、D3D9 能力与状态）末行与开工基线相同，`VideoCore: pass=257 fail=0` |
| 2026-11-21 | 未上板 | 电脑上 x64 单测（奇数尺寸规划与拷贝前 CPU 等待两处改动之后）：`VideoNativeState: pass=47 fail=0`（多出的 6 项是奇数尺寸的规划用例）、`VideoNativeNir_test: OK (663 checks)`、`rkvcore_decode: all checks passed`（旧格式结束帧的次序改核 CPU 等待）、`d3d10umd_video_legacy_state: all checks passed` |
| 2026-11-21 | 未上板 | 电脑上 x64 单测（`0xE08` VDPU121 计数快照与复位窗口延迟完成补提之后）：`pan_wddm_kmod_video_test` `RESULT PASS`、`d3d10umd_video_legacy_state: all checks passed`、`rkvcore_decode: all checks passed`（含坏码流末帧报错触发后台复位 → 拆旧解码器 → 新建解码器首帧落入复位窗口补提后再拷贝的端到端序列） |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-D11V-LEGCY[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcore/VideoLegacyState.h`、`mesa:src/rockchip/vcore/VideoNativeState.h`、`mesa:src/gallium/frontends/d3d10umd/video/VideoNativeNir.h` | — |
| `vdec0-off` | 切片 | `VID-D11V-LEGCY:vdec0-off` | — |

- `code` 取 [README.md](README.md)"代码位置"表里只属于旧格式的三个文件；公共层、能力表与两侧的 DDI 文件是各视频模块共用的，不写进来。
- 单元测试一节的几个单测在 mesa 的构建目录里运行，本表暂不列 `L2` 行。
