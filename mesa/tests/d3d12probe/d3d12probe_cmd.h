/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_cmd.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -cmd 组（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具之后包含一次，不单独编译：用那里的判定与输出
 * （d12p_test）、进程用量（d12p_proc_usage）、缓冲与队列的建法（d12p_buffer_create、
 * d12p_queue_create）与子测试的公共运行器（d12p_run_group：每个适配器建一次 1_0_CORE
 * 设备、依次运行下面的子测试表、设备被移除后换新设备）。核心级没有直接队列，命令都在
 * 计算或复制队列上执行，列表相应用 COMPUTE 与 COPY 两类。
 *
 * 子测试：
 *   cmd_alloc      计算与复制两类各建一个命令分配器与一张命令列表，逐项判 Close 与
 *                  Reset 的 hr；列表执行之后立即复位（不等 GPU 完成，D3D12 允许；栅栏
 *                  等待只做一次，确认这次执行真的完成）；同一分配器先后给两张列表
 *                  （前一张拆掉之后再给后一张，运行时一张列表还挂在分配器上时不再把
 *                  分配器给第二张）；建拆命令列表 1000 次；
 *   cmd_copy       上传堆 1 MiB 递增图案（偏移 4*j 处的双字取 j）经 CopyBufferRegion
 *                  到默认堆、再到回读堆，计算队列执行、栅栏等待后逐字节比对；再用源
 *                  偏移 3、目的偏移 1、长度 5 拷一次；CopyResource 默认堆到回读堆整段
 *                  一次；复制队列把 1 MiB 的链再拷一次；
 *   cmd_wbi        一张列表上写 16 个 WriteBufferImmediate，DEFAULT、MARKER_IN、
 *                  MARKER_OUT 三种模式按 j%3 轮转出现（运行时对驱动不支持的 MARKER
 *                  模式按 DEFAULT 落盘，判定只看写进的值），同列表拷到回读堆读回逐个
 *                  双字比对。WriteBufferImmediate 只在 ID3D12GraphicsCommandList2 上：
 *                  分配器、队列与两个缓冲都建出、CreateCommandList 返回 E_NOINTERFACE
 *                  时打 SKIP；前面任一步失败，或建列表返回别的失败值，记失败并写出
 *                  失败的那一步与 hr（明细行 stage=setup）；
 *   cmd_barrier    三阶段都在计算队列上，共用一个分配器与一张列表：拷贝 → 默认堆的
 *                  转换屏障 COPY_DEST→COPY_SOURCE → 再拷贝的链，读回比对全图案；拆分
 *                  屏障一对（BEGIN_ONLY 与 END_ONLY，两条之间插一条与默认堆无关的
 *                  拷贝）；资源为空的 UAV 屏障一次（作用于全部 UAV 访问），之后整段
 *                  再拷出比对（默认堆偏移 64～127 仍是阶段 2 写进的内容，按该内容
 *                  比对）；
 *   cmd_ts         拷贝 16 MiB 前后各写一个时间戳（TIMESTAMP 查询堆，2 个查询），
 *                  复位列表再录 ResolveQueryData（两个、64 位、偏移 0）解析到回读堆，
 *                  读回判 t1 ≥ t0 且按 GetTimestampFrequency 折算的时长在 0～1 s；
 *                  CopyQueueTimestampQueriesSupported 为真时在复制队列用
 *                  COPY_QUEUE_TIMESTAMP 查询堆再做一遍（另建复制队列、分配器、列表、
 *                  查询堆与回读缓冲），为假打 SKIP，不计入判定；OPTIONS3 查询失败
 *                  记失败并写出 hr；
 *   cmd_ts_unwritten 新建 8 项的 TIMESTAMP 查询堆，一张列表只 EndQuery 下标 0，再
 *                  ResolveQueryData 解析 0～7 到预填 0xCD 的回读缓冲，计算队列执行；
 *                  判建出、5 s 内完成、设备没有被移除、下标 0 不是填充值；下标 1～7
 *                  仍是填充值的个数只打印（unwritten_cd）；
 *   cmd_reuse     同一张已关闭的列表执行两次（第二次不复位，D3D12 允许重复执行），
 *                  两阶段读回比对；栅栏到达后复位分配器、复位列表再录一条偏移拷贝，
 *                  执行加等待后比对；
 *   cmd_loop       分配器与命令列表建拆 200 次（每次建一个计算类分配器与一张列表，
 *                  关闭后拆），打印前后的句柄数与私有字节数；判定只看每次都建出并
 *                  关闭，两个差值只打印，不判增长。
 *
 * 建不成设备时八个子测试都打 SKIP 与建设备的 hr，不计入 RESULT 的 pass 与 fail：
 * 建设备失败是被测结果。开发板实测设备能建出；命令池各项的返回值与失败的那一步见
 * docs\d3d12\testing\probe-compute\testing.md 的开发板记录。
 * cmd_ts 复制队列那一遍的 SKIP（CopyQueueTimestampQueriesSupported 为假）同样不计入。
 *
 * 队列、分配器、列表与缓冲只在本程序自己的设备上建拆，建完即拆；不开窗口，不绘制，
 * 不改注册表。
 */
#ifndef D12PROBE_CMD_H
#define D12PROBE_CMD_H

/* cmd_copy 的缓冲大小：1 MiB */
#define D12P_CMD_COPY_BYTES (1024u * 1024u)
/* cmd_alloc 建拆命令列表的次数 */
#define D12P_CMD_LIST_LOOP_N 1000u
/* cmd_wbi 写入的双字个数，三种模式按 j%3 轮转 */
#define D12P_CMD_WBI_COUNT 16u
/* cmd_barrier 拆分屏障那一阶段：先写默认堆的 64 字节与拷到回读堆的偏移，屏障之间插
 * 入的那条拷贝（32 字节，拷到回读堆偏移 256） */
#define D12P_CMD_SPLIT_BYTES 64u
#define D12P_CMD_SPLIT_RB_OFF 64u
#define D12P_CMD_MID_BYTES 32u
#define D12P_CMD_MID_RB_OFF 256u
/* cmd_ts 拷贝的大小：16 MiB */
#define D12P_CMD_TS_BYTES (16u * 1024u * 1024u)
/* cmd_ts 解析两个时间戳的回读堆大小：2 × 8 字节 */
#define D12P_CMD_TS_RB_BYTES 32u
/* cmd_ts 允许的最大时长：1 s（折算成微秒） */
#define D12P_CMD_TS_MAX_US 1000000ull
/* cmd_ts_unwritten：查询堆的个数（只写下标 0、解析全部）与回读缓冲预填的字节 */
#define D12P_CMD_TSU_COUNT 8u
#define D12P_CMD_TSU_FILL_BYTE 0xCD
#define D12P_CMD_TSU_FILL 0xCDCDCDCDCDCDCDCDull
/* cmd_reuse 的缓冲大小：64 KiB；分配器复位后再录的那条拷贝：目的偏移 16、长度 4096 */
#define D12P_CMD_REUSE_BYTES (64u * 1024u)
#define D12P_CMD_REUSE_OFF 16u
#define D12P_CMD_REUSE_SHIFT_BYTES 4096u
/* cmd_loop 建拆分配器与列表的次数 */
#define D12P_CMD_LOOP_N 200u
/* 等待队列完成的上限：5 s，与 -queue 相同 */
#define D12P_CMD_WAIT_MS 5000u

/* 图案：偏移 4*j 处的双字取 j */
static UINT32
d12p_cmd_pattern_dword(UINT64 j)
{
   return (UINT32)j;
}

/* 图案在字节偏移 off 处的字节（小端取该双字的对应字节） */
static UINT8
d12p_cmd_pattern_byte(UINT64 off)
{
   return (UINT8)(d12p_cmd_pattern_dword(off / 4) >> (8 * (off % 4)));
}

/* cmd_wbi 写进双字 j 的值 */
static UINT32
d12p_cmd_wbi_dword(UINT64 j)
{
   return 0xa5000000u + (UINT32)j;
}

/* cmd_wbi 读回堆在字节偏移 off 处的期望字节 */
static UINT8
d12p_cmd_expect_wbi(UINT64 off)
{
   return (UINT8)(d12p_cmd_wbi_dword(off / 4) >> (8 * (off % 4)));
}

/* 拷贝链整段的期望：图案本身 */
static UINT8
d12p_cmd_expect_pattern(UINT64 off)
{
   return d12p_cmd_pattern_byte(off);
}

/* 阶段 2（偏移拷贝）回读堆前 5 字节的期望：图案字节 3～7 */
static UINT8
d12p_cmd_expect_off13(UINT64 off)
{
   return d12p_cmd_pattern_byte(off + 3);
}

/* 阶段 3（CopyResource）整段的期望：默认堆在阶段 2 之后偏移 1～5 是图案字节 3～7 */
static UINT8
d12p_cmd_expect_shifted(UINT64 off)
{
   return (off >= 1 && off < 6) ? d12p_cmd_pattern_byte(off + 2) : d12p_cmd_pattern_byte(off);
}

