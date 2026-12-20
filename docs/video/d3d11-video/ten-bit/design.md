# 10 位输出的设计

上级：[10 位输出](README.md)。

## 为什么要转换

VDPU381 的 10 位输出只有 RK 紧凑 10 位（DRM 的 NV15）与 FBC 两种，寄存器里没有输出格式的选择 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:295-304]。D3D11 的 HEVC Main10 与 VP9 profile 2 解码器只报 P010，应用按 `R16`、`R16G16` 视图读解码纹理。驱动因此每帧解完把紧凑 10 位转成 P010。

紧凑 10 位的排法：一行是一条低位在前的位串，第 S 个样本占第 10 × S 到 10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，每 4 个样本恰好 5 字节；亮度 `[39:0]` = Y3:Y2:Y1:Y0，色度 `[39:0]` = Cr1:Cb1:Cr0:Cb0 [参考: mesa 26.0.8/include/drm-uapi/drm_fourcc.h:338-343]。VP9 的直接提交探针按这一排法拆出的样本与系统解码器的参照逐个相同（开发板实测：160×90 的 profile 2 码流 10 个显示帧）。P010 的样值是 10 位值左移 6 位的 16 位小端数。

## 紧凑区

P010 解码纹理每层 = P010 亮度 + P010 色度 + 紧凑亮度 + 紧凑色度，紧凑行距 = `align(ceil(宽 × 10 / 8), 256)`，对齐高度与 P010 相同（64 行），层大小取整到 4096。公式与手算例子见 [视频格式资源接口参考](../formats/reference.md)。

紧凑区放在同一份分配里，不另建分配：32 位映射、驻留与共享两侧的布局都按资源整份分配走。VDPU381（HEVC Main10、VP9 profile 2）的输出与参考地址都指紧凑区；P010 的两个平面只由转换写。代价是显存：1920×1080 每层多约 67%。

AV1 不经过这一节与下面的转换：VDPU981 的后处理器能直接写 P010，10 位 AV1 的输出写进 P010 解码纹理自己的两个平面（结束帧的输出目标带 `directPlanes`），紧凑区闲置，参考是解码器自己的内部参考表面。这类帧没有转换，转换的 3D 提交点（`VideoResource::b10_point`）不前移，CPU 访问与 3D 读取实际等的是视频栅栏。

## 转换的做法

每帧解完，在设备自己的 pipe 上下文（3D 上下文）上画两次：亮度一次、色度一次，每次两个三角形铺满目标平面的这一层（公共层 `VideoCore.cpp` 的 `VideoCoreB10Convert`；D3D11 的入口 `VideoB10ConvertAfterDecode` 转调它，见"公共层与两侧的调用关系"）。

| 项 | 亮度 | 色度 |
|---|---|---|
| 源 | 紧凑亮度别名 `R8_UINT`，宽 = `ceil(宽 × 10 / 8)` 字节、高 = 高 | 紧凑色度别名 `R8_UINT`，宽同左、高 = 高 / 2 |
| 目标 | P010 亮度别名的这一层，按 `R16_UINT` 写，宽 × 高 | P010 色度别名的这一层，按 `R16G16_UINT` 写，宽 / 2 × 高 / 2 |
| 每像素样本 | 1 | 2（Cb、Cr） |

源别名与平面别名导入同一份分配（按句柄去重为同一个 BO），建资源与打开共享资源时一起导入，资源销毁时先放。源视图只含这一层；源别名是二维数组时用数组纹理的变体，层坐标 0。

片元着色器用 nir_builder 建（`VideoB10Nir.h`），目标像素 (x, y) 的第 c 个分量取紧凑区第 y 行的第 x × 每像素样本数 + c 个样本：

- 10 位源：`bit = 10 × s`，读第 `bit >> 3` 与 `(bit >> 3) + 1` 两个字节拼成 16 位，右移 `bit & 7`、取低 10 位，左移 6 位；第二个字节总在一行的字节宽之内。
- 8 位源（HEVC Main10 解码器收到 8 位码流时，解码单元按 NV12 写紧凑区）：读第 s 个字节，左移 8 位。

全程是 32 位无符号整数运算：源按 `txf` 取（不过滤、不归一化），目标按无符号整数格式写，结果不经过浮点，与 CPU 参照 `VideoB10State.h` 的 `b10Sample` 逐位相同。片元坐标取 `load_pixel_coord`（整数像素坐标），不取带半个像素中心偏移的 `load_frag_coord`。着色器共 8 个变体（平面 × 位深 × 是否数组），本设备第一次转换时与状态对象一起建齐，拆设备时放掉。

