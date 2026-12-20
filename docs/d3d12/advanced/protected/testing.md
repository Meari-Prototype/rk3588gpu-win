# 受保护内容的测试

本文件写受保护内容在电脑上的单测与开发板上的检查。行为见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0、0 警告；`d3d12` 套件全部通过；下表列出的程序各自末行 `PASS (0 checks failed)` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告 |
| 探针 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` | `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64` |

## 单测的用例

| 程序 | 覆盖的内容 |
|---|---|
| `d3d12_caps_test` | 1057 回答 `Support=0`；1072 回答 `Count=0`；1073 容量内一个也不写；节点号不是 0 时返回错误；回答只写一次 |
| `d3d12_cmd_list_test` | 不在录制态调用时写原因、不置列表错误；空句柄连调两次不写日志、不改状态、不上报；非空句柄写原因（列表与句柄值）、错误回调报一次 `E_NOTIMPL`；出错态再调不写行；之后仍可关闭列表 |
| `d3d12_resource_test` | 建资源带非空会话回 `E_INVALIDARG`，写出会话句柄与原因，一个分配也不建，后端的内存调用数为 0 |

## 真实输入

- 建资源一项的会话句柄取 `(void *)0x12345678`，资源描述取开发板实测的缓冲描述。
- 能力一项的节点号取 0、1 与 `0xFFFFFFFF`；`DataSize` 取各结构的头文件大小。
- 命令列表一项依次输入 `NULL`、非空句柄与出错态之后的同一个非空句柄。

## 开发板上的检查

探针的 `-adv` 组在开发板上运行一次，只用离屏资源与裸命令列表。判据：

1. `adv_caps` 行：`SamplerFeedbackTier=90`、`TiledResourcesTier` 不超过 2、`SRVOnlyTiledResourceTier3=0`、`DepthBoundsTestSupported=1`、受保护会话的两项为 0。
2. `adv_prot_create`：`ID3D12Device4::CreateProtectedResourceSession` 返回失败、`created=0`。运行时的旧版会话建立在驱动回答 0 时就失败。
3. `adv_prot_set_null`：`SetProtectedResourceSession(NULL)` 之后录两次 256 字节的缓冲拷贝，关闭、提交、等待与读回都成功，`diff=0`、`removed=0`。
4. 驱动日志里没有 `pfnSetProtectedResourceSession` 的桩行。
5. 末行 `RESULT pass=5 fail=0 exit=0`。

子测试与输出行的格式见[探针：图形](../../testing/probe-graphics/README.md)的"`-adv` 的步骤"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 电脑上单测通过；探针在 WARP 上 `RESULT pass=5 fail=0 exit=0`，`adv_caps` 报 `TiledResourcesTier=3`、`SamplerFeedbackTier=100`（WARP 的层级），`adv_prot_create` 报 `create_hr=0x80070057 created=0`，`adv_prot_set_null` 报 `diff=0 removed=0x00000000`；开发板尚未上板 |
| 2026-11-29 | 30.0.1129.20 | 开发板两个架构：`adv_prot_caps` 报 `Support=0`；`adv_prot_create` 报 `qi_hr=0x00000000 NodeMask=0 Flags=NONE create_hr=0x80070057 created=0`，子测试通过。UMD 日志里没有 `pfnCreateProtectedResourceSession` 的调用行：驱动回答不支持（`D3D12_PROTECTED_RESOURCE_SESSION_SUPPORT_FLAG_NONE`）之后，运行时自己返回 `E_INVALIDARG`，驱动不参与，与 WARP 相同。规范没有规定不支持时的返回码 [参考: ext-src/DirectX-Specs/d3d/ProtectedResources.md:154-180] |
