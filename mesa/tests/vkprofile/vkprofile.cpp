/*
 * gpu-win/mesa/tests/vkprofile/vkprofile.cpp：Vulkan 档案核对探针（离屏，不建逻辑设备、不画画面）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 对选中的物理设备，用 Khronos Vulkan Profiles 库（SDK 的 vulkan_profiles.hpp）逐份判定
 * VP_KHR_roadmap_2022、VP_KHR_roadmap_2024、VP_KHR_roadmap_2026，输出三组行：
 *   PROFILE <档案名> api=<档案要求的 API 版本> device_api=<设备版本> supported=<0|1> missing=<不满足的条件条数>
 *   MISSING <档案名> <库给出的原文>      每一条不满足的条件一行
 *   BLOCK <块所属档案名> <块名> supported=<0|1>    库交回的块，每块一行
 * 末行 RESULT profiles=3 supported=<支持的档案数> exit=<0|1>。程序只读设备的能力，不开窗口、屏幕上不绘制任何内容。
 *
 * 用法：vkprofile [-d <设备序号>] [-h]
 *   -d：指定 vkEnumeratePhysicalDevices 的序号；不给时取第一个名字含 "Mali" 的设备，没有则取第 0 个。
 *   -h：打印用法。
 * 退出码：0 = 三份档案都判定完（档案不受支持也是 0，结论见 supported 与 MISSING 行）；1 = Vulkan 调用失败、
 *         没有可用的设备、或 Profiles 库初始化失败（失败处打印步骤名与 VkResult）。
 *
 * 实现要点：
 *   - vulkan-1.dll 运行时用 LoadLibraryW 装载，入口全部经 vkGetInstanceProcAddr 取，不链 vulkan-1.lib。
 *   - VP_USE_OBJECT 与 VK_NO_PROTOTYPES 在包含库头之前给出：库的 vpCreateFunctions / vpInitializeGlobalFunctions /
 *     vpInitializeInstanceFunctions 接收本程序传入的运行期入口表，不引用静态导入的 Vulkan 入口。
 *   - VP_DEBUG_MESSAGE_CALLBACK 在包含库头之前定义成本文件的 vp_message：库对每个不满足的条件调用一次
 *     （生成的检查写成 ret = ret && (...); VP_DEBUG_COND_MSG(!(...), "...")，前一条不满足不影响后面的条件逐条报出），
 *     消息先收进列表，检查完再按 MISSING 行打印，条数即 missing。
 *   - 实例按设备支持的 API 版本建（不超过 1.4）：先按 loader 支持的版本（不超过 1.4）建实例枚举设备、读设备版本，
 *     设备版本更低时按它重建实例并重新选同一个设备。设备版本决定链式结构（Vulkan11/12/13/14 的特性结构）是否合法。
 *   - 库只在一次调用里交回一类块：档案受支持时交回受支持的块，不受支持时交回不通过的块（vulkan_profiles.hpp 的
 *     vpGetPhysicalDeviceProfileVariantsSupport 末尾按 supported 选列表），所以每个 BLOCK 行的 supported 与本档案的
 *     结论一致。查两遍是因为第一遍（pProperties 为 NULL）只知块数，第二遍取块的内容；第二遍产生的消息丢弃，
 *     避免重复。
 *   - 档案受支持时仍可能有 MISSING 行：一个能力组可以有多个候选块（Roadmap 2024 的 line0～line5 是六个候选），
 *     库先试的候选不满足时照样报出条件，后试的候选满足即算这个能力组满足；BLOCK 行给出实际采用的块。
 *     所以 missing 是库报出的条件条数，不表示档案不受支持，结论看 supported。
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

/* 库的消息先存在这里，每个档案检查完再取出打印。条数上限防止设备能力特别差时占用过多内存。 */
static std::vector<std::string> g_vp_messages;

void vp_message(const char *message)
{
   if (message != nullptr && g_vp_messages.size() < 4096)
      g_vp_messages.push_back(message);
}

