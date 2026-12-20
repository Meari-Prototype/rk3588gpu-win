/*
 * vkcompute-linux.c：来宾里的最小 Vulkan 计算程序。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 用途：在 WSL 发行版里核对 PanVK 能经加载器建实例、取物理设备、建设备、建缓冲、
 * 提交一笔计算并读回结果。没有画面，不绘制任何内容。
 *
 * 加载器经 dlopen("libvulkan.so.1") 动态取入口，来宾里不需要 Vulkan 开发包；编译时用
 * mesa 树的 include/vulkan 头。mesa/tests/vkcompute/vkcompute.c 用了 windows.h 与 io.h，
 * Linux 编不过，因此单独写这一份。
 *
 * 程序只跑一次，对象在进程退出时由系统回收，不做逐项销毁，避免每个失败分支重复清理。
 *
 * 输出：INFO 行给出设备名与队列族；末行 RESULT devices=… queue_family=… words=… pass=… fail=…。
 * fail 不为 0 时退出码 1。
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>

#include <vulkan/vulkan.h>

#define WORD_COUNT 256u          /* 缓冲里的 32 位字数，须是 LOCAL_SIZE 的整数倍 */
#define LOCAL_SIZE 64u
#define MAX_DEVICES 8u
#define MAX_QUEUE_FAMILIES 16u

/* compute.comp 的 SPIR-V（glslangValidator -V --target-env vulkan1.0）：
 * local_size_x=64，data.v[i] = data.v[i] * 2 + 1。 */
static const uint32_t kSpirv[] = {
    0x07230203, 0x00010000, 0x0008000b, 0x00000022, 0x00000000, 0x00020011,
    0x00000001, 0x0006000b, 0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e,
    0x00000000, 0x0003000e, 0x00000000, 0x00000001, 0x0006000f, 0x00000005,
    0x00000004, 0x6e69616d, 0x00000000, 0x0000000b, 0x00060010, 0x00000004,
    0x00000011, 0x00000040, 0x00000001, 0x00000001, 0x00030003, 0x00000002,
    0x000001c2, 0x00040005, 0x00000004, 0x6e69616d, 0x00000000, 0x00030005,
    0x00000008, 0x00000069, 0x00080005, 0x0000000b, 0x475f6c67, 0x61626f6c,
    0x766e496c, 0x7461636f, 0x496e6f69, 0x00000044, 0x00040005, 0x00000011,
    0x61746144, 0x00000000, 0x00040006, 0x00000011, 0x00000000, 0x00000076,
    0x00040005, 0x00000013, 0x61746164, 0x00000000, 0x00040047, 0x0000000b,
    0x0000000b, 0x0000001c, 0x00040047, 0x00000010, 0x00000006, 0x00000004,
    0x00030047, 0x00000011, 0x00000003, 0x00050048, 0x00000011, 0x00000000,
    0x00000023, 0x00000000, 0x00040047, 0x00000013, 0x00000021, 0x00000000,
    0x00040047, 0x00000013, 0x00000022, 0x00000000, 0x00040047, 0x00000021,
    0x0000000b, 0x00000019, 0x00020013, 0x00000002, 0x00030021, 0x00000003,
    0x00000002, 0x00040015, 0x00000006, 0x00000020, 0x00000000, 0x00040020,
    0x00000007, 0x00000007, 0x00000006, 0x00040017, 0x00000009, 0x00000006,
    0x00000003, 0x00040020, 0x0000000a, 0x00000001, 0x00000009, 0x0004003b,
    0x0000000a, 0x0000000b, 0x00000001, 0x0004002b, 0x00000006, 0x0000000c,
    0x00000000, 0x00040020, 0x0000000d, 0x00000001, 0x00000006, 0x0003001d,
    0x00000010, 0x00000006, 0x0003001e, 0x00000011, 0x00000010, 0x00040020,
    0x00000012, 0x00000002, 0x00000011, 0x0004003b, 0x00000012, 0x00000013,
    0x00000002, 0x00040015, 0x00000014, 0x00000020, 0x00000001, 0x0004002b,
    0x00000014, 0x00000015, 0x00000000, 0x00040020, 0x00000018, 0x00000002,
    0x00000006, 0x0004002b, 0x00000006, 0x0000001b, 0x00000002, 0x0004002b,
    0x00000006, 0x0000001d, 0x00000001, 0x0004002b, 0x00000006, 0x00000020,
    0x00000040, 0x0006002c, 0x00000009, 0x00000021, 0x00000020, 0x0000001d,
    0x0000001d, 0x00050036, 0x00000002, 0x00000004, 0x00000000, 0x00000003,
    0x000200f8, 0x00000005, 0x0004003b, 0x00000007, 0x00000008, 0x00000007,
    0x00050041, 0x0000000d, 0x0000000e, 0x0000000b, 0x0000000c, 0x0004003d,
    0x00000006, 0x0000000f, 0x0000000e, 0x0003003e, 0x00000008, 0x0000000f,
    0x0004003d, 0x00000006, 0x00000016, 0x00000008, 0x0004003d, 0x00000006,
    0x00000017, 0x00000008, 0x00060041, 0x00000018, 0x00000019, 0x00000013,
    0x00000015, 0x00000017, 0x0004003d, 0x00000006, 0x0000001a, 0x00000019,
    0x00050084, 0x00000006, 0x0000001c, 0x0000001a, 0x0000001b, 0x00050080,
    0x00000006, 0x0000001e, 0x0000001c, 0x0000001d, 0x00060041, 0x00000018,
    0x0000001f, 0x00000013, 0x00000015, 0x00000016, 0x0003003e, 0x0000001f,
    0x0000001e, 0x000100fd, 0x00010038,
};

