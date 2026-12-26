/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_vlut.h —— -vlut：视频处理的一维与三维查找表（模块文档
 * docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_vproc.h 之后被包含，不单独编译。
 * 全部离屏：处理的输入图样只写进内存再上传，输出读回在 CPU 上比，不建窗口，不在
 * 屏幕上绘制。
 *
 * 四项：
 *   vlut_runtime 运行时有没有查找表这一代的接口：QueryInterface 取
 *                 ID3D12VideoDevice5 与 ID3D12VideoProcessCommandList5。取不到时
 *                 这一项 SKIP reason=runtime_no_lut，其余三项不运行。程序要求应用
 *                 本地的运行时（d3d12probe-agility.exe，或给了 -agility）而实际装载
 *                 的是系统目录的 D3D12Core.dll 或没有装载时，先判
 *                 reason=agility_core_not_loaded（见下文"判定"）。行末写
 *                 core=<D3D12Core.dll 的全路径> sdk=<导出值或 none>，取自建设备入口
 *                 的 D12P loader 一行。
 *   vlut_caps     类 53（D3D12_FEATURE_VIDEO_PROCESS_SUPPORT1）对两组 CUSTOM 输入的
 *                 回答：R10G10B10A2 → R8G8B8A8（三维表的输出空间 RGB 全范围
 *                 BT.709）与 P010 → R10G10B10A2（RGB 全范围 G2084 BT.2020），两张
 *                 表的格式依次为 R10G10B10A2 与 R8G8B8A8。要答支持且查找表的四个
 *                 出参为 0x7、1024、0x3、0xF。
 *   vlut_rgb      R8G8B8A8 64×64 的慢速渐变（每像素 (4x, 4y, 128)），CSC 取单位阵、
 *                 一维表 (i/1023)^2.2、三维表 17³ 的 (r², g·b, (r+g+b)/3)；三线性与
 *                 四面体各处理一次，读回与探针内同式的 CPU 参照比，每通道差不超过 2
 *                 （8 位）。
 *   vlut_yuv      64×64 的 NV12 常值（Y 128、U 64、V 192），CSC 取单位阵、两张表
 *                 取单位映射，三维表的输出空间取 RGB 全范围 BT.709，输出
 *                 R8G8B8A8：每像素 (192, 64, 128)，每通道差不超过 1。
 *
 * 26100 的 SDK 头没有查找表这一代的类型与两个接口，本文件自带声明。声明逐字取自
 * ext-src\ms-directx-headers-video-lut\d3d12video.h（DirectX-
 * Headers 的 main，提交 61c7718954ec73dbdd43c723240fe1a0452a3724，MIT 许可；
 * 本机的 Agility SDK 1.620.2 与 1.722.1-preview 的同一份头逐行相同），整段包在
 * __ID3D12VideoDevice5_INTERFACE_DEFINED__ 一项守卫里：有这一项的 SDK 也给出这一代
 * 的全部类型，整段跳过。与 d3d12probe_priv.h 自带 DXCore 接口定义同一做法，只定义用到的
 * 槽位；设备接口的 CreateVideoEncoderHeap1 一个槽位以 const void * 收描述指针，因为 26100
 * 的 SDK 没有这个槽位在来源中的参数类型 D3D12_VIDEO_ENCODER_HEAP_DESC1，其余槽位照来源
 * 的签名，槽位次序与个数不变。
 *
 * 查找表资源带 VIDEO_PROCESS_1DLUT_ONLY、VIDEO_PROCESS_3DLUT_ONLY（应用侧取值
 * 0x800、0x200，见 Agility SDK 的 um\d3d12.h 的 D3D12_RESOURCE_FLAGS）。
 *
 * 判定（两层见 d3d12probe_video.h 文件头）：
 *   - 程序要求应用本地的运行时，实际装载的是系统目录的 D3D12Core.dll 或没有装载：
 *     本驱动的适配器上第一项 FAIL reason=agility_core_not_loaded，别家显卡上 SKIP
 *     同一原因；其余三项不运行，SKIP 同一原因。这是生成驱动包或复制文件的错误，不能记成
 *     运行时不支持。
 *   - 装上了要求的运行时（或程序本来就用系统运行时），没有两个接口：第一项 SKIP
 *     reason=runtime_no_lut，其余三项不运行（各打一行说明与同一原因的 SKIP）。这是
 *     运行时的版本，不是显卡的能力。
 *   - 本驱动不报查找表时判 FAIL；别家显卡不报时 SKIP reason=lut_not_reported。
 *   - 能力的读数、两种插值与 YUV 通道映射的读数：本驱动的适配器上判 FAIL，别家显卡
 *     写一行 INFO 并打 SKIP reason=driver_specific_value。YUV 通道映射本身由规范规定
 *     （NV12 上采样后 V→R、U→G、Y→B，复合级不做颜色空间换算，复合级之后的空间由
 *     ColorSpace3DLUTOutput 定义，D3D12_Video_Processing_LUT.md 的"DXGI_FORMAT
 *     mappings"一节）；别家显卡只打 SKIP，是因为探针不替别家驱动判对错。
 *   - 建队列、建处理器、建纹理、建表资源、录制、执行、读回被拒：本驱动的适配器上
 *     判 FAIL，别家显卡上 SKIP，原因写哪一步与 hr。
 */
#ifndef D3D12PROBE_VLUT_H
#define D3D12PROBE_VLUT_H

/* ---- 查找表这一代的接口与结构（26100 的 SDK 头没有） --------------------------
 * 来源见文件头。结构、枚举、IID 与虚表的槽位次序逐字取自来源，只去掉 SAL 标注；
 * 本文件只用 ID3D12VideoDevice5::CreateVideoProcessor2 与
 * ID3D12VideoProcessCommandList5::ProcessFrames2 两个入口，处理器对象只调 Release。 */
#ifndef __ID3D12VideoDevice5_INTERFACE_DEFINED__

typedef enum D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAGS {
   D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAG_NONE = 0,
   D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAG_SUPPORTED = 0x1,
   D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAG_1DLUT_SPACING_CURVE = 0x2,
   D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAG_1DLUT_NON_MONOTONICALLY_INCREASING_CURVE = 0x4
} D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAGS;

typedef enum D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION {
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_17x17x17 = 0,
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_33x33x33 = 1,
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_45x45x45 = 2,
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_65x65x65 = 3
} D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION;

typedef enum D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE {
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TRILINEAR = 0,
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TETRAHEDRAL = 1
} D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE;

typedef enum D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_SUPPORT_FLAGS {
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_SUPPORT_FLAG_NONE = 0,
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_SUPPORT_FLAG_TRILINEAR =
      (1 << D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TRILINEAR),
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_SUPPORT_FLAG_TETRAHEDRAL =
      (1 << D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TETRAHEDRAL)
} D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_SUPPORT_FLAGS;

typedef enum D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAGS {
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAG_NONE = 0,
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAG_17x17x17 =
      (1 << D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_17x17x17),
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAG_33x33x33 =
      (1 << D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_33x33x33),
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAG_45x45x45 =
      (1 << D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_45x45x45),
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAG_65x65x65 =
      (1 << D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_65x65x65)
} D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAGS;

typedef struct D3D12_VIDEO_PROCESS_LUT_SUPPORT {
   DXGI_FORMAT Format1DLUT;
   DXGI_FORMAT Format3DLUT;
   DXGI_COLOR_SPACE_TYPE ColorSpace3DLUTOutput;
   D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAGS Flags;
   UINT Native1DLUTSize;
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_SUPPORT_FLAGS Interpolation3DLUTFlags;
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_SUPPORT_FLAGS Dimension3DLUTFlags;
} D3D12_VIDEO_PROCESS_LUT_SUPPORT;

typedef enum D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAGS {
   D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_NONE = 0,
   D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_CSC = 0x1,
   D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_1DLUT = 0x2,
   D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_1DLUT_SPACING = 0x4,
   D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_3DLUT = 0x8
} D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAGS;

typedef enum D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAGS {
   D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAG_NONE = 0,
   D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAG_ENABLE = 0x1
} D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAGS;

typedef struct D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION {
   D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAGS ConfigFlags;
   DXGI_COLOR_SPACE_TYPE UpsampledChromaInput;
   DXGI_FORMAT Format1DLUT;
   DXGI_FORMAT Format3DLUT;
   DXGI_COLOR_SPACE_TYPE ColorSpace3DLUTOutput;
   D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE Interpolation3DLUT;
   D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION Dimension3DLUT;
} D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION;

typedef struct D3D12_VIDEO_PROCESS_TRANSFORM_LUT {
   D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION Configuration;
   D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAGS UpdateFlags;
   float pCSCMatrix[4][3];
   ID3D12Resource *p1DLUTtransform;
   UINT Subresource1DLUT;
   ID3D12Resource *p1DLUTInputSpacing;
   UINT Subresource1DLUTInputSpacing;
   ID3D12Resource *p3DLUTTransform;
} D3D12_VIDEO_PROCESS_TRANSFORM_LUT;

typedef struct D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC1 {
   DXGI_FORMAT Format;
   DXGI_COLOR_SPACE_TYPE ColorSpace;
   DXGI_RATIONAL SourceAspectRatio;
   DXGI_RATIONAL DestinationAspectRatio;
   DXGI_RATIONAL FrameRate;
   D3D12_VIDEO_SIZE_RANGE SourceSizeRange;
   D3D12_VIDEO_SIZE_RANGE DestinationSizeRange;
   BOOL EnableOrientation;
   D3D12_VIDEO_PROCESS_FILTER_FLAGS FilterFlags;
   D3D12_VIDEO_FRAME_STEREO_FORMAT StereoFormat;
   D3D12_VIDEO_FIELD_TYPE FieldType;
   D3D12_VIDEO_PROCESS_DEINTERLACE_FLAGS DeinterlaceMode;
   BOOL EnableAlphaBlending;
   D3D12_VIDEO_PROCESS_LUMA_KEY LumaKey;
   UINT NumPastFrames;
   UINT NumFutureFrames;
   BOOL EnableAutoProcessing;
   D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION ConfigurationLUT;
} D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC1;

typedef struct D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS2 {
   D3D12_VIDEO_PROCESS_INPUT_STREAM InputStream[2];
   D3D12_VIDEO_PROCESS_TRANSFORM Transform;
   D3D12_VIDEO_PROCESS_INPUT_STREAM_FLAGS Flags;
   D3D12_VIDEO_PROCESS_INPUT_STREAM_RATE RateInfo;
   INT FilterLevels[32];
   D3D12_VIDEO_PROCESS_ALPHA_BLENDING AlphaBlending;
   D3D12_VIDEO_FIELD_TYPE FieldType;
   D3D12_VIDEO_PROCESS_TRANSFORM_LUT LUTMode;
} D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS2;

