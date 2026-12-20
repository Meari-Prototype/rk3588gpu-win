// test_kshim_link.c：链接探针。故意调用一个 kshim 没有实现的内核函数 ZwFlushKey：run-kshim.ps1 把它与 kshim 链接，
// 核对链接失败并转写出 "KSHIM-LINK: kernel API ZwFlushKey referenced in main is not implemented by kshim"。
// 生产代码调用到 kshim 未实现的函数时，链接就这样失败并写出函数名。kshim 实现了 ZwFlushKey 之后，这里换一个仍未实现的函数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "kshim.h"

int main(void)
{
  return (int)ZwFlushKey(NULL);
}
