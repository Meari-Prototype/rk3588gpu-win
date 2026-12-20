# 视频提交格式的接口

本文件逐字段写两处私有数据、标志位、magic 表、版本兼容规则与日志行。结构定义在 `driver/rk3588gpu_wddm.h` 的 §21，与用户态驱动共用一个头。

## 1. 视频上下文的私有数据

建上下文时作为 `DXGKARG_CREATECONTEXT.pPrivateDriverData` 传入，长度由 `PrivateDriverDataSize` 给出。

```c
#define RKG_VID_CTX_PRIV_MAGIC      'VKGR'      /* 0x564B4752 */
#define RKG_VID_CTX_PRIV_VERSION    1u
#define RKG_VID_CTX_PRIV_SIZE       16u         /* 受理的最小长度，长于它时只用前 16 字节 */
#define RKG_VID_CTX_FLAGS_NONE      0u          /* 标志的位未定义，置 0 */

typedef struct _RKG_VID_CTX_PRIV {
  uint32_t  Magic;        /* 'VKGR' */
  uint16_t  Version;      /* 1 */
  uint16_t  Unit;         /* 1 = VDPU381，2 = VDPU981，3 = VEPU580，4 = VDPU121，5 = rkjpegd，6 = VEPU121，7 = RGA3，8 = IEP2 */
  uint32_t  Flags;        /* 位未定义，置 0 */
  uint32_t  Reserved;     /* 0 */
} RKG_VID_CTX_PRIV;       /* 16 字节 */
```

| 字段 | 取值 | 不合格时 |
|---|---|---|
| `Magic` | `'VKGR'` | `STATUS_INVALID_PARAMETER` |
| `Version` | 1 | `STATUS_INVALID_PARAMETER` |
| `Unit` | 与节点表一致：单元 1（VDPU381）、2（VDPU981）、3（VEPU580）、4（VDPU121）、5（rkjpegd）、6（VEPU121）、7（RGA3）或 8（IEP2） | `STATUS_INVALID_PARAMETER` |
| `Flags` | 0；非 0 时接受并写一行 `D` 级日志 | 不拒绝 |
| `Reserved` | 0 | 不检查 |

长度不足 16 字节时返回 `STATUS_INVALID_PARAMETER`；长于 16 字节时只用前 16 字节，其余忽略。

## 2. 视频提交的私有数据

每次提交时作为 `DXGKARG_SUBMITCOMMANDVIRTUAL.pPrivateDriverData` 开头用户态驱动的一段传入，其长度为 `DmaBufferUmdPrivateDataSize`；整块缓冲按创建上下文时报告的 `DmaBufferPrivateDataSize` 分配 `[SDK: d3dkmddi.h:5218-5232]`：解码节点（单元 1、2、4、5）报告 3096（接受 3088 字节 `RKG_VID_SUB_PRIV` 与包含 8 字节用户序号的 3096 字节 `RKG_VID_SUB_DEC_PRIV`），RGA3（单元 7）报告并仅接受 3088（`RKG_VID_SUB_PRIV`），编码节点（单元 3、6）与 IEP2（单元 8）报告并仅接受 16408（`RKG_VID_SUB_ENC_PRIV`）。内核经 `RkgVidSubPrivPlan` 按 `DmaBufferUmdPrivateDataSize` 判定长度是否合法：不属于本单元允许长度时计入原因码 0 并在首次出现时输出期望长度。两份写表的头逐字段相同，仅条目数组长度不同。

