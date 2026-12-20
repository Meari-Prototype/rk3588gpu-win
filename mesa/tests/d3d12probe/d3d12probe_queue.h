/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_queue.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -queue 组（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具之后包含一次，不单独编译：用那里的判定与输出
 * （d12p_test）、进程用量（d12p_proc_usage）、建队列（d12p_queue_create）与子测试的
 * 公共运行器（d12p_run_group：每个适配器建一次 1_0_CORE 设备、依次运行下面的子测试表、
 * 设备被移除后换新设备）。
 *
 * 子测试：
 *   que_create     计算与复制队列各建一个，读回 GetDesc 核对类型；直接队列也建一次，
 *                  只打印返回值，不判定；
 *   que_fence_cpu  队列 Signal 后 SetEventOnCompletion 与 WaitForSingleObject 在 5 s 内
 *                  返回；CPU Signal 后 GetCompletedValue 等于信号值；
 *   que_order      两个队列经两条栅栏排序：B 队列 Wait(F1,1) 再 Signal(F2,1)，100 ms 后
 *                  F2 仍为 0；A 队列 Signal(F1,1) 后 F2 在 5 s 内到 1。计算到复制、复制到
 *                  计算两个方向各做一次，再做一次由 CPU Signal(F1) 解除；
 *   que_ts         计算队列取一次 GetTimestampFrequency，判大于 0；复制队列取不到频率时
 *                  打 SKIP 与 hr，不判，取到时也取两次校准并打印，不判；计算队列隔
 *                  100 ms 取两次 GetClockCalibration，GPU 计数差按频率折算的时长与 CPU
 *                  计数差按 QPC 频率折算的时长相差不超过 1%；
 *   que_prio       HIGH 优先级的计算队列建出；GLOBAL_REALTIME 优先级的队列也建一次，
 *                  只打印 hr，不判定；
 *   que_resident   建一个栅栏，对它 MakeResident 与 Evict，两个调用都回 S_OK 才通过；
 *   que_loop       建拆计算队列 200 次，打印前后的句柄数与私有字节数；判每次都建出，
 *                  两个差值只打印，不判增长。
 *
 * 建不成设备时七个子测试都打 SKIP 与建设备的 hr，不计入 RESULT 的 pass 与 fail：建设备
 * 失败是被测结果。开发板实测设备能建出；队列与栅栏的返回值与失败的那一步见
 * docs\d3d12\testing\probe-compute\testing.md 的开发板记录。
 *
 * 队列与栅栏只在本程序自己的设备上建拆，建完即拆；不开窗口，不绘制，不改注册表。
 */
#ifndef D12PROBE_QUEUE_H
#define D12PROBE_QUEUE_H

/* 等待队列完成的上限：5 s，等于内核 5 s 的作业超时；超时即判失败 */
#define D12P_QUEUE_WAIT_MS 5000u
/* 排序子测试里核对"等待未提前解除"的间隔 */
#define D12P_QUEUE_ORDER_MS 100u
/* que_ts 里两次取时钟校准的间隔 */
#define D12P_QUEUE_TS_MS 100u
/* que_ts 允许的相对偏差，千分之一：10 表示 1% */
#define D12P_QUEUE_TS_TOL_PERMILLE 10u
/* que_loop 建拆计算队列的次数 */
#define D12P_QUEUE_LOOP_N 200u

/* 队列类型的输出名 */
static const char *
d12p_queue_type_name(D3D12_COMMAND_LIST_TYPE type)
{
   switch (type) {
   case D3D12_COMMAND_LIST_TYPE_DIRECT:
      return "direct";
   case D3D12_COMMAND_LIST_TYPE_COMPUTE:
      return "compute";
   case D3D12_COMMAND_LIST_TYPE_COPY:
      return "copy";
   default:
      return "other";
   }
}