#define VP_DEBUG_MESSAGE_CALLBACK vp_message
#define VK_NO_PROTOTYPES
#define VP_USE_OBJECT
/* 生成的库头以 C++ 聚合初始化只写前几个成员（例如 VkPhysicalDeviceVulkan12Properties{ sType, &pNext }），
 * /W4 的 -Wmissing-field-initializers 会把每一处都报成警告、/WX 下编译失败。只在这个包含处按文件关闭，
 * 不改 build-tests.ps1 的全局编译参数。 */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <vulkan/vulkan_profiles.hpp>
#pragma clang diagnostic pop

enum {
   EXIT_OK = 0,
   EXIT_FAIL = 1,
};

/* 本程序用到的入口。Vulkan 侧的入口在运行时取；Profiles 库的入口由库头以 inline 形式提供。 */
static PFN_vkGetInstanceProcAddr g_gipa;
static PFN_vkEnumerateInstanceVersion g_enumerate_instance_version;
static PFN_vkCreateInstance g_create_instance;
static PFN_vkDestroyInstance g_destroy_instance;
static PFN_vkEnumeratePhysicalDevices g_enumerate_physical_devices;
static PFN_vkGetPhysicalDeviceProperties g_get_physical_device_properties;

static void usage(void)
{
   printf("usage: vkprofile [-d <device index>] [-h]\n");
   printf("  Checks VP_KHR_roadmap_2022, VP_KHR_roadmap_2024 and VP_KHR_roadmap_2026 on one physical device with the\n");
   printf("  Khronos Vulkan Profiles library and prints one PROFILE line per profile, one MISSING line per\n");
   printf("  unsupported condition and one BLOCK line per block the library returns.\n");
   printf("  default: first device whose name contains \"Mali\" (else device 0)\n");
   printf("  last line: RESULT profiles=3 supported=<n> exit=<0|1>\n");
   printf("  no window, nothing is drawn; exit 0 = all three profiles were judged\n");
}

/* 取一个实例级入口；取不到时打印步骤名并结束。 */
static PFN_vkVoidFunction get_proc(VkInstance instance, const char *name)
{
   const PFN_vkVoidFunction address = g_gipa(instance, name);
   if (address == nullptr)
      printf("ERROR: vkGetInstanceProcAddr returned NULL for %s\n", name);
   return address;
}

static VkResult create_instance(uint32_t api_version, VkInstance *instance)
{
   VkApplicationInfo app;
   VkInstanceCreateInfo ici;
   memset(&app, 0, sizeof(app));
   app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app.pApplicationName = "vkprofile";
   app.applicationVersion = 1;
   app.pEngineName = "gpu-win";
   app.engineVersion = 1;
   app.apiVersion = api_version;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   ici.pApplicationInfo = &app;
   return g_create_instance(&ici, nullptr, instance);
}

/* 按 vkcompute 的规则选设备：-d 给序号时直接用它；否则取第一个名字含 "Mali" 的，没有取第 0 个。
 * 设备列表按序号打印，便于用 -d 指定。 */
static VkResult select_device(VkInstance instance, uint32_t want_dev, VkPhysicalDevice *out, uint32_t *out_index)
{
   uint32_t count = 0;
   VkResult r = g_enumerate_physical_devices(instance, &count, nullptr);
   if (r == VK_ERROR_INITIALIZATION_FAILED) /* loader 在全机 0 个设备时返回这个 */
      count = 0;
   else if (r != VK_SUCCESS)
      return r;
   if (count == 0)
      return VK_ERROR_INITIALIZATION_FAILED;
   if (count > 16)
      count = 16;
   VkPhysicalDevice devices[16];
   r = g_enumerate_physical_devices(instance, &count, devices);
   if (r != VK_SUCCESS && r != VK_INCOMPLETE)
      return r;

   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < count; i++) {
      VkPhysicalDeviceProperties props;
      g_get_physical_device_properties(devices[i], &props);
      printf("  device[%u] %s (api %u.%u.%u, vendor 0x%04x, device 0x%08x)\n", i, props.deviceName,
             VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
             VK_API_VERSION_PATCH(props.apiVersion), props.vendorID, props.deviceID);
      if (want_dev == UINT32_MAX && pick == UINT32_MAX && strstr(props.deviceName, "Mali") != nullptr)
         pick = i;
   }
   if (want_dev != UINT32_MAX) {
      if (want_dev >= count) {
         printf("ERROR: -d %u but only %u device(s)\n", want_dev, count);
         return VK_ERROR_INITIALIZATION_FAILED;
      }
      pick = want_dev;
   } else if (pick == UINT32_MAX) {
      printf("  no device name contains \"Mali\": using device 0\n");
      pick = 0;
   }
   *out = devices[pick];
   *out_index = pick;
   return VK_SUCCESS;
}

