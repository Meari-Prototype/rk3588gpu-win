// acpi.c：评估 \_SB.GPU0 下的 ACPI 方法（IOCTL_ACPI_EVAL_METHOD_EX），以及 POWER_ON / ACPI_EVAL 两个操作（下电在 GpuPowerDown）。
// 文档：KMD-HW-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// POWER_ON 缺省走驱动侧 P0～P5 上电序列；RK3588GPU_F_USE_ACPI 才走 SSDT 的 CKDV(5)/CLKE/PWON（备份、对照用），
// RK3588GPU_F_SKIP_ACPI 不跑任何序列。ACPI 上电路径保留、当前不采用：bringup 传 Flags=0 直接走驱动侧，Escape 的
// POWER_* 恒返返回 EOPNOTSUPP，没有调用者带 F_USE_ACPI。ACPI 方法经 DxgkCbEvalAcpiMethod 评估（StartDevice 存的回调表）：
//   * DeviceUid = DISPLAY_ADAPTER_HW_ID；_UID = 0 的说法与回调语义不符，不采用；
//   * 入参缓冲按回调原型 PACPI_EVAL_INPUT_BUFFER_COMPLEX（'CieA'、4 字符方法名，无参时 ArgumentCount = 0），大小不小于
//     sizeof(ACPI_EVAL_INPUT_BUFFER_COMPLEX)（dispmprt.h 的 _In_range_ 要求）；
//   * 回调没有超时参数；
//   * 回调不返回输出字节数：解析按 OutBuf->Length（不超过分配长度）；输出不够大时按 Length 重分配重发一次。
//   GpuAcpiCall/GpuPowerDown/GpuOpPowerOn/GpuOpAcpiEval 由上面的调用路径使用（下电只经 GpuPowerDown，由 device.c 的
//   GpuQuiesce 与温断电调）。
#include "rk3588gpu.h"

#define GPU_ACPI_OUT_INITIAL   512u
#define GPU_ACPI_OUT_MAX       0x10000u

// 从 ACPI 输出参数取 Integer（DataLength 4 或 8，按长度拷贝；不像 acpiutil.cpp 那样只认 4）
static ULONG64
GpuAcpiArgInteger (PACPI_METHOD_ARGUMENT A)
{
  ULONG64 V = 0;

  RtlCopyMemory(&V, A->Data, min((ULONG)A->DataLength, (ULONG)sizeof(V)));
  return V;
}

// 逐个取 [Arg, End) 里的元素：Integer 拷进 Value[]（最多 8 个），返回元素个数
static ULONG
GpuAcpiCopyElements (PACPI_METHOD_ARGUMENT Arg, PUCHAR End, ULONG MaxCount, RK3588GPU_ACPI_EVAL_OUT *Out)
{
  ULONG N = 0;

  while (N < MaxCount && (PUCHAR)Arg + FIELD_OFFSET(ACPI_METHOD_ARGUMENT, Data) <= End &&
         (PUCHAR)Arg + ACPI_METHOD_ARGUMENT_LENGTH_FROM_ARGUMENT(Arg) <= End) {
    if (N < RK3588GPU_ACPI_MAX_VALUES && Arg->Type == ACPI_METHOD_ARGUMENT_INTEGER) {
      Out->Value[N] = GpuAcpiArgInteger(Arg);
    }
    N++;
    Arg = ACPI_METHOD_NEXT_ARGUMENT(Arg);
  }
  return N;
}