/* que_create：计算与复制队列各建一次并判类型；直接队列只打印 hr。返回时判定一行。 */
static void
d12p_queue_create_test(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_COMMAND_LIST_TYPE types[3] = {
      D3D12_COMMAND_LIST_TYPE_COMPUTE,
      D3D12_COMMAND_LIST_TYPE_COPY,
      D3D12_COMMAND_LIST_TYPE_DIRECT,
   };
   char why[256] = "";
   int ok = 1;

   for (unsigned i = 0; i < 3; i++) {
      ID3D12CommandQueue *q = NULL;
      D3D12_COMMAND_QUEUE_DESC got;
      const HRESULT hr = d12p_queue_create(dev, types[i], &q);
      const int made = SUCCEEDED(hr) && q != NULL;
      const int judged = (i < 2); /* 直接队列只打印 hr */

      memset(&got, 0, sizeof(got));
      if (made && judged)
         q->lpVtbl->GetDesc(q, &got);
      if (judged)
         printf("D12P-QUE a%u test=que_create type=%s hr=0x%08lx desc_type=%s priority=%d flags=0x%x "
                "node_mask=%u\n",
                idx, d12p_queue_type_name(types[i]), (unsigned long)hr,
                made ? d12p_queue_type_name(got.Type) : "-", made ? (int)got.Priority : -1,
                made ? (unsigned)got.Flags : 0u, made ? got.NodeMask : 0u);
      else
         printf("D12P-QUE a%u test=que_create type=%s hr=0x%08lx\n", idx,
                d12p_queue_type_name(types[i]), (unsigned long)hr);
      if (judged) {
         if (!made) {
            ok = 0;
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "type=%s create_hr=0x%08lx", d12p_queue_type_name(types[i]),
                        (unsigned long)hr);
         } else if (got.Type != types[i]) {
            ok = 0;
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "type=%s desc_type=%s", d12p_queue_type_name(types[i]),
                        d12p_queue_type_name(got.Type));
         }
      }
      if (q != NULL)
         q->lpVtbl->Release(q);
   }
   d12p_test("que_create", ok, ok ? "" : why);
}

/* que_fence_cpu：队列 Signal 后经事件等待，再在 CPU 上 Signal 并核对完成值。
 * 返回时判定一行。 */
static void
d12p_queue_fence_cpu(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandQueue *q = NULL;
   ID3D12Fence *f = NULL;
   HANDLE ev = NULL;
   HRESULT q_hr, f_hr = E_FAIL, signal_hr = E_FAIL, set_hr = E_FAIL, cpu_hr = E_FAIL;
   DWORD wait = WAIT_FAILED;
   UINT64 completed = 0;
   char why[256] = "";

   q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   if (SUCCEEDED(q_hr) && q != NULL)
      f_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f);
   if (SUCCEEDED(f_hr) && f != NULL) {
      ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (ev != NULL) {
         signal_hr = q->lpVtbl->Signal(q, f, 1);
         if (SUCCEEDED(signal_hr)) {
            set_hr = f->lpVtbl->SetEventOnCompletion(f, 1, ev);
            if (SUCCEEDED(set_hr))
               wait = WaitForSingleObject(ev, D12P_QUEUE_WAIT_MS);
         }
      }
      cpu_hr = f->lpVtbl->Signal(f, 2);
      if (SUCCEEDED(cpu_hr))
         completed = f->lpVtbl->GetCompletedValue(f);
   }
   printf("D12P-QUE a%u test=que_fence_cpu queue_hr=0x%08lx fence_hr=0x%08lx signal_hr=0x%08lx "
          "set_event_hr=0x%08lx wait=%lu completed=%llu cpu_signal_hr=0x%08lx\n",
          idx, (unsigned long)q_hr, (unsigned long)f_hr, (unsigned long)signal_hr, (unsigned long)set_hr,
          (unsigned long)wait, (unsigned long long)completed, (unsigned long)cpu_hr);

   if (FAILED(q_hr) || q == NULL)
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)q_hr);
   else if (FAILED(f_hr) || f == NULL)
      snprintf(why, sizeof(why), "fence_hr=0x%08lx", (unsigned long)f_hr);
   else if (ev == NULL)
      snprintf(why, sizeof(why), "CreateEvent failed");
   else if (FAILED(signal_hr))
      snprintf(why, sizeof(why), "signal_hr=0x%08lx", (unsigned long)signal_hr);
   else if (FAILED(set_hr))
      snprintf(why, sizeof(why), "set_event_hr=0x%08lx", (unsigned long)set_hr);
   else if (wait != WAIT_OBJECT_0)
      snprintf(why, sizeof(why), "wait=%lu timeout=%u ms", (unsigned long)wait, (unsigned)D12P_QUEUE_WAIT_MS);
   else if (FAILED(cpu_hr))
      snprintf(why, sizeof(why), "cpu_signal_hr=0x%08lx", (unsigned long)cpu_hr);
   else if (completed != 2)
      snprintf(why, sizeof(why), "completed=%llu want=2", (unsigned long long)completed);

   if (ev != NULL)
      CloseHandle(ev);
   if (f != NULL)
      f->lpVtbl->Release(f);
   if (q != NULL)
      q->lpVtbl->Release(q);
   d12p_test("que_fence_cpu", why[0] == '\0', why);
}

