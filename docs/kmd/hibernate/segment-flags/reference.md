# 段的保留标志的接口与日志

本文件列保留标志的纯函数、段描述符取值、段日志行与 `kmtprobe -segpower` 的用法和判据。设计见 [design.md](design.md)。

- 文档号：`KMD-HIB-SEGF`。

## 纯函数

函数在 `driver/pwrsave_calc.c`，由内核与主机单测共编；位值定义在 `driver/pwrsave.h`。

| 函数 | 入参 | 返回 |
|---|---|---|
| `RkgPsSegPreserve(Want, Out)` | `Want`：要设的保留位（`RKG_PS_SEG_KEEP_*` 的组合）；`Out`：合法组合 | `RKG_PS_SEG_LEGAL`、`NORMALIZED`、`REFUSED` |
| `RkgPsSegPreserveLegal(Flags)` | 段标志的整字，或只有保留位的字 | 1 = 保留位是四种合法组合之一；0 = 不是 |
| `RkgPsSegPreserveName(Result)` | 第一个函数的返回值 | `legal`、`normalized`、`refused`、`?` |

位值与结果码：

| 名字 | 值 | 含义 |
|---|---|---|
| `RKG_PS_SEG_KEEP_STANDBY` | 0x080 | `PreservedDuringStandby` |
| `RKG_PS_SEG_KEEP_HIBERNATE` | 0x100 | `PreservedDuringHibernate` |
| `RKG_PS_SEG_KEEP_PARTIAL` | 0x200 | `PartiallyPreservedDuringHibernate` |
| `RKG_PS_SEG_LEGAL` | 0 | 入参已是合法组合 |
| `RKG_PS_SEG_NORMALIZED` | 1 | 缺待机位，补上后合法 |
| `RKG_PS_SEG_REFUSED` | 2 | 拒绝：带三个保留位以外的位，或补完仍不合法 |

拒绝时 `Out = 0`。调用者不设保留位，并写原因。

## 段的取值

驱动只报光圈段一个。段号与整字标志：

| 段 | 构成 | 标志字 |
|---|---|---|
| 1 光圈段 | `Aperture \| CpuVisible \| LocalBudgetGroup`，`vop_mmu` 就绪后另加 `DirectFlip` 0x400；不报在光圈段上无效的 `PopulatedFromSystemMemory` | 加保留位 0x180 后未就绪 `0x00080185`、就绪 `0x00080585` |

光圈段加 0x180（待机加休眠）。

## 段日志

`start device` 时系统调 `QUERYSEGMENT4` 第二趟，驱动写光圈段一行：

| 行 | 级别 | 含义 |
|---|---|---|
| `qai: segment 0 (aperture) flags 0x<flags> keep 0x<keep> (standby <0\|1> hibernate <0\|1> partial <0\|1>)` | `I` | 光圈段的整字标志、保留位与三位取值 |
| `qai: segment <n>: preserve bits 0x<want> refused by the combination rule (legal: standby/hibernate/partial 1/1/0, 1/0/1, 1/0/0, 0/0/0; both hibernate bits need standby); no preserve bit is set` | `W` | 组合被拒；不设保留位 |
| `qai: segment <n>: preserve bits 0x<keep> are not one of the four legal combinations; no preserve bit is set` | `W` | 复核不通过；不设保留位 |

本驱动的正常值是 `keep 0x180 (standby 1 hibernate 1 partial 0)`。

## `kmtprobe -segpower`

用法：

```
kmtprobe-arm64.exe segpower [-Adapter <luid-hex>]
```

过程：

1. 按缺省规则或 `-Adapter` 找到适配器，打开并建一个设备（查询本身只用 `AdapterLuid`）。
2. 先发 `D3DKMT_QUERYSTATISTICS_ADAPTER` 取 `NbSegments`。
3. 再对每个段号发 `D3DKMT_QUERYSTATISTICS_SEGMENT`，读 `D3DKMT_QUERYSTATISTICS_SEGMENT_INFORMATION.PowerFlags` `[SDK: shared/d3dkmthk.h:3881-3887]`。
4. 每段一行 `SEGPOWER`，末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<code>`：读回是合法组合的段各计一项 `pass`，`FAIL` 行计入 `fail`。

输出行：

| 行 | 内容 |
|---|---|
| `SEGPOWER adapter=<high>:<low> ours=<0\|1> segments=<n> note=...` | 查到的段数 |
| `SEGPOWER seg=<n> aperture=<0\|1> retain=<s>/<h>/<p> (standby/hibernate/partial) legal=<0\|1> commit_limit=0x<hex> bytes_committed=0x<hex> bytes_resident=0x<hex>` | 一个段的三个保留位与用量 |
| `SEGPOWER FAIL seg=<n> retain=<s>/<h>/<p> note=not one of 1/1/0, 1/0/1, 1/0/0, 0/0/0 (both hibernate bits need standby)` | 读回的不是合法组合 |
| `SEGPOWER FAIL adapter=... nt=...` 或 `SEGPOWER FAIL seg=<n> nt=...` | 查询失败 |
| `SEGPOWER INFO segments=0 note=...` | 适配器报 0 个段 |

正常结果：

```
SEGPOWER adapter=0x00000000:0x00000000 ours=1 segments=2 note=PowerFlags read back from D3DKMTQueryStatistics(SEGMENT)
SEGPOWER seg=0 aperture=1 retain=1/1/0 (standby/hibernate/partial) legal=1 commit_limit=0x10000000 bytes_committed=0x0 bytes_resident=0x0
SEGPOWER seg=1 aperture=0 retain=1/1/0 (standby/hibernate/partial) legal=1 commit_limit=0x8000000 bytes_committed=0x0 bytes_resident=0x0
RESULT pass=2 fail=0 skip=0 exit=0
```

上面的值是格式示例，不是开发板实测值；`commit_limit` 与用量随模式与分配变化。

退出码：0 = 没有 FAIL；1 = 查询失败或读回的组合不合法；2 = 用法错。没识别到本项目的适配器或适配器报 0 个段时，末行 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0。

### 开发板判据

1. 内核日志有 `qai: segment 0 (aperture) ... keep 0x180 (standby 1 hibernate 1 partial 0)` 一行。
2. `kmtprobe -segpower` 的 `SEGPOWER seg=0` 行是 `retain=1/1/0`、`legal=1`。
3. 末行 `RESULT pass=<n> fail=0 skip=0 exit=0`，`pass` 等于段数。

任一段不是 1/1/0 时，先看内核日志的段日志与 `W` 行，再看 `-Adapter` 有没有指到别的适配器。

## 相关日志与开关

本模块没有新开关，也没有新计数器。保留位在 `QUERYSEGMENT4` 时报一次；`kmtprobe -segpower` 是只读查询，不改驱动状态。
