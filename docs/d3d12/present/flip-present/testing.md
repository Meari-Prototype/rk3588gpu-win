# 翻页呈现的测试

上级：[flip 呈现](README.md)。判定次序与出参见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 主机单测

两个单测都在套件 `d3d12` 与 `d3d12-pres` 里，x64 与 x86 档运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -DriverDir driver -Target "d3d12_present_test d3d12_present_rules_test"
<构建目录>\src\panfrost\d3d12\tests\d3d12_present_test.exe
```

拷贝程序的编译与排版另有 `pan_present_kit_test`（`src/panfrost/present_kit/pan_present_kit_test.c`，末行 `pan_present_kit_test: PASS (0 checks failed)`）：板上 gpu_id 与 CSIF 取值的排版与登记载荷；编译一步在不给分配时就放弃架构不是 v10 与 CSIF 保留寄存器不足两种；排版一步放弃分配放不下、没有分配与没有编译结果三种。

| 名称 | 文件 | 覆盖 |
|---|---|---|
| `D12-PRES-FLIP` | `src/panfrost/d3d12/tests/d3d12_present_test.c` | 经装表的入口：三个出参、可空出参、硬件队列、拒绝、同步间隔与撕裂、脏矩形、日志节奏；Blt 呈现的判定与中转资源 |
| `D12-PRES-FLIP (rules)` | `src/panfrost/d3d12/tests/d3d12_present_rules_test.c` | 呈现参数的纯函数 |

通过时 `d3d12_present_test` 的末行是 `d3d12_present_test: ok`。

### Blt 呈现的取值

输入取开发板原文（`d3d9probe -9on12 -clear` 的驱动日志）：`Flags=0x1`、`VidPnSourceID=0xFFFFFFFF`、源 `ResourceType=3`、所在堆 `Flags=0x26`、`SubResourceIndex=0`；源格式取 D3D9 后备缓冲常见的 `B8G8R8X8_UNORM`（88）与 `B8G8R8A8_UNORM`（87）。

- 判定（纯函数 `d3d12_present_check_route`）：可显示的源直接交出所在堆的分配；线性、AFBC、分块、放置于偏移 0x10000 的源（判定只看描述）经中转资源、交出时源分配为 0；多重采样（4）经中转并按解析；3 级 mip × 2 层的子资源 4 拆成 mip 1、层 1，子资源 6 越界拒绝；缓冲与无类型格式（90）拒绝；翻页 × 非可显示源照旧拒绝，原因不变。
- 中转格式表：87、88 → 87；91、93 → 91；28 → 28；29 → 29；24 → 24；90、27、23、10、0 → 拒绝。
- 中转资源计划：64×64 `B8G8R8A8_UNORM` 行距 256、大小 16384、私有标志 0、`MiscFlags` 0、线性修饰符、`BindFlags` 0x88，堆 `ByteSize` 65536、`Flags` 0x2、CPU 不可见；1920×1080 行距 7680；256×256 `R10G10B10A2_UNORM` 行距 1024；格式 88 与宽 16385 不建。
- 经入口：
  - 登记失败（注入 `E_FAIL`、`status 0xc00000bb`，源是可显示资源）：仍然交出源的分配，不记命令列表错误，列表仍在录制态，原因只写一次；第二帧再调后端、原因不重写。登记成功之后同一队列不再调后端。
  - 第一帧：先录一道全屏障（源 `ALL_COMMANDS` 与 `MEMORY_WRITE`，目的 `ALL_COMMANDS` 与 `MEMORY_READ|MEMORY_WRITE`），再录一次拷贝（源图像到中转图像），交出中转资源的分配、`AddedGpuWork=1`；同尺寸第二帧不重建，屏障照样在拷贝之前。
  - 两种尺寸（64×64 与 48×32）交替四帧：各建一次、之后都复用，不换下、不释放，建立行只写一次（48×32 那份）。
  - 取不到中转资源（注入图像建立 `E_OUTOFMEMORY`）：三个出参为零、不记命令列表错误、`no staging for source` 只写一次；表里已有的两份不变，下一帧换回已有尺寸时仍然复用。屏障录制失败（注入 `E_OUTOFMEMORY`）：出参为零、记一次命令列表错误 `E_OUTOFMEMORY`。
  - 换下的提交点：先交一张列表（队列的最后一个提交点为 P，P 不为 0），再把表填满 4 份，第 5 种尺寸换下最久没用的 48×32 那份，日志写 `released after point P+1`；已完成点为 P 时不释放（查一次完成点）；读完成点失败（`E_FAIL`）时留着、原因写一次；完成点查询回 `DXGI_ERROR_DEVICE_REMOVED` 时释放；再换下一份，已完成点到 P+1 之后的下一帧释放。
  - 多重采样的源写一次解析原因，屏障在解析之前；`MipLevels=0`（完整链）的 64×64 源，子资源 0 与 6（mip 6，1×1）都收下；可显示的源直接交出、`AddedGpuWork=0`；关闭列表时最后一道是关闭的全屏障，排在最后一次拷贝之后；无类型格式的源拒绝并写出 `Format=90`；翻页 × 非可显示源的原因行不变。
  - 拆队列等待超时（注入 `DXGI_ERROR_WAIT_TIMEOUT`）：中转资源一份也不释放，写 `they are not released`。

## 开发板判据

| 项 | 命令 | 判据 |
|---|---|---|
| D3D9On12 的窗口 Blt 呈现 | ARM64 会话 1，`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`：`d3d9probe.exe -9on12 -clear`、`-tri`、`-ff`、`-states`、`-const`、`-tex`、`-query` | 各项 `fail=0`；驱动日志没有 `is not a displayable resource`、没有 `device ... removed`；内核日志有 `ddi: Present #… (blt/fill gpu copy)`，没有 `blt/fill on a non-null context without a present blt registration` |
| 中转资源的表面记录 | 同上，与驱动日志的 `blt staging … created: format …, <宽>x<高>, pitch=…, hAllocation=0x…` 对照 | 内核日志里这一分配有 `surf alloc … created: <宽>x<高> dxgi fmt <格式> … (from RKG_SURF_PRIV, device priv 56 bytes)`，宽高、格式与驱动日志相同。这一行按进程内建分配的序号前 16 次记 `I` 级、之后记 `D` 级，取 `D` 级内核日志才看得到后面的分配 |
| 运行时与 dxgkrnl 接受不属于资源的分配作 Blt 源 | 同上 | 上板核实项：中转资源的分配没有运行时资源（`hResource` 为空的设备分配）；`Present` 返回成功、窗口出画面即接受。开发板实测：驱动自建堆（`hResource=0`）的内核建分配行不带 ` (resource)`，中转资源的分配同属这一类 |
| 登记失败与取不到中转资源时运行时的处理 | 只在出现 `the copy program is not registered` 或 `no staging for source` 时看 | 上板核实项：这两种情形本驱动不报命令列表错误，只丢这一帧；`Present` 回错但其后的绘制与呈现不回 `0x88760827`（设备没有被移除） |
| x64 | `d3d9probe.exe -9on12 -clear` | 同上 |
| D3D11On12 | `d3d12probe.exe -on12` 中要呈现的项 | 通过 |

## 验证记录

| 日期 | 驱动包 | 结果 |
|---|---|---|
| 2026-11-26 | 30.0.1126.430 | D3D9On12 的应用用例不通过（本模块呈现路径本身的判据见下一行）：ARM64 会话 1 的 `d3d9probe -9on12` 七组（`-clear`、`-tri`、`-ff`、`-states`、`-const`、`-tex`、`-query`）与 x64 的 `-clear` 每组一次引擎复位，内核日志有 `CollectDbgInfo reason 0x141` 与 `tdr: ResetEngine`。七组的末行依次为 `pass=7 fail=1`、`pass=7 fail=15`、`pass=7 fail=7`、`pass=8 fail=39`、`pass=9 fail=11`、`pass=10 fail=13`、`pass=10 fail=1`；`-clear` 中 `clear_present` 通过、`clear_red` 仍失败 |
| 2026-11-26 | 30.0.1126.430 | 呈现路径本身的判据：驱动日志没有 `is not a displayable resource` 与设备移除行；内核日志每组有 18～30 行 Blt 呈现，没有 `without a present blt registration` 行 |
