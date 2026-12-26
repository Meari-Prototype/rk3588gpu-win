// test_res.c：hosttest_hrx 的用例之一，覆盖资源解析与快照——注册表开关、常量与状态分类、_CRS 资源解析、
//   自映射块表、快照表、快照解码（Armbian 与 Windows 两组）与"能否上电""能否访问"两项判定。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-AVS-DRV（资源解析，hrx_calc.h）：真实输入为 HRX0 的 _CRS 的真实顺序
//   （docs/hdmi-rx/capture/controller/design.md "HRX-CAP-CTRL-ACPI ACPI 节点"一节）：
//   内存 0xFDEE0000 + 0x6000，中断 GSIV 211（电平、高有效、独占），GpioInt \_SB.GPI2
//   第 15 脚（双沿，转换后带 CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT 标志）。
//   开发板还没有 Windows 下的转换后读数，中断向量按 _CRS 字面值输入（211 与脚号 15）；
//   上板读数写进 controller/platform.md 的"开发板读数"一节后，作为第二组输入补进本文件。
//   其余各组按设计的规则表输入设想值：没有第二个中断、第二个中断不带 SECONDARY
//   标志、内存长度 0x5000（不足）、起点不是 0xFDEE0000、多一块内存、没有内存、
//   没有中断、多一个未知描述符、窗口长于 0x6000。
// - HRX-CAP-CTRL-REG（快照解码与判定，hrx_regs.h / hrx_calc.h）：
//   快照表（29 项的块与偏移，controller/design.md "快照"表）、
//   两组开发板实测输入（controller/platform.md "开发板读数"：Armbian 一组、Windows 运行中
//   一组；没有读数的项按该节说明处理，掩码如实）与全开、全关两组（输入设想值，覆盖
//   "能否上电"4 项与"能否访问"3 项的全部不满足分支）。频率按文档的母钟取值计算：
//   GPLL 1188 MHz、CPLL 1500 MHz、AUPLL 786.432 MHz、晶振 24 MHz；
//   clk_hdmitrx_refsrc 的半分频除数 = 码×2+3（Linux clk-half-divider.c 的公式）。
#include "hosttest_hrx.h"

// =====================================================================================================================
// 注册表开关的取值（hrx_calc.h 的 HrxSwitchValue）
// =====================================================================================================================
void
TestSwitches (void)
{
  Section("switches");
  // 开关只接受 0 与 1：读到的值不在 0、1 时按 0（缺省值同样是 0）。
  Check(HrxSwitchValue(0u) == 0u && HrxSwitchValue(1u) == 1u,
        "the switch keeps 0 and 1");
  Check(HrxSwitchValue(2u) == 0u && HrxSwitchValue(0xFFFFFFFFu) == 0u,
        "a value outside 0 and 1 becomes 0");
}

// =====================================================================================================================
// HdmiRxEnable 的缺省开启（hrx_calc.h 的 HrxSwitchEnableValue）
// =====================================================================================================================
void
TestSwitchEnable (void)
{
  uint32_t inv;

  Section("switch enable");
  // 开发板实测：判据开始前读回 HdmiRxEnable 为 'absent'（值不存在）——缺省开启。
  Check(HrxSwitchEnableValue(0u, 0u, &inv) == 1u && inv == 0u, "absent value: on (default 1), no reason line");
  Check(HrxSwitchEnableValue(1u, 0u, &inv) == 0u && inv == 0u, "0: off");
  // 开发板实测：判据写 1 之后读回 1。
  Check(HrxSwitchEnableValue(1u, 1u, &inv) == 1u && inv == 0u, "1: on");
  Check(HrxSwitchEnableValue(1u, 2u, &inv) == 1u && inv == 1u, "2: invalid, on with a reason line");
  Check(HrxSwitchEnableValue(1u, 0xFFFFFFFFu, &inv) == 1u && inv == 1u, "0xFFFFFFFF: invalid, on with a reason line");
  Check(HRX_SWITCH_ENABLE_DEFAULT == 1u, "the default is 1");
}

// =====================================================================================================================
// replug 各阶段毫秒差（hrx_calc.h 的 HrxElapsedMsFrom100ns）
// 开发板实测 replug 的 revoke_ms=4267109718 是 24 MHz QPC 出参除以 10000 当起点、再被 10 MHz 的
// 精确中断时间相减的下溢；同一个时钟的 100 ns 返回值与起点毫秒相减、倒挂保护返回 0。
// =====================================================================================================================
void
TestElapsedMs (void)
{
  Section("elapsed ms");
  // 正常毫秒差：起点 1,200,000 ms，结束 1,200,547 ms → 547 ms；不足 1 ms 的部分舍去。
  Check(HrxElapsedMsFrom100ns(12005470000ull, 1200000u) == 547u,
        "elapsed: 12005470000 (100 ns) from 1200000 ms -> 547 ms");
  Check(HrxElapsedMsFrom100ns(12005479999ull, 1200000u) == 547u,
        "elapsed: sub-millisecond ticks are dropped (547 ms)");
  // 同一毫秒：返回 0。
  Check(HrxElapsedMsFrom100ns(12000000000ull, 1200000u) == 0u,
        "elapsed: same millisecond -> 0");
  Check(HrxElapsedMsFrom100ns(12000009999ull, 1200000u) == 0u,
        "elapsed: same millisecond with 9999 x 100 ns -> 0");
  // 大开机秒数：30 天（2,592,000,000 ms，超过 32 位有符号整数）时差值仍正确。
  Check(HrxElapsedMsFrom100ns(25920001230000ull, 2592000000u) == 123u,
        "elapsed: 30 days uptime (2592000000 ms) -> 123 ms");
  // 输入早于起点：返回 0，不折成 42 亿级（旧算式 (uint32_t)(End/10000 - StartMs) 会得 0xFFFFFFFF）。
  Check(HrxElapsedMsFrom100ns(12000000000ull, 1200001u) == 0u,
        "elapsed: end 1 ms before the start -> 0, not a wrapped 4-billion value");
  Check(HrxElapsedMsFrom100ns(40000000000000ull, 4200000000u) == 0u,
        "elapsed: end 200,000,000 ms before a large 32-bit start -> 0, not a wrapped 4-billion value");
  {
    volatile uint64_t end100ns = 12000000000ull;
    volatile uint32_t oldStartMs = 1200001u;
    uint32_t          wrapped = (uint32_t)((end100ns / 10000ull) - oldStartMs);

    Check(wrapped == 0xFFFFFFFFu,
          "elapsed: the old unsigned subtraction reproduces the wrapped board reading (%u)", wrapped);
  }
}