/* cmd_barrier 阶段 2（拆分屏障）整段的期望：偏移 64～127 是这一阶段写进默认堆的图案
 * 字节 0～63（BEGIN_ONLY 与 END_ONLY 之间拷出），偏移 256～287 是两条屏障之间插入
 * 的那条拷贝写的图案字节 0～31，其余仍是阶段 1 整段拷贝的图案 */
static UINT8
d12p_cmd_expect_split(UINT64 off)
{
   if (off >= D12P_CMD_SPLIT_RB_OFF && off < D12P_CMD_SPLIT_RB_OFF + D12P_CMD_SPLIT_BYTES)
      return d12p_cmd_pattern_byte(off - D12P_CMD_SPLIT_RB_OFF);
   if (off >= D12P_CMD_MID_RB_OFF && off < D12P_CMD_MID_RB_OFF + D12P_CMD_MID_BYTES)
      return d12p_cmd_pattern_byte(off - D12P_CMD_MID_RB_OFF);
   return d12p_cmd_pattern_byte(off);
}

/* cmd_reuse 阶段 3（分配器复位后再录）整段的期望：偏移 16～16+4095 是这条拷贝写的
 * 图案字节 0～4095，其余仍是前两阶段整段拷贝的图案 */
static UINT8
d12p_cmd_expect_reuse(UINT64 off)
{
   if (off >= D12P_CMD_REUSE_OFF && off < D12P_CMD_REUSE_OFF + D12P_CMD_REUSE_SHIFT_BYTES)
      return d12p_cmd_pattern_byte(off - D12P_CMD_REUSE_OFF);
   return d12p_cmd_pattern_byte(off);
}

/* cmd_barrier 阶段 3（UAV 屏障）整段的期望：默认堆偏移 64～127 仍是阶段 2 写进的
 * 图案字节 0～63（没有恢复），该区间按图案字节 off-64 比对，其余按图案本身比对 */
static UINT8
d12p_cmd_expect_uav(UINT64 off)
{
   if (off >= D12P_CMD_SPLIT_RB_OFF && off < D12P_CMD_SPLIT_RB_OFF + D12P_CMD_SPLIT_BYTES)
      return d12p_cmd_pattern_byte(off - D12P_CMD_SPLIT_RB_OFF);
   return d12p_cmd_pattern_byte(off);
}

/* 一次执行加栅栏等待各步的返回值，以及执行与等待两段之间持有的栅栏与事件
 * （由 d12p_cmd_run_wait 释放）。ExecuteCommandLists 返回 void，没有返回值可记。 */
typedef struct D12P_CMD_RUN {
   HRESULT fence_hr;   /* 建栅栏 */
   HRESULT signal_hr;  /* 队列 Signal */
   HRESULT set_hr;     /* SetEventOnCompletion */
   DWORD wait;         /* WaitForSingleObject 的返回值 */
   ID3D12Fence *fence; /* 执行段建出的栅栏 */
   HANDLE event;       /* 执行段建出的事件 */
} D12P_CMD_RUN;

/* 执行段：建栅栏与事件、提交一张已关闭的列表、Signal 并设完成事件；栅栏与事件
 * 存进 run，等待段由 d12p_cmd_run_wait 做。两段之间可以插入别的调用（例如 cmd_alloc
 * 在提交返回后立即复位列表）。 */
static void
d12p_cmd_execute(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12GraphicsCommandList *cl,
                 D12P_CMD_RUN *run)
{
   ID3D12Fence *f = NULL;
   HANDLE ev = NULL;
   ID3D12CommandList *lists[1]; /* 图形列表向上转型：首成员相同 */

   memset(run, 0, sizeof(*run));
   run->fence_hr = E_FAIL;
   run->signal_hr = E_FAIL;
   run->set_hr = E_FAIL;
   run->wait = WAIT_FAILED;
   run->fence_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f);
   if (SUCCEEDED(run->fence_hr) && f != NULL) {
      ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (ev != NULL) {
         lists[0] = (ID3D12CommandList *)cl;
         q->lpVtbl->ExecuteCommandLists(q, 1, lists);
         run->signal_hr = q->lpVtbl->Signal(q, f, 1);
         run->set_hr = f->lpVtbl->SetEventOnCompletion(f, 1, ev);
      }
   }
   run->fence = f;
   run->event = ev;
}

/* 等待段：等完成事件（上限 5 s），随后释放 run 持有的栅栏与事件。 */
static void
d12p_cmd_run_wait(D12P_CMD_RUN *run)
{
   if (SUCCEEDED(run->set_hr))
      run->wait = WaitForSingleObject(run->event, D12P_CMD_WAIT_MS);
   if (run->event != NULL)
      CloseHandle(run->event);
   if (run->fence != NULL)
      run->fence->lpVtbl->Release(run->fence);
   run->event = NULL;
   run->fence = NULL;
}

/* 在队列上执行一张已关闭的列表，经栅栏与事件等待完成（上限 5 s）。 */
static void
d12p_cmd_execute_wait(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12GraphicsCommandList *cl,
                      D12P_CMD_RUN *run)
{
   d12p_cmd_execute(dev, q, cl, run);
   d12p_cmd_run_wait(run);
}

/* 一次执行加等待的失败原因；全成功时写 0 字节 */
static void
d12p_cmd_run_why(const D12P_CMD_RUN *run, char *why, size_t whysz)
{
   if (FAILED(run->fence_hr))
      snprintf(why, whysz, "fence_hr=0x%08lx", (unsigned long)run->fence_hr);
   else if (FAILED(run->signal_hr))
      snprintf(why, whysz, "signal_hr=0x%08lx", (unsigned long)run->signal_hr);
   else if (FAILED(run->set_hr))
      snprintf(why, whysz, "set_event_hr=0x%08lx", (unsigned long)run->set_hr);
   else if (run->wait != WAIT_OBJECT_0)
      snprintf(why, whysz, "wait=%lu timeout=%u ms", (unsigned long)run->wait, (unsigned)D12P_CMD_WAIT_MS);
}

/* 执行加等待的失败原因带阶段前缀，写进 why（调用方保证只在 why 为空时调用） */
static void
d12p_cmd_stage_why(char *why, size_t whysz, const char *stage, const D12P_CMD_RUN *run)
{
   char buf[128];

   buf[0] = '\0';
   d12p_cmd_run_why(run, buf, sizeof(buf));
   snprintf(why, whysz, "%s %s", stage, buf);
}

