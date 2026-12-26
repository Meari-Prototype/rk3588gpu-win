// hwq.h：硬件调度（HAGS）的判定与声明。开关与特性握手：Parameters\HwSch 的取值归一、向系统询问
// DXGK_FEATURE_HWSCH 之后的判定、节点元数据要报的三个位；另声明内核侧两个入口（feature.c 读开关、取开关）。
// 硬件上下文与硬件队列：四个建毁 DDI 的参数判定与队列号分配（hwq_calc.c）、驱动侧对象（RKG_HWCTX /
// RKG_HWQ）、四个 DDI 入口的声明（hwq.c 实现，ddi.c 只在开关 1 时挂表）与 DDI 计数。
// 提交到硬件队列：SubmitCommandToHwQueue 的入参判定与进度栅栏的顺序（纯函数，本文件上半 +
// hwq_calc.c）、RKG_HWQ 的待发表、DDI 入口（hwq.c）与 hwq_exec.c 的作业交接。
// 完成与故障的上报：MONITORED_FENCE_SIGNALED、HWQUEUE_PAGE_FAULTED、GPU_ENGINE_TIMEOUT 的判定
// （纯函数，hwq_calc.c）与载荷（hwq.c），仍走 report.c 的同步例程。
// 优先级带与调度属性：SetupPriorityBands 存带参数，SetContextSchedulingProperties 把带映射到档位、
// 把量子与宽限期换算成时间片（纯函数，hwq_calc.c），NotifyFocusPresent 让调度线程立即做一次让出检查。
// 上下文挂起恢复：SuspendContext 按四种现场判定发不发 CSG SUSPEND（纯函数，hwq_calc.c），
// 调度线程收 ack 后报 SUSPEND_CONTEXT_COMPLETED；ResumeContext 清标记并叫醒调度线程。
// 引擎复位与恢复：ResetHwEngine 复用单引擎复位（engreset.c 的 RkgEngineResetRun），对受影响的硬件上下文调
// DxgkCbInvalidateHwContext（旁观者置连带位）；ResumeHwEngine 恢复其余上下文的调度，失败返回错误让系统整卡复位。
// 内核提交的栅栏：SignalMonitoredFence 在分页与内核提交的私有命令表末尾追加一条"写栅栏"记录（序号、GPU VA、
// CPU VA、值），CPU 执行到这条时写值；记录格式、判定与执行都是纯函数（本文件下半 + hwq_calc.c）。
// 调度日志：SetSchedulingLogBuffer 记下系统缓冲；组状态变化时写 32 字节条目，命中指定索引时上报中断。
// 条目编码、解码、入参判定与环形游标都是纯函数（本文件下半 + hwq_calc.c）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 pwrsave.h：纯判定部分（本文件上半 + hwq_calc.c）不引用 ntddk.h / rk3588gpu.h，内核（ddi.c、device.c、
// hwq.c）与主机单测（test/hosttest_core.c 的 KMD-HWS-VER、KMD-HWS-HWQ、KMD-HWS-SUB 组）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。
// 判定只读入参：不访问注册表、不访问锁、不调回调，调用方把开关与系统答复、私有数据字段当快照传进来。
// 文档：KMD-HWS
// 读者文档见 docs/kmd/hw-scheduling/version-feature/README.md、docs/kmd/hw-scheduling/hw-queues/README.md
// 与 docs/kmd/hw-scheduling/hwq-submit/README.md。
#pragma once

#include "rk3588gpu_wddm.h"

// 开关的注册表值名（服务键 Parameters 下，DWORD）。取值：没有这个值 = 缺省报告支持（询问系统，系统允许时声明）；
// 0 = 不挂硬件调度一族 DDI、不询问系统；1 = 询问，系统允许时声明支持；2 = 一次性打开：驱动读到后先把注册值写回 0，
// 再按 1 处理，只对这一次驱动加载生效；3 = 只在 StartDevice 询问系统并记日志；其它值按 0 处理并写原因。
// 注册表值到内部开关值的换算见 RkgHwSchRegMap。
#define RKG_HWSCH_REG_NAME  L"HwSch"

// 注册表里的取值。
#define RKG_HWSCH_REG_OFF   0u   // 关
#define RKG_HWSCH_REG_ON    1u   // 打开，持续有效
#define RKG_HWSCH_REG_ONCE  2u   // 打开，只对这一次驱动加载有效（驱动写回 0）
#define RKG_HWSCH_REG_QUERY 3u   // 只询问系统，不声明支持

// 内部开关值（RkgHwSchPlan 的 Value 与 Mode）。注册表的 0、1 原样换算；注册表的 2 写回成功后换算成 1；
// 注册表的 3 换算成 2。
#define RKG_HWSCH_OFF        0u   // 不询问系统、不声明支持
#define RKG_HWSCH_ON         1u   // 询问系统；允许时声明支持
#define RKG_HWSCH_QUERY_ONLY 2u   // 只询问系统、记日志，不声明支持

// 注册表值的换算结果。
#define RKG_HWSCH_MAP_PLAIN        0u   // 没有这个值、0、1 或非法值：原样交给 RkgHwSchPlan
#define RKG_HWSCH_MAP_ONCE_ON      1u   // 2，注册值已写回 0：这一次加载按 1 处理
#define RKG_HWSCH_MAP_ONCE_FAILED  2u   // 2，写回 0 失败：按 0 处理，免得整机复位后再开机又打开
#define RKG_HWSCH_MAP_QUERY        3u   // 3：按内部的 2（只询问）处理

typedef struct _RKG_HWSCH_MAP {
  uint32_t WriteBack;   // 1 = 调用方要先把注册值写回 0，再带着写回结果重新换算一次
  uint32_t Present;     // 交给 RkgHwSchPlan 的 Present
  uint32_t Value;       // 交给 RkgHwSchPlan 的 Value（内部开关值）
  uint32_t Reason;      // RKG_HWSCH_MAP_*
} RKG_HWSCH_MAP;

// 注册表原值换算成内部开关值。Present = 注册表里有没有这个值；RegValue 是原值；WriteOk 是"写回 0"的结果
// （只在 RegValue = 2 时看：1 = 写成功）。调用顺序：先按 WriteOk = 1 换算一次，WriteBack = 1 时写回，再按写回结果
// 换算一次取最终值。返回 Out->Reason；Out 为空时仍返回原因。
uint32_t RkgHwSchRegMap(uint32_t Present, uint32_t RegValue, uint32_t WriteOk, RKG_HWSCH_MAP *Out);
// 上面那个原因值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwSchMapName(uint32_t Reason);

// 判定结果的原因。只有 RKG_HWSCH_R_ENABLED 会声明支持；其余原因都由调用方写进日志。
#define RKG_HWSCH_R_OFF        0u   // 开关没有或为 0：一句日志都不记
#define RKG_HWSCH_R_BAD_SWITCH 1u   // 开关是 0、1、2、3 以外的值：按 0 处理
#define RKG_HWSCH_R_QUERY_ONLY 2u   // 注册表写 3（内部开关值 2）：询问系统后不声明
#define RKG_HWSCH_R_ENABLED    3u   // 开关 1、系统允许：声明支持
#define RKG_HWSCH_R_OS_DENIED  4u   // 开关 1、回调回成功但系统不允许
#define RKG_HWSCH_R_CALLBACK   5u   // 开关 1、回调失败：无法获得系统的答复，按不允许处理

// 一次判定的结果。Query 与 Declare 是调用方的动作：Query 在 StartDevice 调包装函数
// RkgFeatureQueryOsEnabled（3.2 经系统特性接口，取不到时按级别退回 qfs / ife），Declare 置引擎的硬件调度标志
// 并在 GetNodeMetadata 里报 ContextSchedulingSupported。
typedef struct _RKG_HWSCH_PLAN {
  uint32_t Mode;      // RKG_HWSCH_OFF / ON / QUERY_ONLY
  uint32_t Query;     // 1 = 要询问系统
  uint32_t Declare;   // 1 = 声明支持
  uint32_t Reason;    // RKG_HWSCH_R_*
} RKG_HWSCH_PLAN;

// 开关与系统答复定判定。Present 是注册表里有没有 Parameters\HwSch（0 = 没有，Value 不看）；Value 是 RkgHwSchRegMap
// 换算后的内部开关值；
// OsAllows 是系统答复（是否允许驱动打开）；CallbackOk 是包装函数报告的回调是否成功
// （0 = 查询失败，这时 OsAllows 不可信）。返回 Out->Reason，Out 为空时返回 RKG_HWSCH_R_OFF。
uint32_t RkgHwSchPlan(uint32_t Present, uint32_t Value, uint32_t OsAllows, uint32_t CallbackOk, RKG_HWSCH_PLAN *Out);
// 归一化后的内部开关值：没有这个值按缺省报支持（同 1）；写 0 或值不是 0、1、2 之一，都回 RKG_HWSCH_OFF。
// 原因由 RkgHwSchPlan 给。
uint32_t RkgHwSchNormalize(uint32_t Present, uint32_t Value);
// 上面那个原因值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwSchReasonName(uint32_t Reason);

// 节点元数据要报的三个位（DXGK_NODEMETADATA_FLAGS 的 ContextSchedulingSupported / RingBufferFenceRelease /
// MaxInFlightHwQueueBuffers [SDK: shared/d3dkmdt.h]）。Declare = 0 时三位全 0，节点不报硬件调度能力。
typedef struct _RKG_HWSCH_NODE {
  uint32_t ContextSchedulingSupported;
  uint32_t RingBufferFenceRelease;
  uint32_t MaxInFlightHwQueueBuffers;
} RKG_HWSCH_NODE;

// 按 Declare 填三个位。MaxInFlightHwQueueBuffers 报 0 即不设上限，见 [网页: learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_dxgk_nodemetadata_flags]。
void RkgHwSchNodeFlags(uint32_t Declare, RKG_HWSCH_NODE *Out);

// ---- 硬件上下文与硬件队列的参数判定（纯判定，实体在 hwq_calc.c） -----------------------------------------------
// 硬件上下文建一个 WDDM 任务组，私有数据沿用建上下文的 RKG_CTX_PRIV 格式；
// 硬件队列在组里新增一个 CS 队列号，私有数据是 RKG_HWQ_PRIV 格式。
// 两个判定都按"长度 0 = 没有私有数据"分路：长度 0 走缺省参数，0 < 长度 < sizeof(格式) 拒绝，长度够时核字段。

// 硬件上下文私有数据的判定结果。
#define RKG_HWCTX_A_DEFAULT  0u   // 长度 0：按缺省参数建组（1 个队列、MEDIUM、环 64 KiB、全核 mask）
#define RKG_HWCTX_A_USE_PRIV 1u   // 私有数据合格：按 RKG_CTX_PRIV 建组
#define RKG_HWCTX_A_REJECT   2u   // 拒绝，Reason 写明原因

#define RKG_HWCTX_R_OK      0u    // 非 REJECT 时无原因
#define RKG_HWCTX_R_SHORT   1u    // 长度不是 0，也不到 sizeof(RKG_CTX_PRIV)
#define RKG_HWCTX_R_FIELDS  2u    // Magic / Version / Flags 不合格
#define RKG_HWCTX_R_QCOUNT  3u    // QueueCount 为 0 或超过上限（每组队列数 = min(CsSlotCount, 8)）

typedef struct _RKG_HWCTX_PLAN {
  uint32_t Action;      // RKG_HWCTX_A_*
  uint32_t Reason;      // RKG_HWCTX_R_*
  uint32_t QueueCount;  // 生效的队列数（DEFAULT = 1；USE_PRIV = 私有数据里的 QueueCount）
} RKG_HWCTX_PLAN;

// 私有数据长度与拷到栈上的 RKG_CTX_PRIV 四个字段定建组的动作。Limit = 每组队列数上限（调用方给
// min(CsSlotCount, 8)）。长度够时才看字段；返回 Out->Reason，Out 为空时返回 RKG_HWCTX_R_OK。
uint32_t RkgHwCtxPlan(uint32_t PrivLen, uint32_t Magic, uint32_t Version, uint32_t Flags,
                      uint32_t PrivQueueCount, uint32_t Limit, RKG_HWCTX_PLAN *Out);

// 队列号分配：组建成时已有 UsedCount 个队列，硬件队列取下一个号。Limit 同上。
// 返回队列号（= UsedCount）；组满返回 RKG_HWQ_NO_INDEX。
#define RKG_HWQ_NO_INDEX 0xFFFFFFFFu
uint32_t RkgHwQueueAllocIndex(uint32_t UsedCount, uint32_t Limit);

// 硬件队列私有数据的判定结果。
#define RKG_HWQ_A_DEFAULT  0u   // 长度 0：优先级 0、环 64 KiB
#define RKG_HWQ_A_USE_PRIV 1u   // 私有数据合格：按 RKG_HWQ_PRIV 建队列
#define RKG_HWQ_A_REJECT   2u

#define RKG_HWQ_R_OK      0u
#define RKG_HWQ_R_SHORT   1u    // 长度不是 0，也不到 sizeof(RKG_HWQ_PRIV)
#define RKG_HWQ_R_FIELDS  2u    // Magic / Version / Flags 不合格
#define RKG_HWQ_R_PRIO    3u    // Priority 超过 15（CSF 的 CS_MAX_QUEUE_PRIO）
#define RKG_HWQ_R_RING    4u    // RingSize 不是 4 KiB..64 KiB 的 2 的幂（规则与建上下文同一条，调用方给核对结果）

typedef struct _RKG_HWQ_PLAN {
  uint32_t Action;      // RKG_HWQ_A_*
  uint32_t Reason;      // RKG_HWQ_R_*
  uint32_t Priority;    // 生效的优先级（DEFAULT = 0）
  uint32_t RingSize;    // 生效的环长（DEFAULT = 64 KiB）
} RKG_HWQ_PLAN;

// 私有数据长度与拷到栈上的 RKG_HWQ_PRIV 字段定建队列的动作。RingSizeValid = 调用方按环长规则核出的
// 结果（内核用 jobseq.h 的 JsRingSizeValid，单测用同一条规则的表达式），本判定不重复写规则。
uint32_t RkgHwQueuePrivPlan(uint32_t PrivLen, uint32_t Magic, uint32_t Version, uint32_t Flags,
                            uint32_t Priority, uint32_t RingSize, uint32_t RingSizeValid, RKG_HWQ_PLAN *Out);

// 硬件调度一族 DDI 的名字（"stop device: ddi counts" 行；下标 = RKG_DIAG.HwDdi[]，rk3588gpu.h）。
#define RKG_HWDDI_CREATEHWCONTEXT         0u
#define RKG_HWDDI_DESTROYHWCONTEXT        1u
#define RKG_HWDDI_CREATEHWQUEUE           2u
#define RKG_HWDDI_DESTROYHWQUEUE          3u
#define RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE  4u
// 优先级带与调度属性三个 DDI。三个槽位在 2.4 接口块 [SDK: km/dispmprt.h]。
#define RKG_HWDDI_SETUPPRIORITYBANDS      5u
#define RKG_HWDDI_NOTIFYFOCUSPRESENT      6u
#define RKG_HWDDI_SETCONTEXTSCHEDULING    7u
// 上下文挂起恢复两个 DDI，同属 2.4 接口块 [SDK: km/dispmprt.h]。
#define RKG_HWDDI_SUSPENDCONTEXT          8u
#define RKG_HWDDI_RESUMECONTEXT           9u
// 引擎复位与恢复。ResetHwEngine 在 2.2 接口块 [SDK: km/dispmprt.h]，ResumeHwEngine 在 2.4 接口块
// [SDK: km/dispmprt.h]。
#define RKG_HWDDI_RESETHWENGINE           10u
#define RKG_HWDDI_RESUMEHWENGINE          11u
// 内核提交的栅栏。SignalMonitoredFence 在 2.5 接口块 [SDK: km/dispmprt.h]。
#define RKG_HWDDI_SIGNALMONITOREDFENCE    12u
// 调度日志。SetSchedulingLogBuffer 在 2.4 接口块 [SDK: km/dispmprt.h]。
#define RKG_HWDDI_SETSCHEDULINGLOGBUFFER  13u
#define RKG_HWDDI_COUNT                   14u
const char *RkgHwDdiName(uint32_t Slot);

// CreateHwContext 在适配器启动时也会为系统设备被调。此时首参是适配器句柄，不是 CreateDevice 回的
// RKG_DEVICE；本驱动不实现这种系统硬件上下文，按 dxgkrnl 的契约返回 STATUS_NOT_IMPLEMENTED。
#define RKG_HWQ_CTX_HANDLE_NULL   0u
#define RKG_HWQ_CTX_HANDLE_DEVICE 1u
#define RKG_HWQ_CTX_HANDLE_OTHER  2u   // 启动期适配器句柄，或其它非 RKG_DEVICE 句柄

#define RKG_HWQ_CTX_ENTRY_PROCEED         0u
#define RKG_HWQ_CTX_ENTRY_NOT_IMPLEMENTED 1u

// 稳定的具体拒绝原因。内核按它选择独立的日志去重计数，单测按同一原因核对启动快照。
#define RKG_HWQ_CTX_ENTRY_R_OK          0u
#define RKG_HWQ_CTX_ENTRY_R_NULL_DEVICE 1u
#define RKG_HWQ_CTX_ENTRY_R_NON_DEVICE  2u
#define RKG_HWQ_CTX_ENTRY_R_NULL_ARG    3u
#define RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT  4u
#define RKG_HWQ_CTX_ENTRY_R_PRIV_FIELDS 5u
#define RKG_HWQ_CTX_ENTRY_R_PRIV_QCOUNT 6u
#define RKG_HWQ_CTX_ENTRY_R_NODE        7u

typedef struct _RKG_HWQ_CTX_ENTRY_INPUT {
  uint32_t HandleKind;       // RKG_HWQ_CTX_HANDLE_*
  uint32_t ArgPresent;
  uint32_t NodeOrdinal;
  uint32_t EngineAffinity;   // SDK 输入；本驱动不在入口拒绝它
  uint32_t Flags;            // D3DDDI_CREATEHWCONTEXTFLAGS.Value
  uint32_t PrivLen;
  uint32_t PrivMagic;
  uint32_t PrivVersion;
  uint32_t PrivFlags;
  uint32_t PrivQueueCount;
  uint32_t Limit;
} RKG_HWQ_CTX_ENTRY_INPUT;

typedef struct _RKG_HWQ_CTX_ENTRY_PLAN {
  uint32_t Action;           // RKG_HWQ_CTX_ENTRY_*
  uint32_t Reason;           // RKG_HWQ_CTX_ENTRY_R_*
  uint32_t NodeOrdinal;
  uint32_t EngineAffinity;
  uint32_t Flags;
  RKG_HWCTX_PLAN Private;
} RKG_HWQ_CTX_ENTRY_PLAN;

uint32_t RkgHwqCreateHwContextEntry(const RKG_HWQ_CTX_ENTRY_INPUT *In, RKG_HWQ_CTX_ENTRY_PLAN *Out);

// dxgkrnl 对各 DDI 的返回值过滤：包装函数对认可集合以外的返回值记一条 triage 事件（0x40000 类）后原样交回；驱动把
// 集合以外的失败换成 STATUS_NOT_IMPLEMENTED，不触发这条事件。各包装函数的认可集合见
// docs/external/dxgkrnl/scheduling.md 的"硬件调度 DDI 的返回值过滤"一行。Slot 取 DDI 的槽号：5117 SetContextSchedulingProperties、
// 5118 SuspendContext、5119 ResumeContext、5132 ResetHwEngine、5135 SignalMonitoredFence。
// 每个硬件调度 DDI 的出口都经过本函数；没有过滤器的槽（DestroyHwQueue 一律返回成功、ResetHwEngine）原样返回。
// 状态用 int32_t 表示 NTSTATUS，使主机单测不必包含内核头。SubmitCommandToHwQueue 的驱动入口不用本函数，
// 改用下面的 RkgHwqSubmitReturn。
int32_t RkgHwqDdiReturn(uint32_t Slot, int32_t Status);
// SubmitCommandToHwQueue 返回给系统的状态：成功返回 STATUS_SUCCESS，其余一律返回 STATUS_INVALID_PARAMETER。
// 依据（dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444 的反汇编）：
//   * dxgkrnl 的包装函数 ADAPTER_RENDER_DdiSubmitCommandToHwQueue 认可 STATUS_SUCCESS、STATUS_NOT_IMPLEMENTED 与
//     STATUS_INVALID_PARAMETER 三个值，其余值记一条 triage 事件后原样交回；
//   * dxgmms2 的 SubmitRenderToHwQueue 拿到 STATUS_NOT_IMPLEMENTED 时什么都不做：这笔提交仍算交给了 GPU，它的进度栅栏
//     没有人写，系统判引擎超时后反复调 ResetHwEngine；拿到其余失败时调 VidSchiMarkDeviceAsError（原因 0x13）把提交
//     所在的设备标成出错，随后的 VidSchiRundownHardwareContext 对已经交出的提交按 VidSchiSimulateProgressFenceCompletion
//     写进度栅栏并完成，应用拿到设备移除，引擎不再判超时。
int32_t RkgHwqSubmitReturn(int32_t Status);

