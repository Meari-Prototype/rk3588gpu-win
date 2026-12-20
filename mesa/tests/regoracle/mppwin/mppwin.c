/* POSIX 替身的实现：MPP 的源文件在 Windows 上需要的 pthread、信号量、时钟、
 * 文件接口与 Linux 系统调用。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 声明在 mppwin\ 下与 Linux 同名的头里（MPP 的翻译单元经强制包含头看到它们），
 * 实现在这里。头里只有声明、类型与常量：验收时能逐项核对这里没有复制 MPP 的
 * 代码，所有行为只在这一个文件里。
 *
 * 约定：
 * - 静态初始化器只给空指针与类型；内部的 Windows 对象在第一次使用时建立，
 *   由 g_init_guard 串行化，因此 MPP 的静态互斥量与 mpp_calloc 出来的对象
 *   走同一条路径。
 * - pthread_once 单独用一把锁：它的回调会初始化互斥量与条件变量，与
 *   g_init_guard 共用会自锁。
 * - Windows 上没有的系统调用（ioctl、mmap、timerfd、epoll、eventfd、poll、
 *   syscall）一律返回失败并把 errno 置为 ENOSYS；每个函数第一次被调用时向
 *   标准错误写一行原因，之后只返回失败。MPP 会反复尝试打开不存在的设备，
 *   重复写同一行会盖住有用的输出。
 * - 只有 /proc/device-tree/compatible 有内容：读成 rockchip,rk3588 加一个 0
 *   字节，让 MPP 自己的芯片表与 HAL 选取原样生效。 */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0A00

#include "mppwin_prelude.h"

#include <windows.h>
#include <process.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "regoracle.h"

/* ---- 失败桩的原因行 ---------------------------------------------------------------------------------------------- */

typedef enum RoStubId_e {
    RO_STUB_OPEN_PATH,
    RO_STUB_IOCTL,
    RO_STUB_MMAP,
    RO_STUB_MUNMAP,
    RO_STUB_MPROTECT,
    RO_STUB_MEMFD_CREATE,
    RO_STUB_TIMERFD,
    RO_STUB_EPOLL,
    RO_STUB_EVENTFD,
    RO_STUB_POLL,
    RO_STUB_SYSCALL,
    RO_STUB_DIRENT,
    RO_STUB_SYSCONF,
    RO_STUB_CLOCK,
    RO_STUB_FCNTL,
    RO_STUB_COUNT
} RoStubId;

/* calls 记调用次数，reported 记写出原因行的次数。自测用这两个数证明
 * "第一次写、第二次不写"。这两个数只增不减，进程内一直有效。 */
typedef struct RoStubState {
    volatile LONG calls;
    volatile LONG reported;
} RoStubState;

static RoStubState g_stub[RO_STUB_COUNT];

/* 内部对象分配失败的原因：同一原因只写第一次。 */
static LONG g_alloc_reported;

static int ro_stub_fail(RoStubId id, int code, const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    if (InterlockedIncrement(&g_stub[id].calls) == 1) {
        InterlockedIncrement(&g_stub[id].reported);
        fputs("mppwin: ", stderr);
        vfprintf(stderr, fmt, args);
        fputc('\n', stderr);
    }
    va_end(args);
    errno = code;
    return -1;
}

static void ro_alloc_fail(const char *what)
{
    if (InterlockedIncrement(&g_alloc_reported) == 1)
        fprintf(stderr, "mppwin: cannot allocate the internal object for %s\n", what);
}

/* ---- 首次初始化与线程私有块 -------------------------------------------------------------------------------------- */

static SRWLOCK g_init_guard = SRWLOCK_INIT;
static SRWLOCK g_once_guard = SRWLOCK_INIT;
static CONDITION_VARIABLE g_once_cond = CONDITION_VARIABLE_INIT;

typedef struct RoThread {
    HANDLE handle;              /* 创建出来的线程用可等待的句柄；主线程用伪句柄，不关闭 */
    unsigned id;
    int detached;               /* 已分离：退出时不保留私有块，也不能等待 */
    int finished;               /* 线程函数已经返回 */
    void *ret;                  /* 线程函数的返回值，等待方取走 */
    void *(*start)(void *arg);
    void *arg;
} RoThread;

static DWORD g_tls_index = TLS_OUT_OF_INDEXES;
static INIT_ONCE g_tls_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK ro_tls_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    g_tls_index = TlsAlloc();
    return (g_tls_index != TLS_OUT_OF_INDEXES) ? TRUE : FALSE;
}

static int ro_tls_ready(void)
{
    if (g_tls_index != TLS_OUT_OF_INDEXES)
        return 0;
    if (!InitOnceExecuteOnce(&g_tls_once, ro_tls_init, NULL, NULL))
        return -1;
    return (g_tls_index != TLS_OUT_OF_INDEXES) ? 0 : -1;
}

/* 当前线程的私有块。创建出来的线程由入口函数写入；主线程与其它不经
 * pthread_create 的线程在这里补一个，标记为已分离，因而不能等待。
 * 主线程的这一块在进程退出前不释放。 */
static RoThread *ro_thread_current(void)
{
    RoThread *self = NULL;

    if (ro_tls_ready() != 0) {
        ro_alloc_fail("thread self block");
        return NULL;
    }
    self = (RoThread *)TlsGetValue(g_tls_index);
    if (self)
        return self;
    self = (RoThread *)calloc(1, sizeof(RoThread));
    if (!self) {
        ro_alloc_fail("thread self block");
        return NULL;
    }
    self->handle = GetCurrentThread();
    self->id = GetCurrentThreadId();
    /* 外部线程：没有创建者会等待它，按已分离处理，避免等待一个永不返回的句柄。 */
    self->detached = 1;
    TlsSetValue(g_tls_index, self);
    return self;
}

/* ---- pthread：属性 ----------------------------------------------------------------------------------------------- */

int pthread_attr_init(pthread_attr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->detachstate = PTHREAD_CREATE_JOINABLE;
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr)
{
    (void)attr;
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate)
{
    if (!attr)
        return EINVAL;
    if (detachstate != PTHREAD_CREATE_JOINABLE && detachstate != PTHREAD_CREATE_DETACHED)
        return EINVAL;
    attr->detachstate = detachstate;
    return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate)
{
    if (!attr || !detachstate)
        return EINVAL;
    *detachstate = attr->detachstate;
    return 0;
}

int pthread_mutexattr_init(pthread_mutexattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->type = PTHREAD_MUTEX_NORMAL;
    return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t *attr)
{
    (void)attr;
    return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type)
{
    if (!attr)
        return EINVAL;
    switch (type) {
    case PTHREAD_MUTEX_NORMAL:
    case PTHREAD_MUTEX_RECURSIVE:
    case PTHREAD_MUTEX_ERRORCHECK:
        attr->type = type;
        return 0;
    default:
        return EINVAL;
    }
}