```c
#define RKG_VID_SUB_PRIV_MAGIC      'WKGR'      /* 0x574B4752 */
#define RKG_VID_SUB_PRIV_VERSION    1u
#define RKG_VID_SUB_HDR_SIZE        16u         /* 头的长度：magic 4 + 版本 2 + 单元 2 + 格式 2 + 条目数 2 + 标志 4 */
#define RKG_VID_SUB_MAX_ENTRIES     384u        /* 解码节点的条目上限，超过时整条提交被拒，不截断 */
#define RKG_VID_SUB_PRIV_SIZE       3088u       /* = 16 + 384 x 8，384 条写表长度（RGA3 与不带序号的解码提交） */
#define RKG_VID_SUB_DEC_PRIV_SIZE   3096u       /* = 3088 + 8，解码节点的 DmaBufferPrivateDataSize */
#define RKG_VID_SUB_MAX_ENTRIES_VEPU580 2048u   /* 编码节点的条目上限 */
#define RKG_VID_SUB_PRIV_SIZE_VEPU580   16400u  /* = 16 + 2048 x 8，编码写表的长度 */
#define RKG_VID_SUB_ENC_PRIV_SIZE   16408u      /* = 16400 + 8，编码节点的 DmaBufferPrivateDataSize */
#define RKG_VID_SUB_UNIT_VDPU381    1u
#define RKG_VID_SUB_UNIT_VDPU981    2u
#define RKG_VID_SUB_UNIT_VEPU580    3u
#define RKG_VID_SUB_FMT_HEVC        0u
#define RKG_VID_SUB_FMT_H264        1u
#define RKG_VID_SUB_FMT_VP9         2u
#define RKG_VID_SUB_FMT_AV1         17u
#define RKG_VID_SUB_FMT_H264E       0x100u      /* H.264 编码；第二段的 HEVC 编码取 0x101 */
#define RKG_VID_SUB_UNIT_VDPU121    4u
#define RKG_VID_SUB_UNIT_RKJPEGD    5u
#define RKG_VID_SUB_FMT_MPEG4       0x201u      /* VDPU121 的格式号 = 0x200 | dec_mode */
#define RKG_VID_SUB_FMT_H263        0x202u
#define RKG_VID_SUB_FMT_MPEG2       0x205u
#define RKG_VID_SUB_FMT_MPEG1       0x206u
#define RKG_VID_SUB_FMT_VP8         0x20Au
#define RKG_VID_SUB_FMT_JPEG        0x300u      /* rkjpegd 只收它 */
#define RKG_VID_SUB_UNIT_VEPU121    6u
#define RKG_VID_SUB_FMT_JPEGE       0x402u      /* JPEG 编码；低 4 位等于硬件格式码 2 */
#define RKG_VID_SUB_MAX_ENTRIES_VEPU121 384u
#define RKG_VID_SUB_UNIT_RGA3       7u
#define RKG_VID_SUB_FMT_RGA3        0x500u      /* RGA3 的二维命令写表；两核共用 */
#define RKG_VID_SUB_UNIT_IEP2       8u
#define RKG_VID_SUB_FMT_IEP2        0x600u      /* IEP2 的去隔行配置写表；60 个配置寄存器 */
#define RKG_VID_NODE_NAME_STR_VDPU381   "VDPU381"   /* 节点名；名字加 _W 的是同一串的宽字符（L"VDPU381"） */
#define RKG_VID_NODE_NAME_STR_VDPU981   "VDPU981"
#define RKG_VID_NODE_NAME_STR_VEPU580   "VEPU580"
#define RKG_VID_NODE_NAME_STR_VDPU121   "VDPU121"
#define RKG_VID_NODE_NAME_STR_RKJPEGD   "RKJPEGD"
#define RKG_VID_NODE_NAME_STR_VEPU121_0 "VEPU121-0" /* 另有三组 _1～_3；名字加 _W 为宽字符 */
#define RKG_VID_NODE_NAME_STR_RGA3      "RGA3"
#define RKG_VID_NODE_NAME_STR_IEP2      "IEP2"
#define RKG_VID_VENC_CORE_CLK_KHZ   594000u     /* 编码核 0 的 core 时钟，库按它算看门狗 */

#define RKG_VID_REG_F_IOVA          0x0001u     /* 条目标志 bit0：值是 GPU 虚拟地址 */
#define RKG_VID_REG_F_RSVD          0xFFFEu     /* bit1～bit15 保留，置了非 0 时整条提交失败 */
#define RKG_VID_REG_BASE            0x000u      /* 单元 1 的可写偏移下界 */
#define RKG_VID_REG_LIMIT           0x458u      /* 单元 1 的可写偏移上界；单元 2 为 0x008～0x628 */

typedef struct _RKG_VID_REG_ENTRY {
  uint16_t  Reg;          /* 单元内寄存器的字节偏移，4 的倍数；单元 1 为 0x000～0x458，单元 2 为 0x008～0x628 */
  uint16_t  Flags;        /* bit0 = 值是 IOVA；其它位保留，置了非 0 时整条提交失败 */
  uint32_t  Value;
} RKG_VID_REG_ENTRY;      /* 8 字节 */

typedef struct _RKG_VID_SUB_PRIV {
  uint32_t           Magic;
  uint16_t           Version;
  uint16_t           Unit;
  uint16_t           Format;
  uint16_t           Count;      /* 条目数，0～384 */
  uint32_t           Flags;      /* 位未定义，置 0 */
  RKG_VID_REG_ENTRY  Entry[RKG_VID_SUB_MAX_ENTRIES];
} RKG_VID_SUB_PRIV;       /* 16 + 3072 = 3088 字节 */

typedef struct _RKG_VID_SUB_PRIV_VEPU580 {
  uint32_t           Magic;      /* 与解码的那一份同一个 magic */
  uint16_t           Version;
  uint16_t           Unit;       /* 3 */
  uint16_t           Format;     /* 0x100 */
  uint16_t           Count;      /* 条目数，0～2048 */
  uint32_t           Flags;
  RKG_VID_REG_ENTRY  Entry[RKG_VID_SUB_MAX_ENTRIES_VEPU580];
} RKG_VID_SUB_PRIV_VEPU580;      /* 16 + 16384 = 16400 字节 */

typedef struct _RKG_VID_SUB_ENC_PRIV {
  RKG_VID_SUB_PRIV_VEPU580 Table;      /* 偏移 0：写表 */
  uint64_t                 UserSeq;    /* 偏移 16400：用户序号 */
} RKG_VID_SUB_ENC_PRIV;          /* 16408 字节 */

typedef struct _RKG_VID_SUB_DEC_PRIV {
  RKG_VID_SUB_PRIV         Table;      /* 偏移 0：写表 */
  uint64_t                 UserSeq;    /* 偏移 3088：用户序号 */
} RKG_VID_SUB_DEC_PRIV;          /* 3096 字节 */
```

