---
id: D11-UAV-BUF
title: 结构化与原始缓冲
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 结构化与原始缓冲

资源侧的结构步长、结构化与原始缓冲、间接参数缓冲与可读写绑定。

## 职责

- 负责：11.0 建资源收结构步长与 `BUFFER_STRUCTURED`、`BUFFER_ALLOW_RAW_VIEWS`、`DRAWINDIRECT_ARGS` 三位。
- 负责：`BIND_UNORDERED_ACCESS` 映射到 gallium 的图像与着色器缓冲绑定。
- 负责：SRV 的原始视图与结构化视图建成 `R32_UINT` 缓冲采样视图。
- 不负责：建 UAV 视图，归[视图对象](../views/README.md)（`D11-UAV-VIEW`）；追加与计数器归[计数器](../counters/README.md)（`D11-UAV-CNT`）。
- 依赖：`D3D-RES`（资源与格式）。结构化缓冲的创建、映射与上传在资源模块。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。缓冲的读写由翻译出的着色器发起。

## 资源侧的实现

### 11.0 建资源收下的 MiscFlags

判定在 `UavPolicy.h` 的 `MiscFlagsAccepted` / `UnsupportedMiscFlags`，
`Resource.cpp` 的 `CreateResource11` 只按结论行动。

| 位 | 取值 | 处理 |
|---|---|---|
| `AUTO_GEN_MIP_MAP` | `0x1` | 原样转发（`GenMips` 组合） |
| `SHARED` | `0x2` | 原样转发 |
| `DISCARD_ON_PRESENT` | `0x8` | 原样转发 |
| `DRAWINDIRECT_ARGS` | `0x10` | 收下；资源加 `PIPE_BIND_COMMAND_ARGS_BUFFER` |
| `BUFFER_ALLOW_RAW_VIEWS` | `0x20` | 收下（原始 SRV / UAV 视图的前置条件） |
| `BUFFER_STRUCTURED` | `0x40` | 收下（结构步长见下） |
| `SHARED_KEYEDMUTEX` | `0x100` | 收下，转 10.x 结构时折成 `SHARED` |
| `REMOTE` | `0x400` | 原样转发 |
| `DISPLAYABLE_SURFACE` | `0x20000` | 原样转发（flip 模型后备缓冲要读） |

其余位照旧拒绝：`TEXTURECUBE(0x4)`、`RESOURCE_CLAMP(0x80)`、
`GDI_COMPATIBLE(0x200)`、`RESTRICTED_CONTENT(0x800)`、
`RESTRICT_SHARED_RESOURCE_DRIVER(0x1000)`、`CROSS_ADAPTER(0x2000)`、
`TILED(0x4000)`、`TILE_POOL(0x8000)`、`HW_PROTECTED(0x10000)`、
`CONTAINS_HW_PROTECTED(0x40000)`、`NO_SHADER_ACCESS(0x80000)`、
`PHYSICALLY_CONTIGUOUS(0x01000000)` 与枚举外的位
`[SDK: um/d3d10umddi.h:370-407]`。拒绝回 `E_OUTOFMEMORY`（经 `pfnSetErrorCb`），
日志写 `MiscFlags` 原值、不认识的位、`ByteStride`、维度、`BindFlags` 与
`hResource`，同一原因只写第一次之后按 `SharedLogSlot` 计数。

