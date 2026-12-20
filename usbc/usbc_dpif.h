// usbc_dpif.h：连接器驱动 rk3588usbc.sys 提供给 GPU 内核驱动的 DP 接口——设备接口 GUID、接口表与状态快照。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两个驱动共用本文件：连接器驱动（usbc/dpif.c）实现接口表，GPU 内核驱动包含本文件后按下面的步骤取得它。
//   1. 登记设备接口类 GUID_RK3588USBC_DP_INTERFACE 的到达通知；连接器驱动在 D0 期间启用该设备接口。
//   2. 接口到达后打开该设备，立即登记目标设备的移除通知：之后的查询接口与事件登记是锁外慢操作，
//      QUERY_REMOVE 或意外移除必须能在这期间撤销本次绑定。
//   3. 向它发 IRP_MN_QUERY_INTERFACE（InterfaceType 同为 GUID_RK3588USBC_DP_INTERFACE，
//      Size 为 sizeof(RK3588USBC_DP_INTERFACE)，Version 为 RK3588USBC_DP_INTERFACE_VERSION），取得接口表。
//   4. 登记事件回调。收到移除通知时注销事件、调 InterfaceDereference、注销目标通知、关闭设备。
// 接口表的全部函数在 PASSIVE_LEVEL 调用，调用方不得持有自旋锁。事件回调同样在 PASSIVE_LEVEL 运行，回调里只能
// 置内核事件，不能调接口表里的函数（连接器驱动在调回调时持有自己的锁）。
// 状态快照不含内核类型，主机单测也包含本文件核对布局；接口表只在内核里编译。
#pragma once

#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(USBC_HAVE_STDINT_TYPES)
#    define USBC_HAVE_STDINT_TYPES 1
typedef unsigned char  uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int   uint32_t;
#  endif
#else
#  include <stdint.h>
#endif

// 设备接口类与 IRP_MN_QUERY_INTERFACE 的接口类型共用一个 GUID：{8E6B1C52-7A0D-4F39-B6C4-2D9E5A1F3B70}。
#define RK3588USBC_DP_INTERFACE_GUID_TEXT "{8E6B1C52-7A0D-4F39-B6C4-2D9E5A1F3B70}"
#define RK3588USBC_DP_INTERFACE_GUID_INIT \
  { 0x8e6b1c52, 0x7a0d, 0x4f39, { 0xb6, 0xc4, 0x2d, 0x9e, 0x5a, 0x1f, 0x3b, 0x70 } }

#define RK3588USBC_DP_INTERFACE_VERSION  1u
#define RK3588USBC_DP_STATE_VERSION      1u

// 插头方向。
#define USBC_ORIENTATION_NONE    0u  // 没有对端
#define USBC_ORIENTATION_NORMAL  1u  // 正插：CC1 用于通信
#define USBC_ORIENTATION_FLIP    2u  // 反插：CC2 用于通信

// 引脚分配，数值与 DP 交替模式的字母顺序相同。本板支持 C、D、E。
#define USBC_PIN_ASSIGNMENT_NONE 0u
#define USBC_PIN_ASSIGNMENT_C    3u  // DP 4 通道
#define USBC_PIN_ASSIGNMENT_D    4u  // DP 2 通道加 USB3
#define USBC_PIN_ASSIGNMENT_E    5u  // DP 4 通道