typedef struct D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 {
   UINT NodeIndex;
   D3D12_VIDEO_SAMPLE InputSample;
   D3D12_VIDEO_FIELD_TYPE InputFieldType;
   D3D12_VIDEO_FRAME_STEREO_FORMAT InputStereoFormat;
   DXGI_RATIONAL InputFrameRate;
   D3D12_VIDEO_FORMAT OutputFormat;
   D3D12_VIDEO_FRAME_STEREO_FORMAT OutputStereoFormat;
   DXGI_RATIONAL OutputFrameRate;
   D3D12_VIDEO_PROCESS_SUPPORT_FLAGS SupportFlags;
   D3D12_VIDEO_SCALE_SUPPORT ScaleSupport;
   D3D12_VIDEO_PROCESS_FEATURE_FLAGS FeatureSupport;
   D3D12_VIDEO_PROCESS_DEINTERLACE_FLAGS DeinterlaceSupport;
   D3D12_VIDEO_PROCESS_AUTO_PROCESSING_FLAGS AutoProcessingSupport;
   D3D12_VIDEO_PROCESS_FILTER_FLAGS FilterSupport;
   D3D12_VIDEO_PROCESS_FILTER_RANGE FilterRangeSupport[32];
   D3D12_VIDEO_PROCESS_LUT_SUPPORT SupportLUT;
} D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1;

#define D3D12_FEATURE_VIDEO_PROCESS_SUPPORT1 ((D3D12_FEATURE_VIDEO)53)

DEFINE_GUID(IID_ID3D12VideoProcessor2, 0xa24fdd6b, 0xa2e2, 0x41e4, 0x9e, 0xa7, 0xf4, 0x35, 0xe4, 0xb0, 0x37, 0x51);
DEFINE_GUID(IID_ID3D12VideoProcessCommandList5, 0x187116cc, 0x73da, 0x4a7e, 0xb9, 0x85, 0x43, 0x66, 0xb4, 0xc7, 0xa3,
            0x0e);
DEFINE_GUID(IID_ID3D12VideoDevice5, 0xabbac731, 0x6f08, 0x4ff9, 0x8c, 0x7c, 0x40, 0x4b, 0x40, 0x35, 0xbc, 0x5f);

/* 处理器：只用到 Release（槽位与 IUnknown 相同），其余槽位不定义。 */
typedef struct ID3D12VideoProcessor2 ID3D12VideoProcessor2;
typedef struct ID3D12VideoProcessor2Vtbl {
   HRESULT(STDMETHODCALLTYPE * QueryInterface)(ID3D12VideoProcessor2 *, REFIID, void **);
   ULONG(STDMETHODCALLTYPE * AddRef)(ID3D12VideoProcessor2 *);
   ULONG(STDMETHODCALLTYPE * Release)(ID3D12VideoProcessor2 *);
} ID3D12VideoProcessor2Vtbl;
struct ID3D12VideoProcessor2 {
   const ID3D12VideoProcessor2Vtbl *lpVtbl;
};

/* 视频处理设备（ID3D12VideoDevice5）：最后一个槽位是 CreateVideoProcessor2。 */
typedef struct ID3D12VideoDevice5 ID3D12VideoDevice5;
typedef struct ID3D12VideoDevice5Vtbl {
   HRESULT(STDMETHODCALLTYPE * QueryInterface)(ID3D12VideoDevice5 *, REFIID, void **);
   ULONG(STDMETHODCALLTYPE * AddRef)(ID3D12VideoDevice5 *);
   ULONG(STDMETHODCALLTYPE * Release)(ID3D12VideoDevice5 *);
   HRESULT(STDMETHODCALLTYPE * CheckFeatureSupport)(ID3D12VideoDevice5 *, D3D12_FEATURE_VIDEO, void *, UINT);
   HRESULT(STDMETHODCALLTYPE * CreateVideoDecoder)(ID3D12VideoDevice5 *, const D3D12_VIDEO_DECODER_DESC *, REFIID,
                                                   void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoDecoderHeap)(ID3D12VideoDevice5 *, const D3D12_VIDEO_DECODER_HEAP_DESC *,
                                                       REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoProcessor)(ID3D12VideoDevice5 *, UINT,
                                                     const D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC *, UINT,
                                                     const D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoMotionEstimator)(ID3D12VideoDevice5 *,
                                                           const D3D12_VIDEO_MOTION_ESTIMATOR_DESC *,
                                                           ID3D12ProtectedResourceSession *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoMotionVectorHeap)(ID3D12VideoDevice5 *,
                                                            const D3D12_VIDEO_MOTION_VECTOR_HEAP_DESC *,
                                                            ID3D12ProtectedResourceSession *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoDecoder1)(ID3D12VideoDevice5 *, const D3D12_VIDEO_DECODER_DESC *,
                                                    ID3D12ProtectedResourceSession *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoDecoderHeap1)(ID3D12VideoDevice5 *, const D3D12_VIDEO_DECODER_HEAP_DESC *,
                                                        ID3D12ProtectedResourceSession *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoProcessor1)(ID3D12VideoDevice5 *, UINT,
                                                      const D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC *, UINT,
                                                      const D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC *,
                                                      ID3D12ProtectedResourceSession *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoExtensionCommand)(ID3D12VideoDevice5 *,
                                                            const D3D12_VIDEO_EXTENSION_COMMAND_DESC *,
                                                            const void *, SIZE_T, ID3D12ProtectedResourceSession *,
                                                            REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * ExecuteExtensionCommand)(ID3D12VideoDevice5 *, ID3D12VideoExtensionCommand *,
                                                        const void *, SIZE_T, void *, SIZE_T);
   HRESULT(STDMETHODCALLTYPE * CreateVideoEncoder)(ID3D12VideoDevice5 *, const D3D12_VIDEO_ENCODER_DESC *, REFIID,
                                                   void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoEncoderHeap)(ID3D12VideoDevice5 *, const D3D12_VIDEO_ENCODER_HEAP_DESC *,
                                                       REFIID, void **);
   /* 本槽位在来源中的参数是 D3D12_VIDEO_ENCODER_HEAP_DESC1；26100 的 SDK 没有这个结构，
    * 改以 const void * 收。槽位照来源保留 */
   HRESULT(STDMETHODCALLTYPE * CreateVideoEncoderHeap1)(ID3D12VideoDevice5 *, const void *, REFIID, void **);
   HRESULT(STDMETHODCALLTYPE * CreateVideoProcessor2)(ID3D12VideoDevice5 *, UINT,
                                                      const D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC *, UINT,
                                                      const D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC1 *,
                                                      ID3D12ProtectedResourceSession *, REFIID, void **);
} ID3D12VideoDevice5Vtbl;
struct ID3D12VideoDevice5 {
   const ID3D12VideoDevice5Vtbl *lpVtbl;
};

/* 视频处理命令列表（ID3D12VideoProcessCommandList5）：最后一个槽位是
 * ProcessFrames2。中间槽位照来源的次序与签名，本文件只调 ResourceBarrier 与
 * ProcessFrames2，其余经基接口（d12v_queue 的 proc）调用。 */
typedef struct ID3D12VideoProcessCommandList5 ID3D12VideoProcessCommandList5;
typedef struct ID3D12VideoProcessCommandList5Vtbl {
   HRESULT(STDMETHODCALLTYPE * QueryInterface)(ID3D12VideoProcessCommandList5 *, REFIID, void **);
   ULONG(STDMETHODCALLTYPE * AddRef)(ID3D12VideoProcessCommandList5 *);
   ULONG(STDMETHODCALLTYPE * Release)(ID3D12VideoProcessCommandList5 *);
   HRESULT(STDMETHODCALLTYPE * GetPrivateData)(ID3D12VideoProcessCommandList5 *, REFGUID, UINT *, void *);
   HRESULT(STDMETHODCALLTYPE * SetPrivateData)(ID3D12VideoProcessCommandList5 *, REFGUID, UINT, const void *);
   HRESULT(STDMETHODCALLTYPE * SetPrivateDataInterface)(ID3D12VideoProcessCommandList5 *, REFGUID, const IUnknown *);
   HRESULT(STDMETHODCALLTYPE * SetName)(ID3D12VideoProcessCommandList5 *, LPCWSTR);
   HRESULT(STDMETHODCALLTYPE * GetDevice)(ID3D12VideoProcessCommandList5 *, REFIID, void **);
   D3D12_COMMAND_LIST_TYPE(STDMETHODCALLTYPE * GetType)(ID3D12VideoProcessCommandList5 *);
   HRESULT(STDMETHODCALLTYPE * Close)(ID3D12VideoProcessCommandList5 *);
   HRESULT(STDMETHODCALLTYPE * Reset)(ID3D12VideoProcessCommandList5 *, ID3D12CommandAllocator *);
   void(STDMETHODCALLTYPE * ClearState)(ID3D12VideoProcessCommandList5 *);
   void(STDMETHODCALLTYPE * ResourceBarrier)(ID3D12VideoProcessCommandList5 *, UINT,
                                             const D3D12_RESOURCE_BARRIER *);
   void(STDMETHODCALLTYPE * DiscardResource)(ID3D12VideoProcessCommandList5 *, ID3D12Resource *,
                                             const D3D12_DISCARD_REGION *);
   void(STDMETHODCALLTYPE * BeginQuery)(ID3D12VideoProcessCommandList5 *, ID3D12QueryHeap *, D3D12_QUERY_TYPE, UINT);
   void(STDMETHODCALLTYPE * EndQuery)(ID3D12VideoProcessCommandList5 *, ID3D12QueryHeap *, D3D12_QUERY_TYPE, UINT);
   void(STDMETHODCALLTYPE * ResolveQueryData)(ID3D12VideoProcessCommandList5 *, ID3D12QueryHeap *, D3D12_QUERY_TYPE,
                                              UINT, UINT, ID3D12Resource *, UINT64);
   void(STDMETHODCALLTYPE * SetPredication)(ID3D12VideoProcessCommandList5 *, ID3D12Resource *, UINT64,
                                            D3D12_PREDICATION_OP);
   void(STDMETHODCALLTYPE * SetMarker)(ID3D12VideoProcessCommandList5 *, UINT, const void *, UINT);
   void(STDMETHODCALLTYPE * BeginEvent)(ID3D12VideoProcessCommandList5 *, UINT, const void *, UINT);
   void(STDMETHODCALLTYPE * EndEvent)(ID3D12VideoProcessCommandList5 *);
   void(STDMETHODCALLTYPE * ProcessFrames)(ID3D12VideoProcessCommandList5 *, ID3D12VideoProcessor *,
                                           const D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS *, UINT,
                                           const D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS *);
   void(STDMETHODCALLTYPE * WriteBufferImmediate)(ID3D12VideoProcessCommandList5 *, UINT,
                                                  const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER *,
                                                  const D3D12_WRITEBUFFERIMMEDIATE_MODE *);
   void(STDMETHODCALLTYPE * ProcessFrames1)(ID3D12VideoProcessCommandList5 *, ID3D12VideoProcessor *,
                                            const D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS *, UINT,
                                            const D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS1 *);
   void(STDMETHODCALLTYPE * SetProtectedResourceSession)(ID3D12VideoProcessCommandList5 *,
                                                         ID3D12ProtectedResourceSession *);
   void(STDMETHODCALLTYPE * InitializeExtensionCommand)(ID3D12VideoProcessCommandList5 *,
                                                        ID3D12VideoExtensionCommand *, const void *, SIZE_T);
   void(STDMETHODCALLTYPE * ExecuteExtensionCommand)(ID3D12VideoProcessCommandList5 *, ID3D12VideoExtensionCommand *,
                                                     const void *, SIZE_T);
   void(STDMETHODCALLTYPE * Barrier)(ID3D12VideoProcessCommandList5 *, UINT32, const D3D12_BARRIER_GROUP *);
   void(STDMETHODCALLTYPE * WaitBarrier)(ID3D12VideoProcessCommandList5 *, UINT, const D3D12_BARRIER_GROUP *, UINT,
                                         ID3D12Fence *const *, const UINT64 *);
   void(STDMETHODCALLTYPE * SignalBarrier)(ID3D12VideoProcessCommandList5 *, UINT, const D3D12_BARRIER_GROUP *,
                                           ID3D12Fence *, UINT64);
   void(STDMETHODCALLTYPE * ProcessFrames2)(ID3D12VideoProcessCommandList5 *, ID3D12VideoProcessor2 *,
                                            const D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS *, UINT,
                                            const D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS2 *);
} ID3D12VideoProcessCommandList5Vtbl;
struct ID3D12VideoProcessCommandList5 {
   const ID3D12VideoProcessCommandList5Vtbl *lpVtbl;
};