// =====================================================================================================================
// 常量与状态分类
// =====================================================================================================================
void
TestConstants (void)
{
  Section("constants");
  Check(HRX_RES_TYPE_INTERRUPT == 2u && HRX_RES_TYPE_MEMORY == 3u,
        "descriptor types match wdm.h CmResourceTypeInterrupt / CmResourceTypeMemory");
  Check(HRX_RES_FLAG_SECONDARY == 0x10u,
        "secondary flag matches wdm.h CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT (0x10)");
  Check(HRX_CTRL_WINDOW_BASE == 0xFDEE0000ull && HRX_CTRL_WINDOW_MIN == 0x6000u,
        "controller window base 0xFDEE0000, minimum length 0x6000");
  Check(!HrxResourceFailed(HRX_RES_OK) && !HrxResourceFailed(HRX_RES_NO_SECOND_INTERRUPT) &&
        !HrxResourceFailed(HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY),
        "statuses 0..15 continue startup (0 fully qualified, 1..2 fall back to 5V polling)");
  Check(HrxResourceFailed(HRX_RES_MEMORY_NOT_ONE) && HrxResourceFailed(HRX_RES_MEMORY_BAD_BASE) &&
        HrxResourceFailed(HRX_RES_MEMORY_BAD_LENGTH) && HrxResourceFailed(HRX_RES_NO_INTERRUPT),
        "statuses 16..19 fail startup");
  // PHY_CONFIG 的两位：清它们之后板上读数 0x103 -> 0x100（HDMI_DISABLE 仍为 1）。
  Check(HRX_CTRL_PHY_CONFIG == 0x00C0u && HRX_CTRL_PHY_RESET_BIT == 0u && HRX_CTRL_PHY_PDDQ_BIT == 1u &&
        HRX_CTRL_PHY_WAKE_MASK == 0x00000003u,
        "PHY_CONFIG at 0x00C0, PHY_RESET bit 0, PHY_PDDQ bit 1, wake mask 0x3");
  Check(HrxCtrlUpdateValue(0x00000103u, HRX_CTRL_PHY_WAKE_MASK, 0u) == 0x00000100u &&
        HrxCtrlUpdateValue(0x00000100u, HRX_CTRL_PHY_WAKE_MASK, HRX_CTRL_PHY_WAKE_MASK) == 0x00000103u,
        "PHY wake clears bits 0..1 (0x103 -> 0x100), restore sets them again (0x100 -> 0x103)");
}

// =====================================================================================================================
// HRX0 的 _CRS 真实顺序
// =====================================================================================================================
void
TestRealCrs (void)
{
  // _CRS 的描述符按原样摊平：内存、GSIV 211 的中断（电平、标志 0）、GPI2 脚 15 的
  // GPIO 中断（转换后带 SECONDARY 标志）。向量取 _CRS 字面值（见文件头说明）。
  static const HRX_RESOURCE_DESC Crs[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
  };
  HRX_RESOURCE_PARSE r = HrxParseResources(Crs, 3u);

  Section("real CRS");
  Check(r.Status == HRX_RES_OK && !HrxResourceFailed(r.Status), "the real _CRS order parses fully qualified (status %u)", r.Status);
  Check(r.WindowBase == 0xFDEE0000ull && r.WindowLength == 0x6000u,
        "window is the memory descriptor 0xFDEE0000+0x6000");
  Check(r.DmaIndex == 1, "first interrupt (GSIV 211) is dma, descriptor index 1");
  Check(r.FiveVIndex == 2, "second interrupt (GPI2 pin 15 with secondary flag) is 5V, descriptor index 2");
  Check(r.IgnoredCount == 0u && r.IgnoredIndex == -1, "nothing ignored");
}

