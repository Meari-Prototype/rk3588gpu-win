# 图像描述符表

本文说明 panfrost 发射图像描述符时，槽 32 及以上在哪一步丢失，以及掩码与表长现在怎样保住这些槽。前端的槽位约定见[可读写资源的绑定](../../uav/binding/README.md)。

## 丢失的原因

前端把 `u#` 绑到同号的图像槽。软件屏不经过 panfrost，槽 0～63 的写入都到达。panfrost 对像素与计算阶段上报 64 个图像槽（`panfrost_init_shader_caps` 的 `max_shader_images`）。几何着色器模拟开着时，顶点与几何阶段同样上报 64 个。

丢失发生在驱动记下的掩码，以及按这个掩码分配的描述符表。

`panfrost_set_shader_images` 用 64 位的位去置位。当 `panfrost_context::image_mask` 是每个阶段一个 `uint32_t` 时，写回把高 32 位丢掉。槽 32～63 在掩码里不存在。

表长用 `util_last_bit` 计算时，这个函数仅接受 32 位参数，掩码先被截成低 32 位。表长最多是 32。`panfrost_emit_images` 仅填这 32 项。`panfrost_emit_resources` 里的 `PAN_TABLE_IMAGE` 也仅声明这 32 项。

着色器按槽号取描述符。Valhall 由 `panfrost_nir_lower_res_indices` 把槽号放进资源句柄的低 24 位，表号从第 24 位起（`pan_res_handle`）。槽 0～63 都落在这 24 位里。编译器把用到的图像收成 64 位：`pan_shader_info::images_used` 由 `images_used[0]` 与 `images_used[1]` 拼成。

槽 32 的句柄落在低 24 位里，是合法下标。表长停在 32 时，表里没有这一项，写入不到资源。开发板上槽 0～31 正确，槽 32 仍是探针预填的 `0xdeadbeef`。`u40` 的追加缓冲停在未写的 `0xcdcdcdcd`。

## 改法

每个阶段的 `image_mask` 是 `uint64_t`。置位、清位、某槽是否已绑、表长都在 `pan_image_slots.h`。表长是最高已绑槽号加 1，空掩码为 0（`util_last_bit64`）。

空槽留在表里，下标仍等于槽号。后面的槽不前移。着色器在编译时已经把 `u#` 写成这个下标。

逐槽测试用 `BITFIELD64_BIT`。`BITFIELD_BIT` 与 `1 << i` 不能表示大于等于 32 的槽号。

计算与像素阶段在 `panfrost_update_shader_state` 里发射图像描述符。几何链的软件顶点着色器使用顶点阶段的资源表（`res_stage` 为 `MESA_SHADER_VERTEX`）。几何阶段的程序使用几何阶段的资源表。两处都调用 `panfrost_emit_images`，掩码与表长同一套。

架构 7 及更早把图像放进属性数组（`emit_image_attribs`、`emit_image_bufs`、顶点阶段的 `panfrost_emit_vertex_data`）。Windows 构建不编这些架构。同一文件里的表长与逐槽测试同样按 64 位计算。

传入空的视图数组时，掩码清掉的范围与解开的视图相同，含尾部的槽。仅清本次的 `count` 时，尾部槽仍标成已绑，发射会去填一个空视图。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 掩码用 64 位，表长按最高已绑槽加 1 | 槽号就是描述符下标。32 位写回丢掉槽 32～63，表里没有这些项 | 表长固定写成 64，掩码仍用 32 位 | `pan_image_slots.h` 的 `pan_image_desc_count`；`panfrost_emit_images`；`panfrost_emit_resources` |
| 空槽留在表里 | 着色器按 `u#` 取下标。前移会让高槽读到别的资源 | 按已绑槽压缩表，并在绘制时改着色器里的下标 | `panfrost_nir_lower_res_indices` 把槽号放进资源句柄的低 24 位 |