编码提交在写表之后接用户序号 `UserSeq`（16408 字节，经 Escape `0xE0A` 取回结果）；解码提交同时受理 3088 字节（无 `UserSeq`，不写入结果环）与 3096 字节（`RKG_VID_SUB_DEC_PRIV`，`UserSeq` 非 0 时写入解码结果环，经 Escape `0xE0B` 取回结果）。其余长度按长度不合法拒绝（原因码 0）。IEP2（单元 8）复用编码的 16408 字节结构。

两份写表的头在同一个偏移上：`Magic` 0、`Version` 4、`Unit` 6、`Format` 8、`Count` 10、`Flags` 12、`Entry` 16。用户态按同一份代码填头，内核按同一份代码读头；编译期断言核对七个偏移两两相等。

### 2.1 头的字段

| 字段 | 取值 | 校验 |
|---|---|---|
| `Magic` | `'WKGR'` | 不等则拒绝整个提交 |
| `Version` | 1 | 不等则拒绝 |
| `Unit` | 1（VDPU381）、2（VDPU981）、3（VEPU580）、4（VDPU121）、5（rkjpegd）、6（VEPU121）、7（RGA3）或 8（IEP2） | 不等于本节点的单元时拒绝。节点的提交用节点表给该节点序的单元号，与节点序由节点表换算 |
| `Format` | 单元 1：0（HEVC）、1（H.264）或 2（VP9）；单元 2：17（AV1）；单元 3：`0x100`（H.264 编码）或 `0x101`（HEVC 编码）；单元 4：`0x201`、`0x202`、`0x205`、`0x206`、`0x20A`；单元 5：`0x300`（JPEG）；单元 6：`0x402`（JPEG 编码）；单元 7：`0x500`（RGA3）；单元 8：`0x600`（IEP2） | 与单元不符时拒绝并写格式号。单元 4 另核写表里 `0x0D4` 的低 4 位等于格式号的低 4 位，单元 6 另核四个控制条目，单元 8 另核 60 个配置寄存器都在（见[作业校验的接口](../validation/reference.md)） |
| `Count` | 0～本单元的上限（单元 1、2、4、5、6、7、8 是 384，单元 3 是 2048） | 大于上限时拒绝整个提交，不截断 |
| `Flags` | 0 | 非 0 时整条提交失败：作业校验的原因码 9，日志写 `header flags 0x%x`，不带条目下标与寄存器号（见[作业校验的接口](../validation/reference.md)第 2 节） |

