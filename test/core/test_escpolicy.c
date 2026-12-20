// test_escpolicy.c：hosttest_core 的用例之一，覆盖 Escape 分发层的放行判定（driver/escape_calc.h 的 RkgEscAdmit 与
//   RkgEscPhysSwitch，escape.c 的分发层与 device.c 读 Parameters\DiagPhysAccess 用同一份）。
//   各节的说明见 test/hosttest_core.c 开头。本文件单独编译，与其余 test/core/test_*.c 链接成 hosttest_core.exe
//   （test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   判定次序与每一格的用途见 docs/kmd/diagnostics/diag-escapes/design.md 的“权限”一节。
// 文档：KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// KMD-DIAG-DESC escape-policy（管理级码的现场复核与物理地址读写开关）
//   1. 管理级码逐项复核：码要带的设备、建设备的进程是 elevated 管理员、调用线程的有效令牌是 elevated 管理员、不是
//      虚拟机进程；四项都成立才放行。渲染级与公开级码只看设备位，不看后三项。
//   2. 0x811 READ_PHYS 与 0x812 WRITE_PHYS 另要 Parameters\DiagPhysAccess 为 REG_DWORD 1；其余管理级码不受它影响。
//   3. 开关的读回判定：只有 REG_DWORD 且取值 1 才算开，没有这个值、类型不对、值为别的都按关，三种原因分开。
//   开发板实测输入：设备管理员位取开发板上 `ddi: create device … admin 1` 一行（已提升的管理员会话调用 gpudiag 时
//   建的就是这样的设备，同一会话发 0x811 能读到 CRU 窗口，说明它的有效令牌也是已提升管理员）；开关为 1 的取值取
//   安装脚本写下的 REG_DWORD 1（开发板判据 `KMD-DIAG-DESC:log-acl` 用 `reg query … /v DiagPhysAccess` 读回 0x1）。
//   未标“开发板实测”的取值是设想值。
// =====================================================================================================================

// 一例判定的输入与期望。Flags 用码表里真实的属性：0x802 READ_REG 是管理级 + Level 2，0xC00 是渲染级 + 来宾可发，
//   0xE03 DISP_STATE 是公开级，0x811、0x812 是管理级 + Level 2。
typedef struct _ESC_ADMIT_CASE {
  const char *What;
  uint32_t    Code;
  uint32_t    Flags;
  uint32_t    HasDevice;
  uint32_t    DeviceAdmin;
  uint32_t    ThreadAdmin;
  uint32_t    CallerVm;
  uint32_t    PhysState;
  uint32_t    Want;
} ESC_ADMIT_CASE;

