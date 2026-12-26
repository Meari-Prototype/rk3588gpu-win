/* xf86drm.h：libdrm 头文件的替身（gpu-win，Windows）。
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK
 * 类型与原型照 libdrm 的 xf86drm.h（MIT）同名同形（drmVersion、drmDevice 与 Mesa src/util/libdrm.h 里的替身同形），
 * 声明的是 Mesa 26.0.8 在 Windows + panfrost 构建里实际引用过的函数：
 *   drmOpen/drmClose、drmIoctl、drmGetVersion/drmFreeVersion、drmGetCap、
 *   drmGetDevices2/drmFreeDevices、drmGetDevice2/drmFreeDevice、drmDevicesEqual、drmCloseBufferHandle、
 *   drmSyncobj*、drmPrime*。
 * 本头只提供类型、宏与原型声明做编译期兜底，不提供任何 drm* 符号的定义：PanVK 的传输层是原生 WDDM kmod 后端
 * （pan_wddm_kmod.c 与 vk_wddm_sync.c），仍有活引用时链接缺符号。
 * 不加 deprecated：pan_kmod.h 的内联与宏、vk_instance.c、u_screen.c 等在 Windows 档（全局定义 HAVE_LIBDRM）编进的
 * 代码引用这些声明，标了会让这些包含方告警。
 */
#ifndef W1_XF86DRM_H
#define W1_XF86DRM_H

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* UCRT 没有 O_CLOEXEC（drm.h 的 DRM_CLOEXEC 要用）：语义最接近的是"不被子进程继承" */
#ifndef O_CLOEXEC
#define O_CLOEXEC _O_NOINHERIT
#endif

#include "drm-uapi/drm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DRM_MAX_MINOR 64

#define DRM_NODE_PRIMARY 0
#define DRM_NODE_CONTROL 1
#define DRM_NODE_RENDER  2
#define DRM_NODE_MAX     3

#define DRM_BUS_PCI       0
#define DRM_BUS_USB       1
#define DRM_BUS_PLATFORM  2
#define DRM_BUS_HOST1X    3

#define DRM_DEVICE_GET_PCI_REVISION (1 << 0)

typedef unsigned int drm_magic_t;

typedef struct _drmVersion {
   int   version_major;        /**< 主版本号 */
   int   version_minor;        /**< 次版本号 */
   int   version_patchlevel;   /**< 补丁级别 */
   int   name_len;             /**< 名称缓冲的长度 */
   char *name;                 /**< 驱动名称 */
   int   date_len;             /**< 日期缓冲的长度 */
   char *date;                 /**< 存放日期的用户态缓冲 */
   int   desc_len;             /**< 描述缓冲的长度 */
   char *desc;                 /**< 存放描述的用户态缓冲 */
} drmVersion, *drmVersionPtr;

typedef struct _drmPciBusInfo {
   uint16_t domain;
   uint8_t  bus;
   uint8_t  dev;
   uint8_t  func;
} drmPciBusInfo, *drmPciBusInfoPtr;

typedef struct _drmPciDeviceInfo {
   uint16_t vendor_id;
   uint16_t device_id;
   uint16_t subvendor_id;
   uint16_t subdevice_id;
   uint8_t  revision_id;
} drmPciDeviceInfo, *drmPciDeviceInfoPtr;

typedef struct _drmUsbBusInfo {
   uint8_t bus;
   uint8_t dev;
} drmUsbBusInfo, *drmUsbBusInfoPtr;

typedef struct _drmUsbDeviceInfo {
   uint16_t vendor;
   uint16_t product;
} drmUsbDeviceInfo, *drmUsbDeviceInfoPtr;

#define DRM_PLATFORM_DEVICE_NAME_LEN 512

typedef struct _drmPlatformBusInfo {
   char fullname[DRM_PLATFORM_DEVICE_NAME_LEN];
} drmPlatformBusInfo, *drmPlatformBusInfoPtr;