// 去重动作：每个具体原因使用独立 Seen 计数。第一次写完整原因，之后每 64 次写一次计数。
#define RKG_HWQ_REJECT_SUPPRESS 0u
#define RKG_HWQ_REJECT_FIRST    1u
#define RKG_HWQ_REJECT_PERIODIC 2u
uint32_t RkgHwqRejectAction(uint32_t Seen);

// ---- CreateContext 的 HwQueueSupported 与"两种上下文句柄"（纯判定，实体在 hwq_calc.c） ----------------------
// 硬件调度打开（开关 1、系统允许、DDI 已挂表）时，系统给分页进程建系统上下文时带 HwQueueSupported，随后拿
// CreateContext 回的驱动句柄当 hHwContext 调 CreateHwQueue（开发板实测）。
// 所以建上下文入口建出的上下文也能挂硬件队列，与 CreateHwContext 建出的硬件上下文并列；两者按魔数分辨。
// SDK：DXGK_CREATECONTEXTFLAGS.HwQueueSupported 是第 5 位 [SDK: shared/d3dkmddi.h]；
// DXGKDDI_CREATEHWQUEUE 的首参 hHwContext 是上下文驱动句柄 [SDK: shared/d3dkmddi.h]。
#define RKG_HWQ_ACCEPT_NO        0u   // 拒绝：上下文不能挂硬件队列
#define RKG_HWQ_ACCEPT_YES       1u   // 接受：记下这个上下文可以挂硬件队列

// 纯判定段不包含 render.h，这里镜像两个对象魔数（内核侧 hwq.c 用 C_ASSERT 核对与 render.h 的值相等）。
#define RKG_HWQ_HWCTX_MAGIC      0x48474B52u   // = render.h 的 RKG_HWCTX_MAGIC
#define RKG_HWQ_RKGCTX_MAGIC     0x43474B52u   // = render.h 的 RKG_CONTEXT_MAGIC
// 该不该接受 CreateContext 的 HwQueueSupported：只有硬件调度真正生效且一族 DDI 已挂表时才接受。
uint32_t RkgHwqAcceptHwQueueSupported(uint32_t HwSchActive, uint32_t HwQueueDdiHooked);

// 硬件队列的归属种类：按驱动句柄的魔数分辨。RKG_HWQ_OWNER_CTX_NOFLAG 是"上下文但没有 HwQueueSupported"，
// 调用方按无效句柄拒绝；RKG_HWQ_OWNER_INVALID 是空句柄或魔数不认识。
#define RKG_HWQ_OWNER_INVALID    0u
#define RKG_HWQ_OWNER_HWCTX      1u   // CreateHwContext 建出的 RKG_HWCTX
#define RKG_HWQ_OWNER_CONTEXT    2u   // CreateContext 建出的、带 HwQueueSupported 的 RKG_CONTEXT
#define RKG_HWQ_OWNER_CTX_NOFLAG 3u   // RKG_CONTEXT 但没带 HwQueueSupported
uint32_t RkgHwqOwnerFromMagic(uint32_t Magic, uint32_t CtxHwQueueSupported);

// 建队列走哪条路：有组的归属（硬件上下文、普通上下文）占组里一个 CS 号；没有组的归属只建簿记。
// 无组的两种上下文分开：系统上下文（分页进程）的提交执行分页命令表；GDI 空上下文（dwm 的 GDI 渲染）的提交
// 只执行至多一条 blt/fill 记录，绝不执行分页命令表——分页进程的页表不属于 GDI 进程。
#define RKG_HWQ_QPATH_REJECT  0u   // 归属种类不认识
#define RKG_HWQ_QPATH_GROUP   1u   // 占组里的 CS 号（现有写环 / 门铃寄存器 / 进度栅栏路径）
#define RKG_HWQ_QPATH_SYSTEM  2u   // 无组、无 CS 号，只记进度栅栏三样；提交执行分页命令表
#define RKG_HWQ_QPATH_GDI     3u   // 无组、无 CS 号；提交执行至多一条 blt/fill 记录
uint32_t RkgHwqQueuePath(uint32_t OwnerKind, uint32_t HasGroup, uint32_t CtxNull);

// 建队列时要不要建驱动自己的写映射。建队列给的 CPU 地址是只读映射（DXGKARG_CREATEHWQUEUE.HwQueueProgressFenceCPUVirtualAddress："Read-only mapping of the fence value for the
// CPU" [SDK: shared/d3dkmddi.h]），驱动不写它；写地址只取每笔提交给的内核地址（"Kernel mode CPU VA of the fence
// being signaled" [SDK: shared/d3dkmddi.h]）与驱动经分页进程页表建的映射。
#define RKG_HWQ_FENCE_CREATE_MAP     1u   // 系统上下文、GPU VA 非零：按分页进程页表建驱动映射，失败可延后
#define RKG_HWQ_FENCE_CREATE_SUBMIT  2u   // 其余：不建映射，写地址取每笔提交给的
uint32_t RkgHwqCreateFencePlan(uint32_t Path, uint64_t GpuVa);

// 系统上下文队列的提交去向：PASSIVE 当场执行分页表；更高 IRQL 排给调度线程（PagingLock 是 KMUTEX）。
#define RKG_HWQ_SYSSUB_REJECT 0u
#define RKG_HWQ_SYSSUB_INLINE 1u   // 调用方在 PASSIVE：拿 PagingLock 逐条执行，然后推进栅栏并上报
#define RKG_HWQ_SYSSUB_STAGED 2u   // 高于 PASSIVE：挂该队列的待发表，由调度线程执行
uint32_t RkgHwqSysSubmitRoute(uint32_t OwnerKind, uint32_t AtPassive);

// 系统上下文队列的提交判定：私有数据是分页命令表，不是 RKG_SUB_PRIV，所以只核进度栅栏两样（CPU 映射非空且 8 字节
// 对齐、栅栏号非 0）。DMA 地址与长度沿用分页包的做法：不要求 64 字节对齐，长度不是 8 的倍数时按记录条数向下取整。
#define RKG_HWQ_SYS_R_OK        0u
#define RKG_HWQ_SYS_R_FENCE_VA  1u   // 进度栅栏的内核 CPU VA 为空或未 8 字节对齐
#define RKG_HWQ_SYS_R_FENCE_ID  2u   // 进度栅栏号为 0（写 0 不推进任何提交）
uint32_t RkgHwqSysSubmitPlan(uint64_t FenceCpuVa, uint64_t FenceId);
// 上面的判定加"写地址二选一"与"映射延后"档。写地址 = 提交给的 → 驱动映射，写入 *EffCpuVa；两者都空时：FencePending = 1
// （驱动映射还没建成）收下，完成路径补建，否则返回 FENCE_VA。写地址已知时与 RkgHwqSysSubmitPlan 同一条判定。
uint32_t RkgHwqSysSubmitPlanVa(uint64_t SubmitCpuVa, uint64_t DriverCpuVa, uint32_t FencePending, uint64_t FenceId,
                               uint64_t *EffCpuVa);
const char *RkgHwqSysSubReasonName(uint32_t Reason);
// 系统上下文声明的私有数据上限（ddi.c 的 RKG_PAGING_PRIVATE_DATA_SIZE = 64 KiB）。延后执行要拷一份，超过上限拒绝，
// 免得在 DISPATCH 下按系统给的任意长度分配非分页内存。
#define RKG_HWQ_SYS_PRIV_MAX (64u * 1024u)


// ---- GDI 空上下文在硬件调度下的处理（纯判定，实体在 hwq_calc.c） --------------------------------------------
// 开发板实测：dwm 的 GDI 空上下文以 flags 0x16 来建，被本驱动拒绝时 dwm 每 8 秒崩溃一次、桌面全黑。
// 0x16 = GdiContext（bit1）| VirtualAddressing（bit2）|
// HwQueueSupported（bit4）[SDK: shared/d3dkmddi.h]。系统在建上下文成功后立即为它建硬件队列，建队列入参
// 全零（dxgkrnl.sys 的反汇编结论），所以硬件调度生效时要接受这个标志。
#define RKG_HWQ_CTXFLAG_HWQUEUESUPPORTED 0x10u   // DXGK_CREATECONTEXTFLAGS.HwQueueSupported（bit4）

#define RKG_HWQ_NULLCTX_NONE   0u   // 没有 HwQueueSupported：建空上下文
#define RKG_HWQ_NULLCTX_ACCEPT 1u   // 有，且硬件调度生效：接受并记下可以挂硬件队列
#define RKG_HWQ_NULLCTX_REJECT 2u   // 有，但硬件调度没生效：拒绝
uint32_t RkgHwqNullCtxPlan(uint32_t Flags, uint32_t HwSchActive, uint32_t HwQueueDdiHooked);

// GDI 队列的提交按 RkgSubmitNull 的同一条判定执行私有数据里的 blt/fill 记录：头是 'DBLT' 且长度与 Size 都合格才执行。
#define RKG_HWQ_GDI_REC_MAGIC 0x544C4244u   // = dispout_scan_k.h 的 RKG_DISP_BLT_MAGIC（'DBLT'）
#define RKG_HWQ_GDI_REC_BYTES 336u          // = sizeof(RKG_DISP_BLT_REC)（hwq_exec.c 有 C_ASSERT）
#define RKG_HWQ_GDI_NOP        0u   // 私有数据没有 'DBLT' 头：无操作
#define RKG_HWQ_GDI_EXEC       1u   // 记录合格：执行
#define RKG_HWQ_GDI_SKIP_SHORT 2u   // 头是 'DBLT'，但私有数据放不下一条记录：不执行
#define RKG_HWQ_GDI_SKIP_SIZE  3u   // 头是 'DBLT'，但记录的 Size 不等于记录大小：不执行
uint32_t RkgHwqGdiRecordPlan(uint32_t PrivBytes, uint32_t Magic, uint32_t Size, uint32_t RecBytes);
const char *RkgHwqGdiPlanName(uint32_t Plan);   // 上面各档的英文名（日志用）；不认识的值回 "?"

// 'DBLT' 记录的登记表。记录里有内核对象指针（hKmdProcess）、GPU VA 与表面尺寸，执行端按它们走页表、映射物理页再写：
// 私有数据里的记录若不是驱动写的，就是任意物理页写。DxgkDdiPresent 写好记录后把整条 336 字节登记进驱动自己的表；
// 执行端把私有数据里的记录拷出一份，逐字节与登记的比对，有相同的才执行这份拷贝，并把那一格放掉（一条登记只执行一次）。
// 表是环：登记按序占下一格，满了覆盖最旧的一格。表与锁在 hwq.c，判定是这里的纯函数，主机单测编同一份。
#define RKG_HWQ_GDI_SEALS 64u

typedef struct _RKG_HWQ_GDI_SEAL {
  uint64_t Owner;                         // 登记的设备（GPU_DEVICE 指针的数值）；0 = 空格
  uint32_t Live;                          // 1 = 已登记、还没执行
  uint32_t Reserved;
  uint8_t  Rec[RKG_HWQ_GDI_REC_BYTES];    // 登记时的整条记录
} RKG_HWQ_GDI_SEAL;

// 登记一条记录，*Next 是下一格的下标（调用方保存，初值 0）。返回该格被覆盖前的 Live：1 表示覆盖了一条还没执行的登记，
// 调用方记日志。表、下标或记录为空、Owner 为 0、Count 为 0 时什么都不写，返回 0。
uint32_t RkgHwqGdiSealPut(RKG_HWQ_GDI_SEAL *Tab, uint32_t Count, uint32_t *Next, uint64_t Owner, const uint8_t *Rec);
// 找一格 Owner 相同、Live 为 1、内容与 Rec 逐字节相同的登记：找到返回 1 并放掉那一格，找不到返回 0。
uint32_t RkgHwqGdiSealClaim(RKG_HWQ_GDI_SEAL *Tab, uint32_t Count, uint64_t Owner, const uint8_t *Rec);

// SignalMonitoredFence 按提交类型分路 [SDK: shared/d3dkmddi.h 的 DXGK_KERNEL_SUBMISSION_TYPE]：
//   BUILD_PAGING_BUFFER（0）：写栅栏记录追加在分页命令表的写入点，分页包的执行端（RkgPagingExecute）按序执行。
//   RENDERGDI（1）、PRESENTBLT（2）交无组队列（GDI / 系统上下文）：私有数据的写入点上是 Present 写下的 'DBLT' 记录时，
//     写栅栏记录放在它后面，GDI 队列的执行端（RkgHwqExecGdiRecord）执行完 blt/fill 记录再执行它；没有 'DBLT' 记录时放在
//     写入点上。
//   RENDERGDI、PRESENTBLT 交有组队列：DMA 缓冲是 GPU 执行的命令流，由 GPU 写值。私有数据写入点上必须是 Present 的
//     GPU 拷贝路线（dispout_pblt.c）写的呈现记录；在 DMA 写入点（呈现记录命令流的末尾）追加 JsFenceStore 的 12 条
//     指令，记录的 StreamSize 加上这 96 字节（判定是 RkgHwqFenceGpuPlan）。有组队列上不登记、不经 CPU 执行端，
//     无组队列上不写 GPU 指令：两种队列各只有一种写栅栏的办法。
//   其余取值：拒绝。
#define RKG_HWQ_FENCE_ROUTE_PAGING      0u   // 记录放在写入点
#define RKG_HWQ_FENCE_ROUTE_GDI         1u   // 记录放在写入点上的 'DBLT' 记录之后（没有时放在写入点）
#define RKG_HWQ_FENCE_ROUTE_GPU         2u   // 有组队列：在呈现记录的命令流末尾追加 GPU 写值指令
#define RKG_HWQ_FENCE_ROUTE_REFUSE_TYPE 3u   // 不认识的提交类型：拒绝
#define RKG_HWQ_FENCE_ROUTE_REFUSE_GDI  4u   // 写入点上是不完整的 'DBLT' 记录：放哪里都会盖掉它，拒绝
uint32_t RkgHwqFenceRoute(uint32_t Type, uint32_t GroupQueue, uint32_t GdiPlan);
const char *RkgHwqFenceRouteName(uint32_t Route);

// 有组队列上 GPU 写栅栏的判定。按写入点上的私有数据与入参填 RKG_HWQ_FGPU_IN，返回 RKG_HWQ_FGPU_R_*。
// 判定顺序：呈现记录（长度、四个头字段）→ 记录的命令流 → 栅栏的 GPU 地址 → DMA 余量。DMA 余量不够时系统按
// STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 换更大的缓冲重调，其余原因拒绝。CS 寄存器号由调用方另核（JsParamsFromCsif）。
// DmaGpuVa 按"DMA 缓冲起点的 GPU 地址"用，核的是"记录的流不在 DMA 缓冲之前"。出处：DXGKARG_SIGNALMONITOREDFENCE 的
// 字段没有注释 [SDK: shared/d3dkmddi.h 的 DXGKARG_SIGNALMONITOREDFENCE]；同名字段在 DXGKARG_BUILDPAGINGBUFFER 里注明是 DMA 缓冲的起点，写入点
// 另由 DmaBufferWriteOffset 给出 [SDK: shared/d3dkmddi.h 的 DXGKARG_BUILDPAGINGBUFFER]；DXGKARG_PRESENT 的同名字段 Present 也按起点用
// （dispout_pblt.c 的流地址从它起算）。所以按起点处理 [推断]。若它其实是写入点，现在的判定恒按 R_STREAM 拒绝，那时
// 应改为核"StreamAddr + StreamSize == DmaGpuVa"（同时核了追加点紧接在流末尾）。
#define RKG_HWQ_FGPU_BYTES     96u   // 追加的指令字节数（jobseq.h 的 JS_FENCE_BYTES；hwq_calc.c 有同值断言）
#define RKG_HWQ_FGPU_R_OK      0u
#define RKG_HWQ_FGPU_R_PRIV    1u    // 私有数据写入点放不下呈现记录的头加一个子队列项
#define RKG_HWQ_FGPU_R_RECORD  2u    // 写入点上不是呈现记录：Magic、Version、Flags（只许 RKG_SUB_F_PRESENT_BLT）或 QueueCount（只许 1）不符
#define RKG_HWQ_FGPU_R_STREAM  3u    // 记录的命令流：长度为 0 或不是 8 的倍数、地址不 64 字节对齐、在 DMA 缓冲之前，或加长后越过 32 位
#define RKG_HWQ_FGPU_R_FENCE   4u    // MonitoredFenceGpuVa 为 0、不 8 字节对齐或越过 48 位
#define RKG_HWQ_FGPU_R_DMA     5u    // DMA 余量小于 RKG_HWQ_FGPU_BYTES
#define RKG_HWQ_FGPU_R_REGS    6u    // 队列的 CS 寄存器号取不到（调用方填）
#define RKG_HWQ_FGPU_R_COUNT   7u

typedef struct _RKG_HWQ_FGPU_IN {
  uint32_t PrivBytes;     // 私有数据写入点的余量（DmaBufferPrivateDataSize）
  uint32_t DmaBytes;      // DMA 写入点的余量（DmaSize）
  uint32_t Magic;         // 以下五项取写入点上的 RKG_SUB_PRIV 头与第一个子队列项（PrivBytes 不够时填 0）
  uint32_t Version;
  uint32_t Flags;
  uint32_t QueueCount;
  uint64_t StreamAddr;
  uint32_t StreamSize;
  uint32_t Reserved;      // 填 0
  uint64_t DmaGpuVa;      // DmaBufferGpuVirtualAddress（0 = 系统没给，不核"命令流在 DMA 缓冲之内"）
  uint64_t FenceGpuVa;    // MonitoredFenceGpuVa
} RKG_HWQ_FGPU_IN;

uint32_t RkgHwqFenceGpuPlan(const RKG_HWQ_FGPU_IN *In);
const char *RkgHwqFenceGpuReasonName(uint32_t Reason);   // 原因的英文名（日志用）；不认识的值回 "?"


// ---- 硬件队列提交与进度栅栏（纯判定，实体在 hwq_calc.c） --------------------------------------------------
// SubmitCommandToHwQueue 的入参：DMA 缓冲的 GPU VA 与长度、私有数据、进度栅栏号与内核 CPU 映射
// [SDK: shared/d3dkmddi.h 的 DXGKARG_SUBMITCOMMANDTOHWQUEUE]。私有数据沿用 RKG_SUB_PRIV 的格式，但只许一个子队列项。用户态提交的
// StreamAddr / StreamSize 必须与 DDI 入参的 DMA 缓冲一致；呈现记录的命令流在参数块之后、一直到 DMA 缓冲末尾
// （StreamAddr − DmaVa + StreamSize = DmaSize），StreamSize 含 SignalMonitoredFence 追加的写值指令。
// 作业执行的范围是 Out->StreamAddr / StreamSize。
// 私有数据有两种来源：
//   * 用户态的 SubmitCommandToHwQueueCb：私有数据是用户态驱动写的，Flags 只许 0；
//   * 运行时的呈现提交：运行时先调 DxgkDdiPresent，再把这次 Present 写好的 DMA 缓冲与整块私有数据缓冲交给应用的
//     硬件队列，入参 Flags 置 Present 位。私有数据缓冲的长度是建上下文时报的 DmaBufferPrivateDataSize
//     （本驱动报 sizeof(RKG_SUB_PRIV) = 336），开头是内核 GPU 拷贝路线写的 RKG_SUB_PRIV，Flags 是 RKG_SUB_F_PRESENT_BLT。
//     用户态的回调没有可置的提交标志（D3DDDICB_SUBMITCOMMANDTOHWQUEUEFLAGS 只有保留位）[SDK: um/d3dumddi.h]，
//     所以 Present 一类的位只能来自运行时；带 RKG_SUB_F_PRESENT_BLT 而没有这类位的提交拒绝。
// "Present 一类的位"与普通提交路径分包时用的同一组（ddi.c 的 RkgSubmitUser）：Present、RedirectedPresent、Flip、
// FlipWithNoWait [SDK: shared/d3dkmddi.h 的 DXGK_SUBMITCOMMANDFLAGS]。开发板实测运行时的呈现提交是 Flags.Value 0x2（Present）。
#define RKG_HWQ_SUB_PRIV_BYTES 56u   // RKG_SUB_PRIV 头 16 B + 一个 RKG_SUB_QUEUE 项 40 B
#define RKG_HWQ_SUB_FLUSH_MASK 0x7F000000u   // LatestFlush 的 bit24..30 保留给 cache flush id
#define RKG_HWQ_SUB_ARG_PRESENT_MASK 0x36u   // DXGK_SUBMITCOMMANDFLAGS 的 bit1 Present、bit2 RedirectedPresent、bit4 Flip、bit5 FlipWithNoWait

