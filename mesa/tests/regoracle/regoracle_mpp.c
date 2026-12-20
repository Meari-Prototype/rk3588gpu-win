/* MPI 无线程驱动：按 MPP 应用的正式入口解一段码流，不另造解析器与任务管理。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 每段：mpp_create；修用户态配置对象的更新位（见 ro_mpp_patch_flags）；
 * MPP_SET_DISABLE_THREAD；mpp_init；设分帧模式；逐包 mpi->decode；信息变化帧按
 * 样例回 MPP_DEC_SET_INFO_CHANGE_READY；每个输出帧取出即释放；最后送带 EOS 标志
 * 的空包，取到 EOS 帧为止；mpp_destroy。循环照 MPP 的 test\mpi_dec_nt_test.c。
 * JPEG 的包另挂一块 MPP 缓冲（同该样例的 "jpeg decoding" 一支），见
 * ro_mpp_packet_init_buffer。
 *
 * MPP 的日志一律去标准错误（os_layer.c 写标准错误），标准输出只放本程序的行。
 * 任何一步失败写一行原因（段名、调用、返回值），该段判工具错误。
 *
 * 动态段（-file 的磁盘码流）多认一种截断：mpi->decode 返回非 0 时记下已捕获的作业数
 * 与原因（RoMppStop），不再送剩余的包，送 EOS 空包收尾后按成功返回；截断之前的作业
 * 仍可比较。内置段走报错即工具错误的一支。 */

/* MPP 的头会引入替身的 <unistd.h>；先关掉 UCRT 的非标准名别名。 */
#define _CRT_DECLARE_NONSTDC_NAMES 0

/* MPP 的 mpp_buffer_* 与 mpp_packet_* 宏要 MODULE_TAG 作日志标记，写法同 MPP 各模块。 */
#define MODULE_TAG "regoracle_mpp"

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rk_mpi.h"
#include "mpp_buffer.h"
#include "mpp_frame.h"
#include "mpp_meta.h"
#include "rk_mpp_cfg.h"
#include "mpp_dec_cfg.h"
#include "mpp_enc_cfg.h"
#include "mpp_trie.h"
#include "kmpp_obj.h"
#include "mpp_cfg_io.h"
#include "mpp_internal.h"
#include "mpp_enc_roi_utils.h"

#include "regoracle.h"

/* 一包最多调用多少次 decode：每次至少推进一帧，超过这个数说明解析器不再前进，
 * 循环不会自己结束，按工具错误退出。 */
#define RO_MPP_MAX_CALLS_PER_PACKET 4096

/* 送去 EOS 空包之后最多等多少次输出帧。 */
#define RO_MPP_MAX_EOS_CALLS 256

/* 取一包输出的调用上限：阻塞模式下每次调用都等到有包或编码器停下为止，超过这个数
 * 说明编码器既不输出也不返回，循环不会自己结束。 */
#define RO_ENC_MAX_GET_CALLS 64

/* 编码配置的帧率（in/out 都是它）：编码探针判 level 时按 30 帧/秒算
 * （vencprobe_core.h 的 VPC_LEVEL_FPS），对照台取同一档。 */
#define RO_ENC_FPS 30

/* JPEG 质量的上下限（jpeg:qf_min 与 jpeg:qf_max），取 MPP 允许的范围 1～99。JPEG_QFACTOR
 * 一支按 q_factor 生成量化表，两个上下限不参与计算；而 0 不在 MPP 的取值范围内，会按 1 与
 * 99 取用并各写一行日志，因此按这两值写进去。 */
#define RO_ENC_JPEG_QF_MIN 1
#define RO_ENC_JPEG_QF_MAX 99

/* 自测用的两个 JPEG 取值：三段的质量与四段分核那一帧的作业数，与段表登记的值相同。 */
#define RO_ENC_JPEG_WANT_QFACTOR 90
#define RO_ENC_JPEG_WANT_JOBS     4

static void ro_mpp_why(char *why, size_t cap, const char *fmt, ...);

/* 一个包从 MPP 的缓冲接口取一块缓冲、拷入包的数据，再挂到包上：JPEG 的解析器与 HAL
 * 要读包缓冲的文件号（HAL 取包槽缓冲的 fd 写进寄存器），样例 test\mpi_dec_nt_test.c
 * 的 "jpeg decoding" 一支就是这样送包。缓冲从段内建的内部组取（同该样例的 reader
 * 的组），由假分配器供内存；包 deinit 时归还这一分引用。返回 0 = 成功；1 = 失败。 */
static int ro_mpp_packet_init_buffer(MppBufferGroup group, MppPacket *packet,
                                     const uint8_t *data, size_t size, int packet_index,
                                     char *why, size_t cap)
{
    MppBuffer buffer = NULL;
    void *ptr;
    MPP_RET ret;

    ret = mpp_buffer_get(group, &buffer, size);
    if (ret || !buffer) {
        ro_mpp_why(why, cap, "mpp_buffer_get for packet %d (%lu bytes) returned %d", packet_index,
                   (unsigned long)size, (int)ret);
        return 1;
    }
    ptr = mpp_buffer_get_ptr(buffer);
    if (!ptr) {
        ro_mpp_why(why, cap, "mpp_buffer_get_ptr for packet %d returned NULL", packet_index);
        mpp_buffer_put(buffer);
        return 1;
    }
    memcpy(ptr, data, size);
    ret = mpp_packet_init_with_buffer(packet, buffer);
    mpp_buffer_put(buffer);
    if (ret) {
        ro_mpp_why(why, cap, "mpp_packet_init_with_buffer for packet %d returned %d", packet_index,
                   (int)ret);
        return 1;
    }
    mpp_packet_set_length(*packet, size);
    return 0;
}

int ro_mpp_packet_buffer_selftest(const uint8_t *data, size_t size, char *why, size_t cap)
{
    MppBufferGroup group = NULL;
    MppPacket pkt = NULL;
    MppBuffer buffer;
    MPP_RET ret;
    int ok = 0;

    if (!data || size == 0) {
        ro_mpp_why(why, cap, "the JPEG packet buffer test got no image bytes");
        return 0;
    }
    ret = mpp_buffer_group_get_internal(&group, MPP_BUFFER_TYPE_ION);
    if (ret || !group) {
        ro_mpp_why(why, cap, "mpp_buffer_group_get_internal returned %d", (int)ret);
        return 0;
    }
    if (ro_mpp_packet_init_buffer(group, &pkt, data, size, 0, why, cap)) {
        mpp_buffer_group_put(group);
        return 0;
    }

    buffer = mpp_packet_get_buffer(pkt);
    if (!buffer) {
        ro_mpp_why(why, cap, "mpp_packet_get_buffer returned NULL for a %lu-byte image",
                   (unsigned long)size);
    } else if (mpp_packet_get_length(pkt) != size) {
        ro_mpp_why(why, cap, "the packet length is %lu, the image is %lu byte(s)",
                   (unsigned long)mpp_packet_get_length(pkt), (unsigned long)size);
    } else if (!mpp_buffer_get_ptr(buffer) ||
               memcmp(mpp_buffer_get_ptr(buffer), data, size) != 0) {
        ro_mpp_why(why, cap, "the %lu byte(s) in MPP buffer %d differ from the image",
                   (unsigned long)size, (int)mpp_buffer_get_fd(buffer));
    } else {
        ok = 1;
    }
    mpp_packet_deinit(&pkt);
    mpp_buffer_group_put(group);
    return ok;
}

static void ro_mpp_why(char *why, size_t cap, const char *fmt, ...)
{
    va_list args;

    if (!why || cap == 0)
        return;
    va_start(args, fmt);
    vsnprintf(why, cap, fmt, args);
    va_end(args);
}

/* 处理 mpi->decode 交回的一帧。信息变化帧答复之后继续；EOS 帧记号置位；
 * 其余帧取出即释放（本程序不比像素，只要作业）。返回 0 = 成功，1 = 失败。 */
static int ro_mpp_handle_frame(MppCtx ctx, MppApi *mpi, MppFrame frame, char *why, size_t cap,
                               int *got_eos)
{
    if (mpp_frame_get_info_change(frame)) {
        MPP_RET ret = mpi->control(ctx, MPP_DEC_SET_INFO_CHANGE_READY, NULL);

        mpp_frame_deinit(&frame);
        if (ret) {
            ro_mpp_why(why, cap, "MPP_DEC_SET_INFO_CHANGE_READY returned %d", (int)ret);
            return 1;
        }
        return 0;
    }

    if (mpp_frame_get_eos(frame))
        *got_eos = 1;
    mpp_frame_deinit(&frame);
    return 0;
}

/* MPP 的用户态配置对象把"改过的字段"记在 entry 末尾 flags 区的更新位里，
 * kmpp_obj_update 只搬更新位已置起的字段，mpp_sys_cfg_set_u32 也用更新位是否
 * 存在判断字段是否可写。clang 对混合类型的位域另有布局：mpp_internal.h 的
 * KmppEntry 在 GCC 下是 8 字节、在 clang 下是 16 字节，而 mpp_trie_add_entry 只
 * 复制 .val（8 字节），flag_offset 因此丢失，用户态对象定义里所有字段的更新位
 * 都成了 0。这里把本程序用到的两组字段的更新位指向 flags 区的第一位：
 *   - mpp_dec_cfg 的 base:disable_thread：mpp_init 靠它把 MPP_SET_DISABLE_THREAD
 *     搬进解码配置；
 *   - mpp_sys_cfg 的 dec_buf_chk:*：内核的解码缓冲校验服务在电脑上不存在，MPP
 *     用这些字段在用户态算缓冲大小（mpp_sys_cfg.c 的 mpp_sys_dec_buf_chk_proc）。
 * 更新位只用来判断"这个字段被设过"，本程序不看它们的先后次序，同一位置对多个
 * 字段无害。 */
