# 格式能力的平台规则

本文件写格式问答受到的系统约束与 Mali-G610 的硬件事实。

## D3D 运行时的规则

| 规则 | 条件 | 运行时的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 同族答案必须一致 | 建 10.1 设备之后 | 逐族核对、失败码与"只容忍少报"见 [D3D 运行时 › 建设备后的格式校验](../../../external/d3d-runtime/README.md#建设备后的格式校验) | 族内取交集，宁可全族少报一档；拿不准的位不报 | 开发板实测 |
| `NOT_SUPPORTED` 只对名单 | 任何设备档 | 这一位只对能力表列出的 XR_BIAS 与视频格式合法；WDK 头写得更窄，只许 XR_BIAS | 名单外不认识的格式返回全 0，不用这一位作为最后的处理 | `[SDK: um/d3d10umddi.h:455]`、`[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d10umddi/nc-d3d10umddi-pfnd3d10ddi_checkformatsupport]` |
| 采样档的三个固定答案 | `CheckMultisampleQualityLevels` | `SampleCount == 1` 必须返回 1；0 或大于 32 必须返回 0 | 其余按硬件答 | `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d10umddi/nc-d3d10umddi-pfnd3d10ddi_checkmultisamplequalitylevels]` |
| 返回 1 等于放行标准样式 | 采样档返回 1 | 规则见 [D3D 运行时 › 建设备后的格式校验](../../../external/d3d-runtime/README.md#建设备后的格式校验) | 不必另报私有样式 | `[SDK: um/d3d10umddi.h:1772-1780]` |
| 标准样式要有中心样式的兄弟 | 某个采样数支持标准样式 | 规则见 [D3D 运行时 › 建设备后的格式校验](../../../external/d3d-runtime/README.md#建设备后的格式校验) | 本驱动不实现中心样式，照标准样式建资源 | `[SDK: um/d3d10umddi.h:1782-1785]` |
| 10.0 设备的 4x、8x 是可选能力 | FL 10_0 | 不要求驱动报 | 不报 | `[网页: learn Format support for Direct3D feature level 10.0 hardware]` |

- 建 10.1 设备时的问答次序与回退开关见[设备创建与功能等级 › 平台规则](../../loading/device-creation/platform.md)。
- 中心样式的处理在[资源与上传 › 建资源](../resources-upload/design.md#D3D-RES-UPLD-CREAT%20建资源)。

## Mali-G610 的硬件事实

| 事实 | 值 | 影响 | 依据 |
|---|---|---|---|
| 色 tile buffer | 32768 字节 | 采样上限按它算 | `[参考: src/panfrost/model/pan_model.c:88-89]` |
| 深度 tile buffer | 16384 字节 | 深度格式的采样上限另算 | 同上 |
| 同时可绑的色缓冲数 | 最多 8 个 | 采样上限的分母里乘 8 | `[参考: src/panfrost/lib/pan_props.h:100-114]` |
| 2 采样 | v10 不支持 | `CheckMultisampleQualityLevels` 对 2 返回 0 | `pan_screen.c` 的 `panfrost_is_format_supported` |
| 压缩格式 | 按 GPU 的纹理特性位 | 没有对应位的压缩格式返回不支持 | `pan_screen.c` 的 `panfrost_is_format_supported` |
| 32 位 UNORM | v7 起只给顶点缓冲 | 不能当渲染目标与采样视图 | `[参考: src/panfrost/lib/pan_format.c:437-448]` |

- 采样上限的公式：色 tile buffer 大小除以（色缓冲数 × 每像素字节数 × 4x4 的 tile），再截到 16。每像素 16 字节的格式仍能到 16 采样 `[参考: src/panfrost/lib/pan_props.h:115-127]`，实现见 `pan_screen.c`。
- 板上实测：8 个常用格式的 4x 与 8x 都返回 1 档。