#endif /* __ID3D12VideoDevice5_INTERFACE_DEFINED__ */

/* ---- 本组用的取值 -------------------------------------------------------------- */

#define D12V_LUT_SIZE 64u        /* 输入与输出纹理的边长 */
#define D12V_LUT_1D_N 1024u      /* 一维表的项数（能力的 Native1DLUTSize） */
#define D12V_LUT_3D_N 17u        /* 三维表每条边的顶点数（维度码 0） */
#define D12V_LUT_RGB_TOL 2u      /* 三线性与四面体的每通道容差（8 位） */
#define D12V_LUT_YUV_TOL 1u      /* YUV 通道映射的每通道容差（8 位） */

/* 查找表资源标志（应用侧，#ifndef 之外不能用 SDK 的枚举名，26100 没有）：
 * D3D12_RESOURCE_FLAG_VIDEO_PROCESS_3DLUT_ONLY = 0x200、
 * D3D12_RESOURCE_FLAG_VIDEO_PROCESS_1DLUT_ONLY = 0x800（Agility SDK 的
 * um\d3d12.h 的 D3D12_RESOURCE_FLAGS）。 */
#define D12V_LUT_RES_FLAG_3D 0x200u
#define D12V_LUT_RES_FLAG_1D 0x800u

/* 输入的颜色空间：CUSTOM 表示颜色语义交给表与矩阵（[LUT] 第 719 行）。 */
#define D12V_LUT_CS_CUSTOM ((DXGI_COLOR_SPACE_TYPE)0xFFFFFFFF)

/* 三维表的输出空间与输出流都用 RGB 全范围 G22 BT.709，两侧相同，驱动不做换算。 */
#define D12V_LUT_CS_RGB DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709

/* YUV 一项的色度取样位置取 BT.709 有限范围这一档（4:2:0 左边对齐）。 */
#define D12V_LUT_CS_YUV DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709

/* 运行时是否交出了查找表这一代的两个接口：由 vlut_runtime 写，其余三项读。
 * g_vlut_why 是没有交出时的原因短词，其余三项的 SKIP 照抄。 */
static int g_vlut_rt;
static const char *g_vlut_why = "runtime_no_lut";

/* ---- 半精度：表里的 R16G16B16A16_FLOAT 项 ---------------------------------------
 * 上传的项与 CPU 参照都按同一个舍入（就近取偶）算，参照与 GPU 读到的是同一组值。 */

static uint16_t
d12v_lut_f16_bits(float v)
{
   uint32_t f;
   uint32_t sign, exp, mant, half, rem, halfway, shift;

   memcpy(&f, &v, sizeof f);
   sign = (f >> 16) & 0x8000u;
   exp = (f >> 23) & 0xffu;
   mant = f & 0x7fffffu;
   if (exp == 0xffu)
      return (uint16_t)(sign | 0x7c00u | (mant != 0u ? 0x200u : 0u));
   if (exp == 0u)
      return (uint16_t)sign; /* 输入的次正规数比半精度能表示的最小值还小 */
   {
      const int32_t he = (int32_t)exp - 127 + 15;

      if (he >= 0x1f)
         return (uint16_t)(sign | 0x7c00u);
      if (he <= 0) {
         shift = (uint32_t)(1 - he) + 13u;
         if (shift > 24u)
            return (uint16_t)sign;
         mant |= 0x800000u;
         half = mant >> shift;
         rem = mant & ((1u << shift) - 1u);
         halfway = 1u << (shift - 1u);
      } else {
         half = ((uint32_t)he << 10) | (mant >> 13);
         rem = mant & 0x1fffu;
         halfway = 0x1000u;
      }
      if (rem > halfway || (rem == halfway && (half & 1u) != 0u))
         half++;
      return (uint16_t)(sign | half);
   }
}

static float
d12v_lut_f16_float(uint16_t h)
{
   const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
   const uint32_t exp = (h >> 10) & 0x1fu;
   const uint32_t mant = h & 0x3ffu;
   uint32_t bits;
   float out;

   if (exp == 0u) {
      /* 包括 0 与半精度的次正规数：值 = mant × 2^-24 */
      return mant == 0u ? (h & 0x8000u ? -0.0f : 0.0f) : (float)mant * 5.9604644775390625e-08f;
   }
   bits = sign | ((exp - 15u + 127u) << 23) | (mant << 13);
   memcpy(&out, &bits, sizeof out);
   return out;
}

/* ---- 一项的失败记录 ------------------------------------------------------------ */

typedef struct D12V_LUT_STATE {
   D12V_CTX *c;
   const char *step; /* 第一处失败的一步 */
   HRESULT hr;
   char what[240];
} D12V_LUT_STATE;

#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 4, 5)))
#endif
static int
d12v_lut_stop(D12V_LUT_STATE *st, const char *step, HRESULT hr, const char *fmt, ...)
{
   va_list ap;

   st->step = step;
   st->hr = hr;
   va_start(ap, fmt);
   vsnprintf(st->what, sizeof(st->what), fmt, ap);
   va_end(ap);
   return 0;
}

/* 一项在调整之后结束：没有记下的一步说明全部成功，结束时不写行；记下时打一行明细
 * 并按"某一步被拒"判。 */
static void
d12v_lut_finish(D12V_LUT_STATE *st)
{
   if (st->step == NULL)
      return;
   d12v_line(st->c, "step=%s hr=0x%08lx %s", st->step, (unsigned long)st->hr, st->what);
   d12v_reject(st->c, st->step, st->hr);
}

/* ---- 表资源与上传缓冲 ---------------------------------------------------------- */

/* 一张表资源、它的上传字节与参照值。字节按 GetCopyableFootprints 给的行距与片距
 * 排（行距 256 对齐），驱动自己也把表拷进按 256 对齐的临时缓冲。 */
typedef struct D12V_LUT_TABLE {
   ID3D12Resource *res;
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   uint8_t *bytes;
   uint32_t row;   /* 行距 */
   uint32_t rows;  /* 每个子资源的行数（三维表是每条边） */
   uint32_t depth; /* 子资源的片数（三维表是每条边） */
   size_t size;    /* 上传缓冲的字节数 */
} D12V_LUT_TABLE;

/* 一张表一项的字节数：本组只用 R16G16B16A16_FLOAT 与 R8G8B8A8。 */
static uint32_t
d12v_lut_bpp(DXGI_FORMAT fmt)
{
   return fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8u : 4u;
}

/* 按格式把一个表项写进表项的三个通道（alpha 写 1）。 */
static void
d12v_lut_put(uint8_t *p, DXGI_FORMAT fmt, const float v[3])
{
   if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
      uint16_t h[4];
      unsigned c;

      for (c = 0; c < 3u; c++)
         h[c] = d12v_lut_f16_bits(v[c]);
      h[3] = d12v_lut_f16_bits(1.0f);
      memcpy(p, h, sizeof h);
   } else {
      unsigned c;

      for (c = 0; c < 3u; c++) {
         float x = v[c] < 0.0f ? 0.0f : (v[c] > 1.0f ? 1.0f : v[c]);

         p[c] = (uint8_t)floor(x * 255.0f + 0.5f);
      }
      p[3] = 255u;
   }
}

/* 按格式读回一个表项的三个通道（与上传时的舍入同值，供 CPU 参照用）。 */
static void
d12v_lut_get(const uint8_t *p, DXGI_FORMAT fmt, float v[3])
{
   unsigned c;

   if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
      uint16_t h[4];

      memcpy(h, p, sizeof h);
      for (c = 0; c < 3u; c++)
         v[c] = d12v_lut_f16_float(h[c]);
   } else {
      for (c = 0; c < 3u; c++)
         v[c] = (float)p[c] / 255.0f;
   }
}

/* 建一张表资源与它的上传缓冲。dim 是 TEXTURE1D 或 TEXTURE3D。 */
static int
d12v_lut_table_open(D12V_LUT_STATE *st, ID3D12Device *dev, D3D12_RESOURCE_DIMENSION dim, DXGI_FORMAT fmt, UINT w,
                    UINT h, UINT d, D3D12_RESOURCE_FLAGS flags, D12V_LUT_TABLE *t)
{
   D3D12_HEAP_PROPERTIES props;
   UINT rows = 0;
   UINT64 row_bytes = 0;
   UINT64 total = 0;
   HRESULT hr;

   memset(t, 0, sizeof *t);
   memset(&props, 0, sizeof props);
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   memset(&t->desc, 0, sizeof t->desc);
   t->desc.Dimension = dim;
   t->desc.Width = w;
   t->desc.Height = h;
   t->desc.DepthOrArraySize = (UINT16)d;
   t->desc.MipLevels = 1;
   t->desc.Format = fmt;
   t->desc.SampleDesc.Count = 1;
   t->desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   t->desc.Flags = flags;
   hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &t->desc, D3D12_RESOURCE_STATE_COMMON,
                                             NULL, &IID_ID3D12Resource, (void **)&t->res);
   if (FAILED(hr) || t->res == NULL)
      return d12v_lut_stop(st, "create_lut_table", hr, "dimension=%u format=%u size=%ux%ux%u", (unsigned)dim,
                           (unsigned)fmt, w, h, d);
   dev->lpVtbl->GetCopyableFootprints(dev, &t->desc, 0, 1, 0, &t->fp, &rows, &row_bytes, &total);
   t->row = t->fp.Footprint.RowPitch;
   t->rows = rows;
   t->depth = t->fp.Footprint.Depth;
   t->size = (size_t)total;
   if (t->fp.Offset != 0u || t->size == 0u)
      return d12v_lut_stop(st, "lut_table_layout", E_UNEXPECTED, "offset=%llu total=%llu",
                           (unsigned long long)t->fp.Offset, (unsigned long long)total);
   t->bytes = (uint8_t *)calloc(1, t->size);
   if (t->bytes == NULL)
      return d12v_lut_stop(st, "lut_table_layout", E_OUTOFMEMORY, "%zu bytes", t->size);
   return 1;
}

