# dxil-spirv 接入的接口与来源

上级：[dxil-spirv 接入](README.md)。构建关系见 [design.md](design.md)，单测见 [testing.md](testing.md)。

## 三份来源

| 目录 | 来源 | 提交 |
|---|---|---|
| `subprojects/dxil-spirv` | `ext-src\dxil-spirv` | 见下方 `SOURCE.txt` |
| `subprojects/dxbc-spirv` | `ext-src\dxbc-spirv` | 见下方 `SOURCE.txt` |
| `subprojects/dxil-spirv/third_party/spirv-headers` | `C:\VulkanSDK\1.4.363.0\Include\spirv\unified1` | 无 git 提交；以 `SPV_VERSION`、`SPV_REVISION` 与 `spirv.hpp` 的 sha256 标识 |

`.wrap` 的 `revision` 与对应 `SOURCE.txt` 的 `commit` 相同。SPIR-V 头没有 `.wrap`，标识写在它的 `SOURCE.txt`。

`subprojects/dxil-spirv/SOURCE.txt`：

```
source: ext-src\dxil-spirv
commit: bb7e3607b8689d49faef6ee00277bf6184ad001f
copied: 2026-11-09T11:51:26+09:00
```

打过补丁时，每个补丁另记一行 `patch <文件名>: <sha256>`。现有两个补丁时是：

```
patch 0001-geometry-input-patch.patch: 9114048fd62fabb19eaa3c97f694074239432fe80c5a476261695b9e74c63ee1
patch 0002-dxil-udiv-operand-type.patch: f3fb820f20ecb43fb3c91a1b1cde92bae40ba593cc1bc9409bf34d87be393956
```

| 补丁 | 上游 | 内容 |
|---|---|---|
| `0001-geometry-input-patch.patch` | 上游没有（本项目要的功能） | 几何段收未细分的补丁作输入 |
| `0002-dxil-udiv-operand-type.patch` | 本机 `ext-src\dxil-spirv`（与上文 `commit` 同一提交）没有这项改正 | DXIL 的 UDiv 运算按被除数的类型生成除法辅助函数，SM 5 着色器转出的 DXIL 不再断言 |

补丁文件在 `subprojects/packagefiles/<库名>/`，次序与内容见 [design.md](design.md) 的"本项目对翻译库的补丁"。

`subprojects/dxbc-spirv/SOURCE.txt`：

```
source: ext-src\dxbc-spirv
commit: 76236b827e95381aa1b37bccfb31642896c427f8
copied: 2026-11-09T11:51:26+09:00
```

`subprojects/dxil-spirv/third_party/spirv-headers/SOURCE.txt`：

```
source: C:\VulkanSDK\1.4.363.0\Include\spirv\unified1
commit: none
spv-version: 0x10600
spv-revision: 1
sha256: a5ad3d235a39710093d8538c72179655a08f3510c06b806dc71c526387dc6f11
copied: 2026-11-09T11:51:26+09:00
```

`subprojects/dxil-spirv.wrap`：

```
[wrap-git]
directory = dxil-spirv
url = https://github.com/HansKristian-Work/dxil-spirv.git
revision = bb7e3607b8689d49faef6ee00277bf6184ad001f
depth = 1
```

`subprojects/dxbc-spirv.wrap`：

```
[wrap-git]
directory = dxbc-spirv
url = https://github.com/doitsujin/dxbc-spirv.git
revision = 76236b827e95381aa1b37bccfb31642896c427f8
depth = 1
```

## 三种许可

| 成分 | 许可 | 文本位置 |
|---|---|---|
| dxil-spirv | MIT | `subprojects/dxil-spirv/LICENSE.MIT` |
| `third_party/bc-decoder` | MIT | `third_party/bc-decoder/llvm_decoder.cpp` 的文件头 |
| `third_party/glslang-spirv` | 三条款 BSD | `third_party/glslang-spirv/SpvBuilder.cpp` 的文件头 |
| dxbc-spirv | MIT | `subprojects/dxbc-spirv/LICENSE` |
| SPIR-V 头 | Khronos 的 MIT 式许可 | `spirv.hpp` 的文件头 |

dxil-spirv 与 dxbc-spirv、bc-decoder 同为 MIT。glslang 的 SPIR-V 构造器是三条款 BSD。SPIR-V 头单独一种。

## 复制

在主仓库根目录执行。`<源码树>` 是 mesa 源码树的路径。来源必须已经在本机；本命令不下载。

1. 复制三份来源、打上 `subprojects/packagefiles/` 下的补丁并写 `SOURCE.txt`。

   ```
   pwsh -NoProfile -File mesa\tools\d3d12-subprojects.ps1 -Src <源码树>
   ```

   结果：末行 `subprojects ok`，退出码 0。