#define RKG_HWQ_SUB_A_ACCEPT 0u   // 收：建作业、入该队列的待发链
#define RKG_HWQ_SUB_A_REJECT 1u   // 拒：Reason 写明原因

#define RKG_HWQ_SUB_R_OK          0u    // 收时无原因
#define RKG_HWQ_SUB_R_DMA_ZERO    1u    // DmaBufferSize = 0（本单一律拒绝；硬件队列有没有空提交未查到，见 hwq-submit 文档）
#define RKG_HWQ_SUB_R_DMA_ALIGN   2u    // DmaBufferVirtualAddress 未 64 字节对齐
#define RKG_HWQ_SUB_R_DMA_SIZE    3u    // DmaBufferSize 不是 8 的倍数
#define RKG_HWQ_SUB_R_PRIV_SHORT  4u    // 私有数据长度不是 0，也装不下头 + 一个子队列项
#define RKG_HWQ_SUB_R_PRIV_FIELDS 5u    // Magic / Version / Flags 不合格（Flags 只许 0 或 RKG_SUB_F_PRESENT_BLT）
#define RKG_HWQ_SUB_R_PRIV_QUEUE  6u    // 私有数据的 QueueCount 不是 1
#define RKG_HWQ_SUB_R_PRIV_STREAM 7u    // 私有数据的 StreamAddr / StreamSize 与 DDI 入参对不上（规则见上）
#define RKG_HWQ_SUB_R_PRIV_FLUSH  8u    // LatestFlush 的 bit24..30 非 0
#define RKG_HWQ_SUB_R_FENCE_VA    9u    // 进度栅栏的内核 CPU VA 为空或未 8 字节对齐
#define RKG_HWQ_SUB_R_FENCE_ID   10u    // 进度栅栏号为 0（写 0 不推进任何提交）
#define RKG_HWQ_SUB_R_PRIV_PRESENT 11u  // 私有数据带 RKG_SUB_F_PRESENT_BLT，入参 Flags 却没有 Present 一类的位
#define RKG_HWQ_SUB_R_COUNT      12u    // 原因值的个数（限频计数按原因分槽）

typedef struct _RKG_HWQ_SUB_PLAN {
  uint32_t Action;       // RKG_HWQ_SUB_A_*
  uint32_t Reason;       // RKG_HWQ_SUB_R_*
  uint32_t LatestFlush;  // 用户态给的 cache flush id（私有数据为 0 时取 0；0 的作业在挂进待发链时由内核代取）
  uint32_t Flags;        // 私有数据的 Flags：0 = 用户态提交，RKG_SUB_F_PRESENT_BLT = 内核写的呈现记录
  uint32_t Reserved;
  uint64_t StreamAddr;   // 收下时作业执行的命令流（没有私有数据时 = DMA 缓冲）；拒绝时 0
  uint64_t StreamSize;
} RKG_HWQ_SUB_PLAN;

// 判定的全部入参，按 DXGKARG_SUBMITCOMMANDTOHWQUEUE 与私有数据头的原值填。
typedef struct _RKG_HWQ_SUB_INPUT {
  uint32_t SubmitFlags;       // 入参 Flags.Value（DXGK_SUBMITCOMMANDFLAGS）
  uint32_t PrivLen;           // DmaBufferPrivateDataSize；私有数据指针为空时填 0
  uint64_t DmaVa;             // DmaBufferVirtualAddress
  uint64_t DmaSize;           // DmaBufferSize
  uint32_t PrivMagic;         // 以下六项取私有数据的 RKG_SUB_PRIV 头与第一个子队列项
  uint32_t PrivVersion;
  uint32_t PrivFlags;
  uint32_t PrivQueueCount;
  uint64_t PrivStreamAddr;
  uint64_t PrivStreamSize;
  uint32_t PrivLatestFlush;
  uint32_t Reserved;          // 填 0
  uint64_t FenceCpuVa;        // HwQueueProgressFenceCpuVa
  uint64_t FenceId;           // HwQueueProgressFenceId
} RKG_HWQ_SUB_INPUT;

// 判定顺序：DMA 三样 → 私有数据（有四档长度；Flags 按来源分两档）→ 进度栅栏两样。私有数据长度为 0 时跳过字段核对，
// LatestFlush 取 0。两种私有数据都只许一个子队列项、LatestFlush 的保留位为 0；区别在 Flags 与命令流：用户态提交
// Flags 只许 0，流与 DMA 入参一致；RKG_SUB_F_PRESENT_BLT 只在入参带 Present 一类的位时收，流 64 字节对齐、长度非 0
// 且是 8 的倍数、从 DMA 缓冲之内起到 DMA 缓冲末尾止，Out->Flags 带出这一位。
// 返回 Out->Reason，Out 或 In 为空时返回 RKG_HWQ_SUB_R_OK。
uint32_t RkgHwqSubmitCheck(const RKG_HWQ_SUB_INPUT *In, RKG_HWQ_SUB_PLAN *Out);
// 不带入参 Flags 的写法（按 Flags.Value = 0 判，即只收用户态提交的规则）。返回 Out->Reason，Out 为空时回
// RKG_HWQ_SUB_R_OK。
uint32_t RkgHwqSubmitPlan(uint64_t DmaVa, uint64_t DmaSize, uint32_t PrivLen, uint32_t PrivMagic, uint32_t PrivVersion,
                          uint32_t PrivFlags, uint32_t PrivQueueCount, uint64_t PrivStreamAddr, uint64_t PrivStreamSize,
                          uint32_t PrivLatestFlush, uint64_t FenceCpuVa, uint64_t FenceId, RKG_HWQ_SUB_PLAN *Out);
// 上面那个原因值的英文名，拒绝日志用；不认识的值回 "?"。
const char *RkgHwqSubReasonName(uint32_t Reason);

// 提交入队路由（调度线程在 SchedLock 下按它决定）。组还能收活且队列号还在 → 进该队列的待发链；否则当场作废，
// 进度栅栏仍然按序推进（系统按它判完成，卡住就是 TDR）。
#define RKG_HWQ_ROUTE_PENDING 0u
#define RKG_HWQ_ROUTE_CANCEL  1u
uint32_t RkgHwqSubmitRoute(uint32_t GroupCanAccept, uint32_t QueueAlive);

// 当场作废一类的细分（调度线程排空 RKG_HWQ.Subs 时，对路由判 CANCEL 的作业调用）。组带"待作废"标记（作业超时
// 杀组、系统还没作废它的硬件上下文）时单独一类：提交仍然带错完成，日志写明是在等系统作废；不带时是现行一类。
// GroupCanAccept 与 QueueAlive 是路由的现场取值，只在路由已判 CANCEL 时才有意义（两个都成立时路由返回 PENDING，
// 到不了这里）。
#define RKG_HWQ_CANCEL_PLAIN     0u   // 现行一类：按组状态带错完成（复位定的错误或 STATUS_CANCELLED）
#define RKG_HWQ_CANCEL_WAIT_CTX 1u   // 组带"待作废"标记：等系统作废它的硬件上下文
uint32_t RkgHwqCancelClass(uint32_t GroupCanAccept, uint32_t QueueAlive, uint32_t PendingInvalidate);

// 写环之前的环空间判定（调度线程在 SchedLock 下、写环之前调用）。软件调度的作业与硬件队列的作业都由 submit.c 的
// RkgQueuePushLocked 写环，两种作业都按本函数判定。Insert 是插入点，Extract 是固件写在该 CS 环输出页里的取出点
// （CS 正在执行的指令位置，会落在作业中间），两者都是单调递增的字节偏移，写环时才按环长取模。
// 规则：写入这个作业后，"插入点 − 取出点所在作业的起点"必须严格小于环长。固件把取出点所在的整个作业计入占用：
// 这个差值等于环长时，写门铃寄存器后该 CS 报 CS_FATAL 0x40（CS_CONFIG_FAULT）。开发板实测（4 KiB 环、每作业 128 字节）：
// 出错前的状态都是插入点 − 作业起点 = 0x1000，例如插入点 0x1080、取出点 0xA8（作业起点 0x80）；差值为 0xF80 时
// 没有出错。因此任何时刻环上最多有"环长 ÷ 作业长度 − 1"个作业（含取出点所在的那个），4 KiB 环是 31 个；
// 其余作业留在待发链上，等完成扫描或完成中断叫醒调度线程、取出点前进之后再写。
// 约束：作业起点按 Extract 向下取整到 JobBytes 的倍数换算，前提是环上的每个作业都正好是 JobBytes 字节、起点都是
// JobBytes 的倍数（插入点从 0 起，每写一个作业加 JobBytes，空流标记不移动插入点）。插入点不是 JobBytes 的倍数时
// 这个前提已经不成立，判 BAD_ALIGN、不写环。作业长度改为可变时，要改为按未完成表里覆盖取出点的作业的 RingStart
// 换算，不能再取整。
#define RKG_HWQ_RING_WRITE       0u   // 写环
#define RKG_HWQ_RING_FULL        1u   // 写入后"插入点 − 作业起点"会达到环长：作业留在待发链上
#define RKG_HWQ_RING_BAD_EXTRACT 2u   // 取出点大于插入点（不应出现）：不写环
#define RKG_HWQ_RING_BAD_USED    3u   // 插入点 − 取出点已经超过环长（不应出现）：不写环
#define RKG_HWQ_RING_BAD_SIZE    4u   // 环长为 0 或不是 2 的幂，或作业长度为 0、不小于环长：不写环
#define RKG_HWQ_RING_BAD_ALIGN   5u   // 插入点不是作业长度的倍数（不应出现）：作业起点无法换算，不写环
uint32_t RkgHwqRingPlan(uint64_t RingSize, uint64_t Insert, uint64_t Extract, uint64_t JobBytes);
// 取出点所在作业的起点：Extract 向下取整到 JobBytes 的倍数（约束同上）。JobBytes 为 0 时原样返回 Extract。
uint64_t RkgHwqRingJobStart(uint64_t Extract, uint64_t JobBytes);
// 上面那个判定结果的英文说明，日志用；不认识的值回 "?"。
const char *RkgHwqRingPlanName(uint32_t Plan);

// ---- 跨组按提交号写环（诊断开关 Parameters\CrossGroupOrder，缺省关） ---------------------------------------------
// 系统的调度器按"一个节点上的包依次执行"安排同步：后交的包开始时，先交的包已经做完。本驱动把每个 WDDM 上下文映射成
// 一个 CSG 组，几个组同时在不同的槽上执行，后交的包可以与别的组先交的包同时执行（退役表只保证完成按序上报）。
// 开关打开时，WDDM 作业写环之前从退役表头往后看，直到本作业所属提交自己的那一项：其间有一项属于别的组、还没完成，
// 本作业就留在待发链上（同一队列后面的作业也不越过），那一项完成之后的下一轮推入再判。同一组的项、已完成、仍留在表里等弹出的
// 项、分页包与空包登记的项都不挡；被抢占保留的项不在退役表里，也不挡。提交号是 32 位、可能回绕，先后按差值的符号判，
// 看到提交号不小于本作业的项就停。调用方（submit.c 的 RkgOrderGateHoldsLocked）在 SchedLock 下、短取 RetireLock 逐项
// 调用；空流标记与硬件队列的作业不判。
#define RKG_ORDER_NEXT    0u   // 这一项不挡，看下一项
#define RKG_ORDER_CLEAR   1u   // 到了本提交自己的项（或提交号不更小的项）：可以写环
#define RKG_ORDER_BLOCKED 2u   // 一项提交号更小、属于别的组、还没完成：本作业留在待发链上
uint32_t RkgOrderGateStep(uint32_t EntryFence, uint32_t JobFence, uint32_t IsOwnEntry, int32_t Remaining,
                          uint32_t Paging, uint32_t SameGroup);

// ---- 作业回收的归属（整卡复位与调度线程排空之间） ----------------------------------------------------------
// 一个作业同一时刻只挂在一条链表上。归属（render.h 的 RKG_JOB.Owner）决定谁可以回收它；回收对每个作业只做一次，
// 回收时若作业还在链表上，由回收路径摘这一次：
//   QUEUE：组的待发链 / 未完成作业链（Queue->Pending / Queue->InFlight），摘取都在 SchedLock 下；
//   HWQ  ：硬件队列的待发表（RKG_HWQ.Subs），提交路径在 SubLock 下挂，只有排空 / 拆队列能在 SubLock 下摘；
//   BATCH：排空或拆除路径已经把它摘到自己的本地批，链表上不再有它；
//   NONE ：不在任何链表上（从未挂链，或已经回收）。回收之后停在这里，任何路径都不得再摘它。
// 复位第一阶段只回收已经进了组的待发链 / 未完成作业链的作业；还留在 RKG_HWQ.Subs 上的作业归复位后的调度线程排空。
// 两边的作业集合不相交；排空先把作业摘到本地批（BATCH）再按组是否还能收活决定进待发链还是当场带错回收。
#define RKG_HWQ_JOB_NONE   0u   // = RKG_JOB_OWNER_NONE
#define RKG_HWQ_JOB_QUEUE  1u   // = RKG_JOB_OWNER_QUEUE
#define RKG_HWQ_JOB_HWQ    2u   // = RKG_JOB_OWNER_HWQ
#define RKG_HWQ_JOB_BATCH  3u   // = RKG_JOB_OWNER_BATCH

#define RKG_HWQ_RECLAIM_UNLINK  0u   // 还在队列链表上：先摘一次，再回收
#define RKG_HWQ_RECLAIM_FREE    1u   // 已经离开链表（本地批）：直接回收
#define RKG_HWQ_RECLAIM_HELD    2u   // 还挂在硬件队列的待发表上：拒绝，排空先要在 SubLock 下摘下它
#define RKG_HWQ_RECLAIM_ALREADY 3u   // 已经回收过（或从未挂链）：拒绝，不得再摘

typedef struct _RKG_HWQ_RECLAIM_PLAN {
  uint32_t Action;     // RKG_HWQ_RECLAIM_*
  uint32_t NextOwner;  // 判定后的归属（允许回收时恒 RKG_HWQ_JOB_NONE）
} RKG_HWQ_RECLAIM_PLAN;

uint32_t RkgHwqReclaimPlan(uint32_t Owner, RKG_HWQ_RECLAIM_PLAN *Out);
const char *RkgHwqReclaimName(uint32_t Action);

// ---- 复位后"第一次排空"的判定 ---------------------------------------------------------------------------
// 一轮复位用 ResetFromTimeout 记下的 Tdr.T0 作代号：每轮复位不同；重启成功后 Stage 恒为 8，只用 Stage 无法区分
// 第二次及以后的复位。HwSch 关闭、窗口还开着、重启阶段没走完、没有代号或这一轮已经写过时都不写。
#define RKG_HWQ_DRAIN_FIRST_IDLE 0u   // 不写
#define RKG_HWQ_DRAIN_FIRST_LOG  1u   // 这一轮复位的第一次排空：写首行，并把代号记进 OutLoggedT0

uint32_t RkgHwqDrainFirstPlan(uint32_t HwSchActive, uint32_t TdrActive, uint32_t Stage,
                              uint64_t ResetT0, uint64_t LoggedT0, uint64_t *OutLoggedT0);

// 进度栅栏只按序前进：Incoming 大于 Current 时才写，返回 1 并把要写的值放进 Out；否则返回 0（乱序或重复完成）。
// Current 取栅栏内存里当前的值，所以乱序完成时小的值不会盖掉大的值。
uint32_t RkgHwqProgressAdvance(uint64_t Current, uint64_t Incoming, uint64_t *Out);

// 栅栏内存当前值的三档含义（判定规则与 RkgHwqProgressAdvance 同一条比较，只多分出一档）。
// 进度栅栏这块内存在有组队列上由 GPU 写、在无组队列上由 CPU 写，系统也写它：替已交出的提交写完成值，作废硬件上下文
// 时写全 1 的哨兵。驱动只写系统给过的值、只增不减，所以内存里出现比驱动写过的更大的值或全 1，都不是驱动倒退写回，
// 而是别人的写入；把它当成"我们这一笔已完成"会得出相反的结论（开发板实测：系统队列栅栏内存比驱动写过、系统提交过的
// 最大值大 136，另一块已被作废的栅栏停在 18446744073709551615 上写不进）。
#define RKG_HWQ_FENCE_RAISE      0u   // 内存值更小：这一次要写的值更大，写
#define RKG_HWQ_FENCE_AHEAD      1u   // 内存值已更大（系统替它写过）：不写，且不能据此断定这一笔已完成
#define RKG_HWQ_FENCE_SATURATED  2u   // 全 1：系统作废上下文时写的哨兵（或内存被复用），此后再也写不进
uint32_t RkgHwqFenceState(uint64_t Current, uint64_t Incoming);

// 系统栅栏内存的写法（进度栅栏与写栅栏记录共用）：读当前值，按 RkgHwqProgressAdvance 判要不要写，再以比较交换写；
// 读与写之间别人（系统的 VidSchiSimulateProgressFenceCompletion）写入了别的值时交换失败，重读后再判，不把栅栏写回
// 小值。读写经回调，内核传 InterlockedCompareExchange64 的两种用法，主机单测传模拟并发写入的回调。
// Read 回栅栏当前值；Cas 在栅栏等于 Expect 时写 Write，回交换之前的值。返回 1 = 写了；返回 0 = 当前值已不小于 Value。
// *Before 带回最后一次读到的值。回调为空时返回 0、*Before 为 0。
typedef uint64_t RKG_HWQ_FENCE_READ_FN(void *Ctx);
typedef uint64_t RKG_HWQ_FENCE_CAS_FN(void *Ctx, uint64_t Write, uint64_t Expect);
uint32_t RkgHwqFenceRaiseWith(void *Ctx, RKG_HWQ_FENCE_READ_FN *Read, RKG_HWQ_FENCE_CAS_FN *Cas, uint64_t Value,
                              uint64_t *Before);

// ---- 槽调度（关硬件调度时）的两个纯判定：调度线程轮末的日志落盘方式、未绑槽作业的看护 -----------------------------------
// 轮末落盘：调度线程不做文件 I/O。写穿文件的一次写入加刷盘用时没有上限（开发板实测每次约 5 ms），调度线程等待期间
// 不能绑槽、不能处理抢占；落盘线程在跑时只叫醒它（KICK），落盘线程还没建
// （驱动加载后的头 10 秒）时才在调度线程里同步写（SYNC）。有 'W' / 'E' 行时不等限速。
#define RKG_SCHED_PERSIST_NONE  0u   // 没有新内容，也没有被限速挡下的内容
#define RKG_SCHED_PERSIST_DEFER 1u   // 被限速挡下：记下到期时刻，到期时再判
#define RKG_SCHED_PERSIST_KICK  2u   // 叫醒落盘线程（GpuLogPersistAsync），调度线程不访问文件
#define RKG_SCHED_PERSIST_SYNC  3u   // 落盘线程不在：调度线程同步写已打开的文件（GpuLogPersistIfOpen）

typedef struct _RKG_SCHED_PERSIST_IN {
  uint64_t Now;           // GpuNow100ns
  uint64_t Last;          // 上一次落盘或叫醒落盘线程的时刻
  uint64_t PeriodTicks;   // 限速周期（100 ns）
  uint32_t NewData;       // 1 = 环里有上一次之后的新内容
  uint32_t Deferred;      // 1 = 之前有被限速挡下的内容
  uint32_t Warn;          // 1 = 新内容里有 'W' / 'E' 行
  uint32_t ThreadRunning; // 1 = 落盘线程在跑
} RKG_SCHED_PERSIST_IN;

// 返回 RKG_SCHED_PERSIST_*；In 为空时返回 NONE。
uint32_t RkgSchedPersistPlan(const RKG_SCHED_PERSIST_IN *In);

// 未绑槽作业的看护：作业进了不在槽上的组以后，最迟 RKG_BIND_WATCH_MS 叫醒调度线程一次，不依赖下一次提交或中断；
// 同一次等待超限时写一行（组、已等时长、空闲槽数、调度线程最近一次醒来的时刻与原因、正在做的步骤）。定时器 DPC
// 只读发布值，判定在这里。引擎不在可绑槽的状态（不是 READY、已判死、整卡 TDR 进行中）时不写、不叫醒、不再布置：恢复后
// 调度线程下一次 BindWaiting 重新发布并布置。
#define RKG_BIND_WATCH_MS 500u