// =====================================================================================================================
// 失败组：设备启动失败（Start 返回 STATUS_DEVICE_CONFIGURATION_ERROR）
// =====================================================================================================================
void
TestFailures (void)
{
  // 内存长度 0x5000，不足 0x6000（任务单的边界取值）。
  static const HRX_RESOURCE_DESC ShortMem[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x5000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
  };
  // 起点不是 0xFDEE0000。
  static const HRX_RESOURCE_DESC WrongBase[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDE00000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
  };
  // 多一块内存：第二块排在两个中断之后（未知设备多声明的内存）。
  static const HRX_RESOURCE_DESC TwoMem[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
    { HRX_RES_TYPE_MEMORY,    0xFD8D8000ull, 0x1000u, 0u,   0u },
  };
  // 一块内存都没有。
  static const HRX_RESOURCE_DESC NoMem[] = {
    { HRX_RES_TYPE_INTERRUPT, 0u, 0u, 211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u, 0u, 15u,  HRX_RES_FLAG_SECONDARY },
  };
  // 只有一块内存，没有任何中断。
  static const HRX_RESOURCE_DESC NoInt[] = {
    { HRX_RES_TYPE_MEMORY, 0xFDEE0000ull, 0x6000u, 0u, 0u },
  };
  HRX_RESOURCE_PARSE r;

  Section("failures");
  r = HrxParseResources(ShortMem, 3u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_BAD_LENGTH,
        "memory length 0x5000 (< 0x6000) -> status %u, startup fails", r.Status);
  Check(r.BadIndex == 0 && r.WindowBase == 0ull && r.WindowLength == 0u,
        "bad descriptor is the memory at index 0, window stays unset");

  r = HrxParseResources(WrongBase, 3u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_BAD_BASE && r.BadIndex == 0,
        "memory start 0xFDE00000 (not 0xFDEE0000) -> status %u, bad descriptor index 0", r.Status);

  r = HrxParseResources(TwoMem, 4u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_NOT_ONE,
        "two memory descriptors -> status %u, startup fails", r.Status);
  Check(r.BadIndex == 3, "the offending one is the second memory block at index 3");

  r = HrxParseResources(NoMem, 2u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_NOT_ONE && r.BadIndex == -1,
        "no memory descriptor -> status %u, no descriptor to blame (index -1)", r.Status);

  r = HrxParseResources(NoInt, 1u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_NO_INTERRUPT && r.BadIndex == -1,
        "no interrupt descriptor -> status %u, startup fails", r.Status);
}

// =====================================================================================================================
// 5V 缺失组：设备仍然启动，5V 改为轮询
// =====================================================================================================================
void
TestFiveVPolling (void)
{
  // 没有第二个中断。
  static const HRX_RESOURCE_DESC NoSecond[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
  };
  // 第二个中断不带 SECONDARY 标志（不是 GPIO 中断）。
  static const HRX_RESOURCE_DESC NoFlag[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      212u, 0u },
  };
  HRX_RESOURCE_PARSE r;

  Section("5V polling");
  r = HrxParseResources(NoSecond, 2u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_NO_SECOND_INTERRUPT,
        "no second interrupt -> status %u, device still starts, 5V by polling", r.Status);
  Check(r.FiveVIndex == -1 && r.DmaIndex == 1 && r.WindowBase == 0xFDEE0000ull,
        "5V index stays -1, dma and window parse as usual");

  r = HrxParseResources(NoFlag, 3u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY,
        "second interrupt without secondary flag -> status %u, 5V by polling", r.Status);
  Check(r.FiveVIndex == -1, "5V index stays -1");
}

// =====================================================================================================================
// 忽略与窗口边界
// =====================================================================================================================
void
TestIgnored (void)
{
  // 多一个未知描述符：类型 1（wdm.h 的 CmResourceTypePort），排在 _CRS 之后。
  static const HRX_RESOURCE_DESC ExtraPort[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
    { 1u,                     0u,            0u,      0u,   0u },
  };
  // 窗口长于最小值：长度不小于 0x6000 即合格，映射按实有长度建立。
  static const HRX_RESOURCE_DESC BigWindow[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x10000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,       211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,       15u,  HRX_RES_FLAG_SECONDARY },
  };
  HRX_RESOURCE_PARSE r;

  Section("ignored");
  r = HrxParseResources(ExtraPort, 4u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_OK,
        "an unknown descriptor (type 1) is ignored, device still starts");
  Check(r.IgnoredCount == 1u && r.IgnoredIndex == 3,
        "one descriptor ignored, the first (and only) at index 3");
  Check(r.WindowBase == 0xFDEE0000ull && r.DmaIndex == 1 && r.FiveVIndex == 2,
        "memory and interrupts parse as usual despite the ignored descriptor");

  Section("window size");
  r = HrxParseResources(BigWindow, 3u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_OK && r.WindowLength == 0x10000u,
        "window length above the minimum is kept (0x10000)");
}