/* 判定一份档案。supported_count 累加受支持的档案数。返回 EXIT_OK 或 EXIT_FAIL；失败时已打印步骤与 RESULT 行。 */
static int check_profile(VpFunctions vp, VkInstance instance, VkPhysicalDevice device,
                         const VkPhysicalDeviceProperties &device_props, const char *name, uint32_t spec_version,
                         uint32_t *supported_count)
{
   VpProfileProperties profile;
   memset(&profile, 0, sizeof(profile));
   const size_t name_len = strlen(name);
   if (name_len >= sizeof(profile.profileName)) {
      printf("ERROR: profile name too long: %s\n", name);
      printf("RESULT profiles=3 supported=%u exit=1\n", *supported_count);
      return EXIT_FAIL;
   }
   memcpy(profile.profileName, name, name_len + 1);
   profile.specVersion = spec_version;

   const uint32_t profile_api = vpGetProfileAPIVersion(vp, &profile);
   if (profile_api == 0) {
      printf("ERROR: vpGetProfileAPIVersion(%s) returned 0\n", name);
      printf("RESULT profiles=3 supported=%u exit=1\n", *supported_count);
      return EXIT_FAIL;
   }

   /* 第一遍只取块数；库在这次调用里给出全部不满足的条件。 */
   g_vp_messages.clear();
   VkBool32 supported = VK_FALSE;
   uint32_t block_count = 0;
   VkResult r = vpGetPhysicalDeviceProfileVariantsSupport(vp, instance, device, &profile, &supported, &block_count,
                                                         nullptr);
   if (r != VK_SUCCESS) {
      printf("ERROR: vpGetPhysicalDeviceProfileVariantsSupport(%s) returned VkResult %d\n", name, (int)r);
      printf("RESULT profiles=3 supported=%u exit=1\n", *supported_count);
      return EXIT_FAIL;
   }
   const uint32_t missing = (uint32_t)g_vp_messages.size();
   std::vector<std::string> messages;
   messages.swap(g_vp_messages);

   /* 第二遍取块的内容；它产生的消息与第一遍相同，丢弃。 */
   std::vector<VpBlockProperties> blocks(block_count);
   if (block_count != 0) {
      g_vp_messages.clear();
      uint32_t got = block_count;
      r = vpGetPhysicalDeviceProfileVariantsSupport(vp, instance, device, &profile, &supported, &got, blocks.data());
      g_vp_messages.clear();
      if (r != VK_SUCCESS) {
         printf("ERROR: vpGetPhysicalDeviceProfileVariantsSupport(%s, blocks) returned VkResult %d\n", name, (int)r);
         printf("RESULT profiles=3 supported=%u exit=1\n", *supported_count);
         return EXIT_FAIL;
      }
      blocks.resize(got);
   }

   printf("PROFILE %s api=%u.%u.%u device_api=%u.%u.%u supported=%u missing=%u\n", name,
          VK_API_VERSION_MAJOR(profile_api), VK_API_VERSION_MINOR(profile_api), VK_API_VERSION_PATCH(profile_api),
          VK_API_VERSION_MAJOR(device_props.apiVersion), VK_API_VERSION_MINOR(device_props.apiVersion),
          VK_API_VERSION_PATCH(device_props.apiVersion), supported == VK_TRUE ? 1u : 0u, missing);
   for (size_t i = 0; i < messages.size(); i++)
      printf("MISSING %s %s\n", name, messages[i].c_str());
   for (size_t i = 0; i < blocks.size(); i++)
      printf("BLOCK %s %s supported=%u\n", blocks[i].profiles.profileName, blocks[i].blockName,
             supported == VK_TRUE ? 1u : 0u);

   if (supported == VK_TRUE)
      (*supported_count)++;
   return EXIT_OK;
}

