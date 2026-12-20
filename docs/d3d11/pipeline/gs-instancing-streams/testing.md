# 几何着色器实例化与多流的测试

本文件写声明判定与查询翻译的单元测试、执行侧的既有用例、探针判据与验证记录。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 单元测试

声明判定与查询翻译两组纯逻辑单测不依赖设备，运行方法同 mesa 单元测试套（`pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>`，结果看构建目录的 `meson-logs/testlog.txt`）；翻译与整链用例在着色器单测档 `d3d10umd_shader_sm5`，编法见[几何着色器 5.0 指令 › 测试](../../sm5/gs5/testing.md)：

| 测试 | 输入 | 判据 |
|---|---|---|
| `d3d10umd_gs_stream`（`GsStreamPolicy_test.cpp`，注册在 `src/panfrost/lib/kmod/meson.build`） | 流号 0～3 逐值与 4；`RasterizedStream` 0～3、`~0u` 与越界；两条流写同一个缓冲、同一条流多条声明；步长 0、4、1020、1024、2048 与 2052、4096、0xFFFFFFFC、非 4 倍数；缓冲槽号 4、7、0xFFFFFFFF（含空洞条目）；`NumStrides` 4 与 5；`RegisterIndex` 为 `0xffffffff` 的空洞条目；既越流号又越 `RasterizedStream` 的输入 | 合法组合放行；每条拒绝按判定表给出对应的拒绝原因与取值；空洞条目不占输出、不参与缓冲归属 |
| `d3d10umd_query`（`QueryPolicy_test.cpp`） | 固定段 0～8、按流统计段与溢出谓词段各取 0～3 与段内偏移 4、计数器区 `0x1000`、`0x7fffffff`、`0xffffffff` | 每个可翻译取值的类型与流号逐值核（流号恒小于 4）；统计段基址 + 4 翻成谓词段的流 0，谓词段基址 + 4 拒绝；其余取值拒绝。另核取结果时各类型结果结构的字节数（`QueryGetData` 据此核 `DataSize`）：事件、遮挡谓词与溢出谓词（含按流 0～3）为 4，遮挡与时间戳为 8，时间戳不连续与流输出统计（含按流 0～3）为 16，两种管线统计为 64，不认识的取值为 0 |
| `pan_fb_size`（`pan_fb_size_test.c`，注册在 `src/gallium/drivers/panfrost/meson.build`） | 开发板实测的批：`MESA_PRIM_POINTS`、1 个顶点、4 个流输出槽、无附件（前端在 10_x 上交 8192×8192）、视口 `translate` 与 `scale` 全 0、无剪刀（`so_stat_stream` 的输入），按批的建立、每次绘制的范围、rast 段、提交前片元作业四步走；同一个无附件帧缓冲配 64×64 视口与落在视口里的剪刀；别的前端交来的 0×0；11_x 的 16384×16384 无附件帧缓冲配 4000 附近的 8×8 视口；有附件的 1920×1080 与 1×1；视口全在帧缓冲左边界之外；剪刀 0 宽；视口坐标带小数；两次绘制跨出帧缓冲后取并再截 | 无附件、不设视口的批绘制范围为空 `[1, 1)`，rast 段收成 `[0, 1)` 后片元作业的范围非空（开发板上断言的那一步通过）；无附件、设了视口的批按视口与剪刀截，与有附件的批同一条规则；0×0 的尺寸取 1×1、帧边界是 0（不是 `0xffffffff`）；视口或剪刀与帧缓冲无交时范围为空；批累计的范围截到帧缓冲尺寸 |
| `d3d10umd_shader_sm5` 的几何着色器用例 | 翻译层实例数 0 与 33 回错、1～32 逐值落属性，流号 0～3 与 4，实例与多流的 fxc 语料整链过 panfrost v10 编译 | 用例明细与判据见[几何着色器 5.0 指令 › 测试](../../sm5/gs5/testing.md) |

只有流 0 时不变的核对在 `d3d10umd_shader_sm5` 的布局用例里：隐式流 0 与显式 `dcl_stream m0` 翻出的程序逐字段相同；dwm 的 59 个着色器重放 `bin_hash` 与基线逐条相同（开关不设时行为不变的判据）。顶点着色器软件变体的离线编译 `d3d10umd_shader_test --vs-sw` 结果与基线逐行相同。