/* que_order 的一轮：B 先 Wait(F1,1) 再 Signal(F2,1)；A 或 CPU 把 F1 置 1。
 * 返回 1 = 100 ms 时 F2 仍为 0 且释放 F1 后 5 s 内到 1。 */
static int
d12p_queue_order_round(unsigned idx, ID3D12Device *dev, const char *dir, ID3D12CommandQueue *qa,
                       ID3D12CommandQueue *qb, int cpu_release, char *why, size_t whysz)
{
   ID3D12Fence *f1 = NULL;
   ID3D12Fence *f2 = NULL;
   HANDLE ev = NULL;
   HRESULT f1_hr, f2_hr = E_FAIL, wait_hr = E_FAIL, signal_hr = E_FAIL, set_hr = E_FAIL, release_hr = E_FAIL;
   DWORD wait = WAIT_FAILED;
   UINT64 early = 0, late = 0;
   int ok = 0;

   f1_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f1);
   if (SUCCEEDED(f1_hr) && f1 != NULL)
      f2_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f2);
   if (SUCCEEDED(f2_hr) && f2 != NULL) {
      ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (ev != NULL) {
         wait_hr = qb->lpVtbl->Wait(qb, f1, 1);
         if (SUCCEEDED(wait_hr))
            signal_hr = qb->lpVtbl->Signal(qb, f2, 1);
         if (SUCCEEDED(signal_hr)) {
            Sleep(D12P_QUEUE_ORDER_MS);
            early = f2->lpVtbl->GetCompletedValue(f2);
            set_hr = f2->lpVtbl->SetEventOnCompletion(f2, 1, ev);
            if (SUCCEEDED(set_hr)) {
               if (cpu_release)
                  release_hr = f1->lpVtbl->Signal(f1, 1);
               else
                  release_hr = qa->lpVtbl->Signal(qa, f1, 1);
               if (SUCCEEDED(release_hr))
                  wait = WaitForSingleObject(ev, D12P_QUEUE_WAIT_MS);
               late = f2->lpVtbl->GetCompletedValue(f2);
            }
         }
      }
   }
   printf("D12P-QUE a%u test=que_order dir=%s f1_hr=0x%08lx f2_hr=0x%08lx wait_hr=0x%08lx "
          "signal_hr=0x%08lx f2_early=%llu release_hr=0x%08lx wait=%lu f2_late=%llu\n",
          idx, dir, (unsigned long)f1_hr, (unsigned long)f2_hr, (unsigned long)wait_hr,
          (unsigned long)signal_hr, (unsigned long long)early, (unsigned long)release_hr,
          (unsigned long)wait, (unsigned long long)late);

   ok = (early == 0 && wait == WAIT_OBJECT_0 && late == 1);
   if (!ok && why[0] == '\0') {
      if (FAILED(f1_hr) || f1 == NULL)
         snprintf(why, whysz, "dir=%s f1_hr=0x%08lx", dir, (unsigned long)f1_hr);
      else if (FAILED(f2_hr) || f2 == NULL)
         snprintf(why, whysz, "dir=%s f2_hr=0x%08lx", dir, (unsigned long)f2_hr);
      else if (ev == NULL)
         snprintf(why, whysz, "dir=%s CreateEvent failed", dir);
      else if (FAILED(wait_hr))
         snprintf(why, whysz, "dir=%s wait_hr=0x%08lx", dir, (unsigned long)wait_hr);
      else if (FAILED(signal_hr))
         snprintf(why, whysz, "dir=%s signal_hr=0x%08lx", dir, (unsigned long)signal_hr);
      else if (FAILED(set_hr))
         snprintf(why, whysz, "dir=%s set_event_hr=0x%08lx", dir, (unsigned long)set_hr);
      else if (FAILED(release_hr))
         snprintf(why, whysz, "dir=%s release_hr=0x%08lx", dir, (unsigned long)release_hr);
      else if (early != 0)
         snprintf(why, whysz, "dir=%s f2_early=%llu want=0", dir, (unsigned long long)early);
      else
         snprintf(why, whysz, "dir=%s wait=%lu f2_late=%llu", dir, (unsigned long)wait,
                  (unsigned long long)late);
   }

   if (ev != NULL)
      CloseHandle(ev);
   if (f2 != NULL)
      f2->lpVtbl->Release(f2);
   if (f1 != NULL)
      f1->lpVtbl->Release(f1);
   return ok;
}

