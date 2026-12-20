# 渲染类 Escape 的测试

- 文档号：`KMD-UAPI-RESC`。

本文件写电脑上的自测、开发板上的判据和验证记录。工具的使用方法见 [测试与诊断工具](../../../testing/README.md)。

## 电脑端

| 组名 | 覆盖什么 | 命令 | 判据 |
|---|---|---|---|
| H1 uapi 布局 | 参数结构逐字段对着 Mesa 26.0.8 的 `panthor_drm.h` 核对，含 `dev_query` 的字段偏移、各码的参数结构大小、`0x85883xxx` 码值 | `pwsh -NoProfile -File test\run.ps1` | 输出 `/W4 /WX` 零警告，`hosttest1.txt` 最后一行 `RESULT: PASS` |
| H2 偏移解析 | `ureq.c` 的偏移越界、对齐、`E2BIG` 判定，用 `dev_query` 的尺寸做样例；信封本身的校验在 `escape.c` 的分发层，不在这里测 | 同上 | 同上 |
| H19 呈现 BLT 的纯函数 | 核登记载荷 `RkgDispCalcPBltRegCheck` 的每条拒绝（魔数、版本、`Flags`、队列号、工作组尺寸、模板流地址与长度、源格式）与接受；选红蓝交换模板与 10 位转换模板；算参数块与工作组数；编 `MOV48`、`MOV32`、`CALL`；第 2 版第三段地址派生 | `pwsh -NoProfile -File test\run-core.ps1` | `RESULT: PASS`，H19 一节无失败 |
| 码表与头文件对照 | `gpudiag` 的码表逐行比共享头的码与 `RKGPU_ESC_COUNT` | `pwsh -NoProfile -File tools\gpudiag.ps1 selftest -Header driver\rk3588gpu_wddm.h` | 最后一行 `selftest: OK` |
| ABI 编译核对 | 由 `gpudiag selftest -EmitC` 生成 `C_ASSERT` 与共享头逐项编译比对 | `pwsh -NoProfile -File tools\check-abi.ps1` | 最后一行 `RESULT: OK` |

- H1 的对照里，把共享头与 Mesa 的头一起包含时，`driver/rk3588gpu_uapi.h` 末尾的编译期断言会自动核对同名结构的大小。
- `gpudiag selftest -EmitC` 能把码表的属性与入出参大小生成 `C_ASSERT`，编不过即不一致。这份码表是 `gpudiag.ps1` 自己的一份副本，驱动码表增删码时要同步改它。

## 呈现 BLT 登记的验证

`0xC41` 分成两半，测法不同。

| 部分 | 怎么测 | 判据 |
|---|---|---|
| 核登记载荷（魔数、版本、`Flags`、队列号、工作组尺寸、两段模板流的地址与长度、源格式、第 2 版的第三段长度与 10 位源格式） | H19 的纯函数单测 `RkgDispCalcPBltRegCheck`，`test\run-core.ps1` | 每条拒绝各一个用例，合法载荷与第 2 版登记各有用例，全部通过 |
| 登记、覆盖、清除、拒绝、随上下文释放、计数 | 只能在开发板上测：要真实的 `RKG_CONTEXT`、`hContext` 与 `RkgContextDestroy`，没有纯函数可切 | 内核日志里 `escape PRESENT_BLT_REG` 的四行（登记、覆盖、清除、拒绝）与 `released its present blt registration` 行；停设备的 `present blt reg counts` 行各项符合预期 |

- 登记与清除的判定不看返回值以外的东西：成功都回 `STATUS_SUCCESS`，拒绝一律回 `EINVAL`，原因只在日志里。
- 开发板上判登记的是日志行的 `context %p`：它必须与同一帧、同一进程的 `ddi: Present ... context %p` 指针相同。不同就说明 `pfnEscapeCb` 带的 `hContext` 与交帧用的不是同一个上下文 `[推断]`。
- 拒绝的四种原因各写一行，之后只计数；`present blt reg counts` 行按原因分格，能看出是哪一类拒绝。

## 开发板

| 工具 | 用到的码 | 判据 |
|---|---|---|
| `gpudiag bringup` | `0xC80` | 读出 `hw_state` 与引擎状态，作为后续命令的前置 |
| `gpudiag engine info` / `start` / `stop` / `reset` | `0xC80`、`0xCC0` | 每条回 `status` 0，`engine_state` 按预期迁移 |
| `gpudiag selftest` | 不发码 | 码表与布局自检通过 |
| `kmtprobe state` | `0xC04`、`0xC0A` | 出参预置哨兵 `0xFFFFFFFF`，`state` 必须被改写成 `USABLE`；拒绝路径的出参保持哨兵 |
| `kmtprobe heap` | `0xC0B`、`0xC0C`、`0xC80` | 建堆回 id 与两个 GPU 地址，销毁后 `DEVICE_INFO` 的内核 BO 字节回到基线 |
| D3D 用户态驱动（传统窗口帧） | `0xC41` | 内核有 `escape PRESENT_BLT_REG: context ... registered` 一行；同一进程的 `ddi: Present` 行 `context` 指针相同；程序退出后有 `released its present blt registration`；停设备有 `present blt reg counts: regs=1 ...` |

- `kmtprobe state` 的哨兵是必需的：`USABLE` 等于 0，出参预置 0 时驱动没写回也照样通过。
- `0xCC0` 要提升的管理员，非管理员时 `gpudiag` 直接给出提示。
- `0xCC0` 的复位会让设备上所有在用的组失效，板上要单独跑。
- mesa 侧的判据是设备创建成功：四类 `DEV_QUERY` 任一失败就放弃适配器（`pan_wddm_kmod.c`）。
- `0xC41` 的登记在驱动侧只记 48 字节副本，不访问 GPU，可以和其他项同一轮跑。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 0.0.1011.1238 | 通过：`0xC04`、`0xC0A` 从偏移 32 读结构后判可用；Vulkan 计算 3/3、图形 5/6 |
| 2026-10-11 | 0.0.1011.1415 | 通过：`0xC04` 的哨兵被改写成 `USABLE`；工具自测 110/110 |