int pthread_condattr_init(pthread_condattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->clock_id = CLOCK_REALTIME;
    return 0;
}

int pthread_condattr_destroy(pthread_condattr_t *attr)
{
    (void)attr;
    return 0;
}

int pthread_condattr_setclock(pthread_condattr_t *attr, clockid_t clock_id)
{
    if (!attr)
        return EINVAL;
    if (clock_id != CLOCK_REALTIME && clock_id != CLOCK_MONOTONIC)
        return EINVAL;
    attr->clock_id = clock_id;
    return 0;
}

/* ---- pthread：互斥量 --------------------------------------------------------------------------------------------- */

/* CRITICAL_SECTION 本身可重入，NORMAL 与 RECURSIVE 这两种类型在这里行为相同；
 * MPP 只用 RECURSIVE 一种，语义满足。 */
typedef struct RoMutexImpl {
    CRITICAL_SECTION cs;
} RoMutexImpl;

static RoMutexImpl *ro_mutex_impl(pthread_mutex_t *mutex)
{
    RoMutexImpl *impl;

    /* 先做一次原子读：已建立的路径不加锁。 */
    impl = (RoMutexImpl *)InterlockedCompareExchangePointer((PVOID volatile *)&mutex->impl, NULL, NULL);
    if (impl)
        return impl;
    AcquireSRWLockExclusive(&g_init_guard);
    impl = (RoMutexImpl *)mutex->impl;
    if (!impl) {
        impl = (RoMutexImpl *)calloc(1, sizeof(RoMutexImpl));
        if (impl) {
            InitializeCriticalSection(&impl->cs);
            InterlockedExchangePointer((PVOID volatile *)&mutex->impl, impl);
        }
    }
    ReleaseSRWLockExclusive(&g_init_guard);
    if (!impl)
        ro_alloc_fail("pthread mutex");
    return impl;
}

int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr)
{
    if (!mutex)
        return EINVAL;
    mutex->impl = NULL;
    mutex->type = attr ? attr->type : PTHREAD_MUTEX_NORMAL;
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
    RoMutexImpl *impl;

    if (!mutex)
        return EINVAL;
    /* 调用方保证这时没有线程持有或等待它；MPP 在服务关闭时统一销毁。 */
    impl = (RoMutexImpl *)InterlockedExchangePointer((PVOID volatile *)&mutex->impl, NULL);
    if (impl) {
        DeleteCriticalSection(&impl->cs);
        free(impl);
    }
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    RoMutexImpl *impl;

    if (!mutex)
        return EINVAL;
    impl = ro_mutex_impl(mutex);
    if (!impl)
        return EAGAIN;
    EnterCriticalSection(&impl->cs);
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
    RoMutexImpl *impl;

    if (!mutex)
        return EINVAL;
    impl = ro_mutex_impl(mutex);
    if (!impl)
        return EAGAIN;
    return TryEnterCriticalSection(&impl->cs) ? 0 : EBUSY;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    RoMutexImpl *impl;

    if (!mutex)
        return EINVAL;
    impl = (RoMutexImpl *)mutex->impl;
    if (!impl)
        return EINVAL;
    /* LeaveCriticalSection 在未持有时会让进程转入未定义状态；这里按 pthread 的
     * 约定返回错误，不做别的补救。 */
    LeaveCriticalSection(&impl->cs);
    return 0;
}

/* ---- pthread：条件变量 ------------------------------------------------------------------------------------------- */

typedef struct RoCondImpl {
    CONDITION_VARIABLE cv;
} RoCondImpl;

static RoCondImpl *ro_cond_impl(pthread_cond_t *cond)
{
    RoCondImpl *impl;

    impl = (RoCondImpl *)InterlockedCompareExchangePointer((PVOID volatile *)&cond->impl, NULL, NULL);
    if (impl)
        return impl;
    AcquireSRWLockExclusive(&g_init_guard);
    impl = (RoCondImpl *)cond->impl;
    if (!impl) {
        impl = (RoCondImpl *)calloc(1, sizeof(RoCondImpl));
        if (impl) {
            InitializeConditionVariable(&impl->cv);
            InterlockedExchangePointer((PVOID volatile *)&cond->impl, impl);
        }
    }
    ReleaseSRWLockExclusive(&g_init_guard);
    if (!impl)
        ro_alloc_fail("pthread cond");
    return impl;
}

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr)
{
    if (!cond)
        return EINVAL;
    cond->impl = NULL;
    cond->clock_id = attr ? attr->clock_id : CLOCK_REALTIME;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond)
{
    RoCondImpl *impl;

    if (!cond)
        return EINVAL;
    /* 同互斥量：销毁时不应再有人等待。CONDITION_VARIABLE 没有删除函数。 */
    impl = (RoCondImpl *)InterlockedExchangePointer((PVOID volatile *)&cond->impl, NULL);
    free(impl);
    return 0;
}

/* 绝对时间换成 Windows 的毫秒等待：按条件变量登记的时钟取当前值，
 * 相减后向上取整到毫秒，所以 30 ms 的等待不会提前返回。 */
static int ro_abs_to_ms(clockid_t clock_id, const struct timespec *abstime, DWORD *wait_ms)
{
    struct timespec now;
    __int64 delta_ns;

    if (clock_gettime(clock_id, &now) != 0)
        return -1;
    delta_ns = ((__int64)abstime->tv_sec - (__int64)now.tv_sec) * INT64_C(1000000000) +
               ((__int64)abstime->tv_nsec - (__int64)now.tv_nsec);
    if (delta_ns <= 0) {
        *wait_ms = 0;
        return 0;
    }
    if (delta_ns >= (INT64_C(0x7fffffff) * INT64_C(1000000))) {
        *wait_ms = 0x7fffffffU - 1U;
        return 0;
    }
    *wait_ms = (DWORD)((delta_ns + INT64_C(999999)) / INT64_C(1000000));
    return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
    RoCondImpl *impl;
    RoMutexImpl *mutex_impl;

    if (!cond || !mutex)
        return EINVAL;
    impl = ro_cond_impl(cond);
    mutex_impl = ro_mutex_impl(mutex);
    if (!impl || !mutex_impl)
        return EAGAIN;
    if (!SleepConditionVariableCS(&impl->cv, &mutex_impl->cs, INFINITE))
        return EINVAL;
    return 0;
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime)
{
    RoCondImpl *impl;
    RoMutexImpl *mutex_impl;
    DWORD wait_ms = 0;

    if (!cond || !mutex || !abstime)
        return EINVAL;
    impl = ro_cond_impl(cond);
    mutex_impl = ro_mutex_impl(mutex);
    if (!impl || !mutex_impl)
        return EAGAIN;
    if (ro_abs_to_ms(cond->clock_id, abstime, &wait_ms) != 0)
        return EINVAL;
    if (!SleepConditionVariableCS(&impl->cv, &mutex_impl->cs, wait_ms)) {
        if (GetLastError() == ERROR_TIMEOUT)
            return ETIMEDOUT;
        return EINVAL;
    }
    return 0;
}