/* 三份档案依次判定，末行打印 RESULT。 */
static int check_all_profiles(VpFunctions vp, VkInstance instance, VkPhysicalDevice device,
                             const VkPhysicalDeviceProperties &device_props)
{
   static const struct {
      const char *name;
      uint32_t spec_version;
   } profiles[] = {
      {VP_KHR_ROADMAP_2022_NAME, VP_KHR_ROADMAP_2022_SPEC_VERSION},
      {VP_KHR_ROADMAP_2024_NAME, VP_KHR_ROADMAP_2024_SPEC_VERSION},
      {VP_KHR_ROADMAP_2026_NAME, VP_KHR_ROADMAP_2026_SPEC_VERSION},
   };
   const uint32_t profile_count = (uint32_t)(sizeof(profiles) / sizeof(profiles[0]));
   uint32_t supported_count = 0;

   for (uint32_t i = 0; i < profile_count; i++) {
      const int rc = check_profile(vp, instance, device, device_props, profiles[i].name, profiles[i].spec_version,
                                   &supported_count);
      if (rc != EXIT_OK)
         return rc;
   }
   printf("RESULT profiles=%u supported=%u exit=0\n", profile_count, supported_count);
   return EXIT_OK;
}

int main(int argc, char **argv)
{
   uint32_t want_dev = UINT32_MAX;

   for (int i = 1; i < argc; i++) {
      const char *arg = argv[i];
      if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0) {
         usage();
         return EXIT_OK;
      } else if (strcmp(arg, "-d") == 0 && i + 1 < argc) {
         char *end = nullptr;
         const unsigned long value = strtoul(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || value > 15) {
            printf("ERROR: -d expects a device index between 0 and 15\n");
            usage();
            return EXIT_FAIL;
         }
         want_dev = (uint32_t)value;
      } else {
         printf("ERROR: unknown argument %s\n", arg);
         usage();
         return EXIT_FAIL;
      }
   }

   printf("vkprofile: Vulkan headers %u.%u.%u\n", VK_API_VERSION_MAJOR(VK_HEADER_VERSION_COMPLETE),
          VK_API_VERSION_MINOR(VK_HEADER_VERSION_COMPLETE), VK_API_VERSION_PATCH(VK_HEADER_VERSION_COMPLETE));
   fflush(stdout);

   HMODULE loader = LoadLibraryW(L"vulkan-1.dll");
   if (loader == nullptr) {
      printf("ERROR: LoadLibraryW(vulkan-1.dll) returned GetLastError %lu\n", GetLastError());
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }
   g_gipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(loader, "vkGetInstanceProcAddr");
   if (g_gipa == nullptr) {
      printf("ERROR: vulkan-1.dll has no vkGetInstanceProcAddr\n");
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }
   g_enumerate_instance_version = (PFN_vkEnumerateInstanceVersion)g_gipa(nullptr, "vkEnumerateInstanceVersion");
   g_create_instance = (PFN_vkCreateInstance)g_gipa(nullptr, "vkCreateInstance");
   if (g_create_instance == nullptr) {
      printf("ERROR: vkGetInstanceProcAddr returned NULL for vkCreateInstance\n");
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }

   uint32_t loader_api = VK_API_VERSION_1_0;
   if (g_enumerate_instance_version != nullptr)
      (void)g_enumerate_instance_version(&loader_api);
   printf("loader api %u.%u.%u\n", VK_API_VERSION_MAJOR(loader_api), VK_API_VERSION_MINOR(loader_api),
          VK_API_VERSION_PATCH(loader_api));

   uint32_t instance_api = loader_api > VK_API_VERSION_1_4 ? VK_API_VERSION_1_4 : loader_api;
   if (instance_api < VK_API_VERSION_1_0)
      instance_api = VK_API_VERSION_1_0;
   VkInstance instance = VK_NULL_HANDLE;
   VkResult r = create_instance(instance_api, &instance);
   if (r != VK_SUCCESS) {
      printf("ERROR: vkCreateInstance(api %u.%u.%u) returned VkResult %d\n", VK_API_VERSION_MAJOR(instance_api),
             VK_API_VERSION_MINOR(instance_api), VK_API_VERSION_PATCH(instance_api), (int)r);
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }
   g_destroy_instance = (PFN_vkDestroyInstance)get_proc(instance, "vkDestroyInstance");
   g_enumerate_physical_devices = (PFN_vkEnumeratePhysicalDevices)get_proc(instance, "vkEnumeratePhysicalDevices");
   g_get_physical_device_properties =
      (PFN_vkGetPhysicalDeviceProperties)get_proc(instance, "vkGetPhysicalDeviceProperties");
   if (g_destroy_instance == nullptr || g_enumerate_physical_devices == nullptr ||
       g_get_physical_device_properties == nullptr) {
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }

   VkPhysicalDevice device = VK_NULL_HANDLE;
   uint32_t device_index = 0;
   r = select_device(instance, want_dev, &device, &device_index);
   if (r != VK_SUCCESS) {
      printf("ERROR: vkEnumeratePhysicalDevices/select device returned VkResult %d (0 physical devices or bad -d)\n",
             (int)r);
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }
   VkPhysicalDeviceProperties device_props;
   g_get_physical_device_properties(device, &device_props);
   printf("  using device[%u] %s\n", device_index, device_props.deviceName);

   /* 设备版本低于实例版本时按设备版本重建实例：链式特性结构（Vulkan11/12/13/14）只在实例与设备的版本之内合法。
    * 重建后按同一规则重选设备，并核对仍是同一个设备。 */
   if (device_props.apiVersion < instance_api) {
      uint32_t rebuilt_api = device_props.apiVersion > VK_API_VERSION_1_4 ? VK_API_VERSION_1_4 : device_props.apiVersion;
      if (rebuilt_api < VK_API_VERSION_1_0)
         rebuilt_api = VK_API_VERSION_1_0;
      if (rebuilt_api < instance_api) {
         printf("  device api %u.%u.%u < instance api %u.%u.%u: rebuilding the instance\n",
                VK_API_VERSION_MAJOR(device_props.apiVersion), VK_API_VERSION_MINOR(device_props.apiVersion),
                VK_API_VERSION_PATCH(device_props.apiVersion), VK_API_VERSION_MAJOR(instance_api),
                VK_API_VERSION_MINOR(instance_api), VK_API_VERSION_PATCH(instance_api));
         g_destroy_instance(instance, nullptr);
         instance = VK_NULL_HANDLE;
         instance_api = rebuilt_api;
         r = create_instance(instance_api, &instance);
         if (r != VK_SUCCESS) {
            printf("ERROR: vkCreateInstance(api %u.%u.%u) returned VkResult %d\n", VK_API_VERSION_MAJOR(instance_api),
                   VK_API_VERSION_MINOR(instance_api), VK_API_VERSION_PATCH(instance_api), (int)r);
            printf("RESULT profiles=3 supported=0 exit=1\n");
            return EXIT_FAIL;
         }
         g_destroy_instance = (PFN_vkDestroyInstance)get_proc(instance, "vkDestroyInstance");
         g_enumerate_physical_devices = (PFN_vkEnumeratePhysicalDevices)get_proc(instance, "vkEnumeratePhysicalDevices");
         g_get_physical_device_properties =
            (PFN_vkGetPhysicalDeviceProperties)get_proc(instance, "vkGetPhysicalDeviceProperties");
         if (g_destroy_instance == nullptr || g_enumerate_physical_devices == nullptr ||
             g_get_physical_device_properties == nullptr) {
            printf("RESULT profiles=3 supported=0 exit=1\n");
            return EXIT_FAIL;
         }
         VkPhysicalDevice rebuilt_device = VK_NULL_HANDLE;
         uint32_t rebuilt_index = 0;
         r = select_device(instance, want_dev, &rebuilt_device, &rebuilt_index);
         if (r != VK_SUCCESS) {
            printf("ERROR: re-enumerating the physical devices returned VkResult %d\n", (int)r);
            printf("RESULT profiles=3 supported=0 exit=1\n");
            return EXIT_FAIL;
         }
         VkPhysicalDeviceProperties rebuilt_props;
         g_get_physical_device_properties(rebuilt_device, &rebuilt_props);
         printf("  using device[%u] %s\n", rebuilt_index, rebuilt_props.deviceName);
         if (rebuilt_props.vendorID != device_props.vendorID || rebuilt_props.deviceID != device_props.deviceID ||
             strcmp(rebuilt_props.deviceName, device_props.deviceName) != 0) {
            printf("ERROR: the rebuilt instance selected a different device (vendor 0x%04x device 0x%08x %s)\n",
                   rebuilt_props.vendorID, rebuilt_props.deviceID, rebuilt_props.deviceName);
            printf("RESULT profiles=3 supported=0 exit=1\n");
            return EXIT_FAIL;
         }
         device = rebuilt_device;
         device_props = rebuilt_props;
      }
   }
   printf("instance api %u.%u.%u\n", VK_API_VERSION_MAJOR(instance_api), VK_API_VERSION_MINOR(instance_api),
          VK_API_VERSION_PATCH(instance_api));

   /* Profiles 库的入口表：只用运行期取到的 vkGetInstanceProcAddr，库不引用静态链接的 Vulkan 入口。
    * vpCreateFunctions 的校验要求 GetInstanceProcAddr、EnumerateInstanceExtensionProperties 与 CreateInstance
    * 都不为空，所以全局入口先补齐，随后 vpInitializeGlobalFunctions 再取一遍。 */
   VpFunctionsCreateInfo functions_info;
   memset(&functions_info, 0, sizeof(functions_info));
   functions_info.GetInstanceProcAddr = g_gipa;
   functions_info.EnumerateInstanceVersion = g_enumerate_instance_version;
   functions_info.EnumerateInstanceExtensionProperties =
      (PFN_vkEnumerateInstanceExtensionProperties)g_gipa(nullptr, "vkEnumerateInstanceExtensionProperties");
   functions_info.CreateInstance = g_create_instance;
   VpFunctions vp = VK_NULL_HANDLE;
   r = vpCreateFunctions(&functions_info, nullptr, &vp);
   if (r != VK_SUCCESS) {
      printf("ERROR: vpCreateFunctions returned VkResult %d\n", (int)r);
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }
   r = vpInitializeGlobalFunctions(vp, g_gipa);
   if (r != VK_SUCCESS) {
      printf("ERROR: vpInitializeGlobalFunctions returned VkResult %d\n", (int)r);
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }
   r = vpInitializeInstanceFunctions(vp, instance, VP_INSTANCE_FUNCTIONS_LOAD_KHR_GET_PHYSICAL_DEVICE_PROPERTIES2_BIT);
   if (r != VK_SUCCESS) {
      printf("ERROR: vpInitializeInstanceFunctions returned VkResult %d\n", (int)r);
      printf("RESULT profiles=3 supported=0 exit=1\n");
      return EXIT_FAIL;
   }

   const int rc = check_all_profiles(vp, instance, device, device_props);

   vpDestroyFunctions(vp, nullptr);
   g_destroy_instance(instance, nullptr);
   FreeLibrary(loader);
   return rc;
}