// =====================================================================================================================
// 自映射块表
// =====================================================================================================================
void
TestBlockTable (void)
{
  int i;

  Section("block table");
  Check(HRX_BLOCK_COUNT == 8, "eight blocks: controller plus seven fixed ones");
  Check(HRX_BLOCK_CONTROLLER == 0 && HRX_BLOCK_PMU1 == 1 && HRX_BLOCK_CRU == 2 &&
        HRX_BLOCK_PMU1CRU == 3 && HRX_BLOCK_SYS_GRF == 4 && HRX_BLOCK_VO1_GRF == 5 &&
        HRX_BLOCK_BUS_IOC == 6 && HRX_BLOCK_GPIO2 == 7,
        "block indices follow the design table order");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_CONTROLLER].Name, "controller") == 0 &&
        HrxBlockDesc[HRX_BLOCK_CONTROLLER].Base == 0ull && HrxBlockDesc[HRX_BLOCK_CONTROLLER].Length == 0u,
        "controller row is the placeholder filled from resource parsing");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_PMU1].Name, "pmu1") == 0 &&
        HrxBlockDesc[HRX_BLOCK_PMU1].Base == 0xFD8D8000ull && HrxBlockDesc[HRX_BLOCK_PMU1].Length == 0x1000u,
        "pmu1 at 0xFD8D8000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_CRU].Name, "cru") == 0 &&
        HrxBlockDesc[HRX_BLOCK_CRU].Base == 0xFD7C0000ull && HrxBlockDesc[HRX_BLOCK_CRU].Length == 0x1000u,
        "cru at 0xFD7C0000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_PMU1CRU].Name, "pmu1cru") == 0 &&
        HrxBlockDesc[HRX_BLOCK_PMU1CRU].Base == 0xFD7F0000ull && HrxBlockDesc[HRX_BLOCK_PMU1CRU].Length == 0x1000u,
        "pmu1cru at 0xFD7F0000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_SYS_GRF].Name, "sys_grf") == 0 &&
        HrxBlockDesc[HRX_BLOCK_SYS_GRF].Base == 0xFD58C000ull && HrxBlockDesc[HRX_BLOCK_SYS_GRF].Length == 0x1000u,
        "sys_grf at 0xFD58C000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_VO1_GRF].Name, "vo1_grf") == 0 &&
        HrxBlockDesc[HRX_BLOCK_VO1_GRF].Base == 0xFD5A8000ull && HrxBlockDesc[HRX_BLOCK_VO1_GRF].Length == 0x1000u,
        "vo1_grf at 0xFD5A8000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_BUS_IOC].Name, "bus_ioc") == 0 &&
        HrxBlockDesc[HRX_BLOCK_BUS_IOC].Base == 0xFD5F8000ull && HrxBlockDesc[HRX_BLOCK_BUS_IOC].Length == 0x3000u,
        "bus_ioc maps 0x3000 bytes covering VCCIO3_5_IOC (0xFD5FA000+0x1000)");
  Check(HrxBlockDesc[HRX_BLOCK_BUS_IOC].Base + HrxBlockDesc[HRX_BLOCK_BUS_IOC].Length == 0xFD5FA000ull + 0x1000ull,
        "bus_ioc mapping ends exactly past VCCIO3_5_IOC");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_GPIO2].Name, "gpio2") == 0 &&
        HrxBlockDesc[HRX_BLOCK_GPIO2].Base == 0xFEC30000ull && HrxBlockDesc[HRX_BLOCK_GPIO2].Length == 0x1000u,
        "gpio2 at 0xFEC30000+0x1000");
  for (i = 0; i < HRX_BLOCK_COUNT; i++) {
    Check(HrxBlockDesc[i].Name != NULL && HrxBlockDesc[i].Name[0] != '\0',
          "block %d has a name for logs and diagnostics", i);
  }
}

// =====================================================================================================================
// 快照表与状态常量（HRX-CAP-CTRL-REG）：29 项的块与偏移照 controller/design.md 的"快照"表
// =====================================================================================================================
void
TestSnapshotTable (void)
{
  static const struct {
    uint8_t  Block;
    uint16_t Offset;
  } Want[HRX_SNAP_COUNT] = {
    { HRX_BLOCK_PMU1,    0x150 },
    { HRX_BLOCK_PMU1,    0x290 },
    { HRX_BLOCK_CRU,     0x500 },
    { HRX_BLOCK_CRU,     0x504 },
    { HRX_BLOCK_CRU,     0x528 },
    { HRX_BLOCK_CRU,     0x52C },
    { HRX_BLOCK_CRU,     0x530 },
    { HRX_BLOCK_CRU,     0x574 },
    { HRX_BLOCK_CRU,     0x844 },
    { HRX_BLOCK_CRU,     0x8EC },
    { HRX_BLOCK_CRU,     0x8F0 },
    { HRX_BLOCK_CRU,     0x8F4 },
    { HRX_BLOCK_CRU,     0x904 },
    { HRX_BLOCK_CRU,     0xAEC },
    { HRX_BLOCK_CRU,     0xAF0 },
    { HRX_BLOCK_CRU,     0xAF4 },
    { HRX_BLOCK_CRU,     0xB04 },
    { HRX_BLOCK_PMU1CRU, 0x33C },
    { HRX_BLOCK_PMU1CRU, 0x810 },
    { HRX_BLOCK_SYS_GRF, 0x304 },
    { HRX_BLOCK_SYS_GRF, 0x384 },
    { HRX_BLOCK_VO1_GRF, 0x004 },
    { HRX_BLOCK_VO1_GRF, 0x008 },
    { HRX_BLOCK_BUS_IOC, 0x04C },
    { HRX_BLOCK_BUS_IOC, 0x078 },
    { HRX_BLOCK_BUS_IOC, 0x07C },
    { HRX_BLOCK_BUS_IOC, 0x2124 },   // VCCIO3_5_IOC（bus_ioc 映射块 +0x2000 起）
    { HRX_BLOCK_BUS_IOC, 0x213C },
    { HRX_BLOCK_GPIO2,   0x070 },
  };
  int i;
  int tableOk = 1;
  int namesOk = 1;

  Section("snapshot table");
  Check(HRX_SNAP_COUNT == 29u, "the snapshot holds 29 registers");
  for (i = 0; i < (int)HRX_SNAP_COUNT; i++) {
    if (HrxSnapRegs[i].Block != Want[i].Block || HrxSnapRegs[i].Offset != Want[i].Offset) {
      tableOk = 0;
      Check(0, "snapshot entry %d: want block %d offset 0x%03X, got block %d offset 0x%03X",
            i, (int)Want[i].Block, (unsigned)Want[i].Offset,
            (int)HrxSnapRegs[i].Block, (unsigned)HrxSnapRegs[i].Offset);
    }
  }
  if (tableOk) {
    Check(1, "all 29 entries match the design table order (blocks and offsets)");
  }
  for (i = 0; i < (int)HRX_SNAP_COUNT; i++) {
    if (HrxSnapRegs[i].Name == NULL || HrxSnapRegs[i].Name[0] == '\0') {
      namesOk = 0;
    }
  }
  Check(namesOk, "every snapshot entry has a name for logs and diagnostics");
  Check(HRX_PLL_GPLL_HZ == 1188000000ull && HRX_PLL_CPLL_HZ == 1500000000ull &&
        HRX_PLL_AUPLL_HZ == 786432000ull && HRX_XTAL_HZ == 24000000ull,
        "parent clock frequencies: GPLL 1188 MHz, CPLL 1500 MHz, AUPLL 786.432 MHz, crystal 24 MHz");
  Check(HRX_CTRL_STATE_OFF == 0u && HRX_CTRL_STATE_FAILED == 4u, "control states: OFF = 0, FAILED = 4");
  // 判定结果的无寄存器/无位标记不与任何实有的下标或位号相撞。
  Check(HRX_SNAP_REG_NONE > HRX_SNAP_COUNT && HRX_SNAP_BIT_NONE > 31u,
        "NONE markers (0xFFFFFFFF) never collide with real indices or bit numbers");
  // 接收控制器自身：EDID 存储与 HPD 的偏移与位（registers.md 的"控制与状态寄存器"
  // "帧 DMA 与 EDID 寄存器"两表；写序列见 design.md 的"写入与回读""HPD"）。
  Check(HRX_CTRL_CORE_CONFIG == 0x0050u && HRX_CTRL_SCDC_CONFIG == 0x0580u,
        "CORE_CONFIG at 0x0050 (HPD level), SCDC_CONFIG at 0x0580 (HPDLOW, POWERPROVIDED)");
  Check(HRX_CTRL_DMA_CONFIG10 == 0x4424u && HRX_CTRL_DMA_CONFIG11 == 0x4428u &&
        HRX_CTRL_DMA_STATUS14 == 0x4464u,
        "DMA_CONFIG10 at 0x4424 (EDID write data), DMA_CONFIG11 at 0x4428, DMA_STATUS14 at 0x4464");
  Check(HRX_CTRL_HPDLOW_BIT == 1u && HRX_CTRL_EDID_READ_EN_BIT == 8u &&
        HRX_CTRL_EDID_WRITE_EN_BIT == 7u && HRX_CTRL_EDID_SLAVE_ADDR_MASK == 0x7Fu &&
        HRX_CTRL_EDID_SLAVE_ADDR == 0x50u,
        "HPDLOW bit 1, EDID_READ_EN bit 8, EDID_WRITE_EN bit 7, slave address field [6:0] = 0x50");
  // 读改写用的掩码：位号是位移用的小整数，掩码是该位在寄存器里的取值。位号 1 的掩码是 2，
  // 位号 7、8 的掩码是 0x80、0x100。驱动把这几个掩码传给 HrxHwCtrlUpdateBits。
  Check(HRX_CTRL_HPDLOW_MASK == 0x00000002u && HRX_CTRL_EDID_WRITE_EN_MASK == 0x00000080u &&
        HRX_CTRL_EDID_READ_EN_MASK == 0x00000100u && HRX_CTRL_EDID_EN_MASK == 0x00000180u &&
        HRX_CTRL_EDID_CFG_MASK == 0x000001FFu,
        "read-modify-write masks: HPDLOW 2, WRITE_EN 0x80, READ_EN 0x100, both 0x180, with address 0x1FF");
}