/* 经映射把图案写进上传堆缓冲并解除映射。返回映射调用的结果。 */
static HRESULT
d12p_cmd_write_pattern(ID3D12Resource *up, UINT64 bytes)
{
   D3D12_RANGE read_range = { 0, 0 }; /* 只写：CPU 不会读回 */
   void *p = NULL;

   const HRESULT hr = up->lpVtbl->Map(up, 0, &read_range, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (UINT64 j = 0; j * 4 < bytes; j++)
      ((UINT32 *)p)[j] = d12p_cmd_pattern_dword(j);
   up->lpVtbl->Unmap(up, 0, NULL);
   return S_OK;
}

/* 映射读回堆缓冲，按 expected 比对 bytes 字节后解除映射。diff 写出不一致的字节数，
 * 映射失败时写 bytes（全不一致）。返回映射调用的结果。 */
static HRESULT
d12p_cmd_read_compare(ID3D12Resource *rb, UINT64 bytes, UINT8 (*expected)(UINT64), UINT64 *diff)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   void *p = NULL;

   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   *diff = bytes;
   const HRESULT hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *diff = 0;
   for (UINT64 i = 0; i < bytes; i++)
      if (((const UINT8 *)p)[i] != expected(i))
         (*diff)++;
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* 一个阶段的拷贝判定的公共尾部：关闭、执行加等待、读回比对三步的失败写进 why（why 为空
 * 时才写），返回这三步是否都过。 */
static int
d12p_cmd_round_tail(char *why, size_t whysz, const char *stage, HRESULT close_hr,
                    const D12P_CMD_RUN *run, HRESULT read_hr, UINT64 diff)
{
   if (FAILED(close_hr)) {
      if (why[0] == '\0')
         snprintf(why, whysz, "%s close_hr=0x%08lx", stage, (unsigned long)close_hr);
      return 0;
   }
   if (run->wait != WAIT_OBJECT_0) {
      if (why[0] == '\0')
         d12p_cmd_stage_why(why, whysz, stage, run);
      return 0;
   }
   if (FAILED(read_hr) || diff != 0) {
      if (why[0] == '\0')
         snprintf(why, whysz, "%s read_hr=0x%08lx diff=%llu", stage, (unsigned long)read_hr,
                  (unsigned long long)diff);
      return 0;
   }
   return 1;
}

/* cmd_alloc：命令分配器与命令列表的生命周期。返回时判定一行。 */
static void
d12p_cmd_alloc(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_COMMAND_LIST_TYPE types[2] = { D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                                     D3D12_COMMAND_LIST_TYPE_COPY };
   static const char *const type_names[2] = { "compute", "copy" };
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc[2] = { NULL, NULL };
   ID3D12GraphicsCommandList *list_a = NULL, *list_b = NULL;
   D12P_CMD_RUN run;
   char why[256] = "";
   HRESULT q_hr;
   unsigned made = 0, failed = 0;
   unsigned long first_fail_hr = 0;
   int ok = 1;

   memset(&run, 0, sizeof(run));
   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   if (FAILED(q_hr) || q == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   }

   /* 两类各一个分配器与一张列表：建列表、关闭、复位、再关闭，逐项判 hr */
   for (unsigned t = 0; t < 2; t++) {
      ID3D12GraphicsCommandList *cl = NULL;
      HRESULT a_hr = E_FAIL, c_hr = E_FAIL, close_hr = E_FAIL, reset_hr = E_FAIL, close2_hr = E_FAIL;

      if (ok) {
         a_hr = dev->lpVtbl->CreateCommandAllocator(dev, types[t], &IID_ID3D12CommandAllocator,
                                                    (void **)&alloc[t]);
         if (SUCCEEDED(a_hr) && alloc[t] != NULL) {
            c_hr = dev->lpVtbl->CreateCommandList(dev, 0, types[t], alloc[t], NULL,
                                                  &IID_ID3D12GraphicsCommandList, (void **)&cl);
            if (SUCCEEDED(c_hr) && cl != NULL) {
               close_hr = cl->lpVtbl->Close(cl);
               reset_hr = cl->lpVtbl->Reset(cl, alloc[t], NULL);
               close2_hr = SUCCEEDED(reset_hr) ? cl->lpVtbl->Close(cl) : E_FAIL;
            }
         }
      }
      printf("D12P-CMD a%u test=cmd_alloc type=%s alloc_hr=0x%08lx create_hr=0x%08lx close_hr=0x%08lx "
             "reset_hr=0x%08lx close2_hr=0x%08lx\n",
             idx, type_names[t], (unsigned long)a_hr, (unsigned long)c_hr, (unsigned long)close_hr,
             (unsigned long)reset_hr, (unsigned long)close2_hr);
      if (FAILED(a_hr) || alloc[t] == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "type=%s alloc_hr=0x%08lx", type_names[t], (unsigned long)a_hr);
      } else if (FAILED(c_hr) || cl == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "type=%s create_hr=0x%08lx", type_names[t], (unsigned long)c_hr);
      } else if (FAILED(close_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "type=%s close_hr=0x%08lx", type_names[t], (unsigned long)close_hr);
      } else if (FAILED(reset_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "type=%s reset_hr=0x%08lx", type_names[t], (unsigned long)reset_hr);
      } else if (FAILED(close2_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "type=%s close2_hr=0x%08lx", type_names[t], (unsigned long)close2_hr);
      }
      if (t == 0)
         list_a = cl;
      else if (cl != NULL)
         cl->lpVtbl->Release(cl);
   }

   /* 执行之后立即复位：复位、关闭、提交，提交返回后立即再复位，最后栅栏等待确认
    * 这次执行完成。D3D12 允许 GPU 未完成时复位列表。 */
   {
      HRESULT r_hr = E_FAIL, c_hr = E_FAIL, r2_hr = E_FAIL;

      if (ok) {
         r_hr = list_a->lpVtbl->Reset(list_a, alloc[0], NULL);
         if (SUCCEEDED(r_hr))
            c_hr = list_a->lpVtbl->Close(list_a);
         if (SUCCEEDED(c_hr)) {
            /* 提交返回后立即复位，不等 GPU 完成（D3D12 允许）；栅栏等待放在复位
             * 之后，只确认这次执行真的完成 */
            d12p_cmd_execute(dev, q, list_a, &run);
            r2_hr = list_a->lpVtbl->Reset(list_a, alloc[0], NULL);
            d12p_cmd_run_wait(&run);
         }
      }
      printf("D12P-CMD a%u test=cmd_alloc stage=exec_reset reset_hr=0x%08lx close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu reset2_hr=0x%08lx\n",
             idx, (unsigned long)r_hr, (unsigned long)c_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)r2_hr);
      if (FAILED(r_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "exec_reset reset_hr=0x%08lx", (unsigned long)r_hr);
      } else if (FAILED(c_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "exec_reset close_hr=0x%08lx", (unsigned long)c_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         if (why[0] == '\0')
            d12p_cmd_stage_why(why, sizeof(why), "exec_reset", &run);
      } else if (FAILED(r2_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "exec_reset reset2_hr=0x%08lx", (unsigned long)r2_hr);
      }
   }

   /* 同一分配器先后给两张列表：先拆 list_a（一张列表还挂在分配器上时，运行时不再把
    * 分配器给第二张），再建 list_b，新建的列表已在录制状态，先关闭再复位。 */
   {
      HRESULT b_hr = E_FAIL, b_close_hr = E_FAIL, b_reset_hr = E_FAIL, b_close2_hr = E_FAIL;

      if (ok) {
         if (list_a != NULL) {
            list_a->lpVtbl->Release(list_a);
            list_a = NULL;
         }
         b_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc[0], NULL,
                                               &IID_ID3D12GraphicsCommandList, (void **)&list_b);
         if (SUCCEEDED(b_hr) && list_b != NULL) {
            b_close_hr = list_b->lpVtbl->Close(list_b);
            b_reset_hr = SUCCEEDED(b_close_hr) ? list_b->lpVtbl->Reset(list_b, alloc[0], NULL) : E_FAIL;
            b_close2_hr = SUCCEEDED(b_reset_hr) ? list_b->lpVtbl->Close(list_b) : E_FAIL;
         }
      }
      printf("D12P-CMD a%u test=cmd_alloc stage=two_lists create_hr=0x%08lx close_hr=0x%08lx "
             "reset_hr=0x%08lx close2_hr=0x%08lx\n",
             idx, (unsigned long)b_hr, (unsigned long)b_close_hr, (unsigned long)b_reset_hr,
             (unsigned long)b_close2_hr);
      if (FAILED(b_hr) || list_b == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "two_lists create_hr=0x%08lx", (unsigned long)b_hr);
      } else if (FAILED(b_close_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "two_lists close_hr=0x%08lx", (unsigned long)b_close_hr);
      } else if (FAILED(b_reset_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "two_lists reset_hr=0x%08lx", (unsigned long)b_reset_hr);
      } else if (FAILED(b_close2_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "two_lists close2_hr=0x%08lx", (unsigned long)b_close2_hr);
      }
   }

   /* 建拆命令列表 1000 次：建、关闭、拆。前两张列表先拆，compute 分配器上不再有
    * 打开的列表。 */
   if (ok) {
      if (list_a != NULL) {
         list_a->lpVtbl->Release(list_a);
         list_a = NULL;
      }
      if (list_b != NULL) {
         list_b->lpVtbl->Release(list_b);
         list_b = NULL;
      }
      for (unsigned i = 0; i < D12P_CMD_LIST_LOOP_N; i++) {
         ID3D12GraphicsCommandList *cl = NULL;
         const HRESULT hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                                           alloc[0], NULL, &IID_ID3D12GraphicsCommandList,
                                                           (void **)&cl);
         HRESULT c_hr = E_FAIL;
         if (SUCCEEDED(hr) && cl != NULL)
            c_hr = cl->lpVtbl->Close(cl);
         if (SUCCEEDED(hr) && cl != NULL && SUCCEEDED(c_hr))
            made++;
         else {
            if (failed == 0)
               first_fail_hr = (unsigned long)(SUCCEEDED(hr) ? c_hr : hr);
            failed++;
         }
         if (cl != NULL)
            cl->lpVtbl->Release(cl);
      }
      printf("D12P-CMD a%u test=cmd_alloc n=%u ok=%u failed=%u first_fail_hr=0x%08lx\n", idx,
             (unsigned)D12P_CMD_LIST_LOOP_N, made, failed, first_fail_hr);
      if (failed != 0) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "n=%u ok=%u failed=%u first_fail_hr=0x%08lx",
                     (unsigned)D12P_CMD_LIST_LOOP_N, made, failed, first_fail_hr);
      }
   }

   d12p_test("cmd_alloc", ok, ok ? "" : why);
   if (list_b != NULL)
      list_b->lpVtbl->Release(list_b);
   if (list_a != NULL)
      list_a->lpVtbl->Release(list_a);
   if (alloc[1] != NULL)
      alloc[1]->lpVtbl->Release(alloc[1]);
   if (alloc[0] != NULL)
      alloc[0]->lpVtbl->Release(alloc[0]);
   if (q != NULL)
      q->lpVtbl->Release(q);
}