/* que_order：计算到复制、复制到计算两个方向各一轮，再由 CPU 解除一轮。
 * 返回时判定一行。 */
static void
d12p_queue_order(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandQueue *qc = NULL;
   ID3D12CommandQueue *qp = NULL;
   HRESULT c_hr, p_hr;
   char why[256] = "";
   int ok = 1;

   c_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &qc);
   p_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COPY, &qp);
   if (!SUCCEEDED(c_hr) || qc == NULL || !SUCCEEDED(p_hr) || qp == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "compute_hr=0x%08lx copy_hr=0x%08lx", (unsigned long)c_hr,
               (unsigned long)p_hr);
   } else {
      if (!d12p_queue_order_round(idx, dev, "compute_to_copy", qc, qp, 0, why, sizeof(why)))
         ok = 0;
      if (!d12p_queue_order_round(idx, dev, "copy_to_compute", qp, qc, 0, why, sizeof(why)))
         ok = 0;
      if (!d12p_queue_order_round(idx, dev, "cpu_release", qc, qp, 1, why, sizeof(why)))
         ok = 0;
   }
   if (qp != NULL)
      qp->lpVtbl->Release(qp);
   if (qc != NULL)
      qc->lpVtbl->Release(qc);
   d12p_test("que_order", ok, ok ? "" : why);
}

/* que_ts 的一个队列：取频率，隔 100 ms 取两次时钟校准，比较两段时长。
 * judged=0 的队列（复制队列）取不到频率时打一行 SKIP，不判。返回 1 = 通过或不判。 */
static int
d12p_queue_ts_one(unsigned idx, const char *name, ID3D12CommandQueue *q, int judged, char *why,
                  size_t whysz)
{
   UINT64 freq = 0, gpu1 = 0, cpu1 = 0, gpu2 = 0, cpu2 = 0;
   LARGE_INTEGER qpc_freq;
   HRESULT freq_hr, cal1_hr = E_FAIL, cal2_hr = E_FAIL;
   unsigned long long gpu_us = 0, cpu_us = 0;
   unsigned diff_permille = 0;
   int skip = 0;

   memset(&qpc_freq, 0, sizeof(qpc_freq));
   freq_hr = q->lpVtbl->GetTimestampFrequency(q, &freq);
   if (FAILED(freq_hr) || freq == 0) {
      /* 复制队列的时间戳能力（D3D12_FEATURE_D3D12_OPTIONS3 的 CopyQueueTimestampQueriesSupported）
       * 报 FALSE 时取不到，打 SKIP */
      if (!judged)
         skip = 1;
   } else {
      cal1_hr = q->lpVtbl->GetClockCalibration(q, &gpu1, &cpu1);
      Sleep(D12P_QUEUE_TS_MS);
      cal2_hr = q->lpVtbl->GetClockCalibration(q, &gpu2, &cpu2);
      QueryPerformanceFrequency(&qpc_freq);
      if (SUCCEEDED(cal1_hr) && SUCCEEDED(cal2_hr) && qpc_freq.QuadPart > 0 && gpu2 >= gpu1 &&
          cpu2 >= cpu1) {
         gpu_us = (gpu2 - gpu1) * 1000000ull / freq;
         cpu_us = (cpu2 - cpu1) * 1000000ull / (unsigned long long)qpc_freq.QuadPart;
         if (cpu_us != 0)
            diff_permille = (unsigned)((gpu_us > cpu_us ? gpu_us - cpu_us : cpu_us - gpu_us) * 1000ull /
                                       cpu_us);
      }
   }
   printf("D12P-QUE a%u test=que_ts queue=%s freq_hr=0x%08lx freq=%llu calib_hr=0x%08lx,0x%08lx "
          "gpu_delta=%llu cpu_delta=%llu qpc_freq=%lld gpu_us=%llu cpu_us=%llu diff_permille=%u "
          "skip=%d\n",
          idx, name, (unsigned long)freq_hr, (unsigned long long)freq, (unsigned long)cal1_hr,
          (unsigned long)cal2_hr, (unsigned long long)(gpu2 >= gpu1 ? gpu2 - gpu1 : 0ull),
          (unsigned long long)(cpu2 >= cpu1 ? cpu2 - cpu1 : 0ull), (long long)qpc_freq.QuadPart, gpu_us,
          cpu_us, diff_permille, skip);
   if (skip) {
      printf("TEST %-12s SKIP a%u queue=%s hr=0x%08lx\n", "que_ts", idx, name, (unsigned long)freq_hr);
      return 1;
   }
   if (!judged)
      return 1;
   if (FAILED(freq_hr) || freq == 0) {
      snprintf(why, whysz, "queue=%s freq_hr=0x%08lx freq=%llu", name, (unsigned long)freq_hr,
               (unsigned long long)freq);
      return 0;
   }
   if (FAILED(cal1_hr) || FAILED(cal2_hr)) {
      snprintf(why, whysz, "queue=%s calib_hr=0x%08lx,0x%08lx", name, (unsigned long)cal1_hr,
               (unsigned long)cal2_hr);
      return 0;
   }
   if (gpu_us == 0 || cpu_us == 0) {
      snprintf(why, whysz, "queue=%s gpu_us=%llu cpu_us=%llu", name, gpu_us, cpu_us);
      return 0;
   }
   if (diff_permille > D12P_QUEUE_TS_TOL_PERMILLE) {
      snprintf(why, whysz, "queue=%s gpu_us=%llu cpu_us=%llu diff_permille=%u", name, gpu_us, cpu_us,
               diff_permille);
      return 0;
   }
   return 1;
}