/* 把表的字节上传进资源（经复制队列）。 */
static int
d12v_lut_table_upload(D12V_LUT_STATE *st, ID3D12Device *dev, D12V_QUEUE *cq, D12V_LUT_TABLE *t)
{
   ID3D12Resource *up = NULL;
   void *map = NULL;
   D3D12_TEXTURE_COPY_LOCATION tl, bl;
   HRESULT hr;

   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, t->size, D3D12_RESOURCE_FLAG_NONE, &up);
   if (FAILED(hr) || up == NULL)
      return d12v_lut_stop(st, "lut_upload_buffer", hr, "%zu bytes", t->size);
   hr = up->lpVtbl->Map(up, 0, NULL, &map);
   if (FAILED(hr)) {
      up->lpVtbl->Release(up);
      return d12v_lut_stop(st, "lut_upload_map", hr, "%zu bytes", t->size);
   }
   memcpy(map, t->bytes, t->size);
   up->lpVtbl->Unmap(up, 0, NULL);
   memset(&tl, 0, sizeof tl);
   tl.pResource = t->res;
   tl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   tl.SubresourceIndex = 0;
   memset(&bl, 0, sizeof bl);
   bl.pResource = up;
   bl.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   bl.PlacedFootprint = t->fp;
   hr = d12v_queue_begin(cq);
   if (SUCCEEDED(hr)) {
      cq->gfx->lpVtbl->CopyTextureRegion(cq->gfx, &tl, 0, 0, 0, &bl, NULL);
      hr = d12v_queue_finish(cq);
   }
   up->lpVtbl->Release(up);
   if (FAILED(hr))
      return d12v_lut_stop(st, cq->step != NULL ? cq->step : "lut_upload", hr, "%zu bytes", t->size);
   return 1;
}

static void
d12v_lut_table_close(D12V_LUT_TABLE *t)
{
   if (t->res != NULL)
      t->res->lpVtbl->Release(t->res);
   free(t->bytes);
   memset(t, 0, sizeof *t);
}

/* 两张表与它们的 CPU 参照值。ref1d 按通道排：通道 c 的第 i 项是
 * ref1d[c × 1024 + i]；ref3d 是 N³ 个 RGB。 */
typedef struct D12V_LUT_DATA {
   D12V_LUT_TABLE t1d;
   D12V_LUT_TABLE t3d;
   float *ref1d;
   float *ref3d;
   uint32_t n3d;
   DXGI_FORMAT fmt1d;
   DXGI_FORMAT fmt3d;
} D12V_LUT_DATA;

static void
d12v_lut_data_close(D12V_LUT_DATA *d)
{
   d12v_lut_table_close(&d->t1d);
   d12v_lut_table_close(&d->t3d);
   free(d->ref1d);
   free(d->ref3d);
   memset(d, 0, sizeof *d);
}

/* 建两张表：一维表 1024 项、三维表 17³。两个 fill 参数分别是两项的表值函数：
 * fill1d(i) 是第 i 项的三通道值，fill3d(r, g, b) 是三维表顶点的一组值（r、g、b 是
 * 0～1 的归一化坐标）。建完即上传。 */
typedef void (*D12V_LUT_FILL1D)(uint32_t i, float v[3]);
typedef void (*D12V_LUT_FILL3D)(float r, float g, float b, float v[3]);

static int
d12v_lut_data_open(D12V_LUT_STATE *st, ID3D12Device *dev, D12V_QUEUE *cq, DXGI_FORMAT fmt1d, DXGI_FORMAT fmt3d,
                   D12V_LUT_FILL1D fill1d, D12V_LUT_FILL3D fill3d, D12V_LUT_DATA *d)
{
   const uint32_t bpp1d = d12v_lut_bpp(fmt1d);
   const uint32_t bpp3d = d12v_lut_bpp(fmt3d);
   const uint32_t n = D12V_LUT_1D_N;
   uint32_t i, x, y, z;

   memset(d, 0, sizeof *d);
   d->fmt1d = fmt1d;
   d->fmt3d = fmt3d;
   d->n3d = D12V_LUT_3D_N;
   d->ref1d = (float *)calloc(n * 3u, sizeof(float));
   d->ref3d = (float *)calloc((size_t)d->n3d * d->n3d * d->n3d * 3u, sizeof(float));
   if (d->ref1d == NULL || d->ref3d == NULL)
      return d12v_lut_stop(st, "lut_reference", E_OUTOFMEMORY, "1d=%u 3d=%u", n, d->n3d);
   if (!d12v_lut_table_open(st, dev, D3D12_RESOURCE_DIMENSION_TEXTURE1D, fmt1d, n, 1, 1,
                            (D3D12_RESOURCE_FLAGS)D12V_LUT_RES_FLAG_1D, &d->t1d) ||
       !d12v_lut_table_open(st, dev, D3D12_RESOURCE_DIMENSION_TEXTURE3D, fmt3d, d->n3d, d->n3d, d->n3d,
                            (D3D12_RESOURCE_FLAGS)D12V_LUT_RES_FLAG_3D, &d->t3d))
      return 0;

   for (i = 0; i < n; i++) {
      float v[3];
      unsigned ch;

      fill1d(i, v);
      d12v_lut_put(d->t1d.bytes + (size_t)i * bpp1d, fmt1d, v);
      d12v_lut_get(d->t1d.bytes + (size_t)i * bpp1d, fmt1d, v);
      for (ch = 0; ch < 3u; ch++)
         d->ref1d[(size_t)ch * n + i] = v[ch];
   }
   for (z = 0; z < d->n3d; z++)
      for (y = 0; y < d->n3d; y++)
         for (x = 0; x < d->n3d; x++) {
            const size_t at = (size_t)z * d->t3d.row * d->t3d.rows + (size_t)y * d->t3d.row +
                              (size_t)x * bpp3d;
            const float r = (float)x / (float)(d->n3d - 1u);
            const float g = (float)y / (float)(d->n3d - 1u);
            const float b = (float)z / (float)(d->n3d - 1u);
            float v[3];
            size_t ref;

            fill3d(r, g, b, v);
            d12v_lut_put(d->t3d.bytes + at, fmt3d, v);
            ref = (((size_t)z * d->n3d + y) * d->n3d + x) * 3u;
            d12v_lut_get(d->t3d.bytes + at, fmt3d, &d->ref3d[ref]);
         }
   if (!d12v_lut_table_upload(st, dev, cq, &d->t1d) || !d12v_lut_table_upload(st, dev, cq, &d->t3d))
      return 0;
   d12v_line(st->c, "table 1d format=%u entries=%u row=%u bytes=%zu", (unsigned)fmt1d, n, d->t1d.row, d->t1d.size);
   d12v_line(st->c, "table 3d format=%u n=%u row=%u slice=%u bytes=%zu", (unsigned)fmt3d, d->n3d, d->t3d.row,
             d->t3d.row * d->t3d.rows, d->t3d.size);
   return 1;
}

/* 本组两张表的表值函数：RGB 一项的一维表是 (i/1023)^2.2，三维表是
 * (r², g·b, (r+g+b)/3)；YUV 一项两张表都是单位映射。 */
static void
d12v_lut_fill_gamma1d(uint32_t i, float v[3])
{
   const float t = powf((float)i / (float)(D12V_LUT_1D_N - 1u), 2.2f);

   v[0] = t;
   v[1] = t;
   v[2] = t;
}

static void
d12v_lut_fill_gamma3d(float r, float g, float b, float v[3])
{
   v[0] = r * r;
   v[1] = g * b;
   v[2] = (r + g + b) / 3.0f;
}

static void
d12v_lut_fill_identity1d(uint32_t i, float v[3])
{
   const float t = (float)i / (float)(D12V_LUT_1D_N - 1u);

   v[0] = t;
   v[1] = t;
   v[2] = t;
}

static void
d12v_lut_fill_identity3d(float r, float g, float b, float v[3])
{
   v[0] = r;
   v[1] = g;
   v[2] = b;
}

/* ---- 能力查询 ---------------------------------------------------------------- */

/* 一组能力查询的输入：CUSTOM 的输入流、输出的格式与颜色空间、两张表的格式与三维
 * 表的输出空间。 */
typedef struct D12V_LUT_CAPS_IN {
   const char *name;
   DXGI_FORMAT in_fmt;
   UINT w, h;
   DXGI_FORMAT out_fmt;
   DXGI_COLOR_SPACE_TYPE out_cs;
   DXGI_FORMAT fmt1d, fmt3d;
   DXGI_COLOR_SPACE_TYPE cs3d;
} D12V_LUT_CAPS_IN;

/* 类 53 查一次。首次的字段按 [LUT] 第 719 行：输入颜色空间取 CUSTOM，三个查找表
 * 入参给这一组要用的格式。 */