/* cmd_copy：上传堆到默认堆到回读堆的拷贝链、偏移拷贝与 CopyResource。返回时判定一行。 */
static void
d12p_cmd_copy(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandAllocator *alloc = NULL, *alloc_copy = NULL;
   ID3D12GraphicsCommandList *cl = NULL, *clp = NULL;
   ID3D12CommandQueue *qc = NULL, *qp = NULL;
   ID3D12Resource *up = NULL, *dst = NULL, *rb = NULL;
   D12P_CMD_RUN run;
   char why[256] = "";
   HRESULT a_hr, a2_hr, q_hr, q2_hr, l_hr, l2_hr, buf_hr, map_hr;
   HRESULT close1_hr = E_FAIL, close2_hr = E_FAIL, close3_hr = E_FAIL, close4_hr = E_FAIL;
   HRESULT read1_hr = E_FAIL, read2_hr = E_FAIL, read3_hr = E_FAIL, read4_hr = E_FAIL;
   UINT64 diff1 = 0, diff2 = 0, diff3 = 0, diff4 = 0;
   int ok = 1;

   memset(&run, 0, sizeof(run));
   a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                              &IID_ID3D12CommandAllocator, (void **)&alloc);
   a2_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COPY,
                                               &IID_ID3D12CommandAllocator, (void **)&alloc_copy);
   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &qc);
   q2_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COPY, &qp);
   l_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList, (void **)&cl);
   l2_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COPY, alloc_copy, NULL,
                                          &IID_ID3D12GraphicsCommandList, (void **)&clp);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_CMD_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_CMD_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &dst);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CMD_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   map_hr = SUCCEEDED(buf_hr) ? d12p_cmd_write_pattern(up, D12P_CMD_COPY_BYTES) : E_FAIL;
   printf("D12P-CMD a%u test=cmd_copy stage=setup alloc_hr=0x%08lx alloc_copy_hr=0x%08lx "
          "queue_hr=0x%08lx,0x%08lx list_hr=0x%08lx,0x%08lx buf_hr=0x%08lx map_hr=0x%08lx\n",
          idx, (unsigned long)a_hr, (unsigned long)a2_hr, (unsigned long)q_hr, (unsigned long)q2_hr,
          (unsigned long)l_hr, (unsigned long)l2_hr, (unsigned long)buf_hr, (unsigned long)map_hr);
   if (FAILED(a_hr) || alloc == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)a_hr);
   } else if (FAILED(a2_hr) || alloc_copy == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "alloc_copy_hr=0x%08lx", (unsigned long)a2_hr);
   } else if (FAILED(q_hr) || qc == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   } else if (FAILED(q2_hr) || qp == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "queue_copy_hr=0x%08lx", (unsigned long)q2_hr);
   } else if (FAILED(l_hr) || cl == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "list_hr=0x%08lx", (unsigned long)l_hr);
   } else if (FAILED(l2_hr) || clp == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "list_copy_hr=0x%08lx", (unsigned long)l2_hr);
   } else if (FAILED(buf_hr) || up == NULL || dst == NULL || rb == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)buf_hr);
   } else if (FAILED(map_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)map_hr);
   }

   /* 阶段 1（计算队列）：上传 → 默认 → 回读整段，比对全图案。列表建出时已在录制
    * 状态，直接录两条拷贝再关闭。 */
   if (ok) {
      cl->lpVtbl->CopyBufferRegion(cl, dst, 0, up, 0, D12P_CMD_COPY_BYTES);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, dst, 0, D12P_CMD_COPY_BYTES);
      close1_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, qc, cl, &run);
      read1_hr = SUCCEEDED(close1_hr)
                     ? d12p_cmd_read_compare(rb, D12P_CMD_COPY_BYTES, d12p_cmd_expect_pattern, &diff1)
                     : E_FAIL;
      printf("D12P-CMD a%u test=cmd_copy queue=compute stage=chain close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)close1_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait, (unsigned long)read1_hr, (unsigned long long)diff1);
      if (!d12p_cmd_round_tail(why, sizeof(why), "chain", close1_hr, &run, read1_hr, diff1))
         ok = 0;
   }

   /* 阶段 2（计算队列）：源偏移 3、目的偏移 1、长度 5，比对回读堆前 5 字节 */
   if (ok) {
      const HRESULT reset_hr = cl->lpVtbl->Reset(cl, alloc, NULL);
      if (SUCCEEDED(reset_hr)) {
         cl->lpVtbl->CopyBufferRegion(cl, dst, 1, up, 3, 5);
         cl->lpVtbl->CopyBufferRegion(cl, rb, 0, dst, 1, 5);
         close2_hr = cl->lpVtbl->Close(cl);
         d12p_cmd_execute_wait(dev, qc, cl, &run);
         read2_hr = SUCCEEDED(close2_hr) ? d12p_cmd_read_compare(rb, 5, d12p_cmd_expect_off13, &diff2)
                                         : E_FAIL;
      }
      printf("D12P-CMD a%u test=cmd_copy queue=compute stage=off13 reset_hr=0x%08lx close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)reset_hr, (unsigned long)close2_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read2_hr,
             (unsigned long long)diff2);
      if (FAILED(reset_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "off13 reset_hr=0x%08lx", (unsigned long)reset_hr);
      } else if (!d12p_cmd_round_tail(why, sizeof(why), "off13", close2_hr, &run,
                                      read2_hr, diff2))
         ok = 0;
   }

   /* 阶段 3（计算队列）：CopyResource 默认 → 回读整段，比对阶段 2 之后的内容 */
   if (ok) {
      const HRESULT reset_hr = cl->lpVtbl->Reset(cl, alloc, NULL);
      if (SUCCEEDED(reset_hr)) {
         cl->lpVtbl->CopyResource(cl, rb, dst);
         close3_hr = cl->lpVtbl->Close(cl);
         d12p_cmd_execute_wait(dev, qc, cl, &run);
         read3_hr = SUCCEEDED(close3_hr)
                        ? d12p_cmd_read_compare(rb, D12P_CMD_COPY_BYTES, d12p_cmd_expect_shifted, &diff3)
                        : E_FAIL;
      }
      printf("D12P-CMD a%u test=cmd_copy queue=compute stage=res reset_hr=0x%08lx close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)reset_hr, (unsigned long)close3_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read3_hr,
             (unsigned long long)diff3);
      if (FAILED(reset_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "res reset_hr=0x%08lx", (unsigned long)reset_hr);
      } else if (!d12p_cmd_round_tail(why, sizeof(why), "res", close3_hr, &run,
                                      read3_hr, diff3))
         ok = 0;
   }

   /* 阶段 4（复制队列）：复制列表与复制队列把 1 MiB 的链再拷一次，比对全图案。
    * 复制列表建出时已在录制状态，直接录两条拷贝再关闭。 */
   if (ok) {
      clp->lpVtbl->CopyBufferRegion(clp, dst, 0, up, 0, D12P_CMD_COPY_BYTES);
      clp->lpVtbl->CopyBufferRegion(clp, rb, 0, dst, 0, D12P_CMD_COPY_BYTES);
      close4_hr = clp->lpVtbl->Close(clp);
      d12p_cmd_execute_wait(dev, qp, clp, &run);
      read4_hr = SUCCEEDED(close4_hr)
                     ? d12p_cmd_read_compare(rb, D12P_CMD_COPY_BYTES, d12p_cmd_expect_pattern, &diff4)
                     : E_FAIL;
      printf("D12P-CMD a%u test=cmd_copy queue=copy stage=chain close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)close4_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait, (unsigned long)read4_hr, (unsigned long long)diff4);
      if (!d12p_cmd_round_tail(why, sizeof(why), "copy_chain", close4_hr, &run,
                               read4_hr, diff4))
         ok = 0;
   }

   d12p_test("cmd_copy", ok, ok ? "" : why);
   if (clp != NULL)
      clp->lpVtbl->Release(clp);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (alloc_copy != NULL)
      alloc_copy->lpVtbl->Release(alloc_copy);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (qp != NULL)
      qp->lpVtbl->Release(qp);
   if (qc != NULL)
      qc->lpVtbl->Release(qc);
}

/* cmd_wbi：16 个立即写入（三种模式轮转）读回比对。返回时判定一行。
 * 分配器、队列、两个缓冲与列表任一步失败记失败，原因写失败的那一步；只有前四项都
 * 建出、CreateCommandList 返回 E_NOINTERFACE 时打 SKIP。 */