## 探针

`fl11probe -pipe` 的 `gs_inst`、`gs_stream`、`so_stat_stream` 三项覆盖实例化、多流与按流查询（负载与判据见[曲面细分与几何的探针](../../validation/probe-tess-gs/README.md)）。运行方法与判据同[间接绘制 › 探针](../indirect-draw/testing.md#探针)：电脑上 `-warp -pipe` 判 `fail=0`；开发板 `RK_UMD_ALLOW=fl11probe.exe` 加 `RK_UMD_FL11=1`，判 `RESULT` 行 `fail=0` 且 `fl=11_0`（回归脚本 `tools\run-stage2-t4b.ps1` 的开关步骤，判据来源是板上 panfrost 路径）。

## 已知限制

- 非流号的流输出统计（`D3D10DDI_QUERY_STREAMOUTPUTSTATS`）按流 0 取数：gallium 没有跨流聚合的统计查询类型。API 对这一项的语义是四个流相加，多流场景下本驱动给的是流 0 的数；按流取值（`STREAM0..3`）不受影响。10.x 只有流 0，行为不变。
- 本机软屏路径（`-swdll`）上 `so_stat_stream` 的四个流输出缓冲写入路由不正确（流 0 缓冲混入流 1 的记录），是本机软屏路径的已知失败，明细见[探针 › 实测基线](../../validation/probe-tess-gs/README.md#实测基线)；判据以板上 panfrost 路径为准。

## 验证记录

| 日期 | 环境 | 结论 |
|---|---|---|
| 2026-11-03 | 电脑，mesa 单测 x64 档 | `d3d10umd_gs_stream`、`d3d10umd_query` 通过，全库 `Ok 97 / Fail 0 / Skipped 1`（93 项加本模块两项与另两模块各一项） |
| 2026-11-03 | 电脑，着色器单测档 | `d3d10umd_shader` 与 `d3d10umd_shader_sm5` 都 OK；59 个 dwm 着色器 `bin_hash` 与基线相同；`d3d10umd_shader_test --vs-sw` 0 失败，输出与基线逐行相同 |
| 2026-11-03 | 电脑，D3D 用户态驱动三架构构建 | arm64、x64、x86 三次退出码 0，改动与新建文件 0 警告 |
| 2026-11-03 | 电脑，`-warp -pipe` | `gs_inst`、`gs_stream`、`so_stat_stream` 全 PASS，`pass=10 fail=0` |
| 2026-11-03 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`） | `gs_inst`、`gs_stream` PASS；`so_stat_stream` FAIL（见"已知限制"） |
| 2026-11-04 | 电脑，mesa 单测 x64 档 | `pan_fb_size` 通过，panfrost 套件 `Ok 75 / Fail 0` |
| 2026-11-04 | 电脑，D3D 用户态驱动两架构构建 | arm64、x64 两次退出码 0，改动与新建文件 0 警告 |
| 2026-11-05 | 电脑，mesa 单测 x64 档 | `pan_fb_size` 通过（新用例按开发板输入驱动到片元作业的范围检查；同一用例按改动前截到 key 原值的写法运行，3 条失败，其中一条就是 `so_stat_stream` 的输入）；panfrost 套件 `Ok 75 / Fail 0` |
| 2026-11-05 | 电脑，D3D 用户态驱动 ARM64 构建 | 退出码 0；改动文件 0 新增警告（`pan_cmdstream.c` 的 `context_init` / `context_cleanup`、`pan_cmdstream.h` 的 `allow_rotating_primitives` 等警告与改动前的基线逐条相同，只有行号位移） |
| 2026-11-05 | 开发板，包 0.0.1105.158 | 不通过：ARM64 `fl11probe -pipe` 在只有流输出、没有渲染目标的绘制处断言 `batch->maxx > batch->minx`，进程终止；间接绘制三项通过。`-cs`、`-uav`、`-sm5` 与上一包相同 |
| 2026-11-09 | 开发板，包 30.0.1109.1106 | 通过：缺省 2.6 档下三个架构 `fl11probe -pipe` `pass=35 fail=0`，只有流输出、没有渲染目标的绘制不再断言；内核 E 0、页错误 0、超时恢复 0 |