typedef struct _RKG_BIND_WATCH_IN {
  uint64_t Now;          // GpuNow100ns
  uint64_t Since;        // 等得最久的未绑槽组开始等的时刻（0 = 没有组在等）
  uint64_t Logged;       // 已经写过行的那一次等待的起点
  uint64_t LimitTicks;   // RKG_BIND_WATCH_MS 换成 100 ns
  uint32_t EngineReady;  // 1 = 引擎 READY、没判死、不在整卡 TDR 中（Tdr.Active = 0）
} RKG_BIND_WATCH_IN;

typedef struct _RKG_BIND_WATCH_PLAN {
  uint64_t WaitedTicks;  // 已等的时长（100 ns）
  uint64_t RearmTicks;   // Rearm = 1 时再布置的相对时长（100 ns，至少 1 ms）
  uint32_t Log;          // 1 = 写一行（这一次等待第一次超限）
  uint32_t Wake;         // 1 = 叫醒调度线程
  uint32_t Rearm;        // 1 = 再布置定时器
} RKG_BIND_WATCH_PLAN;

// 返回 Out->Wake；In 为空时返回 0（Out 清零）。
uint32_t RkgBindWatchPlan(const RKG_BIND_WATCH_IN *In, RKG_BIND_WATCH_PLAN *Out);

// ---- 调度线程的停顿计时（A7.5：3.3 s 的停顿从传闻变成可读的一行） ---------------------------------------------
// 一轮从醒来（KeWaitForMultipleObjects 返回）算到轮末落盘返回之后，落盘这一步也计在内——开发板上测到的 3.3 s 停顿就
// 发生在它里面，调度线程停住期间刚换出的组拿不到槽，随后系统按超时复位引擎。超过 RKG_SCHED_STALL_MS 的一轮写一行 'W'，
// 写本轮时长、醒来比等待到期晚了多少、卡得最久的那一步与它的用时、这一轮的唤醒原因位。同量级的慢轮按
// RKG_SCHED_STALL_LOG_MS 限速，更长的一轮（新纪录）不受限速。
#define RKG_SCHED_STALL_MS      500u    // 一轮的上限；超过就写行（开发板现场 3.3 s，看门狗 ping 与抢占因此各晚 1 s 以上）
#define RKG_SCHED_STALL_LOG_MS  10000u  // 同样量级的慢轮最多每 10 s 写一行（更长的一轮立刻写）

typedef struct _RKG_SCHED_STALL_IN {
  uint64_t Now;            // GpuNow100ns
  uint64_t WokeAt;         // 本轮醒来的时刻
  uint64_t WakeDue;        // 本轮等待的到期时刻；醒来早于它（有事件）时不算迟到
  uint64_t LastLogAt;      // 上一次写停顿行的时刻（0 = 还没写过）
  uint64_t RecordTicks;    // 已经写过的最长一轮（0 = 还没写过；更长的一轮不受限速）
  uint64_t LimitTicks;     // RKG_SCHED_STALL_MS 换成 100 ns
  uint64_t LogPeriodTicks; // RKG_SCHED_STALL_LOG_MS 换成 100 ns
} RKG_SCHED_STALL_IN;

typedef struct _RKG_SCHED_STALL_PLAN {
  uint64_t ElapsedTicks;   // 本轮从醒来到现在（100 ns）
  uint64_t LateTicks;      // 醒来比等待到期晚了多少（> 0 说明线程本身没在跑，不是某一步慢）
  uint32_t Slow;           // 1 = 超过上限（计数用，限速只挡日志）
  uint32_t Log;            // 1 = 写这一行
} RKG_SCHED_STALL_PLAN;

// 返回 Out->Log；In 为空时返回 0（Out 清零）。
uint32_t RkgSchedStallPlan(const RKG_SCHED_STALL_IN *In, RKG_SCHED_STALL_PLAN *Out);

// ---- 完成与故障的上报（纯判定，实体在 hwq_calc.c；中断走 report.c 的同步例程） ------------------------------
// 页错误归属：软件调度的包仍然报 DMA_PAGE_FAULTED（DmaPageFaulted，载提交 fence）；硬件调度下报
// HWQUEUE_PAGE_FAULTED（HwQueuePageFaulted，载进度栅栏号与运行时队列句柄）[SDK: shared/d3dkmddi.h]。
// 进度值与队列句柄都找到时载队列句柄；只找到组的硬件上下文时载硬件上下文并置 DXGK_PAGE_FAULT_HW_CONTEXT_VALID；
// 两样都没有时不报（系统在那个 DPC 里没有可归属的对象就判 0x119 子类型 0xD，见 docs/kmd/recovery/page-faults/design.md）。
#define RKG_HWQ_FAULT_DMA     0u   // 软件调度的上下文：原中断与字段都不变
#define RKG_HWQ_FAULT_HWQUEUE 1u   // 硬件调度下的页错误：HWQUEUE_PAGE_FAULTED

typedef struct _RKG_HWQ_FAULT_PLAN {
  uint32_t Kind;           // RKG_HWQ_FAULT_*
  uint32_t FenceInvalid;   // 1 = 置 DXGK_PAGE_FAULT_FENCE_INVALID（进度值或队列句柄没找到）
  uint32_t HwContextValid; // 1 = 置 DXGK_PAGE_FAULT_HW_CONTEXT_VALID，联合体里放 HwContext
  uint32_t Report;         // 1 = 交给系统；0 = 没有能归属的对象，报出去就是 0x119/0xD，只记日志
  uint64_t Progress;       // FaultedFenceId（硬件队列的进度值，64 位；0 = 没找到）
  uint64_t RtHandle;       // 运行时硬件队列句柄（建队列时的 hHwQueue 入参；必须是本设备启动后为这个进程交来的那个；0 = 没有）
  uint64_t HwContext;      // 组的运行时硬件上下文句柄（DXGKARG_CREATEHWCONTEXT 的入参；0 = 没有）
} RKG_HWQ_FAULT_PLAN;

// FoundHwJob：1 = 上报前核对到肇事作业是硬件队列的作业。Progress 与 RtHandle 都在时载队列句柄；缺一样则
// 置 FENCE_INVALID，有 HwContext 时载硬件上下文（HW_CONTEXT_VALID），没有时 Report = 0 不报。
// “在”还包括句柄本身是系统在本设备启动之后为这个进程交来的那一个（RkgHwqRtHandleLive，判定在 RkgHwqFaultAttribute）：
// 系统在那个 DPC 里按句柄找自己的队列对象，认不得的句柄读到空对象就是 0xD1（开发板转储：
// 载荷只带句柄 FFFF A60B 1C3D BB60、没有 FENCE_INVALID，dxgmms2 经空指针读地址 0x28 蓝屏）。
// HwSchActive：1 = 已声明硬件调度。此时发生在任务组 VM 上的页错误一律报 HWQUEUE_PAGE_FAULTED：系统在硬件调度下
// 把页错误都交给 VidSchiProcessHwQueuePageFaultedDpc，报 DMA_PAGE_FAULTED 它也没有可归属的对象。
// 返回 Out->Kind，Out 为空时返回 DMA。
uint32_t RkgHwqFaultPlan(uint32_t FoundHwJob, uint64_t Progress, uint64_t RtHandle, uint32_t HwSchActive,
                         uint64_t HwContext, RKG_HWQ_FAULT_PLAN *Out);

// DXGK_PAGE_FAULT_FLAGS 的位，与 SDK 同值（[SDK: shared/d3dkmdt.h]；submit.c 用 C_ASSERT 核对）。
// 主机单测不含 SDK 头，所以这里另给一份。
#define RKG_PF_WRITE                  0x01u
#define RKG_PF_FENCE_INVALID          0x02u
#define RKG_PF_ADAPTER_RESET_REQUIRED 0x04u
#define RKG_PF_ENGINE_RESET_REQUIRED  0x08u
#define RKG_PF_FATAL_HARDWARE_ERROR   0x10u
#define RKG_PF_HW_CONTEXT_VALID       0x40u
#define RKG_PF_PROCESS_HANDLE_VALID   0x80u

// 软件调度下一条 DMA_PAGE_FAULTED 的标志位与发不发（实体在 hwq_calc.c）。
// 系统的处理（dxgmms2 10.0.26100.9444 的反汇编，开发板转储里的同一版本）：
//  - VidSchDdiNotifyInterruptWorker 收到 DMA_PAGE_FAULTED 时，PageFaultFlags 带 FENCE_INVALID 就不按 DMA 包处理，
//    把载荷搬进一条 HWQUEUE_PAGE_FAULTED 的 DPC 记录（FaultedProcessHandle 落在联合体那一槽），与是否开硬件调度无关；
//  - VidSchiProcessHwQueuePageFaultedDpc 对带 FENCE_INVALID 的记录，HW_CONTEXT_VALID 与两个复位位都不带时记
//    0x119（VIDEO_SCHEDULER_INTERNAL_ERROR）子类型 0xD（Driver Verifier 开着时即蓝屏）；PROCESS_HANDLE_VALID 不进判定。
// 软件调度没有硬件上下文可载；为一个没有作业可归属的页错误请求引擎或整卡复位又会连带别的进程。所以找不到肇事作业时
// 不发通知（Report = 0），出错的组已由驱动自己判 FATAL_FAULT 终止；Flags 仍按"本来要报的"填，供日志写出。
// FenceValid：1 = 未完成表里找到了肇事作业的提交 fence。Write：1 = 故障状态的访问类型是写。返回 Out->Report。
typedef struct _RKG_DMA_FAULT_PLAN {
  uint32_t Flags;          // RKG_PF_* 的组合（= DmaPageFaulted.PageFaultFlags）
  uint32_t Report;         // 1 = 发 DMA_PAGE_FAULTED；0 = 不发，只记日志
} RKG_DMA_FAULT_PLAN;

uint32_t RkgDmaFaultPlan(uint32_t FenceValid, uint32_t Write, RKG_DMA_FAULT_PLAN *Out);

// 页错误的肇事作业（软件调度与硬件队列共用一份判定，实体在 hwq_calc.c）。候选是故障 VM 上在槽 ACTIVE 组的每个
// 队列各一项；Rank 写明这一项凭什么被认作该队列的肇事作业，按 panthor 的做法排先后：
//  - CSFAULT：CS_FAULT 事件按"作业的环区间覆盖该 CS 的取出点"给它标了错 [参考: ref/linux/panthor/panthor_sched.c:1521-1555]；
//  - EXTRACT：没有 CS_FAULT 事件，但读得到取出点，取出点落在这个作业的环区间里（同一判定）；
//  - HEAD：两样都没有时，panthor 判该组全部队列出错 [参考: ref/linux/panthor/panthor_sched.c:2135-2144]，取未完成表头。
// 挑法：Rank 高的优先；同一 Rank 里两项都是软件调度的作业时取提交 fence 早的（回绕安全比较），其余按候选顺序取前一项。
// 硬件队列的进度值属于各自的队列，不同队列之间不可比，因此不按进度值比。
#define RKG_FAULT_RANK_HEAD     0u
#define RKG_FAULT_RANK_EXTRACT  1u
#define RKG_FAULT_RANK_CSFAULT  2u
#define RKG_FAULT_CAND_MAX      64u   // 最多 8 个槽 × 每组 8 个 CS

typedef struct _RKG_FAULT_CAND {
  uint32_t Rank;          // RKG_FAULT_RANK_*
  uint32_t HwJob;         // 1 = 硬件队列的作业（运行时队列句柄非 0），0 = 软件调度的作业
  uint32_t FenceId;       // 软件调度作业的 SubmissionFenceId（HwJob = 1 时不看）
  uint64_t Progress;      // 硬件队列作业的进度值（HwJob = 0 时不看）
  uint64_t RtHandle;      // 硬件队列作业的运行时队列句柄（HwJob = 0 时不看）
} RKG_FAULT_CAND;

// 回挑中候选的下标；Count 为 0、Cands 为空时返回 Count（没有肇事作业）。
uint32_t RkgFaultCulpritPick(const RKG_FAULT_CAND *Cands, uint32_t Count);

// 归属的来源，按优先级排列（数字就是优先级，0 = 一个都没有）。
#define RKG_HWQ_FAULT_SRC_NONE     0u   // 两样都没有：不报，只记日志
#define RKG_HWQ_FAULT_SRC_JOB      1u   // 肇事作业是硬件队列的作业（RkgFaultCulpritPick 挑中的那一笔）
#define RKG_HWQ_FAULT_SRC_HWCTX    2u   // 组的运行时硬件上下文（说不出肇事作业时的最后手段）

// 页错误的归属来源：肇事作业（Job*，由 CS 故障事件或取出点定下）→ 组的硬件上下文（HwContext）。
typedef struct _RKG_HWQ_FAULT_SRC {
  uint32_t HwSchActive;       // 1 = 已声明硬件调度
  uint32_t JobValid;          // 1 = 肇事作业是硬件队列的作业
  uint32_t JobRtLive;         // 1 = 那一笔的运行时队列句柄本设备启动后为这个进程交来过（RkgHwqRtHandleLive）
  uint64_t JobProgress;       // 那一笔的进度值
  uint64_t JobRtHandle;       // 那一笔的运行时队列句柄
  uint64_t HwContext;         // 组的运行时硬件上下文句柄（0 = 没有）
} RKG_HWQ_FAULT_SRC;

// 按 RKG_HWQ_FAULT_SRC 的优先级挑来源并填载荷（实体在 hwq_calc.c）。挑中的来源写进 *Source（RKG_HWQ_FAULT_SRC_*，
// 可以为空）。肇事作业的三样（进度值、队列句柄、句柄是本设备启动后为这个进程交来的那一个）齐了才算一条来源，缺一样就降一级：
// 报一半的载荷系统判 0x119 子类型 0xD，报一个系统认不得的句柄 dxgmms2 在那个 DPC 里解不出队列对象、读空指针蓝屏 0xD1。
// 返回 Out->Kind，Out 为空时返回 DMA；Out 为空或没有可用来源时 *Source 为 NONE。
uint32_t RkgHwqFaultAttribute(const RKG_HWQ_FAULT_SRC *In, RKG_HWQ_FAULT_PLAN *Out, uint32_t *Source);

// 看门狗判超时要报 GPU_ENGINE_TIMEOUT（节点 0、引擎 0）：只在已声明硬件调度、本次由"没判死"变成"已判死"、
// 且原因是固件 ping 超时时报一次（原因 2..6 是硬件 ack 超时，由 VidSch 的 TDR 接手）。返回 1 = 报。
uint32_t RkgHwqTimeoutPlan(uint32_t HwSchActive, uint32_t FaultedBefore, uint32_t FaultedAfter,
                           uint32_t FaultReason, uint32_t PingReason);

// 注入故障（ENGINE_CTL op 4）要不要立刻报 GPU_ENGINE_TIMEOUT：与看门狗共用同一条"只报 ping 超时"的规则
// （RkgHwqTimeoutPlan，FaultedAfter 固定取 1——注入只对 READY 引擎，RkgResetRequest 恒置判死）。
// 报了之后系统何时调 ResetHwEngine 由系统决定，WDK 没有写时限。开发板实测：不报时判死到复位等了 29 s；报了之后
// GPU_ENGINE_TIMEOUT 到 ResetHwEngine 一次等了 36.7 s。返回 1 = 报。
uint32_t RkgHwqInjectReportPlan(uint32_t HwSchActive, uint32_t FaultedBefore, uint32_t FaultReason, uint32_t PingReason);

// 硬件调度下杀组时置不置"待作废"标记、报不报 GPU_ENGINE_TIMEOUT（killplan.h 的 RkgKillReportPlan 对要让应用知道的
// 杀组原因调它；判定在杀组函数里，上报在放锁之后补）。
// 硬件调度下系统不自己判单个组的超时（开发板实测：组 4185 被杀之后 75 s 里没有 tdr、没有 ResetHwEngine、没有设备
// 移除，约 3480 笔后续提交被当场写栅栏丢弃），让应用收到设备移除的路只有 GPU_ENGINE_TIMEOUT → ResetHwEngine →
// DxgkCbInvalidateHwContext [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]，所以组带硬件上下文、还没标记时报一次；
// 已标记时不再报（标记还没被作废清掉时系统已经收到过上报）；组没有硬件上下文（没有可作废的对象）时不标记不报，
// 留一行原因。硬件调度关时返回 KEEP（软件调度的通道由 RkgKillReportPlan 另判）。
#define RKG_HWQ_JOBTO_KEEP        0u   // 按现有规则：不标记不报
#define RKG_HWQ_JOBTO_KEEP_NOCTX  1u   // 按现有规则不报，但调用方写一行"没有硬件上下文"的原因
#define RKG_HWQ_JOBTO_MARK_REPORT 2u   // 置"待作废"标记并报 GPU_ENGINE_TIMEOUT
uint32_t RkgHwqJobTimeoutPlan(uint32_t HwSchActive, uint32_t HasHwContext, uint32_t AlreadyPending);

// ---- 优先级带与调度属性（纯判定，实体在 hwq_calc.c） ---------------------------------------------------------
// 系统给的四个带与三个 DDI [SDK: shared/d3dkmddi.h 的 DXGKARG_SETUPPRIORITYBANDS、DXGKARG_SETCONTEXTSCHEDULINGPROPERTIES 与
// DXGKDDI_NOTIFYFOCUSPRESENT]（NotifyFocusPresent 不高于 DISPATCH）。
// 本驱动的映射：IDLE → 低档，NORMAL → 中档，FOCUS → 高档，REALTIME → 高档且同档最前。
// 量子与宽限期是 100 ns 单位，换算成毫秒的时间片。
#define RKG_HWQ_BAND_COUNT 4u           // = DXGK_SCHEDULING_PRIORITY_BAND_COUNT（hwq.c 有 C_ASSERT）

#define RKG_HWQ_BAND_IDLE     0u
#define RKG_HWQ_BAND_NORMAL   1u
#define RKG_HWQ_BAND_FOCUS    2u
#define RKG_HWQ_BAND_REALTIME 3u

// 档位取值与 RKG_CTX_PRIO_* 同值（rk3588gpu_wddm.h）；带的映射只用这三档，REALTIME 走高档加"最前"标志。
#define RKG_HWQ_TIER_LOW    0u
#define RKG_HWQ_TIER_MEDIUM 1u
#define RKG_HWQ_TIER_HIGH   2u

// 取槽次序的 rank = 档位 × 2 + 排最前（纯函数）：REALTIME 5、FOCUS 4、MEDIUM 2、LOW 0。绑定扫描从
// RKG_HWQ_GROUP_RANK_COUNT 往下逐级走，上界必须大于最高 rank，否则 REALTIME 组永远等不到槽。
#define RKG_HWQ_GROUP_RANK_COUNT (RKG_HWQ_TIER_HIGH * 2u + 2u)
uint32_t RkgHwqGroupRank(uint32_t Tier, uint32_t FrontMost);

// 固件优先级的重排（纯函数）。有高档在槽时每槽 = 15 − 排在它前面的槽数（档位更高，或同档排最前，或同档同前但槽号更小）；
// 没有高档时用原公式（中档 8..15、低档 0..7，按槽唯一），与没有硬件调度时逐值相同。
// CSG SUSPEND 在等 ack 的槽不参与排名、也不写配置：固件在 CSG 状态转换完成前不确认 ENDPOINT_CONFIG，同一个 req 里
// 同时挂着状态与端点配置时那一笔会一直等到 100 ms 超时、排整卡复位。该组随后在挂起确认路径上解绑，解绑后的重排
// 得到同一组取值，因此不必补发。参考实现同样只给仍在运行列表上的组发端点配置：
// tick_ctx_apply 先排要换出的组、再只对 ctx->groups 里的组发 CSG_ENDPOINT_CONFIG
// [参考: ref/linux/panthor/panthor_sched.c:2273-2325]。
#define RKG_HWQ_REORDER_SLOTS 8u        // = RKG_MAX_CSG_SLOTS（render.h）；group.c 有 C_ASSERT 核对
#define RKG_HWQ_REORDER_OK    0u
#define RKG_HWQ_REORDER_BAD   1u        // Count 不是 1..RKG_HWQ_REORDER_SLOTS，或 Slots 为空