static void
d12p_cmd_wbi(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12Resource *wbuf = NULL, *rb = NULL;
   ID3D12GraphicsCommandList2 *cl = NULL;
   D3D12_WRITEBUFFERIMMEDIATE_PARAMETER params[D12P_CMD_WBI_COUNT];
   D3D12_WRITEBUFFERIMMEDIATE_MODE modes[D12P_CMD_WBI_COUNT];
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 opts3;
   D12P_CMD_RUN run;
   char why[256] = "";
   char flags[16];
   HRESULT a_hr, q_hr, buf_hr, l_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   UINT64 diff = 0;
   int ok = 1;
   int skip = 0;

   memset(&run, 0, sizeof(run));
   memset(&opts3, 0, sizeof(opts3));
   /* WriteBufferImmediate 支持的模式：只打印作对照，不判定（运行时对驱动不支持的
    * MARKER 模式按 DEFAULT 落盘） */
   const int opts3_ok =
       SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &opts3,
                                                  (UINT)sizeof(opts3)));
   if (opts3_ok)
      snprintf(flags, sizeof(flags), "0x%x", (unsigned)opts3.WriteBufferImmediateSupportFlags);
   else
      strcpy(flags, "-");
   a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                              &IID_ID3D12CommandAllocator, (void **)&alloc);
   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_CMD_WBI_COUNT * 4ull, D3D12_RESOURCE_FLAG_NONE, &wbuf);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CMD_WBI_COUNT * 4ull, D3D12_RESOURCE_FLAG_NONE, &rb);
   /* WriteBufferImmediate 只在 ID3D12GraphicsCommandList2 上：直接按该 IID 建列表 */
   l_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList2, (void **)&cl);
   printf("D12P-CMD a%u test=cmd_wbi stage=setup alloc_hr=0x%08lx queue_hr=0x%08lx buf_hr=0x%08lx "
          "list2_hr=0x%08lx\n",
          idx, (unsigned long)a_hr, (unsigned long)q_hr, (unsigned long)buf_hr, (unsigned long)l_hr);
   /* 前面几步按建的次序核对，第一处失败就是原因。分配器没有建出时 CreateCommandList
    * 收到空分配器也会失败，那是分配器的失败，不是取不到接口。 */
   if (FAILED(a_hr) || alloc == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)a_hr);
   } else if (FAILED(q_hr) || q == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   } else if (FAILED(buf_hr) || wbuf == NULL || rb == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)buf_hr);
   } else if (l_hr == E_NOINTERFACE) {
      /* 前面几步都建出、只有接口取不到：这台运行时没有 ID3D12GraphicsCommandList2，
       * 整个子测试打 SKIP，不判 */
      skip = 1;
   } else if (FAILED(l_hr) || cl == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "list2_hr=0x%08lx", (unsigned long)l_hr);
   }
   if (skip || !ok) {
      if (skip)
         printf("TEST %-12s SKIP a%u hr=0x%08lx\n", "cmd_wbi", idx, (unsigned long)l_hr);
      else
         d12p_test("cmd_wbi", 0, why);
      if (cl != NULL)
         cl->lpVtbl->Release(cl);
      if (rb != NULL)
         rb->lpVtbl->Release(rb);
      if (wbuf != NULL)
         wbuf->lpVtbl->Release(wbuf);
      if (alloc != NULL)
         alloc->lpVtbl->Release(alloc);
      if (q != NULL)
         q->lpVtbl->Release(q);
      return;
   }
   {
      /* 列表建出时已在录制状态：直接录 16 个立即写入与拷贝，再关闭 */
      const D3D12_GPU_VIRTUAL_ADDRESS va = wbuf->lpVtbl->GetGPUVirtualAddress(wbuf);
      for (unsigned j = 0; j < D12P_CMD_WBI_COUNT; j++) {
         params[j].Dest = va + 4ull * j;
         params[j].Value = d12p_cmd_wbi_dword(j);
         modes[j] = (D3D12_WRITEBUFFERIMMEDIATE_MODE)(j % 3);
      }
      cl->lpVtbl->WriteBufferImmediate(cl, D12P_CMD_WBI_COUNT, params, modes);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, wbuf, 0, D12P_CMD_WBI_COUNT * 4ull);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, q, (ID3D12GraphicsCommandList *)cl, &run);
      read_hr = SUCCEEDED(close_hr)
                    ? d12p_cmd_read_compare(rb, D12P_CMD_WBI_COUNT * 4ull, d12p_cmd_expect_wbi, &diff)
                    : E_FAIL;
   }
   printf("D12P-CMD a%u test=cmd_wbi wbi_flags=%s list2_hr=0x%08lx close_hr=0x%08lx "
          "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
          idx, flags, (unsigned long)l_hr, (unsigned long)close_hr,
          (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read_hr,
          (unsigned long long)diff);
   if (FAILED(close_hr)) {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
   } else if (run.wait != WAIT_OBJECT_0) {
      ok = 0;
      if (why[0] == '\0')
         d12p_cmd_stage_why(why, sizeof(why), "exec", &run);
   } else if (FAILED(read_hr) || diff != 0) {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, sizeof(why), "read_hr=0x%08lx diff=%llu", (unsigned long)read_hr,
                  (unsigned long long)diff);
   }
   d12p_test("cmd_wbi", ok, ok ? "" : why);
   cl->lpVtbl->Release(cl);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (wbuf != NULL)
      wbuf->lpVtbl->Release(wbuf);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
}

/* cmd_barrier：转换屏障夹住的拷贝链、一对拆分屏障与资源为空的 UAV 屏障，三阶段都在
 * 计算队列上，共用一个分配器与一张列表，读回比对。返回时判定一行。 */