`Count` 为 0 是合法提交：作业只写内核自管的寄存器就启动。这一种用于验证提交通路，见 [testing.md](testing.md)。

### 2.2 条目的字段

| 字段 | 取值 | 校验 |
|---|---|---|
| `Reg` | 4 的倍数；单元 1 为 `0x000`～`0x458`，单元 2 为 `0x008`～`0x628`，单元 4 为 `0x0C8`～`0x278`，单元 5 为 `0x004`～`0x044`，单元 6 为 `0x000`～`0x2DC`，单元 7 为 `0x100`～`0x1BC`，单元 8 为 `0x004`～`0x17C`；单元 3 按可写区段 | 不是 4 的倍数、超出本单元的范围、或不在本单元的白名单里时拒绝 |
| `Flags` 的 bit0 | 1 表示 `Value` 是 GPU 虚拟地址 | 置 1 时按[作业校验](../validation/reference.md)核对地址范围 |
| `Flags` 的 bit1～bit15 | 0 | 非 0 时整条提交失败 |
| `Value` | 任意 32 位值 | 按 `Reg` 与 `Flags` 校验 |

`Reg` 是单元内的字节偏移，不是窗口内的偏移。内核写寄存器时加上窗口基址与段基址（见[作业执行与完成的设计](../jobs/design.md)）。

### 2.3 常量与取值