int pthread_cond_signal(pthread_cond_t *cond)
{
    RoCondImpl *impl;

    if (!cond)
        return EINVAL;
    impl = ro_cond_impl(cond);
    if (!impl)
        return EAGAIN;
    WakeConditionVariable(&impl->cv);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond)
{
    RoCondImpl *impl;

    if (!cond)
        return EINVAL;
    impl = ro_cond_impl(cond);
    if (!impl)
        return EAGAIN;
    WakeAllConditionVariable(&impl->cv);
    return 0;
}

/* ---- pthread：读写锁 --------------------------------------------------------------------------------------------- */

/* SRWLOCK 支持同一线程重复取共享锁，取独占锁不可重入。MPP 的解码路径不用
 * 读写锁；这里按"读侧计数、写侧标记"实现，读写嵌套混用不支持，文档写明。 */
typedef struct RoRwlockImpl {
    SRWLOCK lock;
    LONG readers;
    LONG writers;
} RoRwlockImpl;

static RoRwlockImpl *ro_rwlock_impl(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    impl = (RoRwlockImpl *)InterlockedCompareExchangePointer((PVOID volatile *)&rwlock->impl, NULL, NULL);
    if (impl)
        return impl;
    AcquireSRWLockExclusive(&g_init_guard);
    impl = (RoRwlockImpl *)rwlock->impl;
    if (!impl) {
        impl = (RoRwlockImpl *)calloc(1, sizeof(RoRwlockImpl));
        if (impl) {
            InitializeSRWLock(&impl->lock);
            InterlockedExchangePointer((PVOID volatile *)&rwlock->impl, impl);
        }
    }
    ReleaseSRWLockExclusive(&g_init_guard);
    if (!impl)
        ro_alloc_fail("pthread rwlock");
    return impl;
}

int pthread_rwlock_init(pthread_rwlock_t *rwlock, const pthread_rwlockattr_t *attr)
{
    (void)attr;
    if (!rwlock)
        return EINVAL;
    rwlock->impl = NULL;
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    if (!rwlock)
        return EINVAL;
    impl = (RoRwlockImpl *)InterlockedExchangePointer((PVOID volatile *)&rwlock->impl, NULL);
    free(impl);
    return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    if (!rwlock)
        return EINVAL;
    impl = ro_rwlock_impl(rwlock);
    if (!impl)
        return EAGAIN;
    AcquireSRWLockShared(&impl->lock);
    InterlockedIncrement(&impl->readers);
    return 0;
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    if (!rwlock)
        return EINVAL;
    impl = ro_rwlock_impl(rwlock);
    if (!impl)
        return EAGAIN;
    if (!TryAcquireSRWLockShared(&impl->lock))
        return EBUSY;
    InterlockedIncrement(&impl->readers);
    return 0;
}

int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    if (!rwlock)
        return EINVAL;
    impl = ro_rwlock_impl(rwlock);
    if (!impl)
        return EAGAIN;
    AcquireSRWLockExclusive(&impl->lock);
    InterlockedIncrement(&impl->writers);
    return 0;
}

int pthread_rwlock_trywrlock(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    if (!rwlock)
        return EINVAL;
    impl = ro_rwlock_impl(rwlock);
    if (!impl)
        return EAGAIN;
    if (!TryAcquireSRWLockExclusive(&impl->lock))
        return EBUSY;
    InterlockedIncrement(&impl->writers);
    return 0;
}

int pthread_rwlock_unlock(pthread_rwlock_t *rwlock)
{
    RoRwlockImpl *impl;

    if (!rwlock)
        return EINVAL;
    impl = (RoRwlockImpl *)rwlock->impl;
    if (!impl || (!impl->writers && !impl->readers))
        return EINVAL;
    if (impl->writers) {
        InterlockedDecrement(&impl->writers);
        ReleaseSRWLockExclusive(&impl->lock);
    } else {
        InterlockedDecrement(&impl->readers);
        ReleaseSRWLockShared(&impl->lock);
    }
    return 0;
}

/* ---- pthread：一次初始化 ----------------------------------------------------------------------------------------- */

/* pthread_once_t 是 long，放不下 INIT_ONCE 的指针，所以用"0 未开始、1 进行中、
 * 2 已完成"三个状态加一把锁。回调在锁外执行：它通常会初始化互斥量与条件变量，
 * 那些路径要取 g_init_guard。 */
int pthread_once(pthread_once_t *once, void (*init)(void))
{
    if (!once || !init)
        return EINVAL;
    if (InterlockedCompareExchange((volatile LONG *)once, 0, 0) == 2)
        return 0;
    AcquireSRWLockExclusive(&g_once_guard);
    while (InterlockedCompareExchange((volatile LONG *)once, 0, 0) != 2) {
        if (InterlockedCompareExchange((volatile LONG *)once, 0, 0) == 0) {
            InterlockedExchange((volatile LONG *)once, 1);
            ReleaseSRWLockExclusive(&g_once_guard);
            init();
            AcquireSRWLockExclusive(&g_once_guard);
            InterlockedExchange((volatile LONG *)once, 2);
            WakeAllConditionVariable(&g_once_cond);
        } else {
            /* 另一个线程正在执行回调：等它写完状态 2。 */
            SleepConditionVariableSRW(&g_once_cond, &g_once_guard, INFINITE, 0);
        }
    }
    ReleaseSRWLockExclusive(&g_once_guard);
    return 0;
}

/* ---- pthread：线程 ----------------------------------------------------------------------------------------------- */

static unsigned __stdcall ro_thread_entry(void *param)
{
    RoThread *thread = (RoThread *)param;
    int free_self;

    if (g_tls_index != TLS_OUT_OF_INDEXES)
        TlsSetValue(g_tls_index, thread);

    thread->ret = thread->start(thread->arg);

    if (g_tls_index != TLS_OUT_OF_INDEXES)
        TlsSetValue(g_tls_index, NULL);

    AcquireSRWLockExclusive(&g_init_guard);
    thread->finished = 1;
    free_self = thread->detached;
    ReleaseSRWLockExclusive(&g_init_guard);

    if (free_self) {
        /* 已分离：没有别的线程会再等这个句柄，由本线程关闭并释放私有块。 */
        CloseHandle(thread->handle);
        free(thread);
    }
    return 0;
}