// =====================================================================================================================
// 快照解码：Armbian 实测一组（platform.md "开发板读数"）
// =====================================================================================================================
void
TestDecodeArmbian (void)
{
  // Armbian 厂商内核、接收控制器驱动已加载、未采集时的读数（platform.md 的表）。
  // PMU1CRU 两项没有读数，按该节说明取同一时刻的时钟树：[6:0] = 0、bit11 = 0，即两项为 0。
  // 其余各项（SYS_GRF、VO1_GRF、IOC、GPIO2）没有读数，掩码如实为 0。
  static const uint32_t V[HRX_SNAP_COUNT] = {
    0x00000441u,  // PMU1 0x150：bit3 = 0，PD_VO1 请求上电
    0xFEDF0001u,  // PMU1 0x290：bit18 = 1，PD_VO1 已上电
    0x00001140u,  // CLKSEL_CON(128)
    0x00000940u,  // CLKSEL_CON(129)
    0x0000000Bu,  // CLKSEL_CON(138)
    0x0749BFABu,  // CLKSEL_CON(139)
    0x00000000u,  // CLKSEL_CON(140)
    0x0000008Bu,  // CLKSEL_CON(157)
    0x000001C0u,  // CLKGATE_CON(17)
    0x0000D048u,  // CLKGATE_CON(59)
    0x000006FEu,  // CLKGATE_CON(60)
    0x00002000u,  // CLKGATE_CON(61)
    0x000000FFu,  // CLKGATE_CON(65)
    0x00000000u,  // SOFTRST_CON(59)
    0x00000000u,  // SOFTRST_CON(60)
    0x00000000u,  // SOFTRST_CON(61)
    0x00000000u,  // SOFTRST_CON(65)
    0x00000000u,  // PMU_CLKSEL_CON(15)（按该节说明取 0）
    0x00000000u,  // PMU_CLKGATE_CON(4)（按该节说明取 0）
    0u, 0u,       // SYS_GRF 0x304、0x384（未读）
    0u, 0u,       // VO1_GRF 0x004、0x008（未读）
    0u, 0u, 0u,   // BUS_IOC 0x04C、0x078、0x07C（未读）
    0u, 0u,       // VCCIO3_5_IOC 0x124、0x13C（未读）
    0u,           // GPIO2 0x070（未读）
  };
  // 已读：PMU1（0..1）、CRU（2..16）、PMU1CRU（17..18）。
  const uint32_t   mask = 0x0007FFFFu;
  HRX_SNAPSHOT     s = MakeSnap(V, mask, 1u);
  HRX_SNAP_DECODE  d;
  HRX_GATE_CHECK   c;

  Section("decode: Armbian");
  HrxDecodeSnapshot(&s, &d);
  Check(d.PdVo1Request == 0u && d.PdVo1Powered == 1u, "PD_VO1: request on (bit3 = 0), powered (bit18 = 1)");
  Check(d.AclkRootSrc == 1u && d.AclkRootDiv == 3u && d.AclkRootHz == 500000000u,
        "aclk_hdmirx_root = CPLL / 3 = 500000000 Hz ([12:7] = 0x22)");
  Check(d.Hdcp1RootSrc == 2u && d.Hdcp1RootDiv == 1u, "aclk_hdcp1_root source 2 (clk_hdmitrx_refsrc) / 1");
  Check(d.RefsrcSrc == 1u && d.RefsrcDivCode == 2u, "clk_hdmitrx_refsrc = CPLL half divider, code 2 (0x574 = 0x8B)");
  Check(d.RefsrcHz == 428571429u, "clk_hdmitrx_refsrc = ceil(2 x 1500 MHz / (2 x 2 + 3)) = 428571429 Hz");
  Check(d.Hdcp1RootHz == 428571429u, "aclk_hdcp1_root = clk_hdmitrx_refsrc / 1 = 428571429 Hz");
  Check(d.AudSrc == 0u && d.AudDiv == 12u && d.AudSrcHz == 99000000u,
        "clk_hdmirx_aud_src = GPLL / 12 = 99000000 Hz (0x528 = 0x0B)");
  Check(d.AudFracNum == 0x0749u && d.AudFracDen == 0xBFABu && d.AudFracSel == 0u,
        "audio fractional divider num 0x0749 den 0xBFAB, not selected (0x530 bit0 = 0)");
  Check(d.AudHz == 99000000u, "CLK_HDMIRX_AUD takes the direct source, 99000000 Hz");
  Check(d.CrParaSrc == 0u && d.CrParaDiv == 1u && d.CrParaHz == 24000000u,
        "CLK_CR_PARA = crystal / 1 = 24000000 Hz (PMU_CLKSEL_CON(15) [6:0] = 0)");
  Check(d.GatePclkGpio2 == 0u, "PCLK_GPIO2 gate open (0x844 bit0 = 0)");
  Check(d.GatePclkVo1Grf == 1u, "PCLK_VO1GRF gate closed (0x8EC bit12 = 1)");
  Check(d.GateAclkHdcp1Root == 0u && d.GateAclkHdmirxRoot == 0u && d.GateHclkVo1Root == 0u &&
        d.GatePclkVo1Root == 0u && d.GatePclkVo1SRoot == 0u && d.GateHclkVo1 == 0u,
        "VO1 parent gates in 0x8EC bits 0/1/2/4/5/9 all open");
  Check(d.GateHclkI2s7 == 0u && d.GateMclkI2s7Rx == 1u, "I2S7: HCLK open (0x8F0 bit0 = 0), MCLK closed (bit3 = 1)");
  Check(d.GateAclkHdmirx == 0u && d.GatePclkHdmirx == 0u && d.GateClkHdmirxRef == 0u &&
        d.GateAudSrc == 0u && d.GateClkHdmirxAud == 0u && d.GateAudFrac == 1u,
        "0x8F4: receiver gates 9..12 and 14 open, fractional divider gate 13 closed");
  Check(d.GatePclkSHdmirx == 0u && d.GateClkHdmitrxRefsrc == 0u,
        "0x904: PCLK_S_HDMIRX (bit8) and clk_hdmitrx_refsrc (bit9) open");
  Check(d.GateClkCrPara == 0u, "CLK_CR_PARA gate open (PMU_CLKGATE_CON(4) bit11 = 0)");
  Check(d.RstBiu == 0u && d.RstAxi == 0u && d.RstApb == 0u && d.RstRef == 0u && d.RstPSHdmirx == 0u,
        "all five resets released (four reset registers read 0)");
  Check(d.MuxD1 == 0u && d.MuxD2 == 0u && d.MuxD3 == 0u && d.MuxD4 == 0u && d.MuxGpio2B7 == 0u &&
        d.PullD1 == 0u && d.PullD2 == 0u && d.PullD3 == 0u && d.PullD4 == 0u,
        "IOC not read: mux and pull fields stay 0 (check the mask first)");
  Check(d.FiveVValid == 0u, "GPIO2 not read: 5V level marked invalid");
  // 两项判定：platform.md 写明"在此输入下两项判定都应通过"（读数器保证 Valid = 1 时
  // PMU、CRU、PMU1CRU、IOC 四块已读；此处掩码缺的只是条件读的 VO1_GRF 与 GPIO2）。
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == 0u, "power check passes on the Armbian readings (item %u)", c.Item);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == 0u, "access check passes on the Armbian readings (item %u)", c.Item);
}

