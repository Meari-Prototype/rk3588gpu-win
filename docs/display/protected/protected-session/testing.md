# 受保护会话与硬件保护分配的测试

本文件写受保护会话探针 `kmtprobe protsess` 的命令、输出、判读与验证记录。能力位与拒绝日志行见 [reference.md](reference.md)，职责与边界见 [README.md](README.md)。

## 探针做什么

驱动不提供受保护会话 DDI，应用调用 `D3DKMTCreateProtectedSession` 时由 dxgkrnl 直接返回失败，到不了本驱动 `[推断]`。微软对这个接口只写成功返回 `STATUS_SUCCESS`，没有写驱动不提供会话 DDI 时应用得到什么 `[SDK: shared/d3dkmthk.h:5545-5558][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_createprotectedsession]`。探针在适配器上试建一次会话，把系统实际返回的码记下来，板上的取值记进验证记录。

```
kmtprobe-arm64.exe protsess [-Adapter <luid-hex>]
```

1. 打开适配器并建设备：缺省自动识别本项目的渲染适配器，`-Adapter` 指定 LUID。
2. `D3DKMTCreateSynchronizationObject2` 建一个监控栅栏（`D3DDDI_MONITORED_FENCE`，初值 0）。受保护会话必须挂在一个监控栅栏上 `[SDK: shared/d3dkmthk.h:5550-5551]`。
3. `D3DKMTCreateProtectedSession` 建受保护会话（设备加栅栏，不带私有数据）。
4. 若建成功：先 `D3DKMTQueryProtectedSessionStatus` 查询会话状态，再 `D3DKMTDestroyProtectedSession` 拆除会话。
5. 拆栅栏、拆设备、关适配器。全程只读：不开窗口、不改注册表、不发诊断 Escape。

## 输出与判读

| 行 | 内容 |
|---|---|
| `PROTSESS adapter=<LUID 高位>:<LUID 低位> ours=<0\|1> create=0x<状态> (<名字>) handle=0x<句柄>` | 建会话的返回码、码名与会话句柄；建失败时句柄为 0 |
| `PROTSESS query=… status=…` | 只有建成功时输出：状态查询的返回码与会话状态（0 = OK，1 = INVALID）`[SDK: shared/d3dkmthk.h:5566-5571]` |
| `PROTSESS destroy=…` | 只有建成功时输出：拆会话的返回码 |
| `TEST protsess_rejected PASS\|FAIL\|SKIP` | 判定行，取值见下面的判定表 |
| `RESULT PASS\|FAIL\|INFO` | 末行，与退出码一致 |

| 判定 | 条件 | 含义 |
|---|---|---|
| `PASS` | `create=` 是失败码 | 预期结果：驱动不提供受保护会话 DDI，dxgkrnl 拒绝了调用 |
| `FAIL` | 会话建成功 | 驱动不该让会话建起来。看内核日志与 `query=`、`destroy=` 两行的取值，按缺陷处理 |
| `SKIP` | 没识别到本项目的适配器 | 没有可判的对象；末行 `RESULT INFO`，退出码 0 |

- 状态码名表有九个常见项：`OK`、`NOT_IMPLEMENTED`、`INVALID_HANDLE`、`INVALID_PARAMETER`、`INVALID_DEVICE_REQUEST`、`NO_MEMORY`、`ACCESS_DENIED`、`INSUFFICIENT_RESOURCES`、`NOT_SUPPORTED`；表外的码输出 `?`，开发板上得到后补进表里。
- 退出码：0 = `PASS` 或 `SKIP`；1 = `FAIL`，或基础设施失败（枚举、打开适配器或设备、建栅栏；拆栅栏失败另输出一行 `INFO`，内容是 `destroy_fence_nt=…`，不改退出码）；2 = 用法错。
- 电脑上的显卡可能支持受保护会话，探针会输出 `PASS` 或别的码：电脑显卡的结果只作记录，不判。

## 开发板判读

1. 在开发板上运行包里的 `kmtprobe-arm64.exe protsess`。
2. 判：`TEST protsess_rejected PASS`；记下 `create=` 的状态码；没有蓝屏。
3. `create=` 的取值写进下面的验证记录。它就是应用建受保护会话时实际得到的返回码。

## 验证记录

| 日期 | 驱动包 | `create=` | 结论 |
|---|---|---|---|
| 2026-10-29 | — | — | 电脑上运行：没有本项目的适配器时输出 `SKIP`；对电脑显卡（`-Adapter` 指定）`create=0xC000000D (INVALID_PARAMETER)`，只作记录 |
| 2026-11-07 | 30.0.1106.2320 | `0xC000000D (INVALID_PARAMETER)` | `TEST protsess_rejected PASS`，`handle=0x00000000`，没有蓝屏。这个码与电脑显卡上的相同，只凭它不能断定拒绝的原因是驱动没有受保护会话 DDI |