static HRESULT
d12v_lut_query(D12V_CTX *c, const D12V_LUT_CAPS_IN *in, D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 *sup)
{
   char ib[16], ob[16];
   HRESULT hr;

   memset(sup, 0, sizeof *sup);
   sup->NodeIndex = 0;
   sup->InputSample.Width = in->w;
   sup->InputSample.Height = in->h;
   sup->InputSample.Format.Format = in->in_fmt;
   sup->InputSample.Format.ColorSpace = D12V_LUT_CS_CUSTOM;
   sup->InputFieldType = D3D12_VIDEO_FIELD_TYPE_NONE;
   sup->InputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   sup->InputFrameRate.Numerator = 30;
   sup->InputFrameRate.Denominator = 1;
   sup->OutputFormat.Format = in->out_fmt;
   sup->OutputFormat.ColorSpace = in->out_cs;
   sup->OutputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   sup->OutputFrameRate.Numerator = 30;
   sup->OutputFrameRate.Denominator = 1;
   sup->SupportLUT.Format1DLUT = in->fmt1d;
   sup->SupportLUT.Format3DLUT = in->fmt3d;
   sup->SupportLUT.ColorSpace3DLUTOutput = in->cs3d;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_PROCESS_SUPPORT1, sup, (UINT)sizeof *sup);
   d12v_line(c, "PROCESS_SUPPORT1 %s %s/CUSTOM %ux%u -> %s/%u tables=%u/%u cs3d=%u hr=0x%08lx support=0x%x "
                "lut=0x%x/%u/0x%x/0x%x",
             in->name, d12v_format_text(in->in_fmt, ib, sizeof(ib)), in->w, in->h,
             d12v_format_text(in->out_fmt, ob, sizeof(ob)), (unsigned)in->out_cs, (unsigned)in->fmt1d,
             (unsigned)in->fmt3d, (unsigned)in->cs3d, (unsigned long)hr, (unsigned)sup->SupportFlags,
             (unsigned)sup->SupportLUT.Flags, sup->SupportLUT.Native1DLUTSize,
             (unsigned)sup->SupportLUT.Interpolation3DLUTFlags, (unsigned)sup->SupportLUT.Dimension3DLUTFlags);
   return hr;
}

/* 这一组是否报出查找表（支持位与查找表的 SUPPORTED 位都要有）。 */
static int
d12v_lut_reported(const D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 *sup)
{
   return (sup->SupportFlags & D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED) != 0 &&
          ((uint32_t)sup->SupportLUT.Flags & D3D12_VIDEO_PROCESS_LUT_SUPPORT_FLAG_SUPPORTED) != 0;
}

/* 这一组的能力读数是否为本驱动的取值：0x7/1024/0x3/0xF。 */
static int
d12v_lut_values_ok(const D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 *sup)
{
   return (uint32_t)sup->SupportLUT.Flags == 0x7u && sup->SupportLUT.Native1DLUTSize == 1024u &&
          (uint32_t)sup->SupportLUT.Interpolation3DLUTFlags == 0x3u &&
          (uint32_t)sup->SupportLUT.Dimension3DLUTFlags == 0xFu;
}

/* 运行一项之前的能力闸门：报出时用 sup 里的缩放范围继续，没报出时记下结论并回 0
 * （本驱动 FAIL、别家显卡 SKIP reason=lut_not_reported）。 */
static int
d12v_lut_gate(D12V_CTX *c, const D12V_LUT_CAPS_IN *in, D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 *sup)
{
   HRESULT hr = d12v_lut_query(c, in, sup);

   if (!d12v_lut_reported(sup)) {
      if (c->own)
         d12v_fail(c, "PROCESS_SUPPORT1 %s support=0x%x lut=0x%x hr=0x%08lx want SUPPORTED and LUT bit 0x1", in->name,
                   (unsigned)sup->SupportFlags, (unsigned)sup->SupportLUT.Flags, (unsigned long)hr);
      else
         d12v_skip(c, "reason=lut_not_reported PROCESS_SUPPORT1 %s support=0x%x lut=0x%x", in->name,
                   (unsigned)sup->SupportFlags, (unsigned)sup->SupportLUT.Flags);
      return 0;
   }
   return 1;
}

/* ---- 队列、处理器与纹理 -------------------------------------------------------- */

typedef struct D12V_LUT_ENV {
   D12V_CTX *c;
   D12V_QUEUE pq; /* 视频处理 */
   D12V_QUEUE cq; /* 上传与读回 */
} D12V_LUT_ENV;

static int
d12v_lut_env_open(D12V_CTX *c, D12V_LUT_ENV *e)
{
   memset(e, 0, sizeof *e);
   e->c = c;
   if (!c->area.VideoProcessSupport) {
      d12v_line(c, "skipped area_process=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "process_area", c->area_hr);
      return 0;
   }
   if (FAILED(d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_PROCESS, &e->pq))) {
      d12v_line(c, "video_process queue step=%s hr=0x%08lx", e->pq.step != NULL ? e->pq.step : "?",
                (unsigned long)e->pq.hr);
      d12v_reject(c, e->pq.step != NULL ? e->pq.step : "video_process_queue", e->pq.hr);
      d12v_queue_close(&e->pq);
      return 0;
   }
   if (FAILED(d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &e->cq))) {
      d12v_line(c, "copy queue step=%s hr=0x%08lx", e->cq.step != NULL ? e->cq.step : "?",
                (unsigned long)e->cq.hr);
      d12v_reject(c, e->cq.step != NULL ? e->cq.step : "copy_queue", e->cq.hr);
      d12v_queue_close(&e->pq);
      return 0;
   }
   return 1;
}

static void
d12v_lut_env_close(D12V_LUT_ENV *e)
{
   d12v_queue_close(&e->pq);
   d12v_queue_close(&e->cq);
}

/* 一项要用的配置。 */
typedef struct D12V_LUT_CFG {
   DXGI_FORMAT in_fmt;
   DXGI_FORMAT out_fmt;
   UINT w, h;
   UINT ow, oh;
   DXGI_COLOR_SPACE_TYPE upsampled; /* UpsampledChromaInput */
   DXGI_FORMAT fmt1d, fmt3d;
   DXGI_COLOR_SPACE_TYPE cs3d;
   uint32_t interp;    /* 0 三线性、1 四面体 */
   uint32_t dimension; /* 三维表的维度码，0 是 17³ */
} D12V_LUT_CFG;

/* 一项的对象：设备接口、命令列表接口、输入输出纹理与处理器。 */
typedef struct D12V_LUT_RIG {
   ID3D12VideoDevice5 *dev5;
   ID3D12VideoProcessCommandList5 *l5;
   ID3D12VideoProcessor2 *vp;
   D12V_TEX in;
   D12V_TEX out;
   D12V_LAYOUT olay;
} D12V_LUT_RIG;

/* 建两项接口、两张纹理（输入按 fill 上传，输出按紧凑布局读回）与一条命令列表接口。 */
static int
d12v_lut_rig_open(D12V_LUT_STATE *st, D12V_LUT_ENV *e, const D12V_LUT_CFG *cfg, const uint8_t *pattern, size_t bytes,
                  D12V_LUT_RIG *r)
{
   D12V_CTX *c = e->c;
   HRESULT hr;

   memset(r, 0, sizeof *r);
   hr = c->vdev->lpVtbl->QueryInterface(c->vdev, &IID_ID3D12VideoDevice5, (void **)&r->dev5);
   if (FAILED(hr) || r->dev5 == NULL)
      return d12v_lut_stop(st, "video_device5", hr, "QueryInterface");
   hr = e->pq.proc->lpVtbl->QueryInterface(e->pq.proc, &IID_ID3D12VideoProcessCommandList5, (void **)&r->l5);
   if (FAILED(hr) || r->l5 == NULL)
      return d12v_lut_stop(st, "process_list5", hr, "QueryInterface");
   hr = d12v_tex_create(c->dev, cfg->in_fmt, cfg->w, cfg->h, 1, D3D12_RESOURCE_FLAG_NONE, &r->in);
   if (FAILED(hr))
      return d12v_lut_stop(st, "create_input_texture", hr, "%ux%u format=%u", cfg->w, cfg->h, (unsigned)cfg->in_fmt);
   {
      D12V_LAYOUT lay;

      d12v_tex_layout(c->dev, &r->in, 0, &lay);
      if (lay.packed_bytes != (UINT64)bytes)
         return d12v_lut_stop(st, "input_layout", E_UNEXPECTED, "%ux%u format=%u packs to %llu bytes, the pattern has "
                                                               "%zu",
                              cfg->w, cfg->h, (unsigned)cfg->in_fmt, (unsigned long long)lay.packed_bytes, bytes);
   }
   hr = d12v_tex_upload(c->dev, &e->cq, &r->in, 0, pattern);
   if (FAILED(hr))
      return d12v_lut_stop(st, e->cq.step != NULL ? e->cq.step : "input_upload", hr, "%ux%u format=%u", cfg->w,
                           cfg->h, (unsigned)cfg->in_fmt);
   hr = d12v_tex_create(c->dev, cfg->out_fmt, cfg->ow, cfg->oh, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, &r->out);
   if (FAILED(hr))
      return d12v_lut_stop(st, "create_output_texture", hr, "%ux%u format=%u", cfg->ow, cfg->oh,
                           (unsigned)cfg->out_fmt);
   d12v_tex_layout(c->dev, &r->out, 0, &r->olay);
   return 1;
}

/* 建处理器：输入描述是 _0106 版（表尾多出 ConfigurationLUT），输出描述的格式与
 * 颜色空间按这一项给。源与目标尺寸范围取能力回答的缩放范围，下限不超过这一项实际
 * 用的尺寸（照 -vproc）。 */