| 常量 | 取值 | 含义 |
|---|---|---|
| `RKG_VID_CTX_PRIV_MAGIC` | `0x564B4752` | 视频上下文私有数据的 magic（`'VKGR'`） |
| `RKG_VID_CTX_PRIV_VERSION` | 1 | 上下文私有数据的版本 |
| `RKG_VID_CTX_PRIV_SIZE` | 16 | 受理的最小长度，也是结构本身的长度 |
| `RKG_VID_CTX_FLAGS_NONE` | 0 | 标志的位全未定义，用户态置 0 |
| `RKG_VID_SUB_PRIV_MAGIC` | `0x574B4752` | 视频提交私有数据的 magic（`'WKGR'`） |
| `RKG_VID_SUB_PRIV_VERSION` | 1 | 提交私有数据的版本 |
| `RKG_VID_SUB_HDR_SIZE` | 16 | 头的长度，也是条目数组的偏移 |
| `RKG_VID_SUB_MAX_ENTRIES` | 384 | 解码单元、RGA3（单元 7）与 IEP2（单元 8）的条目上限；超过时整条提交被拒 |
| `RKG_VID_SUB_PRIV_SIZE` | 3088 | 解码单元与 RGA3（单元 7）的提交私有数据长度 = 16 + 384 × 8（按单元取长度的纯函数 `RkgVidSubPrivSize(7)` 回它） |
| `RKG_VID_SUB_MAX_ENTRIES_VEPU580` | 2048 | 编码节点的条目上限；超过时整条提交被拒 |
| `RKG_VID_SUB_PRIV_SIZE_VEPU580` | 16400 | 编码写表的长度 = 16 + 2048 × 8 |
| `RKG_VID_SUB_ENC_PRIV_SIZE` | 16408 | 编码节点与 IEP2（单元 8）私有数据的长度 = 写表 16400 + 用户序号 8（`RkgVidSubPrivSize(8)` 回它，条目上限按 384 收） |
| `RKG_VID_SUB_UNIT_VDPU381` | 1 | 单元号：vdec0 |
| `RKG_VID_SUB_UNIT_VDPU981` | 2 | 单元号：AV1 解码器 |
| `RKG_VID_SUB_UNIT_VEPU580` | 3 | 单元号：编码核 0 |
| `RKG_VID_SUB_FMT_HEVC` | 0 | 格式号：HEVC（与 VDPU381 reg009 的 `dec_mode`、厂商内核的 `RKVDEC_FMT_H265D` 同号） |
| `RKG_VID_SUB_FMT_H264` | 1 | 格式号：H.264 |
| `RKG_VID_SUB_FMT_VP9` | 2 | 格式号：VP9（与 VDPU381 reg009 的 `dec_mode`、厂商内核的 `RKVDEC_FMT_VP9D` 同号） |
| `RKG_VID_SUB_FMT_AV1` | 17 | 格式号：AV1（与 VDPU981 的 `swreg3` 的 `dec_mode` 同号）；单元 2 只收它 |
| `RKG_VID_SUB_FMT_H264E` | `0x100` | 格式号：H.264 编码；单元 3 收它与 `0x101`（HEVC 编码） |
| `RKG_VID_SUB_UNIT_VDPU121` | 4 | 单元号：VDPU121（MPEG-1/2、MPEG-4、H.263、VP8 解码） |
| `RKG_VID_SUB_UNIT_RKJPEGD` | 5 | 单元号：rkjpegd（JPEG 解码） |
| `RKG_VID_SUB_FMT_MPEG4` | `0x201` | 格式号：MPEG-4 Part 2（`dec_mode` 1）；单元 4 |
| `RKG_VID_SUB_FMT_H263` | `0x202` | 格式号：H.263（`dec_mode` 2）；单元 4 |
| `RKG_VID_SUB_FMT_MPEG2` | `0x205` | 格式号：MPEG-2（`dec_mode` 5）；单元 4 |
| `RKG_VID_SUB_FMT_MPEG1` | `0x206` | 格式号：MPEG-1（`dec_mode` 6）；单元 4 |
| `RKG_VID_SUB_FMT_VP8` | `0x20A` | 格式号：VP8（`dec_mode` 10）；单元 4 |
| `RKG_VID_SUB_FMT_JPEG` | `0x300` | 格式号：JPEG；单元 5 只收它 |
| `RKG_VID_SUB_UNIT_VEPU121` | 6 | 单元号：VEPU121 四核 JPEG 编码器 |
| `RKG_VID_SUB_FMT_JPEGE` | `0x402` | 格式号：JPEG 编码；低 4 位为硬件格式码 2，大于 `0x300` |
| `RKG_VID_SUB_MAX_ENTRIES_VEPU121` | 384 | 单元 6 的条目上限；私有数据复用 2048 条容量的编码结构 |
| `RKG_VID_SUB_UNIT_RGA3` | 7 | 单元号：RGA3（两核二维加速） |
| `RKG_VID_SUB_FMT_RGA3` | `0x500` | 格式号：RGA3 的二维命令写表；大于编码的 `0x402` |
| `RKG_VID_NODE_NAME_STR_RGA3` | `"RGA3"` | RGA3 节点的显示串（窄字符）；宽字符宏为 `RKG_VID_NODE_NAME_STR_RGA3_W` |
| `RKG_VID_SUB_UNIT_IEP2` | 8 | 单元号：IEP2（去隔行） |
| `RKG_VID_SUB_FMT_IEP2` | `0x600` | 格式号：IEP2 的去隔行配置写表；大于 RGA3 的 `0x500` |
| `RKG_VID_NODE_NAME_STR_IEP2` | `"IEP2"` | IEP2 节点的显示串（窄字符）；宽字符宏为 `RKG_VID_NODE_NAME_STR_IEP2_W` |
| `RKG_VID_NODE_NAME_STR_VDPU381` 等五个 | `"VDPU381"`、`"VDPU981"`、`"VEPU580"`、`"VDPU121"`、`"RKJPEGD"` | 节点名的显示串（窄字符）；名字加 `_W` 的是同一串的宽字符，节点元数据的 `FriendlyName` 填它 |
| `RKG_VID_NODE_NAME_STR_VEPU121_0`～`_3` | `"VEPU121-0"`～`"VEPU121-3"` | 四个 VEPU121 节点的显示串；对应宽字符宏为 `RKG_VID_NODE_NAME_STR_VEPU121_0_W`～`_3_W` |
| `RKG_VID_VENC_CORE_CLK_KHZ` | 594000 | 编码核 0 的 core 时钟（kHz）：看门狗每毫秒的计数是它除以 256，594 MHz 时为 2320 |
| `RKG_VID_REG_F_IOVA` | `0x0001` | 条目标志 bit0：`Value` 是 GPU 虚拟地址 |
| `RKG_VID_REG_F_RSVD` | `0xFFFE` | 条目标志 bit1～bit15：保留，置了非 0 时整条提交失败 |
| `RKG_VID_REG_BASE` | `0x000` | 单元 1 的可写偏移下界 |
| `RKG_VID_REG_LIMIT` | `0x458` | 单元 1 的可写偏移上界；单元 2 的范围是 `0x008`～`0x628` |

