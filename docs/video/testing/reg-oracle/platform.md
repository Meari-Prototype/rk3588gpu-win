# MPP 的外部事实

本文件写寄存器对照测试台依赖的 MPP 用户态事实：设备怎样交给内核、芯片怎样识别、HAL 与解析器怎样登记、Windows 上的 OS 层为什么为空、分配器从哪来、构建时把 `version.h` 写到哪里、`mpp_common.h` 在 Windows 上做什么，以及在 clang-cl 下编译的结论。每条给出来源；MPP 的源码按 `ext-src/rockchip-mpp/` 相对路径引用。

## 设备接口与命令

- MPP 的用户态把设备调用集中在一份接口里：命令枚举有批处理开关、写表、读回、段偏移、行缓冲信息、发送与轮询 `MPP_DEV_CMD_SEND`、`MPP_DEV_CMD_POLL` 等 [参考: ext-src/rockchip-mpp/osal/inc/mpp_device.h:20-45]。
- 写表、读回、段偏移与行缓冲各有配置结构（`MppDevRegWrCfg`、`MppDevRegRdCfg`、`MppDevRegOffsetCfg`、`MppDevRegOffCfgs`、`MppDevRcbInfoCfg`）[参考: ext-src/rockchip-mpp/osal/inc/mpp_device.h:47-79]。
- 这些命令经函数表 `MppDevApi` 分派，每个命令一个回调 [参考: ext-src/rockchip-mpp/osal/inc/mpp_device.h:143-176]。
- 入口是 `mpp_dev_init`、`mpp_dev_deinit`、`mpp_dev_ioctl`、`mpp_dev_set_reg_offset` 与多偏移的四个函数 [参考: ext-src/rockchip-mpp/osal/inc/mpp_device.h:182-195]。
- Linux 上的实现是 `osal/driver/` 下的五个文件。`mpp_dev_init` 先核客户端的位在 `mpp_get_vcodec_type()` 里，再按 `mpp_get_ioctl_version()` 选 `mpp_service_api` 或 `vcodec_service_api`，其后经 `/dev/mpp_service` 的 ioctl 把写表交给厂商内核 [参考: ext-src/rockchip-mpp/osal/driver/mpp_device.c:28-77]。
- 本程序不编这五个文件：设备替身按同一份接口实现，记录写表并在轮询时回填完成状态 [参考: ext-src/rockchip-mpp/osal/inc/mpp_device.h:143-176]。

## 芯片识别

- MPP 的芯片表在 `osal/mpp_soc.c`，RK3588 一项写着它的能力掩码与解码能力：`vdpu38x`（H.264、HEVC、VP9）、`rkjpegd`、`vdpu2`、`av1d`、`avspd` [参考: ext-src/rockchip-mpp/osal/mpp_soc.c:986-997]。
- 芯片名从 `/proc/device-tree/compatible` 读：`read_soc_name` 用 `open` 打开该路径，一次 `read` 读出全部内容，然后把分隔各条的 0 字节换成空格 [参考: ext-src/rockchip-mpp/osal/mpp_soc.c:1120-1146]。
- `check_soc_info` 用 `strstr` 在读到的一串名字里找 `"rk3588"` [参考: ext-src/rockchip-mpp/osal/mpp_soc.c:1150-1164]；`mpp_soc_srv_init` 是单例的初始化入口 [参考: ext-src/rockchip-mpp/osal/mpp_soc.c:1175]。
- 因此替身的 `open` 只要把这个路径读成 `rockchip,rk3588` 加一个 0 字节，MPP 自己的芯片表与 HAL 选取原样生效，不需要另造一份芯片表。

## HAL 与解析器的登记

