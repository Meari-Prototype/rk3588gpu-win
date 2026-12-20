# 图形接口注册迁移的测试

本文件写注册值与 ICD 件怎么核对：主机侧看组包自检，板上侧查软件键与加载器找到的驱动。

## 单元测试

注册值不写单元测试。组包脚本在生成驱动包时核对：

| 检查 | 覆盖内容 | 命令 |
|---|---|---|
| ICD 件齐全 | `wddm\` 有两个注册名的垫片、六个实体与两份 ICD 清单 | `pwsh -NoProfile -File tools\build.ps1` |
| `library_path` | aarch64 清单为 `.\vulkan_panfrost.dll`，i686 清单为 `.\vulkan_panfrost_x86.dll` | 同上 |
| 垫片可解析 | 两个视图的机器类型正确、导出名与同目录实体相同、导出不转发、导入只有系统 DLL | 同上 |

- 结果：`icd check:` 与 `icd entity:` 两类行齐全，退出码 0。

## 开发板测试

1. 查 GPU 适配器的软件键。

   ```
   Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\000N'
   ```

   结果：十个值都在；`VulkanDriverName` 指 `%13%\panfrost_icd.aarch64.json`，`OpenGLDriverName` 指 `%13%\libgallium_wgl.dll`，四个 `*Wow` 值指 x86 件。

2. 查 DriverStore 里的 ICD 目录。

   结果：注册名、三个架构的实体与两份 JSON 齐全。

3. 删掉 Khronos 位置的注册，运行 `vkcompute`。

   结果：仍找到 `Mali-G610 MC4`，搜索到 1 个物理设备，没有重复。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.805 | 两条显示路径上 GPU 适配器的软件键都有四个值，DriverStore 的 `rk3588gpu.inf_` 目录里 ICD 件齐全。加载器从这个目录取 ICD：`ds-manifest 4 (gpu.inf_ 4 / disp.inf_ 0)`、`mali 1`。删掉 Khronos 注册后仍是 `mali 1`、`dup 0`，`vkcompute` 报 `device="Mali-G610 MC4"` |
