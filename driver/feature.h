// feature.h：WDDM 3.2 的特性接口。上半是特性表、两种查询与系统侧退回链的纯判定，
// 驱动与主机单测编同一份；下半是内核侧入口声明。系统在 StartDevice 之前就经 DxgkDdiQueryInterface 取这个接口，
// 所以判定只读开关，不访问设备状态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-UPG
//
// 编译约束同 ddilevel.h：上半不引用 ntddk.h / rk3588gpu.h，定宽整数取 rk3588gpu_wddm.h 的双模式定义。
// 特性号、版本范围与两个查询的语义见 docs/kmd/lifecycle/ddi-upgrade/reference.md。
#pragma once

#include "ddilevel.h"

// ---- 特性号 ---------------------------------------------------------------------------------------------------------
// 驱动类特性的类目是 0，所以号就是 DXGK_DRIVER_FEATURE_* 的值；系统类特性的第一个号在高 4 位（类目 1）。
// 表只覆盖驱动类里本驱动认识的 13 个号（0～5、31～37），系统类与保留号都不在表里。
typedef enum _RKG_FEATURE_ID {
  RKG_FEATURE_ID_HWSCH                        = 0,
  RKG_FEATURE_ID_HWFLIPQUEUE                  = 1,
  RKG_FEATURE_ID_LDA_GPUPV                    = 2,
  RKG_FEATURE_ID_KMD_SIGNAL_CPU_EVENT         = 3,
  RKG_FEATURE_ID_USER_MODE_SUBMISSION         = 4,
  RKG_FEATURE_ID_SHARE_BACKING_STORE_WITH_KMD = 5,
  RKG_FEATURE_ID_SAMPLE                       = 31,
  RKG_FEATURE_ID_PAGE_BASED_MEMORY_MANAGER    = 32,
  RKG_FEATURE_ID_KERNEL_MODE_TESTING          = 33,
  RKG_FEATURE_ID_64K_PT_DEMOTION_FIX          = 34,
  RKG_FEATURE_ID_GPUPV_PRESENT_HWQUEUE        = 35,
  RKG_FEATURE_ID_GPUVAIOMMU                   = 36,
  RKG_FEATURE_ID_NATIVE_FENCE                 = 37,
} RKG_FEATURE_ID;

#define RKG_FEATURE_ID_OS_FIRST 0x10000000u      // 类目 1 << 28：系统类特性；驱动的表不覆盖
#define RKG_FEATURE_ID_MAX      37u              // 驱动类特性的最后一个号

// ---- 3.2 特性接口的取值 ---------------------------------------------------------------------------------------------
// 头文件里的 DXGKDDI_FEATURE_INTERFACE 与 DXGK_FEATURE_INTERFACE_VERSION_1 只在 3.2 的编译块里可见
// [SDK: km/dispmprt.h DXGKDDI_FEATURE_INTERFACE、DXGK_FEATURE_INTERFACE_VERSION_1]。这里按数值写一份，
// feature.c 在 32 档上用 C_ASSERT 与头文件核对。
#define RKG_FEATURE_INTERFACE_VERSION_1 1u
#define RKG_FEATURE_INTERFACE_SIZE_V1   48u      // Size 2 + Version 2 + 对齐 4 + Context 8 + 四个函数指针 8×4
#define RKG_FEATURE_INTERFACE_SIZE_V2   56u      // 系统先要的 2 版；头文件没有定义（开发板实测）
#define RKG_FEATURE_VERSION_MIN         1u       // 报支持的特性给的版本范围 1～1
#define RKG_FEATURE_VERSION_MAX         1u

// 特性号在不在表里：RkgFeatureSupport 的返返回值。
#define RKG_FEATURE_QUERY_UNKNOWN 0u             // 不在表里，调用方返返回 STATUS_INVALID_PARAMETER
#define RKG_FEATURE_QUERY_KNOWN   1u

// QueryFeatureInterface 的判定结果，调用方按它选返回码与日志原因。
#define RKG_FEATURE_IFACE_OK          0u         // 成功；*InterfaceSize 是本驱动给的接口大小（现在是 0）
#define RKG_FEATURE_IFACE_UNSUPPORTED 1u         // 特性不在表里或本驱动不报支持
#define RKG_FEATURE_IFACE_BAD_VERSION 2u         // 版本不在支持范围内

