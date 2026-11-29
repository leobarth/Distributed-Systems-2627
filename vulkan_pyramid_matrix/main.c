// Minimal Vulkan example: the CPU builds one 4x4 model-view-projection matrix
// per frame, and the vertex shader multiplies each vertex by it.
// The pyramid's geometry lives in the shader, so there are no vertex buffers.
//
// Build:
//   glslc shader.vert  -o vert.spv
//   glslc shader.frag  -o frag.spv
//   gcc main.c -o pyramid -lvulkan -lglfw
//
// Error handling and cleanup are reduced to the minimum on purpose.

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Set by CMake to the folder containing the compiled .spv files.
#ifndef SHADER_DIR
#define SHADER_DIR "."
#endif

#define WIDTH 800
#define HEIGHT 600
#define VERTEX_COUNT 18   // must match shader.vert

#define CHECK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) {          \
    fprintf(stderr, "%s -> VkResult %d (line %d)\n", #call, r_, __LINE__);      \
    exit(1); } } while (0)

static uint32_t* read_file(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t* data = malloc(*size);
    fread(data, 1, *size, f);
    fclose(f);
    return data;
}

static VkShaderModule load_shader(VkDevice dev, const char* path) {
    size_t size;
    uint32_t* code = read_file(path, &size);
    VkShaderModuleCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = size,
        .pCode = code,
    };
    VkShaderModule module;
    CHECK(vkCreateShaderModule(dev, &info, NULL, &module));
    free(code);
    return module;
}

static uint32_t find_memory_type(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(phys, &props);
    for (uint32_t i = 0; i < props.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & want) == want)
            return i;
    fprintf(stderr, "no suitable memory type\n");
    exit(1);
}

// ---------- Tiny 4x4 matrix helpers (column-major, like GLSL) ----------
// Element (row, col) of a matrix m is m[col * 4 + row].

// out = a * b
static void mat4_mul(float out[16], const float a[16], const float b[16]) {
    float r[16];
    for (int col = 0; col < 4; col++)
        for (int row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += a[k * 4 + row] * b[col * 4 + k];
            r[col * 4 + row] = sum;
        }
    memcpy(out, r, sizeof(r));
}

// Builds mvp = projection * view * model for the spinning, tilted pyramid.
static void make_mvp(float angle, float aspect, float out[16]) {
    float c = cosf(angle), s = sinf(angle);
    float tc = cosf(0.4f), ts = sinf(0.4f);

    // Spin around Y, then tilt around X (the same motion as the old shader math).
    float ry[16]    = {  c, 0,  -s, 0,   0, 1, 0, 0,   s, 0, c, 0,   0, 0, 0, 1 };
    float rx[16]    = {  1, 0,   0, 0,   0, tc, ts, 0,   0, -ts, tc, 0,   0, 0, 0, 1 };
    float model[16];
    mat4_mul(model, rx, ry);                       // model = Rx * Ry

    // View: move the object 6 units in front of the camera.
    float view[16]  = { 1, 0, 0, 0,   0, 1, 0, 0,   0, 0, 1, 0,   0, 0, 6, 1 };

    // Vulkan projection: f/aspect for x, -f for y (Vulkan's y points down),
    // and w = z so that the hardware performs the perspective divide.
    // The -4 offset maps depth into [0,1].
    float f = 4.0f;
    float proj[16] = { f / aspect, 0, 0, 0,   0, -f, 0, 0,   0, 0, 1, 1,   0, 0, -4, 0 };

    float pv[16];
    mat4_mul(pv, proj, view);
    mat4_mul(out, pv, model);                      // mvp = proj * view * model
}

int main(void) {
    // ---------- Window ----------
    glfwInit();
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* window = glfwCreateWindow(WIDTH, HEIGHT, "Compute-rotated pyramid", NULL, NULL);

    // ---------- Instance and surface ----------
    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);

    // Instance extensions: GLFW's list, plus on macOS the portability extension
    // that MoltenVK requires (it is not a fully conformant Vulkan implementation).
    const char* instExts[16];
    uint32_t instExtCount = 0;
    for (uint32_t i = 0; i < glfwExtCount; i++) instExts[instExtCount++] = glfwExts[i];
    VkInstanceCreateFlags instFlags = 0;
#ifdef __APPLE__
    int hasPortability = 0;
    for (uint32_t i = 0; i < glfwExtCount; i++)
        if (strcmp(glfwExts[i], "VK_KHR_portability_enumeration") == 0) hasPortability = 1;
    if (!hasPortability) instExts[instExtCount++] = "VK_KHR_portability_enumeration";
    instFlags |= 0x00000001;  // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