- 单例与模块登记靠带优先级的构造函数：`MPP_SGLN_DEF` 展开成 `__attribute__((constructor(101 + id)))`，`MPP_MODULE_DEF` 展开成 `constructor(101 + 64)` [参考: ext-src/rockchip-mpp/osal/inc/mpp_sgln_base.h:41-55]。
- HAL 用 `MPP_DEC_HAL_API_REGISTER` 登记 [参考: ext-src/rockchip-mpp/mpp/hal/inc/mpp_hal.h:102-107]，解析器用 `MPP_PARSER_API_REGISTER` 登记 [参考: ext-src/rockchip-mpp/mpp/codec/inc/mpp_parser.h:33]。
- `mpp_hal_api_register` 按芯片类型筛选：API 的 `soc_type` 表里没有当前的芯片类型时返回失败；同一编码与客户端最多存两份，第三份返回失败 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_hal.c:74-111]。
- 电脑上实测：clang-cl 19.1.5 加 lld-link 按优先级号的大小次序执行这些构造函数，与目标文件的链接次序无关。优先级号由 MPP 的头写定，单例是 `101 + id`，模块是 `101 + 64` [参考: ext-src/rockchip-mpp/osal/inc/mpp_sgln_base.h:37-55]。MPP 的登记因此不靠链接次序。
- 芯片类型读不到时四个 HAL 都不会登记：`mpp_hal_api_register` 在 `api->soc_type` 表里找不到当前的芯片类型就返回失败 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_hal.c:85-97]；芯片识别必须先成功。

### 旧格式与 JPEG 的解析器与 HAL

- 四种格式的解析器：MPEG-1/2 是 `mpp/codec/dec/m2v/m2vd_api.c` 与 `m2vd_parser.c`，编码 `MPP_VIDEO_CodingMPEG2`，MPEG-1 与 MPEG-2 共用一个解析器 [参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_api.c:27]；MPEG-4 Part 2 是 `mpg4d_api.c` 与 `mpg4d_parser.c`，编码 `MPP_VIDEO_CodingMPEG4` [参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_api.c:347]；VP8 是 `vp8d_api.c` 与 `vp8d_parser.c`，编码 `MPP_VIDEO_CodingVP8` [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_api.c:16]；JPEG 的接口与解析同在 `jpegd_parser.c`，编码 `MPP_VIDEO_CodingMJPEG` [参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:1320]。四个解析器都用 `MPP_PARSER_API_REGISTER` 登记，编码号在 `inc/rk_type.h` 第 115～126 行。
- 支持表按 `HAVE_MPEG2D`、`HAVE_MPEG4D`、`HAVE_VP8D`、`HAVE_JPEGD` 条件编译 [参考: ext-src/rockchip-mpp/mpp/mpi.c:28-58]；四个宏的写法取自 `mpp/codecs.cmake`，构建脚本照这一组给出。
- VDPU121 的三份 HAL 分别供 MPEG-1/2、MPEG-4 Part 2 与 VP8：`hal_m2vd_vdpu2.c`（名字 `m2vd_vdpu2`）、`hal_m4vd_com.c` 与 `hal_m4vd_vdpu2.c`（`mpg4d_vdpu2`）、`hal_vp8d_vdpu2.c`（`vp8d_vdpu2`）。三者的客户端都是 `VPU_CLIENT_VDPU2`（1），芯片表都含 `ROCKCHIP_SOC_RK3588` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c:387-422][参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:446-481][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:686-721]。
- MJPEG 有两份 HAL：`hal_jpegd_rkv.c`（`jpegd_rkv`，客户端 `VPU_CLIENT_JPEG_DEC` = 13）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:651-680] 与 `hal_jpegd_vdpu2.c`（`jpegd_vdpu2`，客户端 `VPU_CLIENT_VDPU2` = 1）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vdpu2.c:1019-1057]。
- RK3588 上 MJPEG 取 `jpegd_rkv`：`mpp_hal_init` 对 MJPEG 先试 `VPU_CLIENT_JPEG_DEC`，其后才试 `VPU_CLIENT_VDPU2` 与 VDPU1 一组 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_hal.c:256-262]；每一档先看能力掩码的那一位 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_hal.c:31-41]，RK3588 的掩码 `0x000D321A` 含 bit 13，第一档就取到。`mpp_dec_hal_api_get` 按客户端号在登记的两份里找，登记的次序不影响选取 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_hal.c:113-140]。实测（`-mpp-info`）：`jpeg -> jpegd_rkv client 13`，`mpeg2`、`mpeg4`、`vp8` 都取到客户端 1 的 vdpu2 一份。
- `hal_jpegd_rkv.c` 调用 `hal_jpegd_vpu7xx_com.c` 的公共部分（写霍夫曼表与量化表的寄存器）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:368-370]；`hal_jpegd_common.c` 与 `hal_jpegd_vpu7xx_com.c` 不带客户端，两份 MJPEG HAL 共用，清单里两者与 `hal_jpegd_rkv.c` 一起编。
- JPEG 的包挂在 MPP 缓冲上：MPP 样例对其余格式把内存指针交给包的 data、size、pos 与 length，JPEG 一支改为把包的这四个字段指向 `mpp_buffer_get_ptr` 取到的缓冲，再用 `mpp_packet_set_buffer` 把缓冲挂到包上 [参考: ext-src/rockchip-mpp/test/mpi_dec_nt_test.c:86-102]。JPEG 的解析器把这块缓冲直接交给硬件。