// 报支持的条件。表里每一行按它取开关值；没有条件的特性永不报支持。
#define RKG_FEATURE_ENABLE_NEVER 0u              // 本驱动不实现
#define RKG_FEATURE_ENABLE_HWSCH 1u              // 开关 Parameters\HwSch = 1
#define RKG_FEATURE_ENABLE_PROBE 2u              // 开关 Parameters\FeatureProbe 的位 0 为 1
#define RKG_FEATURE_ENABLE_IMPL  3u              // 驱动已实现：恒报支持，是否打开由 StartDevice 查询系统
#define RKG_FEATURE_ENABLE_HWFLIPQUEUE  4u       // 开关 Parameters\HwFlipQueue = 1 且本模块就绪（RKG_HWFQ_READY）

// 一次 QueryFeatureSupport 的回答（出参）。不报支持时两位与两个版本都是 0。
typedef struct _RKG_FEATURE_SUPPORT {
  uint32_t SupportedByDriver;
  uint32_t SupportedOnCurrentConfig;
  uint32_t MinVersion;
  uint32_t MaxVersion;
  uint32_t Experimental;      // 表里标了实验：只在 AllowExperimental 为真时才报支持
} RKG_FEATURE_SUPPORT;

// 特性表的一行。
typedef struct _RKG_FEATURE_ENTRY {
  uint32_t    Id;
  uint32_t    MinVersion;     // 报支持时给的版本范围
  uint32_t    MaxVersion;
  uint32_t    Enable;         // RKG_FEATURE_ENABLE_*
  uint32_t    Experimental;
  const char *Name;           // 日志里的特性名
} RKG_FEATURE_ENTRY;

// 特性号 → 表项；不在表里返回 NULL。
// 报支持的条件由 RKG_FEATURE_ENABLE_* 决定；RKG_FEATURE_ENABLE_IMPL 的行不看开关，恒报支持、版本 1～1。
const RKG_FEATURE_ENTRY *RkgFeatureEntry(uint32_t FeatureId);
// 特性号 → 名字；不在表里回 "?"（日志用）。
const char *RkgFeatureName(uint32_t FeatureId);

// 一次 QueryFeatureSupport 的判定。先把 Out 清零（出参不许残留上一次的回答），再按表与开关填。
// 返返回 RKG_FEATURE_QUERY_UNKNOWN / RKG_FEATURE_QUERY_KNOWN；Out 为 NULL 时只回号在不在表里。
// HwSchOn = Parameters\HwSch 的原值（只有 1 报 HWSCH；2 只询问系统，不报），ProbeBits = Parameters\FeatureProbe
// 的原值（只用位 0），HwFlipQueueOn = Parameters\HwFlipQueue 归一后的值（只有 1 报 HWFLIPQUEUE），
// HwFlipQueueReady = 本模块的就绪位（RKG_HWFQ_READY；0 时 HWFLIPQUEUE 不报支持）。
uint32_t RkgFeatureSupport(uint32_t FeatureId, uint32_t AllowExperimental, uint32_t HwSchOn, uint32_t ProbeBits,
                           uint32_t HwFlipQueueOn, uint32_t HwFlipQueueReady, RKG_FEATURE_SUPPORT *Out);

// 一次 QueryFeatureInterface 的判定。特性不支持时返回 RKG_FEATURE_IFACE_UNSUPPORTED，版本越界回
// RKG_FEATURE_IFACE_BAD_VERSION，其余返回 RKG_FEATURE_IFACE_OK 并把接口大小写进 InterfaceSize
// （本驱动没给任何特性提供接口，所以成功时是 0）。四个开关入参同 RkgFeatureSupport。
uint32_t RkgFeatureInterfaceQuery(uint32_t FeatureId, uint32_t Version, uint32_t AllowExperimental, uint32_t HwSchOn,
                                  uint32_t ProbeBits, uint32_t HwFlipQueueOn, uint32_t HwFlipQueueReady,
                                  uint32_t *InterfaceSize);

// 开关 Parameters\FeatureProbe 的归一：只有值是 1 时算打开（位 0 为 1），其它一律按 0。原因由调用方写日志。
uint32_t RkgFeatureProbeNormalize(uint32_t Present, uint32_t Value);

// ---- 系统侧的查询：三条路与一次查询的整理 ----
// 3.2 的特性接口、2.9 起的 DxgkCbQueryFeatureSupport、2.6 起的 DxgkCbIsFeatureEnabled 三条路答同一件事：
// 系统允不允许驱动打开这个特性。选路与整理写成纯函数，主机单测按三条路乘三种答复逐格核对。
#define RKG_FEATURE_VIA_NONE  0u          // 没有可用的路（级别不在五档里）：不查询
#define RKG_FEATURE_VIA_IFACE 1u          // DXGK_FEATURE_INTERFACE.IsFeatureEnabled
#define RKG_FEATURE_VIA_QFS   2u          // DxgkCbQueryFeatureSupport，DriverSupportState = 2（stable）
#define RKG_FEATURE_VIA_IFE   3u          // DxgkCbIsFeatureEnabled