#endif

    VkApplicationInfo appInfo = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .apiVersion = VK_API_VERSION_1_0,
    };
    VkInstanceCreateInfo instInfo = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .flags = instFlags,
        .pApplicationInfo = &appInfo,
        .enabledExtensionCount = instExtCount,
        .ppEnabledExtensionNames = instExts,
    };
    VkInstance instance;
    CHECK(vkCreateInstance(&instInfo, NULL, &instance));

    VkSurfaceKHR surface;
    CHECK(glfwCreateWindowSurface(instance, window, NULL, &surface));

    // ---------- Physical device and queue family ----------
    // One family that does graphics, compute and presentation. Almost every GPU has one.
    VkPhysicalDevice devices[8];
    uint32_t devCount = 8;
    CHECK(vkEnumeratePhysicalDevices(instance, &devCount, devices));
    VkPhysicalDevice phys = devices[0];

    uint32_t famCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &famCount, NULL);
    if (famCount > 32) famCount = 32;
    VkQueueFamilyProperties families[32];
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &famCount, families);

    uint32_t qf = UINT32_MAX;
    for (uint32_t i = 0; i < famCount && qf == UINT32_MAX; i++) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, surface, &present);
        VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if (present && (families[i].queueFlags & need) == need) qf = i;
    }
    if (qf == UINT32_MAX) { fprintf(stderr, "no suitable queue family\n"); return 1; }

    // ---------- Logical device and queue ----------
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = qf,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };
    const char* devExts[2] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    uint32_t devExtCount = 1;
#ifdef __APPLE__
    devExts[devExtCount++] = "VK_KHR_portability_subset";  // required by MoltenVK
