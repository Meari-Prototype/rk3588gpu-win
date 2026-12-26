---
id: D11-VAL-REG
title: 回归脚本与判据
paths:
  - tools/run-stage2-t4b.ps1
  - tools/board/d11-opt-regress.ps1
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/FlLimitCheck.h
---
# 回归脚本与判据

在回归脚本里为各功能模块加步骤，判据取探针的比对结果。

## 职责

- 负责：每个功能模块在回归脚本里加一步，含工具自测。
- 依赖：`D11-VAL-PFW`（探针公共框架与 WARP 比对）。回归步骤调用 fl11probe，判据取它的比对结果。

## 回归步骤

回归脚本 `tools/run-stage2-t4b.ps1` 在 D3D11.1 接口那一步之后加一步 `T4b-2p`。它只在 Display 类变体上执行；包里没有 `fl11probe.exe` 时整步记 INFO 跳过，不判失败。ARM64 版在包根；x64 与 x86 版在 `probe-x64\` 与 `probe-x86\`，供上板手工各运行一次。

功能等级的缺省是 11_1（`T4b-2m` 的缺省套与拒绝名单判定也按它，见下）。`T4b-2p` 分四轮，每轮只给探针进程设环境变量；平铺组的 `-tile` 不在这条回归里，由[中模块的完整回归](#中模块的完整回归)运行；放行按缺省策略：未列在 `rk_umd_deny.txt`（或环境变量 `RK_UMD_DENY`）的进程都放行，探针不需要额外的放行开关。

1. 缺省（`RK_UMD_FL11` 与 `RK_UMD_FL111` 都不设）：先运行 `fl11probe` 缺省套（请求 11_0），判末行 `RESULT` 的 `fail=0` 与 `fl=11_0`，用户态日志有"运行时认下"的等级行 `CreateDevice: device pipeline level …`（不低于 11_0；实际写的是运行时建的 DDI 设备档，见下）；再运行 `fl11probe -rep -fmt -f111 -fl 11_1`，判 `fail=0` 与 `fl=11_1`，等级行不低于 `11_1`。这两轮的等级行（`CreateDevice: device pipeline level …`）来源须是 `default`。SKIP 只许两个 16 位格式项 `fmt_16bpp_rt5551`、`fmt_16bpp_rt4444`：探针只在参照侧缺支持位时记 SKIP，WARP 报这两个格式的全位（`ref=0x02e6f3f3`，含渲染目标、可混合与多重采样渲染目标），电脑实测两项都 PASS。其余项 SKIP 判失败：没有验证到的项不能算通过。同一轮再运行 `fl11probe -tess`：六项已知失败（`tess_domain_so`、`tess_cull`、`tess_raster`、`tess_primid`、`tess_inst`、`tess_indirect`，另行处理）不算退步，六项全部通过也判通过，表外的失败项判失败并写出项名；`skip` 仍须为 0——细分组整组或其中几项记成 SKIP 时 `fail` 也是 0，说明两个阶段没有建成或没有运行过，不能算通过。
2. 退到 10_1（`RK_UMD_FL11=0`）：运行 `fl11probe` 缺省套。10_1 驱动上请求 11_0 无法创建设备（设备项 FAIL，不作判据）；判档位行（`GetCaps: fl level: highest …`）的最高档 `10_1`、来源 `env RK_UMD_FL11=0`。
3. 退到 11_0（`RK_UMD_FL111=0`）：运行 `fl11probe` 缺省套，设备建成；判 `RESULT` 的 `fail=0`、`fl=11_0` 与日志的等级行不低于 `11_0`，档位行最高档 `11_0`、来源 `env RK_UMD_FL111=0`。
4. 测试开关（`RK_UMD_FL11=1`）：运行 `fl11probe -cs`、`-uav` 与 `-pipe`，判末行 `RESULT` 的 `fail=0`、`fl=11_0` 与日志的等级行不低于 `11_0`；再运行 `-rep -fmt -f111 -fl 11_1`，判 `fail=0`、`fl=11_1` 与等级行不低于 `11_1`；SKIP 白名单同第 1 条；再运行 `-opt -fl 11_1`，判 `fail=0`、`fl=11_1` 与等级行不低于 `11_1`，SKIP 只许 `opt_vprt_ds`（曲面细分没有建成时该项记 SKIP），其余项 SKIP 判失败，平铺组的 `-tile` 不在这一步，由下面的中模块完整回归运行；再运行 `-tess`，判据同第 1 条（六项已知失败不算退步，表外失败项判失败并写出项名）。

`T4b-2m` 的缺省套判 `RESULT` 的 `fail=0` 与缺省档（`fl=11_1`；板上有 `C:\rock5t\rk_umd_fl11_off.txt` 时是 `fl=10_1`，有 `C:\rock5t\rk_umd_fl111_off.txt` 时是 `fl=11_0`，两个都在时 fl11 那个先起作用）；`T4b-2n` 的缺省放行一判据用同一个期望档。

开关只认进程环境变量，dwm 与其它进程照旧拿缺省档。判定是四个纯函数：`Get-Fl11LevelRowFacts`（取日志里的档位行与等级行、行内的等级名与来源串）、`Get-Fl11LevelSourceVerdict`（判指定行（`GetCaps` 或 `CreateDevice`）的等级与来源；等级给空串时只判来源；缺行或缺日志时判失败并写出原因）、`Get-Fl11ProbeVerdict`（收期望等级、允许 SKIP 的项名与探针自己的日志行；给了日志行时另要"运行时认下"的等级行，且不低于期望等级）与 `Get-Fl11TessVerdict`（`-tess` 那一轮，判 `skip=0`，失败项只许六项已知失败，表外失败项判失败并写出项名）。

## 中模块的完整回归

`tools/board/d11-opt-regress.ps1` 在开发板上一次运行完本中模块的完整回归，全部离屏，几分钟内结束。脚本放在包根（或 `<GpuRoot>\tools\`）运行；每一步 PASS/FAIL 写日志，退出码是失败步数。判据：

1. `fl11probe -opt -tile -fl 11_1`，ARM64、x64、x86 各一次：判 `RESULT` 的 `fail=0` 与 `fl=11_1`；SKIP 只许 `opt_vprt_ds`（曲面细分没有建成时该项记 SKIP），其余项 SKIP 判失败。
2. `fl11probe -rep -fmt -f111 -fl 11_1`，ARM64、x64、x86 各一次：判 `fail=0 skip=0`。
3. `fl11probe -cs -uav -sm5 -pipe`，ARM64 一次：判 `fail=0`；曲面细分已通过时给脚本加 `-WithTess`，这一步同时带 `-tess`。
4. `d3d11probe` 缺省套与 `-d3d111`，ARM64 一次，探针进程清掉 `RK_UMD_FL11` 与 `RK_UMD_FL111`：判 `fail=0`，`fl` 等于当前缺省档。不给 `-ExpectFl` 时脚本按 `C:\rock5t` 下的两份关闭文件取：`rk_umd_fl11_off.txt` 在时 `10_1`，`rk_umd_fl111_off.txt` 在时 `11_0`，都不在时 `11_1`（同 `T4b-2m`）。
5. `kmtsmoke-arm64.exe -UpdateVa`：六项 `TEST updva_*` 全部 `PASS`，末行 `RESULT PASS mode=updateva fails=0`。
6. dwm 的用户态驱动日志有 `Interface=0x000b0027` 与类型 136 的应答行（`GetCaps: D3D11.1 caps type=136 … w0=0x1`）；内核日志没有新的 `E` 行种类。类型 136 与类型 129 的计算位用同一个"11_0 报不报"的判定，缺省最高档 11_1 时 dwm 不设测试开关也报 Tier 1；板上放了 `rk_umd_fl11_off.txt` 时 dwm 只到 10_1、不报 Tier 1，这一步判失败。

## 档位行与等级行的来源

缺省改档后，`GetCaps` 在查询类型 130 时写档位行（报的最高档与起作用的那一处；首次与档位、来源变化时必写，之后按采样口径），`CreateDevice` 每次写等级行（运行时从 `Flags` 选中的档、数值、`Flags` 与来源）。行样：

```
GetCaps: fl level: highest 11_1 (3) (source default, precheck 11_1, test switch off)
CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)
```

来源串取自 `UmdPolicy.h` 的 `FlLevelCapSourceName`：`default`（没有关闭开关）、`env RK_UMD_FL11=0`、`env RK_UMD_FL111=0`、固定路径的两份关闭文件（`file C:\rock5t\rk_umd_fl11_off.txt`、`file C:\rock5t\rk_umd_fl111_off.txt`）与 DLL 同目录的两份（`file rk_umd_fl11_off.txt next to the dll`、`file rk_umd_fl111_off.txt next to the dll`）。功能等级测试开关打开时写 `env RK_UMD_FL11=1 (test switch)`。

档位行按"预核结论、关闭开关与测试开关"取最高档（`FlLimitCheck.h` 的 `HighestReportedFor`），行内的 `precheck` 是预核结论。等级行写运行时建 DDI 设备时给的档（`Flags` 的等级位）：运行时按 `GetCaps` 报的最高档建设备，与探针请求的应用可见等级不一定相同。电脑实测：测试开关开着（最高档 11_1）时，探针请求 11_0 的那几轮等级行仍是 `11_1`，`RESULT` 的 `fl=11_0`；`rep_levels` 依次建 11_1、11_0、10_1、10_0 四个设备，日志里每次 `CreateDevice` 都是 `11_1`。因此回归只要求等级行不低于探针的期望等级，档位与来源另判。`GetCaps` 的档位行按每进程前 3 次全打、之后采样的口径写（档位或来源变了的那一次必写，行尾带 ` [changed]`）；`CreateDevice` 的等级行每次 `CreateDevice` 都写。

"运行时认下"的等级行是 `CreateDevice: device pipeline level <档> (…, source …)`：运行时按 `Flags` 选中这一档并叫了 `CreateDevice`，回归用它确认设备确实建成，而不只看探针自己的 `RESULT`。旧的 `d3d11: runtime accepted the D3D11.1 DDI device (FL 10_1)` 一行仍按 10.1 设备写，不用于判档。

## 打包

`tools/build.ps1` 把三架构的 `fl11probe.exe` 打进包：ARM64 版放包根 `fl11probe.exe`，x64 版放 `probe-x64\fl11probe.exe`，x86 版放 `probe-x86\fl11probe.exe`。三份都核对 PE 机器类型（AA64 / 8664 / 14C）。某一份不在 `mesa\tests\out\<arch>\` 时记进 missing，不停生成驱动包；`build-info.txt` 写明哪几份进了包。

## 离线校验要点

回归脚本的判定纯函数与 `-DryRun` 计划离线覆盖四件事：

1. `-DryRun` 的计划列出 `T4b-2p` 的四轮与每轮的判据；给 `-Fl11probe <路径>` 时写出缺省轮（缺省套 `fl=11_0` 与认下、11_1 全组的 `fail=0, fl=11_1` 与白名单、等级行来源 `default`、`-tess`）、两个关闭开关轮（最高档 `10_1` / `11_0` 与各自的来源串）与测试开关轮（`RK_UMD_FL11=1`、`-cs, -uav and -pipe`、可选能力一轮的 `-opt -fl 11_1` 与允许的 `opt_vprt_ds`）的判据；静态核对 `-opt` 与 `-fl 11_1` 分开传参、`-opt` 那一步的判据文本。
2. 从 `run-stage2-t4b.ps1` 取 `Get-Fl11LevelRowFacts`、`Get-Fl11LevelSourceVerdict`、`Get-Fl11ProbeVerdict`、`Get-Fl11TessVerdict` 四个真函数定义（按 AST 抽，缺一个就记失败），输入固定的日志样例（档位行、等级行、`runtime accepted` 行）与各轮 `RESULT` 行。
3. 边界输入：缺档位行、缺等级行、缺日志（判失败并写原因）；等级或来源不符；只判来源（等级给空串）；`fail=1`、`fl=10_1`、缺 `RESULT` 行；期望 11_1 却回 11_0；缺"运行时认下"的等级行或该行低于期望等级（高于期望等级通过，电脑实测就是这样）；SKIP 项不在允许名单里（判失败，含第二段起不再允许的 `uavs_hs_ds`）；缺省调用不许 SKIP；`-tess` 那一路另加 `skip>0` 的两种形态（整组 SKIP、部分 SKIP，两者 `fail=0` 也判失败）、六项已知失败（判通过）、六项全部通过（判通过）、表外失败项（判失败并写出项名）与读最后一条 `RESULT`；`-opt` 一轮允许 `opt_vprt_ds`、其余 SKIP 判失败，给了日志行时缺"运行时认下"的等级行判失败。
4. 脚本 `tools\board\d11-opt-regress.ps1` 的 `-DryRun`：在电脑上只打印六步计划与判据、退出码 0，不连开发板、不运行探针；语法错误在这一步以非 0 退出码暴露。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