static int ro_mpp_patch_flags(KmppObjDef def, const char *prefix, const char *what,
                              char *why, size_t cap)
{
    MppTrie trie;
    MppTrieInfo *info;
    int entry_size;
    int buf_size;
    int patched = 0;

    if (!def) {
        ro_mpp_why(why, cap, "%s: object definition is not registered", what);
        return 1;
    }
    entry_size = (int)kmpp_objdef_get_entry_size(def);
    buf_size = (int)kmpp_objdef_get_buf_size(def);
    if (entry_size <= 0 || entry_size >= buf_size) {
        ro_mpp_why(why, cap, "%s: entry size %d and buffer size %d leave no update flags",
                   what, entry_size, buf_size);
        return 1;
    }
    trie = kmpp_objdef_get_trie(def);
    if (!trie) {
        ro_mpp_why(why, cap, "%s: object definition has no entry table", what);
        return 1;
    }

    for (info = mpp_trie_get_info_first(trie); info; info = mpp_trie_get_info_next(trie, info)) {
        const char *name;
        KmppEntry *tbl;

        if (mpp_trie_info_is_self(info))
            continue;
        name = mpp_trie_info_name(info);
        tbl = (KmppEntry *)mpp_trie_info_ctx(info);
        if (!name || !tbl || tbl->tbl.type != ENTRY_TYPE_LOC_TBL)
            continue;
        if (strncmp(name, prefix, strlen(prefix)) != 0)
            continue;
        tbl->tbl.flag_offset = (rk_u16)((unsigned)entry_size * 8u);
        patched++;
    }

    if (!patched) {
        ro_mpp_why(why, cap, "%s: no entry named %s", what, prefix);
        return 1;
    }
    return 0;
}

/* 两组字段各修一次。mpp_sys_cfg 的对象定义在第一次 mpp_sys_cfg_get 时才登记，
 * 所以先取一个配置对象把它触发。 */
static int ro_mpp_fix_cfg(char *why, size_t cap)
{
    extern KmppObjDef mpp_dec_cfg_objdef(void);
    extern KmppObjDef mpp_sys_cfg_objdef(void);
    MppSysCfg sys = NULL;
    rk_s32 ret;

    if (ro_mpp_patch_flags(mpp_dec_cfg_objdef(), "base:disable_thread", "mpp_dec_cfg",
                           why, cap))
        return 1;

    ret = mpp_sys_cfg_get(&sys);
    if (ret || !sys) {
        ro_mpp_why(why, cap, "mpp_sys_cfg_get returned %d with config %p", (int)ret, (void *)sys);
        if (sys)
            mpp_sys_cfg_put(sys);
        return 1;
    }
    mpp_sys_cfg_put(sys);

    return ro_mpp_patch_flags(mpp_sys_cfg_objdef(), "dec_buf_chk:", "mpp_sys_cfg", why, cap);
}

int ro_mpp_run(int coding, int split, RoPacketNext next, void *ctx, int packet_buffer,
               RoMppStop *stop, char *why, size_t cap)
{
    MppCtx mpp_ctx = NULL;
    MppApi *mpi = NULL;
    MppPacket pkt = NULL;
    MppBufferGroup packet_group = NULL;
    MPP_RET ret;
    int got_eos = 0;
    int packet_index = 0;
    int stopped = 0;
    int rc = 1;

    if (!next) {
        ro_mpp_why(why, cap, "no packet source given");
        return 1;
    }

    ret = mpp_create(&mpp_ctx, &mpi);
    if (ret) {
        ro_mpp_why(why, cap, "mpp_create returned %d", (int)ret);
        return 1;
    }

    /* JPEG 的包要从 MPP 的缓冲接口取内存：为这一段建一个内部组，段结束后释放。
     * 用内部组而不走缺省的 misc 组，和样例的 reader 一样，段结束时组里没有残留。 */
    if (packet_buffer) {
        ret = mpp_buffer_group_get_internal(&packet_group, MPP_BUFFER_TYPE_ION);
        if (ret || !packet_group) {
            ro_mpp_why(why, cap, "mpp_buffer_group_get_internal returned %d", (int)ret);
            goto DONE;
        }
    }

    /* 见 ro_mpp_patch_flags 的原因：clang 下用户态配置对象的更新位丢失，
     * MPP 在 mpp_init 里搬 base:disable_thread 的那一步会失效。 */
    if (ro_mpp_fix_cfg(why, cap))
        goto DONE;

    ret = mpi->control(mpp_ctx, MPP_SET_DISABLE_THREAD, NULL);
    if (ret) {
        ro_mpp_why(why, cap, "MPP_SET_DISABLE_THREAD returned %d", (int)ret);
        goto DONE;
    }

    ret = mpp_init(mpp_ctx, MPP_CTX_DEC, (MppCodingType)coding);
    if (ret) {
        ro_mpp_why(why, cap, "mpp_init(MPP_CTX_DEC, coding %d) returned %d", coding, (int)ret);
        goto DONE;
    }

    /* 分帧模式初始化之后设：它在初始化前记在 Mpp 上下文的配置里，靠同一条
     * 更新位路径搬进解码配置，clang 下不可用；初始化后控制直接改解码配置的
     * 字段，解析器每次取包时读它（H.264 的解析器 prepare 即如此）。 */
    if (split) {
        RK_U32 enable = 1;

        ret = mpi->control(mpp_ctx, MPP_DEC_SET_PARSER_SPLIT_MODE, &enable);
        if (ret) {
            ro_mpp_why(why, cap, "MPP_DEC_SET_PARSER_SPLIT_MODE returned %d", (int)ret);
            goto DONE;
        }
    }

    /* 确认 mpp_init 真的用了无线程模式：没有它 mpp_decode 会解引用空的
     * task_single，进程直接崩掉，看不出是哪一步。 */
    {
        MppDecCfg got = NULL;
        RK_U32 v = 0;
        RK_U32 sp = 0;

        mpp_dec_cfg_init(&got);
        ret = mpi->control(mpp_ctx, MPP_DEC_GET_CFG, got);
        if (ret) {
            ro_mpp_why(why, cap, "MPP_DEC_GET_CFG returned %d after mpp_init", (int)ret);
            mpp_dec_cfg_deinit(got);
            goto DONE;
        }
        if (mpp_dec_cfg_get_u32(got, "base:disable_thread", &v) ||
            mpp_dec_cfg_get_u32(got, "base:split_parse", &sp)) {
            ro_mpp_why(why, cap, "the decoder config has no base:disable_thread or base:split_parse");
            mpp_dec_cfg_deinit(got);
            goto DONE;
        }
        mpp_dec_cfg_deinit(got);

        if (v != 1) {
            ro_mpp_why(why, cap, "decoder config base:disable_thread is %u after mpp_init",
                       (unsigned)v);
            goto DONE;
        }
        if (split && sp != 1) {
            ro_mpp_why(why, cap, "decoder config base:split_parse is %u after the control",
                       (unsigned)sp);
            goto DONE;
        }
    }

    for (;;) {
        const uint8_t *data = NULL;
        size_t size = 0;
        int have;
        int calls = 0;

        if (stopped)
            break;

        have = next(ctx, &data, &size, why, cap);
        if (have < 0)
            goto DONE;
        if (have == 0)
            break;

        if (packet_buffer) {
            if (ro_mpp_packet_init_buffer(packet_group, &pkt, data, size, packet_index, why, cap))
                goto DONE;
        } else {
            ret = mpp_packet_init(&pkt, (void *)data, size);
            if (ret) {
                ro_mpp_why(why, cap, "mpp_packet_init for packet %d returned %d", packet_index,
                           (int)ret);
                goto DONE;
            }
        }

        /* 解析器每次消耗一帧左右的字节，长度归零即这一包送完。 */
        while (pkt && mpp_packet_get_length(pkt)) {
            MppFrame frame = NULL;

            if (calls >= RO_MPP_MAX_CALLS_PER_PACKET) {
                ro_mpp_why(why, cap,
                           "packet %d: the parser made no progress in %d decode calls",
                           packet_index, calls);
                goto DONE;
            }
            calls++;

            ret = mpi->decode(mpp_ctx, pkt, &frame);
            if (ret) {
                if (!stop) {
                    ro_mpp_why(why, cap, "decode of packet %d returned %d", packet_index, (int)ret);
                    goto DONE;
                }
                /* 动态段：MPP 在这里停下，已捕获的作业仍可比。记下截断点，不再送
                 * 剩余的包，送 EOS 空包收尾。 */
                stop->Stopped = 1;
                stop->AtJob = ro_capture_count();
                ro_mpp_why(stop->Why, sizeof(stop->Why), "decode of packet %d returned %d",
                           packet_index, (int)ret);
                stopped = 1;
                break;
            }
            if (frame && ro_mpp_handle_frame(mpp_ctx, mpi, frame, why, cap, &got_eos))
                goto DONE;
        }

        mpp_packet_deinit(&pkt);
        pkt = NULL;
        packet_index++;
    }

    /* 最后一帧要 EOS 才出：送空包（只带 EOS 标志），取到 EOS 帧为止。
     *
     * 无线程模式下每次 decode 同步完成一项任务，或走"没有任务、带 EOS"的分支
     * 把显示队列里的帧一次全推出来（含带 EOS 标志的那一帧）。一次调用没有交出帧
     * 就说明没有遗留任务、也没有待出的帧，再送同一个空包不会再有输出，循环到此
     * 结束。MPEG-4 的解析器不发 EOS 帧：它收到空包时只把参考帧排进显示队列
     * （mpp_mpg4_parser_flush），EOS 标志留在解析器自己身上，之后每次 prepare
     * 都直接返回；这一段靠上述条件收尾，不算工具错误。 */
    ret = mpp_packet_init(&pkt, NULL, 0);
    if (ret) {
        ro_mpp_why(why, cap, "mpp_packet_init for the end-of-stream packet returned %d",
                   (int)ret);
        goto DONE;
    }
    mpp_packet_set_eos(pkt);

    {
        int calls = 0;

        while (!got_eos) {
            MppFrame frame = NULL;

            if (calls >= RO_MPP_MAX_EOS_CALLS) {
                ro_mpp_why(why, cap, "no end-of-stream frame after %d decode calls", calls);
                goto DONE;
            }
            calls++;

            ret = mpi->decode(mpp_ctx, pkt, &frame);
            if (ret) {
                /* 动态段：截断之后的收尾再报错就停止收尾，不算工具错误——已捕获的
                 * 作业由比较器按截断点判，这里再记一个工具错误会把两件事混在一起。 */
                if (stop)
                    break;
                ro_mpp_why(why, cap, "decode of the end-of-stream packet returned %d", (int)ret);
                goto DONE;
            }
            if (!frame)
                break;
            if (ro_mpp_handle_frame(mpp_ctx, mpi, frame, why, cap, &got_eos))
                goto DONE;
        }
    }

    rc = 0;

DONE:
    if (pkt)
        mpp_packet_deinit(&pkt);
    if (mpp_ctx)
        mpp_destroy(mpp_ctx);
    if (packet_group)
        mpp_buffer_group_put(packet_group);
    return rc;
}