static void
d12p_cmd_barrier(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12Resource *up = NULL, *dst = NULL, *rb = NULL;
   D12P_CMD_RUN run;
   char why[256] = "";
   HRESULT a_hr, q_hr, l_hr, buf_hr, map_hr;
   HRESULT close1_hr = E_FAIL, close2_hr = E_FAIL, close3_hr = E_FAIL;
   HRESULT reset2_hr = E_FAIL, reset3_hr = E_FAIL;
   HRESULT read1_hr = E_FAIL, read2_hr = E_FAIL, read3_hr = E_FAIL;
   UINT64 diff1 = 0, diff2 = 0, diff3 = 0;
   int ok = 1;

   memset(&run, 0, sizeof(run));
   a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                              &IID_ID3D12CommandAllocator, (void **)&alloc);
   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   l_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList, (void **)&cl);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_CMD_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_CMD_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &dst);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CMD_COPY_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   map_hr = SUCCEEDED(buf_hr) ? d12p_cmd_write_pattern(up, D12P_CMD_COPY_BYTES) : E_FAIL;
   printf("D12P-CMD a%u test=cmd_barrier stage=setup alloc_hr=0x%08lx queue_hr=0x%08lx "
          "list_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx\n",
          idx, (unsigned long)a_hr, (unsigned long)q_hr, (unsigned long)l_hr, (unsigned long)buf_hr,
          (unsigned long)map_hr);
   if (FAILED(a_hr) || alloc == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)a_hr);
   } else if (FAILED(q_hr) || q == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   } else if (FAILED(l_hr) || cl == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "list_hr=0x%08lx", (unsigned long)l_hr);
   } else if (FAILED(buf_hr) || up == NULL || dst == NULL || rb == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)buf_hr);
   } else if (FAILED(map_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)map_hr);
   }

   /* 阶段 1：拷贝 → 转换屏障 COPY_DEST→COPY_SOURCE → 再拷贝的链，比对全图案。
    * 列表建出时已在录制状态，行里没有 reset_hr。 */
   if (ok) {
      D3D12_RESOURCE_BARRIER b;

      memset(&b, 0, sizeof(b));
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b.Transition.pResource = dst;
      b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
      b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
      b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      cl->lpVtbl->CopyBufferRegion(cl, dst, 0, up, 0, D12P_CMD_COPY_BYTES);
      cl->lpVtbl->ResourceBarrier(cl, 1, &b);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, dst, 0, D12P_CMD_COPY_BYTES);
      close1_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, q, cl, &run);
      read1_hr = SUCCEEDED(close1_hr)
                     ? d12p_cmd_read_compare(rb, D12P_CMD_COPY_BYTES, d12p_cmd_expect_pattern, &diff1)
                     : E_FAIL;
      printf("D12P-CMD a%u test=cmd_barrier stage=chain close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)close1_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read1_hr, (unsigned long long)diff1);
      if (!d12p_cmd_round_tail(why, sizeof(why), "chain", close1_hr, &run, read1_hr, diff1))
         ok = 0;
   }

   /* 阶段 2：拆分屏障一对。默认堆在阶段 1 末尾是 COPY_SOURCE，先整条转回 COPY_DEST
    * 再写 64 字节；BEGIN_ONLY 之后插一条与默认堆无关的拷贝，END_ONLY 之后把这 64
    * 字节拷出比对。 */
   if (ok) {
      D3D12_RESOURCE_BARRIER b;

      memset(&b, 0, sizeof(b));
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b.Transition.pResource = dst;
      b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
      b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
      b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      reset2_hr = cl->lpVtbl->Reset(cl, alloc, NULL);
      if (SUCCEEDED(reset2_hr)) {
         cl->lpVtbl->ResourceBarrier(cl, 1, &b);
         cl->lpVtbl->CopyBufferRegion(cl, dst, D12P_CMD_SPLIT_RB_OFF, up, 0, D12P_CMD_SPLIT_BYTES);
         b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
         b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
         b.Flags = D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY;
         cl->lpVtbl->ResourceBarrier(cl, 1, &b);
         cl->lpVtbl->CopyBufferRegion(cl, rb, D12P_CMD_MID_RB_OFF, up, 0, D12P_CMD_MID_BYTES);
         b.Flags = D3D12_RESOURCE_BARRIER_FLAG_END_ONLY;
         cl->lpVtbl->ResourceBarrier(cl, 1, &b);
         cl->lpVtbl->CopyBufferRegion(cl, rb, D12P_CMD_SPLIT_RB_OFF, dst, D12P_CMD_SPLIT_RB_OFF,
                                      D12P_CMD_SPLIT_BYTES);
         close2_hr = cl->lpVtbl->Close(cl);
         d12p_cmd_execute_wait(dev, q, cl, &run);
         read2_hr = SUCCEEDED(close2_hr)
                        ? d12p_cmd_read_compare(rb, D12P_CMD_COPY_BYTES, d12p_cmd_expect_split, &diff2)
                        : E_FAIL;
      }
      printf("D12P-CMD a%u test=cmd_barrier stage=split reset_hr=0x%08lx close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)reset2_hr, (unsigned long)close2_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait, (unsigned long)read2_hr, (unsigned long long)diff2);
      if (FAILED(reset2_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "split reset_hr=0x%08lx", (unsigned long)reset2_hr);
      } else if (!d12p_cmd_round_tail(why, sizeof(why), "split", close2_hr, &run, read2_hr, diff2))
         ok = 0;
   }

   /* 阶段 3：资源为空的 UAV 屏障一次（pResource 为空，作用于全部 UAV 访问），默认
    * 堆仍是 COPY_SOURCE，整段拷出比对；偏移 64～127 按阶段 2 写进的内容比对。 */
   if (ok) {
      D3D12_RESOURCE_BARRIER b;

      memset(&b, 0, sizeof(b));
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
      reset3_hr = cl->lpVtbl->Reset(cl, alloc, NULL);
      if (SUCCEEDED(reset3_hr)) {
         cl->lpVtbl->ResourceBarrier(cl, 1, &b);
         cl->lpVtbl->CopyBufferRegion(cl, rb, 0, dst, 0, D12P_CMD_COPY_BYTES);
         close3_hr = cl->lpVtbl->Close(cl);
         d12p_cmd_execute_wait(dev, q, cl, &run);
         read3_hr = SUCCEEDED(close3_hr)
                        ? d12p_cmd_read_compare(rb, D12P_CMD_COPY_BYTES, d12p_cmd_expect_uav, &diff3)
                        : E_FAIL;
      }
      printf("D12P-CMD a%u test=cmd_barrier stage=uav reset_hr=0x%08lx close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)reset3_hr, (unsigned long)close3_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait, (unsigned long)read3_hr, (unsigned long long)diff3);
      if (FAILED(reset3_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "uav reset_hr=0x%08lx", (unsigned long)reset3_hr);
      } else if (!d12p_cmd_round_tail(why, sizeof(why), "uav", close3_hr, &run, read3_hr, diff3))
         ok = 0;
   }

   d12p_test("cmd_barrier", ok, ok ? "" : why);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
}

/* cmd_ts 的一次：建这一次的分配器、队列、列表、查询堆与 32 字节回读缓冲，录
 * 时间戳 0 → 整段拷贝 → 时间戳 1 执行，再复位列表录 ResolveQueryData（两个、64 位、
 * 偏移 0）执行，映射读回 t0 与 t1。返回 1 = 建出、执行、频率、t1 ≥ t0 与时长不超过
 * 1 s 全过；失败原因写进 why（why 为空时才写）。 */
static int
d12p_cmd_ts_round(unsigned idx, ID3D12Device *dev, const char *name, D3D12_COMMAND_LIST_TYPE type,
                  D3D12_QUERY_HEAP_TYPE qheap_type, ID3D12Resource *up, ID3D12Resource *dst,
                  char *why, size_t whysz)
{
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12QueryHeap *qh = NULL;
   ID3D12Resource *rb = NULL;
   D3D12_QUERY_HEAP_DESC qd;
   D12P_CMD_RUN run;
   HRESULT a_hr, q_hr, l_hr, qh_hr, buf_hr;
   HRESULT close_hr = E_FAIL, r_hr = E_FAIL, close2_hr = E_FAIL;
   HRESULT freq_hr = E_FAIL, read_hr = E_FAIL;
   UINT64 t0 = 0, t1 = 0, freq = 0, delta_us = 0;
   int ok = 0;

   memset(&run, 0, sizeof(run));
   a_hr = dev->lpVtbl->CreateCommandAllocator(dev, type, &IID_ID3D12CommandAllocator, (void **)&alloc);
   q_hr = d12p_queue_create(dev, type, &q);
   l_hr = dev->lpVtbl->CreateCommandList(dev, 0, type, alloc, NULL, &IID_ID3D12GraphicsCommandList,
                                         (void **)&cl);
   memset(&qd, 0, sizeof(qd));
   qd.Type = qheap_type;
   qd.Count = 2;
   qd.NodeMask = 0;
   qh_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qh);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CMD_TS_RB_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   printf("D12P-CMD a%u test=cmd_ts queue=%s stage=setup alloc_hr=0x%08lx queue_hr=0x%08lx "
          "list_hr=0x%08lx qheap_hr=0x%08lx qheap_type=%d buf_hr=0x%08lx\n",
          idx, name, (unsigned long)a_hr, (unsigned long)q_hr, (unsigned long)l_hr,
          (unsigned long)qh_hr, (int)qheap_type, (unsigned long)buf_hr);
   if (FAILED(a_hr) || alloc == NULL) {
      if (why[0] == '\0')
         snprintf(why, whysz, "queue=%s alloc_hr=0x%08lx", name, (unsigned long)a_hr);
   } else if (FAILED(q_hr) || q == NULL) {
      if (why[0] == '\0')
         snprintf(why, whysz, "queue=%s queue_hr=0x%08lx", name, (unsigned long)q_hr);
   } else if (FAILED(l_hr) || cl == NULL) {
      if (why[0] == '\0')
         snprintf(why, whysz, "queue=%s list_hr=0x%08lx", name, (unsigned long)l_hr);
   } else if (FAILED(qh_hr) || qh == NULL) {
      if (why[0] == '\0')
         snprintf(why, whysz, "queue=%s qheap_hr=0x%08lx", name, (unsigned long)qh_hr);
   } else if (FAILED(buf_hr) || rb == NULL) {
      if (why[0] == '\0')
         snprintf(why, whysz, "queue=%s buf_hr=0x%08lx", name, (unsigned long)buf_hr);
   } else {
      /* 录制与执行：时间戳 0 → 整段拷贝 → 时间戳 1 */
      cl->lpVtbl->EndQuery(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 0);
      cl->lpVtbl->CopyBufferRegion(cl, dst, 0, up, 0, D12P_CMD_TS_BYTES);
      cl->lpVtbl->EndQuery(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 1);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, q, cl, &run);
      printf("D12P-CMD a%u test=cmd_ts queue=%s stage=copy close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu\n",
             idx, name, (unsigned long)close_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait);
      if (FAILED(close_hr)) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s close_hr=0x%08lx", name, (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         if (why[0] == '\0')
            d12p_cmd_stage_why(why, whysz, "copy", &run);
      } else {
         /* 解析阶段：复位列表后录 ResolveQueryData，执行加等待，映射读回两个计数 */
         r_hr = cl->lpVtbl->Reset(cl, alloc, NULL);
         if (SUCCEEDED(r_hr)) {
            D3D12_RANGE all = { 0, (SIZE_T)D12P_CMD_TS_RB_BYTES };
            void *p = NULL;

            cl->lpVtbl->ResolveQueryData(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, rb, 0);
            close2_hr = cl->lpVtbl->Close(cl);
            d12p_cmd_execute_wait(dev, q, cl, &run);
            if (SUCCEEDED(close2_hr) && run.wait == WAIT_OBJECT_0) {
               read_hr = rb->lpVtbl->Map(rb, 0, &all, &p);
               if (SUCCEEDED(read_hr) && p != NULL) {
                  t0 = ((const UINT64 *)p)[0];
                  t1 = ((const UINT64 *)p)[1];
                  rb->lpVtbl->Unmap(rb, 0, NULL);
                  freq_hr = q->lpVtbl->GetTimestampFrequency(q, &freq);
                  if (SUCCEEDED(freq_hr) && freq > 0 && t1 >= t0)
                     delta_us = (t1 - t0) * 1000000ull / freq;
               }
            }
         }
      }
      printf("D12P-CMD a%u test=cmd_ts queue=%s stage=resolve reset_hr=0x%08lx close_hr=0x%08lx "
             "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx t0=%llu t1=%llu freq=%llu delta_us=%llu\n",
             idx, name, (unsigned long)r_hr, (unsigned long)close2_hr, (unsigned long)run.fence_hr,
             (unsigned long)run.wait, (unsigned long)read_hr, (unsigned long long)t0,
             (unsigned long long)t1, (unsigned long long)freq, (unsigned long long)delta_us);
      if (FAILED(r_hr)) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s reset_hr=0x%08lx", name, (unsigned long)r_hr);
      } else if (FAILED(close2_hr)) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s resolve close_hr=0x%08lx", name, (unsigned long)close2_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         if (why[0] == '\0')
            d12p_cmd_stage_why(why, whysz, "resolve", &run);
      } else if (FAILED(read_hr)) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s read_hr=0x%08lx", name, (unsigned long)read_hr);
      } else if (FAILED(freq_hr) || freq == 0) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s freq_hr=0x%08lx freq=%llu", name, (unsigned long)freq_hr,
                     (unsigned long long)freq);
      } else if (t1 < t0) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s t0=%llu t1=%llu", name, (unsigned long long)t0,
                     (unsigned long long)t1);
      } else if (delta_us > D12P_CMD_TS_MAX_US) {
         if (why[0] == '\0')
            snprintf(why, whysz, "queue=%s delta_us=%llu max=%llu", name,
                     (unsigned long long)delta_us, D12P_CMD_TS_MAX_US);
      } else {
         ok = 1;
      }
   }
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (qh != NULL)
      qh->lpVtbl->Release(qh);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
   return ok;
}