### 2.4 VEPU121 的结果字段

单元 6 复用 `rkgpu_video_enc_result` 与现有版本，结构布局不变。各字段按 VEPU121 的寄存器解释：

| 字段 | 单元 6 的值 |
|---|---|
| `Status` | ISR 保存的 `0x1B4` 原值，包含控制位 |
| `BsBytes` | `0x0D4 >> 3`，内核已把位数换成字节数 |
| `BsPtr` | `0x0D4` 原值 |
| `EncState` | `0x1A0` 原值 |
| `BsHigh`、`SseLow`、`QpSum`、`BusStatus`、`Slices` | 0 |

单元 3 的九个读数与字段含义不变。

## 3. magic 表

| magic | 取值 | 用于 |
|---|---|---|
| `'QKGR'` | `0x514B4752` | 适配器标识（`RKG_QAI_PRIV_HDR`） |
| `'AKGR'` | `0x414B4752` | 分配私有数据 |
| `'XKGR'` | `0x584B4752` | 3D 上下文私有数据 |
| `'SKGR'` | `0x534B4752` | 3D 提交私有数据 |
| `'TKGR'` | `0x544B4752` | 资源私有数据 |
| `'HKGR'` | `0x484B4752` | 硬件队列私有数据 |
| `'VKGR'` | `0x564B4752` | 视频上下文私有数据 |
| `'WKGR'` | `0x574B4752` | 视频提交私有数据 |

编译期断言核对八个值两两不等。

## 4. 版本兼容

| 变化 | 版本 | 内核的处理 |
|---|---|---|
| 追加字段或追加标志位 | 加 1 | 受理旧版本，按旧版本的字段解释 |
| 改变已有字段的含义或删除字段 | 不加 | 拒绝旧版本 |
| 只追加新的 `Unit` 值 | 不加 | 按节点表核对；单元号与节点序不符时拒绝 |
| 只追加新的 `Format` 值 | 不加 | 按格式号分别校验 |
| 新增一个单元用更大的写表（同一套头） | 不加 | 按本单元的 `DmaBufferPrivateDataSize` 与条目上限受理；头的布局没变，旧单元的那一份不受影响 |

## 5. 编译期断言

新增的编译期断言覆盖下列各项，任一条不成立时无法编译：