// 评估一个 ACPI 方法：入参按回调原型打包，返返回值解析进 Out。
_Use_decl_annotations_
NTSTATUS
GpuAcpiEval (PGPU_DEVICE Dev, PCSTR Name, ULONG ArgCount, const ULONG64 *Args, RK3588GPU_ACPI_EVAL_OUT *Out)
{
  union {
    ACPI_EVAL_INPUT_BUFFER_COMPLEX Complex;          // 回调原型的类型（含 1 个 Argument，sizeof 即最小入参）
    UCHAR                          Raw[FIELD_OFFSET(ACPI_EVAL_INPUT_BUFFER_COMPLEX, Argument) +
                                       RK3588GPU_ACPI_MAX_ARGS * (FIELD_OFFSET(ACPI_METHOD_ARGUMENT, Data) + sizeof(ULONG))];
  } In;
  ULONG                     InLen;
  PACPI_EVAL_OUTPUT_BUFFER  OutBuf = NULL;
  ULONG                     OutLen = GPU_ACPI_OUT_INITIAL;
  ULONG_PTR                 Bytes = 0;
  NTSTATUS                  St = STATUS_UNSUCCESSFUL;
  ULONG64                   Start;
  ULONG                     Try;
  ULONG                     i;
  PACPI_METHOD_ARGUMENT     InArg;
  CHAR                      Name4[sizeof(ULONG) + 1];

  RtlZeroMemory(Out, sizeof(*Out));
  Out->Type = RK3588GPU_ACPI_TYPE_NONE;
  if (ArgCount > RK3588GPU_ACPI_MAX_ARGS || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Iface.DxgkCbEvalAcpiMethod == NULL || Dev->DxgkDeviceHandle == NULL) {
    GpuLog('E', "acpi %s: no dxgkrnl interface yet (before StartDevice)", Name);
    return STATUS_DEVICE_NOT_READY;
  }
  // 非 EX 格式的方法名是 4 字节（MethodNameAsUlong，不足补 NUL）；GPU0 下的方法名都是 4 个字符（PWON/PWOF/CKDV/CLKE/CLKD/PWST）
  RtlZeroMemory(Name4, sizeof(Name4));
  (VOID)RtlStringCbCopyA(Name4, sizeof(Name4), Name);

  RtlZeroMemory(&In, sizeof(In));
  In.Complex.Signature = ACPI_EVAL_INPUT_BUFFER_COMPLEX_SIGNATURE;          // 'CieA'
  RtlCopyMemory(In.Complex.MethodName, Name4, sizeof(In.Complex.MethodName));
  In.Complex.ArgumentCount = ArgCount;
  InArg = In.Complex.Argument;
  for (i = 0; i < ArgCount; i++) {
    InArg->Type = ACPI_METHOD_ARGUMENT_INTEGER;                                // V1 的 Integer 参数是 32 位 ULONG
    InArg->DataLength = (USHORT)sizeof(ULONG);
    InArg->Argument = (ULONG)Args[i];
    InArg = ACPI_METHOD_NEXT_ARGUMENT(InArg);
  }
  In.Complex.Size = (ULONG)((PUCHAR)InArg - (PUCHAR)In.Complex.Argument);
  InLen = max((ULONG)(FIELD_OFFSET(ACPI_EVAL_INPUT_BUFFER_COMPLEX, Argument) + In.Complex.Size),
              (ULONG)sizeof(ACPI_EVAL_INPUT_BUFFER_COMPLEX));

  GpuLog('I', "acpi %s begin (%u args, arg0 0x%llx)", Name, ArgCount, (ArgCount != 0) ? Args[0] : 0ull);
  GpuLogPersist();                                   // 评估可能卡很久（SCMI 那类），先落盘
  Start = GpuNowUs();

  for (Try = 0; Try < 2; Try++) {
    OutBuf = (PACPI_EVAL_OUTPUT_BUFFER)ExAllocatePool2(POOL_FLAG_NON_PAGED, OutLen, GPU_POOL_TAG);
    if (OutBuf == NULL) {
      St = STATUS_INSUFFICIENT_RESOURCES;
      break;
    }
    St = Dev->Iface.DxgkCbEvalAcpiMethod(Dev->DxgkDeviceHandle, DISPLAY_ADAPTER_HW_ID, &In.Complex, InLen, OutBuf, OutLen);
    if (St == STATUS_BUFFER_OVERFLOW && Try == 0 && OutBuf->Signature == ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE &&
        OutBuf->Length > OutLen && OutBuf->Length <= GPU_ACPI_OUT_MAX) {
      OutLen = OutBuf->Length;                       // 所需长度：重分配重发一次
      ExFreePoolWithTag(OutBuf, GPU_POOL_TAG);
      OutBuf = NULL;
      continue;
    }
    break;
  }
  // 回调没有"输出字节数"：成功时按输出头的 Length（不超过分配长度）解析
  if (NT_SUCCESS(St) && OutBuf != NULL) {
    Bytes = min((ULONG)OutBuf->Length, OutLen);
  }

  if (NT_SUCCESS(St) && OutBuf != NULL && Bytes >= FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) &&
      OutBuf->Signature == ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE && OutBuf->Count >= 1) {
    PACPI_METHOD_ARGUMENT A = OutBuf->Argument;
    PUCHAR                End = (PUCHAR)OutBuf + min((ULONG)Bytes, min(OutBuf->Length, OutLen));

    if (OutBuf->Count == 1 && A->Type == ACPI_METHOD_ARGUMENT_PACKAGE &&
        (PUCHAR)A + ACPI_METHOD_ARGUMENT_LENGTH_FROM_ARGUMENT(A) <= End) {
      Out->Type = ACPI_METHOD_ARGUMENT_PACKAGE;      // 嵌套 Package：逐个元素
      Out->Count = GpuAcpiCopyElements((PACPI_METHOD_ARGUMENT)A->Data, A->Data + A->DataLength, MAXULONG, Out);
    } else if (OutBuf->Count == 1) {
      Out->Type = A->Type;
      Out->Count = 1;
      if (A->Type == ACPI_METHOD_ARGUMENT_INTEGER && (PUCHAR)A + ACPI_METHOD_ARGUMENT_LENGTH_FROM_ARGUMENT(A) <= End) {
        Out->Value[0] = GpuAcpiArgInteger(A);
      }
    } else {
      Out->Type = ACPI_METHOD_ARGUMENT_PACKAGE;      // 返返回 Package 时 ACPI 把元素平铺在顶层
      Out->Count = GpuAcpiCopyElements(A, End, OutBuf->Count, Out);
    }
  }
  if (OutBuf != NULL) {
    ExFreePoolWithTag(OutBuf, GPU_POOL_TAG);
  }

  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "acpi %s -> status 0x%08x type %d count %u value0 0x%llx (%llu ms)", Name, St,
         (int)Out->Type, Out->Count, Out->Value[0], (GpuNowUs() - Start) / 1000);
  return St;
}