### 编码 HAL

- 编码 HAL 用 `MPP_ENC_HAL_API_REGISTER` 登记，展开成 `mpp_enc_hal_api_register` 加 `MPP_MODULE_ADD`，与解码 HAL 是同一套带优先级的构造函数机制 [参考: ext-src/rockchip-mpp/mpp/hal/inc/mpp_enc_hal.h:96-101]。
- `mpp_enc_hal_api_register` 按芯片类型筛选：接口的 `soc_type` 表里没有当前的芯片类型时返回失败；同一编码最多存两份，第三份返回失败 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_enc_hal.c:54-91]。
- 选取用 `mpp_enc_hal_api_get(coding, client)`：先比第一份的客户端，再比第二份 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_enc_hal.c:93-119]。它不读能力掩码，`mpp_enc_hal_init` 才按能力掩码逐档试客户端：宏 `TRY_GET_ENC_HAL_API` 先查掩码的那一位，再调 `mpp_enc_hal_api_get` [参考: ext-src/rockchip-mpp/mpp/hal/mpp_enc_hal.c:28-35]，试的次序写在 `mpp_enc_hal_init` 的 `do` 循环里：`VPU_CLIENT_RKVENC`（16），编码是 `MPP_VIDEO_CodingMJPEG` 时再试 `VPU_CLIENT_JPEG_ENC`（20），其后 `VPU_CLIENT_VEPU2`（18）、`VPU_CLIENT_VEPU1`（17）、`VPU_CLIENT_VEPU22`（24）[参考: ext-src/rockchip-mpp/mpp/hal/mpp_enc_hal.c:171-178]。RK3588 的掩码 `0x000D321A` 的 bit 17、20、24 都不置起，JPEG 实际被试的两档是 16 与 18。
- RK3588 上 H.264 的编码 HAL 是 `hal_h264e_vepu580`：编码 `MPP_VIDEO_CodingAVC`（7）、客户端 `VPU_CLIENT_RKVENC`（16）、`soc_type` 表含 `ROCKCHIP_SOC_RK3588` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2533-2556]。它由 `hal_h264e_vepu580.c` 编出；同目录的 `hal_h264e_vepu580_tune.c` 在它的第 175 行被 `#include`，不是独立的编译单元 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:175]。
- RK3588 上 HEVC 的编码 HAL 是 `hal_h265e_vepu580`：编码 `MPP_VIDEO_CodingHEVC`（`0x01000004`）、客户端 `VPU_CLIENT_RKVENC`（16）、`soc_type` 表含 `ROCKCHIP_SOC_RK3588` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3412-3434]。编码号在 `inc/rk_type.h` 的枚举里从 `MPP_VIDEO_CodingVC1 = 0x01000000` 起第五个（VC1、FLV1、DIVX3、VP6、HEVC），因此不是 8 [参考: ext-src/rockchip-mpp/inc/rk_type.h:115-132]。同目录的 `hal_h265e_vepu580_tune.c` 在它的第 258 行被 `#include`，不是独立的编译单元 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:258]。它调用 `mpp/hal/common/h265/hal_h265e_stream_amend.c` 的 `hal_h265e_amend_temporal_id` 改写码流的时域层编号，那一份是链接所需 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3388]。
- RK3588 上 JPEG 的编码 HAL 是 `hal_jpege_vepu2`：编码 `MPP_VIDEO_CodingMJPEG`、客户端 `VPU_CLIENT_VEPU2`（18）、`soc_type` 表含 `ROCKCHIP_SOC_RK3588` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:1047-1080]。同目录的 `hal_jpege_vepu1_v2.c` 登记 `hal_jpege_vepu1`（客户端 `VPU_CLIENT_VEPU1` = 17），它的芯片表只有 RK3066、RK3188、RK3288、RK312X、RK3368，因此 RK3588 上不会登记 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu1_v2.c:609-634]。`mpp/hal/rkenc/jpege/` 的 `vepu511`、`vepu540c`、`vpu720` 三份是别的芯片的编码核，`mpp/hal/common/jpeg/hal_jpege_hdr.c` 与 `mpp/hal/vpu/jpege/hal_jpege_base.c` 是 VEPU2 一份的公共部分（头与量化表、量化表换算），两者一起编 [参考: ext-src/rockchip-mpp/mpp/hal/common/jpeg/CMakeLists.txt:1-10][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/CMakeLists.txt:1-12]。
- JPEG 的接口表登记的客户端与 HAL 的 `init` 打开设备时用的客户端不是同一个数：接口表写 `VPU_CLIENT_VEPU2`（18），而 `hal_jpege_vepu2_init` 按能力掩码的那一位选设备客户端，`type = ((vcodec_type & HAVE_VEPU2_JPEG) != 0) ? VPU_CLIENT_VEPU2_JPEG : VPU_CLIENT_VEPU2;` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:72-73]。RK3588 的掩码含 bit 19（`HAVE_VEPU2_JPEG`），`mpp_dev_init` 因此收到 `VPU_CLIENT_VEPU2_JPEG`（19）；设备替身接的是 19。`-mpp-info` 写接口表里的客户端号（18），两者不是同一处的取值。
- 编进三项编码器：`enc_impl.c` 的编码器表按 `HAVE_H264E`、`HAVE_H265E`、`HAVE_JPEGE` 收 H.264、HEVC 与 JPEG 三项，VP8 一项为空 [参考: ext-src/rockchip-mpp/mpp/codec/enc_impl.c:24-36]；`mpp/mpi.c` 的支持表同受这三个宏控制 [参考: ext-src/rockchip-mpp/mpp/mpi.c:28-58]。三个宏由 `mpp/codecs.cmake` 按 `ENABLE_*` 选项定义，JPEG 一项在第 118～124 行。
- MPP 的 ROI 工具库 `utils/mpp_enc_roi_utils.c` 也在清单里，单独成一组。它不属于 MPP 的编码栈（`mpp/codecs.cmake` 的编码器表与三个编码 HAL 都不引用它），是 MPP 的样例与测试用的工具：`test/mpi_enc_test.c` 用它按矩形区域调 `mpp_enc_roi_add_region`，再用 `mpp_enc_roi_setup_meta` 把配置挂到帧的元数据上 [参考: ext-src/rockchip-mpp/test/mpi_enc_test.c:342-367]。它只包含 `rk_type.h`、`mpp_env.h`、`mpp_mem.h`、`mpp_soc.h`、`mpp_common.h`、`mpp_debug.h` 与同目录的 `mpp_enc_roi_utils.h` [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:19-29]，后者包含 `inc` 下的 `rk_venc_cmd.h` [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.h:20]；缓冲、元数据与日志的符号由清单里已有的 `mpp/base/mpp_buffer.c`、`mpp/base/mpp_meta.c` 与 `osal/mpp_log.c` 提供，构建脚本因此给包含路径加一条 `utils`。它从自己的内部缓冲组取四块缓冲（`MPP_BUFFER_TYPE_ION | MPP_BUFFER_FLAGS_CACHABLE`），走本程序假平台的分配器 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:736-754]。编译这一份不需要改 MPP 的源码：clang-cl 19.1.5 下直接编过。
- 两个编码器同处一个进程：`enc_impl.c` 按编码号在表里选，两个编码器不共享状态；码率控制的模型也各有一份（`rc_api.c` 的登记表里 `default_h264e`、`default_h265e`、`smt_h264e`、`smt_h265e` 四项各由自己的 `.c` 提供）[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_api.c:82-87]。
- 设备命令的能力表 `mpp_get_mpp_service_cmd_cap` 在 MPP 里取内核的查询结果：`mpp_plat_srv_init` 先写一组缺省值 [参考: ext-src/rockchip-mpp/osal/mpp_platform.c:113-120]，有 `/proc/mpp_service/support_cmd` 时由 `check_mpp_service_cap` 用 `MPP_CMD_QUERY_CMD_SUPPORT` 逐组改写 [参考: ext-src/rockchip-mpp/osal/mpp_platform.c:127-147]，读写入口在 [参考: ext-src/rockchip-mpp/osal/mpp_platform.c:206-216]。电脑上没有这两样，假平台给的就是上面那组缺省值（`send_cmd = MPP_CMD_SEND_BASE + 1`）。HEVC HAL 在 `init` 里按 `cap->send_cmd > MPP_CMD_SET_SESSION_FD` 定 `tile_parall_en` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1606-1611]，本程序里它是 0。这一位只在 `tile_num > 1` 时选用多 tile 的双核链路径（`start` 里 `k` 的两处判断、`wait` 与 `ret_task` 的轮询次数），一个 tile 时两条路径写的寄存器相同；本阶段的段都是一个 tile、一帧一个作业。
- 电脑上实测（`-mpp-info`）：`hal: avc enc -> hal_h264e_vepu580 client 16`、`hal: hevc enc -> hal_h265e_v580 client 16`、`hal: jpeg enc -> hal_jpege_vepu2 client 18`，`support:` 行末 `avc_enc=1 hevc_enc=1 jpeg_enc=1`。后三项是 `mpp_check_support_format(MPP_CTX_ENC, <编码>)` 的返回值。
- `mpp_hal.h` 经 `hal_dec_task.h`、`mpp_enc_hal.h` 经 `hal_enc_task.h` 各定义一份成员相同的 `struct MppSyntax_t` 与 `MppSyntax` [参考: ext-src/rockchip-mpp/mpp/hal/inc/hal_dec_task.h:32-35][参考: ext-src/rockchip-mpp/mpp/hal/inc/hal_enc_task.h:43-46]，两份头同处一个翻译单元时结构标签重定义。MPP 自己的文件从不同时包含这两份头；本程序的 `rofake_plat.c` 两样都要，包含后一份之前把它的两个名字改成本文件的专用名，两份结构的布局相同，改名不影响字段的用法。