// =====================================================================================================================
// 快照解码：Windows 运行中实测一组（platform.md "开发板读数"第二组）
// =====================================================================================================================
void
TestDecodeWindows (void)
{
  // Windows 运行中（GPU 内核驱动显示两个 HDMI 输出口，本模块没有驱动）的读数。
  // PMU1CRU 0x33C、SYS_GRF 0x384、VO1_GRF 两项、IOC 五项没有读数（现有读工具不覆盖），
  // 掩码如实为 0；其余照表输入。
  static const uint32_t V[HRX_SNAP_COUNT] = {
    0x00000000u,  // PMU1 0x150：bit3 = 0
    0xFFFF8003u,  // PMU1 0x290：bit18 = 1
    0x00001140u,  // CLKSEL_CON(128)：与 Armbian 相同
    0x00000140u,  // CLKSEL_CON(129)：bit11 = 0（I2S7 的源与 Armbian 不同）
    0x00000003u,  // CLKSEL_CON(138)：GPLL ÷4
    0x03355460u,  // CLKSEL_CON(139)：分子 0x0335、分母 0x5460
    0x000000A0u,  // CLKSEL_CON(140)：bit0 = 0
    0x0000008Bu,  // CLKSEL_CON(157)：与 Armbian 相同
    0x00000000u,  // CLKGATE_CON(17)
    0x00000000u,  // CLKGATE_CON(59)
    0x00000000u,  // CLKGATE_CON(60)
    0x00000000u,  // CLKGATE_CON(61)
    0x00000000u,  // CLKGATE_CON(65)
    0x00000000u,  // SOFTRST_CON(59)
    0x00000000u,  // SOFTRST_CON(60)
    0x00000000u,  // SOFTRST_CON(61)
    0x00000000u,  // SOFTRST_CON(65)
    0u,           // PMU_CLKSEL_CON(15)（未读）
    0x00000000u,  // PMU_CLKGATE_CON(4)：bit11 = 0
    0x00000000u,  // SYS_GRF 0x304
    0u,           // SYS_GRF 0x384（未读）
    0u, 0u,       // VO1_GRF 0x004、0x008（未读）
    0u, 0u, 0u,   // BUS_IOC 0x04C、0x078、0x07C（未读）
    0u, 0u,       // VCCIO3_5_IOC 0x124、0x13C（未读）
    0xFF1137CBu,  // GPIO2 0x070：bit15 = 0，GPIO2_B7 读为低
  };
  // 已读：PMU1（0..1）、CRU（2..16）、PMU_CLKGATE_CON(4)（18）、SYS_GRF 0x304（19）、GPIO2（28）。
  const uint32_t   mask = 0x0001FFFFu | 0x00040000u | 0x00080000u | 0x10000000u;
  HRX_SNAPSHOT     s = MakeSnap(V, mask, 1u);
  HRX_SNAP_DECODE  d;
  HRX_GATE_CHECK   c;

  Section("decode: Windows");
  HrxDecodeSnapshot(&s, &d);
  Check(d.PdVo1Request == 0u && d.PdVo1Powered == 1u, "PD_VO1 powered (0x290 bit18 = 1)");
  Check(d.AclkRootDiv == 3u && d.AclkRootHz == 500000000u, "aclk_hdmirx_root = CPLL / 3, same as Armbian");
  Check(d.AudSrc == 0u && d.AudDiv == 4u && d.AudSrcHz == 297000000u,
        "clk_hdmirx_aud_src = GPLL / 4 = 297000000 Hz (0x528 = 0x03)");
  Check(d.AudFracNum == 0x0335u && d.AudFracDen == 0x5460u && d.AudFracSel == 0u,
        "audio fractional divider num 0x0335 den 0x5460, not selected");
  Check(d.RefsrcHz == 428571429u, "clk_hdmitrx_refsrc = 428571429 Hz (0x574 = 0x8B, same as Armbian)");
  Check(d.GatePclkGpio2 == 0u && d.GatePclkVo1Grf == 0u && d.GateAudFrac == 0u,
        "all gates open (0x844, 0x8EC, 0x8F0, 0x8F4, 0x904 read 0)");
  Check(d.RstBiu == 0u && d.RstAxi == 0u && d.RstApb == 0u && d.RstRef == 0u && d.RstPSHdmirx == 0u,
        "all resets released");
  Check(d.FiveVValid == 1u && d.FiveVLevel == 0u,
        "GPIO2_B7 reads low (bit15 = 0), i.e. 5V present by the board polarity");
  // platform.md：这组读数下"能否上电"的第 2、3 项与"能否访问"的第 2、3 项都已满足。
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == 0u, "power check passes (item %u)", c.Item);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == 0u, "access check passes (item %u)", c.Item);
}