着色器的 `info` 里置 `first_ubo_is_default_ubo`。gallium 驱动收到的 NIR 按 GL 的约定把 0 号 UBO 当缺省 uniform 块：TGSI 来的着色器（应用的 D3D 着色器、视频处理器的着色器、这里的直通顶点着色器）经 `tgsi_to_nir` 末尾的 `nir_lower_uniforms_to_ubo` 置这一位，转换着色器由 nir_builder 从头建，要自己置。panfrost 的 `panfrost_shader_compile` 在选可推入常量的 UBO 之前断言这一位为真；建片元着色器状态时驱动即预编缺省变体，这一位为假时进程在第一次转换时 abort。转换着色器不读 UBO，置这一位不改机器码。

顶点着色器是只传位置的直通程序，顶点每个 4 个 float，经 `pipe->stream_uploader` 上传到 0 号顶点缓冲，写法与 `u_blitter` 画矩形相同。

选片元着色器而不选计算着色器：前端的计算阶段绑定直接交 pipe、不留副本，派发之后无法还原应用的计算阶段绑定；片元路径的每项状态都在视频处理器已有的保存与还原范围里。

### 画前画后的 pipe 状态

画前调 `VideoPipeStateSave`，画后调 `VideoPipeStateRestore`，与视频处理器是同一对（公共层 `VideoCore.cpp`；保存位与还原次序见 [视频处理器的设计](../video-processor/design.md) 的"绘制前后的 pipe 状态保存与还原"一节）。转换改动的每项状态与它由谁还原：

| 状态 | 转换设的值 | 保存 | 还原 |
|---|---|---|---|
| 帧缓冲 | 一个颜色目标：P010 平面别名的这一层，`R16_UINT` 或 `R16G16_UINT` | `PAN_SAVE_FRAMEBUFFER` | `util_blitter_restore_fb_state` |
| 视口 0 | 铺满目标平面 | 无条件保存 | `util_blitter_restore_fragment_states` |
| 混合 | 不混合，写全部分量 | `PAN_SAVE_FRAGMENT_STATE` | 同上 |
| 深度模板 | 全关 | `PAN_SAVE_FRAGMENT_STATE` | 同上 |
| 片元着色器 | 转换变体 | `PAN_SAVE_FRAGMENT_STATE` | 同上 |
| 片元采样器状态 0 与采样视图 0 | 最近点、钳边；紧凑区这一层的视图 | `PAN_SAVE_TEXTURES` | `util_blitter_restore_textures`，尾部槽位由还原段解绑 |
| 顶点着色器、顶点元素、光栅化器 | 直通程序；一个 `R32G32B32A32_FLOAT`；不剔除、不裁剪、像素中心在半格 | 无条件保存 | `util_blitter_restore_vertex_states` |
| 顶点缓冲 0 | 上传器里的 6 个顶点 | 无条件保存（应用绑过时） | 画完先由转换自己解绑全部顶点缓冲，再由同上的还原入口写回应用绑过的那些 |
| 几何、外壳、域着色器，流输出目标 | 解绑（`VideoPipeStateSave` 做） | 无条件保存 | 同上 |
| 采样掩码、最小采样数 | 全部采样、每像素一次（`VideoPipeStateSave` 做） | `PAN_SAVE_FRAGMENT_STATE` | `util_blitter_restore_fragment_states` |
| 渲染条件 | 关（保存入口做） | 无条件保存 | `util_blitter_restore_render_cond` |

另存另还的状态：没有。转换不修改保存范围以外的状态：常量缓冲、片元以外各阶段的采样器与视图、可读写视图（图像与存储缓冲）、裁剪框（光栅化器不开裁剪）、混合颜色、模板参考、用户裁剪平面都不改。保存到还原之间是 panfrost 的内部绘制，不记入应用的遮挡查询与管线统计。保存与还原之间不调用 pipe 的清除与 blit：它们经 blitter 另存一份快照，会覆盖保存段记下的应用状态。

顶点缓冲先解绑再还原的原因：应用本来没绑顶点缓冲、且 `u_blitter` 自己没有画过时，还原入口不调用 `set_vertex_buffers`，转换的顶点缓冲会留在 0 号槽；前端只在应用改了顶点缓冲时才重设，应用下一次绘制的输入布局若引用没绑的 0 号槽（D3D11 规定读到 0），读到的就是转换的顶点。