static int g_pass;
static int g_fail;

/* 失败写出阶段、字段与取值；由调用方决定是否继续。 */
static void FailNum(const char *Stage, const char *Field, long Value)
{
    printf("FAIL stage=%s field=%s value=%ld\n", Stage, Field, Value);
    g_fail++;
}

static void FailText(const char *Stage, const char *Field, const char *Value)
{
    printf("FAIL stage=%s field=%s value=%s\n", Stage, Field, Value);
    g_fail++;
}

/* 经加载器取入口，声明一个局部函数指针；取不到时跳到 out 并写 FAIL。 */
#define LOAD(inst, fn)                                                    \
    PFN_##fn fn##_p = (PFN_##fn)gipa((inst), #fn);                        \
    if (!fn##_p) {                                                        \
        FailText("loader", #fn, "missing");                               \
        goto out;                                                         \
    }

int main(void)
{
    uint32_t device_count = 0;
    uint32_t queue_family = 0;
    void *mapped = NULL;

    void *lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        FailText("dlopen", "dlerror", dlerror());
        goto out;
    }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    if (!gipa) {
        FailText("dlsym", "vkGetInstanceProcAddr", "missing");
        goto out;
    }

    LOAD(NULL, vkCreateInstance);

    VkApplicationInfo app = {0};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "vkcompute-linux";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo instance_info = {0};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    VkResult result = vkCreateInstance_p(&instance_info, NULL, &instance);
    if (result != VK_SUCCESS) {
        FailNum("create-instance", "result", (long)result);
        goto out;
    }

    LOAD(instance, vkEnumeratePhysicalDevices);
    LOAD(instance, vkGetPhysicalDeviceProperties);
    LOAD(instance, vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD(instance, vkGetPhysicalDeviceMemoryProperties);
    LOAD(instance, vkCreateDevice);
    LOAD(instance, vkGetDeviceQueue);
    LOAD(instance, vkCreateBuffer);
    LOAD(instance, vkGetBufferMemoryRequirements);
    LOAD(instance, vkAllocateMemory);
    LOAD(instance, vkBindBufferMemory);
    LOAD(instance, vkMapMemory);
    LOAD(instance, vkCreateDescriptorSetLayout);
    LOAD(instance, vkCreatePipelineLayout);
    LOAD(instance, vkCreateShaderModule);
    LOAD(instance, vkCreateComputePipelines);
    LOAD(instance, vkCreateDescriptorPool);
    LOAD(instance, vkAllocateDescriptorSets);
    LOAD(instance, vkUpdateDescriptorSets);
    LOAD(instance, vkCreateCommandPool);
    LOAD(instance, vkAllocateCommandBuffers);
    LOAD(instance, vkBeginCommandBuffer);
    LOAD(instance, vkCmdBindPipeline);
    LOAD(instance, vkCmdBindDescriptorSets);
    LOAD(instance, vkCmdDispatch);
    LOAD(instance, vkCmdPipelineBarrier);
    LOAD(instance, vkEndCommandBuffer);
    LOAD(instance, vkQueueSubmit);
    LOAD(instance, vkQueueWaitIdle);

    result = vkEnumeratePhysicalDevices_p(instance, &device_count, NULL);
    if (result != VK_SUCCESS || device_count == 0) {
        FailNum("physical-devices", "result", (long)result);
        FailNum("physical-devices", "count", (long)device_count);
        goto out;
    }
    if (device_count > MAX_DEVICES)
        device_count = MAX_DEVICES;
    VkPhysicalDevice devices[MAX_DEVICES];
    result = vkEnumeratePhysicalDevices_p(instance, &device_count, devices);
    if (result != VK_SUCCESS) {
        FailNum("physical-devices", "result", (long)result);
        goto out;
    }

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties_p(devices[0], &props);
    printf("INFO device=%s api=%u.%u.%u\n", props.deviceName,
           VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
           VK_API_VERSION_PATCH(props.apiVersion));

    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties_p(devices[0], &family_count, NULL);
    if (family_count > MAX_QUEUE_FAMILIES)
        family_count = MAX_QUEUE_FAMILIES;
    VkQueueFamilyProperties families[MAX_QUEUE_FAMILIES];
    vkGetPhysicalDeviceQueueFamilyProperties_p(devices[0], &family_count, families);
    int found = 0;
    for (uint32_t i = 0; i < family_count; i++) {
        if (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
            queue_family = i;
            found = 1;
            break;
        }
    }
    if (!found) {
        FailNum("queue-family", "count", (long)family_count);
        goto out;
    }

    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info = {0};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info = {0};
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    VkDevice device = VK_NULL_HANDLE;
    result = vkCreateDevice_p(devices[0], &device_info, NULL, &device);
    if (result != VK_SUCCESS) {
        FailNum("create-device", "result", (long)result);
        goto out;
    }
    VkQueue queue = VK_NULL_HANDLE;
    vkGetDeviceQueue_p(device, queue_family, 0, &queue);

    VkBufferCreateInfo buffer_info = {0};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = WORD_COUNT * sizeof(uint32_t);
    buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    result = vkCreateBuffer_p(device, &buffer_info, NULL, &buffer);
    if (result != VK_SUCCESS) {
        FailNum("create-buffer", "result", (long)result);
        goto out;
    }

    VkMemoryRequirements requirements;
    vkGetBufferMemoryRequirements_p(device, buffer, &requirements);
    VkPhysicalDeviceMemoryProperties memory_properties;
    vkGetPhysicalDeviceMemoryProperties_p(devices[0], &memory_properties);
    uint32_t memory_type = UINT32_MAX;
    for (uint32_t i = 0; i < memory_properties.memoryTypeCount; i++) {
        VkMemoryPropertyFlags flags = memory_properties.memoryTypes[i].propertyFlags;
        if ((requirements.memoryTypeBits & (1u << i)) &&
            (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
            (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            memory_type = i;
            break;
        }
    }
    if (memory_type == UINT32_MAX) {
        FailNum("memory-type", "bits", (long)requirements.memoryTypeBits);
        goto out;
    }

    VkMemoryAllocateInfo allocate_info = {0};
    allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate_info.allocationSize = requirements.size;
    allocate_info.memoryTypeIndex = memory_type;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    result = vkAllocateMemory_p(device, &allocate_info, NULL, &memory);
    if (result != VK_SUCCESS) {
        FailNum("allocate-memory", "result", (long)result);
        goto out;
    }
    result = vkBindBufferMemory_p(device, buffer, memory, 0);
    if (result != VK_SUCCESS) {
        FailNum("bind-memory", "result", (long)result);
        goto out;
    }
    result = vkMapMemory_p(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped);
    if (result != VK_SUCCESS) {
        FailNum("map-memory", "result", (long)result);
        goto out;
    }
    uint32_t *words = (uint32_t *)mapped;
    for (uint32_t i = 0; i < WORD_COUNT; i++)
        words[i] = i;

    VkDescriptorSetLayoutBinding binding = {0};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo layout_info = {0};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &binding;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    result = vkCreateDescriptorSetLayout_p(device, &layout_info, NULL, &set_layout);
    if (result != VK_SUCCESS) {
        FailNum("descriptor-set-layout", "result", (long)result);
        goto out;
    }
    VkPipelineLayoutCreateInfo pipeline_layout_info = {0};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &set_layout;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    result = vkCreatePipelineLayout_p(device, &pipeline_layout_info, NULL, &pipeline_layout);
    if (result != VK_SUCCESS) {
        FailNum("pipeline-layout", "result", (long)result);
        goto out;
    }

    VkShaderModuleCreateInfo shader_info = {0};
    shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shader_info.codeSize = sizeof(kSpirv);
    shader_info.pCode = kSpirv;
    VkShaderModule shader = VK_NULL_HANDLE;
    result = vkCreateShaderModule_p(device, &shader_info, NULL, &shader);
    if (result != VK_SUCCESS) {
        FailNum("shader-module", "result", (long)result);
        goto out;
    }
    VkComputePipelineCreateInfo compute_info = {0};
    compute_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    compute_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    compute_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    compute_info.stage.module = shader;
    compute_info.stage.pName = "main";
    compute_info.layout = pipeline_layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    result = vkCreateComputePipelines_p(device, VK_NULL_HANDLE, 1, &compute_info, NULL, &pipeline);
    if (result != VK_SUCCESS) {
        FailNum("compute-pipeline", "result", (long)result);
        goto out;
    }

    VkDescriptorPoolSize pool_size = {0};
    pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    pool_size.descriptorCount = 1;
    VkDescriptorPoolCreateInfo pool_info = {0};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    result = vkCreateDescriptorPool_p(device, &pool_info, NULL, &descriptor_pool);
    if (result != VK_SUCCESS) {
        FailNum("descriptor-pool", "result", (long)result);
        goto out;
    }
    VkDescriptorSetAllocateInfo set_info = {0};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    set_info.descriptorPool = descriptor_pool;
    set_info.descriptorSetCount = 1;
    set_info.pSetLayouts = &set_layout;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    result = vkAllocateDescriptorSets_p(device, &set_info, &descriptor_set);
    if (result != VK_SUCCESS) {
        FailNum("descriptor-set", "result", (long)result);
        goto out;
    }
    VkDescriptorBufferInfo buffer_binding = {0};
    buffer_binding.buffer = buffer;
    buffer_binding.range = VK_WHOLE_SIZE;
    VkWriteDescriptorSet write = {0};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = descriptor_set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &buffer_binding;
    vkUpdateDescriptorSets_p(device, 1, &write, 0, NULL);

    VkCommandPoolCreateInfo command_pool_info = {0};
    command_pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    command_pool_info.queueFamilyIndex = queue_family;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    result = vkCreateCommandPool_p(device, &command_pool_info, NULL, &command_pool);
    if (result != VK_SUCCESS) {
        FailNum("command-pool", "result", (long)result);
        goto out;
    }
    VkCommandBufferAllocateInfo command_info = {0};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = command_pool;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    result = vkAllocateCommandBuffers_p(device, &command_info, &command);
    if (result != VK_SUCCESS) {
        FailNum("command-buffer", "result", (long)result);
        goto out;
    }
    VkCommandBufferBeginInfo begin_info = {0};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    result = vkBeginCommandBuffer_p(command, &begin_info);
    if (result != VK_SUCCESS) {
        FailNum("begin-command-buffer", "result", (long)result);
        goto out;
    }
    vkCmdBindPipeline_p(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets_p(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1,
                              &descriptor_set, 0, NULL);
    vkCmdDispatch_p(command, WORD_COUNT / LOCAL_SIZE, 1, 1);
    VkMemoryBarrier barrier = {0};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier_p(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
    result = vkEndCommandBuffer_p(command);
    if (result != VK_SUCCESS) {
        FailNum("end-command-buffer", "result", (long)result);
        goto out;
    }
    VkSubmitInfo submit_info = {0};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command;
    result = vkQueueSubmit_p(queue, 1, &submit_info, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        FailNum("queue-submit", "result", (long)result);
        goto out;
    }
    result = vkQueueWaitIdle_p(queue);
    if (result != VK_SUCCESS) {
        FailNum("queue-wait", "result", (long)result);
        goto out;
    }

    for (uint32_t i = 0; i < WORD_COUNT; i++) {
        uint32_t expected = i * 2u + 1u;
        if (words[i] == expected) {
            g_pass++;
        } else {
            printf("MISMATCH index=%u got=%u expect=%u\n", i, words[i], expected);
            g_fail++;
        }
    }

out:
    printf("RESULT devices=%u queue_family=%u words=%u pass=%d fail=%d\n", device_count,
           queue_family, WORD_COUNT, g_pass, g_fail);
    return g_fail ? 1 : 0;
}