int ro_mpp_dump_segment_stop(const RoSegment *seg, RoMppStop *stop, char *why, size_t cap)
{
    void *state = NULL;
    int rc;

    if (!seg || !seg->Open || !seg->Next) {
        ro_mpp_why(why, cap, "%s: no packet source in this build", seg ? seg->Name : "?");
        return 1;
    }

    /* 捕获在这一段开始时清空，并把这一段的单元与格式交进去：表规格按它们取，
     * 同一个客户端承载多种格式，按客户端取会让 H.264 与 HEVC 用同一长度。 */
    ro_capture_reset(seg->Unit, seg->Format);

    rc = seg->Open(seg, &state, why, cap);
    if (rc <= 0)
        return 1;

    rc = ro_mpp_run(seg->Coding, seg->Split, seg->Next, state,
                    seg->Coding == RO_CODING_MJPEG ? 1 : 0, stop, why, cap);
    if (seg->Close)
        seg->Close(state);
    return rc;
}

int ro_mpp_dump_segment(const RoSegment *seg, char *why, size_t cap)
{
    return ro_mpp_dump_segment_stop(seg, NULL, why, cap);
}

/* ---- 编码驱动 ------------------------------------------------------------------------------------------------------ */

/* 编码配置的更新位：按 MPP 自己的规则重算并写回 trie 里的每条 KmppEntry。
 *
 * 用户态配置对象把"改过的字段"记在 entry 之后 flags 区的更新位里（flag_offset 是位偏移，
 * 字 = offset / 32、位 = offset % 32，kmpp_obj.c 的 ENTRY_TO_FLAG_PTR）。这些位置由
 * mpp/base/mpp_enc_cfg.c 的条目表在 KMPP_OBJ_NAME 的登记函数里算出（kmpp_obj_helper.h 的
 * FLAG_TYPE_TO_OFFSET：__flag_base = 实现大小 × 8 起算，FLAG_BASE 开一个新的 32 位字，
 * INCR 逐条加一，PREV 与前一条同一位）。
 *
 * 本程序用 clang-cl 编 MPP，KmppEntry 在 MS 的位域布局下是 16 字节，flag_offset 在字节
 * 8～9；而 mpp_trie_add_entry 只复制 8 字节的 .val，flag_offset 因此丢失（那一半是
 * 未初始化的堆内存，不是 0）。flag_offset 为 0 的条目在 kmpp_obj_impl_set_* 里按"没有
 * 更新位"处理，于是设任何字段都不置位，编码器的 proc_*_cfg 认为"没有改过"、整份配置都
 * 不生效。
 *
 * 重算不复制条目表：登记函数同时把每条目（含正确的 flag_offset）交进 MPP 自己的配置树
 * （KMPP_OBJ_HIERARCHY_ENABLE 一支的 mpp_cfg_set_entry 按 sizeof(KmppEntry) 复制），
 * mpp_cfg_to_trie 再把它写成一张 trie，其中的 ctx 就是 16 字节的条目。这里按条目名把
 * flag_offset 抄回对象定义自己的 trie，编码器随后按名字、按条目拿到的都是同一位。
 *
 * 数组与指针条目取不回位置：配置树对数组只留 VLA 信息（VLA 结构里没有 flag_offset），
 * 指针条目没有位置条目。这两类的更新位写 0（值照样写进去，只是不置位），编码器的各组
 * 字仍由标量条目置位；本程序不设这两类项。
 *
 * 时间点：mpp_enc_cfg_*_change 第一次调用时把组首条目的位置缓存进函数内的静态变量
 * （mpp_enc_cfg.c 的 TO_CHANGE_POS），所以必须在那之前调用本函数一次。驱动的次序是
 * mpp_create 之后、第一次 MPP_ENC_SET_CFG 之前。 */
static int ro_mpp_patch_enc_cfg_flags(char *why, size_t cap)
{
    extern KmppObjDef mpp_enc_cfg_objdef(void);
    MppEncCfg cfg = NULL;
    KmppObjDef def;
    MppCfgObj root;
    MppTrie src;
    MppTrie dst;
    MppTrieInfo *info;
    int base;
    int limit;
    int patched = 0;

    /* 取一份配置把对象定义（与它的配置树）登记出来；mpp_create 之前也可能已经登记过。 */
    if (mpp_enc_cfg_init(&cfg) || !cfg) {
        ro_mpp_why(why, cap, "mpp_enc_cfg_init returned no config object");
        return 1;
    }
    mpp_enc_cfg_deinit(cfg);

    def = mpp_enc_cfg_objdef();
    if (!def) {
        ro_mpp_why(why, cap, "the encoder config object definition is not registered");
        return 1;
    }
    root = kmpp_objdef_get_cfg_root(def);
    if (!root) {
        ro_mpp_why(why, cap, "the encoder config object definition has no config tree");
        return 1;
    }
    src = mpp_cfg_to_trie(root);
    dst = kmpp_objdef_get_trie(def);
    if (!src || !dst) {
        ro_mpp_why(why, cap, "no trie for the encoder config: source %p, entry table %p",
                   (void *)src, (void *)dst);
        return 1;
    }

    base = (int)kmpp_objdef_get_entry_size(def) * 8;
    limit = (int)kmpp_objdef_get_buf_size(def) * 8;

    for (info = mpp_trie_get_info_first(src); info; info = mpp_trie_get_info_next(src, info)) {
        const char *name;
        KmppEntry *from;
        KmppEntry *to = NULL;

        if (mpp_trie_info_is_self(info))
            continue;
        name = mpp_trie_info_name(info);
        if (!name)
            continue;
        from = (KmppEntry *)mpp_trie_info_ctx(info);
        if (!from || from->tbl.type != ENTRY_TYPE_LOC_TBL)
            continue;
        if (kmpp_objdef_get_entry(def, name, &to) || !to)
            continue;
        if ((int)from->tbl.flag_offset < base || (int)from->tbl.flag_offset >= limit) {
            ro_mpp_why(why, cap,
                       "%s: update flag at bit %d is outside %d..%d (implementation size %d "
                       "byte(s), object buffer %d byte(s))",
                       name, (int)from->tbl.flag_offset, base, limit,
                       (int)kmpp_objdef_get_entry_size(def), (int)kmpp_objdef_get_buf_size(def));
            return 1;
        }
        to->tbl.flag_offset = from->tbl.flag_offset;
        patched++;
    }

    /* 数组与指针条目：写 0（没有更新位），不让 trie 里那一半未初始化的字节留着。
     * 一个很大的值会让 kmpp_obj_impl_set_arr 往对象缓冲外写。 */
    for (info = mpp_trie_get_info_first(dst); info; info = mpp_trie_get_info_next(dst, info)) {
        KmppEntry *entry;

        if (mpp_trie_info_is_self(info))
            continue;
        entry = (KmppEntry *)mpp_trie_info_ctx(info);
        if (!entry || entry->tbl.type != ENTRY_TYPE_LOC_TBL)
            continue;
        if (entry->tbl.elem_type == ELEM_TYPE_arr || entry->tbl.elem_type == ELEM_TYPE_ptr)
            entry->tbl.flag_offset = 0;
    }

    if (!patched) {
        ro_mpp_why(why, cap, "the encoder config tree gave no update flag");
        return 1;
    }
    return 0;
}