/* cmd_ts：拷贝 16 MiB 前后的两个时间戳判时长；CopyQueueTimestampQueriesSupported 为
 * 真时在复制队列用 COPY_QUEUE_TIMESTAMP 查询堆再做一遍，为假打 SKIP（不计数）；
 * OPTIONS3 查询失败记失败。返回时判定一行。 */
static void
d12p_cmd_ts(unsigned idx, ID3D12Device *dev)
{
   ID3D12Resource *up = NULL, *dst = NULL;
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 opts3;
   char why[256] = "";
   HRESULT opts3_hr, buf_hr;
   int ok;

   memset(&opts3, 0, sizeof(opts3));
   /* CopyQueueTimestampQueriesSupported 在 OPTIONS3（复制队列的 COPY_QUEUE_TIMESTAMP
    * 查询堆只有该位为真时才用） */
   opts3_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &opts3,
                                               (UINT)sizeof(opts3));
   printf("D12P-CMD a%u test=cmd_ts stage=feature opt3_hr=0x%08lx copy_ts=%d\n", idx,
          (unsigned long)opts3_hr,
          SUCCEEDED(opts3_hr) ? (int)opts3.CopyQueueTimestampQueriesSupported : 0);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_CMD_TS_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_CMD_TS_BYTES, D3D12_RESOURCE_FLAG_NONE, &dst);
   if (FAILED(buf_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)buf_hr);
   } else {
      ok = d12p_cmd_ts_round(idx, dev, "compute", D3D12_COMMAND_LIST_TYPE_COMPUTE,
                             D3D12_QUERY_HEAP_TYPE_TIMESTAMP, up, dst, why, sizeof(why));
      if (FAILED(opts3_hr)) {
         /* 能力没有查到，不能当作设备不支持复制队列时间戳：记失败，不打 SKIP */
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "queue=copy opt3_hr=0x%08lx", (unsigned long)opts3_hr);
      } else if (opts3.CopyQueueTimestampQueriesSupported) {
         if (!d12p_cmd_ts_round(idx, dev, "copy", D3D12_COMMAND_LIST_TYPE_COPY,
                                D3D12_QUERY_HEAP_TYPE_COPY_QUEUE_TIMESTAMP, up, dst, why,
                                sizeof(why)))
            ok = 0;
      } else {
         printf("TEST %-12s SKIP a%u queue=copy copy_ts=0\n", "cmd_ts", idx);
      }
   }
   d12p_test("cmd_ts", ok, ok ? "" : why);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   if (up != NULL)
      up->lpVtbl->Release(up);
}

/* cmd_ts_unwritten：新建 8 项的 TIMESTAMP 查询堆，一张列表里只 EndQuery 下标 0，
 * 随后 ResolveQueryData 解析 0～7 到预先填满 0xCD 的回读缓冲，计算队列执行加等待。
 * D3D12 对从未写过的下标的结果不作规定；本项目的驱动在堆第一次被提交时整池初始化，
 * 从未写过的下标读回初始化时写下的时间戳。判定只取各实现都要满足的：建出、执行在
 * 5 s 内完成、设备没有被移除、下标 0 读回的不是填充值；下标 1～7 里仍是填充值的个数
 * 只打印（unwritten_cd=<n>），上板按模块文档核对。返回时判定一行。 */
static void
d12p_cmd_ts_unwritten(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12QueryHeap *qh = NULL;
   ID3D12Resource *rb = NULL;
   D3D12_QUERY_HEAP_DESC qd;
   D12P_CMD_RUN run;
   char why[256] = "";
   HRESULT a_hr, q_hr, l_hr, qh_hr, buf_hr, fill_hr = E_FAIL;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, removed = S_OK;
   UINT64 v[D12P_CMD_TSU_COUNT];
   unsigned unwritten_cd = 0, i;
   int ok = 0;

   memset(&run, 0, sizeof(run));
   memset(v, 0, sizeof(v));
   a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                              &IID_ID3D12CommandAllocator, (void **)&alloc);
   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   l_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList, (void **)&cl);
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
   qd.Count = D12P_CMD_TSU_COUNT;
   qd.NodeMask = 0;
   qh_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qh);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CMD_TSU_COUNT * 8u,
                               D3D12_RESOURCE_FLAG_NONE, &rb);
   if (SUCCEEDED(buf_hr) && rb != NULL) {
      void *p = NULL;

      /* 回读堆的 CPU 映射可写：先填满 0xCD，读回时区分"写过"与"没有写" */
      fill_hr = rb->lpVtbl->Map(rb, 0, NULL, &p);
      if (SUCCEEDED(fill_hr) && p != NULL) {
         memset(p, D12P_CMD_TSU_FILL_BYTE, D12P_CMD_TSU_COUNT * 8u);
         rb->lpVtbl->Unmap(rb, 0, NULL);
      }
   }
   printf("D12P-CMD a%u test=cmd_ts_unwritten stage=setup alloc_hr=0x%08lx queue_hr=0x%08lx "
          "list_hr=0x%08lx qheap_hr=0x%08lx count=%u buf_hr=0x%08lx fill_hr=0x%08lx\n",
          idx, (unsigned long)a_hr, (unsigned long)q_hr, (unsigned long)l_hr,
          (unsigned long)qh_hr, D12P_CMD_TSU_COUNT, (unsigned long)buf_hr,
          (unsigned long)fill_hr);
   if (FAILED(a_hr) || alloc == NULL) {
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)a_hr);
   } else if (FAILED(q_hr) || q == NULL) {
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   } else if (FAILED(l_hr) || cl == NULL) {
      snprintf(why, sizeof(why), "list_hr=0x%08lx", (unsigned long)l_hr);
   } else if (FAILED(qh_hr) || qh == NULL) {
      snprintf(why, sizeof(why), "qheap_hr=0x%08lx", (unsigned long)qh_hr);
   } else if (FAILED(buf_hr) || rb == NULL || FAILED(fill_hr)) {
      snprintf(why, sizeof(why), "buf_hr=0x%08lx fill_hr=0x%08lx", (unsigned long)buf_hr,
               (unsigned long)fill_hr);
   } else {
      D3D12_RANGE all = { 0, (SIZE_T)(D12P_CMD_TSU_COUNT * 8u) };
      void *p = NULL;

      cl->lpVtbl->EndQuery(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 0);
      cl->lpVtbl->ResolveQueryData(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 0, D12P_CMD_TSU_COUNT,
                                   rb, 0);
      close_hr = cl->lpVtbl->Close(cl);
      if (SUCCEEDED(close_hr)) {
         d12p_cmd_execute_wait(dev, q, cl, &run);
         if (run.wait == WAIT_OBJECT_0) {
            read_hr = rb->lpVtbl->Map(rb, 0, &all, &p);
            if (SUCCEEDED(read_hr) && p != NULL) {
               memcpy(v, p, sizeof(v));
               rb->lpVtbl->Unmap(rb, 0, NULL);
            }
         }
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      for (i = 1; i < D12P_CMD_TSU_COUNT; i++) {
         if (v[i] == D12P_CMD_TSU_FILL)
            unwritten_cd++;
      }
      printf("D12P-CMD a%u test=cmd_ts_unwritten stage=resolve close_hr=0x%08lx fence_hr=0x%08lx "
             "wait=%lu read_hr=0x%08lx removed=0x%08lx t0=%llu t1=%llu t7=%llu unwritten_cd=%u\n",
             idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read_hr, (unsigned long)removed, (unsigned long long)v[0],
             (unsigned long long)v[1], (unsigned long long)v[D12P_CMD_TSU_COUNT - 1],
             unwritten_cd);
      if (FAILED(close_hr)) {
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      } else if (run.wait != WAIT_OBJECT_0) {
         d12p_cmd_stage_why(why, sizeof(why), "resolve", &run);
      } else if (FAILED(read_hr)) {
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
      } else if (removed != S_OK) {
         snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
      } else if (v[0] == D12P_CMD_TSU_FILL) {
         snprintf(why, sizeof(why), "t0 still the fill value 0x%016llx",
                  (unsigned long long)D12P_CMD_TSU_FILL);
      } else {
         ok = 1;
      }
   }
   d12p_test("cmd_ts_unwritten", ok, ok ? "" : why);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (qh != NULL)
      qh->lpVtbl->Release(qh);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
}

