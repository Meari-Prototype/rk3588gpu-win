// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <pthread.h> 同名的替身头：MPP 用到的 pthread 子集。
 * 类型只在这里定义，mppwin.c 也包含本头，两边的布局因此一致。
 * 每个类型都能全零初始化：静态初始化器与 mpp_calloc 出来的对象都可以直接用，
 * 首次使用时由实现补上内部的 Windows 对象。 */

#include <stddef.h>
#include <time.h>

#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#endif

typedef int clockid_t;

typedef void *pthread_t;
typedef struct {
    void *impl;     /* 内部的 Windows 对象，首次加锁时建立 */
    int type;       /* PTHREAD_MUTEX_NORMAL 或 PTHREAD_MUTEX_RECURSIVE */
} pthread_mutex_t;
typedef struct {
    int type;
} pthread_mutexattr_t;
typedef struct {
    void *impl;
    int clock_id;   /* 限时等待时绝对时间所依据的时钟 */
} pthread_cond_t;
typedef struct {
    int clock_id;
} pthread_condattr_t;
typedef struct {
    int detachstate;
} pthread_attr_t;
typedef struct {
    void *impl;
} pthread_rwlock_t;
typedef struct {
    int pshared;
} pthread_rwlockattr_t;
typedef long pthread_once_t;

#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

#define PTHREAD_MUTEX_INITIALIZER { NULL, PTHREAD_MUTEX_NORMAL }
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP { NULL, PTHREAD_MUTEX_RECURSIVE }
#define PTHREAD_COND_INITIALIZER { NULL, CLOCK_REALTIME }
#define PTHREAD_RWLOCK_INITIALIZER { NULL }
#define PTHREAD_ONCE_INIT 0

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start)(void *), void *arg);
int pthread_join(pthread_t thread, void **retval);
int pthread_detach(pthread_t thread);
pthread_t pthread_self(void);
int pthread_equal(pthread_t a, pthread_t b);
int pthread_setname_np(pthread_t thread, const char *name);

int pthread_attr_init(pthread_attr_t *attr);
int pthread_attr_destroy(pthread_attr_t *attr);
int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate);
int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate);

int pthread_mutexattr_init(pthread_mutexattr_t *attr);
int pthread_mutexattr_destroy(pthread_mutexattr_t *attr);
int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type);
int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr);
int pthread_mutex_destroy(pthread_mutex_t *mutex);
int pthread_mutex_lock(pthread_mutex_t *mutex);
int pthread_mutex_trylock(pthread_mutex_t *mutex);
int pthread_mutex_unlock(pthread_mutex_t *mutex);

int pthread_condattr_init(pthread_condattr_t *attr);
int pthread_condattr_destroy(pthread_condattr_t *attr);
int pthread_condattr_setclock(pthread_condattr_t *attr, clockid_t clock_id);
int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr);
int pthread_cond_destroy(pthread_cond_t *cond);
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime);
int pthread_cond_signal(pthread_cond_t *cond);
int pthread_cond_broadcast(pthread_cond_t *cond);

int pthread_rwlock_init(pthread_rwlock_t *lock, const pthread_rwlockattr_t *attr);
int pthread_rwlock_destroy(pthread_rwlock_t *lock);
int pthread_rwlock_rdlock(pthread_rwlock_t *lock);
int pthread_rwlock_tryrdlock(pthread_rwlock_t *lock);
int pthread_rwlock_wrlock(pthread_rwlock_t *lock);
int pthread_rwlock_trywrlock(pthread_rwlock_t *lock);
int pthread_rwlock_unlock(pthread_rwlock_t *lock);

int pthread_once(pthread_once_t *once, void (*init)(void));

int clock_gettime(clockid_t clock_id, struct timespec *ts);
