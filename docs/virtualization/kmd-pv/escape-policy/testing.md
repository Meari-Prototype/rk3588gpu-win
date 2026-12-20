# Escape 与诊断接口的限制：测试

- 文档号：`VRT-KPV-ESC`。

本文件写单元测试的组名与覆盖，以及 `kmtprobe escmatrix` 在宿主与来宾的预期结果表；上板按这张表判。

## 单元测试

组名 `VRT-KPV-ESC escape-policy`，在 `test/hosttest_core.c`，随 `pwsh -NoProfile -File test\run-core.ps1` 运行。覆盖：

- 调用方判定 `RkgPvEscCallerIsVm`：进程输入组合 × `D3DDDI_ESCAPEFLAGS` 的 0x00～0xFF 逐值（重点 0x20 `VirtualMachineData`、0x40 `DriverKnownEscape`、0x80 `DriverCommonEscape`；按 SDK 头逐个取值 `[SDK: shared/d3dukmdt.h:594-629]`）。
- 开发板实测的进程标志原样输入：工作者进程 flags 0x8、来宾进程 flags 0x6。
- 码属性判定 `RkgPvEscGuestAllowed` 与码表的 `RKGPU_ESCF_GUEST`：驱动码表逐行断言，带这一位的码恰好是测试里独立写的七个字面值（mesa 统计的结果），两边漂移即失败；带这一位的码都断言不是管理级、不是保留号段；`0xE08` 断言为公开级加来宾属性。
- 码表每一行 × 进程分类 0～3 × `VirtualMachineData` 0/1 的入口结果：非虚拟机调用原样放行，虚拟机调用只放行带来宾属性的码。
- 码表以外的码不在表里；`0xC81` 不在码表（旧私有接口的用户映射码，驱动里没有它的处理函数）。

安全虚拟机的判定在组名 `VRT-KPV-DATA secure-vm`（同一命令运行，覆盖与输入来源见 [虚拟机数据与安全虚拟机](../vm-data/README.md)的测试一节）：处理分类四种组合、`DriverKnownEscape` 标志组合、`D3DDDI_DRIVERESCAPETYPE` 四种与越界值、私有数据比类型字段短，以及安全层叠加在来宾属性之上的入口语义组合。

## kmtprobe escmatrix 的预期结果

`kmtprobe escmatrix` 在本驱动的适配器上建设备，逐码发一次参数合法的请求，每码一行 `ESC code=0x<码> name=<名字> nt=0x<DDI 返回值> status=0x<信封 status>`。用法与发的码见 [kmtprobe 的工具文档](../../../testing/board/kmt-tools/README.md)。`nt` 全 0 表示 DDI 成功；信封 `status` 的取值：`0` 成功、`0xC0000022` = `STATUS_ACCESS_DENIED`、`0xC00000BB` = `STATUS_NOT_SUPPORTED`、`0xC000000D` = `STATUS_INVALID_PARAMETER`、`0xC0000010` = `STATUS_INVALID_DEVICE_REQUEST` `[SDK: shared/ntstatus.h:2381、:3798、:2174、:2202]`。

### 宿主（管理员进程）

| 码 | 名字 | 预期（nt / status） | 说明 |
|---|---|---|---|
| `0x800` | `GET_STATE` | 0 / 0 | 管理级放行（管理员令牌） |
| `0xE00` | `LOOPBACK` | 0 / 0 | 公开级回环 |
| `0xE01` | `DIAG_COUNTERS` | 0 / 0 | 设备级诊断计数 |
| `0xE03` | `DISP_STATE` | 0 / 0 | 公开级显示状态 |
| `0xE04` | `DISP_LINK` | 0 / 0 | 管理级 + Level 2（探针带 `HardwareAccess`） |
| `0xE08` | `VIDEO_STATE` | 0 / 0 | 公开级视频状态（只读，不读写视频寄存器） |
| `0xC00` | `PANTHOR_DEV_QUERY` | 0 / 0 | 渲染级 |
| `0xC04` | `VM_GET_STATE` | 0 / 0 | 渲染级 |
| `0xC40` | `VERSION` | 0 / 0 | 渲染级 |
| `0xC80` | `DEVICE_INFO` | 0 / 0 | 渲染级 |
| `0xC0B` + `0xC0C` | tiler 堆建 / 毁 | 0 / 0 | 成对发，建了马上毁 |
| 码表外的码 | — | `0xC0000010` / — | 查表层拒绝，DDI 失败 |
| `0xE00` 带 `DriverKnownEscape` | `LOOPBACK` | `0xC000000D` / — | 系统返回的码：请求在到达本驱动之前被拒，宿主内核日志没有这一行（开发板实测） |