/* 设一项编码配置；失败时写原因是哪一项、设成什么。
 *
 * 先设一个与目标不同的值再设回来：kmpp_obj_impl_set_* 只在现值与要设的值不同时才置起
 * 更新位（kmpp_obj.c 的更新位判定），而用户对象的每一项从 0 起、MPP 又把编码器的缺省配置
 * 抄进内部那一份，于是"要设成 0"（例如 rc:qp_ip）或"与缺省相同"的值不会被搬进编码器。
 * 两次设置之间没有别的东西读这个值，编码器只看到最后的值与置起的位。 */
static int ro_enc_set(MppEncCfg cfg, const char *name, int value, char *why, size_t cap)
{
    rk_s32 ret = mpp_enc_cfg_set_s32(cfg, name, (value == 0) ? 1 : 0);

    if (!ret)
        ret = mpp_enc_cfg_set_s32(cfg, name, value);
    if (ret) {
        ro_mpp_why(why, cap, "mpp_enc_cfg_set_s32(\"%s\", %d) returned %d", name, value, (int)ret);
        return 1;
    }
    return 0;
}

/* 送一次 MPP_ENC_SET_CFG，失败时写原因。 */
static int ro_enc_apply(MppApi *mpi, MppCtx ctx, MppEncCfg cfg, char *why, size_t cap)
{
    MPP_RET ret = mpi->control(ctx, MPP_ENC_SET_CFG, cfg);

    if (ret) {
        ro_mpp_why(why, cap, "MPP_ENC_SET_CFG returned %d", (int)ret);
        return 1;
    }
    return 0;
}

static int ro_enc_set_format(MppEncCfg cfg, const RoEncSegment *enc, const RoEncFrame *f,
                             char *why, size_t cap);
static int ro_enc_set_qp(MppEncCfg cfg, const RoEncSegment *enc, int qp, char *why, size_t cap);

/* 全部配置：第一次 MPP_ENC_SET_CFG 与每帧只改动的项分开写，改动少的帧只发变了的几项。
 * 帧率取 30（编码探针的 level 判定同用它），重编码次数 0、不丢帧，编码次序等于送帧
 * 次序。格式自己的几项见 ro_enc_set_format。
 *
 * 按编码分两支，差别在质量一项：H.264 与 HEVC 的质量由 rc:qp_init 一组给（固定 QP），
 * JPEG 的质量由 jpeg:q_factor 一组给，rc:qp_* 对 MJPEG 不参与（MPP 按
 * 100 - q_factor 取 init_quality 一组，mpp_enc_impl.c 的 proc_jpeg_cfg 与
 * cfg_rc_update）。base:low_delay 只有 H.264 与 HEVC 一支置 1：它与分片模式同时打开时
 * 编码框架改走 part_start、part_wait（mpp_enc_impl.c 的 check_low_delay_part_mode），
 * 不是整图一路；JPEG 这一支不设分片模式，也没有重排输出的需要，保持 0。 */
static int ro_enc_set_full(MppEncCfg cfg, const RoSegment *seg, const RoEncFrame *f, char *why,
                           size_t cap)
{
    const RoEncSegment *enc = ro_enc_segment_of(seg);
    int jpeg;

    if (!enc) {
        ro_mpp_why(why, cap, "%s: no encode configuration", seg ? seg->Name : "?");
        return 1;
    }
    jpeg = (enc->Coding == RO_CODING_MJPEG) ? 1 : 0;

    if (ro_enc_set(cfg, "base:low_delay", jpeg ? 0 : 1, why, cap) ||
        ro_enc_set(cfg, "prep:width", f->Width, why, cap) ||
        ro_enc_set(cfg, "prep:height", f->Height, why, cap) ||
        ro_enc_set(cfg, "prep:hor_stride", f->HorStride, why, cap) ||
        ro_enc_set(cfg, "prep:ver_stride", f->VerStride, why, cap) ||
        ro_enc_set(cfg, "prep:format", MPP_FMT_YUV420SP, why, cap) ||
        ro_enc_set(cfg, "rc:mode", MPP_ENC_RC_MODE_FIXQP, why, cap))
        return 1;

    if (!jpeg && (ro_enc_set_qp(cfg, enc, f->Qp, why, cap) ||
                  ro_enc_set(cfg, "rc:qp_ip", 0, why, cap)))
        return 1;

    if (ro_enc_set(cfg, "rc:fps_in_flex", 0, why, cap) ||
        ro_enc_set(cfg, "rc:fps_in_num", RO_ENC_FPS, why, cap) ||
        ro_enc_set(cfg, "rc:fps_in_denorm", 1, why, cap) ||
        ro_enc_set(cfg, "rc:fps_out_flex", 0, why, cap) ||
        ro_enc_set(cfg, "rc:fps_out_num", RO_ENC_FPS, why, cap) ||
        ro_enc_set(cfg, "rc:fps_out_denorm", 1, why, cap) ||
        ro_enc_set(cfg, "rc:gop", enc->Frames, why, cap) ||
        ro_enc_set(cfg, "rc:max_reenc_times", 0, why, cap) ||
        ro_enc_set(cfg, "rc:drop_mode", 0, why, cap))
        return 1;
    return ro_enc_set_format(cfg, enc, f, why, cap);
}

/* 格式自己的几项：H.264 是 profile、level、熵编码、8×8 变换与去块三项；HEVC 只设 profile 与
 * level，其余 `h265:*` 保持 MPP 的缺省（只设探针配置行里出现的项）；JPEG
 * 只设质量三项。两边的 profile 与 level 取值都逐字取自编码探针（HEVC 的 level 是
 * general_level_idc，MPP 的 H265_LEVEL* 与它同一编号）。
 *
 * JPEG 的质量：设 jpeg:q_factor 让 MPP 的 q_mode 走 JPEG_QFACTOR 一支（proc_jpeg_cfg 按
 * "q_factor 与 q_factor_ext 不同"判定），量化表由 q_factor 按 5000/Q 或 200-2Q 换算；
 * 两个上下限取 MPP 允许的 1 与 99，JPEG_QFACTOR 一支不用它们生成表。 */
static int ro_enc_set_format(MppEncCfg cfg, const RoEncSegment *enc, const RoEncFrame *f, char *why,
                             size_t cap)
{
    if (enc->Coding == RO_CODING_MJPEG) {
        if (ro_enc_set(cfg, "jpeg:q_factor", enc->JpegQuality, why, cap) ||
            ro_enc_set(cfg, "jpeg:qf_min", RO_ENC_JPEG_QF_MIN, why, cap) ||
            ro_enc_set(cfg, "jpeg:qf_max", RO_ENC_JPEG_QF_MAX, why, cap))
            return 1;
        return 0;
    }

    if (enc->Coding == RO_CODING_HEVC) {
        if (ro_enc_set(cfg, "h265:profile", enc->Profile, why, cap) ||
            ro_enc_set(cfg, "h265:level", f->Level, why, cap))
            return 1;
        return 0;
    }

    if (ro_enc_set(cfg, "h264:profile", enc->Profile, why, cap) ||
        ro_enc_set(cfg, "h264:level", f->Level, why, cap) ||
        ro_enc_set(cfg, "h264:cabac_en", enc->Cabac, why, cap) ||
        ro_enc_set(cfg, "h264:cabac_idc", enc->Cabac ? 0 : -1, why, cap) ||
        ro_enc_set(cfg, "h264:trans8x8", enc->Trans8x8, why, cap) ||
        ro_enc_set(cfg, "h264:dblk_disable", enc->DeblockDisable, why, cap) ||
        ro_enc_set(cfg, "h264:dblk_alpha", enc->DeblockAlpha, why, cap) ||
        ro_enc_set(cfg, "h264:dblk_beta", enc->DeblockBeta, why, cap))
        return 1;
    return 0;
}

/* 换尺寸的帧：尺寸、行距与 level（两种格式的 level 都按尺寸定，探针也是逐帧给）。 */
static int ro_enc_set_res(MppEncCfg cfg, const RoEncSegment *enc, const RoEncFrame *f, char *why,
                          size_t cap)
{
    if (ro_enc_set(cfg, "prep:width", f->Width, why, cap) ||
        ro_enc_set(cfg, "prep:height", f->Height, why, cap) ||
        ro_enc_set(cfg, "prep:hor_stride", f->HorStride, why, cap) ||
        ro_enc_set(cfg, "prep:ver_stride", f->VerStride, why, cap) ||
        ro_enc_set(cfg, (enc->Coding == RO_CODING_HEVC) ? "h265:level" : "h264:level", f->Level,
                   why, cap))
        return 1;
    return 0;
}

/* 固定 QP 的五个质量项。不开 ROI 的段五个都取本帧的 QP（换 QP 的帧也只重发这五个）；
 * 开了 ROI 的段只有 `rc:qp_init` 取本帧的 QP，四个上下限取段登记的 QP 范围——固定 QP 下
 * MPP 把四个上下限原样交给编码器（`rc_model_v2_start` 的 RC_FIXQP 一支），HAL 再把它们
 * 写进八个 ROI 区的 QP 上下限（`0x1030`～`0x103C`），帧 QP 单独进 `0x0300` 的 `pic_qp`。 */
static int ro_enc_set_qp(MppEncCfg cfg, const RoEncSegment *enc, int qp, char *why, size_t cap)
{
    int qp_min = (enc->RoiQpMin > 0) ? enc->RoiQpMin : qp;
    int qp_max = (enc->RoiQpMax > 0) ? enc->RoiQpMax : qp;

    if (ro_enc_set(cfg, "rc:qp_init", qp, why, cap) ||
        ro_enc_set(cfg, "rc:qp_min", qp_min, why, cap) ||
        ro_enc_set(cfg, "rc:qp_max", qp_max, why, cap) ||
        ro_enc_set(cfg, "rc:qp_min_i", qp_min, why, cap) ||
        ro_enc_set(cfg, "rc:qp_max_i", qp_max, why, cap))
        return 1;
    return 0;
}

