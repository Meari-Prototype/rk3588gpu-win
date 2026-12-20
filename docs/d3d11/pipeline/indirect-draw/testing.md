# 间接绘制的测试

本文件写判定与换算的单元测试、探针判据与验证记录。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 单元测试

判定在纯逻辑头 `IndirectDrawPolicy.h`，单测是 `IndirectDrawPolicy_test.cpp`（测名 `d3d10umd_indir_draw`，注册在 `src/panfrost/lib/kmod/meson.build`），不依赖设备：

| 用例组 | 输入 | 判据 |
|---|---|---|
| 偏移对齐 | 0、4、2、非 4 倍数的大值 | 4 的倍数放行；2 与其余非 4 倍数按对齐拒绝 |
| 范围 | 缓冲 16 / 20 / 15 / 19 字节、偏移差 1 字节放不下、偏移接近 `0xFFFFFFFF` | 放得下整个参数结构放行；差 1 字节按范围拒绝；偏移加法回绕的输入不误判 |
| 判定次序 | 既不对齐又越界的偏移 | 按对齐拒绝（先对齐后范围） |
| 参数结构字数 | 两种入口；按 SDK 头原样写出的两个参数结构 | 非索引 4 字、索引 5 字，与两个结构的字节数 16、20 一致 |
| 全零索引缓冲的大小 | 索引个数 0、1、3、`0x02000000`、`0x02000001`、`0x40000001`、`0x3FFFFFFF`、`0xFFFFFFFF` | 0 判空；`0x02000000`（恰好 128 MiB）放行，多 1 个超限；32 位乘法会回绕的 `0x40000001` 与约 4 GiB 的 `0x3FFFFFFF`、最大值 `0xFFFFFFFF` 都判超限，字节数按 64 位算对 |
| 索引缓冲来源 | 没绑缓冲（含残留偏移）；48 字节缓冲配偏移 0、2、4、12、47、48、64、`0xFFFFFFFF` | 没绑缓冲与偏移不小于 48 用全零缓冲；偏移 0 原样交；其余拷贝 `48 - 偏移` 字节 |
| 开发板实测的输入 | `fl11probe -pipe` 在开发板上建的缓冲与绑定：`ind_draw` 参数缓冲 16 字节、`ind_draw_idx` 参数缓冲 20 字节与 48 字节索引缓冲、IA 字节偏移 0（写法见 `fl11probe.c` 的 `work_pipe_ind_draw` / `work_pipe_ind_draw_idx`）；顶点着色器带 UAV 一组的 36 字节参数缓冲 | 参数缓冲放得下；`ind_draw_idx` 的索引缓冲原样交 |

运行方法与全套 mesa 单元测试相同：`pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>`，随后 `meson test`；结果看构建目录的 `meson-logs/testlog.txt`，判 `Ok` 数不减、`Fail 0`。该套件也单独提供测试程序 `d3d10umd_indir_draw_test.exe`，可以不经过 `meson test` 直接运行。

## 探针

`fl11probe -pipe` 的 `ind_draw`、`ind_draw_idx`、`ind_gs`、`ind_so` 四项子测试覆盖本模块：预填与计算着色器写参数两种参数来源、索引的非零起始与负基础顶点、绑几何着色器与仅流输出时驱动按 GPU 上的参数接着画。探针还没有 IA 字节偏移非 0 的带索引间接绘制一项。子测试内容与容差见[曲面细分与几何的探针](../../validation/probe-tess-gs/README.md)。

- 电脑上与 WARP 比对：`mesa\tests\out\x64\fl11probe.exe -warp -pipe`，判 `RESULT … fail=0`。
- 本项目设备在电脑上经软件屏整链：`fl11probe.exe -swdll <x64 用户态驱动 DLL> -pipe`，进程设 `RK_UMD_FL11=1`。
- 开发板：给探针进程设 `RK_UMD_ALLOW=fl11probe.exe` 与 `RK_UMD_FL11=1`，`fl11probe -pipe` 判末行 `RESULT` 行 `fail=0` 且 `fl=11_0`。这一步已进回归脚本 `tools\run-stage2-t4b.ps1` 的功能等级开关步骤（开关开的一轮 `-cs`、`-uav`、`-pipe` 各一次），开发板的判据来源是板上 panfrost 路径。

## 已知限制

- 本机软屏路径（`-swdll`）上 `ind_draw` 第二遍（计算着色器写参数）与 `ind_gs`（绑透传几何着色器）两项不按语义落地，是本机软屏路径的已知失败，明细见[探针 › 实测基线](../../validation/probe-tess-gs/README.md#实测基线)；这两项的判据以板上 panfrost 路径为准。`ind_draw` 第二遍与顶点着色器带 UAV 的间接绘制是同一条存储：有类型缓冲 UAV 的存储指令格式是 `PIPE_FORMAT_NONE`，softpipe 改用缓冲资源的 `R8_UINT`，每个元素 1 个字节。计算着色器写下的 30、2、0、0、12、1、0、0、0 被 `util_draw_indirect` 按 32 位小端读成 542、268、0、0。非索引绘制的顶点着色器调用次数是 144720（540×268）。读参数之前计算派发已经执行完，再 `flush` 一次不改变这些字节。预填的 32 位字与这种按字节落下的存储在读的这一侧分不出来。要读成 32 位字，得改 `sp_image.c` 的 `sp_tgsi_store`：指令格式为 `NONE` 时用图像视图的格式（`R32_UINT`）。
- 带邻接顶点、没有几何着色器的间接绘制：panfrost 的硬件图元不支持邻接拓扑，驱动在 `draw_vbo` 开头把这类绘制退到 `util_draw_indirect`，读出参数后按直接绘制换成非邻接拓扑（[邻接拓扑](../../../d3d-umd/gs-so/adjacency/README.md)）；这一路要等写参数的 GPU 工作完成。

## 验证记录

| 日期 | 环境 | 结论 |
|---|---|---|
| 2026-11-03 | 电脑，mesa 单测 x64 档 | `d3d10umd_indir_draw` 通过，全库 `Ok 97 / Fail 0 / Skipped 1`（93 项加本模块一项与另两模块三项） |
| 2026-11-03 | 电脑，D3D 用户态驱动三架构构建 | arm64、x64、x86 三次退出码 0，改动与新建文件 0 警告 |
| 2026-11-03 | 电脑，`-warp -pipe` | 八项全 PASS，`pass=10 fail=0`，`ind_draw`、`ind_draw_idx`、`ind_gs`、`ind_so` 与 WARP 一致 |
| 2026-11-03 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`） | `ind_draw_idx`、`ind_so` PASS；`ind_draw` 第二遍与 `ind_gs` 不落地（见"已知限制"） |
| 2026-11-05 | 电脑，mesa 单测 x64 档 | `d3d10umd_indir_draw` 通过，新增的分流组与补丁拓扑真实参数组各过一遍；全库 `Ok 105 / Fail 0 / Skipped 1` |
| 2026-11-05 | 电脑，D3D 用户态驱动三架构构建（arm64、x64、x86） | 三次退出码 0，`FAILED 行：共 0`，改动文件 0 警告 |