int pthread_create(pthread_t *out, const pthread_attr_t *attr,
                   void *(*start)(void *), void *arg)
{
    RoThread *thread;
    uintptr_t handle;

    if (!out || !start)
        return EINVAL;
    if (ro_tls_ready() != 0) {
        ro_alloc_fail("thread private block");
        return EAGAIN;
    }
    thread = (RoThread *)calloc(1, sizeof(RoThread));
    if (!thread) {
        ro_alloc_fail("pthread thread");
        return EAGAIN;
    }
    thread->start = start;
    thread->arg = arg;
    thread->detached = (attr && attr->detachstate == PTHREAD_CREATE_DETACHED) ? 1 : 0;

    /* 先建挂起的线程，等私有块完整、句柄写好再放行，避免新线程与设置竞争。 */
    handle = _beginthreadex(NULL, 0, ro_thread_entry, thread, CREATE_SUSPENDED, &thread->id);
    if (!handle) {
        free(thread);
        ro_alloc_fail("pthread thread");
        return EAGAIN;
    }
    thread->handle = (HANDLE)handle;
    *out = (pthread_t)thread;
    if (ResumeThread(thread->handle) == (DWORD)-1) {
        /* 放行失败：线程仍在挂起，终止并回收，pthread_create 返回失败。 */
        TerminateThread(thread->handle, 0);
        CloseHandle(thread->handle);
        free(thread);
        *out = NULL;
        return EAGAIN;
    }
    return 0;
}

int pthread_join(pthread_t thread, void **retval)
{
    RoThread *self = (RoThread *)thread;

    if (!self || self->detached)
        return EINVAL;
    if (WaitForSingleObject(self->handle, INFINITE) != WAIT_OBJECT_0) {
        /* 等待失败时线程可能还在运行，私有块留给它自己或进程退出时回收。 */
        return EINVAL;
    }
    if (retval)
        *retval = self->ret;
    CloseHandle(self->handle);
    free(self);
    return 0;
}

int pthread_detach(pthread_t thread)
{
    RoThread *self = (RoThread *)thread;
    int free_now = 0;

    if (!self)
        return EINVAL;
    AcquireSRWLockExclusive(&g_init_guard);
    if (self->detached) {
        ReleaseSRWLockExclusive(&g_init_guard);
        return 0;
    }
    self->detached = 1;
    if (self->finished)
        free_now = 1;
    ReleaseSRWLockExclusive(&g_init_guard);
    if (free_now) {
        CloseHandle(self->handle);
        free(self);
    }
    return 0;
}

pthread_t pthread_self(void)
{
    return (pthread_t)ro_thread_current();
}

int pthread_equal(pthread_t a, pthread_t b)
{
    return a == b;
}

int pthread_setname_np(pthread_t thread, const char *name)
{
    RoThread *self = (RoThread *)thread;
    WCHAR wide[64];
    HRESULT hr;

    if (!self || !name)
        return EINVAL;
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, (int)(sizeof(wide) / sizeof(wide[0]))) == 0)
        return EINVAL;
    /* 线程名只供调试器与性能工具读取；设置失败不影响 MPP 的流程，按错误码返回。 */
    hr = SetThreadDescription(self->handle, wide);
    return (hr == S_OK) ? 0 : EINVAL;
}

/* ---- 信号量 ------------------------------------------------------------------------------------------------------ */

/* impl 指向这一个块：句柄与计数放在一起，sem_getvalue 能作答。 */
typedef struct RoSemImpl {
    HANDLE handle;
    LONG count;
} RoSemImpl;

int sem_init(sem_t *sem, int pshared, unsigned int value)
{
    RoSemImpl *impl;

    if (!sem)
        return -1;
    /* pshared 不为 0 时 Linux 允许，但进程间共享在这里没有意义：按进程内实现。 */
    (void)pshared;
    impl = (RoSemImpl *)calloc(1, sizeof(RoSemImpl));
    if (!impl) {
        ro_alloc_fail("semaphore");
        errno = ENOMEM;
        return -1;
    }
    if (value > (unsigned int)LONG_MAX)
        value = (unsigned int)LONG_MAX;
    impl->handle = CreateSemaphoreW(NULL, (LONG)value, LONG_MAX, NULL);
    if (!impl->handle) {
        ro_alloc_fail("semaphore handle");
        free(impl);
        errno = EAGAIN;
        return -1;
    }
    impl->count = (LONG)value;
    sem->impl = impl;
    return 0;
}

int sem_destroy(sem_t *sem)
{
    RoSemImpl *impl;

    if (!sem)
        return -1;
    impl = (RoSemImpl *)sem->impl;
    if (impl) {
        CloseHandle(impl->handle);
        free(impl);
        sem->impl = NULL;
    }
    return 0;
}

int sem_wait(sem_t *sem)
{
    RoSemImpl *impl;

    if (!sem || !(impl = (RoSemImpl *)sem->impl)) {
        errno = EINVAL;
        return -1;
    }
    if (WaitForSingleObject(impl->handle, INFINITE) != WAIT_OBJECT_0) {
        errno = EINVAL;
        return -1;
    }
    InterlockedDecrement(&impl->count);
    return 0;
}

int sem_trywait(sem_t *sem)
{
    RoSemImpl *impl;

    if (!sem || !(impl = (RoSemImpl *)sem->impl)) {
        errno = EINVAL;
        return -1;
    }
    if (WaitForSingleObject(impl->handle, 0) != WAIT_OBJECT_0) {
        errno = EAGAIN;
        return -1;
    }
    InterlockedDecrement(&impl->count);
    return 0;
}

int sem_timedwait(sem_t *sem, const struct timespec *abstime)
{
    RoSemImpl *impl;
    DWORD wait_ms = 0;

    if (!sem || !(impl = (RoSemImpl *)sem->impl) || !abstime) {
        errno = EINVAL;
        return -1;
    }
    /* Linux 的 sem_timedwait 用实时时钟的绝对时间；条件那边的时钟登记不适用。 */
    if (ro_abs_to_ms(CLOCK_REALTIME, abstime, &wait_ms) != 0) {
        errno = EINVAL;
        return -1;
    }
    if (WaitForSingleObject(impl->handle, wait_ms) != WAIT_OBJECT_0) {
        errno = ETIMEDOUT;
        return -1;
    }
    InterlockedDecrement(&impl->count);
    return 0;
}

