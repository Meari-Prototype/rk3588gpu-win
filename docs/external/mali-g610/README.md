# Mali-G610 与 CSF 固件

本目录记录 Mali-G610 GPU 与板上 CSF 固件的硬件事实。寄存器、固件镜像与接口、页表格式、故障编码和实测值由几个模块共用，模块文档只写本项目自己的做法，并链接到这里。

- 文档号：`EXT-MALI`。
- 读者：使用、排障或参与开发 `rk3588gpu-win` 的开发者。
- 只写硬件与固件事实，不写本驱动的做法。本项目的做法见 `docs/kmd/` 各模块的 `design.md`。

## 依据的写法

| 标签 | 含义 |
|---|---|
| `[参考: 路径:行号]` | `ref/` 下的第三方源码、mesa 上游代码 |
| `[SDK: 头文件:行号]` | WDK、Windows SDK 的头文件 |
| `[网页: URL]` | 微软文档等网页 |
| `[推断]` | 没有直接依据 |

- 本项目的代码不加依据标注。文件中用"—"作依据的，依据是本仓库的驱动代码，位置写在该文件或本节正文里。
- 寄存器偏移照 Linux panthor 的定义改写成绝对偏移，定义在 `driver/regs.h`。
- 板上值来自开发板日志；换固件版本后要重新核对。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [registers.md](registers.md) | GPU_CONTROL 与 JOB_CONTROL 寄存器、64 位计数器的读法、三组中断、L2 与一致性、MMU 与 AS 寄存器 |
| [power-clock.md](power-clock.md) | RK3588 的 PMU、CRU、PLL 频率、电压、电压控制的路径与开机快照 |
| [firmware-csf.md](firmware-csf.md) | CSF 镜像格式、共享段与全局/CSG/CS 接口、同步对象、门铃寄存器、MCU 控制、定时器 |
| [paging.md](paging.md) | GPU 页表格式、描述符与属性、AS_MEMATTR/TRANSCFG、MCU 地址空间 |
| [faults.md](faults.md) | MMU 故障状态字、异常码、CS 事件与阻塞原因、进展计时器 |
| [board.md](board.md) | 本板的 GPU 与 CS 能力、中断向量、固件取值与各项耗时 |

## 不写在这里

- 本项目的用法、取值与板上证据：留在 `docs/kmd/` 各模块的 `platform.md`，这里只写外部事实。
- dxgkrnl 与 VidSch 的规则：见 [dxgkrnl 与 dxgmms2](../dxgkrnl/README.md)。
- 显示控制器 VOP2 与 HDMI：见[显示控制器 VOP2 与 HDMI](../vop2-hdmi/README.md)。

## 术语

| 术语 | 定义 |
|---|---|
| CSF | Command Stream Frontend，Mali 的固件驱动前端 |
| CSG | 调度组，一组 CS 队列的容器 |
| CS | 队列，对应一条命令环 |
| MCU | GPU 上的固件处理器 |
| PMU | RK3588 的电源管理单元 |
| CRU | RK3588 的时钟与复位单元 |
| AS | GPU 的地址空间槽。AS0 分配 MCU，AS1～AS7 分配用户进程 |
| 门铃寄存器 | 主机通知固件取环或重新检查状态的寄存器。写 1 触发，地址见 [firmware-csf.md](firmware-csf.md) |
