# 共享栅栏的测试

本文件写本模块的单测、探针 `-sharefence` 的判定与开发板验证记录。分工与规则见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 单测

`d3d12_fence_test` 用假设备与假队列核对：

| 分组 | 覆盖的内容 |
|---|---|
| 建栅栏 | `FenceCount` 为 0、1、2；`Fences` 为空与非空；`Flags` 取 0、1、2、0xFFFFFFFF；两个地址取 0 与 `0x0000000100000000`（开发板实测之外的非零值）；对象没有建出时再拆一次不改变计数 |
| 建成行 | 两个地址为 0 与非 0 各一次：行里有 `FenceValue` 与 `MonitoredValue` 的原值；任一为 0 时同一行末尾有 `the runtime did not map a GPU address for this fence` |
| 信号与等待 | 队列句柄为空、队列没有建出、操作结构为空、栅栏句柄为空、栅栏没有建出各拒绝一次；`Value` 取 0、1、`UINT64_MAX` 都收下；`PhysicalAdapterMask` 原样保留；每台设备第一次信号与第一次等待各写一行 |
| 销毁 | 建出的栅栏销毁时计数减一、写销毁行；没有建出的栅栏只写原因 |

## 探针 `-sharefence` 的判定

`d3d12probe -sharefence` 不开窗口，不画任何东西。每个子测试一行 `TEST <名> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。

| 子测试 | 判定 |
|---|---|
| `fence_child` | 子进程退出码 0；父进程等到的 `completed=2`；读回子进程写的共享缓冲 `diff=0` |
| `fence_11_to_12` | D3D12 队列等 1 之后排的拷贝在 D3D11 发 1 之前 300 ms 内不完成，发 1 之后完成 |
| `fence_12_to_11` | 方向相反，判定相同 |
| `fence_cross_adapter` | 只记录 `hr`，计入 pass |

- 每项写 `hr`、等待的完成时刻与 `GetCompletedValue`；超时按看门狗退出（码 4）。
- 子进程用同一 LUID 自建设备；共享提交缓冲与 `-share` 的 `share_buffer` 同一建法。
- `fence_child` 的两轮都先等子进程报"栅栏已打开"。父进程与两个共享句柄一样，经 `CreateProcess` 的继承表交给子进程一个自动复位事件；子进程打开共享栅栏之后、发信号之前置它。父进程先等这个事件或子进程退出，上限为看门狗（`-t`，缺省 60000 ms）的剩余时间；子进程先退出时判 `FAIL step=ready`。收到事件之后才发 1，5 秒的栅栏等待从收到事件之后算。
- 明细行的 `ready_ms` 是从起子进程到收到事件的毫秒数，`wait_ms` 是之后等栅栏到 2 的毫秒数。子进程的启动与设备建设不计入 5 秒的栅栏等待。
- `-childdelay <毫秒>`（0～60000，缺省 0）只供自测：子进程建好设备之后、打开共享栅栏之前先等这么久，用来检验父进程的 5 秒等待确实从收到事件之后算。它只推迟子进程打开栅栏的时刻，不给其它组用；`-h` 里有同样的说明。
- 子进程的标准输出与标准错误接同一条匿名管道，管道缓冲约 4 KiB。父进程起子进程之后另起一个读线程，把管道内容一直读进内存缓冲（上限 4 MiB），等"已打开"事件、等栅栏与读回期间都在读，子进程不会因管道写满而阻塞在写调用里。开发板上开着详细档时，驱动经标准错误写出的日志在子进程打开栅栏之前就超过 4 KiB。子进程被看门狗终止时，已写出的输出照样逐行转印。
- `-childnoise <字节数>`（0～1048576，缺省 0）只供自测：子进程建好设备之后、打开共享栅栏之前，往标准错误写不少于这么多字节的填充行（`childnoise <行号> ....`，每行 100 字节），模拟开发板上的详细日志。它不改变其它行，不给其它组用；`-h` 里有同样的说明。
- WARP 上末行 `RESULT pass=4 fail=0 exit=0`；`fence_cross_adapter` 收 `hr=0`。
- WARP 上加 `-childnoise 4200`、`65536` 与 `1048576` 时末行仍为 `RESULT pass=4 fail=0 exit=0`，填充行全部转印，没有 `output_dropped=1`。对照：父进程等事件期间不读管道的写法下，`-childnoise 3900` 通过，`4200` 起 `fence_child` 与开发板同样 `FAIL step=ready watchdog=<毫秒> ms`。
- WARP 上加 `-childdelay 7000 -t 3000 -childnoise 65536` 时 `fence_child` 判 `FAIL step=ready watchdog=3000 ms`、子进程行 `exit=0x00000004 timeout=1`，被终止之前写出的 662 行填充照样转印。
- WARP 上加 `-childdelay 7000` 时末行仍为 `RESULT pass=4 fail=0 exit=0`，两轮 `ready_ms` 不小于 7000（实测 7111 与 7109），`wait_ms` 小于 5000（实测 2）。

## 开发板验证记录

| 日期 | 驱动包 | 运行 | 现象 | 结论 |
|---|---|---|---|---|
| 2026-11-26 | 总包 30.0.1126.430 | `d3d12probe -sharefence`，两个架构 | `RESULT pass=8 fail=0 exit=0`；`fence_child` 的 `cpu` 一轮 `ready_ms=671`（x64 为 813）、`wait_ms=63`（x64 为 65）、`completed=2`、`diff=0`，子进程 `PASS step=all completed=2`；内核日志 `E` 行 0 | 满足。父进程等待期间读子进程输出管道之后，`fence_child` 不再超时 |
| 2026-11-25 | 总包 30.0.1125.1200 | `d3d12probe -sharefence`，两个架构 | `RESULT pass=6 fail=2 exit=1`；`fence_child` 的 `ready_ms=60049`，`TEST fence_child FAIL step=ready watchdog=60000 ms` | 不满足。父进程等待子进程就绪期间不读子进程的输出管道，子进程写出约 4.5 KB 后阻塞；另行处理 |
| 2026-11-25 | 总包 30.0.1124.2311 | `d3d12probe -sharefence`，两个架构 | `fence_child` 两轮都是 `wait=258 wait_ms=4992 completed=1 rb_hr=0x80004005 run_wait=4294967295`，`TEST fence_child FAIL step=wait`；子进程 `PASS step=all completed=2`；本驱动每进程第一个 D3D12 设备 11.0～11.7 秒（WARP 0.13 秒） | 驱动与系统的栅栏路径正常：父子两侧打开的是同一个内核同步对象，子进程的信号到了 2。5 秒的栅栏等待从父进程发 1 起算，计入了子进程的启动与设备建设，故到 5 秒时栅栏仍是 1。探针改为先等"栅栏已打开"事件，5 秒从收到事件之后算；两个架构的判据在采用这一改动的包上重测 |
| 2026-11-22 | 事实采集包（共享缓冲的打开入口为桩） | `d3d12probe -sharefence`，两个架构 | `fence_11_to_12`、`fence_12_to_11` 都 `PASS`：`open_hr=0x00000000`、`early_wait=258`、`completed12=1 completed11=1 diff=0`；`fence_cross_adapter` `flags=0x3 hr=0x00000000`；`fence_child FAIL step=wait wait=258 timeout=5000 ms`，子进程 `D12P-SHAREFENCECHILD fence_child FAIL step=open_buffer hr=0x887a0005` | D3D11 与 D3D12 之间的共享栅栏互开互发互等；`fence_child` 的失败在共享缓冲的打开，不在栅栏，共享缓冲实现后应随之通过 |
| 既有记录 | 既有驱动包 | D3D11 栅栏经 NT 句柄导入 OpenCL | `CreateFence(D3D11_FENCE_FLAG_SHARED)` 与 `CreateSharedHandle` 成功；四遍互发互等 `PASS` | D3D11 的共享栅栏与内核监视栅栏在开发板上可用 |