// 评估一个无参或单参方法并要求 Integer 返返回值 == Want；返返回值存进 *Result
static NTSTATUS
GpuAcpiCall (PGPU_DEVICE Dev, PCSTR Name, ULONG ArgCount, ULONG64 Arg0, ULONG64 Want, ULONG64 *Result)
{
  RK3588GPU_ACPI_EVAL_OUT  R;
  NTSTATUS                 St;

  St = GpuAcpiEval(Dev, Name, ArgCount, &Arg0, &R);
  if (!NT_SUCCESS(St)) {
    return St;                                       // 请求本身失败：原样（如方法不存在 0xC0000034）
  }
  if (R.Type != ACPI_METHOD_ARGUMENT_INTEGER) {
    GpuLog('E', "acpi %s: no Integer returned (type %d)", Name, (int)R.Type);
    return STATUS_UNSUCCESSFUL;
  }
  *Result = R.Value[0];
  if (R.Value[0] != Want) {
    GpuLog('E', "acpi %s returned 0x%llx, expected 0x%llx", Name, R.Value[0], Want);
    return STATUS_UNSUCCESSFUL;                      // 方法返返回值不对 = STATUS_UNSUCCESSFUL
  }
  return STATUS_SUCCESS;
}

// 按上电所走的路径反向下电。AcpiResult[0..1] = PWOF、CLKD 的返返回值（ACPI 路径）。
_Use_decl_annotations_
NTSTATUS
GpuPowerDown (PGPU_DEVICE Dev, ULONG Path, ULONG64 *AcpiResult, PULONG Step)
{
  NTSTATUS St = STATUS_SUCCESS;

  switch (Path) {
  case GPU_PWR_DRIVER:
    St = GpuPowerSeqOff(Dev);
    if (!NT_SUCCESS(St)) {
      *Step = RK3588GPU_STEP_PRECHECK;
    }
    break;
  case GPU_PWR_ACPI:
    // SSDT：PWOF 返回 0 成功；CLKD 返返回 GATE_CON66 & 0xD2，0xD2 = 四个门都关了
    St = GpuAcpiCall(Dev, "PWOF", 0, 0, 0, &AcpiResult[0]);
    if (NT_SUCCESS(St)) {
      Dev->AcpiOn = FALSE;
      St = GpuAcpiCall(Dev, "CLKD", 0, 0, CRU_GATE66_GPU_BITS, &AcpiResult[1]);
    }
    if (!NT_SUCCESS(St)) {
      *Step = RK3588GPU_STEP_ACPI;
    }
    break;
  default:
    GpuLog('I', "power off: no power sequence (path %u: power handled by hand or never powered by the driver)", Path);
    break;
  }
  if (NT_SUCCESS(St) && Path != GPU_PWR_MANUAL) {
    Dev->PowerPath = GPU_PWR_NONE;
  }
  return St;
}

