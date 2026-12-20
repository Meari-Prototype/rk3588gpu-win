/*
 * d3d12shim.c：注册名 rk3588gpu_umd12.dll 的 ARM64X 垫片（UserModeDriverName 第 4 项，D3D12
 * 运行时在本项目适配器上按它装载本驱动，模块文档 docs/d3d12/loading/build-load/）。同一份源码
 * 编 ARM64 与 ARM64EC 两次（见 shimcore.h），导出名与实体逐个相同，全部由本模块实现（不转发）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：D12-LOAD-BUILD
 *
 * 1 个导出的原型照 WDK 的 d3d12umddi.h 写全：
 *   HRESULT APIENTRY OpenAdapter12(D3D12DDIARG_OPENADAPTER *pOpenData)
 *     [SDK: um/d3d12umddi.h 的 PFND3D12DDI_OPENADAPTER]
 * APIENTRY 在 64 位 Windows 上是空（单调用约定）。D3D12DDIARG_OPENADAPTER 只以指针传给实体，
 * 垫片不读它的字段，也不引入 WDK 头（垫片构建不进 mesa 的 -D3d12 档），留不完整类型。
 *
 * 实体缺失或缺少 OpenAdapter12 导出时，本导出回 E_FAIL（0x80004005）：D3D12 运行时把它当作
 * 驱动初始化失败，与本模块缺席时的行为一致（不创建任何对象）；同时 shimcore.h 的 rk_fail 写
 * 一行含实体全路径与 GetLastError 的 RKSHIM 诊断。实体对空参数自己回 E_INVALIDARG
 * （0x80070057，适配器入口的参数校验），两个值可区分"实体已装载并执行"与"垫片自身失败"。
 */
#include "shimcore.h"

/* D3D12DDIARG_OPENADAPTER：不透明结构，字段只有实体读 */
typedef struct D3D12DDIARG_OPENADAPTERT D3D12DDIARG_OPENADAPTERT;

typedef long HRESULTT;   /* HRESULT：32 位有符号 */

static HRESULTT (*g_OpenAdapter12)(D3D12DDIARG_OPENADAPTERT *pOpenData);

static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx; /* InitOnceExecuteOnce 的固定签名 */
    g_rkEntity = rk_load_entity();
    if (g_rkEntity) {
        g_OpenAdapter12 = (void *)rk_proc("OpenAdapter12");
        rk_report_missing();
    }
    return TRUE;
}

HRESULTT OpenAdapter12(D3D12DDIARG_OPENADAPTERT *pOpenData)
{
    rk_ensure();
    return g_OpenAdapter12 ? g_OpenAdapter12(pOpenData) : (HRESULTT)0x80004005 /* E_FAIL */;
}