## Windows 上的 OS 层

- `osal/linux/os_mem.c`、`os_env.c`、`os_log.c` 的全部内容都包在 `#if defined(linux) && !defined(__ANDROID__)` 里 [参考: ext-src/rockchip-mpp/osal/linux/os_mem.c:6-27][参考: ext-src/rockchip-mpp/osal/linux/os_env.c:6-53][参考: ext-src/rockchip-mpp/osal/linux/os_log.c:6-86]；clang-cl 不定义 `linux` 宏，这三个文件在 Windows 上即使被编译也是空的翻译单元。
- 本程序不把这三个文件放进编译清单（`mpp-sources.txt` 不收它们），因此它们实际不参与编译；`os_malloc`、`os_realloc`、`os_free`、`os_get_env_u32`、`os_get_env_str`、`os_set_env_u32`、`os_set_env_str`、`os_log_*` 等 OS 层符号由本程序的 `mppwin/os_layer.c` 按 MPP 的头实现 [参考: ext-src/rockchip-mpp/osal/os_mem.h:13-15][参考: ext-src/rockchip-mpp/osal/os_env.h:15-19][参考: ext-src/rockchip-mpp/osal/os_log.h:22-27]。

## 分配器

- `std` 分配器的分配函数直接返回失败，并向标准错误写一句 "std allocator should be used on simulation mode only" [参考: ext-src/rockchip-mpp/osal/allocator/allocator_std.c:42-53]。
- 运行时按设备节点是否存在判定哪些分配器可用：`/dev/ion`、`/dev/dri/renderD128` 或 `/dev/dri/card0`、`/dev/dma_heap` 都不存在时 `mpp_runtime.c` 报 "can NOT found any allocator" [参考: ext-src/rockchip-mpp/osal/mpp_runtime.c:174-184]。
- 电脑上没有这三种设备节点；假分配器顶替的是这些分配器中的一种，由它提供内存与文件号。
- `mpp_allocator.c` 按 `mpp_rt_allcator_is_valid` 的顺序选：ION 与 DRM 两种请求都先看 `DMA_HEAP`，再看 ION，再看 DRM，都不可用时落到 `std` [参考: ext-src/rockchip-mpp/osal/mpp_allocator.c:146-173]。本程序的运行时只报 `NORMAL` 与 `DMA_HEAP` 可用，因此解码用的缓冲区都来自假分配器，`std` 选不到。
- 假分配器的文件号从 64 起给出，与内核 dma-buf 的文件号无关：本程序只用它区分缓冲区，并把文件号到大小的对应记下来供打印。
- MPP 的翻译单元里 `access` 到不了替身：`mpp_common.h` 的 `_WIN32` 分支在强制包含头之后把 `access` 定义为 `_access` [参考: ext-src/rockchip-mpp/osal/inc/mpp_common.h:129-157]，调用因此落到 UCRT 的 `_access`。不改 MPP 的源码就无法覆盖这处宏。
- 编进清单的 `access` 使用点只有两处：`osal/mpp_trace.c` 里 `ftrace` 的路径探测 [参考: ext-src/rockchip-mpp/osal/mpp_trace.c:44-73]，与 `mpp/hal/common/hal_dbg.c` 里的转储目录检查 [参考: ext-src/rockchip-mpp/mpp/hal/common/hal_dbg.c:128-141]，后者属调试路径，默认不走。这些路径在电脑上都不存在：走 UCRT 的 `_access` 与走替身的 `access` 结果相同，都返回 −1。