// =====================================================================================================================
// "能否上电"的 4 项逐项（全开通过 + 每项一个不满足的分支）
// =====================================================================================================================
void
TestPowerGate (void)
{
  uint32_t       v[HRX_SNAP_COUNT];
  HRX_SNAPSHOT   s;
  HRX_GATE_CHECK c;
  const uint32_t all = 0x1FFFFFFFu;  // 29 项全部已读

  Section("power gate");
  FillAllOn(v);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == 0u, "all on: power check passes");
  Check(HrxCheckAccessReady(&s).Item == 0u, "all on: access check passes too");

  // 第 1 项：快照无效（设想输入：读数器在某块未映射时给出 Valid = 0）。
  s = MakeSnap(v, all, 0u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_VALID && c.Reg == HRX_SNAP_REG_NONE,
        "invalid snapshot -> item %u, no register to blame", c.Item);

  // 第 2 项之一：0x150 bit3 = 1（请求下电）。
  FillAllOn(v);
  v[HRX_SNAP_PMU1_150] = 0x00000008u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1 && c.Reg == HRX_SNAP_PMU1_150 && c.Bit == HRX_PMU1_PD_VO1_REQ_BIT &&
        c.Value == 0x00000008u,
        "0x150 bit3 = 1 -> item %u, register %u, bit %u, value 0x%08X", c.Item, c.Reg, c.Bit, c.Value);

  // 第 2 项之二：0x290 bit18 = 0（未上电）。
  FillAllOn(v);
  v[HRX_SNAP_PMU1_290] = 0x00000000u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1 && c.Reg == HRX_SNAP_PMU1_290 && c.Bit == HRX_PMU1_PD_VO1_DONE_BIT,
        "0x290 bit18 = 0 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之一：CLKGATE_CON(59) bit0（aclk_hdcp1_root 的父时钟门控）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_59] = 0x00000001u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PARENTS && c.Reg == HRX_SNAP_CLKGATE_59 && c.Bit == 0u,
        "0x8EC bit0 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之二：CLKGATE_CON(59) bit9（HCLK_VO1）关闭——检查顺序中最后一位。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_59] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PARENTS && c.Reg == HRX_SNAP_CLKGATE_59 && c.Bit == 9u,
        "0x8EC bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之三：CLKGATE_CON(65) bit9（clk_hdmitrx_refsrc）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_65] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PARENTS && c.Reg == HRX_SNAP_CLKGATE_65 && c.Bit == 9u,
        "0x904 bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 4 项：状态是 FAILED（回退失败后寄存器状态未知）。
  FillAllOn(v);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_FAILED);
  Check(c.Item == HRX_PWR_ITEM_STATE && c.Reg == HRX_SNAP_REG_NONE && c.Value == HRX_CTRL_STATE_FAILED,
        "state FAILED -> item %u, no register, value = state %u", c.Item, c.Value);

  // PMU1 未读（构造输入：读数器在块未映射时先给第 1 项；这里验证判定不把未读当 0）。
  FillAllOn(v);
  s = MakeSnap(v, all & ~((1u << HRX_SNAP_PMU1_150) | (1u << HRX_SNAP_PMU1_290)), 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1 && c.Reg == HRX_SNAP_PMU1_150 && c.Bit == HRX_SNAP_BIT_NONE,
        "PMU1 unread -> item %u, register %u, no bit", c.Item, c.Reg);
}