/* 每帧的作业数核对：段表登记一帧 want 个作业，实际起了 got 个。返回 1 = 相同；
 * 0 = 不同，原因写段名、帧号与两个数（英文）。作业数由段表登记、不由驱动按尺寸推：
 * MPP 的分段条件再推一遍等于把 HAL 的规则抄一份，登记的值与实际不符就是要报的错。 */
static int ro_enc_jobs_ok(const char *seg, int frame, int want, int got, char *why, size_t cap)
{
    if (got == want)
        return 1;
    ro_mpp_why(why, cap, "%s frame %d: MPP started %d job(s), %d expected", seg, frame, got, want);
    return 0;
}

/* 取一包输出：阻塞模式下 encode_get_packet 等到有包为止；返回 NULL 说明编码器不再
 * 输出，按调用次数上限报错。 */
static int ro_enc_get_packet(MppApi *mpi, MppCtx ctx, MppPacket *packet, int frame, char *why,
                             size_t cap)
{
    int calls = 0;

    for (;;) {
        MPP_RET ret;

        if (calls >= RO_ENC_MAX_GET_CALLS) {
            ro_mpp_why(why, cap, "frame %d: encode_get_packet gave no packet in %d calls", frame,
                       calls);
            return 1;
        }
        calls++;
        ret = mpi->encode_get_packet(ctx, packet);
        if (ret) {
            ro_mpp_why(why, cap, "frame %d: encode_get_packet returned %d", frame, (int)ret);
            return 1;
        }
        if (*packet)
            return 0;
    }
}

/* 取一个作业写过的某个寄存器的取值。作业的寄存器按偏移升序列出本作业写过的每个 32 位字
 * （写 0 的字也在里面），没有这个偏移时返回 0。开了 ROI 的帧靠它读回 HAL 交给设备的
 * `0x0300`（`roi_en` 是 bit1）与 `0x02C8`（基础块的地址）。 */
static uint32_t ro_enc_job_reg(const RoJob *job, uint32_t offset)
{
    int i;

    if (!job)
        return 0;
    for (i = 0; i < job->RegCount; i++) {
        if (job->Regs[i].Offset == offset)
            return job->Regs[i].Value;
    }
    return 0;
}

int ro_mpp_encode_segment(const RoSegment *seg, char *why, size_t cap)
{
    const RoEncSegment *enc = ro_enc_segment_of(seg);
    MppCtx ctx = NULL;
    MppApi *mpi = NULL;
    MppEncCfg cfg = NULL;
    MppBufferGroup group = NULL;
    MppBuffer frm_buf = NULL;
    MppEncRoiCtx roi = NULL;
    RK_S64 timeout = MPP_POLL_BLOCK;
    MPP_RET ret;
    int rc = 1;
    int prev_jobs;
    int i;
    int jpeg;

    if (!enc || !enc->Frame) {
        ro_mpp_why(why, cap, "%s: the segment has no encoder configuration",
                   seg ? seg->Name : "?");
        return 1;
    }
    if (enc->Frames <= 0) {
        ro_mpp_why(why, cap, "%s: no frame to encode", seg->Name);
        return 1;
    }

    jpeg = (enc->Coding == RO_CODING_MJPEG) ? 1 : 0;

    /* 捕获在这一段开始时清空，并把这一段的单元与格式交进去（与解码一路同一入口）：
     * 作业按段内的次序从 0 编号，段的作业数从 0 起算。 */
    ro_capture_reset(seg->Unit, seg->Format);

    ret = mpp_create(&ctx, &mpi);
    if (ret || !mpi) {
        ro_mpp_why(why, cap, "mpp_create returned %d with api %p", (int)ret, (void *)mpi);
        return 1;
    }

    /* 更新位要在 mpp_init 与第一次 MPP_ENC_SET_CFG 之前修好：编码器读配置时按条目
     * 自己的位判断哪一项改过。 */
    if (ro_mpp_patch_enc_cfg_flags(why, cap))
        goto DONE;

    ret = mpi->control(ctx, MPP_SET_OUTPUT_TIMEOUT, &timeout);
    if (ret) {
        ro_mpp_why(why, cap, "MPP_SET_OUTPUT_TIMEOUT(%lld) returned %d", (long long)timeout,
                   (int)ret);
        goto DONE;
    }

    ret = mpp_init(ctx, MPP_CTX_ENC, (MppCodingType)seg->Coding);
    if (ret) {
        ro_mpp_why(why, cap, "mpp_init(MPP_CTX_ENC, coding %d) returned %d", seg->Coding,
                   (int)ret);
        goto DONE;
    }

    ret = mpp_enc_cfg_init(&cfg);
    if (ret || !cfg) {
        ro_mpp_why(why, cap, "mpp_enc_cfg_init returned %d with config %p", (int)ret, (void *)cfg);
        goto DONE;
    }

    ret = mpp_buffer_group_get_internal(&group, MPP_BUFFER_TYPE_ION);
    if (ret || !group) {
        ro_mpp_why(why, cap, "mpp_buffer_group_get_internal returned %d", (int)ret);
        goto DONE;
    }

    /* 输入帧与输出包都从自己的一组缓冲里取：一组一个尺寸，换尺寸的段另取一块。 */
    ret = mpp_buffer_get(group, &frm_buf,
                         (size_t)enc->Frame[0].HorStride *
                             (size_t)enc->Frame[0].VerStride * 3u / 2u);
    if (ret || !frm_buf) {
        ro_mpp_why(why, cap, "mpp_buffer_get for the first frame (%dx%d) returned %d",
                   enc->Frame[0].HorStride, enc->Frame[0].VerStride, (int)ret);
        goto DONE;
    }

    for (i = 0; i < enc->Frames; i++) {
        const RoEncFrame *f = &enc->Frame[i];
        const RoEncFrame *p = (i > 0) ? &enc->Frame[i - 1] : NULL;
        int change_res = !p || f->Width != p->Width || f->Height != p->Height ||
                         f->HorStride != p->HorStride || f->VerStride != p->VerStride ||
                         f->Level != p->Level;
        int change_qp = !p || f->Qp != p->Qp;
        size_t need = (size_t)f->HorStride * (size_t)f->VerStride * 3u / 2u;
        MppFrame frame = NULL;
        MppPacket packet = NULL;
        void *ptr;
        int intra = 0;

        if (change_res && p) {
            /* 换尺寸要换一块缓冲：旧的一块按旧尺寸申请，装不下新的一帧。 */
            mpp_buffer_put(frm_buf);
            frm_buf = NULL;
            ret = mpp_buffer_get(group, &frm_buf, need);
            if (ret || !frm_buf) {
                ro_mpp_why(why, cap, "frame %d: mpp_buffer_get for %dx%d returned %d", i,
                           f->HorStride, f->VerStride, (int)ret);
                goto DONE;
            }
        }

        ptr = mpp_buffer_get_ptr(frm_buf);
        if (!ptr) {
            ro_mpp_why(why, cap, "frame %d: mpp_buffer_get_ptr returned NULL", i);
            goto DONE;
        }
        if (mpp_buffer_get_size(frm_buf) < need) {
            ro_mpp_why(why, cap, "frame %d: the input buffer has %lu byte(s), %lu needed", i,
                       (unsigned long)mpp_buffer_get_size(frm_buf), (unsigned long)need);
            goto DONE;
        }
        if (ro_enc_fill_frame(seg, i, ptr, need, why, cap))
            goto DONE;

        if (i == 0) {
            if (ro_enc_set_full(cfg, seg, f, why, cap) || ro_enc_apply(mpi, ctx, cfg, why, cap))
                goto DONE;
        } else if (change_res || change_qp) {
            if (change_res && ro_enc_set_res(cfg, enc, f, why, cap))
                goto DONE;
            if (change_qp && ro_enc_set_qp(cfg, enc, f->Qp, why, cap))
                goto DONE;
            if (ro_enc_apply(mpi, ctx, cfg, why, cap))
                goto DONE;
        }

        ret = mpp_frame_init(&frame);
        if (ret || !frame) {
            ro_mpp_why(why, cap, "frame %d: mpp_frame_init returned %d", i, (int)ret);
            goto DONE;
        }
        mpp_frame_set_width(frame, (RK_U32)f->Width);
        mpp_frame_set_height(frame, (RK_U32)f->Height);
        mpp_frame_set_hor_stride(frame, (RK_U32)f->HorStride);
        mpp_frame_set_ver_stride(frame, (RK_U32)f->VerStride);
        mpp_frame_set_fmt(frame, MPP_FMT_YUV420SP);
        mpp_frame_set_buffer(frame, frm_buf);
        mpp_frame_set_eos(frame, (i + 1 == enc->Frames) ? 1 : 0);

        /* 开了 ROI 的段：本帧新建一份 ROI 上下文，按段配置加区域，挂到帧的元数据上。MPP 的
         * HAL 在起任务时从元数据的 KEY_ROI_DATA2 取这份配置（H.264 的
         * hal_h264e_vepu580.c 与 HEVC 的 hal_h265e_vepu580.c 各一处），所以要在送帧之前挂好。
         * 每帧新建的理由：两帧的矩形不同，mpp_enc_roi_add_region 只加不能清，沿用上一帧的
         * 上下文会把上一帧的矩形带过来。这一帧取到包之后释放。 */
        if (enc->RoiMode != RO_ENC_ROI_NONE) {
            RoEncRoiRegion regions[RO_ENC_ROI_REGION_MAX];
            MppMeta meta;
            int count;
            int r;

            count = ro_enc_roi_regions(enc, i, regions, RO_ENC_ROI_REGION_MAX, why, cap);
            if (count < 0)
                goto DONE;

            ret = mpp_enc_roi_init(&roi, (RK_U32)f->Width, (RK_U32)f->Height,
                                   (MppCodingType)seg->Coding, count);
            if (ret || !roi) {
                ro_mpp_why(why, cap, "frame %d: mpp_enc_roi_init for %dx%d coding %d returned %d "
                           "with context %p", i, f->Width, f->Height, seg->Coding, (int)ret,
                           roi);
                goto DONE;
            }
            for (r = 0; r < count; r++) {
                RoiRegionCfg region;

                memset(&region, 0, sizeof(region));
                region.x = (RK_U16)regions[r].X;
                region.y = (RK_U16)regions[r].Y;
                region.w = (RK_U16)regions[r].W;
                region.h = (RK_U16)regions[r].H;
                region.force_intra = regions[r].ForceIntra;
                region.qp_mode = regions[r].QpMode;
                region.qp_val = regions[r].QpVal;

                ret = mpp_enc_roi_add_region(roi, &region);
                if (ret) {
                    ro_mpp_why(why, cap, "frame %d: mpp_enc_roi_add_region for region %d (%d,%d "
                               "%dx%d, mode %d, qp %d) returned %d", i, r, regions[r].X,
                               regions[r].Y, regions[r].W, regions[r].H, regions[r].QpMode,
                               regions[r].QpVal, (int)ret);
                    goto DONE;
                }
            }

            meta = mpp_frame_get_meta(frame);
            if (!meta) {
                ro_mpp_why(why, cap, "frame %d: mpp_frame_get_meta returned NULL", i);
                goto DONE;
            }
            ret = mpp_enc_roi_setup_meta(roi, meta);
            if (ret) {
                ro_mpp_why(why, cap, "frame %d: mpp_enc_roi_setup_meta with %d region(s) returned "
                           "%d", i, count, (int)ret);
                goto DONE;
            }
        }

        /* 每帧的作业数：送帧之前记下捕获里的作业数，取到包之后必须恰好加段表登记的个数
         * （H.264 与 HEVC 一段是 1，JPEG 的四段分核是 4）。 */
        prev_jobs = ro_capture_count();

        ret = mpi->encode_put_frame(ctx, frame);
        mpp_frame_deinit(&frame);
        if (ret) {
            ro_mpp_why(why, cap, "frame %d: encode_put_frame returned %d", i, (int)ret);
            goto DONE;
        }

        if (ro_enc_get_packet(mpi, ctx, &packet, i, why, cap))
            goto DONE;

        if (!ro_enc_jobs_ok(seg->Name, i, enc->JobsPerFrame, ro_capture_count() - prev_jobs, why,
                            cap)) {
            mpp_packet_deinit(&packet);
            goto DONE;
        }

        /* 帧内帧：换尺寸的帧与段内第一帧必须是 IDR（探针在这两处编 IDR）。
         *
         * JPEG 一段不判：MPP 的 MJPEG 只在四核分核那一支把帧标成帧内（
         * hal_jpege_vepu2_get_task 末尾的 task->rc_task->frm.is_intra = 1），不分图的一支
         * 从分段的判断处直接跳到 MULTI_CORE_SPLIT_DONE，跳过这一句，包的 KEY_OUTPUT_INTRA
         * 于是是 0。JPEG 只有帧内编码，两种取值都不说明两边的段落不符，这一支因此不判。 */
        if (!jpeg) {
            MppMeta meta = mpp_packet_get_meta(packet);
            RK_S32 v = 0;

            if (meta && mpp_meta_get_s32(meta, KEY_OUTPUT_INTRA, &v) == MPP_OK)
                intra = (v != 0);
            if (f->Intra && !intra) {
                ro_mpp_why(why, cap, "frame %d: MPP encoded an inter frame where the probe has a "
                           "frame-typed intra frame", i);
                mpp_packet_deinit(&packet);
                goto DONE;
            }
            if (!f->Intra && intra) {
                ro_mpp_why(why, cap, "frame %d: MPP encoded an intra frame where the probe has an "
                           "inter frame", i);
                mpp_packet_deinit(&packet);
                goto DONE;
            }
        }

        /* 开了 ROI 的帧：本作业的写表里 `0x0300` 的 bit1（`roi_en`）必须置起、`0x02C8`
         * （基础块的地址）必须非 0。HAL 只在两块配置块的缓冲够大时才置这两位（不够时只写
         * 一行 "roi base cfg buf not enough" 并仍然编码，见 docs/video/testing/reg-oracle/design.md 的"每帧的 QP 图
         * （ROI）"），设备替身对这种"没写过或写 0"的地址寄存器既不记表也不记缺，所以这里
         * 不核对时软件一侧看不出 ROI 没有生效。只核对本帧的第一个作业：H.264 与 HEVC 一段
         * 一帧一个作业，登记值不是 1 时上一处核对已经报错。不符时该段在第一个这样的帧处
         * 停下，原因只写这一次。 */
        if (enc->RoiMode != RO_ENC_ROI_NONE) {
            const RoJob *job = ro_capture_job(prev_jobs);
            uint32_t status = ro_enc_job_reg(job, 0x300u);
            uint32_t base = ro_enc_job_reg(job, 0x2C8u);

            if (!job) {
                ro_mpp_why(why, cap, "%s frame %d: no job %d in the capture", seg->Name, i,
                           prev_jobs);
                mpp_packet_deinit(&packet);
                goto DONE;
            }
            if (!(status & 0x2u) || base == 0u) {
                ro_mpp_why(why, cap, "%s frame %d: 0x0300 = 0x%08X (bit1 roi_en %s) and "
                           "0x02C8 = 0x%08X; the QP map of this frame is not in the registers",
                           seg->Name, i, status, (status & 0x2u) ? "is set" : "is clear", base);
                mpp_packet_deinit(&packet);
                goto DONE;
            }
        }

        mpp_packet_deinit(&packet);
        if (roi) {
            mpp_enc_roi_deinit(roi);
            roi = NULL;
        }
    }

    rc = 0;

DONE:
    if (roi)
        mpp_enc_roi_deinit(roi);
    if (frm_buf)
        mpp_buffer_put(frm_buf);
    if (group)
        mpp_buffer_group_put(group);
    if (cfg)
        mpp_enc_cfg_deinit(cfg);
    if (ctx)
        mpp_destroy(ctx);
    return rc;
}