/* que_ts：计算队列判频率与校准，复制队列取不到频率时打 SKIP。返回时判定一行。 */
static void
d12p_queue_ts(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandQueue *qc = NULL;
   ID3D12CommandQueue *qp = NULL;
   HRESULT c_hr, p_hr;
   char why[256] = "";
   int ok = 1;

   c_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &qc);
   p_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COPY, &qp);
   if (!SUCCEEDED(c_hr) || qc == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "compute_hr=0x%08lx", (unsigned long)c_hr);
   } else if (!d12p_queue_ts_one(idx, "compute", qc, 1, why, sizeof(why))) {
      ok = 0;
   }
   if (SUCCEEDED(p_hr) && qp != NULL)
      d12p_queue_ts_one(idx, "copy", qp, 0, why, sizeof(why));
   else
      printf("D12P-QUE a%u test=que_ts queue=copy create_hr=0x%08lx skip=1\n", idx, (unsigned long)p_hr);
   if (qp != NULL)
      qp->lpVtbl->Release(qp);
   if (qc != NULL)
      qc->lpVtbl->Release(qc);
   d12p_test("que_ts", ok, ok ? "" : why);
}

/* que_prio：HIGH 优先级的计算队列建出即通过；GLOBAL_REALTIME 只打印 hr，不判。 */
static void
d12p_queue_prio(unsigned idx, ID3D12Device *dev)
{
   ID3D12CommandQueue *qh = NULL;
   ID3D12CommandQueue *qr = NULL;
   D3D12_COMMAND_QUEUE_DESC desc;
   HRESULT high_hr, rt_hr = E_FAIL;
   int high_prio = -1;
   char why[256] = "";

   memset(&desc, 0, sizeof(desc));
   desc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
   desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
   desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
   desc.NodeMask = 0;
   high_hr = dev->lpVtbl->CreateCommandQueue(dev, &desc, &IID_ID3D12CommandQueue, (void **)&qh);
   if (SUCCEEDED(high_hr) && qh != NULL) {
      D3D12_COMMAND_QUEUE_DESC got;
      memset(&got, 0, sizeof(got));
      qh->lpVtbl->GetDesc(qh, &got);
      high_prio = (int)got.Priority;
   }
   desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_GLOBAL_REALTIME;
   rt_hr = dev->lpVtbl->CreateCommandQueue(dev, &desc, &IID_ID3D12CommandQueue, (void **)&qr);
   printf("D12P-QUE a%u test=que_prio high_hr=0x%08lx high_desc_prio=%d realtime_hr=0x%08lx\n", idx,
          (unsigned long)high_hr, high_prio, (unsigned long)rt_hr);
   if (FAILED(high_hr) || qh == NULL)
      snprintf(why, sizeof(why), "high_hr=0x%08lx", (unsigned long)high_hr);
   if (qr != NULL)
      qr->lpVtbl->Release(qr);
   if (qh != NULL)
      qh->lpVtbl->Release(qh);
   d12p_test("que_prio", why[0] == '\0', why);
}

