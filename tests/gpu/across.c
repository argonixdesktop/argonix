// across.c DRAWS SHOWS CARD - what a program draws on the one GPU arrives, colour for colour, when the compositor's renderer on
// the other shows it. The picture goes over in a plain buffer the drawing GPU copies into, as the drivers' own window code does
// on a laptop with two GPUs. DRAWS and SHOWS are render nodes, CARD is the card of SHOWS. Off screen
#include <fcntl.h>
#include <pixman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include <wld/drm.h>
#include <wld/wld.h>
#define W 320
#define H 200
#define DO(x) do { VkResult e_ = (x); if (e_ != VK_SUCCESS) { printf("FAIL: %s gives %d\n", #x, e_); return 1; } } while (0)
static uint32_t p[W * H];

int main(int c, char **v)
{
    int card = open(v[3], O_RDWR | O_CLOEXEC);
    struct wld_renderer *r = wld_gl_create_renderer_on(v[2]);
    struct wld_context *context = wld_drm_create_context(card);
    if (!r || !context) { puts("FAIL: no renderer"); return 1; }
    printf("%s shows\n", wld_gl_renderer_name(r));

    VkInstance in;
    DO(vkCreateInstance(&(VkInstanceCreateInfo){ .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo =
        &(VkApplicationInfo){ .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 } }, NULL, &in));
    VkPhysicalDevice all[8], g = NULL; uint32_t n = 8; struct stat st;
    vkEnumeratePhysicalDevices(in, &n, all); stat(v[1], &st);
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceDrmPropertiesEXT drm = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT };
        VkPhysicalDeviceProperties2 q = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &drm };
        vkGetPhysicalDeviceProperties2(all[i], &q);
        if (drm.hasRender && drm.renderMinor == minor(st.st_rdev)) { g = all[i]; printf("%s draws\n", q.properties.deviceName); }
    }
    if (!g) { printf("FAIL: no Vulkan on %s\n", v[1]); return 1; }
    VkDevice d; VkQueue q; float one = 1;
    const char *ext[] = { "VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf", "VK_EXT_image_drm_format_modifier" };
    DO(vkCreateDevice(g, &(VkDeviceCreateInfo){ .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos =
        &(VkDeviceQueueCreateInfo){ .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &one },
        .enabledExtensionCount = 3, .ppEnabledExtensionNames = ext }, NULL, &d));
    vkGetDeviceQueue(d, 0, 0, &q);
    uint64_t linear = 0; VkImage im; VkDeviceMemory mem; VkMemoryRequirements need; VkPhysicalDeviceMemoryProperties kinds;
    VkExternalMemoryImageCreateInfo ex = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
    VkImageDrmFormatModifierListCreateInfoEXT ml = { .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT, .pNext = &ex, .drmFormatModifierCount = 1, .pDrmFormatModifiers = &linear };
    DO(vkCreateImage(d, &(VkImageCreateInfo){ .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &ml, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM,
        .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT, .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT }, NULL, &im));
    vkGetImageMemoryRequirements(d, im, &need); vkGetPhysicalDeviceMemoryProperties(g, &kinds);
    // memory of the computer rather than of the card, the other GPU cannot always read the latter
    uint32_t kind = 32;
    for (uint32_t i = 0; i < kinds.memoryTypeCount; i++)
        if ((need.memoryTypeBits >> i & 1) && (kind == 32 || !(kinds.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) kind = i;
    VkMemoryDedicatedAllocateInfo own = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = im };
    VkExportMemoryAllocateInfo out = { .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, .pNext = &own, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
    DO(vkAllocateMemory(d, &(VkMemoryAllocateInfo){ .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &out, .allocationSize = need.size, .memoryTypeIndex = kind }, NULL, &mem));
    DO(vkBindImageMemory(d, im, mem, 0));
    VkSubresourceLayout lay; int fd;
    vkGetImageSubresourceLayout(d, im, &(VkImageSubresource){ .aspectMask = VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT }, &lay);
    PFN_vkGetMemoryFdKHR get = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(d, "vkGetMemoryFdKHR");
    DO(get(d, &(VkMemoryGetFdInfoKHR){ .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, .memory = mem, .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT }, &fd));

    struct wld_buffer *w = wld_gl_import_dmabuf(r, &(struct wld_dmabuf_plane){ fd, (uint32_t)lay.offset, (uint32_t)lay.rowPitch }, 1, W, H, WLD_FORMAT_ARGB8888, 0);
    printf("%s: the showing GPU takes the program's buffer, a line of %d bytes\n", w ? "PASS" : "FAIL", (int)lay.rowPitch);
    // the kinds of display buffer in the compositor's own order
    struct wld_buffer *frame = NULL;
    for (int k = 0; k < 3 && !frame; k++) {
        enum wld_drm_scanout kind_[] = { WLD_DRM_SCANOUT_GPU, WLD_DRM_SCANOUT_LINEAR, WLD_DRM_SCANOUT_CPU };
        if (!wld_drm_set_scanout(context, kind_[k]) || !(frame = wld_create_buffer(context, W, H, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT))) continue;
        if (!wld_set_target_buffer(r, frame)) { wld_buffer_unreference(frame); frame = NULL; }
    }
    if (!w || !frame) { puts("FAIL: no frame"); return 1; }
    VkCommandPool pool; VkCommandBuffer cb;
    DO(vkCreateCommandPool(d, &(VkCommandPoolCreateInfo){ .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }, NULL, &pool));
    DO(vkAllocateCommandBuffers(d, &(VkCommandBufferAllocateInfo){ .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1 }, &cb));
    int wrong = 0;
    for (int i = 0; i < 60; i++) {
        unsigned char want[3] = { (unsigned char)(i * 4), (unsigned char)(255 - i * 3), 60 };
        VkImageSubresourceRange whole = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = im, .subresourceRange = whole };
        DO(vkBeginCommandBuffer(cb, &(VkCommandBufferBeginInfo){ .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }));
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        vkCmdClearColorImage(cb, im, VK_IMAGE_LAYOUT_GENERAL, &(VkClearColorValue){ .float32 = { want[0] / 255.f, want[1] / 255.f, want[2] / 255.f, 1 } }, 1, &whole);
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b.dstAccessMask = 0; b.oldLayout = VK_IMAGE_LAYOUT_GENERAL; b.srcQueueFamilyIndex = 0; b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        DO(vkEndCommandBuffer(cb));
        DO(vkQueueSubmit(q, 1, &(VkSubmitInfo){ .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb }, NULL));
        DO(vkQueueWaitIdle(q));
        pixman_region32_union_rect(&frame->damage, &frame->damage, 0, 0, W, H);
        wld_set_target_buffer(r, frame);
        wld_copy_rectangle(r, w, 0, 0, 0, 0, W, H);
        wld_flush(r);
        if (!wld_gl_read_target(r, frame, 0, 0, W, H, p, W * 4)) { puts("FAIL: the frame cannot be read"); return 1; }
        for (int k = 0; k < 5; k++) {
            uint32_t s = k == 4 ? p[H / 2 * W + W / 2] : p[(k & 1 ? H - 1 : 0) * W + (k & 2 ? W - 1 : 0)];
            if (abs((int)(s >> 16 & 255) - want[0]) > 1 || abs((int)(s >> 8 & 255) - want[1]) > 1 || abs((int)(s & 255) - want[2]) > 1) wrong++;
        }
    }
    printf("%s: 60 pictures, %d of 300 points wrong%s\n", wrong || wld_gl_failed(r) ? "FAIL" : "PASS", wrong, wld_gl_failed(r) ? ", drawing error" : "");
    return wrong != 0;
}