static int
d12v_lut_create_processor(D12V_LUT_STATE *st, D12V_LUT_ENV *e, const D12V_LUT_CFG *cfg,
                          const D3D12_VIDEO_SCALE_SUPPORT *scale, D12V_LUT_RIG *r)
{
   D12V_CTX *c = e->c;
   const D3D12_VIDEO_SIZE_RANGE *range = &scale->OutputSizeRange;
   const DXGI_RATIONAL rate = { 30u, 1u };
   D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC1 idesc;
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC odesc;
   D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION lut;
   HRESULT hr;

   memset(&lut, 0, sizeof lut);
   lut.ConfigFlags = D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAG_ENABLE;
   lut.UpsampledChromaInput = cfg->upsampled;
   lut.Format1DLUT = cfg->fmt1d;
   lut.Format3DLUT = cfg->fmt3d;
   lut.ColorSpace3DLUTOutput = cfg->cs3d;
   lut.Interpolation3DLUT = (D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE)cfg->interp;
   lut.Dimension3DLUT = (D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION)cfg->dimension;

   memset(&idesc, 0, sizeof idesc);
   idesc.Format = cfg->in_fmt;
   idesc.ColorSpace = D12V_LUT_CS_CUSTOM;
   idesc.SourceAspectRatio.Numerator = 1u;
   idesc.SourceAspectRatio.Denominator = 1u;
   idesc.DestinationAspectRatio = idesc.SourceAspectRatio;
   idesc.FrameRate = rate;
   idesc.SourceSizeRange = *range;
   idesc.SourceSizeRange.MinWidth = cfg->w < range->MinWidth ? cfg->w : range->MinWidth;
   idesc.SourceSizeRange.MinHeight = cfg->h < range->MinHeight ? cfg->h : range->MinHeight;
   idesc.DestinationSizeRange = *range;
   idesc.DestinationSizeRange.MinWidth = cfg->ow < range->MinWidth ? cfg->ow : range->MinWidth;
   idesc.DestinationSizeRange.MinHeight = cfg->oh < range->MinHeight ? cfg->oh : range->MinHeight;
   idesc.EnableOrientation = FALSE;
   idesc.FilterFlags = D3D12_VIDEO_PROCESS_FILTER_FLAG_NONE;
   idesc.StereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   idesc.FieldType = D3D12_VIDEO_FIELD_TYPE_NONE;
   idesc.DeinterlaceMode = D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_NONE;
   idesc.EnableAlphaBlending = FALSE;
   idesc.LumaKey.Enable = FALSE;
   idesc.NumPastFrames = 0u;
   idesc.NumFutureFrames = 0u;
   idesc.EnableAutoProcessing = FALSE;
   idesc.ConfigurationLUT = lut;

   memset(&odesc, 0, sizeof odesc);
   odesc.Format = cfg->out_fmt;
   odesc.ColorSpace = D12V_LUT_CS_RGB;
   odesc.AlphaFillMode = D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_OPAQUE;
   odesc.AlphaFillModeSourceStreamIndex = 0u;
   odesc.BackgroundColor[0] = 0.0f;
   odesc.BackgroundColor[1] = 0.0f;
   odesc.BackgroundColor[2] = 0.0f;
   odesc.BackgroundColor[3] = 1.0f;
   odesc.FrameRate = rate;
   odesc.EnableStereo = FALSE;

   if (r->vp != NULL) {
      r->vp->lpVtbl->Release(r->vp);
      r->vp = NULL;
   }
   hr = r->dev5->lpVtbl->CreateVideoProcessor2(r->dev5, 0u, &odesc, 1u, &idesc, NULL, &IID_ID3D12VideoProcessor2,
                                               (void **)&r->vp);
   if (FAILED(hr) || r->vp == NULL)
      return d12v_lut_stop(st, "create_video_processor2", hr, "in=%u out=%u interp=%u tables=%u/%u cs3d=%u",
                           (unsigned)cfg->in_fmt, (unsigned)cfg->out_fmt, cfg->interp, (unsigned)cfg->fmt1d,
                           (unsigned)cfg->fmt3d, (unsigned)cfg->cs3d);
   d12v_line(c, "processor in=%u/CUSTOM out=%u/%u interp=%u tables=%u/%u cs3d=%u upsampled=%u dimension=%u",
             (unsigned)cfg->in_fmt, (unsigned)cfg->out_fmt, (unsigned)D12V_LUT_CS_RGB, cfg->interp,
             (unsigned)cfg->fmt1d, (unsigned)cfg->fmt3d, (unsigned)cfg->cs3d, (unsigned)cfg->upsampled,
             cfg->dimension);
   return 1;
}

/* 录一帧 ProcessFrames2：输出与输入、两张表转进视频处理的状态，处理之后转回
 * COMMON。查找表参数每帧给：配置与建处理器时逐字段相同、CSC 取单位阵、两张表与
 * 三维表的输出空间按配置。 */
static int
d12v_lut_process(D12V_LUT_STATE *st, D12V_LUT_ENV *e, D12V_LUT_RIG *r, const D12V_LUT_CFG *cfg,
                 const D12V_LUT_DATA *d)
{
   D12V_QUEUE *q = &e->pq;
   D3D12_RESOURCE_BARRIER bar[4];
   D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS2 in;
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS out;
   unsigned nb = 0, i;
   HRESULT hr;

   memset(bar, 0, sizeof bar);
   bar[nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[nb].Transition.pResource = r->out.res;
   bar[nb].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar[nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[nb].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_PROCESS_WRITE;
   nb++;
   bar[nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[nb].Transition.pResource = r->in.res;
   bar[nb].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar[nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[nb].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ;
   nb++;
   bar[nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[nb].Transition.pResource = d->t1d.res;
   bar[nb].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar[nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[nb].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ;
   nb++;
   bar[nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[nb].Transition.pResource = d->t3d.res;
   bar[nb].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar[nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[nb].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ;
   nb++;

   memset(&in, 0, sizeof in);
   in.InputStream[0].pTexture2D = r->in.res;
   in.InputStream[0].Subresource = 0u;
   in.Transform.SourceRectangle.left = 0;
   in.Transform.SourceRectangle.top = 0;
   in.Transform.SourceRectangle.right = (LONG)cfg->w;
   in.Transform.SourceRectangle.bottom = (LONG)cfg->h;
   in.Transform.DestinationRectangle = in.Transform.SourceRectangle;
   in.Transform.Orientation = D3D12_VIDEO_PROCESS_ORIENTATION_DEFAULT;
   in.Flags = D3D12_VIDEO_PROCESS_INPUT_STREAM_FLAG_NONE;
   in.RateInfo.OutputIndex = 0u;
   in.RateInfo.InputFrameOrField = 0u;
   in.AlphaBlending.Enable = FALSE;
   in.AlphaBlending.Alpha = 1.0f;
   in.FieldType = D3D12_VIDEO_FIELD_TYPE_NONE;
   in.LUTMode.Configuration.ConfigFlags = D3D12_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_FLAG_ENABLE;
   in.LUTMode.Configuration.UpsampledChromaInput = cfg->upsampled;
   in.LUTMode.Configuration.Format1DLUT = cfg->fmt1d;
   in.LUTMode.Configuration.Format3DLUT = cfg->fmt3d;
   in.LUTMode.Configuration.ColorSpace3DLUTOutput = cfg->cs3d;
   in.LUTMode.Configuration.Interpolation3DLUT = (D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE)cfg->interp;
   in.LUTMode.Configuration.Dimension3DLUT = (D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION)cfg->dimension;
   in.LUTMode.UpdateFlags = (D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAGS)(D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_CSC |
                                                                  D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_1DLUT |
                                                                  D3D12_VIDEO_PROCESS_LUT_UPDATE_FLAG_3DLUT);
   in.LUTMode.pCSCMatrix[0][0] = 1.0f;
   in.LUTMode.pCSCMatrix[1][1] = 1.0f;
   in.LUTMode.pCSCMatrix[2][2] = 1.0f;
   in.LUTMode.p1DLUTtransform = d->t1d.res;
   in.LUTMode.Subresource1DLUT = 0u;
   in.LUTMode.p1DLUTInputSpacing = NULL;
   in.LUTMode.Subresource1DLUTInputSpacing = 0u;
   in.LUTMode.p3DLUTTransform = d->t3d.res;

   memset(&out, 0, sizeof out);
   out.OutputStream[0].pTexture2D = r->out.res;
   out.OutputStream[0].Subresource = 0u;
   out.TargetRectangle.left = 0;
   out.TargetRectangle.top = 0;
   out.TargetRectangle.right = (LONG)cfg->ow;
   out.TargetRectangle.bottom = (LONG)cfg->oh;

   hr = d12v_queue_begin(q);
   if (FAILED(hr))
      return d12v_lut_stop(st, q->step != NULL ? q->step : "reset_allocator", hr, "video process list");
   q->proc->lpVtbl->ResourceBarrier(q->proc, nb, bar);
   r->l5->lpVtbl->ProcessFrames2(r->l5, r->vp, &out, 1u, &in);
   for (i = 0; i < nb; i++) {
      const D3D12_RESOURCE_STATES before = bar[i].Transition.StateBefore;

      bar[i].Transition.StateBefore = bar[i].Transition.StateAfter;
      bar[i].Transition.StateAfter = before;
   }
   q->proc->lpVtbl->ResourceBarrier(q->proc, nb, bar);
   hr = d12v_queue_finish(q);
   if (FAILED(hr))
      return d12v_lut_stop(st, q->step != NULL ? q->step : "process_frames2", hr, "ProcessFrames2 interp=%u",
                           cfg->interp);
   return 1;
}

static void
d12v_lut_rig_close(D12V_LUT_RIG *r)
{
   if (r->vp != NULL)
      r->vp->lpVtbl->Release(r->vp);
   if (r->l5 != NULL)
      r->l5->lpVtbl->Release(r->l5);
   if (r->dev5 != NULL)
      r->dev5->lpVtbl->Release(r->dev5);
   d12v_tex_release(&r->in);
   d12v_tex_release(&r->out);
   memset(r, 0, sizeof *r);
}

/* ---- CPU 参照：与 d3d12_video_lut_rules.h 同式 -------------------------------- */

static float
d12v_lut_clamp01(float v)
{
   return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* 一维表的均匀间隔：第 i 项对应 i/(n-1)，相邻两项线性插值，结果钳到 [0, 1]。 */
static float
d12v_lut_ref_1d(float x, const float *table, uint32_t n)
{
   float p, f;
   uint32_t i;

   if (table == NULL || n == 0u)
      return 0.0f;
   if (n == 1u)
      return d12v_lut_clamp01(table[0]);
   p = d12v_lut_clamp01(x) * (float)(n - 1u);
   i = (uint32_t)p;
   if (i > n - 2u)
      i = n - 2u;
   f = p - (float)i;
   return d12v_lut_clamp01(table[i] * (1.0f - f) + table[i + 1u] * f);
}

/* 三维表的一个顶点：R 走宽、G 走高、B 走深。 */
static const float *
d12v_lut_ref_cube_at(uint32_t n, const float *cube, uint32_t x, uint32_t y, uint32_t z)
{
   return &cube[(((size_t)z * n + y) * n + x) * 3u];
}

/* 坐标的落点与小数部分（与驱动同式）。 */
static void
d12v_lut_ref_cell(uint32_t n, const float rgb[3], uint32_t idx[3], float frac[3])
{
   uint32_t k;

   for (k = 0; k < 3u; k++) {
      const float p = d12v_lut_clamp01(rgb[k]) * (float)(n - 1u);

      idx[k] = (uint32_t)p;
      if (idx[k] > n - 2u)
         idx[k] = n - 2u;
      frac[k] = p - (float)idx[k];
   }
}

/* 三线性：周围的 8 个顶点按三方向的小数部分加权。 */
static void
d12v_lut_ref_trilinear(uint32_t n, const float *cube, const float rgb[3], float out[3])
{
   uint32_t idx[3];
   float frac[3];
   float acc[3] = { 0.0f, 0.0f, 0.0f };
   uint32_t dx, dy, dz, c;

   d12v_lut_ref_cell(n, rgb, idx, frac);
   for (dz = 0; dz < 2u; dz++)
      for (dy = 0; dy < 2u; dy++)
         for (dx = 0; dx < 2u; dx++) {
            const float *v = d12v_lut_ref_cube_at(n, cube, idx[0] + dx, idx[1] + dy, idx[2] + dz);
            const float w = (dx ? frac[0] : 1.0f - frac[0]) * (dy ? frac[1] : 1.0f - frac[1]) *
                            (dz ? frac[2] : 1.0f - frac[2]);

            for (c = 0; c < 3u; c++)
               acc[c] += w * v[c];
         }
   for (c = 0; c < 3u; c++)
      out[c] = acc[c];
}

/* 四面体：按三个小数部分的大小次序选六个四面体之一，取其中的 4 个顶点加权。 */
static void
d12v_lut_ref_tetrahedral(uint32_t n, const float *cube, const float rgb[3], float out[3])
{
   uint32_t idx[3];
   float frac[3];
   const float *c000, *c111, *a = NULL, *b = NULL;
   float w0 = 0.0f, w1 = 0.0f, w2 = 0.0f, w3 = 0.0f;
   uint32_t c;

   d12v_lut_ref_cell(n, rgb, idx, frac);
   c000 = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1], idx[2]);
   c111 = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1] + 1u, idx[2] + 1u);
   if (frac[0] >= frac[1] && frac[1] >= frac[2]) {
      a = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1], idx[2]);
      b = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1] + 1u, idx[2]);
      w0 = 1.0f - frac[0];
      w1 = frac[0] - frac[1];
      w2 = frac[1] - frac[2];
      w3 = frac[2];
   } else if (frac[0] >= frac[2] && frac[2] >= frac[1]) {
      a = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1], idx[2]);
      b = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1], idx[2] + 1u);
      w0 = 1.0f - frac[0];
      w1 = frac[0] - frac[2];
      w2 = frac[2] - frac[1];
      w3 = frac[1];
   } else if (frac[2] >= frac[0] && frac[0] >= frac[1]) {
      a = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1], idx[2] + 1u);
      b = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1], idx[2] + 1u);
      w0 = 1.0f - frac[2];
      w1 = frac[2] - frac[0];
      w2 = frac[0] - frac[1];
      w3 = frac[1];
   } else if (frac[1] >= frac[0] && frac[0] >= frac[2]) {
      a = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1] + 1u, idx[2]);
      b = d12v_lut_ref_cube_at(n, cube, idx[0] + 1u, idx[1] + 1u, idx[2]);
      w0 = 1.0f - frac[1];
      w1 = frac[1] - frac[0];
      w2 = frac[0] - frac[2];
      w3 = frac[2];
   } else if (frac[1] >= frac[2] && frac[2] >= frac[0]) {
      a = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1] + 1u, idx[2]);
      b = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1] + 1u, idx[2] + 1u);
      w0 = 1.0f - frac[1];
      w1 = frac[1] - frac[2];
      w2 = frac[2] - frac[0];
      w3 = frac[0];
   } else {
      a = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1], idx[2] + 1u);
      b = d12v_lut_ref_cube_at(n, cube, idx[0], idx[1] + 1u, idx[2] + 1u);
      w0 = 1.0f - frac[2];
      w1 = frac[2] - frac[1];
      w2 = frac[1] - frac[0];
      w3 = frac[0];
   }
   for (c = 0; c < 3u; c++)
      out[c] = w0 * c000[c] + w1 * a[c] + w2 * b[c] + w3 * c111[c];
}