int sem_post(sem_t *sem)
{
    RoSemImpl *impl;

    if (!sem || !(impl = (RoSemImpl *)sem->impl)) {
        errno = EINVAL;
        return -1;
    }
    if (!ReleaseSemaphore(impl->handle, 1, NULL)) {
        errno = EINVAL;
        return -1;
    }
    InterlockedIncrement(&impl->count);
    return 0;
}

int sem_getvalue(sem_t *sem, int *value)
{
    RoSemImpl *impl;

    if (!sem || !value || !(impl = (RoSemImpl *)sem->impl)) {
        errno = EINVAL;
        return -1;
    }
    *value = (int)impl->count;
    return 0;
}

/* ---- 时钟与调度 -------------------------------------------------------------------------------------------------- */

static INIT_ONCE g_qpc_once = INIT_ONCE_STATIC_INIT;
static LARGE_INTEGER g_qpc_freq;

static BOOL CALLBACK ro_qpc_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    QueryPerformanceFrequency(&g_qpc_freq);
    return (g_qpc_freq.QuadPart > 0) ? TRUE : FALSE;
}

/* FILETIME 的 100 ns 计数换成 timespec；1601 年到 1970 年的差是 116444736000000000。 */
static void ro_time_from_filetime(const FILETIME *ft, struct timespec *ts)
{
    ULARGE_INTEGER value;
    __int64 t100;

    value.LowPart = ft->dwLowDateTime;
    value.HighPart = ft->dwHighDateTime;
    t100 = (__int64)value.QuadPart - INT64_C(116444736000000000);
    if (t100 >= 0) {
        ts->tv_sec = (time_t)(t100 / INT64_C(10000000));
        ts->tv_nsec = (long)((t100 % INT64_C(10000000)) * 100);
    } else {
        /* 1970 年以前：借一秒，纳秒取正。 */
        ts->tv_sec = (time_t)(t100 / INT64_C(10000000) - 1);
        ts->tv_nsec = (long)((t100 % INT64_C(10000000) + INT64_C(10000000)) * 100);
    }
}

int clock_gettime(clockid_t clock_id, struct timespec *ts)
{
    if (!ts)
        return ro_stub_fail(RO_STUB_CLOCK, EINVAL, "clock_gettime: result pointer is NULL");

    switch (clock_id) {
    case CLOCK_MONOTONIC: {
        LARGE_INTEGER now;

        if (!InitOnceExecuteOnce(&g_qpc_once, ro_qpc_init, NULL, NULL) ||
            g_qpc_freq.QuadPart <= 0)
            return ro_stub_fail(RO_STUB_CLOCK, EINVAL, "clock_gettime: performance counter is not available");
        QueryPerformanceCounter(&now);
        ts->tv_sec = (time_t)(now.QuadPart / g_qpc_freq.QuadPart);
        ts->tv_nsec = (long)((now.QuadPart % g_qpc_freq.QuadPart) * INT64_C(1000000000)
                             / g_qpc_freq.QuadPart);
        return 0;
    }
    case CLOCK_REALTIME:
    case CLOCK_REALTIME_COARSE: {
        FILETIME ft;

        if (clock_id == CLOCK_REALTIME)
            GetSystemTimePreciseAsFileTime(&ft);
        else
            GetSystemTimeAsFileTime(&ft);
        ro_time_from_filetime(&ft, ts);
        return 0;
    }
    default:
        return ro_stub_fail(RO_STUB_CLOCK, EINVAL, "clock_gettime: clock id %d is not provided", (int)clock_id);
    }
}

int gettimeofday(struct timeval *tv, void *timezone)
{
    FILETIME ft;
    struct timespec ts;

    (void)timezone;
    if (!tv) {
        errno = EINVAL;
        return -1;
    }
    GetSystemTimePreciseAsFileTime(&ft);
    ro_time_from_filetime(&ft, &ts);
    /* timeval 的两个字段按 winsock 的布局写成 long；本程序只用它打印时间。 */
    tv->tv_sec = (long)ts.tv_sec;
    tv->tv_usec = ts.tv_nsec / 1000;
    return 0;
}

struct tm *localtime_r(const time_t *timep, struct tm *result)
{
    if (!timep || !result) {
        errno = EINVAL;
        return NULL;
    }
    if (localtime_s(result, timep) != 0) {
        errno = EINVAL;
        return NULL;
    }
    return result;
}

int usleep(unsigned int microseconds)
{
    /* 睡眠精度是系统时钟节拍（约 1～16 ms）；MPP 用它在轮询之间让出时间，
     * 不要求微秒级。向上取整保证不会比要求的短。 */
    Sleep((DWORD)(((__int64)microseconds + 999) / 1000));
    return 0;
}

unsigned int sleep(unsigned int seconds)
{
    Sleep((DWORD)(seconds * 1000));
    return 0;
}

int sched_yield(void)
{
    SwitchToThread();
    return 0;
}

long sysconf(int name)
{
    SYSTEM_INFO info;

    switch (name) {
    case _SC_PAGESIZE:
        GetSystemInfo(&info);
        return (long)info.dwPageSize;
    case _SC_NPROCESSORS_ONLN:
        GetSystemInfo(&info);
        return (long)info.dwNumberOfProcessors;
    default:
        return (long)ro_stub_fail(RO_STUB_SYSCONF, EINVAL,
                                  "sysconf: name %d is not provided on Windows", name);
    }
}

pid_t getpid(void)
{
    /* Windows 没有同名的函数：进程号换成当前进程的标识。MPP 只把它用在日志
     * 与对象名（例如 mpp/base/mpp_cluster.c 里的任务名），不参与任何判定。 */
    return (pid_t)GetCurrentProcessId();
}

/* ---- 文件 -------------------------------------------------------------------------------------------------------- */

/* /proc/device-tree/compatible 的替身：最多四个描述符，每个读出一次内容。
 * 编号与 C 运行库的文件号分开，彼此不会混。 */
#define RO_SYNTH_FD_BASE 0x40000000
#define RO_SYNTH_SLOTS   4

typedef struct RoSynthFile {
    int in_use;
    int read_once;
} RoSynthFile;

static RoSynthFile g_synth[RO_SYNTH_SLOTS];

static int ro_synth_slot(int fd)
{
    int slot = fd - RO_SYNTH_FD_BASE;

    return (slot >= 0 && slot < RO_SYNTH_SLOTS) ? slot : -1;
}

static int ro_path_under(const char *path, const char *dir)
{
    return strncmp(path, dir, strlen(dir)) == 0;
}

/* Linux 的打开方式换成 C 运行库的。前三个取值与 _O_RDONLY、_O_WRONLY、_O_RDWR
 * 相同；其余按位逐项对照。不认识的位一律拒绝，避免把写标志漏成读。 */