## 公共层与两侧的调用关系

转换的机制与 D3D 无关，收在公共层（`VideoCore.h`、`VideoCore.cpp`），D3D11 的视频接口与 D3D9 的 DXVA2 解码共用同一份：

| 内容 | 入口 |
|---|---|
| 八个片元着色器变体（NIR 取 `VideoB10Nir.h`） | 公共层的 `B10CreateFs`（静态） |
| 状态对象、两次绘制与提交点 | `VideoCoreB10Convert` |
| 状态对象的拆与计数合计行 | `VideoCoreB10Destroy` |
| 拒绝与转换的计数 | 转换状态对象 `struct VideoCoreB10` 里的计数，一台设备一份 |

入参只有 pipe、公共层的转换状态对象（`struct VideoCoreB10`，一台设备一份）与一次转换的资源读数（`VideoCoreB10Desc`）：资源布局、格式、逻辑尺寸、层数、层号、源位数、KMT 分配句柄，以及紧凑区两个平面的源别名与 P010 两个平面的目标别名。32 位映射与驻留的判定留在调用方：入口收到的是已经可用的别名（资源已驻留、视频单元一侧的地址已映射），不取 kmod 句柄与地址。入口在画完 flush 之后取 3D 上下文 VM 栅栏的提交点，经出参交回，由调用方记在自己的资源记录上；它不认 D3D 设备，失败只回非 0 并写原因，设备是否丢失由调用方按自己的通道判断与上报。

两侧的调用关系：

- D3D11：结束帧的收尾（解码器公共层的一帧收尾，经 `VideoSubmit.cpp` 的转换回调）调 `VideoB10ConvertAfterDecode(Device*, Resource*, layer, srcBits)`。这个入口保留原签名，核对设备与资源够用之后把 `VideoResource` 的读数填进 `VideoCoreB10Desc` 再调公共层，返回时把提交点写回 `VideoResource::b10_point`；参数拒绝行带资源指针与 VideoDevice，留在入口；这一项核对在设备的转换状态对象之前（设备可能不是视频设备），只在入口写第一行，不进合计行。`VideoB10Destroy` 转调公共层的拆入口。
- D3D9：DXVA2 解码把 D3D9 视频格式资源的布局与平面别名按同一份 `VideoCoreB10Desc` 传给 `VideoCoreB10Convert`，转换状态对象挂在 D3D9 设备上。

拒绝与转换的计数记在转换状态对象里：一台设备一份，在调用方的设备串行之内写，D3D11 与 D3D9、两台设备之间互不影响（同一原因各自写第一行）；`VideoCoreB10Destroy` 拆对象之前按本对象的计数写合计行。

日志行、绘制次序、失败回退与着色器文本在公共层保持一致；`VideoB10State_test`、`VideoB10Nir_test` 与全部 `Video*_test` 通过。

## 同步

P010 解码纹理一帧经过两个上下文：视频上下文写紧凑区，3D 上下文读紧凑区、写 P010 平面。四个方向都用提交路径已有的入口，不另建同步原语：

- 视频 → 3D：结束帧提交之后，公共层的一帧收尾在 3D 上下文的组句柄上 GPU 等视频栅栏到本帧的值。转换只在这次等待排上之后执行，于是转换的两次绘制排在这次等待之后，读到的是解码完成的紧凑区。
- 3D → 视频：下一次提交解码之前，公共层的一帧收尾 flush 3D 上下文并在视频上下文上 GPU 等 VM 栅栏到它的提交点。这一点覆盖转换：解码单元覆盖紧凑区之前，读它的转换已经执行完。
- 3D → CPU：转换画完立即 flush，记 VM 栅栏的提交点（`VideoResource::b10_point`）。CPU 访问（映射、CPU 拷贝、`UpdateSubresourceUP`）之前，`VideoSyncBeforeCpuAccess` 先等视频栅栏，再经 `VideoB10SyncBeforeCpu` 等 VM 栅栏到这个点：等到完成或设备丢失，不设上限（公共层的 `VideoCoreCpuWait`；到点照旧访问会读到转换之前的数据）。
- 3D → 3D：视频处理器与应用的着色器在同一个 pipe 上下文上读 P010，按提交次序排在转换之后，不需要另加等待。

转换立即 flush 的原因：两次绘制的帧缓冲不同，落在两个批次里；只等其中一个资源的写者时，另一个批次可能处于未提交状态。flush 之后两个批次都已提交，一个提交点覆盖两者。