2. 仅核对三处是否齐全、提交是否与 `SOURCE.txt` 一致。

   ```
   pwsh -NoProfile -File mesa\tools\d3d12-subprojects.ps1 -Src <源码树> -Check
   ```

   结果：齐全时末行 `subprojects ok`，退出码 0。缺项时每一项一行 `missing:`，写出缺的文件、不相等的提交，或没有记下、sha256 不同、没有打上的补丁，退出码不是 0。`-Check` 不复制、不删除。

从补丁重建源码树时的同一步见 [构建参考](../../../install/package/build/reference.md) 的“从补丁重建 mesa 源码树”。

## C 接口里本模块核对的两项

| 函数 | 要求 |
|---|---|
| `dxil_spv_get_version` | 主版本等于 `DXIL_SPV_API_VERSION_MAJOR`（2），次版本等于 `DXIL_SPV_API_VERSION_MINOR`（77）。补丁号不限 |
| `dxil_spv_converter_supports_option` | 对下列七个枚举都返回 `DXIL_SPV_TRUE` |

七个枚举：`DXIL_SPV_OPTION_PHYSICAL_STORAGE_BUFFER`、`DXIL_SPV_OPTION_SSBO_ALIGNMENT`、`DXIL_SPV_OPTION_SCALAR_BLOCK_LAYOUT`、`DXIL_SPV_OPTION_BINDLESS_TYPED_BUFFER_OFFSETS`、`DXIL_SPV_OPTION_BINDLESS_OFFSET_BUFFER_LAYOUT`、`DXIL_SPV_OPTION_PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING`、`DXIL_SPV_OPTION_SUBGROUP_PROPERTIES`。

这七项是模块自检的固定名单，翻译时都由 `add_common_options`（`d3d12_shader_dxil.c`）恒设，子组属性一项的下限与上限都取 16。翻译时恒设的还有第八项 `DXIL_SPV_OPTION_TYPED_UAV_READ_WITHOUT_FORMAT`，它不在自检名单里。

翻译入口另按设备对象上的着色器能力打开三项，能力不足时不加：

| 选项 | 打开条件 | 说明 |
|---|---|---|
| `DXIL_SPV_OPTION_MIN_PRECISION_NATIVE_16BIT` | 内部设备启用了 `shaderFloat16`、`shaderInt16` 与 `storageBuffer16BitAccess` | [16 位与 64 位运算](../../sm6/int64-fp16/design.md) |
| `DXIL_SPV_OPTION_SHADER_I8_DOT` | 内部设备启用了 `shaderIntegerDotProduct` | [SM 6.1～6.4 其它](../../sm6/sm61-64/design.md) |
| `DXIL_SPV_OPTION_DENORM_PRESERVE_SUPPORT` | `shaderDenormPreserveFloat32` 为真；16 位与 64 位两项都置真 | [SM 6.1～6.4 其它](../../sm6/sm61-64/design.md) |

这三项不在自检名单里，库能否接受由每次翻译的 `add_option` 判断：库拒绝时翻译失败并写出选项名。`DXIL_SPV_OPTION_SUBGROUP_PARTITIONED_NV` 不设，PanVK 没有 `VK_NV_shader_subgroup_partitioned`，见[波操作扩展](../../sm6/wave-ext/design.md)。

光追状态对象的导出翻译另设一项 `DXIL_SPV_OPTION_OPACITY_MICROMAP`：`trace_ray_enabled` 取这条管线的管线配置是否带 `ALLOW_OPACITY_MICROMAPS`（D3D12 的 `0x400`），`ray_query_force_omm_execution_mode_in_legacy_sm` 恒假。两项取值按写进结构的字段记进这次翻译的选项位，单测据此核对；这一项同样不在自检名单里。见[dxil-spirv 接入的设计](design.md)的"翻译选项"。

翻译出的码流声明的 SPIR-V 能力由编译入口逐条核对，能力 5388（`ShaderInvocationReorderEXT`）与 5381（`RayTracingOpacityMicromapEXT`）随 `VK_EXT_ray_tracing_invocation_reorder` 与 `VK_EXT_opacity_micromap` 的启用放行，不写例外：扩展没有启用时，声明这两条能力的码流以 `VK_ERROR_FEATURE_NOT_PRESENT` 被拒。

## 用户态驱动的导出与体积

`rk3588gpu_umd12.dll` 的导出是 `OpenAdapter12` 一项。

`d3d12_shader_dxil.c` 引用翻译库。驱动入口不调用 `d3d12_shader_dxil_translate`，链接器不把该编译单元收进 DLL。两个架构的字节数都没有增大。

| 架构 | 字节数 | 增大的字节 |
|---|---|---|
| x64 | 20566528 | 0 |
| ARM64 | 17607680 | 0 |