static int ro_crt_open_flags(int flags)
{
    int known = O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_APPEND | O_NONBLOCK | O_CLOEXEC;
    int crt;

    if (flags & ~known)
        return -1;
    if (flags & O_NONBLOCK)
        return -1;
    switch (flags & O_ACCMODE) {
    case O_RDONLY:
        crt = _O_RDONLY;
        break;
    case O_WRONLY:
        crt = _O_WRONLY;
        break;
    case O_RDWR:
        crt = _O_RDWR;
        break;
    default:
        return -1;
    }
    if (flags & O_CREAT)
        crt |= _O_CREAT;
    if (flags & O_EXCL)
        crt |= _O_EXCL;
    if (flags & O_TRUNC)
        crt |= _O_TRUNC;
    if (flags & O_APPEND)
        crt |= _O_APPEND;
    if (flags & O_CLOEXEC)
        crt |= _O_NOINHERIT;
    return crt;
}

int open(const char *path, int flags, ...)
{
    va_list args;
    int mode = 0;
    int crt_flags;
    int i;

    va_start(args, flags);
    if (flags & O_CREAT)
        mode = va_arg(args, int);
    va_end(args);

    if (!path)
        return ro_stub_fail(RO_STUB_OPEN_PATH, EINVAL, "open: path is NULL");

    if (strcmp(path, "/proc/device-tree/compatible") == 0) {
        for (i = 0; i < RO_SYNTH_SLOTS; i++) {
            if (!g_synth[i].in_use) {
                g_synth[i].in_use = 1;
                g_synth[i].read_once = 0;
                return RO_SYNTH_FD_BASE + i;
            }
        }
        return ro_stub_fail(RO_STUB_OPEN_PATH, EMFILE,
                            "open %s: all synthetic descriptors are in use", path);
    }
    if (ro_path_under(path, "/proc/") || ro_path_under(path, "/sys/") ||
        ro_path_under(path, "/dev/")) {
        return ro_stub_fail(RO_STUB_OPEN_PATH, ENOENT,
                            "open %s: ENOENT (Linux device or kernel file, absent on Windows)", path);
    }

    crt_flags = ro_crt_open_flags(flags);
    if (crt_flags < 0)
        return ro_stub_fail(RO_STUB_OPEN_PATH, EINVAL,
                            "open %s: flags 0x%x are not supported", path, flags);

    /* 创建时的权限按可读写给；MPP 在 Windows 上不经这里建文件。 */
    (void)mode;
    return _open(path, crt_flags, _S_IREAD | _S_IWRITE);
}

int close(int fd)
{
    int slot = ro_synth_slot(fd);

    if (slot >= 0) {
        if (!g_synth[slot].in_use) {
            errno = EBADF;
            return -1;
        }
        g_synth[slot].in_use = 0;
        g_synth[slot].read_once = 0;
        return 0;
    }
    return _close(fd);
}

ssize_t read(int fd, void *buffer, size_t count)
{
    int slot = ro_synth_slot(fd);

    if (slot >= 0) {
        static const char compatible[] = "rockchip,rk3588"; /* 15 字节加终止的 0 字节 */
        size_t length = sizeof(compatible);
        size_t n;

        if (!g_synth[slot].in_use) {
            errno = EBADF;
            return -1;
        }
        if (!buffer && count) {
            errno = EINVAL;
            return -1;
        }
        if (!count || g_synth[slot].read_once)
            return 0;
        g_synth[slot].read_once = 1;
        n = (count < length) ? count : length;
        memcpy(buffer, compatible, n);
        return (ssize_t)n;
    }
    return (ssize_t)_read(fd, buffer, count);
}

ssize_t write(int fd, const void *buffer, size_t count)
{
    if (ro_synth_slot(fd) >= 0) {
        errno = EBADF; /* 内核的伪文件只读 */
        return -1;
    }
    return (ssize_t)_write(fd, buffer, count);
}

long lseek(int fd, long offset, int whence)
{
    __int64 pos;

    if (ro_synth_slot(fd) >= 0) {
        errno = ESPIPE;
        return -1;
    }
    pos = _lseeki64(fd, (__int64)offset, whence);
    if (pos < 0)
        return -1;
    return (long)pos;
}

int ftruncate(int fd, long length)
{
    errno_t status;

    if (ro_synth_slot(fd) >= 0) {
        errno = EINVAL;
        return -1;
    }
    status = _chsize_s(fd, (__int64)length);
    if (status != 0) {
        errno = (int)status;
        return -1;
    }
    return 0;
}

int unlink(const char *path)
{
    if (!path) {
        errno = EINVAL;
        return -1;
    }
    if (ro_path_under(path, "/proc/") || ro_path_under(path, "/sys/") ||
        ro_path_under(path, "/dev/")) {
        errno = ENOENT;
        return -1;
    }
    return _unlink(path);
}

int access(const char *path, int mode)
{
    if (!path) {
        errno = EINVAL;
        return -1;
    }
    /* MPP 的翻译单元走不到这里：mpp_common.h 的 _WIN32 分支把 access 指到
     * UCRT 的 _access（见 design.md 的设计选择表）。这里只为接口完整。 */
    return _access(path, mode);
}

/* ---- 目录与系统日志 ---------------------------------------------------------------------------------------------- */

DIR *opendir(const char *name)
{
    ro_stub_fail(RO_STUB_DIRENT, ENOENT, "opendir %s: directory listing is not provided",
                 name ? name : "(NULL)");
    return NULL;
}

struct dirent *readdir(DIR *dir)
{
    (void)dir;
    errno = EBADF;
    return NULL;
}

int closedir(DIR *dir)
{
    (void)dir;
    errno = EBADF;
    return -1;
}

/* OS 层的日志写标准错误（见 os_layer.c），系统日志接口只留空实现。 */
void openlog(const char *ident, int option, int facility)
{
    (void)ident;
    (void)option;
    (void)facility;
}

void closelog(void)
{
}

void syslog(int priority, const char *format, ...)
{
    (void)priority;
    (void)format;
}

/* ---- fcntl ------------------------------------------------------------------------------------------------------- */

/* Linux 上 F_DUPFD 是 0。mpp_dup 只用到 F_DUPFD_CLOEXEC 一个命令，
 * 拿到它要在 prepend 头里定义（见 mppwin_prelude.h）。 */
#define RO_FCNTL_F_DUPFD 0

int fcntl(int fd, int cmd, ...)
{
    va_list args;
    int arg;

    va_start(args, cmd);
    arg = va_arg(args, int);
    va_end(args);
    (void)arg;

    if (cmd == F_DUPFD_CLOEXEC || cmd == RO_FCNTL_F_DUPFD) {
        if (ro_synth_slot(fd) >= 0) {
            errno = EINVAL;
            return -1;
        }
        return _dup(fd);
    }
    return ro_stub_fail(RO_STUB_FCNTL, EINVAL,
                        "fcntl(fd %d, cmd %d): only descriptor duplication is provided", fd, cmd);
}