void
TestEscPolicy (void)
{
  // 开发板实测的设备管理员位与现场令牌（见文件头）；PhysState 的 ON 是安装脚本写下的 REG_DWORD 1。
  static const ESC_ADMIT_CASE Case[] = {
    // 1. 管理级码：四项都成立才放行
    { "admin code, admin device, admin token, host: admitted", RKGPU_ESC_READ_REG, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_OK },
    { "0x811 with the switch on (board: admin 1, REG_DWORD 1): admitted", RKGPU_ESC_READ_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u,
      1u, 0u, RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_OK },
    { "0x812 with the switch on: admitted", RKGPU_ESC_WRITE_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u, RKG_ESC_PHYS_ON,
      RKG_ESC_ADMIT_OK },
    { "ENGINE_CTL with the switch off is not the switch's code: admitted", RKGPU_ESC_ENGINE_CTL,
      RKGPU_ESCF_ADMIN | RKGPU_ESCF_LEVEL2 | RKGPU_ESCF_INPLACE, 1u, 1u, 1u, 0u, RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_OK },
    // 2. 设备位：码要带设备而 hDevice 不是本适配器的设备
    { "admin code without a device: refused", RKGPU_ESC_READ_REG, RKGPU_ESCF_DIAG2, 0u, 0u, 0u, 0u, RKG_ESC_PHYS_ON,
      RKG_ESC_ADMIT_NO_DEVICE },
    { "render code without a device: refused", RKGPU_ESC_PANTHOR_DEV_QUERY, RKGPU_ESCF_RENDER_G, 0u, 0u, 0u, 0u,
      RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_NO_DEVICE },
    { "public code without a device: admitted", RKGPU_ESC_DISP_STATE, 0u, 0u, 0u, 0u, 0u, RKG_ESC_PHYS_ON,
      RKG_ESC_ADMIT_OK },
    // 3. 设备的管理员位：不是 elevated 管理员建的设备（虚拟机进程建的设备也是这一位为 0）
    { "admin code, device built by a standard user: refused", RKGPU_ESC_READ_REG, RKGPU_ESCF_DIAG2, 1u, 0u, 1u, 0u,
      RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_DEVICE_NOT_ADMIN },
    { "admin code from a VM process (its device bit is always 0): refused at the device", RKGPU_ESC_READ_REG,
      RKGPU_ESCF_DIAG2, 1u, 0u, 1u, 1u, RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_DEVICE_NOT_ADMIN },
    // 4. 调用线程的有效令牌
    { "admin code, admin device, standard user thread: refused", RKGPU_ESC_READ_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 0u, 0u,
      RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_THREAD_NOT_ADMIN },
    // 5. 虚拟机进程：管理员设备上的来宾调用
    { "admin code, admin device, admin token, VM process: refused", RKGPU_ESC_READ_REG, RKGPU_ESCF_DIAG2, 1u, 1u, 1u,
      1u, RKG_ESC_PHYS_ON, RKG_ESC_ADMIT_VM },
    // 6. 物理地址读写开关：没有这个值、类型不对、值为 2 都按关
    { "0x811 with no DiagPhysAccess value: refused", RKGPU_ESC_READ_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_PHYS_OFF },
    { "0x811 with DiagPhysAccess of the wrong type: refused", RKGPU_ESC_READ_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_WRONG_TYPE, RKG_ESC_ADMIT_PHYS_OFF },
    { "0x811 with DiagPhysAccess = 0: refused", RKGPU_ESC_READ_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u, RKG_ESC_PHYS_NOT_ONE,
      RKG_ESC_ADMIT_PHYS_OFF },
    { "0x812 with no DiagPhysAccess value: refused", RKGPU_ESC_WRITE_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_PHYS_OFF },
    { "0x812 with DiagPhysAccess of the wrong type: refused", RKGPU_ESC_WRITE_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_WRONG_TYPE, RKG_ESC_ADMIT_PHYS_OFF },
    { "0x812 with DiagPhysAccess = 2: refused", RKGPU_ESC_WRITE_PHYS, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u, RKG_ESC_PHYS_NOT_ONE,
      RKG_ESC_ADMIT_PHYS_OFF },
    // 7. 其余的码不受开关影响：管理级的 0x802、0x803、0x810、0xE04 与渲染级的 0xC00
    { "0x802 READ_REG with the switch off: admitted", RKGPU_ESC_READ_REG, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_OK },
    { "0x803 WRITE_REG with the switch off: admitted", RKGPU_ESC_WRITE_REG, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_NOT_ONE, RKG_ESC_ADMIT_OK },
    { "0x810 ACPI_EVAL with the switch off: admitted", RKGPU_ESC_ACPI_EVAL, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_OK },
    { "0xE04 DISP_LINK with the switch off: admitted", RKGPU_ESC_DISP_LINK, RKGPU_ESCF_DIAG2, 1u, 1u, 1u, 0u,
      RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_OK },
    // 8. 渲染级码不看现场令牌、虚拟机进程与开关（来宾的放行另由 RkgEscVmAllowed 判，这里返回放行）
    { "render code, standard user thread: admitted by this rule", RKGPU_ESC_PANTHOR_DEV_QUERY, RKGPU_ESCF_RENDER_G, 1u,
      0u, 0u, 0u, RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_OK },
    { "render code from a VM process: admitted by this rule", RKGPU_ESC_PANTHOR_DEV_QUERY, RKGPU_ESCF_RENDER_G, 1u, 0u, 0u,
      1u, RKG_ESC_PHYS_MISSING, RKG_ESC_ADMIT_OK },
  };
  static const struct {
    uint32_t Read;
    uint32_t Value;
    uint32_t Want;
  } SwitchCase[] = {
    { RKG_ESC_PHYS_READ_FOUND, 1u, RKG_ESC_PHYS_ON },              /* 安装脚本写下的 REG_DWORD 1 */
    { RKG_ESC_PHYS_READ_FOUND, 0u, RKG_ESC_PHYS_NOT_ONE },         /* INF 不写这个值，手工写成 0 */
    { RKG_ESC_PHYS_READ_FOUND, 2u, RKG_ESC_PHYS_NOT_ONE },         /* 非 0 但也不是 1 */
    { RKG_ESC_PHYS_READ_FOUND, 0xFFFFFFFFu, RKG_ESC_PHYS_NOT_ONE }, /* 32 位全 1 */
    { RKG_ESC_PHYS_READ_MISSING, 0u, RKG_ESC_PHYS_MISSING },       /* 键在、没有这个值 */
    { RKG_ESC_PHYS_READ_WRONG_TYPE, 0u, RKG_ESC_PHYS_WRONG_TYPE }, /* REG_SZ "1" */
  };
  RKG_ESC_ADMIT_IN In;
  uint32_t         I;
  uint32_t         Bad;

  Section("KMD-DIAG-DESC escape-policy");

  Bad = 0u;
  for (I = 0u; I < (uint32_t)(sizeof(Case) / sizeof(Case[0])); I++) {
    memset(&In, 0, sizeof(In));
    In.Code = Case[I].Code;
    In.Flags = Case[I].Flags;
    In.HasDevice = Case[I].HasDevice;
    In.DeviceAdmin = Case[I].DeviceAdmin;
    In.ThreadAdmin = Case[I].ThreadAdmin;
    In.CallerVm = Case[I].CallerVm;
    In.PhysState = Case[I].PhysState;
    if (RkgEscAdmit(&In) != Case[I].Want) {
      Bad++;
      printf("    FAIL %s: verdict %u, want %u\n", Case[I].What, RkgEscAdmit(&In), Case[I].Want);
    }
  }
  Check(Bad == 0u, "a code is admitted only when the device, the device's admin bit, the calling thread's effective "
        "token and the VM check all pass, and 0x811/0x812 also need DiagPhysAccess = 1 (23 cases)");

  Bad = 0u;
  for (I = 0u; I < (uint32_t)(sizeof(SwitchCase) / sizeof(SwitchCase[0])); I++) {
    if (RkgEscPhysSwitch(SwitchCase[I].Read, SwitchCase[I].Value) != SwitchCase[I].Want) {
      Bad++;
      printf("    FAIL switch read %u value 0x%x: verdict %u, want %u\n", SwitchCase[I].Read, SwitchCase[I].Value,
             RkgEscPhysSwitch(SwitchCase[I].Read, SwitchCase[I].Value), SwitchCase[I].Want);
    }
  }
  Check(Bad == 0u, "DiagPhysAccess is on only as a REG_DWORD 1; a missing value, a wrong type and any other number are "
        "three different reasons (6 cases)");
  // 开发板实测的一组：设备管理员位与现场令牌都已提升，开关为安装脚本写下的 REG_DWORD 1，0x811 放行；
  //   把开关换成读到 0 就只剩这一项不成立。
  memset(&In, 0, sizeof(In));
  In.Code = RKGPU_ESC_READ_PHYS;
  In.Flags = RKGPU_ESCF_DIAG2;
  In.HasDevice = 1u;
  In.DeviceAdmin = 1u;
  In.ThreadAdmin = 1u;
  In.PhysState = RkgEscPhysSwitch(RKG_ESC_PHYS_READ_FOUND, 1u);
  {
    uint32_t Admits = RkgEscAdmit(&In);

    In.PhysState = RkgEscPhysSwitch(RKG_ESC_PHYS_READ_FOUND, 0u);
    Check(Admits == RKG_ESC_ADMIT_OK && RkgEscAdmit(&In) == RKG_ESC_ADMIT_PHYS_OFF,
          "the board reading (an elevated administrator's device, an elevated calling thread and a REG_DWORD 1 "
          "written by the install script) is admitted, and the switch alone refuses it once the value reads 0");
  }

  // 0xE12 BO_CPU_SYNC 的入参判定与取整（RkgEscBoSyncPlan）。用户态给的是自己映射里的一段地址与长度，内核按它做
  //   一次缓存维护，所以四样东西逐个核：操作码、长度上限、地址在用户态范围内、长度不越过上限。取整是页对齐：
  //   起点向下、长度向上（缓存维护按 VA 做，作用到整条缓存行，页边界之外的字节不会因此被别的映射看到）。
  //   上限取 x64 主机的用户态上限（0x7FFFFFFF0000，与 ARM64 上的 MmUserProbeAddress 同一量级），页取 4096。
  {
    static const struct {
      const char *What;
      uint64_t    Va;
      uint32_t    Bytes;
      uint32_t    Op;
      uint32_t    Want;
      uint64_t    WantStart;
      uint32_t    WantBytes;
      uint32_t    WantPages;
    } PlanCase[] = {
      // 1. 页对齐、整页：逐项不变
      { "page aligned 4 KiB, op clean", 0x10000ull, 4096u, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_OK, 0x10000ull, 4096u, 1u },
      // 2. 页内不齐：起点向下、长度向上凑成一页
      { "2 bytes inside a page, op clean+invalidate", 0x10001ull, 2u, RKGPU_BO_CPU_SYNC_OP_CLEAN_INVALIDATE,
        RKG_BO_SYNC_OK, 0x10000ull, 4096u, 1u },
      // 3. 跨页：两页
      { "2 bytes across a page boundary", 0x11FFFull, 2u, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_OK, 0x11000ull, 8192u,
        2u },
      // 4. 一块 64 KiB 的描述符池块：16 页，一条 Escape 装得下
      { "a 64 KiB pool chunk", 0x200000ull, 64u << 10, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_OK, 0x200000ull,
        64u << 10, 16u },
      // 5. 一次的上限（4 MiB）：合法，1024 页
      { "the per-call limit of 4 MiB", 0x400000ull, RKGPU_BO_CPU_SYNC_MAX_BYTES, RKGPU_BO_CPU_SYNC_OP_CLEAN,
        RKG_BO_SYNC_OK, 0x400000ull, RKGPU_BO_CPU_SYNC_MAX_BYTES, 1024u },
      // 6. 正好顶到用户态上限：不越过，放行
      { "the range ends exactly at the user limit", 0x7FFFFFFEF000ull, 4096u, RKGPU_BO_CPU_SYNC_OP_CLEAN,
        RKG_BO_SYNC_OK, 0x7FFFFFFEF000ull, 4096u, 1u },
      // 7. 越界与上限
      { "length 0", 0x10000ull, 0u, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_BAD_BYTES, 0ull, 0u, 0u },
      { "length above the per-call limit", 0x10000ull, RKGPU_BO_CPU_SYNC_MAX_BYTES + 1u, RKGPU_BO_CPU_SYNC_OP_CLEAN,
        RKG_BO_SYNC_BAD_BYTES, 0ull, 0u, 0u },
      { "address 0", 0ull, 4096u, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_BAD_RANGE, 0ull, 0u, 0u },
      { "address at the user limit", 0x7FFFFFFF0000ull, 4096u, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_BAD_RANGE, 0ull,
        0u, 0u },
      { "the range runs past the user limit", 0x7FFFFFFEF000ull, 8192u, RKGPU_BO_CPU_SYNC_OP_CLEAN,
        RKG_BO_SYNC_BAD_RANGE, 0ull, 0u, 0u },
      { "address above the user limit", 0xFFFF00000000ull, 4096u, RKGPU_BO_CPU_SYNC_OP_CLEAN, RKG_BO_SYNC_BAD_RANGE,
        0ull, 0u, 0u },
      // 8. 操作码：只有 0 与 1
      { "op 2 is not an operation", 0x10000ull, 4096u, 2u, RKG_BO_SYNC_BAD_OP, 0ull, 0u, 0u },
      { "op 0xFFFFFFFF is not an operation", 0x10000ull, 4096u, 0xFFFFFFFFu, RKG_BO_SYNC_BAD_OP, 0ull, 0u, 0u },
    };
    const uint64_t UserLimit = 0x7FFFFFFF0000ull;
    const uint32_t PageSize = 4096u;
    RKG_BO_SYNC_PLAN Plan;
    uint32_t         Reason;

    Bad = 0u;
    for (I = 0u; I < (uint32_t)(sizeof(PlanCase) / sizeof(PlanCase[0])); I++) {
      memset(&Plan, 0xCD, sizeof(Plan));
      Reason = RkgEscBoSyncPlan(PlanCase[I].Va, PlanCase[I].Bytes, PlanCase[I].Op, UserLimit, PageSize, &Plan);
      if (Reason != PlanCase[I].Want || Plan.Start != PlanCase[I].WantStart || Plan.Bytes != PlanCase[I].WantBytes ||
          Plan.Pages != PlanCase[I].WantPages || Plan.Op != PlanCase[I].Op) {
        Bad++;
        printf("    FAIL %s: reason %u start 0x%llx bytes 0x%x pages %u, want reason %u start 0x%llx bytes 0x%x pages %u\n",
               PlanCase[I].What, Reason, (unsigned long long)Plan.Start, Plan.Bytes, Plan.Pages, PlanCase[I].Want,
               (unsigned long long)PlanCase[I].WantStart, PlanCase[I].WantBytes, PlanCase[I].WantPages);
      }
    }
    Check(Bad == 0u, "0xE12 BO_CPU_SYNC takes op 0/1, 1..4 MiB inside the calling process's user address space, and "
          "rounds the range out to whole pages (15 cases)");

    // 页大小传 0 也拒（防御：页大小由内核给，不会为 0）
    Check(RkgEscBoSyncPlan(0x10000ull, 4096u, RKGPU_BO_CPU_SYNC_OP_CLEAN, UserLimit, 0u, &Plan) == RKG_BO_SYNC_BAD_BYTES,
          "a page size of 0 is refused instead of dividing by zero");
    // 载荷与码表同源：16 字节，码 0xE12，两个操作码 0 与 1，上限 4 MiB
    Check(sizeof(RKG_BO_CPU_SYNC) == 16u && RKGPU_FN_BO_CPU_SYNC == 0xE12u && RKGPU_BO_CPU_SYNC_OP_CLEAN == 0u &&
          RKGPU_BO_CPU_SYNC_OP_CLEAN_INVALIDATE == 1u && RKGPU_BO_CPU_SYNC_MAX_BYTES == (4u << 20),
          "the 0xE12 payload is the 16-byte RKG_BO_CPU_SYNC with ops 0 and 1 and a 4 MiB per-call limit");
  }
}