/* que_resident：建一个栅栏，MakeResident 与 Evict 都回 S_OK 才通过。返回时判定一行。 */
static void
d12p_queue_resident(unsigned idx, ID3D12Device *dev)
{
   ID3D12Fence *f = NULL;
   ID3D12Pageable *page = NULL;
   HRESULT f_hr, make_hr = E_FAIL, evict_hr = E_FAIL;
   char why[256] = "";

   f_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f);
   if (SUCCEEDED(f_hr) && f != NULL) {
      page = (ID3D12Pageable *)f;
      make_hr = dev->lpVtbl->MakeResident(dev, 1, &page);
      evict_hr = dev->lpVtbl->Evict(dev, 1, &page);
   }
   printf("D12P-QUE a%u test=que_resident fence_hr=0x%08lx make_hr=0x%08lx evict_hr=0x%08lx\n", idx,
          (unsigned long)f_hr, (unsigned long)make_hr, (unsigned long)evict_hr);
   if (FAILED(f_hr) || f == NULL)
      snprintf(why, sizeof(why), "fence_hr=0x%08lx", (unsigned long)f_hr);
   else if (make_hr != S_OK)
      snprintf(why, sizeof(why), "make_hr=0x%08lx", (unsigned long)make_hr);
   else if (evict_hr != S_OK)
      snprintf(why, sizeof(why), "evict_hr=0x%08lx", (unsigned long)evict_hr);
   if (f != NULL)
      f->lpVtbl->Release(f);
   d12p_test("que_resident", why[0] == '\0', why);
}

/* que_loop：建拆计算队列 200 次，打印前后的句柄数与私有字节数。两个差值只打印，
 * 不判增长；判定只看每次都建出。返回时判定一行。 */
static void
d12p_queue_loop(unsigned idx, ID3D12Device *dev)
{
   unsigned handles0 = 0, handles1 = 0;
   unsigned long long priv0 = 0, priv1 = 0;
   unsigned made = 0, failed = 0;
   unsigned long first_fail_hr = 0;
   char why[256] = "";

   d12p_proc_usage(&handles0, &priv0);
   for (unsigned i = 0; i < D12P_QUEUE_LOOP_N; i++) {
      ID3D12CommandQueue *q = NULL;
      const HRESULT hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
      if (SUCCEEDED(hr) && q != NULL) {
         made++;
         q->lpVtbl->Release(q);
      } else {
         if (failed == 0)
            first_fail_hr = (unsigned long)hr;
         failed++;
      }
   }
   d12p_proc_usage(&handles1, &priv1);
   printf("D12P-QUE a%u test=que_loop n=%u ok=%u failed=%u first_fail_hr=0x%08lx handles=%u->%u "
          "private_bytes=%llu->%llu\n",
          idx, (unsigned)D12P_QUEUE_LOOP_N, made, failed, first_fail_hr, handles0, handles1, priv0, priv1);
   if (failed != 0)
      snprintf(why, sizeof(why), "n=%u ok=%u failed=%u first_fail_hr=0x%08lx", (unsigned)D12P_QUEUE_LOOP_N,
               made, failed, first_fail_hr);
   d12p_test("que_loop", failed == 0, why);
}

/* -queue 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_queue_tests[] = {
   { "que_create", d12p_queue_create_test, NULL },
   { "que_fence_cpu", d12p_queue_fence_cpu, NULL },
   { "que_order", d12p_queue_order, NULL },
   { "que_ts", d12p_queue_ts, NULL },
   { "que_prio", d12p_queue_prio, NULL },
   { "que_resident", d12p_queue_resident, NULL },
   { "que_loop", d12p_queue_loop, NULL },
};
static const D12P_GROUP d12p_queue_group = {
   d12p_queue_tests, (unsigned)(sizeof(d12p_queue_tests) / sizeof(d12p_queue_tests[0])), NULL,
};

#endif