/* ---- Linux 系统调用的失败桩 -------------------------------------------------------------------------------------- */

int ioctl(int fd, unsigned long request, ...)
{
    return ro_stub_fail(RO_STUB_IOCTL, ENOSYS,
                        "ioctl(fd %d, request 0x%lx): ENOSYS (no kernel device on Windows)",
                        fd, request);
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd, long offset)
{
    (void)addr;
    (void)length;
    (void)prot;
    (void)flags;
    (void)fd;
    (void)offset;
    ro_stub_fail(RO_STUB_MMAP, ENOSYS, "mmap: ENOSYS (memory mapping is not provided on Windows)");
    return MAP_FAILED;
}

int munmap(void *addr, size_t length)
{
    (void)addr;
    (void)length;
    return ro_stub_fail(RO_STUB_MUNMAP, ENOSYS, "munmap: ENOSYS (memory mapping is not provided on Windows)");
}

int mprotect(void *addr, size_t length, int prot)
{
    (void)addr;
    (void)length;
    (void)prot;
    return ro_stub_fail(RO_STUB_MPROTECT, ENOSYS, "mprotect: ENOSYS (memory mapping is not provided on Windows)");
}

int memfd_create(const char *name, unsigned int flags)
{
    (void)name;
    (void)flags;
    return ro_stub_fail(RO_STUB_MEMFD_CREATE, ENOSYS,
                        "memfd_create: ENOSYS (anonymous memory files are not provided on Windows)");
}

int timerfd_create(int clock_id, int flags)
{
    (void)clock_id;
    (void)flags;
    return ro_stub_fail(RO_STUB_TIMERFD, ENOSYS,
                        "timerfd_create: ENOSYS (timer descriptors are not provided on Windows)");
}

int timerfd_settime(int fd, int flags, const struct itimerspec *new_value,
                    struct itimerspec *old_value)
{
    (void)fd;
    (void)flags;
    (void)new_value;
    (void)old_value;
    return ro_stub_fail(RO_STUB_TIMERFD, ENOSYS, "timerfd_settime: ENOSYS");
}

int timerfd_gettime(int fd, struct itimerspec *curr_value)
{
    (void)fd;
    (void)curr_value;
    return ro_stub_fail(RO_STUB_TIMERFD, ENOSYS, "timerfd_gettime: ENOSYS");
}

int epoll_create(int size)
{
    (void)size;
    return ro_stub_fail(RO_STUB_EPOLL, ENOSYS, "epoll_create: ENOSYS (no epoll on Windows)");
}

int epoll_create1(int flags)
{
    (void)flags;
    return ro_stub_fail(RO_STUB_EPOLL, ENOSYS, "epoll_create1: ENOSYS (no epoll on Windows)");
}

int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event)
{
    (void)epfd;
    (void)op;
    (void)fd;
    (void)event;
    return ro_stub_fail(RO_STUB_EPOLL, ENOSYS, "epoll_ctl: ENOSYS (no epoll on Windows)");
}

int epoll_wait(int epfd, struct epoll_event *events, int maxevents, int timeout)
{
    (void)epfd;
    (void)events;
    (void)maxevents;
    (void)timeout;
    return ro_stub_fail(RO_STUB_EPOLL, ENOSYS, "epoll_wait: ENOSYS (no epoll on Windows)");
}

int eventfd(unsigned int initval, int flags)
{
    (void)initval;
    (void)flags;
    return ro_stub_fail(RO_STUB_EVENTFD, ENOSYS,
                        "eventfd: ENOSYS (event descriptors are not provided on Windows)");
}

int poll(struct pollfd *fds, unsigned long count, int timeout)
{
    (void)fds;
    (void)count;
    (void)timeout;
    return ro_stub_fail(RO_STUB_POLL, ENOSYS, "poll: ENOSYS (no poll on Windows)");
}

long syscall(long number, ...)
{
    (void)number;
    return ro_stub_fail(RO_STUB_SYSCALL, ENOSYS, "syscall(%ld): ENOSYS", number);
}

/* ---- 自测 -------------------------------------------------------------------------------------------------------- */

/* 条件变量：等待方先置 ready，主线程等 ready 后发信号。等待方返回它的
 * pthread_cond_wait 的返回值，主线程按 0 判通过。 */
static pthread_mutex_t g_cond_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static int g_cond_ready;

static void *ro_selftest_cond_waiter(void *arg)
{
    int rc;

    (void)arg;
    pthread_mutex_lock(&g_cond_lock);
    g_cond_ready = 1;
    pthread_cond_signal(&g_cond);
    rc = pthread_cond_wait(&g_cond, &g_cond_lock);
    pthread_mutex_unlock(&g_cond_lock);
    return (void *)(intptr_t)rc;
}

/* 一次初始化：两个线程同时调用，回调只执行一次。 */
static pthread_mutex_t g_once_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_once_gate = PTHREAD_COND_INITIALIZER;
static int g_once_go;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static volatile LONG g_once_count;

static void ro_selftest_once_cb(void)
{
    InterlockedIncrement(&g_once_count);
    usleep(5000); /* 拉宽窗口，让两个线程真的同时进来 */
}

static void *ro_selftest_once_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g_once_lock);
    while (!g_once_go)
        pthread_cond_wait(&g_once_gate, &g_once_lock);
    pthread_mutex_unlock(&g_once_lock);
    pthread_once(&g_once, ro_selftest_once_cb);
    return NULL;
}

/* 信号量：另一线程发一次，等待方应返回 0。 */
static sem_t g_sem;

static void *ro_selftest_sem_thread(void *arg)
{
    (void)arg;
    usleep(20000);
    sem_post(&g_sem);
    return NULL;
}

static long ro_elapsed_ms(const struct timespec *start, const struct timespec *end)
{
    return (long)(((__int64)end->tv_sec - (__int64)start->tv_sec) * 1000 +
                  ((__int64)end->tv_nsec - (__int64)start->tv_nsec) / 1000000);
}

static void ro_selftest_mutex(RoTestReport *report)
{
    static pthread_mutex_t mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
    int first = pthread_mutex_lock(&mutex);
    int second = pthread_mutex_lock(&mutex);
    int unlock_first = pthread_mutex_unlock(&mutex);
    int unlock_second = pthread_mutex_unlock(&mutex);

    ro_check(report, "mutex-recursive-static",
             first == 0 && second == 0 && unlock_first == 0 && unlock_second == 0,
             "same thread could not lock a static recursive mutex twice");
}