#endif
    VkDeviceCreateInfo devInfo = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queueInfo,
        .enabledExtensionCount = devExtCount,
        .ppEnabledExtensionNames = devExts,
    };
    VkDevice dev;
    CHECK(vkCreateDevice(phys, &devInfo, NULL, &dev));
    VkQueue queue;
    vkGetDeviceQueue(dev, qf, 0, &queue);

    // ---------- Swapchain ----------
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps);

    VkSurfaceFormatKHR formats[64];
    uint32_t fmtCount = 64;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmtCount, formats);
    VkSurfaceFormatKHR fmt = formats[0];

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) extent = (VkExtent2D){ WIDTH, HEIGHT };

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount && imageCount > caps.maxImageCount) imageCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR swInfo = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = imageCount,
        .imageFormat = fmt.format,
        .imageColorSpace = fmt.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,   // vsync, always available
        .clipped = VK_TRUE,
    };
    VkSwapchainKHR swapchain;
    CHECK(vkCreateSwapchainKHR(dev, &swInfo, NULL, &swapchain));

    VkImage images[8];
    uint32_t nImages = 8;
    CHECK(vkGetSwapchainImagesKHR(dev, swapchain, &nImages, images));

    VkImageView views[8];
    for (uint32_t i = 0; i < nImages; i++) {
        VkImageViewCreateInfo vi = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = fmt.format,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        CHECK(vkCreateImageView(dev, &vi, NULL, &views[i]));
    }

    // ---------- Depth buffer (so the pyramid's faces overlap correctly) ----------
    VkFormat depthFormat = VK_FORMAT_D32_SFLOAT;
    VkImageCreateInfo dimgInfo = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = depthFormat,
        .extent = { extent.width, extent.height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImage depthImage;
    CHECK(vkCreateImage(dev, &dimgInfo, NULL, &depthImage));

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, depthImage, &req);
    VkMemoryAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = find_memory_type(phys, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VkDeviceMemory depthMem;
    CHECK(vkAllocateMemory(dev, &alloc, NULL, &depthMem));
    CHECK(vkBindImageMemory(dev, depthImage, depthMem, 0));

    VkImageViewCreateInfo dviewInfo = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = depthImage,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = depthFormat,
        .subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 },
    };
    VkImageView depthView;
    CHECK(vkCreateImageView(dev, &dviewInfo, NULL, &depthView));

    // ---------- Pipeline layout ----------
    // Push constant: the 4x4 model-view-projection matrix (64 bytes), read by the vertex shader.
    VkPushConstantRange pushRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, 16 * sizeof(float) };
    VkPipelineLayoutCreateInfo gfxLayoutInfo = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pushRange,
    };
    VkPipelineLayout gfxLayout;
    CHECK(vkCreatePipelineLayout(dev, &gfxLayoutInfo, NULL, &gfxLayout));

    // ---------- Render pass: one color attachment (swapchain) and one depth attachment ----------
    VkAttachmentDescription att[2] = {
        {
            .format = fmt.format,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        },
        {
            .format = depthFormat,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        },
    };
    VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depthRef = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpass = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorRef,
        .pDepthStencilAttachment = &depthRef,
    };
    VkSubpassDependency dep = {
        .srcSubpass = VK_SUBPASS_EXTERNAL,
        .dstSubpass = 0,
        .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
    };
    VkRenderPassCreateInfo rpInfo = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 2,
        .pAttachments = att,
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 1,
        .pDependencies = &dep,
    };
    VkRenderPass renderPass;
    CHECK(vkCreateRenderPass(dev, &rpInfo, NULL, &renderPass));

    VkFramebuffer framebuffers[8];
    for (uint32_t i = 0; i < nImages; i++) {
        VkImageView attachments[2] = { views[i], depthView };
        VkFramebufferCreateInfo fbInfo = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = renderPass,
            .attachmentCount = 2,
            .pAttachments = attachments,
            .width = extent.width,
            .height = extent.height,
            .layers = 1,
        };
        CHECK(vkCreateFramebuffer(dev, &fbInfo, NULL, &framebuffers[i]));
    }

    // ---------- Graphics pipeline: no vertex input, the data comes from the storage buffer ----------
    VkShaderModule vertMod = load_shader(dev, SHADER_DIR "/vert.spv");
    VkShaderModule fragMod = load_shader(dev, SHADER_DIR "/frag.spv");

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vertMod, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fragMod, .pName = "main" },
    };
    VkPipelineVertexInputStateCreateInfo vertexInput = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    };
    VkPipelineInputAssemblyStateCreateInfo inputAsm = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    VkViewport viewport = { 0, 0, (float)extent.width, (float)extent.height, 0.0f, 1.0f };
    VkRect2D scissor = { { 0, 0 }, extent };
    VkPipelineViewportStateCreateInfo viewportState = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .pViewports = &viewport,
        .scissorCount = 1,  .pScissors = &scissor,
    };
    VkPipelineRasterizationStateCreateInfo raster = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,       // no culling, so winding order doesn't matter
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo msaa = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkPipelineDepthStencilStateCreateInfo depthState = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE,
        .depthWriteEnable = VK_TRUE,
        .depthCompareOp = VK_COMPARE_OP_LESS,
    };
    VkPipelineColorBlendAttachmentState blendAtt = {
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    VkPipelineColorBlendStateCreateInfo blend = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &blendAtt,
    };
    VkGraphicsPipelineCreateInfo gpInfo = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &vertexInput,
        .pInputAssemblyState = &inputAsm,
        .pViewportState = &viewportState,
        .pRasterizationState = &raster,
        .pMultisampleState = &msaa,
        .pDepthStencilState = &depthState,
        .pColorBlendState = &blend,
        .layout = gfxLayout,
        .renderPass = renderPass,
        .subpass = 0,
    };
    VkPipeline gfxPipe;
    CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpInfo, NULL, &gfxPipe));

    // ---------- Command buffer and synchronization ----------
    VkCommandPoolCreateInfo poolCI = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = qf,
    };
    VkCommandPool cmdPool;
    CHECK(vkCreateCommandPool(dev, &poolCI, NULL, &cmdPool));

    VkCommandBufferAllocateInfo cbAlloc = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = cmdPool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cmd;
    CHECK(vkAllocateCommandBuffers(dev, &cbAlloc, &cmd));

    VkSemaphoreCreateInfo semInfo = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkSemaphore imageAvailable, renderFinished;
    CHECK(vkCreateSemaphore(dev, &semInfo, NULL, &imageAvailable));
    CHECK(vkCreateSemaphore(dev, &semInfo, NULL, &renderFinished));

    VkFenceCreateInfo fenceInfo = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    VkFence inFlight;
    CHECK(vkCreateFence(dev, &fenceInfo, NULL, &inFlight));

    VkClearValue clears[2];
    clears[0].color = (VkClearColorValue){ .float32 = { 0.05f, 0.05f, 0.1f, 1.0f } };
    clears[1].depthStencil = (VkClearDepthStencilValue){ 1.0f, 0 };

    // ---------- Main loop ----------
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        // Wait until the previous frame is done so the buffer is free to reuse.
        vkWaitForFences(dev, 1, &inFlight, VK_TRUE, UINT64_MAX);
        vkResetFences(dev, 1, &inFlight);

        uint32_t imageIndex;
        vkAcquireNextImageKHR(dev, swapchain, UINT64_MAX, imageAvailable, VK_NULL_HANDLE, &imageIndex);

        float mvp[16];
        make_mvp((float)glfwGetTime(), (float)extent.width / (float)extent.height, mvp);

        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo beginInfo = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        vkBeginCommandBuffer(cmd, &beginInfo);

        // Draw the pyramid. The vertex shader applies the matrix to each vertex.
        VkRenderPassBeginInfo rpBegin = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = renderPass,
            .framebuffer = framebuffers[imageIndex],
            .renderArea = { { 0, 0 }, extent },
            .clearValueCount = 2,
            .pClearValues = clears,
        };
        vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfxPipe);
        vkCmdPushConstants(cmd, gfxLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mvp), mvp);
        vkCmdDraw(cmd, VERTEX_COUNT, 1, 0, 0);
        vkCmdEndRenderPass(cmd);

        vkEndCommandBuffer(cmd);

        // Submit: wait for the swapchain image, run the work, signal when rendering is done.
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &imageAvailable,
            .pWaitDstStageMask = &waitStage,
            .commandBufferCount = 1,
            .pCommandBuffers = &cmd,
            .signalSemaphoreCount = 1,
            .pSignalSemaphores = &renderFinished,
        };
        CHECK(vkQueueSubmit(queue, 1, &submit, inFlight));

        VkPresentInfoKHR present = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &renderFinished,
            .swapchainCount = 1,
            .pSwapchains = &swapchain,
            .pImageIndices = &imageIndex,
        };
        vkQueuePresentKHR(queue, &present);
    }

    // Cleanup is omitted for brevity: the OS reclaims everything when the process exits.
    vkDeviceWaitIdle(dev);
    glfwTerminate();
    return 0;
}
