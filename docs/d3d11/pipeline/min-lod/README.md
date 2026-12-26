---
id: D11-PIPE-MLOD
title: 资源最小细节级别
paths:
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/panfrost/lib/pan_min_lod.h
  - mesa:src/panfrost/lib/pan_texture.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/panfrost/genxml/pan_pack_helpers.h
  - mesa:src/panfrost/lib/pan_util.c
  - mesa:src/panfrost/vulkan/panvk_vX_image_view.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/panfrost/lib/tests/test-min-lod.c
---
# 资源最小细节级别

`SetResourceMinLOD` 的值记在资源上，采样时与采样器的值取大；小数取值随三线混合生效，落在 panfrost 纹理描述符的 Minimum LOD 字段上。

- 设计（选定做法与依据、语义、取值域、已知偏差）：[design.md](design.md)；接口、取值域的处理与日志行见 [reference.md](reference.md)；测试与验证记录见 [testing.md](testing.md)。

## 职责

- 负责：`SetResourceMinLOD` 的值记在资源上。
- 负责：采样时把资源的值与采样器的值取大（小数取值生效）。
- 不负责：软件屏（softpipe）与 WARP 的同语义实现——软件路径收到调用只记日志、不改采样；参照设备（本机 WARP）带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP` 时按语义生效，不带这一位时运行时丢掉调用（见[探针 › 曲面细分与几何](../../validation/probe-tess-gs/README.md)的实测一节）。
- 依赖：`D3D-RES`（资源与格式）。最小细节级别记在资源对象上。

## 现状

- 真实现在 `Resource.cpp` 的 `SetResourceMinLOD`（`Device.cpp` 的 `FillDeviceFuncs11_1` 填表；仍是拒绝桩的槽见[设备创建 › 11.0 新增段的拒绝桩](../../../d3d-umd/loading/d3d11-1/design.md#D3D-LOAD-D111-STUB%2011.0%20新增段的拒绝桩)）。
- 资源必须带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP`：运行时不带这一位就不调入口，调用被丢掉；建资源时由 `CreateResource11` 收下这一位。见 [reference.md](reference.md) 的"运行时的调用条件"。
- 换算与生效：`src/panfrost/lib/pan_min_lod.h`（两步换算与空白集判定的纯逻辑）、`src/panfrost/lib/pan_texture.c`（描述符的 Minimum LOD 与空白集的 Swizzle 改写）、`src/gallium/drivers/panfrost/pan_cmdstream.c`（视图描述符的建与重建，重建时写一行描述符写入日志）。
- 下限越过 SRV 覆盖范围（规范 5.8.5"空白集"）：采样与 `ld` 按规范返 0——描述符的 LOD 夹子表达不出返 0，改由描述符 Swizzle 字段的常量 0 表达（`pan_min_lod_blank_swizzle`），不加指令、不加常量缓冲。小于 0 与非数按"不夹"。见 [design.md](design.md)。
- 已知偏差：下限在 SRV 范围内时，`ld` 读下限以下的级仍按夹到下限那一级取值（规范定义是越界返 0）；下限越过末级时的比较采样（PCF）按常量 0 参与比较。见 [design.md](design.md) 的"语义与取值域"。
- 单测：`panfrost_min_lod`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