/* ---- 编码配置的自测 ------------------------------------------------------------------------------------------------ */

/* 编码配置的更新位重算之后的位置：四个组首条目（rc:mode、prep:width、
 * h264:stream_type、hw:qp_row）的 32 位字两两不同。它们由 TO_CHANGE_POS 取，编码器
 * 按这四个字判断哪一组改过；落在同一个字里就会把一组的改动当成另一组。范围由
 * ro_mpp_patch_enc_cfg_flags 在抄写时逐条核对。 */
static int ro_enc_flag_offsets_ok(const KmppObjDef def, char *why, size_t cap)
{
    static const char *const k_group_first[] = { "rc:mode", "prep:width", "h264:stream_type",
                                                 "hw:qp_row" };
    int words[4];
    int i;

    for (i = 0; i < 4; i++) {
        KmppEntry *entry = NULL;

        if (kmpp_objdef_get_entry(def, k_group_first[i], &entry) || !entry) {
            ro_mpp_why(why, cap, "%s: no such entry in the encoder config", k_group_first[i]);
            return 0;
        }
        if (!entry->tbl.flag_offset) {
            ro_mpp_why(why, cap, "%s: no update flag after the patch", k_group_first[i]);
            return 0;
        }
        words[i] = (int)entry->tbl.flag_offset / 32;
        if (i) {
            int j;

            for (j = 0; j < i; j++) {
                if (words[j] == words[i]) {
                    ro_mpp_why(why, cap,
                               "%s and %s share change word %d, the encoder cannot tell the "
                               "groups apart", k_group_first[j], k_group_first[i], words[i]);
                    return 0;
                }
            }
        }
    }
    return 1;
}

/* 一份配置的往返：rc:qp_init 设 30、h264:profile 设 100，kmpp_obj_update 搬到第二份，
 * 第二份读回这两项；rc:qp_init 的更新位落在 rc 组的字里且已置起（kmpp_obj_update 把
 * 源对象的 flags 整段抄给目的对象并把源清零，两边的位是同一个）。 */