typedef struct _RKG_HWQ_REORDER_SLOT {
  uint32_t Present;      // 1 = 槽上有组
  uint32_t Tier;         // RKG_HWQ_TIER_*（只在没有高档时用于原公式）
  uint32_t Rank;         // RkgHwqGroupRank(档位, 排最前)
  uint32_t SuspPending;  // 1 = 这个槽的 CSG SUSPEND 在等 ack（挂起请求记录在途，suspack.h 的 RkgSuspInFlight）
  uint32_t Cur;          // 组当前的固件优先级（G->FwPrio）
} RKG_HWQ_REORDER_SLOT;

typedef struct _RKG_HWQ_REORDER_PLAN {
  uint8_t  Want[RKG_HWQ_REORDER_SLOTS];   // 每槽的目标值（没有组的槽为 0）
  uint32_t WriteMask;                     // 要改写 ENDPOINT_CONFIG 的槽
  uint32_t DeferredMask;                  // 有组、但 SUSPEND 在等 ack，这次没有写的槽
  uint32_t High;                          // 1 = 参与排名的槽里有高档组
} RKG_HWQ_REORDER_PLAN;

// SkipSlot ≥ 0 表示刚绑槽的组：只算目标值，不写配置（全量编程已经带上终值）。
uint32_t RkgHwqReorderPlan(uint32_t Count, const RKG_HWQ_REORDER_SLOT *Slots, uint32_t ReorderOn,
                           int32_t SkipSlot, RKG_HWQ_REORDER_PLAN *Out);

// ---- 拆硬件队列（DestroyHwQueue 等四个入口共用 hwq.c 的 RkgHwqDestroyOne，纯函数） -------------------------------------
// 返回之前这条队列的作业全部了结，系统随后回收进度栅栏 [参考: ref/linux/panthor/panthor_sched.c:3789-3820]。
// 组在槽且 ACTIVE 时先按 kbase halt_stream_sync 停这个 CS（CS_REQ 置 STOP、翻 doorbell_req、写 CSG 门铃寄存器、等 CS_ACK）
// [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1357-1420]。
//   OFF     组不在槽上执行：这条队列的作业带错退役。
//   STOPPED CS 已停：同上。
//   KILL    硬件不可用或 STOP 不确认：终止所在组，全部作业带错退役。
// 环与接口页什么时候放另由 RkgHwqDestroyKeepBo 判。
#define RKG_HWQ_DESTROY_OFF     0u
#define RKG_HWQ_DESTROY_STOPPED 1u
#define RKG_HWQ_DESTROY_KILL    2u
uint32_t RkgHwqDestroyPlan(uint32_t InSlotActive, uint32_t HwUsable, uint32_t StopAcked);
// 拆掉的这条队列的环与接口页要不要留到组离槽之后再放（返回 1 = 留）。固件按槽上的配置访问它们，所以只有两种情形
// 可以当场放：组不占槽（OnSlot = 0）；组在槽上 ACTIVE 且这个 CS 的 STOP 已确认（InSlotActive 与 StopAcked 都为 1）。
// 其余一律留：STOP 没确认；组占着槽但不是 ACTIVE——组已终止而 TERMINATE 没确认、留在槽上等复位（group.c 的
// RkgGroupKillLocked：内核 BO 只在所属组的 TERMINATE 确认或复位做完、解绑之后释放），这时没有向固件确认过任何
// 停止，固件可能还在读写这条队列的环与接口页。输入取了结之后的现场（杀组可能已把组解绑）。
uint32_t RkgHwqDestroyKeepBo(uint32_t OnSlot, uint32_t InSlotActive, uint32_t StopAcked);
// CS 号的收回：末位缩返回 QueueCount；中间的号废弃（不编程、不推环，环与接口页随组释放），syncobjs 与环指针按号定位，
// 不重排；号不在用或已废弃时不动作。
#define RKG_HWQ_INDEX_NONE   0u
#define RKG_HWQ_INDEX_SHRINK 1u
#define RKG_HWQ_INDEX_RETIRE 2u
uint32_t RkgHwqIndexPlan(uint32_t CsIndex, uint32_t QueueCount, uint32_t Live);
// 拆号之后的 QueueCount：从末位往前，连续的废弃号（DeadMask 的位 i = 第 i 号已废弃，含这一次拆的号）一并收回。
// 建队列只取 QueueCount 这个号（group.c 的 RkgGroupAddHwQueue），留在末尾的废弃号不收回的话，先拆中间、再拆末位的
// 顺序会让号只增不减，反复建拆直到 8 个号用完。末位是在用的号时 QueueCount 不变。
uint32_t RkgHwqQueueCountAfter(uint32_t QueueCount, uint32_t DeadMask);

// 等 CS 状态请求（START、STOP）确认的上限，照 kbase halt_stream_sync 用的 CSF_FIRMWARE_TIMEOUT
// [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1363-1364]：
//  - 周期数取 min(CSF_FIRMWARE_TIMEOUT_CYCLES 7.5e9, CSF_FIRMWARE_PING_TIMEOUT_CYCLES 6e8) = 6e8
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h 的 CSF_FIRMWARE_TIMEOUT_CYCLES 与 CSF_FIRMWARE_PING_TIMEOUT_CYCLES]
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/backend/gpu/mali_kbase_time.c:45-46]；
//  - 周期数除以 GPU 频率（kHz）得毫秒。频率取频率表的最低一档：kbase 取设备树频率表的最低项，没有时取参考频率
//    100000 kHz [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_core_linux.c:3442-3474]
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/backend/gpu/mali_kbase_time.c:215-226、255-293]。
//    本驱动的频率表在 gpuclk.h，最低一档是第一项 198 MHz（主机单测核对两处一致）；
//  - 结果不低于 MAX_TIMEOUT_MS 4500 时取 4500（真实硬件上的封顶）
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h 的 MAX_TIMEOUT_MS]
//    [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/backend/gpu/mali_kbase_time.c:242-248]。
// 198 MHz 时为 3030 ms。kbase 先等 START 时用一份上限，再等 STOP 时重新取一份。
#define RKG_HWQ_FW_TIMEOUT_CYCLES       7500000000ull
#define RKG_HWQ_FW_PING_TIMEOUT_CYCLES  600000000ull
#define RKG_HWQ_FW_TIMEOUT_REF_KHZ      100000u
#define RKG_HWQ_FW_TIMEOUT_MAX_MS       4500u
#define RKG_HWQ_FW_TIMEOUT_LOWEST_KHZ   198000u
// LowestKhz = 0 时按参考频率换算。
uint32_t RkgHwqFwTimeoutMs(uint32_t LowestKhz);

// ---- 调度线程这一轮执不执行无组队列（系统 / GDI 上下文）上暂存的提交（纯函数） ----------------------------------------------
// 无组队列的提交只由 CPU 执行分页命令表或 blt 记录并写系统给的进度栅栏：不写环、不写门铃寄存器、不进退役表。分页记录里的
// AS 刷新与 AS 使能会写寄存器，所以要求引擎 READY 且硬件可用；判死（Faulted）期间固件已被判无响应，不执行。
// 例外是整卡 TDR 的清理期（ResetFromTimeout 返回到 RestartFromTimeout）：GPU 已复位、固件已重载，系统在这一段送分页
// 记录并等它们的进度栅栏推进，不推进就不调 RestartFromTimeout [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/
// display/thread-synchronization-and-tdr.md:26-38]，所以仍然执行（这一段引擎状态是 RESETTING，判死标志要到重启才清）。
// 另一个例外是运行时电源断电期间（Eng->RtpmOff 为 1、引擎 SUSPENDED）：执行，不唤醒 GPU。分页记录在 CPU 上改页表内存；
// 其中的 AS 刷新与 AS 使能经 vm.c 的 RkgVmHwDecide，引擎 SUSPENDED 或 HwOn 为 0 时判 HALTED，只改簿记、不写寄存器
// （与清理期复位失败时同一道保护）；断电期间用户 AS 都已解绑，FLUSH_TLB 走"没有绑 AS"一支。光圈段的 MAP/UNMAP 写 VOP2
// 的页表，blt 记录由 CPU 拷贝，都不经 Mali。内核态提交路径的分页记录在断电期间本来就在 DDI 里当场执行、不唤醒，两条
// 路径由此一致。D3 的挂起（RtpmOff 为 0）照旧不执行。
#define RKG_HWQ_SYSRUN_NO     0u   // 本轮不执行，提交留在各队列的待发表
#define RKG_HWQ_SYSRUN_HW     1u   // 执行

#define RKG_HWQ_SYSRUN_WHY_TDR       0u   // 整卡 TDR 的清理期（Tdr.Active != 0）
#define RKG_HWQ_SYSRUN_WHY_NORMAL    1u   // 引擎 READY、硬件可用
#define RKG_HWQ_SYSRUN_WHY_OFF       2u   // 引擎已停止
#define RKG_HWQ_SYSRUN_WHY_SUSPENDED 3u   // 引擎已挂起（温路径的 D3）
#define RKG_HWQ_SYSRUN_WHY_STATE     4u   // 其它状态：LOST、调度线程慢复位中的 RESETTING
#define RKG_HWQ_SYSRUN_WHY_FAULTED   5u   // 引擎判死、整卡 TDR 还没开始
#define RKG_HWQ_SYSRUN_WHY_HW        6u   // READY 但硬件不可用（没上电、接口没就绪、第 0 段判死硬件）
#define RKG_HWQ_SYSRUN_WHY_RTPM_OFF  7u   // 运行时电源断电期间（RtpmOff 1、SUSPENDED）：执行，不唤醒

// 引擎状态取值（= rk3588gpu_uapi.h 的 RKGPU_ENGINE_*；本文件上半不引用该头，submit.c 用 C_ASSERT 锁住一致）
#define RKG_HWQ_SYSRUN_ENGINE_OFF       0u
#define RKG_HWQ_SYSRUN_ENGINE_READY     1u
#define RKG_HWQ_SYSRUN_ENGINE_SUSPENDED 4u

typedef struct _RKG_HWQ_SYSRUN_IN {
  uint32_t TdrActive;   // Eng->Tdr.Active != 0（开发板实测 1）
  uint32_t EngState;    // Eng->State（清理期开发板实测 RESETTING = 2）
  uint32_t Faulted;     // Eng->Faulted != 0（开发板实测 1）
  uint32_t HwOk;        // RkgSchedHwOk：硬件可用
  uint32_t RtpmOff;     // Eng->RtpmOff != 0：引擎因运行时电源断电而挂起（开发板实测断电期间 1、引擎 4）
} RKG_HWQ_SYSRUN_IN;

typedef struct _RKG_HWQ_SYSRUN_PLAN {
  uint32_t Run;         // RKG_HWQ_SYSRUN_*
  uint32_t Why;         // RKG_HWQ_SYSRUN_WHY_*（日志分类）
} RKG_HWQ_SYSRUN_PLAN;

uint32_t RkgHwqSysRunPlan(const RKG_HWQ_SYSRUN_IN *In, RKG_HWQ_SYSRUN_PLAN *Out);
const char *RkgHwqSysRunWhyName(uint32_t Why);

// ---- 复位窗口里暂存的系统上下文提交执行还是丢弃（纯函数） ------------------------------------------------------------------
// 提交在 ResetFromTimeout 开始之前就暂存（暂存时刻早于 Eng->Tdr.T0）、而栅栏内存已不小于它的值时，系统已在升级整卡
// 复位之前替它完成（VidSchiRundownHardwareContext 用 VidSchiSimulateProgressFenceCompletion 写进度栅栏并完成）：
// 它的分页记录属于已被系统作废的上下文，不再执行。值比较与栅栏写入的 RkgHwqProgressAdvance 同一条（64 位直比，
// 不处理回绕；系统发的进度值起点约 2^32，64 位空间内不会回绕）。
#define RKG_HWQ_SYSSTALE_DROP 0u   // 丢弃：不执行分页记录、不写栅栏、不报中断
#define RKG_HWQ_SYSSTALE_EXEC 1u   // 照现行规则执行；清理期（ResetFromTimeout 返回后）到达的提交恒为这一档
uint32_t RkgHwqSysStalePlan(uint64_t FenceNow, uint64_t SubmitValue, uint32_t ArrivedBeforeReset);

#define RKG_HWQ_RT_LEVEL_MAX  31        // realtimeBandPriorityLevel 的合法上限（0..31）
#define RKG_HWQ_INPROC_MIN   (-7)       // inProcessPriority 的合法范围 -7..+7
#define RKG_HWQ_INPROC_MAX    7
#define RKG_HWQ_SLICE_MAX_MS  1000u     // 量子/宽限期的上限：再长等于关掉轮转（引擎的 TimeSliceMs = 0 时另说）

#define RKG_HWQ_BAND_A_APPLY  0u        // 收：把带与属性写到组上
#define RKG_HWQ_BAND_A_REJECT 1u        // 拒：Reason 写明原因

#define RKG_HWQ_BAND_R_OK   0u          // 收时无原因
#define RKG_HWQ_BAND_R_BAND 1u          // 带号不是 0..3（含 DXGK_SCHEDULING_PRIORITY_BAND_COUNT）

typedef struct _RKG_HWQ_BAND_PLAN {
  uint32_t Action;          // RKG_HWQ_BAND_A_*
  uint32_t Reason;          // RKG_HWQ_BAND_R_*
  uint32_t Band;            // 生效的带（0..3）
  uint32_t Tier;            // 生效的档位（RKG_HWQ_TIER_*）
  uint32_t FrontMost;       // 1 = REALTIME：与 HIGH 同档，但排在同档最前
  uint32_t RtLevel;         // REALTIME 档内的相对优先级（0..31；非 REALTIME 取 0）
  int32_t  InProcPriority;  // 同一进程内的相对优先级（-7..+7）
  uint32_t SliceMs;         // 时间片（毫秒；0 = 引擎关了轮转）
  uint32_t GraceMs;         // 轮转前的最短连续在槽时间（毫秒；0 = 没有宽限）
  uint32_t RtClamped;       // 1 = RtLevel 超出 0..31，已钳到边界
  uint32_t InProcClamped;   // 1 = InProcPriority 超出 -7..+7，已钳到边界
} RKG_HWQ_BAND_PLAN;

// 100 ns → 毫秒的时间片换算（纯函数）：0 取 DefaultMs；其余向上取整，钳在 1..RKG_HWQ_SLICE_MAX_MS。
// 极大值（0xFFFFFFFFFFFFFFFF）不溢出，返回上限。DefaultMs = 0 表示引擎关了轮转，原样返回 0。
uint32_t RkgHwqBandSliceMs(uint64_t Value100ns, uint32_t DefaultMs);
// 带 → 档位与"最前"标志（纯函数）。带号不认识时返回 0，*Tier / *FrontMost 不写。
uint32_t RkgHwqBandTier(uint32_t Band, uint32_t *Tier, uint32_t *FrontMost);
// SetupPriorityBands 的 targetNormalBandPercentage 归一：0..50 原样，之外钳到边界；缺省 10。返回 1 = 钳过。
uint32_t RkgHwqBandTargetPct(uint32_t Value, uint32_t *Out);
// 上下文的调度属性判定。BandQuantum100ns / BandGrace100ns 是 SetupPriorityBands 存下的带缺省值（NULL = 没调过）；
// 量子的优先级：入参非 0 → 用它，否则用带的缺省量子，再否则用 DefaultSliceMs（引擎的 TimeSliceMs）。
// 宽限期取两个字段换算后的较大者；入参 0 时用带的缺省宽限期。返回 Out->Reason，Out 为空时返回 RKG_HWQ_BAND_R_OK。
uint32_t RkgHwqBandPlan(uint32_t Band, int32_t RtLevel, int32_t InProcPriority, uint64_t Quantum,
                        uint64_t GraceSame, uint64_t GraceLower, const uint64_t *BandQuantum100ns,
                        const uint64_t *BandGrace100ns, uint32_t DefaultSliceMs, RKG_HWQ_BAND_PLAN *Out);
// 带与原因值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwqBandName(uint32_t Band);
const char *RkgHwqBandReasonName(uint32_t Reason);

// ---- 上下文挂起恢复（纯判定，实体在 hwq_calc.c；落到组上在 group.c） -------------------------------------------
// SuspendContext 的入参只有一个上下文句柄与系统给的挂起栅栏 [SDK: shared/d3dkmddi.h 的 DXGKARG_SUSPENDCONTEXT]，ResumeContext 只有
// 句柄 [SDK: shared/d3dkmddi.h 的 DXGKARG_RESUMECONTEXT]。系统在 HwSch 下用它们把一个上下文移出运行列表：已挂起返回成功，否则发 CSG
// SUSPEND、返回 STATUS_PENDING，完成时报 DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED（带同一个栅栏）
// [SDK: shared/d3dkmddi.h]。
// 四种现场：组在槽有作业、在槽空闲 → 发 CSG SUSPEND（STATUS_PENDING）；组离槽 → 没有在跑的 CS，直接返回成功并记标记；
// 已挂起（本驱动记过标记）→ 返回成功。已有一笔在等 ack 时再调：返回 STATUS_PENDING，不重复发，完成报先前那笔的栅栏。
#define RKG_HWQ_SUSP_SEND 0u   // 发 CSG SUSPEND，返回 STATUS_PENDING
#define RKG_HWQ_SUSP_DONE 1u   // 不发，返回 STATUS_SUCCESS（离槽 / 已挂起）
#define RKG_HWQ_SUSP_WAIT 2u   // 已有一笔在等 ack，返回 STATUS_PENDING

typedef struct _RKG_HWQ_SUSP_PLAN {
  uint32_t Action;          // RKG_HWQ_SUSP_*
  uint32_t InSlot;          // 组在 CSG 槽上
  uint32_t InFlight;        // 未完成作业数（只进日志：离槽的组冻结时也带未完成作业）
  uint32_t MarkSuspended;   // 1 = 调用方要把"已挂起"标记置上（DONE 且此前未挂起）
  uint32_t ClearResume;     // 1 = 调用方要清掉"挂起完成前已恢复"的意图（SEND 与 WAIT）：这一次调用之后，最近的
                            //     请求是挂起，在途的那笔确认时组要保持挂起。WAIT 时不清的话，挂起、恢复、再挂起
                            //     三次调用落在同一笔 CSG 挂起上，确认时按第二次调用的恢复意图把组放回绑定扫描，
                            //     而完成中断报的是第三次调用的栅栏
} RKG_HWQ_SUSP_PLAN;

// 四种现场定动作。Pending = 已有一笔挂起在等 ack（优先于其余输入：不重复发）。返回 Out->Action；
// Out 为空时仍返回动作，不写。
uint32_t RkgHwqSuspendPlan(uint32_t InSlot, uint32_t InFlight, uint32_t AlreadySuspended, uint32_t Pending,
                           RKG_HWQ_SUSP_PLAN *Out);
// 上面那个动作值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwqSuspendActionName(uint32_t Action);

// 挂起完成中断要不要报、带哪个句柄。SUSPEND_CONTEXT_COMPLETED 的 hContext 由系统在 DIRQL 视为它自己的对象解析：
// 从 hContext 指向的句柄对象取调度器上下文，再由调度器上下文取节点（dxgmms2.sys 10.0.26100.9444 反汇编，函数
// VidSchiProcessIsrSuspendContextCompleted；同一版本的 VidSchiCreateHwContextInternal 把调度器上下文写进运行时句柄
// 对象）。这个对象是 CreateContext / CreateHwContext 入参里系统给的运行时句柄（DXGKARG_CREATECONTEXT.hContext
// 的入参、DXGKARG_CREATEHWCONTEXT.hHwContext 的入参），不是驱动返回给系统的句柄。报驱动句柄时，系统把驱动对象
// 里同一位置存的设备指针当调度器上下文读，在中断级访问非法地址。
#define RKG_HWQ_SUSP_RPT_SEND      0u   // 报，hContext 取运行时句柄
#define RKG_HWQ_SUSP_RPT_DESTROYED 1u   // 上下文已销毁：系统那一侧的句柄对象可能已释放，不报
#define RKG_HWQ_SUSP_RPT_NO_RT     2u   // 没有记下运行时句柄：不报（系统等不到完成，由超时检测收尾）
#define RKG_HWQ_SUSP_RPT_DRIVER    3u   // 运行时句柄与驱动句柄相同，说明取错了句柄：不报

// 判定顺序：已销毁 → 运行时句柄为空 → 运行时句柄等于驱动句柄 → 报。
uint32_t RkgHwqSuspendReportPlan(uint64_t RtHandle, uint64_t DrvHandle, uint32_t Destroyed);
// 上面那个判定值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwqSuspendReportName(uint32_t Plan);