// =====================================================================================================================
// "能否访问"的 3 项逐项（第 1 项复用"能否上电"的第 2、3 项）
// =====================================================================================================================
void
TestAccessGate (void)
{
  uint32_t       v[HRX_SNAP_COUNT];
  HRX_SNAPSHOT   s;
  HRX_GATE_CHECK c;
  const uint32_t all = 0x1FFFFFFFu;

  Section("access gate");
  // 第 1 项：PD_VO1 不满足时按"能否访问"的第 1 项报出（寄存器与位照带）。
  FillAllOn(v);
  v[HRX_SNAP_PMU1_150] = 0x00000008u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_POWER && c.Reg == HRX_SNAP_PMU1_150 && c.Bit == HRX_PMU1_PD_VO1_REQ_BIT,
        "power item unmet -> access item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之一：CLKGATE_CON(61) bit9（ACLK_HDMIRX）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_61] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_61 && c.Bit == 9u,
        "0x8F4 bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之二：CLKGATE_CON(61) bit11（CLK_HDMIRX_REF）关闭（bit9、bit10 开时才轮到它）。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_61] = (1u << 11);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_61 && c.Bit == 11u,
        "0x8F4 bit11 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之三：CLKGATE_CON(65) bit8（PCLK_S_HDMIRX）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_65] = (1u << 8);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_65 && c.Bit == 8u,
        "0x904 bit8 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之四：PMU_CLKGATE_CON(4) bit11（CLK_CR_PARA）关闭。
  FillAllOn(v);
  v[HRX_SNAP_PMU_CLKGATE_4] = (1u << 11);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_PMU_CLKGATE_4 && c.Bit == 11u,
        "PMU_CLKGATE_CON(4) bit11 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之一：SOFTRST_CON(61) bit9（axi）仍置位。
  FillAllOn(v);
  v[HRX_SNAP_SOFTRST_61] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_RESETS && c.Reg == HRX_SNAP_SOFTRST_61 && c.Bit == 9u,
        "0xAF4 bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之二：SOFTRST_CON(59) bit7（biu）仍置位。
  FillAllOn(v);
  v[HRX_SNAP_SOFTRST_59] = (1u << 7);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_RESETS && c.Reg == HRX_SNAP_SOFTRST_59 && c.Bit == 7u,
        "0xAEC bit7 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之三：SOFTRST_CON(65) bit8（p_s_hdmirx）仍置位。
  FillAllOn(v);
  v[HRX_SNAP_SOFTRST_65] = (1u << 8);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_RESETS && c.Reg == HRX_SNAP_SOFTRST_65 && c.Bit == 8u,
        "0xB04 bit8 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 判定所用的寄存器未读时不把未读当 0（构造输入：CLKGATE_CON(61) 缺）。
  FillAllOn(v);
  s = MakeSnap(v, all & ~(1u << HRX_SNAP_CLKGATE_61), 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_61 && c.Bit == HRX_SNAP_BIT_NONE,
        "CLKGATE_CON(61) unread -> item %u, register %u, no bit", c.Item, c.Reg);

  // 全关组：门控全关、复位全置位，两项判定的第一个不满足项都能报出。
  memset(v, 0, HRX_SNAP_COUNT * sizeof(uint32_t));
  v[HRX_SNAP_PMU1_150] = 0x00000008u;              // PD_VO1 请求下电
  v[HRX_SNAP_CLKGATE_59] = 0xFFFFFFFFu;            // 父时钟门控全关（含 bit12 PCLK_VO1GRF）
  v[HRX_SNAP_CLKGATE_61] = 0xFFFFFFFFu;
  v[HRX_SNAP_CLKGATE_65] = 0xFFFFFFFFu;
  v[HRX_SNAP_PMU_CLKGATE_4] = 0xFFFFFFFFu;
  v[HRX_SNAP_SOFTRST_59] = 0xFFFFFFFFu;
  v[HRX_SNAP_SOFTRST_61] = 0xFFFFFFFFu;
  v[HRX_SNAP_SOFTRST_65] = 0xFFFFFFFFu;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1, "all off: power check first fails at item %u", c.Item);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_POWER, "all off: access check first fails at item %u", c.Item);
}