### 来宾（`GpuPv` 为缺省，来宾进程）

带来宾属性的五个码与宿主相同，其中 `0xC0B` 与 `0xC0C` 成对发；其余与宿主不同，全部拒绝：

| 码 | 预期（nt / status） | 宿主内核日志 |
|---|---|---|
| `0xC00`、`0xC04`、`0xC0B`、`0xC0C`、`0xE08` | 0 / 0 | 无拒绝行（放行；`0xC0A`、`0xC41` 同带来宾属性，探针不发） |
| `0x800`、`0xE04` | 0 / `0xC0000022` | `not created by an elevated administrator` 一行（管理员位拒绝，先于本模块） |
| `0xE00`、`0xE03`、`0xE01` | 0 / `0xC0000022` | `escape <名字> (0x<码>) refused at VM guest: VM process may only send codes marked for guests …`，每个码一行 |
| `0xC40`、`0xC80` | 0 / `0xC0000022` | 同上一行式，每个码一行 |
| 码表外的码 | `0xC0000001` / — | `escape: unknown code 0xd00` 与 `ddi: Escape -> 0xc0000010` 两行：本驱动在宿主返回 `0xC0000010`（查表层拒绝，DDI 失败），经半虚拟化通道到来宾换成 `0xC0000001`（开发板实测） |
| `0xE00` 带 `DriverKnownEscape` | `0xC000000D` / — | 无：系统返回的码，请求在到达本驱动之前被拒（宿主与来宾同值，开发板实测） |

同一个（步骤、码）只写第一次拒绝日志，之后只计数——来宾连发同一码多次，内核日志里该码的拒绝行仍只有一行。`0x800` 的管理员位拒绝同样经 `RkgEscRefuse` 写，按步骤 `admin rights` 与码去重（`driver/escape.c` 的 `RkgDxgkEscape` 权限段）。

来宾里的视频能力查询（D3D11 视频能力查询，或 kmod 读视频状态）发的也是 `0xE08`，与探针的这一行同一判据：0 / 0，宿主内核日志没有 `0xE08` 的 `VM guest` 拒绝行。

安全虚拟机（`Flags.SecureVirtualMachine` = 1）在本开发板上搭不出来（GPU 不在系统 IOMMU 后面），那一半的行为只有单元测试：安全虚拟机不带 `DriverKnownEscape` 的码一律拒绝（信封 `0xC0000022`），带标志的返回 `STATUS_NOT_SUPPORTED`（`0xC00000BB`）。`escmatrix` 在安全虚拟机里无从运行，上表不覆盖这一情形；判据归 [虚拟机数据与安全虚拟机](../vm-data/README.md)，这一情形仅由单元测试覆盖。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-30 | 0.0.1030.956 | 宿主运行 `kmtprobe-arm64.exe escmatrix`：13 行与宿主预期表一致，带 `DriverKnownEscape` 的一行返回 `0xC000000D`。 |
| 2026-10-30 | 0.0.1030.2026 | 来宾 `rk-guest` 运行 `run-in-guest.ps1 -Name escmatrix -Probe kmtprobe-arm64.exe -ProbeArgs escmatrix`：11 行与来宾预期表一致，宿主每码一行拒绝。两行与宿主不同：码表外 `0xD00` 来宾收到 `0xC0000001`（驱动返回 `0xC0000010`，经半虚拟化通道换了码）；带 `DriverKnownEscape` 的返回 `0xC000000D`，驱动没有收到。宿主再运行一次与 0.0.1030.956 逐行相同。 |