// ---- 引擎复位与恢复（纯判定，实体在 hwq_calc.c；DDI 入口在 hwq.c，核心复用 engreset.c 的 RkgEngineResetRun） ----
// ResetHwEngine（节点 0）[SDK: shared/d3dkmddi.h]：复用单引擎复位——终止出错的组，再对受影响的硬件上下文调
// DxgkCbInvalidateHwContext [SDK: shared/d3dkmddi.h]。旁观者（被牵连、自己没有未完成作业的组）置连带位
// CollateralDamage。ResumeHwEngine [SDK: shared/d3dkmddi.h]：恢复其余上下文的调度；判不过就返回失败，由系统整卡复位。
// 复位、锁序与超时沿用单引擎复位，不另起一套。
// 作废动作的取值，RkgHwqResetCtxPlan 与 hwq_calc.h 的 RkgHwqResetInvalidatePlan 共用。
#define RKG_HWQ_RESET_CTX_INVALIDATE 0u   // 调 DxgkCbInvalidateHwContext 作废这个上下文
#define RKG_HWQ_RESET_CTX_SKIP       1u   // 不调（原因见各判定函数）

typedef struct _RKG_HWQ_RESET_CTX_PLAN {
  uint32_t Action;      // RKG_HWQ_RESET_CTX_*
  uint32_t Collateral;  // 1 = 连带位：不是主因的受害组（头文件 CollateralDamage = 1 的含义）
} RKG_HWQ_RESET_CTX_PLAN;

// 受害组的硬件上下文要不要作废：有硬件上下文就作废，连带位取组的 Innocent（终止时按复位前已置的 Timedout 认主因，
// 其余受害组标连带；认不出主因时一律按主因）。返回 Out->Action，Out 为空时仍返回动作，不写。
// 驱动的复位路径不调本函数：RkgDxgkResetHwEngine 改用 hwq_calc.h 的 RkgHwqResetInvalidatePlan（另看复位来源与组是否
// 被终止，并给出不作废的原因）。本函数现在只由主机单测 test/hosttest_core.c 调用。
uint32_t RkgHwqResetCtxPlan(uint32_t HasHwContext, uint32_t Innocent, RKG_HWQ_RESET_CTX_PLAN *Out);

// ResetHwEngine 对判死引擎的处置：判死原因是固件 ping 超时（原因 1）或 CSG 应答超时（原因 2）、引擎 READY 且没有整卡 TDR
// 时，单引擎复位核心要 PING 固件与等 TERMINATE 的 ack，固件这两条原因下都已不应答，两步都等不到、恒返回失败，系统接着
// 整卡复位（开发板实测：硬件调度下两次整卡复位之后系统都不再调 RestartFromTimeout，随后关机卡住）。这一档由驱动在本 DDI
// 内跑与整卡同一份复位步骤（RkgResetSteps），作废受影响的硬件上下文，返回成功；系统按说明页的约定用 ResumeHwEngine
// 恢复 [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]。
// 其余（没判死、原因 3..6、引擎 OFF/LOST、整卡 TDR 进行中）按现有规则交单引擎复位核心。
#define RKG_HWQ_RESETHW_EXISTING 0u   // 按现有规则：交单引擎复位核心（判死时它返回失败，系统整卡复位）
#define RKG_HWQ_RESETHW_SELF     1u   // 自行复位：在本 DDI 内跑 RkgResetSteps，返回成功
// PingReason / CsgAckReason 是调用方传进来的两条原因值（rk3588gpu_uapi.h 的 RKGPU_RESET_PING_TIMEOUT 与
// RKGPU_RESET_CSG_ACK_TIMEOUT），本文件上半不引用那个头。
uint32_t RkgHwqResetHwSelfPlan(uint32_t Ready, uint32_t TdrActive, uint32_t Faulted, uint32_t FaultReason,
                               uint32_t PingReason, uint32_t CsgAckReason);

#define RKG_HWQ_RESUME_OK          0u   // 判过：恢复调度
#define RKG_HWQ_RESUME_R_NOT_HWSCH 1u   // 本引擎没有声明硬件调度（开关 0 / 2 时 DDI 也不挂）
#define RKG_HWQ_RESUME_R_STATE     2u   // 引擎不在 READY
#define RKG_HWQ_RESUME_R_HW        3u   // 硬件不可用（共享段接口没就绪）
#define RKG_HWQ_RESUME_R_FAULTED   4u   // 引擎已判死：固件或命令流不可信
#define RKG_HWQ_RESUME_R_TDR       5u   // 整卡 TDR 在进行
#define RKG_HWQ_RESUME_R_PING      6u   // PING 100 ms 不应答

typedef struct _RKG_HWQ_RESUME_PLAN {
  uint32_t Action;   // RKG_HWQ_RESUME_OK / RKG_HWQ_RESUME_R_*
  uint32_t Reason;   // 同 Action（0 = 通过）
} RKG_HWQ_RESUME_PLAN;

// 判定顺序：开关 → 状态 → 硬件 → 判死 → 整卡 TDR。PING 由调用方在拿到 HwGate 之后另做（要访问固件）。
// 返回 Out->Action，Out 为空时仍返回判定，不写。
uint32_t RkgHwqResumePlan(uint32_t HwSchActive, uint32_t Ready, uint32_t HwOk, uint32_t Faulted, uint32_t TdrActive,
                          RKG_HWQ_RESUME_PLAN *Out);
// 上面那个原因值的英文名，失败日志用；不认识的值回 "?"。
const char *RkgHwqResumeReasonName(uint32_t Reason);

// ResetHwEngine 时逐个硬件队列判定停滞队列。停滞队列：进度栅栏一直等不到所等进度值的硬件队列。系统判引擎挂住，是因为某个硬件队列的进度栅栏在等一笔已经交出的提交；
// 驱动手里还有这条队列的作业时，复位核心按未完成作业终止所属的组，作业带错退役时写进度栅栏；驱动手里已经没有
// 作业、栅栏仍等不到时，没有哪条路径会再写它，系统每次复位后接着判挂住。这一类即停滞队列，了结办法是按主因作废
// 所属上下文：DxgkCbInvalidateHwContext 的 hHwContext 是建上下文时系统交给驱动的那个句柄 [SDK: shared/d3dkmddi.h]，
// 系统据此把这个上下文所在的设备标成出错，已交出的提交由系统写进度栅栏并完成（dxgmms2.sys 10.0.26100.9444 的
// VidSchInvalidateHwContext → VidSchMarkDeviceAsError，原因 7，其中 VidSchiRundownHardwareContext 逐笔收尾）。
// 被拒的提交：提交返回 STATUS_INVALID_PARAMETER 之后系统把设备标成出错，由 VidSchiSimulateProgressFenceCompletion 替它写
// 进度栅栏（反汇编结论，docs/kmd/hw-scheduling/hwq-submit/design.md）。开发板上系统是否确实收尾没有验证过，所以这一档
// 只进现场表作诊断，不参与作废决策。驱动手里已没有作业、最后完成值仍落后的情形不再单列：硬件队列的作业只经回收路径
// （RkgJobRetire）释放，没经回收路径就释放由 RkgJobFree 断言并计数。
#define RKG_HWQ_HANG_NONE    0u   // 没有停滞队列
#define RKG_HWQ_HANG_BUSY    1u   // 驱动手里还有这条队列的作业：交给复位核心
#define RKG_HWQ_HANG_REFUSED 2u   // 最近被拒的那一笔：它的栅栏内存还没到它的进度值（只作诊断）

typedef struct _RKG_HWQ_HANG_IN {
  uint32_t GroupQueue;       // 1 = 有组队列（应用的硬件队列）；无组队列（系统 / GDI 上下文）只列现场，不判定是否停滞
  int32_t  Held;             // 驱动手里这条队列还没释放的作业数（RKG_QUEUE.HwqHeld）
  uint64_t Written;          // 驱动最后完成并写栅栏的进度值（RKG_QUEUE.HwqLastDone）
  uint64_t Submitted;        // 收下的最大进度值（RKG_HWQ.LastSubmittedValue）
  uint64_t RefusedValue;     // 最近一笔被拒提交的进度值（0 = 没有被拒过）
  uint64_t RefusedCurrent;   // 那一笔的栅栏内存现在的值
  uint32_t RefusedReadable;  // 1 = 那一笔的栅栏写地址非空且 8 字节对齐，RefusedCurrent 是读出来的
} RKG_HWQ_HANG_IN;

typedef struct _RKG_HWQ_HANG_PLAN {
  uint32_t Kind;     // RKG_HWQ_HANG_*
  uint64_t Value;    // REFUSED 是被拒的那一笔的进度值；其余为 0
} RKG_HWQ_HANG_PLAN;

// 判定顺序：无组队列 → 被拒的那一笔栅栏没到 → 驱动手里还有作业。
// 返回 Out->Kind；In 为空时返回 RKG_HWQ_HANG_NONE，Out 为空时只回判定。
uint32_t RkgHwqHangPlan(const RKG_HWQ_HANG_IN *In, RKG_HWQ_HANG_PLAN *Out);
// 上面那个判定值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwqHangKindName(uint32_t Kind);
// 栅栏现场的指纹：把一个 64 位取值并进指纹（FNV-1a，逐字节）。起点用 RKG_HWQ_HANG_SIG_SEED。两次复位的指纹相同时
// 只计数、不重写整张表。
#define RKG_HWQ_HANG_SIG_SEED 0xCBF29CE484222325ull
uint64_t RkgHwqHangSigStep(uint64_t Sig, uint64_t Value);

// TDR 载荷：DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT 的 NodeOrdinal、EngineOrdinal、两个 fence 与两个计数都是 [in]：
// 系统填，驱动只读；只有 hContext 是 [out] [SDK: shared/d3dkmddi.h 的 DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT]。载荷与载体
// （DXGKARG_COLLECTDBGINFO2）只在 3.2 接口块里有 [SDK: km/dispmprt.h]；29/30 级别没有入口、载荷与日志。
#define RKG_HWQ_TDR_TYPE_ENGINE_TIMEOUT 6u   // DXGK_TDR_TYPE_ENGINE_TIMEOUT [SDK: shared/d3dkmddi.h 的 DXGK_TDR_TYPE]
#define RKG_HWQ_TDR_FILL 0u   // 读并记日志：硬件调度、TDR 类型是引擎超时、载荷够大
#define RKG_HWQ_TDR_SKIP 1u   // 不读（三个条件任一不满足）

typedef struct _RKG_HWQ_TDR_PLAN {
  uint32_t Action;           // RKG_HWQ_TDR_*
  uint32_t PendingSuspends;  // 系统给的 NumberOfPendingSuspendRequests，只用于日志
  uint32_t ReadyQueues;      // 系统给的 NumberOfReadyInteractiveHwQueues，只用于日志
} RKG_HWQ_TDR_PLAN;

// 三个条件定读不读，两个计数原样带出。TdrType 是 SDK 的 DXGK_TDR_TYPE 数值。
// PayloadNeed 是调用方给的 sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT)。
uint32_t RkgHwqTdrPlan(uint32_t HwSchActive, uint32_t TdrType, uint32_t PayloadBytes, uint32_t PayloadNeed,
                       uint32_t PendingSuspends, uint32_t ReadyQueues, RKG_HWQ_TDR_PLAN *Out);

// ---- 内核提交的栅栏（纯判定，实体在 hwq_calc.c；DDI 在 hwq.c，记录的执行在 paging.c） ------------------------
// SignalMonitoredFence 给分页、GDI、Present blt 这类内核提交加一条写栅栏的命令 [SDK: shared/d3dkmddi.h 的 DXGKARG_SIGNALMONITOREDFENCE]。
// 本驱动的分页与内核提交由 CPU 执行（RkgPagingExecute 逐条走私有命令表），所以在这张表的末尾追加一条"写栅栏"记录，
// CPU 执行到这条时把值写到系统给的内核映射。记录 = RKG_PAGING_REC 头
// （wddmif.h 的 64 字节，Op = RKG_POP_SIGNAL_MONITORED_FENCE）+ 下面的 32 字节载荷；DMA 缓冲里照现有约定写一个
// 8 字节令牌 {Op, RecBytes}（wddmif.h 的 RKG_PAGING_DMA_TOKEN_BYTES），系统按前移后的长度提交，RkgPagingExecute 按令牌条数遍历。
#define RKG_HWQ_FENCE_REC_BYTES   32u   // 载荷：序号 4 + 保留 4 + GPU VA 8 + CPU VA 8 + 值 8（hwq.c 有 sizeof 的 C_ASSERT）
#define RKG_HWQ_FENCE_HDR_BYTES   64u   // RKG_PAGING_REC 头（wddmif.h；hwq.c 有 C_ASSERT 核对两个宏相等）
#define RKG_HWQ_FENCE_TOKEN_BYTES 8u    // 一个 DMA 令牌（wddmif.h 的 RKG_PAGING_DMA_TOKEN_BYTES）

typedef struct _RKG_HWQ_FENCE_REC {
  uint32_t Index;   // 记录序号：每条 +1，0xFFFFFFFF 之后返回 0（执行端按它查登记表，日志也按它配对）
  uint32_t Flags;   // 保留：编码写 0，解码要求 0（认出不是本驱动的记录）
  uint64_t GpuVa;   // MonitoredFenceGpuVa（本驱动的写栅栏在 CPU 上执行，这个值只进日志）
  uint64_t CpuVa;   // MonitoredFenceCpuVa（系统给的内核映射；必须非空且 8 字节对齐；执行端只用登记表里的这一份）
  uint64_t Value;   // MonitoredFenceValue
} RKG_HWQ_FENCE_REC;

// 编码、解码与追加判定共用的原因值。
#define RKG_HWQ_FENCE_R_OK    0u   // 合格
#define RKG_HWQ_FENCE_R_CPUVA 1u   // CPU VA 为空
#define RKG_HWQ_FENCE_R_ALIGN 2u   // CPU VA 未 8 字节对齐（64 位原子写的要求）
#define RKG_HWQ_FENCE_R_BYTES 3u   // 载荷长度不是 RKG_HWQ_FENCE_REC_BYTES
#define RKG_HWQ_FENCE_R_FLAGS 4u   // 载荷的 Flags 非 0
#define RKG_HWQ_FENCE_R_PRIV  5u   // 私有命令表剩不下"头 + 载荷"（或私有数据不可读）
#define RKG_HWQ_FENCE_R_DMA   6u   // DMA 缓冲剩不下一个令牌（或 DMA 缓冲不可读）

#define RKG_HWQ_FENCE_A_APPEND 0u   // 追加一条写栅栏记录
#define RKG_HWQ_FENCE_A_REJECT 1u   // 拒绝，Reason 写明原因

typedef struct _RKG_HWQ_FENCE_PLAN {
  uint32_t Action;   // RKG_HWQ_FENCE_A_*
  uint32_t Reason;   // RKG_HWQ_FENCE_R_*
} RKG_HWQ_FENCE_PLAN;

// 追加前的判定，顺序：CPU VA 两样 → 私有命令表余量（HDR + REC）→ DMA 缓冲余量（一个令牌）。
// 调用方给不可读的指针时把对应的余量传 0，按放不下拒绝。返回 Out->Reason；Out 为空时只回判定。
uint32_t RkgHwqFencePlan(uint32_t PrivBytes, uint32_t DmaBytes, uint64_t CpuVa, RKG_HWQ_FENCE_PLAN *Out);
// 编码一条载荷：Index 是记录序号，Flags 写 0。Out 为空时只回判定，不写。
uint32_t RkgHwqFenceRecEncode(uint32_t Index, uint64_t GpuVa, uint64_t CpuVa, uint64_t Value, RKG_HWQ_FENCE_REC *Out);
// 解码一条载荷：核长度、Flags 与 CPU VA，原样读回序号与三个字段。Out 为空时只回判定。
uint32_t RkgHwqFenceRecDecode(const RKG_HWQ_FENCE_REC *In, uint32_t Bytes, RKG_HWQ_FENCE_REC *Out);
// 执行到这条记录时写不写值，与进度栅栏是同一个判定 RkgHwqProgressAdvance(当前值, 记录的 Value)：值比栅栏当前值大
// 才写，重复或倒退不写。系统按内核映射里的值判完成，倒退会让系统读到旧值。
// 记录序号 +1，32 位回绕（0xFFFFFFFF → 0）。
uint32_t RkgHwqFenceRecNextIndex(uint32_t Index);
// 上面那个原因值的英文名，拒绝日志用；不认识的值回 "?"。
const char *RkgHwqFenceReasonName(uint32_t Reason);

// 写栅栏记录的登记表。执行端不信私有数据里的 CPU VA：私有数据只是驱动与系统之间转交的缓冲，驱动无法证明执行时
// 读到的那一条是自己写的。SignalMonitoredFence 追加记录时把同一条载荷登记进驱动自己的表；执行端按记录序号查表，
// 序号、GPU VA、CPU VA、值四样都与登记的一致才写，写的地址与值取登记的那一份。查不到或不一致就拒绝。
// 槽位 = 序号 & (槽数 − 1)；槽数必须是 2 的幂。表与锁在 hwq.c，判定是这里的纯函数，主机单测编同一份。
#define RKG_HWQ_FENCE_SLOTS 256u

#define RKG_HWQ_FSLOT_FREE 0u   // 空槽
#define RKG_HWQ_FSLOT_LIVE 1u   // 已登记、还没执行
#define RKG_HWQ_FSLOT_DONE 2u   // 已执行过一次（同一条记录再来时按重放处理，不再写）

typedef struct _RKG_HWQ_FENCE_SLOT {
  uint64_t          Owner;   // 登记的设备（GPU_DEVICE 指针的数值）；0 = 空槽
  uint32_t          State;   // RKG_HWQ_FSLOT_*
  uint32_t          Reserved;
  RKG_HWQ_FENCE_REC Rec;     // 登记时编码的载荷
} RKG_HWQ_FENCE_SLOT;

#define RKG_HWQ_FCLAIM_OK     0u   // 与登记一致且未执行：按登记的地址与值写，槽改为 DONE
#define RKG_HWQ_FCLAIM_REPLAY 1u   // 与登记一致但已执行过：不写
#define RKG_HWQ_FCLAIM_NONE   2u   // 这个序号的槽空着、属于别的设备或登记的是另一个序号：不是本驱动生成的记录
#define RKG_HWQ_FCLAIM_DIFF   3u   // 序号对上，GPU VA、CPU VA 或值与登记的不同：记录被改写或伪造

// 登记一条载荷。回放进去之前这个槽的状态（RKG_HWQ_FSLOT_*）：LIVE 表示前一条登记还没执行就被覆盖，调用方记日志。
// 表或载荷为空、Owner 为 0、槽数不是 2 的幂时什么都不写，返回 RKG_HWQ_FSLOT_FREE。
uint32_t RkgHwqFenceSlotPut(RKG_HWQ_FENCE_SLOT *Tab, uint32_t Count, uint64_t Owner, const RKG_HWQ_FENCE_REC *Rec);
// 按执行端读到的载荷查表，返回 RKG_HWQ_FCLAIM_*。OK 与 REPLAY 时 Out 带回登记的那一份（Out 可空）；OK 时槽改为 DONE。
// NONE 与 DIFF 时 Out 带回槽里的内容（空槽为全 0），供拒绝日志对照。
uint32_t RkgHwqFenceSlotClaim(RKG_HWQ_FENCE_SLOT *Tab, uint32_t Count, uint64_t Owner, const RKG_HWQ_FENCE_REC *Rec,
                              RKG_HWQ_FENCE_SLOT *Out);
// 上面查表结果的英文名，日志用；不认识的值回 "?"。
const char *RkgHwqFenceClaimName(uint32_t Claim);

// ---- 调度日志（纯判定，实体在 hwq_calc.c；DDI 与写条目在 hwq.c） ------------------------------------------
// SetSchedulingLogBuffer 给一块内核 CPU 映射的环形缓冲。条目、头与入参见
// [SDK: shared/d3dkmddi.h 的 DXGK_SCHEDULING_LOG_ENTRY 与 DXGKARG_SETSCHEDULINGLOGBUFFER]。下面的镜像条目与 SDK 的 32 字节布局一致；内核侧用 C_ASSERT 核对。
#define RKG_HWQ_SCHED_LOG_ENTRY_BYTES 32u
#define RKG_HWQ_SCHED_LOG_HEADER_BYTES 32u
#define RKG_HWQ_SCHED_LOG_OPERATION_CONTEXT_STATE_CHANGE 0u
#define RKG_HWQ_SCHED_LOG_STATE_IDLE          0u
#define RKG_HWQ_SCHED_LOG_STATE_RUNNING       1u
#define RKG_HWQ_SCHED_LOG_STATE_READY         2u
#define RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY 3u
#define RKG_HWQ_SCHED_LOG_STATE_NONE          0xFFu   // 组还没有写过状态；不属于 SDK 枚举