_Use_decl_annotations_
VOID
GpuOpPowerOn (PGPU_DEVICE Dev, const RK3588GPU_POWER_IN *In, RK3588GPU_POWER_OUT *Out)
{
  ULONG    Path;
  NTSTATUS St = STATUS_SUCCESS;
  ULONG    Step = RK3588GPU_STEP_DONE;
  ULONG    i;
  ULONG    DummyStep;
  BOOLEAN  Match;
  ULONG    L2, Mem, AsP;
  ULONG64  Shader;

  for (i = 0; i < 4; i++) {
    Out->AcpiResult[i] = RK3588GPU_ACPI_NOT_CALLED;
  }
  if (Dev->HwState != RK3588GPU_HW_OFF) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if ((In->Flags & ~(RK3588GPU_F_SKIP_ACPI | RK3588GPU_F_FORCE | RK3588GPU_F_USE_ACPI)) != 0 ||
      (In->Flags & (RK3588GPU_F_SKIP_ACPI | RK3588GPU_F_USE_ACPI)) == (RK3588GPU_F_SKIP_ACPI | RK3588GPU_F_USE_ACPI)) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL || Dev->Regs == NULL) {
    Out->Result.Status = STATUS_DEVICE_NOT_READY;
    Out->Result.Step = RK3588GPU_STEP_PRECHECK;
    return;
  }
  Path = (In->Flags & RK3588GPU_F_SKIP_ACPI) ? GPU_PWR_MANUAL :
         (In->Flags & RK3588GPU_F_USE_ACPI) ? GPU_PWR_ACPI : GPU_PWR_DRIVER;

  // P0：只读快照
  Out->PmuRepairBefore = GpuPmuRd(Dev, PMU_BISR_STATUS4);
  Out->PmuIdleBefore = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
  GpuLogSnapshot(Dev, "power P0");
  GpuLog('I', "power on: path %s", (Path == GPU_PWR_DRIVER) ? "driver P1-P4" : (Path == GPU_PWR_ACPI) ? "ACPI CKDV/CLKE/PWON" :
         "none (F_SKIP_ACPI)");
  GpuLogPersist();

  if (Path == GPU_PWR_DRIVER) {
    St = GpuPowerSeqOn(Dev);                         // 失败时自己退回
    if (!NT_SUCCESS(St)) {
      Step = RK3588GPU_STEP_PRECHECK;
      goto Fail;
    }
    Dev->PowerPath = GPU_PWR_DRIVER;
  } else if (Path == GPU_PWR_ACPI) {
    // SSDT 方法：CKDV(5) 返返回 CLKSEL_CON158 & 0x40FF（期望 5）；CLKE 返回门关位（期望 0）；PWON 返回 0
    St = GpuAcpiCall(Dev, "CKDV", 1, 5, CRU_SEL158_CHECK_WANT, &Out->AcpiResult[0]);
    if (NT_SUCCESS(St)) {
      St = GpuAcpiCall(Dev, "CLKE", 0, 0, 0, &Out->AcpiResult[1]);
    }
    if (NT_SUCCESS(St)) {
      St = GpuAcpiCall(Dev, "PWON", 0, 0, 0, &Out->AcpiResult[2]);
      if (NT_SUCCESS(St)) {
        Dev->AcpiOn = TRUE;
      }
    }
    if (!NT_SUCCESS(St)) {
      Step = RK3588GPU_STEP_ACPI;
      if (Dev->AcpiOn || Out->AcpiResult[2] != RK3588GPU_ACPI_NOT_CALLED) {
        (VOID)GpuAcpiCall(Dev, "PWOF", 0, 0, 0, &Out->AcpiResult[3]);
        Dev->AcpiOn = FALSE;
      }
      if (Out->AcpiResult[1] != RK3588GPU_ACPI_NOT_CALLED) {
        ULONG64 Ignored;
        (VOID)GpuAcpiCall(Dev, "CLKD", 0, 0, CRU_GATE66_GPU_BITS, &Ignored);
      }
      goto Fail;
    }
    Dev->PowerPath = GPU_PWR_ACPI;
  } else {
    Dev->PowerPath = GPU_PWR_MANUAL;
  }

  // 前置检查：不过就不读 GPU 寄存器
  if (!GpuPrecheck(Dev)) {
    if (In->Flags & RK3588GPU_F_FORCE) {
      GpuLog('W', "power on: precheck failed but F_FORCE given: reading GPU registers anyway (may hang the bus)");
    } else {
      St = STATUS_DEVICE_NOT_READY;
      Step = RK3588GPU_STEP_PRECHECK;
      goto Rollback;
    }
  }

  // 置"已上电"标志，读 GPU_ID 等
  GpuLog('I', "power on: first GPU read (GPU_ID at 0xFB000000)");
  GpuLogPersist();                                   // 卡死时文件最后一行就停在这里
  GpuSetHwOn(Dev, TRUE);
  Out->GpuId = GpuRd(Dev, GPU_ID);
  Dev->GpuId = Out->GpuId;
  if (Out->GpuId == 0 || Out->GpuId == 0xFFFFFFFF) { // panthor_hw.c：0 视为无设备
    GpuLog('E', "power on: GPU_ID %08x implausible", Out->GpuId);
    St = STATUS_DEVICE_HARDWARE_ERROR;
    Step = RK3588GPU_STEP_FIRST_READ;
    GpuSetHwOn(Dev, FALSE);
    goto Rollback;
  }
  L2 = GpuRd(Dev, GPU_L2_FEATURES);
  Mem = GpuRd(Dev, GPU_MEM_FEATURES);
  AsP = GpuRd(Dev, GPU_AS_PRESENT);
  Shader = GpuRd64(Dev, GPU_SHADER_PRESENT);
  Out->GpuStatus = GpuRd(Dev, GPU_STATUS);
  Out->L2Features = L2;
  Out->MmuFeatures = GpuRd(Dev, GPU_MMU_FEATURES);
  Out->AsPresent = AsP;
  Out->CsfId = GpuRd(Dev, GPU_CSF_ID);
  Out->ShaderPresent = Shader;
  Dev->ShaderPresent = Shader;
  GpuLog('I', "gpu: id %08x (arch %u.%u rev %u, product %u, r%up%u status %u) l2 %08x core %08x tiler %08x mem %08x mmu %08x as %08x csf %08x",
         Out->GpuId, Out->GpuId >> 28, (Out->GpuId >> 24) & 0xF, (Out->GpuId >> 20) & 0xF, (Out->GpuId >> 16) & 0xF,
         (Out->GpuId >> 12) & 0xF, (Out->GpuId >> 4) & 0xFF, Out->GpuId & 0xF, L2, GpuRd(Dev, GPU_CORE_FEATURES),
         GpuRd(Dev, GPU_TILER_FEATURES), Mem, Out->MmuFeatures, AsP, Out->CsfId);
  GpuLog('I', "gpu: status %08x features %016llx shader_present %016llx tiler_present %016llx l2_present %016llx revid %08x coherency %08x",
         Out->GpuStatus, GpuRd64(Dev, GPU_FEATURES), Shader, GpuRd64(Dev, GPU_TILER_PRESENT), GpuRd64(Dev, GPU_L2_PRESENT),
         GpuRd(Dev, GPU_REVID), GpuRd(Dev, GPU_COHERENCY_FEATURES));
  GpuLog('I', "gpu: thread %08x %08x %08x %08x texture %08x %08x %08x %08x", GpuRd(Dev, GPU_THREAD_MAX_THREADS),
         GpuRd(Dev, GPU_THREAD_MAX_THREADS + 4), GpuRd(Dev, GPU_THREAD_MAX_THREADS + 8),
         GpuRd(Dev, GPU_THREAD_MAX_THREADS + 12), GpuRd(Dev, GPU_TEXTURE_FEATURES0), GpuRd(Dev, GPU_TEXTURE_FEATURES0 + 4),
         GpuRd(Dev, GPU_TEXTURE_FEATURES0 + 8), GpuRd(Dev, GPU_TEXTURE_FEATURES0 + 12));

  // GPU_ID、L2_FEATURES、MEM_FEATURES、AS_PRESENT、SHADER_PRESENT 五个全对才算成功
  Match = (Out->GpuId == GPU_EXPECT_ID && L2 == GPU_EXPECT_L2_FEATURES && Mem == GPU_EXPECT_MEM_FEATURES &&
           AsP == GPU_EXPECT_AS_PRESENT && Shader == GPU_EXPECT_SHADER_PRESENT);
  if (!Match) {
    GpuLog((In->Flags & RK3588GPU_F_FORCE) ? 'W' : 'E',
           "power on: P5 mismatch: id %08x/%08x l2 %08x/%08x mem %08x/%08x as %08x/%08x shader %llx/%llx (read/expected)",
           Out->GpuId, GPU_EXPECT_ID, L2, GPU_EXPECT_L2_FEATURES, Mem, GPU_EXPECT_MEM_FEATURES, AsP,
           GPU_EXPECT_AS_PRESENT, Shader, GPU_EXPECT_SHADER_PRESENT);
    if ((In->Flags & RK3588GPU_F_FORCE) == 0) {
      St = STATUS_DEVICE_HARDWARE_ERROR;
      Step = RK3588GPU_STEP_FIRST_READ;
      GpuSetHwOn(Dev, FALSE);
      goto Rollback;
    }
  }

  // 三组 INT_CLEAR = ~0、INT_MASK 保持 0（各操作不带 F_POLL 时才按需打开）
  GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, MMU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuSetMasks(Dev, 0, 0, 0);
  Dev->McuStatus = GpuRd(Dev, MCU_STATUS);
  Dev->HwState = RK3588GPU_HW_ON;
  Out->PmuRepairAfter = GpuPmuRd(Dev, PMU_BISR_STATUS4);
  Out->PmuIdleAfter = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
  GpuLog('I', "power on: HwState ON (MCU_STATUS %u)", Dev->McuStatus);
  return;