## 环形缓冲

- MPP 的 `mpp_ring.c` 先用 `memfd_create` 建一块无名内存，再用两次 `mmap` 把同一段内存映射到相邻的两处，环形缓冲绕回处的数据因此可以连着读 [参考: ext-src/rockchip-mpp/osal/mpp_ring.c:156-167][参考: ext-src/rockchip-mpp/osal/mpp_ring.c:71-101]。
- HEVC 的分帧解析器在分帧模式（`split_parse`）下初始化时就要求这块环形缓冲成功 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_api.c:35-36]，失败时直接返回 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_spliter.c:86-91]。替身的 `memfd_create`、`mmap` 都返回 `ENOSYS`，因此本程序替换 `mpp_ring.c`，用 Windows 的页面文件节区做同样的双映射。

## kmpp 的对象层与系统服务

- `kmpp` 的对象定义优先从内核取：`kmpp_ktrie_get` 用 `open` 打开 `/dev/kmpp_objs` 与 `/dev/kmpp_ioctl`，失败即返回 [参考: ext-src/rockchip-mpp/kmpp/base/kmpp_obj.c:331-346]；`kmpp_objs_init` 见打开失败就跳过内核路径 [参考: ext-src/rockchip-mpp/kmpp/base/kmpp_obj.c:451-458]。
- 此后每个对象定义先试 `kmpp_objdef_get`，失败时由 `kmpp_objdef_register` 按用户态的结构定义重建 [参考: ext-src/rockchip-mpp/kmpp/base/inc/kmpp_obj_helper.h:532-556]，`kmpp_objdef_get` 在没有内核对象服务时返回失败 [参考: ext-src/rockchip-mpp/kmpp/base/kmpp_obj.c:673-703]。
- 电脑上实测（`kmpp_obj_debug=1` 运行 `-mpp-info`）：标准错误出现 `/dev/kmpp_ioctl open failed`、`/dev/kmpp_objs open failed`，随后是 `objdef KmppBufGrpCfg registered size 80`、`objdef KmppBufGrp registered size 336`、`objdef KmppFrame registered size 168` 等用户态注册行，回落路径走通。
- MPP 的系统服务（`mpp/mpp_sys.c`）只在 `mpp_sys_debug` 非 0 时建命令管道与线程 [参考: ext-src/rockchip-mpp/mpp/mpp_sys.c:700-749]，管道用 `mkfifo` [参考: ext-src/rockchip-mpp/mpp/mpp_sys.c:620-622]；Windows 上没有这个函数，替身头也不含 `sys/stat.h`，因此本程序不编这个文件，`mpp_sys_attach` 与 `mpp_sys_detach` 返回"没有系统服务线程"。
- HAL 与解析器在 `main` 之前登记完成：`-mpp-info` 直接调用 `mpp_dec_hal_api_get` 就取到八种编码各自的 HAL 名字与客户端号，说明带优先级的构造函数按次序执行。