typedef struct _RKG_HWQ_SCHED_LOG_ENTRY {
  uint64_t GpuTimeStamp;
  uint32_t OperationType;
  uint32_t ReservedOperationTypeBits;
  uint64_t Context;                 // DXGK_SCHEDULING_LOG_CONTEXT_STATE_CHANGE.hKmdContext
  uint32_t NewContextState;         // DXGK_SCHEDULING_LOG_CONTEXT_STATE_*
  uint32_t Reserved;                // SDK 的结构对齐字节，编码与解码都要求 0
} RKG_HWQ_SCHED_LOG_ENTRY;

// 入参、条目与环形游标共用的原因值。0 为成功，其余都对应一个限流日志槽。
#define RKG_HWQ_SCHED_LOG_R_OK        0u
#define RKG_HWQ_SCHED_LOG_R_NODE      1u   // NodeOrdinal / EngineOrdinal 不是 0 / 0
#define RKG_HWQ_SCHED_LOG_R_ENTRIES   2u   // NumberOfEntries 为 0 而 CPU VA 非空（条目数 0 且指针为空是解除）
#define RKG_HWQ_SCHED_LOG_R_BUFFER    3u   // LogBufferCpuVa 为空
#define RKG_HWQ_SCHED_LOG_R_ALIGN     4u   // LogBufferCpuVa 未 8 字节对齐（原子头的对齐要求）
#define RKG_HWQ_SCHED_LOG_R_INTERRUPT 5u   // InterruptEntry 不在 0..NumberOfEntries-1
#define RKG_HWQ_SCHED_LOG_R_BYTES     6u   // 条目指针为空或长度不足 32 字节
#define RKG_HWQ_SCHED_LOG_R_OPERATION 7u   // OperationType 不是 CONTEXT_STATE_CHANGE（0）
#define RKG_HWQ_SCHED_LOG_R_STATE     8u   // 状态不是 SDK 的 0..3
#define RKG_HWQ_SCHED_LOG_R_RESERVED  9u   // 两个保留域不是 0
#define RKG_HWQ_SCHED_LOG_R_HEADER   10u   // FirstFreeEntryIndex 不在缓冲内
#define RKG_HWQ_SCHED_LOG_R_COUNT    11u

#define RKG_HWQ_SCHED_LOG_A_ACCEPT 0u   // 记下新缓冲
#define RKG_HWQ_SCHED_LOG_A_REJECT 1u   // 入参错误，引擎上的记录不动
#define RKG_HWQ_SCHED_LOG_A_UNBIND 2u   // 系统解除缓冲：清掉记录，此后不写

typedef struct _RKG_HWQ_SCHED_LOG_PLAN {
  uint32_t Action;
  uint32_t Reason;              // Action 为 ACCEPT 或 UNBIND 时是 R_OK
} RKG_HWQ_SCHED_LOG_PLAN;

// 解除时交回调用者的原记录，供各入口写自己的日志行。地址用整数值，主机单测与内核编同一份头。
typedef struct _RKG_HWQ_SCHED_LOG_BOUND {
  uint64_t CpuVa;
  uint64_t GpuVa;
  uint32_t Entries;
  uint32_t InterruptEntry;
} RKG_HWQ_SCHED_LOG_BOUND;

// 原子头的当前值与写完当前条目后的下一个值。低 32 位是条目索引，高 32 位是回绕计数。
typedef struct _RKG_HWQ_SCHED_LOG_CURSOR {
  uint32_t EntryIndex;          // 本次要写的 Entries[EntryIndex]
  uint32_t WraparoundCount;     // 本次写之前的回绕计数
  uint32_t Interrupt;           // 1 = EntryIndex 等于系统指定的 InterruptEntry
  uint32_t Reserved;
  uint64_t NextAtomic;          // 写完条目后发布到 AtomicWraparoundAndEntryIndex 的值
} RKG_HWQ_SCHED_LOG_CURSOR;

// SetSchedulingLogBuffer 的入参判定，顺序：节点与引擎 → 解除（条目数为 0 且 CPU VA 为空）→ 条目数 → CPU VA → 对齐 → 中断索引。
// 条目数为 0 而 CPU VA 非空仍是入参错误：系统解除缓冲时两个字段一起为空，只缺一个说明入参不对。
uint32_t RkgHwqSchedLogPlan(uint32_t Node, uint32_t Engine, uint32_t NumberOfEntries,
                            uint64_t LogBufferCpuVa, uint32_t InterruptEntry, RKG_HWQ_SCHED_LOG_PLAN *Out);
// 编码与解码一条上下文状态变化条目。状态只接受 SDK 定义的 0..3，保留域写 0 并在解码时核对。
uint32_t RkgHwqSchedLogEntryEncode(uint64_t GpuTimeStamp, uint64_t Context, uint32_t State,
                                   RKG_HWQ_SCHED_LOG_ENTRY *Out);
uint32_t RkgHwqSchedLogEntryDecode(const RKG_HWQ_SCHED_LOG_ENTRY *In, uint32_t Bytes,
                                   RKG_HWQ_SCHED_LOG_ENTRY *Out);
// 按原子头计算当前条目与下一游标。到末尾后索引返回 0、回绕计数 +1；两个 32 位字段都自然回绕。
uint32_t RkgHwqSchedLogCursor(uint64_t Atomic, uint32_t NumberOfEntries, uint32_t InterruptEntry,
                              RKG_HWQ_SCHED_LOG_CURSOR *Out);
// 原因值的英文名，日志用；不认识的值回 "?"。
const char *RkgHwqSchedLogReasonName(uint32_t Reason);

// ---- 内核侧入口 -------------------------------------------------------------------------------------------------------
#if defined(_KERNEL_MODE)
#include "render.h"
// feature.c：DriverEntry 在 DxgkInitialize 之前读 Parameters\HwSch，只读这一次（同 GpuDisplay 的做法）。
// DriverEntry 还按归一后的取值挂硬件调度一族的四个建毁 DDI；改这个开关后要重载驱动。
// 注册表写 2 时先把它写回 0（RkgHwSchRegMap），这一次加载按 1 处理。
// 开关没有或为 0 时一句日志都不记。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHwSchReadSwitch(_In_ PCUNICODE_STRING RegistryPath);
// 定义在 feature.c；DriverEntry、device.c 与 feature.c 的特性表取它：RkgHwSchReadSwitch 记下的开关。Present = 注册表里
// 有这个值（0 = 没有，Value 返回 0）；Value 是
// RkgHwSchRegMap 换算后的内部开关值（一次性开关写回成功时为 1）。
VOID RkgHwSchLoadValue(_Out_ BOOLEAN *Present, _Out_ ULONG *Value);

// ---- 硬件上下文与硬件队列（hwq.c 实现；ddi.c 挂表、建/拆设备簿记） ---------------------------------------------
// DDI 与入参 [SDK: shared/d3dkmddi.h 的 DXGKARG_CREATEHWCONTEXT、DXGKARG_CREATEHWQUEUE、DXGKDDI_DESTROYHWCONTEXT
// 与 DXGKDDI_DESTROYHWQUEUE]；四个槽位在 2.2 接口块的 DriverInitialization [SDK: km/dispmprt.h]。

#define RKG_HWCTX_MAGIC 0x48474B52u   // 'R','K','G','H'（不与 render.h 已有的对象 magic 重合）
#define RKG_HWQ_MAGIC   0x51474B52u   // 'R','K','G','Q'

// 硬件上下文（CreateHwContext 返回给系统的驱动句柄）。有内核对象预留区的进程 = 一个 WDDM 任务组；
// 没有预留的进程（系统设备）只建簿记（System = 1，Group = NULL），对齐系统上下文"不建组、不占槽"的做法，
// 其上的 CreateHwQueue 拒绝并写原因。
typedef struct _RKG_HWCTX {
  ULONG           Magic;         // RKG_HWCTX_MAGIC
  PGPU_DEVICE     Dev;
  PRKG_DEVICE     Device;        // 所属设备
  HANDLE          hRtHwContext;  // DXGKARG_CREATEHWCONTEXT.hHwContext 入参（运行时句柄，只记日志）
  UINT            NodeOrdinal;   // 恒 0（单节点）
  ULONG           CreateFlags;   // D3DDDI_CREATEHWCONTEXTFLAGS.Value（头文件只定义了保留位，原样记）
  RKG_GROUP      *Group;         // WDDM 组（持一个引用，DestroyHwContext 放）；System = 1 时 NULL
  BOOLEAN         System;        // 1 = 所在进程没有内核对象预留区，只簿记
  volatile LONG   HwQueues;      // 还挂着的硬件队列数（日志）
  LIST_ENTRY      HwQList;       // 本上下文的硬件队列（RKG_HWQ.Link；Dev->DevListLock）
  LIST_ENTRY      DevLink;       // Device->HwCtxList（Dev->DevListLock）；DestroyDevice 代为销毁
} RKG_HWCTX, *PRKG_HWCTX;

// 硬件队列（CreateHwQueue 返回给系统的驱动句柄）。归属两种对象：CreateHwContext 建出的 RKG_HWCTX，
// 或 CreateContext 建出的、带 Flags.HwQueueSupported 的 RKG_CONTEXT（OwnerKind 分辨）。有组的归属（硬件上下文、
// 普通上下文）占组里一个 CS 号，环与接口页由 RkgGroupAddHwQueue 分配；没有组的归属不占 CS 号、不访问硬件，按
// QueuePath 分两条：系统上下文执行分页命令表；GDI 空上下文执行至多一条 blt/fill 记录；两条都把
// 进度值写进栅栏（见 hwq-submit 文档）。
// 进度栅栏的句柄与两个映射在建队列时给出，完成时由提交路径写值。
// 提交路径另有三项：Queue（提交路径在 DISPATCH 直接取它，不拿 SchedLock）、待发表的锁与链。
typedef struct _RKG_HWQ {
  ULONG           Magic;                 // RKG_HWQ_MAGIC
  ULONG           OwnerKind;             // RKG_HWQ_OWNER_HWCTX / RKG_HWQ_OWNER_CONTEXT
  PRKG_HWCTX      HwCtx;                 // OwnerKind = HWCTX 时的归属（不持引用：队列随上下文销毁）
  PRKG_CONTEXT    Ctx;                   // OwnerKind = CONTEXT 时的归属（同上）
  PGPU_DEVICE     Dev;                   // 所属适配器（两种归属都有，提交路径核它）
  PRKG_DEVICE     Device;                // 所属设备（拆队列时减计数与链）
  HANDLE          hRtHwQueue;            // DXGKARG_CREATEHWQUEUE.hHwQueue 入参（只记日志）
  ULONG           CsIndex;               // 组里的 CS 队列号；无组队列（系统 / GDI）是 RKG_HWQ_NO_INDEX
  ULONG           QueuePath;             // RKG_HWQ_QPATH_*：建队列时定下，提交与拆除按它分路
  D3DKMT_HANDLE   hProgressFence;        // 系统给的进度栅栏句柄（DXGKARG_CREATEHWQUEUE.hHwQueueProgressFence，KMT 句柄）
  volatile VOID  *ProgressFenceReadVa;   // 建队列时给的只读映射（DXGKARG_CREATEHWQUEUE.HwQueueProgressFenceCPUVirtualAddress）[SDK: shared/d3dkmddi.h]：只进日志，驱动不读不写
  ULONG64         ProgressFenceGpuVa;    // 进度栅栏的 GPU 读写映射
  RKG_QUEUE      *Queue;                 // 组里的 RKG_QUEUE（提交路径在 DISPATCH 直接取）；系统上下文的队列为 NULL
  KSPIN_LOCK      SubLock;               // 待发表的锁：提交路径在 DISPATCH 下入，调度线程在 SchedLock 下摘
  LIST_ENTRY      Subs;                  // SubLock：待交调度线程的作业（RKG_JOB.Link，按提交顺序）
  volatile LONG   Staged;                // Subs 上的作业数（日志与销毁检查）
  LIST_ENTRY      Link;                  // 归属对象的 HwQList（Dev->DevListLock）
  LIST_ENTRY      SysLink;               // 无组队列另挂 Device->SysHwQList（调度线程据此执行延后的提交）
  // ---- 系统上下文的进度栅栏 CPU 映射为空时，驱动经分页进程页表把 GPU VA 映成内核可写地址 ----
  // FenceMapVa / FenceMdl 建于建队列（PASSIVE）或完成路径的补建（PASSIVE、持 SysRunLock），放于拆队列的三条路
  // （都持 SysRunLock，且在 drain 之后：作业已按序推进栅栏，不再引用它。例外：DestroyHwQueue 的设备已失效防御
  // 分支不持锁直接放，那时没有并发的提交与补建）。
  volatile VOID  *FenceMapVa;            // 驱动建的内核映射（RkgPagingFenceMap；NULL = 没建 / 不需要）
  PMDL            FenceMdl;              // FenceMapVa 的载体（拆队列时 RkgPagingFenceUnmap 释放）
  ULONG           FencePending;          // 1 = 建队列时 CPU 映射为空且驱动映射还没建成：提交放行，完成路径补建
  // 已经执行完的最后一笔进度值（提交入参的 HwQueueProgressFenceId）：只在这一笔执行完时抬（CPU 运行完分页记录 /
  // blt 记录），不在收下提交时抬；ResetHwEngine 的现场表把它当"驱动最后写的值"写出。用比较交换只增不减。
  volatile LONG64 LastExecutedValue;
  // 最近一笔提交生效的栅栏写地址（三条提交路径都记）。写地址只随每笔提交的 HwQueueProgressFenceCpuVa 来
  // [SDK: shared/d3dkmddi.h]，系统上下文分页队列建队列时不给栅栏（开发板实测四项全空）；ResetHwEngine 的现场表
  // 据此在 PASSIVE 读栅栏内存。栅栏内存跨提交不变（开发板实测：两笔提交的地址同是 ffffae00694103c0），队列拆掉之前有效。
  volatile PVOID         LastFenceCpuVa;
  // 系统交来的最大进度值（SubmitCommandToHwQueue 的 HwQueueProgressFenceId，收下就抬，三条路径都记）。系统调
  // ResetHwEngine 时与栅栏内存里的值、驱动最后完成的值一起写出；有组队列另行判定停滞队列（RkgHwqHangPlan 只读被拒提交的进度值、能否读与在持作业数，不读 HwqLastDone）。
  volatile LONG64        LastSubmittedValue;
  // 最近一笔被拒的提交（SubmitCommandToHwQueue 返回失败的那一笔）：进度值与它的栅栏写地址在 SubLock 下成对写、成对读，
  // 计数只增。地址不合格（空或不 8 字节对齐）时记 NULL，不读。ResetHwEngine 据此判"被拒的那一笔栅栏没到"。
  ULONG64                RefusedValue;
  PVOID                  RefusedFenceCpuVa;
  volatile LONG          RefusedCount;
} RKG_HWQ, *PRKG_HWQ;

// DDI 计数：Diag.HwDdi[]（rk3588gpu.h 的 RKG_DIAG 尾部追加，不进 0xE01），StopDevice 的 "ddi counts" 行
// 按 RkgHwDdiName 打出。任意 IRQL。
FORCEINLINE VOID
RkgDiagCountHwDdi (_Inout_ PGPU_DEVICE Dev, _In_ ULONG Slot)
{
  if (Dev != NULL && Slot < RKG_DIAG_HWDDI_SLOTS) {
    InterlockedIncrement(&Dev->Diag.HwDdi[Slot]);
  }
}

// 四个建毁 DDI 入口（DriverEntry 只在 HwSch = 1 时挂；挂表前四个槽位是 NULL，系统不会调）。
DXGKDDI_CREATEHWCONTEXT   RkgDxgkCreateHwContext;    // 2.2 接口块（PASSIVE）
DXGKDDI_DESTROYHWCONTEXT  RkgDxgkDestroyHwContext;   // 2.2 接口块（PASSIVE）
DXGKDDI_CREATEHWQUEUE     RkgDxgkCreateHwQueue;      // 2.2 接口块（PASSIVE）
DXGKDDI_DESTROYHWQUEUE    RkgDxgkDestroyHwQueue;     // 2.2 接口块（PASSIVE）

// ddi.c 的 DestroyDevice 调：还挂着的硬件上下文代为销毁（与普通上下文的处理相同）。PASSIVE。
VOID RkgHwCtxCleanupDevice(_In_ PRKG_DEVICE D);

// ---- 建上下文入口建出的上下文上的硬件队列（hwq.c 实现；提交路径在 hwq_exec.c） ---------------------------------
// 拆一个上下文上还挂着的硬件队列（上下文的唯一销毁 RkgContextDestroy 调，DestroyContext 与 DestroyDevice 的最后处理都经它，
// PASSIVE）。先作废未执行的提交（进度栅栏按序推进），再从归属链与 Device->SysHwQList 摘下、放簿记。四种上下文都挂
// Device->CtxList，系统与 GDI 上下文上的无组队列也由这里拆。C->HwQList 在 C 里，调用方保证 C 还活着。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHwqTeardownContextQueues(_Inout_ PRKG_CONTEXT C, _In_z_ PCSTR Why);
// hwq_exec.c：系统上下文队列的提交（不高于 DISPATCH 调；入参已由 RkgHwqSubmitToQueue 判定）。PASSIVE 当场执行分页
// 命令表并推进栅栏；更高 IRQL 把命令表拷进非分页内存、挂该队列的待发表并叫醒调度线程（PagingLock 与 HwGate 都是
// KMUTEX，DISPATCH 下绝不拿）。只对 OwnerKind = CONTEXT 且没有组的队列调用。FenceCpuVa 是进度栅栏的写地址
// （写地址二选一：提交给的 → 驱动映射；建队列时映射还没建成时为 NULL，完成路径补建）。
NTSTATUS RkgHwqSubmitToSystemQueue(_In_ PGPU_DEVICE Dev, _In_ PRKG_HWQ W,
                                   _In_ const DXGKARG_SUBMITCOMMANDTOHWQUEUE *A, _In_opt_ PVOID FenceCpuVa);
// hwq_exec.c：调度线程执行无组队列（系统 / GDI）上排队的提交（PASSIVE；调用方不持 SchedLock / HwGate / PagingLock，
// 本函数自己拿 SysRunLock 与 PagingLock）。按 RKG_HWQ.QueuePath 分路：系统上下文执行分页命令表，GDI 上下文执行
// 至多一条 blt/fill 记录。没有排队的提交时立即返回。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHwqRunSystemSubmits(_In_ PRKG_ENGINE Eng);
// hwq_exec.c：把一张分页命令表按 RKG_PAGING_REC 逐条执行（PASSIVE；调用方持 PagingLock）。返回执行的记录条数。
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgHwqRunPagingTable(_In_ PGPU_DEVICE Dev, _In_reads_bytes_opt_(PrivBytes) PVOID PrivData,
                                                          _In_ ULONG PrivBytes, _In_ ULONG DmaBytes, _In_ ULONG64 FenceId);
// hwq_exec.c：GDI 队列与空上下文一笔提交的执行（PASSIVE；调用方持 PagingLock），GDI 呈现记录只有这一份执行实现。私有数据以
// 'DBLT' 记录开头、长度与 Size 合格、且与 DxgkDdiPresent 登记的一条记录逐字节相同时，用 CPU 执行拷出的那一份，
// 执行后清 magic；随后执行紧跟其后（没有 'DBLT' 记录时从头开始）的 SignalMonitoredFence 写栅栏记录。返回 1 = 执行了 blt/fill 记录，0 = 没有；*PlanOut 给 RKG_HWQ_GDI_* 档，提交路径
// 据此记日志。Src 与 SrcKind 是提交所在的对象（空上下文或 GDI 硬件队列），只进拒绝日志。
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgHwqExecGdiRecord(_In_ PGPU_DEVICE Dev, _In_opt_ const VOID *Src, _In_z_ PCSTR SrcKind,
                                                         _In_opt_ PVOID PrivData, _In_ ULONG PrivBytes, _In_ ULONG Fence,
                                                         _Out_ uint32_t *PlanOut);

