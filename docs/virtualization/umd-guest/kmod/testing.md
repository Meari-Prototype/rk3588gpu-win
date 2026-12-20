# kmod Windows 后端的测试

本文件写本模块的主机单元测试、上板步骤、判据与验证记录。适配器判定与枚举的设计见 [design.md](design.md)，日志行原文也在那里。

## 单元测试

两个组，都只在 x64 主机上运行：`src/panfrost/lib/kmod/meson.build` 只在 `x86_64` 主机上注册这两项测试。

| 组 | 覆盖 |
|---|---|
| `pan_wddm_priv_msg` | 七个结构的长度与一条消息最多装几个；128 KB 上限的边界；假回调表建一次分配，核对分配数与私有数据长度、`Label` 与 `ExclusiveVmSeq` 为 0。明细见 [design.md](design.md) 的"`pan_wddm_priv_msg`" |
| `pan_wddm_kmod_adapter` | 59 条检查：间接显示设备、板上 GPU、类型查询失败、私有查询失败、类型值清零；来宾的渲染侧与显示侧、宿主 Mali 与 Basic Render、枚举个数修正、清零项、按 LUID 打不开；找显示适配器的条件；用假传输核对整段扫描的选中项、返回码与句柄关闭次数。前 10 条是原有用例，语义不变 |

1. 在仓库根目录编译并运行 x64 单元测试。

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码根> -BuildDir <构建目录>
   ```

   结果：`Fail: 0`，`pan_wddm_priv_msg` 与 `pan_wddm_kmod_adapter` 两项都是 `OK`。明细在 `<构建目录>\meson-logs\testlog.txt`（`mesa/build.ps1` 的 meson test 一步）。

> 注意：不给 `-Src` 与 `-BuildDir` 时，脚本编 `mesa\src\mesa-26.0.8`。在别的源码树里改过 `pan_wddm_*` 时，`-Src` 要给改了代码的那份源码树。

单测的输入取自开发板实测的原值：宿主 Mali `type=0x10B render=1 display=1`、Basic Render `type=0x105 soft=1`、来宾两条适配器的 LUID `0x1E677` 与 `0x1E81E` 及其 render/display 位、清零项的 `hAdapter=0` 与 LUID `00000000:00000000`。

## 上板步骤

生成驱动包、装包、开来宾与收尾的共用步骤见[中模块的汇总页](../testing.md)。本模块没有自己的开关注解，判据靠宿主与来宾的 kmod 日志。

1. 装包并重启后，运行宿主回归。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1 -Session1 -GlExpect pass
   ```

   结果：末行 `RESULT: PASS`，0 失败。这一步同时验宿主上的建分配与提交路径。
2. 收宿主回归里 kmod 的适配器日志。

   结果：有 `adapter enumeration: 2 adapter(s)`；Mali 一行是 `ours, given to Vulkan`，Basic Render 一行是 `not ours, not given to Vulkan`；汇总 `1 of 2 adapter(s) given to Vulkan/OpenGL/OpenCL: 00000000:0000B214`。没有 `hAdapter=0x0`、没有 `D3DKMTOpenAdapterFromLuid failed for adapter`。宿主 `vkmini` 仍是 `RESULT devices=1 mali=1 exit=0`。
3. 来宾运行 Vulkan 与 OpenCL 的程序。

   步骤见 [D3D 用户态驱动的测试](../d3d/testing.md)第 3 步与 [Vulkan 与 OpenGL 注册的测试](../icd/testing.md)第 2、4 步。ARM64 的 `vkmini`、`vkcompute`、`clprobe` 各一次。
4. 收这几步运行期间来宾与宿主的 kmod 日志。

   结果：来宾有 `adapter enumeration: 3 adapter(s)`；显示侧一行是 `display-only, not given to Vulkan`，渲染侧一行是 `ours, given to Vulkan`；汇总 `1 of 3 adapter(s) given to Vulkan/OpenGL/OpenCL: 00000000:0001E81E`。程序各报一个本 GPU 的设备。没有 `hAdapter=0x0`。

## 判据

| 项 | 通过 | 不通过 |
|---|---|---|
| 宿主设备数 | `vkmini` 是 `devices=1 mali=1`；kmod 汇总 `1 of 2` | 出现 `devices=2`，或汇总给了两条 LUID |
| 来宾设备数 | `vkmini`、`vkcompute` 是 `devices=1 mali=1`，`clprobe` 只列一个本 GPU 设备；kmod 汇总 `1 of 3` | 出现两个 `Mali-G610 MC4` 设备，或汇总给了两条 LUID |
| 显示侧 | 来宾日志有 `MESA: info: pan_wddm_kmod: adapter not given to Vulkan, it is the display side of our driver` 一行（信息级，只写第一次） | 没有这一行而设备数是 2：判定没有生效，或类型值不是预期的位 |
| 空句柄 | 没有 `hAdapter=0x0`，也没有 `nt=0xC000000D` 的 `KMTQAITYPE_ADAPTERTYPE failed` 行 | 出现这一行：枚举个数仍取了 sizing 的值，或清零项进了循环 |
| 按 LUID 打开 | 没有 `D3DKMTOpenAdapterFromLuid failed for adapter` 行 | 出现这一行：行里有适配器序号、LUID 与返回码，按不是本驱动跳过了；查该 LUID 为何打不开 |
| 间接显示 | 有内置虚拟显示器时，日志有 `MESA: info: pan_wddm_kmod: adapter rejected, it is an indirect display device` 一行（信息级），它不产生设备 | 间接显示设备被交给 PanVK，或日志把它的私有应答当成 `'QKGR'` 认了 |
| 私有数据 | 来宾的日志里没有 `over the 128 KB message limit` 一行；内核日志没有 `alloc: create ... rejected` 与 `escape: ... refused` | 出现其中一行：明细见 [design.md](design.md) 的"超过上限时"与判据来源 |
| 宿主回归 | 末行 `RESULT: PASS`，0 失败 | 任一项失败，先按那一项自己的日志查 |

本后端的所有调用都只带一份结构，最坏 336 B，正常运行不会走到上限那一行，换算见 [design.md](design.md) 的"本后端的最坏情况"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-31 | 0.0.1031.1214 | 来宾有 `adapter enumeration: 3 adapter(s)`。三条的判定是 `adapter[0] type=0x10A render=0 display=1` 为 `display-only, not given to Vulkan`；`adapter[1] type=0x181 render=1 display=0` 为 `ours, given to Vulkan`；`adapter[2] type=0x105 render=1 display=0 soft=1` 为 `not ours`。`vkcompute` 的 ARM64 与 x64 都通过，各一个设备。`vkmini` 的 ARM64 与 x64 都在建实例处停止响应，与本模块无关，见 [Vulkan 与 OpenGL 注册的测试](../icd/testing.md) |