带共享标志的请求仍先过 `SharedRejectFor`：不可共享的组合回 `E_INVALIDARG`，
`TILED` / `TILE_POOL` 才落到这里的 `E_OUTOFMEMORY`
（[扩展资源共享 › 带共享标志的不可共享组合按 DDI 回错](../../../d3d-umd/resources/shared-resources/design.md#带共享标志的不可共享组合按-DDI-回错)）。

### 结构步长

`ByteStride` 是 `D3D11DDIARG_CREATERESOURCE` 的字段 `[SDK: um/d3d10umddi.h:2181]`。
判定在 `UavPolicy.h` 的 `StructuredStrideVerdict`，
`CreateResource11` 在杂项位检查之后调它。

| `ByteStride` | 维度 | 结果 |
|---|---|---|
| 0 | 任意 | 收下（普通缓冲，不是结构化缓冲） |
| 4、16、2048 等 4 的倍数 | `BUFFER` | 收下，记进 `Resource::ByteStride` |
| 非 4 的倍数（1、2、3、6、18…） | `BUFFER` | 拒绝并写步长 |
| 非 0 | 非 `BUFFER` | 拒绝并写步长与维度 |

步长记在 `Resource::ByteStride`（`State.h`），10.x 的 `CreateResource` 不认识
这个字段，私有区 memset 之后由 `CreateResource11` 补写。`Resource::ByteStride`
只用于 SRV 结构化视图的字下标折算，不参与 gallium 模板（缓冲的字节宽仍在
`TexelWidth`，格式仍是 `R8_UINT`）。

### 绑定映射

- `BIND_UNORDERED_ACCESS`（`0x100`，10.x 的 `BIND_MASK` 只有 `0xFF`，只可能出现在
  11.x 入口）加 `PIPE_BIND_SHADER_IMAGE`；缓冲再加 `PIPE_BIND_SHADER_BUFFER`
  （`Resource.cpp` 的 `translate_resource_flags`）。UAV 在前端落成 TGSI 图像，缓冲另走着色器
  缓冲槽，资源创建时两族绑定都要上报给屏。
- `DRAWINDIRECT_ARGS` 加 `PIPE_BIND_COMMAND_ARGS_BUFFER`。接法照参考实现的 `Resource.cpp` 的
  `CreateResource11` `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Resource.cpp:1098-1127]`。

## SRV 的原始与结构化视图

原始与结构化 SRV 都建成 `R32_UINT` 的缓冲采样视图，与
[可读写资源的声明与读取 › 槽位约定](../../sm5/uav-load/README.md#槽位约定) 第 2 条一致。
入口是 `Shader.cpp` 的 `CreateShaderResourceView11`：

| 输入 | 处理 |
|---|---|
| `D3D11DDIRESOURCE_BUFFEREX`，`Flags` 带 `D3D11_DDI_BUFFEREX_SRV_FLAG_RAW` | 原始视图。`FirstElement` / `NumElements` 是 32 位字，原样作字下标；格式换成 `DXGI_FORMAT_R32_UINT` |
| `D3D11DDIRESOURCE_BUFFEREX`，不带 RAW | 结构化视图。元素数按资源的 `ByteStride` 折算成字 |
| `D3D10DDIRESOURCE_BUFFER`，格式 `DXGI_FORMAT_UNKNOWN` | 同上，按结构化视图处理（运行时可能用普通 BUFFER 维度送结构化 SRV） |
| `D3D10DDIRESOURCE_BUFFER`，有类型格式 | 原样转 10.x 路径，行为不变 |
| 纹理各维度 | 原样转 10.x 路径，行为不变 |

折算函数是 `UavPolicy.h` 的 `RawSrvDwordRange` / `StructuredSrvDwordRange`。`NumElements = ~0u` 按到缓冲末尾处理；首元素越过
缓冲末尾、元素数越过末尾、步长为 0 或不是 4 的倍数时拒绝，回
`E_OUTOFMEMORY` 并写一行原因（格式、`Flags`、`first` / `num`、`ByteStride`、
缓冲字节数、资源与视图句柄）。

折算出的字下标交给 10.x 的 `CreateShaderResourceView1`：视图格式是
`R32_UINT`，`pipe_sampler_view.u.buf.offset/size` 按每字 4 字节计算，目标随资源
是 `PIPE_BUFFER`。这与参考实现的 `Shader.cpp` 的 `CreateShaderResourceView11` 同一条
接法（它只折 RAW，结构化视图留给它自己的虚拟 GPU 层）`[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Shader.cpp:3971-4023]`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/UavPolicy.h` | 杂项位收下集合、结构步长判定、SRV 字下标折算（纯逻辑） |
| 同目录 `Resource.cpp` | `CreateResource11` 的杂项位与步长检查、`translate_resource_flags` 的 UAV / 间接参数绑定、`Resource::ByteStride` 写入 |
| 同目录 `Shader.cpp` | `CreateShaderResourceView11` 的原始 / 结构化视图折算 |
| 同目录 `State.h` | `Resource::ByteStride` |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/meson.build` | 单测 `d3d10umd_uav_policy` 的登记 |

## 测试

- 单测 `d3d10umd_uav_policy`（`UavPolicy_test.cpp`）：
  - `MiscFlags` 按 WDK 头逐位输入一遍（含 10.x 已转发的位、11.0 的三位与
    WDDM 3.2 的 `NO_SHADER_ACCESS`），核收下与拒绝的分界；
  - 结构步长 0、4、16、2048 与非 4 的倍数；
  - SRV 折算用探针的实际输入：结构化 8 元素 × 步长 16（缓冲 128 B）、原始 8 字
    （32 B）、结构化 128 元素 × 步长 16（2048 B），以及 `~0u` 与越界。
- 整链（`fl11probe -swdll`，`RK_UMD_FL11=1`）：`-uav` 十项子测试全过，
  `RESULT pass=12 fail=0 skip=0 exit=0 fl=11_0`（另两项是 `compare_selfcheck` 与 `device_created`）；
  `-cs` 九项子测试全过，`RESULT pass=11 fail=0 skip=0 exit=0 fl=11_0`。两侧都先
  建好了结构化与原始缓冲，日志没有拒绝行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