// ---- 进度栅栏的驱动侧映射（paging.c 实现，复用分页进程页表的走表；实体不进主机单测） ------------------------
// SDK 没有进度栅栏的写回回调（d3dkmddi.h 的 DXGKCB_* 无一涉及），系统上下文建队列只给 GPU 读写映射、CPU 映射为 NULL
// [SDK: shared/d3dkmddi.h 的 DXGKARG_CREATEHWQUEUE]。本驱动的系统队列提交由 CPU 执行，写栅栏要内核可写地址：走分页进程（建队列设备
// 的进程）的页表把 GPU VA 换成物理地址，按页建 MDL 映射到系统空间，与系统内存侧的映射同一条路。
// 映射请求 MmNonCached：页已有缓存类型时沿用那个类型，没有时与系统对 monitored fence 的 UC 映射一致（依据见 paging.c 中 RkgPagingFenceMap 所在一节的节首注释）。
// 成功回 *VaOut（指向 GpuVa 处，页基址另给 *PaOut 进日志），*MdlOut 由调用方在拆队列时交 RkgPagingFenceUnmap；
// 失败返回 NULL、*Why 给原因，不留半成品。PASSIVE（MmGetPhysicalMemoryRanges 与 MmCopyMemory 的要求）。
_IRQL_requires_(PASSIVE_LEVEL) PVOID RkgPagingFenceMap(_In_opt_ PRKG_PROCESS Process, _In_ ULONG64 GpuVa,
                                                       _Out_ PMDL *MdlOut, _Out_ ULONG64 *PaOut, _Out_ PCSTR *Why);
// 放 RkgPagingFenceMap 的映射。任一参数为 NULL（没建过）就什么都不做。不高于 DISPATCH（系统 VA 的 MmUnmapLockedPages）。
VOID RkgPagingFenceUnmap(_In_opt_ PVOID Va, _In_opt_ PMDL Mdl);

// ---- 提交到硬件队列（hwq.c 的 DDI 入口；判定与作业在 hwq_calc.c / hwq_exec.c） ---------------------------
// DXGKDDI_SUBMITCOMMANDTOHWQUEUE，IRQL 不高于 DISPATCH。这条路径只用自旋锁与原子操作：不等待、不拿 KMUTEX / ERESOURCE、
// 不分配分页内存（作业对象用 NonPaged 池）。DMA 地址、长度、私有数据与进度栅栏的判定是纯函数 RkgHwqSubmitPlan。
DXGKDDI_SUBMITCOMMANDTOHWQUEUE RkgDxgkSubmitCommandToHwQueue;

// hwq_exec.c：判定、建作业、挂进硬件队列的待发表（hwq.c 的 DDI 调；≤ DISPATCH）。返回 NT_SUCCESS 之前作业已挂在
// W->Subs 上并叫醒调度线程；失败时写出对象、字段与取值。
NTSTATUS RkgHwqSubmitToQueue(_In_ PGPU_DEVICE Dev, _In_ PRKG_HWQ W, _In_ const DXGKARG_SUBMITCOMMANDTOHWQUEUE *A);

// hwq_exec.c：把各硬件队列的待发表摘下来，按队列顺序挂进待发链或作废（调度线程，持 SchedLock；不分配内存）。
VOID RkgHwqDrainSubmitLocked(_In_ PRKG_ENGINE Eng);

// hwq_exec.c：摘下并作废一个硬件队列上的待发作业（拆队列 / 拆上下文前调，PASSIVE；自己拿 HwGate 共享与 SchedLock）。
VOID RkgHwqDrainQueue(_In_ PRKG_ENGINE Eng, _Inout_ PRKG_HWQ W);

// hwq.c：一个硬件队列作业完成（或作废）时推进度栅栏：只按序前进，64 位值原子写；写成功后报
// DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED（节点 0、引擎 0），走 report.c 的同步例程 [SDK: shared/d3dkmddi.h]。
// submit.c 的 RkgJobRetire 调（持 SchedLock，按队列顺序）。CpuVa 是提交入参里的内核映射，Value 是 HwQueueProgressFenceId。
// 这里只访问这块系统给的内存，不访问 RKG_HWQ——拆队列时作业已退完，但组终止那条路会晚一步退作业，不能让它访问可能已释放的
// 队列对象。另要 Dev 用于上报；返回值表示"这一次完成报出去了没有"：值已经到位时也会报
// （只补通知），返回 FALSE 表示没有写地址或通知没送出去。
BOOLEAN RkgHwqProgressSignal(_In_ PGPU_DEVICE Dev, _In_opt_ PVOID CpuVa, _In_ ULONG64 Value, _In_ NTSTATUS Error);

// hwq.c：要作废硬件上下文的组带错退役时暂扣进度栅栏（做法、来源与理由见 hwq_calc.h 的 RKG_HWQ_HOLD_*）。
// RkgHwqHoldArmGroup：收尾一个组之前调，回暂扣来源 Src = 这个组这段收尾里带错退役的作业暂扣（调用方置
//   G->HwqHoldArm、收尾之后恢复原值），返回 RKG_HWQ_HOLD_SRC_NONE = 按原样写。Listed = 组会被作废：复位核心（RESET）给"记进了
//   受害表"，杀组（KILL）与待作废组的提交（WAITCTX）给"带待作废标记"。不暂扣时按原因写日志：同一原因第一次写全，
//   之后每 64 次一行计数。调用点：group.c 的 RkgSchedTerminateVictimsLocked、RkgGroupKillExLocked，hwq_exec.c 的
//   RkgHwqDrainSubmitLocked。持 SchedLock。
// RkgHwqHoldJob：submit.c 的 RkgJobRetire 在写进度栅栏之前调。组带 HwqHoldArm、作业失败、队列号没拆时把这一笔记进暂扣
//   表并返回 TRUE（调用方不写栅栏）；其余返回 FALSE（按原样写）。持 SchedLock。
// RkgHwqHoldReleaseQueueLocked：group.c 的 RkgGroupRemoveHwQueue 把队列号置废弃之后调（持 HwGate 共享与 SchedLock）：
//   这条队列在暂扣表里的格当场补写，系统在 DestroyHwQueue 返回之后回收栅栏，暂扣不能留到作废结果出来。
// RkgHwqHoldAbandonAll：整卡复位与重新启动时丢弃全表，每格写一行。系统在调 ResetFromTimeout 之前已了结全部硬件上下文、
//   替已交出的包写了进度栅栏（docs/external/dxgkrnl/tdr.md），之后补写只会多报一次完成。Eng 非空时取它的 SchedLock
//   （ddi.c 的 ResetFromTimeout，放掉 HwGate 之后）；为空时不取锁（StartDevice，引擎与调度线程还没建）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) UCHAR RkgHwqHoldArmGroup(_In_ RKG_GROUP *G, _In_ BOOLEAN Listed, _In_ UCHAR Src);
BOOLEAN RkgHwqHoldJob(_In_opt_ RKG_GROUP *G, _In_opt_ RKG_QUEUE *Q, _In_ PVOID CpuVa, _In_ ULONG64 Value, _In_ NTSTATUS Error);
VOID RkgHwqHoldReleaseQueueLocked(_In_ PGPU_DEVICE Dev, _In_ RKG_GROUP *G, _In_ RKG_QUEUE *Q);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHwqHoldAbandonAll(_In_opt_ PRKG_ENGINE Eng, _In_z_ PCSTR Why);

// hwq.c：读系统栅栏内存的当前值（与写入 RkgHwqFenceRaise 同一原语：64 位比较交换读）。复位窗口的丢弃判定
// （RkgHwqSysStalePlan）用它取 FenceNow。CpuVa 为空返回 0（判不出"已到位"，提交仍然执行）。任意 IRQL。
ULONG64 RkgHwqFencePeek(_In_opt_ PVOID CpuVa);

// hwq.c：执行一条写栅栏记录的载荷（RKG_HWQ_FENCE_REC）。分页命令表（paging.c 的 RkgPagingExecute）与 GDI 执行端
// （hwq_exec.c）都只经这一处写栅栏。载荷只用来查 SignalMonitoredFence 的登记表（规则见 RkgHwqFenceSlotClaim），写的地址与
// 值取登记的那一份，与进度栅栏同一条只增不减的写法。查不到或不一致时不写，按原因写日志（来源、来源对象、提交号、
// 记录的四个字段与登记的内容），返回 STATUS_INVALID_PARAMETER；重放回 STATUS_SUCCESS、不写。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgHwqFenceRecExecute(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR SrcKind, _In_opt_ const VOID *Src,
                                                              _In_ ULONG64 SubmitId, _In_reads_bytes_(Bytes) const VOID *Payload,
                                                              _In_ ULONG Bytes);

// hwq.c：'DBLT' 记录的登记与认领（规则见 RkgHwqGdiSealPut / RkgHwqGdiSealClaim）。登记在 dispout_blt.c 的
// RkgDispBltPresent 写好记录之后，经 host_gdi.h 的 RkgGpuGdiRecRegister 转调（Rec 是刚写好的栈上那一份，Src 是呈现所在的
// 上下文，只进日志），认领在 GDI 执行端（Rec 是执行端从私有数据拷出的那一份；返回 TRUE = 与一条登记逐字节相同，可以
// 执行这份拷贝）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHwqGdiRecRegister(_In_ PGPU_DEVICE Dev, _In_opt_ const VOID *Src,
                                                         _In_reads_bytes_(RKG_HWQ_GDI_REC_BYTES) const VOID *Rec);
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgHwqGdiRecClaim(_In_ PGPU_DEVICE Dev,
                                                         _In_reads_bytes_(RKG_HWQ_GDI_REC_BYTES) const VOID *Rec);

// ResetHwEngine 的栅栏现场摘要（只进日志）。
typedef struct _RKG_HWQ_HANG_REPORT {
  ULONG          Refused;      // 被拒那一笔的栅栏仍没到的有组队列数（只作诊断）
  ULONG          TableWritten; // 1 = 这一次写了整张栅栏现场表
  ULONG          Repeat;       // 栅栏现场与上一次写出的表相同、只计数的连续次数
} RKG_HWQ_HANG_REPORT;

// hwq_exec.c：系统调 ResetHwEngine 时（PASSIVE，调用方不持任何驱动锁）先做的两件事，Why 进日志：
//   逐个硬件队列取栅栏现场：栅栏内存里的值、驱动最后完成的值、系统最后提交的值、待发数、推进值、驱动手里的作业数
//   与最近被拒的那一笔，并按 RkgHwqHangPlan 分类。现场与上一次写出的表不同（指纹不同），或这是整卡复位之后第一次
//   进来时，写一行表头与每条队列一行；相同时只计数（Out->Repeat）。
// 持 SysRunLock（拆队列也持它，队列与栅栏内存在这期间有效）；DevListLock 下只抄地址与计数，放锁之后在 PASSIVE 读栅栏
// 内存。调用方不得持 HwGate 或 SchedLock。Out 可为空。
VOID RkgHwqResetHwEngineFences(_In_ PRKG_ENGINE Eng, _In_z_ PCSTR Why, _Out_opt_ RKG_HWQ_HANG_REPORT *Out);

// hwq.c：系统在本设备启动之后为某个进程交来的运行时硬件队列句柄（CreateHwQueue 的 hHwQueue 入参）。页错误的
// FaultedHwQueue 只能填这张表里的句柄：dxgmms2 的页错误 DPC 拿它找队列对象，找不到就经空指针读字段（0xD1，
// 那一轮载荷只带这个句柄、没有 FENCE_INVALID，进程是注入页错误的那一个）。
// CreateHwQueue 记、DestroyHwQueue 删、StartDevice 清空（重启之后系统交来的是另一批句柄，旧的一个也不认得）。
// hProcess 为 NULL 时只核句柄（复位窗口里的补报没有记下进程）。任意 IRQL。
BOOLEAN RkgHwqRtHandleLive(_In_ HANDLE hRt, _In_opt_ HANDLE hProcess);

// hwq.c：StartDevice 与整卡收尾用，清空上面那张表（旧句柄在本设备启动之后一律不再报）。
VOID RkgHwqRtForgetAll(VOID);

// hwq.c：按 RkgHwqFaultPlan 的结果报一条 HWQUEUE_PAGE_FAULTED，经 RkgNotifyInterrupt 的同步例程。不持锁（调度线程）。
// Flags 是读写与复位要求的位（WRITE 等）；FENCE_INVALID 与 HW_CONTEXT_VALID 由 Plan 决定，Plan->Report 为 0 时只记日志
// 不报（系统在硬件调度下没有可归属的对象就蓝屏）。hProcess 是出错进程的 dxgk 句柄，只进日志。
VOID RkgHwqReportPageFaulted(_In_ PGPU_DEVICE Dev, _In_ const RKG_HWQ_FAULT_PLAN *Plan, _In_ ULONG64 Addr,
                             _In_ ULONG Flags, _In_ ULONG Level, _In_opt_ HANDLE hProcess);

// hwq.c：报 DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT（节点 0、引擎 0）[SDK: shared/d3dkmddi.h]。Why 进日志。
// 返回 TRUE = 经同步例程送出去了。调用前先用 RkgHwqTimeoutPlan 判要不要报。
BOOLEAN RkgHwqReportEngineTimeout(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);

// submit.c：页错误现场采集之后、杀组之前取归属（杀组会把未完成作业全部退役、摘空未完成表）。肇事作业由
// RkgSchedFaultCulpritLocked 定（CS 故障事件、取出点、未完成表头，只看本次要杀的"在槽 ACTIVE"组）；它是硬件队列的作业时
// 载它的进度值与运行时队列句柄，否则用组的硬件上下文（判定在 RkgHwqFaultAttribute）；软件调度时把故障记到它的退役项上。
// Out 已填好：找到肇事作业时 Out->Progress 与 Out->RtHandle 是作业的进度值与运行时队列句柄，没找到时 Out->Progress
// 为 0、Out->RtHandle 是组的运行时硬件上下文句柄。肇事作业是软件调度的作业时把它的 SubmissionFenceId 写进
// F->FenceId 并置 F->FenceValid（随后的 RkgGroupKillVm 不再另选）。自己拿 HwGate 共享与 SchedLock，不持锁调。
BOOLEAN RkgHwqFaultPlanFor(_In_ PRKG_ENGINE Eng, _Inout_ RKG_FAULT_INFO *F, _Out_ RKG_HWQ_FAULT_PLAN *Plan);


// ---- 优先级带与调度属性（hwq.c 的 DDI 入口；判定在 hwq_calc.c，落到组上在 group.c） -------------------------
// 三个槽位都在 2.4 接口块 [SDK: km/dispmprt.h]。SetupPriorityBands 与 SetContextSchedulingProperties 在 PASSIVE，
// NotifyFocusPresent 不高于 DISPATCH [SDK: shared/d3dkmddi.h 的 DXGKDDI_NOTIFYFOCUSPRESENT]。
DXGKDDI_SETUPPRIORITYBANDS             RkgDxgkSetupPriorityBands;            // DXGKARG_SETUPPRIORITYBANDS：四个带的宽限期、量子与目标占比
DXGKDDI_NOTIFYFOCUSPRESENT             RkgDxgkNotifyFocusPresent;            // 焦点出现，叫醒调度线程做一次让出检查
DXGKDDI_SETCONTEXTSCHEDULINGPROPERTIES RkgDxgkSetContextSchedulingProperties; // DXGKARG_SETCONTEXTSCHEDULINGPROPERTIES：带、REALTIME 级别、进程内优先级、量子、两个宽限期

// ---- 上下文挂起恢复（hwq.c 的 DDI 入口；判定在 hwq_calc.c，落到组上在 group.c） ------------------------------
// 两个槽位在 2.4 接口块 [SDK: km/dispmprt.h]，都在 PASSIVE [SDK: shared/d3dkmddi.h 的 DXGKDDI_SUSPENDCONTEXT 与 DXGKDDI_RESUMECONTEXT]。
// 这两个 DDI 只由系统在 HwSch 下调用，所以与其它硬件调度 DDI 一起只在 HwSch = 1 时挂表。
DXGKDDI_SUSPENDCONTEXT RkgDxgkSuspendContext;  // DXGKARG_SUSPENDCONTEXT：句柄 + 挂起栅栏；返回 STATUS_SUCCESS / STATUS_PENDING
DXGKDDI_RESUMECONTEXT  RkgDxgkResumeContext;   // DXGKARG_RESUMECONTEXT：句柄；清挂起标记并叫醒调度线程

// hwq.c：报 DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED [SDK: shared/d3dkmddi.h]，走 RkgNotifyInterrupt 的同步例程。
// hRtContext 是 SuspendContext 时记下的运行时句柄（完成中断带它），hDrvContext 是驱动句柄（只用于判定与日志），
// Destroyed 是组的 Destroyed 标志，Group 是组编号（日志用）。按 RkgHwqSuspendReportPlan 判定，不报的情形写一行原因。
// 调度线程确认 CSG SUSPEND 后调（持 HwGate 共享与 SchedLock，与进度栅栏上报同一口径）。前两次报之前先落盘一次日志，
// 报的这一步出事时日志文件的最后一行就是它。返回三种结果之一：送出去了、被引擎复位窗口压住、按计划不报。
#define RKG_HWQ_SUSP_OUT_SENT    0u   // 经同步例程送出去了
#define RKG_HWQ_SUSP_OUT_GATED   1u   // 引擎复位窗口压住：按组编号记进 hwq.c 的待补报表，ResumeHwEngine 关窗之后补报
#define RKG_HWQ_SUSP_OUT_SKIPPED 2u   // 按 RkgHwqSuspendReportPlan 不报（原因已写日志）
ULONG RkgHwqReportSuspendCompleted(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hRtContext, _In_opt_ HANDLE hDrvContext,
                                   _In_ ULONG64 Fence, _In_ ULONG Destroyed, _In_ ULONG Group);

// ---- 引擎复位与恢复（hwq.c 的 DDI 入口；核心复用 engreset.c 的 RkgEngineResetRun） ------------------------
// ResetHwEngine 在 2.2 接口块（PASSIVE）[SDK: km/dispmprt.h]，ResumeHwEngine 在 2.4 接口块（PASSIVE）
// [SDK: km/dispmprt.h]。两个槽位与其它硬件调度 DDI 一起只在 HwSch = 1 时挂表。
DXGKDDI_RESETHWENGINE  RkgDxgkResetHwEngine;   // DXGKARG_RESETHWENGINE：节点 0；复用单引擎复位并作废受影响的上下文
DXGKDDI_RESUMEHWENGINE RkgDxgkResumeHwEngine;  // DXGKARG_RESUMEHWENGINE：恢复其余上下文的调度，失败让系统整卡复位

// ---- 内核提交的栅栏（hwq.c 的 DDI 入口；判定与记录格式在 hwq_calc.c，执行在 paging.c） -----------------------
// SignalMonitoredFence（PASSIVE）[SDK: shared/d3dkmddi.h 的 DXGKDDI_SIGNALMONITOREDFENCE]。签名只有上下文与入参，没有适配器句柄——设备从
// RKG_CONTEXT 取。判定用 RkgHwqFencePlan；通过后把记录与 8 字节令牌追加到入参的当前位置并前移（与 BuildPagingBuffer
// 的约定相同），系统照前移后的缓冲长度提交。缓冲不足返回 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER，由系统换更大的缓冲重调；
// 其余拒绝返回 STATUS_INVALID_PARAMETER 并写原因。槽位在 2.5 接口块，与其它硬件调度 DDI 一起只在 HwSch = 1 时挂表。
DXGKDDI_SIGNALMONITOREDFENCE RkgDxgkSignalMonitoredFence;

// ---- 调度日志（hwq.c 的 DDI 与条目写入；group.c 在 SchedLock 下报状态变化） ------------------------------
// SetSchedulingLogBuffer 在 PASSIVE 调。缓冲由系统给内核 CPU VA；本驱动记录 GPU VA 但条目由 CPU 写。
// 系统解除缓冲时用条目数 0、CPU VA 为空调一次（适配器拆除，早于 StopDevice）；此后驱动不再写这块内存。
DXGKDDI_SETSCHEDULINGLOGBUFFER RkgDxgkSetSchedulingLogBuffer;
// hwq.c：清掉引擎上的缓冲记录，并把各组的日志去重状态复位，此后 RkgHwqSchedLogGroupState 不写。
// 解除 DDI 与停设备的防御清除共用；SchedLock 下做。返回 TRUE 表示调用前绑着缓冲，Out 收调用前的记录供调用者写日志行。
BOOLEAN RkgHwqSchedLogRelease(_In_ PRKG_ENGINE Eng, _Out_opt_ RKG_HWQ_SCHED_LOG_BOUND *Out);
// 写一个去重后的组状态。调用者持 SchedLock；未设缓冲、非 WDDM 组、没有内核上下文句柄或状态未变时不写。
// 时间取 RkgEngineReadTimestamp；命中 InterruptEntry 时经 RkgNotifyInterrupt 报 SCHEDULING_LOG_INTERRUPT。
VOID RkgHwqSchedLogGroupState(_In_ PRKG_ENGINE Eng, _Inout_ RKG_GROUP *G, _In_ ULONG State);
#endif