// 一条路交回来的原始答复。qfs 与 ife 只有 Enabled 有效，其余四项留 0；iface 的五项来自
// DXGK_ISFEATUREENABLED_RESULT [SDK: shared/d3dukmdt.h DXGK_ISFEATUREENABLED_RESULT]。
typedef struct _RKG_FEATURE_ANSWER {
  uint32_t Enabled;
  uint32_t Known;
  uint32_t Driver;
  uint32_t Config;
  uint32_t Version;
} RKG_FEATURE_ANSWER;

// 一次查询的整理结果，日志与调用方都按这一份取值。
typedef struct _RKG_FEATURE_PROBE {
  uint32_t Via;         // RKG_FEATURE_VIA_*
  uint32_t OsEnabled;   // 1 = 系统允许驱动打开；调用失败时为 0
  uint32_t CallOk;      // 1 = 回调成功
  uint32_t Known;       // 系统认不认识这个特性
  uint32_t Driver;      // 驱动一侧是否声明支持
  uint32_t Config;      // 当前配置是否支持
  uint32_t Version;     // 特性版本
} RKG_FEATURE_PROBE;

// 选路：有系统特性接口就走 iface；没有时编译级别 29～32 走 qfs，27 走 ife。
// 级别不在 27、29～32 里返回 NONE（构建不会出现，单测用来钉边界）。
uint32_t RkgFeatureRoute(uint32_t IfaceAvailable, uint32_t DdiLevel);

// 把一条路的答复整理成结果。CallOk = 0 时 OsEnabled 与四项全 0 并保留 Via；qfs 一路固定按
// DriverSupportState = 2 询问，所以 Driver 填 1、Version 填 1；ife 一路没有支持级别，Driver 取 DriverSupports。
// Answer 为空时按全 0 处理。返返回 Out->Via；Out 为空时返返回 Via。
uint32_t RkgFeatureProbe(uint32_t Via, uint32_t DriverSupports, uint32_t CallOk, const RKG_FEATURE_ANSWER *Answer,
                         RKG_FEATURE_PROBE *Out);

// 路的英文名（日志用）：iface、qfs、ife；不认识的值回 "?"。
const char *RkgFeatureViaName(uint32_t Via);

// ---- 内核侧入口 -------------------------------------------------------------------------------------------------------
#if defined(_KERNEL_MODE)
#include "render.h"

// ddi.c：DriverEntry 在 DxgkInitialize 之前读 Parameters\FeatureProbe，只读这一次（与 HwSch 同一个做法）。
// 系统在 StartDevice 之前就会问特性，所以开关必须在表建立之前定下来；改开关后要重载驱动。
// 各档都读：2.7～3.1 档用它决定要不要问一次原生栅栏。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgFeatureReadSwitch(_In_ PCUNICODE_STRING RegistryPath);

// device.c：StartDevice 拿到回调表之后取系统特性接口，只取一次（只有一个适配器）。
// 3.2 档调 DxgkCbQueryServices(DxgkServicesFeature)；2.7～3.1 档什么都不做，查询按编译级别退回 qfs 或 ife。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgFeatureGetSystemInterface(_In_ PGPU_DEVICE Dev);

// device.c：查询一个特性系统允不允许打开。返回 1 = 允许，0 = 不允许或调用失败；CallOk 回回调是否成功。
// 日志在这一函数里写：固定一行 `feature: <名字> os enabled <0|1> ver <v> known <0|1> drv <0|1> cfg <0|1> via <路>`，
// 不允许或失败时再写一行原因（同一理由只写第一次）。
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgFeatureQueryOsEnabled(_In_ PGPU_DEVICE Dev, _In_ ULONG FeatureId,
                                                              _Out_opt_ PULONG CallOk);

// device.c：DriverEntry 记下的 FeatureProbe 位掩码（现在只有位 0 有意义）。
ULONG RkgFeatureProbeBitsGet(VOID);

#if RKG_DDI_LEVEL >= 32
// ddi.c：DxgkDdiQueryInterface 收到 GUID_WDDM_INTERFACE_FEATURE 时转到这里。适配器上下文从 AddDevice 起就有效，
// 本函数在 StartDevice 之前也可能被调用；只读 DriverEntry 记下的开关，不访问引擎与硬件。
NTSTATUS RkgFeatureProvideInterface(_In_ PVOID AdapterContext, _In_ PQUERY_INTERFACE QueryInterface);
#endif
#endif