| 断言 | 期望 |
|---|---|
| `sizeof(RKG_VID_CTX_PRIV)` | 16 |
| `sizeof(RKG_VID_REG_ENTRY)` | 8 |
| `sizeof(RKG_VID_SUB_PRIV)` | 3088 |
| `RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Magic)` | 0 |
| `RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Version)` | 4 |
| `RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Unit)` | 6 |
| `RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Flags)` | 8 |
| `RKGPU_W_OFFSETOF(RKG_VID_CTX_PRIV, Reserved)` | 12 |
| `RKGPU_W_OFFSETOF(RKG_VID_REG_ENTRY, Reg)` | 0 |
| `RKGPU_W_OFFSETOF(RKG_VID_REG_ENTRY, Flags)` | 2 |
| `RKGPU_W_OFFSETOF(RKG_VID_REG_ENTRY, Value)` | 4 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Magic)` | 0 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Version)` | 4 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Unit)` | 6 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Format)` | 8 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Entry)` | 16 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Count)` | 10 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV, Flags)` | 12 |
| `sizeof(((RKG_VID_SUB_PRIV *)0)->Entry)` | 3072（384 × 8） |
| `RKG_VID_SUB_HDR_SIZE + 384 × 8` | 3088 |
| `sizeof(RKG_VID_SUB_PRIV_VEPU580)` | 16400 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_PRIV_VEPU580, …)` | 与解码的那一份逐字段相同：`Magic` 0、`Version` 4、`Unit` 6、`Format` 8、`Count` 10、`Flags` 12、`Entry` 16 |
| `sizeof(((RKG_VID_SUB_PRIV_VEPU580 *)0)->Entry)` | 16384（2048 × 8） |
| `RKG_VID_SUB_HDR_SIZE + 2048 × 8` | 16400 |
| `sizeof(RKG_VID_SUB_ENC_PRIV)` | 16408 |
| `RKGPU_W_OFFSETOF(RKG_VID_SUB_ENC_PRIV, Table)`、`…UserSeq` | 0、16400 |
| 两份写表的七个头偏移两两相等 | 均成立 |
| `RKG_VID_SUB_UNIT_VEPU580` | 不等于单元 1、2 |
| `RKG_VID_SUB_UNIT_VEPU121` | 6，且不等于单元 1～5 |
| `RKG_VID_SUB_FMT_JPEGE` | `0x402`，大于 `0x300`，低 4 位为 2 |
| `RKG_VID_SUB_MAX_ENTRIES_VEPU121` | 384，不大于 `RKG_VID_SUB_MAX_ENTRIES_VEPU580` |
| `RKG_VID_NODE_NAME_STR_VEPU121_0`～`_3` 及宽字符 | 各 9 个字符加结尾 0 |
| `RKG_VID_SUB_UNIT_RGA3` | 7，且不等于单元 1～6 |
| `RKG_VID_SUB_FMT_RGA3` | `0x500`，大于 `0x402` |
| `RKG_VID_NODE_NAME_STR_RGA3` 及宽字符 | `"RGA3"`，各 4 个字符加结尾 0 |
| `RKG_VID_SUB_UNIT_IEP2` | 8，且不等于单元 1～7 |
| `RKG_VID_SUB_FMT_IEP2` | `0x600`，大于 `0x500` |
| `RKG_VID_NODE_NAME_STR_IEP2` 及宽字符 | `"IEP2"`，各 4 个字符加结尾 0 |
| `RKG_VID_SUB_FMT_H264E` | 大于所有解码格式号（0、1、2、17）且不小于 `0x100` |
| `RKG_VID_VENC_CORE_CLK_KHZ` | 594000 |
| 八个 magic 两两不等 | 均成立 |

## 6. 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 建上下文时 `Flags` 非 0 | `D` | 上下文指针、标志取值 |
| 提交被拒绝 | `W` | 对象（进程、上下文、提交栅栏号）、字段（私有数据的字段名或条目下标）、取值；同一原因只写第一次，之后计数 |
| 提交被接受 | `D` | 条目数、格式号、条目里标了地址的条数；每第 64 次之后不再写 |
| 私有数据的长度不到本单元的那一份 | `W` | 对象（进程、上下文、提交栅栏号）、调用者给的长度、本单元要的长度（解码 3088 或 3096、编码与 IEP2 16408、RGA3 3088）与单元号；同一原因只写第一次，之后计数 |

日志行的具体文字见[作业校验的接口](../validation/reference.md)：拒绝发生在校验里，由校验统一写。