/* cmd_reuse：同一张已关闭的列表执行两次，栅栏到达后复位分配器再录一条偏移拷贝。
 * 三阶段读回比对。返回时判定一行。 */
static void
d12p_cmd_reuse(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12Resource *up = NULL, *rb = NULL;
   D12P_CMD_RUN run;
   char why[256] = "";
   HRESULT a_hr, q_hr, l_hr, buf_hr, map_hr;
   HRESULT close1_hr = E_FAIL, alloc_reset_hr = E_FAIL, reset3_hr = E_FAIL, close3_hr = E_FAIL;
   HRESULT read1_hr = E_FAIL, read2_hr = E_FAIL, read3_hr = E_FAIL;
   UINT64 diff1 = 0, diff2 = 0, diff3 = 0;
   int ok = 1;

   memset(&run, 0, sizeof(run));
   a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                              &IID_ID3D12CommandAllocator, (void **)&alloc);
   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   l_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList, (void **)&cl);
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_CMD_REUSE_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
   if (SUCCEEDED(buf_hr))
      buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CMD_REUSE_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   map_hr = SUCCEEDED(buf_hr) ? d12p_cmd_write_pattern(up, D12P_CMD_REUSE_BYTES) : E_FAIL;
   printf("D12P-CMD a%u test=cmd_reuse stage=setup alloc_hr=0x%08lx queue_hr=0x%08lx "
          "list_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx\n",
          idx, (unsigned long)a_hr, (unsigned long)q_hr, (unsigned long)l_hr, (unsigned long)buf_hr,
          (unsigned long)map_hr);
   if (FAILED(a_hr) || alloc == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)a_hr);
   } else if (FAILED(q_hr) || q == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   } else if (FAILED(l_hr) || cl == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "list_hr=0x%08lx", (unsigned long)l_hr);
   } else if (FAILED(buf_hr) || up == NULL || rb == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)buf_hr);
   } else if (FAILED(map_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)map_hr);
   }

   /* 阶段 1：录整段拷贝、关闭、执行加等待，比对全图案 */
   if (ok) {
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, up, 0, D12P_CMD_REUSE_BYTES);
      close1_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, q, cl, &run);
      read1_hr = SUCCEEDED(close1_hr)
                     ? d12p_cmd_read_compare(rb, D12P_CMD_REUSE_BYTES, d12p_cmd_expect_pattern, &diff1)
                     : E_FAIL;
      printf("D12P-CMD a%u test=cmd_reuse stage=exec1 close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
             "read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)close1_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
             (unsigned long)read1_hr, (unsigned long long)diff1);
      if (!d12p_cmd_round_tail(why, sizeof(why), "exec1", close1_hr, &run, read1_hr, diff1))
         ok = 0;
   }

   /* 阶段 2：同一张已关闭的列表再执行一次（不复位，D3D12 允许重复执行），比对全图案 */
   if (ok) {
      d12p_cmd_execute_wait(dev, q, cl, &run);
      read2_hr = d12p_cmd_read_compare(rb, D12P_CMD_REUSE_BYTES, d12p_cmd_expect_pattern, &diff2);
      printf("D12P-CMD a%u test=cmd_reuse stage=exec2 fence_hr=0x%08lx wait=%lu read_hr=0x%08lx "
             "diff=%llu\n",
             idx, (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read2_hr,
             (unsigned long long)diff2);
      if (run.wait != WAIT_OBJECT_0) {
         ok = 0;
         if (why[0] == '\0')
            d12p_cmd_stage_why(why, sizeof(why), "exec2", &run);
      } else if (FAILED(read2_hr) || diff2 != 0) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "exec2 read_hr=0x%08lx diff=%llu", (unsigned long)read2_hr,
                     (unsigned long long)diff2);
      }
   }

   /* 阶段 3：栅栏已到达，复位分配器再复位列表，录目的偏移 16、长度 4096 的拷贝，
    * 执行加等待后比对整段 */
   if (ok) {
      alloc_reset_hr = alloc->lpVtbl->Reset(alloc);
      if (SUCCEEDED(alloc_reset_hr))
         reset3_hr = cl->lpVtbl->Reset(cl, alloc, NULL);
      if (SUCCEEDED(reset3_hr)) {
         cl->lpVtbl->CopyBufferRegion(cl, rb, D12P_CMD_REUSE_OFF, up, 0, D12P_CMD_REUSE_SHIFT_BYTES);
         close3_hr = cl->lpVtbl->Close(cl);
         d12p_cmd_execute_wait(dev, q, cl, &run);
         read3_hr = SUCCEEDED(close3_hr)
                        ? d12p_cmd_read_compare(rb, D12P_CMD_REUSE_BYTES, d12p_cmd_expect_reuse, &diff3)
                        : E_FAIL;
      }
      printf("D12P-CMD a%u test=cmd_reuse stage=realloc alloc_reset_hr=0x%08lx reset_hr=0x%08lx "
             "close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx diff=%llu\n",
             idx, (unsigned long)alloc_reset_hr, (unsigned long)reset3_hr, (unsigned long)close3_hr,
             (unsigned long)run.fence_hr, (unsigned long)run.wait, (unsigned long)read3_hr,
             (unsigned long long)diff3);
      if (FAILED(alloc_reset_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "realloc alloc_reset_hr=0x%08lx", (unsigned long)alloc_reset_hr);
      } else if (FAILED(reset3_hr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "realloc reset_hr=0x%08lx", (unsigned long)reset3_hr);
      } else if (!d12p_cmd_round_tail(why, sizeof(why), "realloc", close3_hr, &run, read3_hr, diff3))
         ok = 0;
   }

   d12p_test("cmd_reuse", ok, ok ? "" : why);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
}

/* cmd_loop：分配器与命令列表建拆 200 次，打印前后的句柄数与私有字节数。判定只看
 * 每次都建出并关闭；两个差值只打印，不判增长。返回时判定一行。 */
static void
d12p_cmd_loop(unsigned idx, ID3D12Device *dev)
{
   unsigned handles0 = 0, handles1 = 0;
   unsigned long long priv0 = 0, priv1 = 0;
   unsigned made = 0, failed = 0;
   unsigned long first_fail_hr = 0;
   char why[256] = "";

   d12p_proc_usage(&handles0, &priv0);
   for (unsigned i = 0; i < D12P_CMD_LOOP_N; i++) {
      ID3D12CommandAllocator *alloc = NULL;
      ID3D12GraphicsCommandList *cl = NULL;
      const HRESULT a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                                               &IID_ID3D12CommandAllocator,
                                                               (void **)&alloc);
      HRESULT c_hr = E_FAIL, close_hr = E_FAIL;

      if (SUCCEEDED(a_hr) && alloc != NULL)
         c_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                               &IID_ID3D12GraphicsCommandList, (void **)&cl);
      if (SUCCEEDED(c_hr) && cl != NULL)
         close_hr = cl->lpVtbl->Close(cl);
      if (SUCCEEDED(a_hr) && alloc != NULL && SUCCEEDED(c_hr) && cl != NULL && SUCCEEDED(close_hr)) {
         made++;
      } else {
         if (failed == 0) {
            if (FAILED(a_hr))
               first_fail_hr = (unsigned long)a_hr;
            else if (FAILED(c_hr))
               first_fail_hr = (unsigned long)c_hr;
            else
               first_fail_hr = (unsigned long)close_hr;
         }
         failed++;
      }
      if (cl != NULL)
         cl->lpVtbl->Release(cl);
      if (alloc != NULL)
         alloc->lpVtbl->Release(alloc);
   }
   d12p_proc_usage(&handles1, &priv1);
   printf("D12P-CMD a%u test=cmd_loop n=%u ok=%u failed=%u first_fail_hr=0x%08lx handles=%u->%u "
          "private_bytes=%llu->%llu\n",
          idx, (unsigned)D12P_CMD_LOOP_N, made, failed, first_fail_hr, handles0, handles1, priv0,
          priv1);
   if (failed != 0)
      snprintf(why, sizeof(why), "n=%u ok=%u failed=%u first_fail_hr=0x%08lx",
               (unsigned)D12P_CMD_LOOP_N, made, failed, first_fail_hr);
   d12p_test("cmd_loop", failed == 0, why);
}

/* -cmd 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_cmd_tests[] = {
   { "cmd_alloc", d12p_cmd_alloc, NULL },
   { "cmd_copy", d12p_cmd_copy, NULL },
   { "cmd_wbi", d12p_cmd_wbi, NULL },
   { "cmd_barrier", d12p_cmd_barrier, NULL },
   { "cmd_ts", d12p_cmd_ts, NULL },
   { "cmd_ts_unwritten", d12p_cmd_ts_unwritten, NULL },
   { "cmd_reuse", d12p_cmd_reuse, NULL },
   { "cmd_loop", d12p_cmd_loop, NULL },
};
static const D12P_GROUP d12p_cmd_group = {
   d12p_cmd_tests, (unsigned)(sizeof(d12p_cmd_tests) / sizeof(d12p_cmd_tests[0])), NULL,
};

#endif