## 构建时写的 version.h

- MPP 的 CMake 用 `configure_file` 把 `build/cmake/version.in` 写进源码树的 `mpp/version.h` [参考: ext-src/rockchip-mpp/CMakeLists.txt:264-267]。
- 模板里的宏是 `MPP_VERSION`、`MPP_VER_HIST_CNT` 与 `MPP_VER_HIST_0` 至 `MPP_VER_HIST_9`；`MPP_VERSION` 是带引号的字符串 [参考: ext-src/rockchip-mpp/build/cmake/version.in:20-31]。
- `mpp/mpp_info.c` 只包含这个头并取上述宏，要编过就必须先有 `version.h` [参考: ext-src/rockchip-mpp/mpp/mpp_info.c:15]。
- 本程序的构建脚本按同一组宏名把 `version.h` 写进产物目录的 `gen/` 子目录，不写 MPP 树；`MPP_VERSION` 写被编的 MPP 提交的前 12 位，历史条数写 0，十条历史写空串。

## `mpp_common.h` 的 `_WIN32` 分支

- 定义 `_WIN32` 时采用另一个分支：`snprintf` 换成 `_snprintf`，`fseeko` 换成 `_fseeki64`，`chdir`、`mkdir`、`access` 分别换成 `_chdir`、`_mkdir`、`_access`，`off_t` 换成 `_off_t`，并自己定义 `R_OK`、`W_OK`、`X_OK`、`F_OK`；这一支不包含 `<unistd.h>` 与 `<fcntl.h>` [参考: ext-src/rockchip-mpp/osal/inc/mpp_common.h:130-157]。
- 因此替身头要自带 `ssize_t`、`pid_t`、`O_*`、`access` 的模式常量与其他函数声明，并且不能与这一支同时定义同名宏。
- `mpp_dup` 无条件调用 `fcntl`；定义了 `F_DUPFD_CLOEXEC` 以后它只用 `F_DUPFD_CLOEXEC` 这一个命令 [参考: ext-src/rockchip-mpp/osal/inc/mpp_common.h:209-226]。