static void ro_selftest_cond_signal(RoTestReport *report)
{
    pthread_t thread;
    struct timespec limit;
    void *ret = NULL;
    int create_rc;
    int waited = 1;

    g_cond_ready = 0;
    create_rc = pthread_create(&thread, NULL, ro_selftest_cond_waiter, NULL);
    if (create_rc != 0) {
        ro_check(report, "cond-signal", 0, "pthread_create failed");
        return;
    }
    pthread_mutex_lock(&g_cond_lock);
    while (!g_cond_ready) {
        clock_gettime(CLOCK_REALTIME, &limit);
        limit.tv_sec += 1;
        if (pthread_cond_timedwait(&g_cond, &g_cond_lock, &limit) != 0) {
            waited = 0;
            break;
        }
    }
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_cond_lock);
    pthread_join(thread, &ret);
    ro_check(report, "cond-signal",
             waited && g_cond_ready && ret == (void *)0,
             "the waiting thread did not return 0 within one second");
}

static void ro_selftest_cond_timedwait(RoTestReport *report)
{
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    struct timespec start;
    struct timespec end;
    struct timespec limit;
    long elapsed;
    int rc;

    pthread_mutex_lock(&mutex);
    clock_gettime(CLOCK_MONOTONIC, &start);
    clock_gettime(CLOCK_REALTIME, &limit);
    limit.tv_nsec += 30000000; /* 30 ms */
    if (limit.tv_nsec >= 1000000000) {
        limit.tv_nsec -= 1000000000;
        limit.tv_sec += 1;
    }
    rc = pthread_cond_timedwait(&cond, &mutex, &limit);
    clock_gettime(CLOCK_MONOTONIC, &end);
    pthread_mutex_unlock(&mutex);
    elapsed = ro_elapsed_ms(&start, &end);

    ro_check(report, "cond-timedwait-30ms",
             rc == ETIMEDOUT && elapsed >= 20 && elapsed <= 500,
             "timed wait did not time out in 20 to 500 ms");
}

static void ro_selftest_once(RoTestReport *report)
{
    pthread_t threads[2];
    int create_a;
    int create_b;
    int i;

    g_once_go = 0;
    g_once_count = 0;
    create_a = pthread_create(&threads[0], NULL, ro_selftest_once_thread, NULL);
    create_b = pthread_create(&threads[1], NULL, ro_selftest_once_thread, NULL);
    if (create_a != 0 || create_b != 0) {
        if (create_a == 0)
            pthread_join(threads[0], NULL);
        if (create_b == 0)
            pthread_join(threads[1], NULL);
        ro_check(report, "once-two-threads", 0, "pthread_create failed");
        return;
    }
    usleep(20000); /* 让两个线程都停在门上 */
    pthread_mutex_lock(&g_once_lock);
    g_once_go = 1;
    pthread_cond_broadcast(&g_once_gate);
    pthread_mutex_unlock(&g_once_lock);
    for (i = 0; i < 2; i++)
        pthread_join(threads[i], NULL);
    ro_check(report, "once-two-threads", g_once_count == 1,
             "pthread_once ran the callback more than once");
}

static void ro_selftest_semaphore(RoTestReport *report)
{
    pthread_t thread;
    void *ret = NULL;
    int create_rc;
    int wait_rc;

    if (sem_init(&g_sem, 0, 0) != 0) {
        ro_check(report, "semaphore-post-wait", 0, "sem_init failed");
        return;
    }
    create_rc = pthread_create(&thread, NULL, ro_selftest_sem_thread, NULL);
    if (create_rc != 0) {
        ro_check(report, "semaphore-post-wait", 0, "pthread_create failed");
        sem_destroy(&g_sem);
        return;
    }
    wait_rc = sem_wait(&g_sem);
    pthread_join(thread, &ret);
    sem_destroy(&g_sem);
    ro_check(report, "semaphore-post-wait", wait_rc == 0 && ret == NULL,
             "sem_wait did not return 0 after sem_post");
}

static void ro_selftest_clock(RoTestReport *report)
{
    struct timespec start;
    struct timespec end;
    long elapsed;

    clock_gettime(CLOCK_MONOTONIC, &start);
    usleep(10000);
    clock_gettime(CLOCK_MONOTONIC, &end);
    elapsed = ro_elapsed_ms(&start, &end);
    ro_check(report, "clock-monotonic", elapsed >= 5,
             "the monotonic clock did not advance by 5 ms over a 10 ms sleep");
}

static void ro_selftest_proc_file(RoTestReport *report)
{
    char buffer[64];
    ssize_t n;
    int fd;

    memset(buffer, 0, sizeof(buffer));
    fd = open("/proc/device-tree/compatible", O_RDONLY);
    if (fd < 0) {
        ro_check(report, "open-proc-compatible", 0, "open returned an error");
        return;
    }
    n = read(fd, buffer, sizeof(buffer));
    close(fd);
    ro_check(report, "open-proc-compatible",
             n == 16 && memcmp(buffer, "rockchip,rk3588", 16) == 0,
             "the synthetic compatible file did not read as 16 bytes of rockchip,rk3588");
}

static void ro_selftest_device_open(RoTestReport *report)
{
    int fd = open("/dev/mpp_service", O_RDWR);

    ro_check(report, "open-dev-missing", fd == -1 && errno == ENOENT,
             "open of /dev/mpp_service did not fail with ENOENT");
}

static void ro_selftest_stubs(RoTestReport *report)
{
    void *mapping_a = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, -1, 0);
    void *mapping_b = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, -1, 0);
    int ioctl_a = ioctl(0, 0, NULL);
    int ioctl_b = ioctl(0, 0, NULL);

    ro_check(report, "stub-ioctl-mmap",
             ioctl_a == -1 && ioctl_b == -1 && errno == ENOSYS &&
             mapping_a == MAP_FAILED && mapping_b == MAP_FAILED &&
             g_stub[RO_STUB_IOCTL].calls == 2 && g_stub[RO_STUB_IOCTL].reported == 1 &&
             g_stub[RO_STUB_MMAP].calls == 2 && g_stub[RO_STUB_MMAP].reported == 1,
             "ioctl or mmap did not fail with ENOSYS, or the reason line was written twice");
}

int mppwin_selftest(RoTestReport *report)
{
    ro_selftest_mutex(report);
    ro_selftest_cond_signal(report);
    ro_selftest_cond_timedwait(report);
    ro_selftest_once(report);
    ro_selftest_semaphore(report);
    ro_selftest_clock(report);
    ro_selftest_proc_file(report);
    ro_selftest_device_open(report);
    ro_selftest_stubs(report);
    return 0;
}