/* ---- 一项的不符与判定 ---------------------------------------------------------- */

typedef struct D12V_LUT_DIFF {
   uint32_t beyond;     /* 超差的像素数 */
   uint32_t pixels;     /* 比过的像素数 */
   uint32_t maxdiff[3]; /* 三个通道的最大差 */
   char first[200];     /* 第一处超差 */
} D12V_LUT_DIFF;

/* 比一个像素：want 是 CPU 参照的三个 8 位值，got 是读回的值。 */
static void
d12v_lut_diff_pixel(D12V_LUT_DIFF *df, uint32_t x, uint32_t y, const uint32_t got[3], const uint32_t want[3],
                    uint32_t tol)
{
   uint32_t c, bad = 0;

   for (c = 0; c < 3u; c++) {
      const uint32_t diff = got[c] > want[c] ? got[c] - want[c] : want[c] - got[c];

      if (diff > df->maxdiff[c])
         df->maxdiff[c] = diff;
      if (diff > tol)
         bad = 1;
   }
   df->pixels++;
   if (!bad)
      return;
   df->beyond++;
   if (df->first[0] == '\0')
      snprintf(df->first, sizeof(df->first), "px=%u,%u got=%u,%u,%u want=%u,%u,%u", x, y, got[0], got[1], got[2],
               want[0], want[1], want[2]);
}

/* 读回输出（紧凑布局）。 */
static uint8_t *
d12v_lut_read(D12V_LUT_STATE *st, D12V_LUT_ENV *e, D12V_LUT_RIG *r)
{
   uint8_t *buf = (uint8_t *)malloc((size_t)r->olay.packed_bytes);
   HRESULT hr;

   if (buf == NULL) {
      (void)d12v_lut_stop(st, "readback", E_OUTOFMEMORY, "%llu bytes", (unsigned long long)r->olay.packed_bytes);
      return NULL;
   }
   hr = d12v_tex_readback(e->c->dev, &e->cq, &r->out, 0, buf);
   if (FAILED(hr)) {
      (void)d12v_lut_stop(st, e->cq.step != NULL ? e->cq.step : "readback", hr, "output");
      free(buf);
      return NULL;
   }
   return buf;
}

/* ---- 输入图样 ------------------------------------------------------------------ */

/* RGB 一项的输入：64×64 R8G8B8A8，每像素 (4x, 4y, 128)。慢速渐变，离屏。 */
static uint8_t *
d12v_lut_rgb_pattern(size_t *bytes)
{
   const size_t row = D12V_LUT_SIZE * 4u;
   uint8_t *buf = (uint8_t *)calloc(D12V_LUT_SIZE, row);
   uint32_t x, y;

   if (buf == NULL)
      return NULL;
   for (y = 0; y < D12V_LUT_SIZE; y++)
      for (x = 0; x < D12V_LUT_SIZE; x++) {
         uint8_t *p = buf + (size_t)y * row + (size_t)x * 4u;

         p[0] = (uint8_t)(x * 4u);
         p[1] = (uint8_t)(y * 4u);
         p[2] = 128u;
         p[3] = 255u;
      }
   *bytes = (size_t)D12V_LUT_SIZE * row;
   return buf;
}

/* YUV 一项的输入：64×64 NV12 常值 Y 128、U 64、V 192，两平面按紧凑排列。 */
static uint8_t *
d12v_lut_yuv_pattern(size_t *bytes)
{
   const size_t row = D12V_LUT_SIZE;
   const size_t total = row * D12V_LUT_SIZE + row * (D12V_LUT_SIZE / 2u);
   uint8_t *buf = (uint8_t *)calloc(1, total);
   uint32_t x, y;

   if (buf == NULL)
      return NULL;
   memset(buf, 128, row * D12V_LUT_SIZE);
   for (y = 0; y < D12V_LUT_SIZE / 2u; y++)
      for (x = 0; x < D12V_LUT_SIZE / 2u; x++) {
         uint8_t *p = buf + row * D12V_LUT_SIZE + (size_t)y * row + (size_t)x * 2u;

         p[0] = 64u;
         p[1] = 192u;
      }
   *bytes = total;
   return buf;
}

/* ---- 四项 ---------------------------------------------------------------------- */

static void
d12v_lut_runtime(D12V_CTX *c)
{
   ID3D12VideoDevice5 *dev5 = NULL;
   ID3D12VideoProcessCommandList5 *l5 = NULL;
   D12V_QUEUE q;
   HRESULT hrd, hrl;
   const wchar_t *core = g_loader_core[0] != L'\0' ? g_loader_core : L"not-loaded";

   g_vlut_rt = 0;
   g_vlut_why = "runtime_no_lut";
   /* （a）程序要求应用本地的运行时，实际装载的却是系统目录的那一份或没有装载：
    * 这是生成驱动包或复制文件的错误，不记成运行时不支持。 */
   if (d12p_wants_local_core() && (g_loader_core[0] == L'\0' || d12p_loader_core_is_system())) {
      g_vlut_why = "agility_core_not_loaded";
      if (c->own)
         d12v_fail(c, "reason=agility_core_not_loaded core=%ls sdk=%s", core, D12P_SDK_EXPORT_TEXT);
      else
         d12v_skip(c, "reason=agility_core_not_loaded core=%ls sdk=%s", core, D12P_SDK_EXPORT_TEXT);
      return;
   }
   if (!c->area.VideoProcessSupport) {
      d12v_line(c, "skipped area_process=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "process_area", c->area_hr);
      return;
   }
   hrd = c->vdev->lpVtbl->QueryInterface(c->vdev, &IID_ID3D12VideoDevice5, (void **)&dev5);
   if (FAILED(hrd))
      dev5 = NULL;
   memset(&q, 0, sizeof q);
   hrl = E_FAIL;
   if (FAILED(d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_PROCESS, &q))) {
      d12v_line(c, "video_process queue step=%s hr=0x%08lx", q.step != NULL ? q.step : "?",
                (unsigned long)q.hr);
      d12v_reject(c, q.step != NULL ? q.step : "video_process_queue", q.hr);
   } else {
      hrl = q.proc->lpVtbl->QueryInterface(q.proc, &IID_ID3D12VideoProcessCommandList5, (void **)&l5);
      if (FAILED(hrl))
         l5 = NULL;
   }
   d12v_line(c, "ID3D12VideoDevice5 hr=0x%08lx ID3D12VideoProcessCommandList5 hr=0x%08lx core=%ls sdk=%s",
             (unsigned long)hrd, (unsigned long)hrl, core, D12P_SDK_EXPORT_TEXT);
   g_vlut_rt = dev5 != NULL && l5 != NULL;
   /* （b）装上了要求的运行时（或程序本来就用系统运行时），两个接口取不到。 */
   if (!g_vlut_rt)
      d12v_skip(c, "reason=runtime_no_lut video_device5=0x%08lx process_list5=0x%08lx core=%ls sdk=%s",
                (unsigned long)hrd, (unsigned long)hrl, core, D12P_SDK_EXPORT_TEXT);
   if (l5 != NULL)
      l5->lpVtbl->Release(l5);
   if (dev5 != NULL)
      dev5->lpVtbl->Release(dev5);
   d12v_queue_close(&q);
}

/* 其余三项在运行时没有两个接口时不运行。 */
static int
d12v_lut_runtime_ready(D12V_CTX *c)
{
   if (g_vlut_rt)
      return 1;
   d12v_line(c, "not run: vlut_runtime did not get ID3D12VideoDevice5 and ID3D12VideoProcessCommandList5");
   d12v_skip(c, "reason=%s", g_vlut_why);
   return 0;
}

