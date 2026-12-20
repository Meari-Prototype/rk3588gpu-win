# x86 与 x64 程序加载的测试

本文件记录 x86 与 x64 模拟程序载入本驱动的开发板验证结果。模块的组成与原理见 [README.md](README.md) 与 [design.md](design.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.0034 | 在会话 1 运行 x86 版三个程序，都用上 GPU：`vkgfx` `RESULT pass=6 fail=0 exit=0 device="Mali-G610 MC4"`；`wgltri` `RESULT pass=5 fail=0 exit=0 renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"`；`vkmini` `devices=1 mali=1`。加载器用的是 `panfrost_icd.i686.json`。原生 ARM64 与 x64 程序取不到转发导出。 |
| 2026-10-27 | 0.0.1027.1150 | 两个注册名是含代码的 ARM64X 垫片，原生 ARM64 与 x64 程序取得到转发导出。x64、x86 的 `vkmini` 都是 `devices=1 mali=1`，`vkgfx` 都是 `pass=6 fail=0`，`wgltri` 都是 `pass=5 fail=0 renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"`。32 位进程不经垫片，直接载入 x86 实体。 |