// 状态快照。全部字段是取快照那一刻的值；HpdSeq 与 IrqHpdSeq 只增不减，调用方按差值判断有没有漏掉的变化。
typedef struct _RK3588USBC_DP_STATE {
  uint32_t Size;           // sizeof(RK3588USBC_DP_STATE)
  uint32_t Version;        // RK3588USBC_DP_STATE_VERSION
  uint32_t Available;      // 1 = 连接器驱动在 D0 且组合 PHY 的寄存器已映射
  uint32_t Attached;       // 1 = 有对端
  uint32_t Orientation;    // USBC_ORIENTATION_*
  uint32_t DpEntered;      // 1 = 已进入 DP 交替模式
  uint32_t DpConfigured;   // 1 = 已按某个引脚分配完成 DP 配置，且组合 PHY 已切到对应的模式
  uint32_t PinAssignment;  // USBC_PIN_ASSIGNMENT_*
  uint32_t DpLanes;        // DP 通道数：2 或 4；未配置为 0
  uint32_t HpdHigh;        // 1 = HPD 为高
  uint32_t HpdSeq;         // HPD 电平变化的累计次数
  uint32_t IrqHpdSeq;      // IRQ_HPD 的累计次数
  uint32_t DisplayOut;     // 1 = 系统通知 DP 输出已打开
  uint32_t PhyFailed;      // 1 = 组合 PHY 的最近一次切换失败
  uint32_t PhyLastStep;    // 失败的步号（USBC_PHY_STEP_*）；没有失败为 0
  uint32_t PhyLastValue;   // 失败时读到的寄存器值
} RK3588USBC_DP_STATE;     // 16 个 32 位字段，64 字节

#if defined(_KERNEL_MODE)

// 事件回调：连接器的 DP 状态有变化（接上、拔出、进入或退出 DP 模式、配置、HPD、IRQ_HPD、连接器不可用）。
// 回调不带内容，收到后调 QueryState 取快照。
typedef VOID RK3588USBC_DP_EVENT_CALLBACK (_In_opt_ PVOID CallbackContext);

typedef struct _RK3588USBC_DP_INTERFACE {
  // 标准接口头：Size、Version、Context、InterfaceReference、InterfaceDereference。下面各函数的第一个参数都是
  // Header.Context。
  INTERFACE Header;

  // 登记事件回调，最多两个订阅者。同一个 CallbackContext 重复登记时替换原有的回调。
  NTSTATUS (*RegisterEvent) (_In_ PVOID Context, _In_ RK3588USBC_DP_EVENT_CALLBACK *Callback,
                             _In_opt_ PVOID CallbackContext);
  // 注销事件回调。返回后该回调不会再被调用，也没有正在运行的调用。
  VOID (*UnregisterEvent) (_In_ PVOID Context, _In_opt_ PVOID CallbackContext);
  // 取状态快照。
  NTSTATUS (*QueryState) (_In_ PVOID Context, _Out_ RK3588USBC_DP_STATE *State);

  // 组合 PHY 的 DP 侧。除 DpPhyPowerOff 外，DpConfigured 为 0 时都返回 STATUS_DEVICE_NOT_READY；
  // 下电是例外：拔出之后配置已经清掉，GPU 内核驱动关输出时仍要能完成下电。
  // 上电：打开承载 DP 的 PHY 通道，写 VO0 GRF 的通道选择、AUX 极性与 HPD 模拟位。调用前 PD_VO0 必须已上电、
  // pclk_vo0grf 的门必须已开，否则返回 STATUS_DEVICE_NOT_READY。返回后可以发 AUX。
  NTSTATUS (*DpPhyPowerOn) (_In_ PVOID Context);
  NTSTATUS (*DpPhyPowerOff) (_In_ PVOID Context);
  // 设链路速率并等 ROPLL 锁定。LinkRateMbps 取 1620、2700、5400、8100；Lanes 取 1、2、4 且不大于 DpLanes。
  // 入参不合格返回 STATUS_INVALID_PARAMETER，ROPLL 不锁定返回 STATUS_IO_TIMEOUT。
  NTSTATUS (*DpPhySetRate) (_In_ PVOID Context, _In_ ULONG LinkRateMbps, _In_ ULONG Lanes, _In_ ULONG Ssc);
  // 设每个 DP 通道的摆幅与预加重，各 0～3，两者之和不大于 3。要先调过 DpPhySetRate。
  NTSTATUS (*DpPhySetVoltages) (_In_ PVOID Context, _In_ ULONG Lanes, _In_reads_(Lanes) const UCHAR *Swing,
                                _In_reads_(Lanes) const UCHAR *PreEmphasis);
} RK3588USBC_DP_INTERFACE;

#endif  // _KERNEL_MODE