/* vlut_caps：类 53 对两组 CUSTOM 输入的回答。 */
static void
d12v_lut_caps(D12V_CTX *c)
{
   static const D12V_LUT_CAPS_IN rows[2] = {
      { "r10g10b10a2-srgb", DXGI_FORMAT_R10G10B10A2_UNORM, 1920u, 1080u, DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM,
        DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 },
      { "p010-hdr10", DXGI_FORMAT_P010, 1920u, 1080u, DXGI_FORMAT_R10G10B10A2_UNORM,
        DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 },
   };
   unsigned i;

   if (!d12v_lut_runtime_ready(c))
      return;
   for (i = 0; i < 2u; i++) {
      D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 sup;
      const HRESULT hr = d12v_lut_query(c, &rows[i], &sup);

      if (!d12v_lut_reported(&sup)) {
         if (c->own)
            d12v_fail(c, "PROCESS_SUPPORT1 %s support=0x%x lut=0x%x hr=0x%08lx want SUPPORTED and LUT bit 0x1",
                      rows[i].name, (unsigned)sup.SupportFlags, (unsigned)sup.SupportLUT.Flags, (unsigned long)hr);
         else
            d12v_skip(c, "reason=lut_not_reported PROCESS_SUPPORT1 %s support=0x%x lut=0x%x", rows[i].name,
                      (unsigned)sup.SupportFlags, (unsigned)sup.SupportLUT.Flags);
         return;
      }
      d12v_own(c, d12v_lut_values_ok(&sup),
               "PROCESS_SUPPORT1 %s lut=0x%x/%u/0x%x/0x%x want=0x7/1024/0x3/0xF", rows[i].name,
               (unsigned)sup.SupportLUT.Flags, sup.SupportLUT.Native1DLUTSize,
               (unsigned)sup.SupportLUT.Interpolation3DLUTFlags, (unsigned)sup.SupportLUT.Dimension3DLUTFlags);
   }
}

/* vlut_rgb：渐变经复合级，三线性与四面体各一次。 */
static void
d12v_lut_rgb(D12V_CTX *c)
{
   static const D12V_LUT_CAPS_IN caps_in = { "rgb", DXGI_FORMAT_R8G8B8A8_UNORM, D12V_LUT_SIZE, D12V_LUT_SIZE,
                                            DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,
                                            DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                            DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 };
   D12V_LUT_STATE st;
   D12V_LUT_ENV e;
   D12V_LUT_DATA data;
   D12V_LUT_RIG rig;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 sup;
   uint8_t *pattern = NULL;
   size_t bytes = 0;
   uint32_t interp;
   int env;

   memset(&st, 0, sizeof st);
   st.c = c;
   if (!d12v_lut_runtime_ready(c))
      return;
   if (!d12v_lut_gate(c, &caps_in, &sup))
      return;
   memset(&data, 0, sizeof data);
   memset(&rig, 0, sizeof rig);
   pattern = d12v_lut_rgb_pattern(&bytes);
   if (pattern == NULL) {
      d12v_fail(c, "step=input_pattern hr=0x%08lx out of memory", (unsigned long)E_OUTOFMEMORY);
      return;
   }
   env = d12v_lut_env_open(c, &e);
   if (env) {
      D12V_LUT_CFG cfg;

      memset(&cfg, 0, sizeof cfg);
      cfg.in_fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
      cfg.out_fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
      cfg.w = D12V_LUT_SIZE;
      cfg.h = D12V_LUT_SIZE;
      cfg.ow = D12V_LUT_SIZE;
      cfg.oh = D12V_LUT_SIZE;
      cfg.upsampled = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
      cfg.fmt1d = DXGI_FORMAT_R16G16B16A16_FLOAT;
      cfg.fmt3d = DXGI_FORMAT_R16G16B16A16_FLOAT;
      cfg.cs3d = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
      cfg.dimension = (uint32_t)D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_17x17x17;
      if (d12v_lut_data_open(&st, c->dev, &e.cq, cfg.fmt1d, cfg.fmt3d, d12v_lut_fill_gamma1d,
                             d12v_lut_fill_gamma3d, &data) &&
          d12v_lut_rig_open(&st, &e, &cfg, pattern, bytes, &rig)) {
         for (interp = 0; interp < 2u; interp++) {
            D12V_LUT_DIFF df;
            uint8_t *obuf;
            uint32_t x, y;

            memset(&df, 0, sizeof df);
            cfg.interp = interp;
            if (!d12v_lut_create_processor(&st, &e, &cfg, &sup.ScaleSupport, &rig) ||
                !d12v_lut_process(&st, &e, &rig, &cfg, &data))
               break;
            obuf = d12v_lut_read(&st, &e, &rig);
            if (obuf == NULL)
               break;
            for (y = 0; y < cfg.oh; y++)
               for (x = 0; x < cfg.ow; x++) {
                  const uint8_t *p = obuf + (size_t)y * (size_t)rig.olay.row_bytes[0] + (size_t)x * 4u;
                  float rgb[3] = { (float)(x * 4u) / 255.0f, (float)(y * 4u) / 255.0f, 128.0f / 255.0f };
                  uint32_t got[3], want[3];
                  unsigned ch;

                  for (ch = 0; ch < 3u; ch++)
                     rgb[ch] = d12v_lut_ref_1d(rgb[ch], &data.ref1d[(size_t)ch * D12V_LUT_1D_N], D12V_LUT_1D_N);
                  if (interp == (uint32_t)D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TETRAHEDRAL)
                     d12v_lut_ref_tetrahedral(data.n3d, data.ref3d, rgb, rgb);
                  else
                     d12v_lut_ref_trilinear(data.n3d, data.ref3d, rgb, rgb);
                  for (ch = 0; ch < 3u; ch++) {
                     got[ch] = p[ch];
                     want[ch] = (uint32_t)(d12v_lut_clamp01(rgb[ch]) * 255.0f + 0.5f);
                  }
                  d12v_lut_diff_pixel(&df, x, y, got, want, D12V_LUT_RGB_TOL);
               }
            free(obuf);
            d12v_own(c, df.beyond == 0u,
                     "interp=%s pixels=%u beyond=%u max_diff=%u,%u,%u tolerance=%u first=%s",
                     interp == (uint32_t)D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TETRAHEDRAL ? "tetrahedral"
                                                                                               : "trilinear",
                     df.pixels, df.beyond, df.maxdiff[0], df.maxdiff[1], df.maxdiff[2], D12V_LUT_RGB_TOL,
                     df.first[0] != '\0' ? df.first : "none");
         }
      }
   }
   d12v_lut_rig_close(&rig);
   d12v_lut_data_close(&data);
   if (env)
      d12v_lut_env_close(&e);
   free(pattern);
   d12v_lut_finish(&st);
}

/* vlut_yuv：NV12 常值经复合级，通道按 R = V、G = U、B = Y 映射。 */
static void
d12v_lut_yuv(D12V_CTX *c)
{
   static const D12V_LUT_CAPS_IN caps_in = { "nv12", DXGI_FORMAT_NV12, D12V_LUT_SIZE, D12V_LUT_SIZE,
                                            DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,
                                            DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                            DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 };
   static const uint32_t want[3] = { 192u, 64u, 128u };
   D12V_LUT_STATE st;
   D12V_LUT_ENV e;
   D12V_LUT_DATA data;
   D12V_LUT_RIG rig;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT1 sup;
   uint8_t *pattern = NULL;
   size_t bytes = 0;
   int env;

   memset(&st, 0, sizeof st);
   st.c = c;
   if (!d12v_lut_runtime_ready(c))
      return;
   if (!d12v_lut_gate(c, &caps_in, &sup))
      return;
   memset(&data, 0, sizeof data);
   memset(&rig, 0, sizeof rig);
   pattern = d12v_lut_yuv_pattern(&bytes);
   if (pattern == NULL) {
      d12v_fail(c, "step=input_pattern hr=0x%08lx out of memory", (unsigned long)E_OUTOFMEMORY);
      return;
   }
   env = d12v_lut_env_open(c, &e);
   if (env) {
      D12V_LUT_CFG cfg;

      memset(&cfg, 0, sizeof cfg);
      cfg.in_fmt = DXGI_FORMAT_NV12;
      cfg.out_fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
      cfg.w = D12V_LUT_SIZE;
      cfg.h = D12V_LUT_SIZE;
      cfg.ow = D12V_LUT_SIZE;
      cfg.oh = D12V_LUT_SIZE;
      cfg.upsampled = D12V_LUT_CS_YUV;
      cfg.fmt1d = DXGI_FORMAT_R8G8B8A8_UNORM;
      cfg.fmt3d = DXGI_FORMAT_R8G8B8A8_UNORM;
      cfg.cs3d = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
      cfg.interp = (uint32_t)D3D12_VIDEO_PROCESS_3DLUT_INTERPOLATION_MODE_TRILINEAR;
      cfg.dimension = (uint32_t)D3D12_VIDEO_PROCESS_3DLUT_TABLE_DIMENSION_17x17x17;
      if (d12v_lut_data_open(&st, c->dev, &e.cq, cfg.fmt1d, cfg.fmt3d, d12v_lut_fill_identity1d,
                             d12v_lut_fill_identity3d, &data) &&
          d12v_lut_rig_open(&st, &e, &cfg, pattern, bytes, &rig) &&
          d12v_lut_create_processor(&st, &e, &cfg, &sup.ScaleSupport, &rig) &&
          d12v_lut_process(&st, &e, &rig, &cfg, &data)) {
         uint8_t *obuf = d12v_lut_read(&st, &e, &rig);

         if (obuf != NULL) {
            D12V_LUT_DIFF df;
            uint32_t x, y;

            memset(&df, 0, sizeof df);
            for (y = 0; y < cfg.oh; y++)
               for (x = 0; x < cfg.ow; x++) {
                  const uint8_t *p = obuf + (size_t)y * (size_t)rig.olay.row_bytes[0] + (size_t)x * 4u;
                  uint32_t got[3];

                  got[0] = p[0];
                  got[1] = p[1];
                  got[2] = p[2];
                  d12v_lut_diff_pixel(&df, x, y, got, want, D12V_LUT_YUV_TOL);
               }
            free(obuf);
            d12v_own(c, df.beyond == 0u, "input=NV12/128,64,192 pixels=%u beyond=%u max_diff=%u,%u,%u tolerance=%u "
                                         "want=%u,%u,%u first=%s",
                     df.pixels, df.beyond, df.maxdiff[0], df.maxdiff[1], df.maxdiff[2], D12V_LUT_YUV_TOL, want[0],
                     want[1], want[2], df.first[0] != '\0' ? df.first : "none");
         }
      }
   }
   d12v_lut_rig_close(&rig);
   d12v_lut_data_close(&data);
   if (env)
      d12v_lut_env_close(&e);
   free(pattern);
   d12v_lut_finish(&st);
}

static const D12V_SUBTEST d12v_vlut_tests[] = {
   { "vlut_runtime", d12v_lut_runtime },
   { "vlut_caps", d12v_lut_caps },
   { "vlut_rgb", d12v_lut_rgb },
   { "vlut_yuv", d12v_lut_yuv },
};

static const D12V_GROUP d12v_vlut_group = {
   "-vlut",
   d12v_vlut_tests,
   (unsigned)(sizeof(d12v_vlut_tests) / sizeof(d12v_vlut_tests[0])),
};

#endif /* D3D12PROBE_VLUT_H */