static int ro_enc_cfg_roundtrip_ok(const KmppObjDef def, char *why, size_t cap)
{
    MppEncCfg a = NULL;
    MppEncCfg b = NULL;
    KmppEntry *entry = NULL;
    MppEncCfgSet *set;
    rk_u32 *word;
    rk_u32 *header;
    rk_s32 got_qp = 0;
    rk_s32 got_profile = 0;
    int ok = 0;

    if (mpp_enc_cfg_init(&a) || !a || mpp_enc_cfg_init(&b) || !b) {
        ro_mpp_why(why, cap, "mpp_enc_cfg_init returned %p and %p", (void *)a, (void *)b);
        goto DONE;
    }
    if (mpp_enc_cfg_set_s32(a, "rc:qp_init", 30) || mpp_enc_cfg_set_s32(a, "h264:profile", 100)) {
        ro_mpp_why(why, cap, "setting rc:qp_init 30 and h264:profile 100 failed");
        goto DONE;
    }
    if (kmpp_obj_update((KmppObj)b, (KmppObj)a)) {
        ro_mpp_why(why, cap, "kmpp_obj_update returned an error");
        goto DONE;
    }
    if (mpp_enc_cfg_get_s32(b, "rc:qp_init", &got_qp) ||
        mpp_enc_cfg_get_s32(b, "h264:profile", &got_profile)) {
        ro_mpp_why(why, cap, "reading the updated config failed");
        goto DONE;
    }
    if (got_qp != 30 || got_profile != 100) {
        ro_mpp_why(why, cap, "the updated config has rc:qp_init %d and h264:profile %d, not 30 "
                             "and 100", (int)got_qp, (int)got_profile);
        goto DONE;
    }
    if (kmpp_objdef_get_entry(def, "rc:qp_init", &entry) || !entry) {
        ro_mpp_why(why, cap, "rc:qp_init: no such entry in the encoder config");
        goto DONE;
    }
    if (!entry->tbl.flag_offset) {
        ro_mpp_why(why, cap, "rc:qp_init has no update flag");
        goto DONE;
    }

    set = (MppEncCfgSet *)kmpp_obj_to_entry(b);
    word = mpp_enc_cfg_rc_change(set);
    header = (rk_u32 *)((rk_u8 *)set + ((rk_u32)entry->tbl.flag_offset & ~31u) / 8u);
    if (!word || word != header) {
        ro_mpp_why(why, cap, "the rc change word is %p, rc:qp_init's word is %p", (void *)word,
                   (void *)header);
        goto DONE;
    }
    if (!((*word >> ((rk_u32)entry->tbl.flag_offset & 31u)) & 1u)) {
        ro_mpp_why(why, cap, "the rc change word 0x%08X does not hold bit %u of rc:qp_init",
                   (unsigned)*word, (unsigned)((rk_u32)entry->tbl.flag_offset & 31u));
        goto DONE;
    }
    ok = 1;

DONE:
    if (a)
        mpp_enc_cfg_deinit(a);
    if (b)
        mpp_enc_cfg_deinit(b);
    return ok;
}

/* HEVC 一组的往返：mpp_enc_cfg 的 h265:profile 设 1（Main）、h265:level 设 hevc_176x144 的
 * 取值 60，kmpp_obj_update 搬到第二份，第二份读回这两项，h265 组的 change 字非 0。两个取值
 * 逐字取自编码探针的段表（VpcH265SegmentPlan 的 Profile，level 按编码尺寸取）。 */
static int ro_enc_h265_cfg_roundtrip_ok(const KmppObjDef def, char *why, size_t cap)
{
    MppEncCfg a = NULL;
    MppEncCfg b = NULL;
    MppEncCfgSet *set;
    rk_u32 *word;
    rk_s32 got_profile = 0;
    rk_s32 got_level = 0;
    int ok = 0;

    (void)def;

    if (mpp_enc_cfg_init(&a) || !a || mpp_enc_cfg_init(&b) || !b) {
        ro_mpp_why(why, cap, "mpp_enc_cfg_init returned %p and %p", (void *)a, (void *)b);
        goto DONE;
    }
    if (ro_enc_set(a, "h265:profile", 1, why, cap) || ro_enc_set(a, "h265:level", 60, why, cap))
        goto DONE;
    if (kmpp_obj_update((KmppObj)b, (KmppObj)a)) {
        ro_mpp_why(why, cap, "kmpp_obj_update returned an error");
        goto DONE;
    }
    if (mpp_enc_cfg_get_s32(b, "h265:profile", &got_profile) ||
        mpp_enc_cfg_get_s32(b, "h265:level", &got_level)) {
        ro_mpp_why(why, cap, "reading the updated config failed");
        goto DONE;
    }
    if (got_profile != 1 || got_level != 60) {
        ro_mpp_why(why, cap, "the updated config has h265:profile %d and h265:level %d, not 1 "
                             "and 60", (int)got_profile, (int)got_level);
        goto DONE;
    }

    set = (MppEncCfgSet *)kmpp_obj_to_entry(b);
    word = mpp_enc_cfg_h265_change(set);
    if (!word) {
        ro_mpp_why(why, cap, "the h265 group has no change word");
        goto DONE;
    }
    if (!*word) {
        ro_mpp_why(why, cap, "the h265 change word is 0 after setting profile and level");
        goto DONE;
    }
    ok = 1;

DONE:
    if (a)
        mpp_enc_cfg_deinit(a);
    if (b)
        mpp_enc_cfg_deinit(b);
    return ok;
}

/* JPEG 一组的往返：jpeg:q_factor 设 90（三段的质量），kmpp_obj_update 搬到第二份，第二份
 * 读回 90，jpeg 组的 change 字非 0。设这一项走 ro_enc_set，与驱动同一写法：
 * kmpp_obj_impl_set_* 只在现值与要设的值不同时置位。 */
static int ro_enc_jpeg_cfg_roundtrip_ok(char *why, size_t cap)
{
    MppEncCfg a = NULL;
    MppEncCfg b = NULL;
    MppEncCfgSet *set;
    rk_u32 *word;
    rk_s32 got_factor = 0;
    int ok = 0;

    if (mpp_enc_cfg_init(&a) || !a || mpp_enc_cfg_init(&b) || !b) {
        ro_mpp_why(why, cap, "mpp_enc_cfg_init returned %p and %p", (void *)a, (void *)b);
        goto DONE;
    }
    if (ro_enc_set(a, "jpeg:q_factor", RO_ENC_JPEG_WANT_QFACTOR, why, cap))
        goto DONE;
    if (kmpp_obj_update((KmppObj)b, (KmppObj)a)) {
        ro_mpp_why(why, cap, "kmpp_obj_update returned an error");
        goto DONE;
    }
    if (mpp_enc_cfg_get_s32(b, "jpeg:q_factor", &got_factor)) {
        ro_mpp_why(why, cap, "reading jpeg:q_factor of the updated config failed");
        goto DONE;
    }
    if (got_factor != RO_ENC_JPEG_WANT_QFACTOR) {
        ro_mpp_why(why, cap, "the updated config has jpeg:q_factor %d, not %d", (int)got_factor,
                   RO_ENC_JPEG_WANT_QFACTOR);
        goto DONE;
    }

    set = (MppEncCfgSet *)kmpp_obj_to_entry(b);
    word = mpp_enc_cfg_jpeg_change(set);
    if (!word) {
        ro_mpp_why(why, cap, "the jpeg group has no change word");
        goto DONE;
    }
    if (!*word) {
        ro_mpp_why(why, cap, "the jpeg change word is 0 after setting q_factor to %d",
                   RO_ENC_JPEG_WANT_QFACTOR);
        goto DONE;
    }
    ok = 1;

DONE:
    if (a)
        mpp_enc_cfg_deinit(a);
    if (b)
        mpp_enc_cfg_deinit(b);
    return ok;
}

/* 每帧作业数的核对：取段表里登记的四段分核那一段（每帧 4 个作业），合成的作业计数只加 1
 * 时必须报错，原因里带实际与登记的两个数；加 4 时通过。段表的登记值是真实值，合成的
 * 计数是设想值。 */
static int ro_enc_jobs_check_selftest(char *why, size_t cap)
{
    const RoSegment *seg = ro_segment_lookup("jpege_parts4_1920x1080");
    const RoEncSegment *enc = seg ? ro_enc_segment_of(seg) : NULL;
    char failed[256] = "";
    char passed[64] = "";

    if (!enc) {
        ro_mpp_why(why, cap, "jpege_parts4_1920x1080: no encode segment of that name");
        return 0;
    }
    if (enc->JobsPerFrame != RO_ENC_JPEG_WANT_JOBS) {
        ro_mpp_why(why, cap, "%s: the table declares %d job(s) per frame, not %d", seg->Name,
                   enc->JobsPerFrame, RO_ENC_JPEG_WANT_JOBS);
        return 0;
    }
    if (ro_enc_jobs_ok(seg->Name, 0, enc->JobsPerFrame, 1, failed, sizeof(failed))) {
        ro_mpp_why(why, cap, "%s: one job in a frame of four was accepted", seg->Name);
        return 0;
    }
    if (!strstr(failed, "1 job") || !strstr(failed, "4 expected")) {
        ro_mpp_why(why, cap, "%s: the reason \"%s\" does not name the two counts", seg->Name,
                   failed);
        return 0;
    }
    if (!ro_enc_jobs_ok(seg->Name, 0, enc->JobsPerFrame, enc->JobsPerFrame, passed, sizeof(passed))) {
        ro_mpp_why(why, cap, "%s: four jobs in a frame of four were rejected: %s", seg->Name,
                   passed);
        return 0;
    }
    return 1;
}

/* 1920×1080 的两块 ROI 配置块长度，取表规格里的两项（regoracle_tables.h 的单元 3、格式
 * 0x100 的 roi_base 与 roi_qp：本库 venc_roi.c 的 venc_roi_size 与 MPP 的 mpp_enc_roi_init
 * 两处算出的都是这两个数）。自测只核对 MPP 分到的缓冲不小于规格长度。 */
#define RO_ENC_ROI_H264_BASE_SIZE 65280u
#define RO_ENC_ROI_H264_QP_SIZE   16320u