Rollback:
  // 已上的电按原路退回（手动上电的不管）
  if (Dev->PowerPath == GPU_PWR_DRIVER || Dev->PowerPath == GPU_PWR_ACPI) {
    ULONG   PrevPath = Dev->PowerPath;
    ULONG64 Tmp[4] = { RK3588GPU_ACPI_NOT_CALLED, RK3588GPU_ACPI_NOT_CALLED, RK3588GPU_ACPI_NOT_CALLED,
                       RK3588GPU_ACPI_NOT_CALLED };
    (VOID)GpuPowerDown(Dev, PrevPath, Tmp, &DummyStep);
    if (PrevPath == GPU_PWR_ACPI) {
      Out->AcpiResult[3] = Tmp[0];                   // 回退时的 PWOF 返返回值
    }
  }
  Dev->PowerPath = GPU_PWR_NONE;
Fail:
  Out->Result.Status = St;
  Out->Result.Step = Step;
  Out->PmuRepairAfter = GpuPmuRd(Dev, PMU_BISR_STATUS4);
  Out->PmuIdleAfter = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
}

// ACPI_EVAL 的名字规则：1～4 个 [A-Z0-9_]，首字符不是数字也不是 '_'，其余 NUL 填充
static BOOLEAN
GpuAcpiNameOk (const CHAR Name[8])
{
  ULONG i;
  ULONG Len = 0;

  while (Len < 8 && Name[Len] != 0) {
    Len++;
  }
  if (Len == 0 || Len > 4) {
    return FALSE;
  }
  for (i = Len; i < 8; i++) {
    if (Name[i] != 0) {
      return FALSE;
    }
  }
  if ((Name[0] >= '0' && Name[0] <= '9') || Name[0] == '_') {
    return FALSE;
  }
  for (i = 0; i < Len; i++) {
    CHAR C = Name[i];
    if (!((C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_')) {
      return FALSE;
    }
  }
  return TRUE;
}

_Use_decl_annotations_
VOID
GpuOpAcpiEval (PGPU_DEVICE Dev, const RK3588GPU_ACPI_EVAL_IN *In, RK3588GPU_ACPI_EVAL_OUT *Out)
{
  CHAR      Name[8];
  NTSTATUS  St;

  if (!GpuAcpiNameOk(In->Name) || In->ArgCount > RK3588GPU_ACPI_MAX_ARGS) {
    RtlZeroMemory(Out, sizeof(*Out));
    Out->Type = RK3588GPU_ACPI_TYPE_NONE;
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  RtlCopyMemory(Name, In->Name, sizeof(Name));
  Name[7] = 0;
  St = GpuAcpiEval(Dev, Name, In->ArgCount, In->Args, Out);   // 会先清零 Out（In 已拷到调用者的局部变量）
  Out->Result.Status = St;
  Out->Result.Step = NT_SUCCESS(St) ? RK3588GPU_STEP_DONE : RK3588GPU_STEP_ACPI;
}
