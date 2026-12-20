/* dlfcn.h：头替身（gpu-win，Windows）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 谁要：rusticl 的 src/gallium/frontends/rusticl/rusticl_libc_bindings.h（bindgen 生成绑定，C 侧也要过编译）。
 * 内容：只声明 dlopen/dlsym/dlclose/dlerror 与 RTLD_* 常量，没有实现。
 * 理由：本项目的 Windows 构建里没有代码调用这四个函数，声明只为让 rusticl 的绑定头与 bindgen 通过。
 *   打开 GL 共享的那几处（gpu-win 里在 Rust 侧用 cfg(windows) 关掉）不取 EGL/GLX 入口，
 *   所以不引用 dlsym；要引用时按 LoadLibraryA/GetProcAddress 另写实现，并补一个 .c 编进对应目标。
 * 常量取值照 POSIX 与 glibc：RTLD_DEFAULT 是空指针，RTLD_NEXT 是 (void *)-1。
 */
#ifndef W1_DLFCN_H
#define W1_DLFCN_H

#ifdef __cplusplus
extern "C" {
#endif

#define RTLD_LAZY     0x00001
#define RTLD_NOW      0x00002
#define RTLD_NOLOAD   0x00004
#define RTLD_GLOBAL   0x00100
#define RTLD_LOCAL    0
#define RTLD_NODELETE 0x01000

#define RTLD_DEFAULT  ((void *)0)
#define RTLD_NEXT     ((void *)-1)

void *dlopen(const char *file, int mode);
void *dlsym(void *handle, const char *name);
int dlclose(void *handle);
char *dlerror(void);

#ifdef __cplusplus
}
#endif

#endif /* W1_DLFCN_H */