typedef struct _drmPlatformDeviceInfo {
   char **compatible; /* 以 NULL 结尾的兼容字符串列表 */
} drmPlatformDeviceInfo, *drmPlatformDeviceInfoPtr;

#define DRM_HOST1X_DEVICE_NAME_LEN 512

typedef struct _drmHost1xBusInfo {
   char fullname[DRM_HOST1X_DEVICE_NAME_LEN];
} drmHost1xBusInfo, *drmHost1xBusInfoPtr;

typedef struct _drmHost1xDeviceInfo {
   char **compatible; /* 以 NULL 结尾的兼容字符串列表 */
} drmHost1xDeviceInfo, *drmHost1xDeviceInfoPtr;

typedef struct _drmDevice {
   char **nodes;        /* DRM_NODE_MAX 长的数组 */
   int available_nodes; /* DRM_NODE_* 位掩码 */
   int bustype;
   union {
      drmPciBusInfoPtr pci;
      drmUsbBusInfoPtr usb;
      drmPlatformBusInfoPtr platform;
      drmHost1xBusInfoPtr host1x;
   } businfo;
   union {
      drmPciDeviceInfoPtr pci;
      drmUsbDeviceInfoPtr usb;
      drmPlatformDeviceInfoPtr platform;
      drmHost1xDeviceInfoPtr host1x;
   } deviceinfo;
} drmDevice, *drmDevicePtr;

/* 打开/关闭。name 是设备接口路径（drmDevice.nodes[DRM_NODE_RENDER]）时打开它；NULL 或 "panthor" 时打开枚举到的第一个设备。
 * busid 忽略。本头只提供原型，没有实现，仍有活引用时链接缺符号。 */
int drmOpen(const char *name, const char *busid);
int drmClose(int fd);

int drmIoctl(int fd, unsigned long request, void *arg);

drmVersionPtr drmGetVersion(int fd);
void drmFreeVersion(drmVersionPtr version);
int drmGetCap(int fd, uint64_t capability, uint64_t *value);

int drmGetDevices2(uint32_t flags, drmDevicePtr devices[], int max_devices);
void drmFreeDevices(drmDevicePtr devices[], int count);
int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device);
void drmFreeDevice(drmDevicePtr *device);
int drmDevicesEqual(drmDevicePtr a, drmDevicePtr b);

int drmCloseBufferHandle(int fd, uint32_t handle);

int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd);
int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle);

int drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle);
int drmSyncobjDestroy(int fd, uint32_t handle);
int drmSyncobjHandleToFD(int fd, uint32_t handle, int *obj_fd);
int drmSyncobjFDToHandle(int fd, int obj_fd, uint32_t *handle);
int drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_file_fd);
int drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_file_fd);
int drmSyncobjWait(int fd, uint32_t *handles, unsigned num_handles,
                   int64_t timeout_nsec, unsigned flags, uint32_t *first_signaled);
int drmSyncobjReset(int fd, const uint32_t *handles, uint32_t handle_count);
int drmSyncobjSignal(int fd, const uint32_t *handles, uint32_t handle_count);
int drmSyncobjTimelineSignal(int fd, const uint32_t *handles, uint64_t *points, uint32_t handle_count);
int drmSyncobjTimelineWait(int fd, uint32_t *handles, uint64_t *points, unsigned num_handles,
                           int64_t timeout_nsec, unsigned flags, uint32_t *first_signaled);
int drmSyncobjQuery(int fd, uint32_t *handles, uint64_t *points, uint32_t handle_count);
int drmSyncobjQuery2(int fd, uint32_t *handles, uint64_t *points, uint32_t handle_count, uint32_t flags);
int drmSyncobjTransfer(int fd, uint32_t dst_handle, uint64_t dst_point, uint32_t src_handle,
                       uint64_t src_point, uint32_t flags);

#ifdef __cplusplus
}
#endif

#endif /* W1_XF86DRM_H */
