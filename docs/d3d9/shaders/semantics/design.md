# D3D9 专有语义的设计

本文件写点位置几何着色器带用户裁剪面时裁剪距离的传递。各语义的机制总表见 [README.md](README.md)。

## 点位置几何着色器的裁剪距离

点大于 1 像素（`D3DRS_POINTSIZE` 大于 1，或顶点着色器写点大小）时，绘制路径用点位置几何着色器把一个点展成四角见方（`D3D9Draw.cpp` 的 `D3D9CreatePointPositionGs`）。打开用户裁剪面时，顶点尾段写 `CLIPDIST` 输出（`D3D9NineShader.c` 的 clip_plane_emulation 一段），几何着色器把每个点的裁剪距离原样抄给四个角。

- 几何着色器按 `D3DRS_CLIPPLANEENABLE` 的掩码声明 `CLIPDIST` 的输入与输出：低 4 位有面时声明 0 号，高 4 位有面时声明 1 号。
- 裁剪距离的个数 `TGSI_PROPERTY_NUM_CLIPDIST_ENABLED` 取最高一个打开的面号加 1（`util_last_bit`），与顶点尾段的 `num_clipdist` 同一个掩码、同一个算法。`tgsi_to_nir` 按这个个数填 `clip_distance_array_size`，存 `CLIPDIST` 输出时只存这么多个分量；不设时按 0 个处理，几何着色器的裁剪距离一个分量都不存，片元一侧按光栅化状态的 `clip_plane_enable` 读到的不是顶点尾段计算的值。
- 四个角的裁剪距离相同，片段着色器插值后在整个点上是同一个值：点按中心整点保留或整点裁掉，不在点内按像素裁。
- panfrost 一侧：片段着色器按光栅化状态的 `clip_plane_enable`（`D3D9CreateRasterizerState` 填 `D3DRS_CLIPPLANEENABLE` 的低 8 位）编进"插值裁剪距离小于 0 就丢弃"（`nir_lower_clip_fs`）。