## 在 clang-cl 下编译

- MPP 用了语句表达式、`typeof` 与零长数组一类 GNU 扩展，要用 GNU C 模式（`-std=gnu11`）；C11 模式下这些构造报错。语句表达式与 `typeof` 见于 `osal/inc/mpp_hash.h` 的 `WRITE_ONCE`、`READ_ONCE` 与哈希链遍历 [参考: ext-src/rockchip-mpp/osal/inc/mpp_hash.h:44-49][参考: ext-src/rockchip-mpp/osal/inc/mpp_hash.h:155-176]，零长数组见于设备配置结构 [参考: ext-src/rockchip-mpp/osal/inc/mpp_device.h:71]。
- 构建脚本给 MPP 的文件加 `-w`，MPP 头里的告警因此不计入本程序的警告数。目前清单里的 159 个文件在 clang-cl 19.1.5 下全部编过，0 警告。
- MSVC 的内建函数在 clang-cl 下要在 `<intrin.h>` 里声明。HEVC 编码器的 `CLZ32` 在 `_MSC_VER` 下用 `_BitScanReverse` 找最高位 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_enctropy.c:27-30]；替身头 `mppwin/mppwin_prelude.h` 末尾包含这个头。
- UCRT 默认把 `open`、`read`、`close`、`write`、`access`、`lseek`、`unlink` 声明成 `_open` 一类的别名 [参考: SDK: ucrt/corecrt.h:413]，替身要用这些名字做真函数；替身头因此在包含任何系统头之前定义 `_CRT_DECLARE_NONSTDC_NAMES=0`。若不禁用别名，替身的 `read` 与 UCRT 的别名同签名不同返回类型，编译报冲突。
- Linux 的 `alloca` 在 Windows 的 UCRT 里同样受非标准名开关控制；替身头把它映射到编译器的内建版本 `__builtin_alloca`，不依赖运行库。
- `struct timeval` 由 Windows 的 winsock2.h 与 Linux 的 `sys/time.h` 各自定义；含 MPP 头的翻译单元与含向量头的翻译单元分开，两者不会同时被包含。