/* QP 块的一项（每项 2 字节）：bit0～3 保留、bit4～7 区号、bit8～14 `qp_adj`（7 位有符号）、
 * bit15 `qp_adj_mode`（表见 [编码寄存器库文档](../../../docs/video/encode/h264-regs/reference.md)
 * 第 10 节）。返回 `qp_adj`，模式写进 Mode。 */
static int ro_enc_roi_qp_adj(const uint8_t *qp, int index, int *mode)
{
    RK_U16 word = 0;

    memcpy(&word, qp + (size_t)index * 2u, sizeof(word));
    *mode = (word >> 15) & 1;
    return (word >> 8) & 0x7F;
}

/* ROI 配置的生成：直接用 MPP 的 mpp_enc_roi_init 建一份 1920×1080、H.264、两个区域的上下文，
 * 加绝对段帧 1 的两个区域（先盖满全图的 30、再矩形 Q 的 22），挂到一份帧元数据上，再把 MPP
 * 交给 HAL 的那份 MppEncROICfg2 取回来核对：
 *
 * - 基础块与 QP 块的缓冲不小于表规格的 65,280 与 16,320 字节（HAL 按这两个长度判断 ROI 有
 *   效，不够时只打一行日志、照常编码）。
 * - QP 块里矩形内的一块（下标 725，即 16×16 块的 (5, 6)）是绝对 22，矩形外的一块（下标 0）
 *   是绝对 30：后加的区域盖住了先加的。
 *
 * 输入取段表的真实配置（绝对段帧 1 的矩形 80,96,112,48），不另写一份。 */
static int ro_enc_roi_gen_selftest(char *why, size_t cap)
{
    const RoSegment *seg = ro_segment_lookup("roi_h264_abs_1920x1080");
    const RoEncSegment *enc = seg ? ro_enc_segment_of(seg) : NULL;
    RoEncRoiRegion regions[RO_ENC_ROI_REGION_MAX];
    MppFrame frame = NULL;
    MppMeta meta = NULL;
    MppEncRoiCtx roi = NULL;
    MppEncROICfg2 *roi_cfg = NULL;
    const uint8_t *qp;
    char reason[192] = "";
    int inside = 0;
    int outside = 0;
    int inside_mode = 0;
    int outside_mode = 0;
    int count;
    int r;
    int ok = 0;

    if (!enc) {
        ro_mpp_why(why, cap, "roi_h264_abs_1920x1080: no encode segment of that name");
        return 0;
    }

    count = ro_enc_roi_regions(enc, 1, regions, RO_ENC_ROI_REGION_MAX, reason, sizeof(reason));
    if (count != 2) {
        ro_mpp_why(why, cap, "roi_h264_abs_1920x1080 frame 1: %d region(s), 2 expected%s%s", count,
                   reason[0] ? "; " : "", reason);
        return 0;
    }

    if (mpp_frame_init(&frame) || !frame) {
        ro_mpp_why(why, cap, "mpp_frame_init returned %p", (void *)frame);
        return 0;
    }
    meta = mpp_frame_get_meta(frame);
    if (!meta) {
        ro_mpp_why(why, cap, "mpp_frame_get_meta returned NULL");
        goto DONE;
    }

    if (mpp_enc_roi_init(&roi, 1920u, 1080u, MPP_VIDEO_CodingAVC, count) || !roi) {
        ro_mpp_why(why, cap, "mpp_enc_roi_init(1920, 1080, AVC, %d) returned %p", count,
                   (void *)roi);
        goto DONE;
    }
    for (r = 0; r < count; r++) {
        RoiRegionCfg region;

        memset(&region, 0, sizeof(region));
        region.x = (RK_U16)regions[r].X;
        region.y = (RK_U16)regions[r].Y;
        region.w = (RK_U16)regions[r].W;
        region.h = (RK_U16)regions[r].H;
        region.force_intra = regions[r].ForceIntra;
        region.qp_mode = regions[r].QpMode;
        region.qp_val = regions[r].QpVal;

        if (mpp_enc_roi_add_region(roi, &region)) {
            ro_mpp_why(why, cap, "mpp_enc_roi_add_region for region %d (%d,%d %dx%d, mode %d, qp "
                       "%d) failed", r, regions[r].X, regions[r].Y, regions[r].W, regions[r].H,
                       regions[r].QpMode, regions[r].QpVal);
            goto DONE;
        }
    }
    if (mpp_enc_roi_setup_meta(roi, meta)) {
        ro_mpp_why(why, cap, "mpp_enc_roi_setup_meta with %d region(s) failed", count);
        goto DONE;
    }

    if (mpp_meta_get_ptr(meta, KEY_ROI_DATA2, (void **)&roi_cfg) || !roi_cfg) {
        ro_mpp_why(why, cap, "the frame metadata carries no KEY_ROI_DATA2 after the setup");
        goto DONE;
    }
    if (!roi_cfg->base_cfg_buf || !roi_cfg->qp_cfg_buf) {
        ro_mpp_why(why, cap, "the ROI config has base_cfg_buf %p and qp_cfg_buf %p",
                   (void *)roi_cfg->base_cfg_buf, (void *)roi_cfg->qp_cfg_buf);
        goto DONE;
    }
    if (mpp_buffer_get_size(roi_cfg->base_cfg_buf) < RO_ENC_ROI_H264_BASE_SIZE ||
        mpp_buffer_get_size(roi_cfg->qp_cfg_buf) < RO_ENC_ROI_H264_QP_SIZE) {
        ro_mpp_why(why, cap, "the ROI buffers hold %llu and %llu byte(s), %u and %u needed",
                   (unsigned long long)mpp_buffer_get_size(roi_cfg->base_cfg_buf),
                   (unsigned long long)mpp_buffer_get_size(roi_cfg->qp_cfg_buf),
                   (unsigned)RO_ENC_ROI_H264_BASE_SIZE, (unsigned)RO_ENC_ROI_H264_QP_SIZE);
        goto DONE;
    }
    if (!roi_cfg->roi_qp_en) {
        ro_mpp_why(why, cap, "the ROI config does not enable the QP block");
        goto DONE;
    }

    qp = (const uint8_t *)mpp_buffer_get_ptr(roi_cfg->qp_cfg_buf);
    if (!qp) {
        ro_mpp_why(why, cap, "the QP block has no accessible address");
        goto DONE;
    }
    outside = ro_enc_roi_qp_adj(qp, 0, &outside_mode);
    inside = ro_enc_roi_qp_adj(qp, 725, &inside_mode);
    if (outside != 30 || outside_mode != 1) {
        ro_mpp_why(why, cap, "block (0, 0) of the QP block is qp_adj %d mode %d, expected 30 and 1",
                   outside, outside_mode);
        goto DONE;
    }
    if (inside != 22 || inside_mode != 1) {
        ro_mpp_why(why, cap, "block (5, 6) of the QP block is qp_adj %d mode %d, expected 22 and 1 "
                   "(the later region does not cover the earlier one)", inside, inside_mode);
        goto DONE;
    }
    ok = 1;

DONE:
    if (roi)
        mpp_enc_roi_deinit(roi);
    if (frame)
        mpp_frame_deinit(&frame);
    return ok;
}

int ro_mpp_enc_selftest(RoTestReport *report)
{
    char why_offsets[256] = "the recomputed update flag positions are not usable";
    char why_roundtrip[256] = "an encoder config value did not survive kmpp_obj_update";
    char why_h265[256] = "the HEVC config items did not survive kmpp_obj_update";
    char why_jpeg[256] = "the JPEG config items did not survive kmpp_obj_update";
    char why_jobs[256] = "the job count check does not report the two counts";
    char why_roi_gen[256] = "the ROI generation gives no usable config block";
    int patched;
    int offsets_ok = 1;
    int roundtrip_ok = 1;
    int h265_ok = 1;
    int jpeg_ok = 1;
    int jobs_ok;
    int roi_gen;

    jobs_ok = ro_enc_jobs_check_selftest(why_jobs, sizeof(why_jobs));

    roi_gen = ro_enc_roi_gen_selftest(why_roi_gen, sizeof(why_roi_gen));

    patched = !ro_mpp_patch_enc_cfg_flags(why_offsets, sizeof(why_offsets));
    if (patched) {
        KmppObjDef def = mpp_enc_cfg_objdef();

        offsets_ok = ro_enc_flag_offsets_ok(def, why_offsets, sizeof(why_offsets));
        roundtrip_ok = ro_enc_cfg_roundtrip_ok(def, why_roundtrip, sizeof(why_roundtrip));
        h265_ok = ro_enc_h265_cfg_roundtrip_ok(def, why_h265, sizeof(why_h265));
        jpeg_ok = ro_enc_jpeg_cfg_roundtrip_ok(why_jpeg, sizeof(why_jpeg));
    } else {
        offsets_ok = 0;
        roundtrip_ok = 0;
        h265_ok = 0;
        jpeg_ok = 0;
    }

    ro_check(report, "enc-cfg-flag-offsets", offsets_ok, why_offsets);
    ro_check(report, "enc-cfg-roundtrip", roundtrip_ok, why_roundtrip);
    ro_check(report, "enc-cfg-hevc-roundtrip", h265_ok, why_h265);
    ro_check(report, "enc-cfg-jpeg-roundtrip", jpeg_ok, why_jpeg);
    ro_check(report, "enc-jobs-per-frame", jobs_ok, why_jobs);
    ro_check(report, "enc-roi-gen-h264", roi_gen, why_roi_gen);
    return 0;
}