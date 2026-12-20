# SM 6.0 能力的测试

上级：[SM 6.0 能力](README.md)。设计见 [design.md](design.md)。

## 单测覆盖什么

### 1004 的六个版本

`D12-LOAD-CAPS`（`d3d12_caps_test`，x64 主机）对 1004 的六版结构（20、36、40、44、60、64 字节）各输入一次，逐字段核对：

| 输入 | 核对 |
|---|---|
| 六版各一次，`pInfo=NULL`，`pData` 预填 `0xAA` | 最低精度是 16 位、类型化 UAV 的附加格式为真、模板参考值、双精度与 `ROVs` 为假；36 字节及以后 `WaveOps` 为真、波宽下限与上限 16、总通道数 64；40 字节及以后 `Int64Ops` 为真，其余追加字段全 0；超出 `DataSize` 的字节不动 |
| 同一名字段在六版里取同一值 | 前 20 字节六版逐字节相同；36 字节及以后的五版前 36 字节逐字节相同 |
| 开发板实测的查询：`Type=1004`、`DataSize=64`、`pInfo=NULL`，详细开关打开 | 建成行与详细行的摘要原文（见 [reference.md](reference.md)）；`WaveOps` 与 `Int64Ops` 为真，其余追加字段为假或 0 |
| 大小 8（不是任何一版） | 回 `E_INVALIDARG`，`pData` 不被写，行内写出可收的六个大小 |

### 两项能力的编译路径

`D12-DXIL-HOOK`（`d3d12_shader_compile_test`，x64 主机）在假 kmod 设备上建内部逻辑设备，把语料译成 SPIR-V 再编成 Mali 二进制。两份带能力的语料各配一个覆盖它的根签名（根 UAV `u0`）：

| 语料 | 内容 | 核对 |
|---|---|---|
| `cs_wave` | `WaveActiveSum`、`WavePrefixSum`、`WaveReadLaneAt`、`QuadReadAcrossX`，工作组 8×8×1 | 编出非空二进制，5,248 字节；工作组 8×8×1；共享内存 0 |
| `cs_int64` | `uint64_t` 的加、乘与移位，工作组 1×1×1 | 编出非空二进制，512 字节；工作组 1×1×1；共享内存 0 |

两份的结果都写原始 UAV `u0`：没有写入目标的资源会被编译器删掉，波操作与 64 位整数就留不进二进制。

## 运行

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

两个用例随 `d3d12` 套件一起运行，通过时末行分别是：

```
d3d12_caps_test: PASS (0 checks failed)
d3d12_shader_compile_test: PASS (0 checks failed)
```

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | —（未上板） | 1004 的 `WaveOps` 与 `Int64Ops` 改报真，`Int64Ops` 只在 `_0015` 及以后的结构里写；翻译入口加 `SUBGROUP_PROPERTIES`，上下限都是 16。`D12-LOAD-CAPS` 六版各输入一次，`WaveOps` 为真、`Int64Ops` 在 40 字节及以后为真；`cs_wave` 编出 5,248 字节、工作组 8×8×1，`cs_int64` 编出 512 字节、工作组 1×1×1。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,359,744 字节（此前 19,359,232，增大 512），仍只导出 `OpenAdapter12`。不带 `-D3d12` 的 ARM64 档构建退出码 0，`vulkan_panfrost.dll` 17,472,512 字节，三个 `vk_icd*` 导出与基线相同。改动的编译单元按原命令加 `/WX` 另编：ARM64 两个（`d3d12_caps.c`、`d3d12_shader_dxil.c`）、x64 三个单测单元，退出码 0、`warning:` 0 行。子项目检查末行 `subprojects ok`。 |
| 2026-11-29 | 30.0.1129.801 | 整合探针通过（两个架构）：`-sm6` `RESULT pass=62 fail=0 exit=0`，`-pso` 两次 16/0，`-gfx` 两次 12/0，`-gts` 60/0，`-gsh` 26/0，`-cache` 22/0；驱动日志 `0x887A0020` 0 行。本模块没有单独的开发板项 |

## 未覆盖的分支

翻译库不支持 `SUBGROUP_PROPERTIES` 的分支没有注入手段：本机翻译库对该选项回真（`D12-DXIL-DXSPV` 的单测逐个核对七个选项），失败行只在换翻译库或换版本时出现。子组上下文里改波宽的分支同理，只在开发板或别的 GPU 上走到。
