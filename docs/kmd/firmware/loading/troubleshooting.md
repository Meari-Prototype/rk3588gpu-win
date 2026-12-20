# 固件读取与解析的排障

本文件按日志行与状态码定位装载失败。

- 文档号：`KMD-FW-LOAD`。

日志走驱动内核日志；`LiveLog` 为 1 时同时写到 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`（安装脚本在设备启动前写 1；发行缺省为 0）。日志行与错误码见 [reference.md](reference.md)。

## 读文件与镜像

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `fw: cannot read \SystemRoot\...\mali_csffw.bin: status 0x…` | 文件不存在、被占用或读失败 | 用 `status` 查 NTSTATUS；看 `INF` 的 `CopyFiles` 是否装上 | 重装驱动包，或改正 `Parameters\FirmwarePath` |
| `fw: <路径> is 0 bytes (allowed 1..4194304)` | 路径指到空文件 | 看日志里的路径与文件大小 | 换成正确的镜像；查 `FirmwarePath` 是否写错 |
| `fw: <路径> is <N> bytes (allowed 1..4194304)`，N 大于 4194304 | 放了别的镜像 | 比对文件大小：本板镜像 282624 字节 | 换回 `firmware\mali_csffw.bin` |
| `fw: <路径> is not usable (status 0x…): falling back to <路径>` | 驱动库目录里的副本读不出 | 看两行路径与状态码 | 重装驱动包；仍失败时检查 `FirmwarePath` 覆盖 |
| `fw: image …: invalid firmware magic (offset 0x0)` | 文件不是 CSF 固件 | `python tools\fwparse.py <文件>` | 换镜像 |
| `… unsupported firmware binary header major version (offset 0x0)` | 镜像文件头主版本不是 0 | 同上 | 换本板对应的镜像 |
| `… section VA not 4 KiB aligned (offset 0x…)` | 段 VA 未按 4 KiB 对齐 | 看 `offset` 定位 entry | 换镜像；不要手改固件 |
| `… shared interface region not found` | 镜像里没有 MCU VA 0x04000000 的共享段 | 用 `fwparse.py` 看段表 | 换镜像 |
| `… two loaded sections overlap in MCU VA (offset 0x…)` | 两个要装载的段 VA 区间重叠 | 看段表 | 换镜像 |

## 段装载与页表

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 某段只有 `fw: entry` 行，没有对应的 `fw: sec<k>` 行 | 该段是 PROT 段或空段，按设计跳过 | 看 entry 行的 `(PROT)`、`(empty)` 标记 | 正常，不处理 |
| `mem: fw-sec<N>: no room for <n> pages (pool used 0x… of 0x…)` | 池不够，常见于只分到 2 MiB 的那次 | 看 `mem: pool … size=…` 那行 | 重启后再试；或检查是否有旧装载未释放 |
| `mem: no contiguous pool below 4 GiB (tried 4 MB and 2 MB, WC and NOCACHE)` | 系统给不出 4 GiB 以下的连续内存 | 看前后 `mem:` 行 | 重启设备；仍失败则重启系统 |
| `fw: <n> L3 pages mapped, <t> table pages, pool used …` 的页数与本板记录不符 | 镜像不是本板那份 | 与本板记录比对：224 页、9 个表页 | 换镜像 |

## 状态与后续操作

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `fw: AS0 is UNMAPPED (disabled after an AS0 page fault or an MCU bus fault in a failed FW_START): tear the firmware down and load it again first` | 上一次启动失败时因 AS0 页错误或 MCU 地址空间上的 GPU 总线错误，驱动把 AS0 置成了 `UNMAPPED` | 看上一次启动失败时的 `fw: fault state after a failed FW_START: <结论>; …` 一行，以及其后的 `fw: AS0 page fault after a failed FW_START: AS0 -> UNMAPPED, then flush caches, before stopping the MCU` 或 `fw: GPU bus fault on the MCU address space after a failed FW_START: AS0 -> UNMAPPED, then flush caches, before stopping the MCU` 一行 | 停止设备再启动，让固件重新装载；不能直接重试启动 |
| 装载返回 `STATUS_INVALID_DEVICE_STATE`，步码 1 | 硬件状态不是 `ON` | 看日志里 `bringup … FAILED` 的 HwState 与步码 | 先上电；引擎在运行就先停引擎 |
| `StartDevice` 失败，设备报代码 43 | bringup 的某一步失败，最后一行给出状态与步码 | 看 `bringup (start device): FAILED: last step '<步>' status 0x… step N …` 那一行 | 步码 8 查读文件与解析；9 查池；10 查页表；11 查 AS0 |
| `fw: BROKEN: host-side firmware image copy (<N> bytes) freed; pool and page tables still kept` | 拆除时有步骤超时，GPU 可能仍在访问池与页表 | 看拆除前一步的 `fw:`、`mmu:`、`reset:` 行 | 重启系统；`BROKEN` 是故意保留内存的状态 |
| `fw: host-side firmware image copy (<N> bytes) freed (device released)` | 设备正常拆除时释放镜像副本 | — | 正常，不处理 |
