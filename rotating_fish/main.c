// Minimal Vulkan example: a COMPUTE shader rotates a pyramid every frame,
// and GRAPHICS shaders draw the result. Both share one storage buffer.
//
// Build:
//   glslc compute.comp -o compute.spv
//   glslc shader.vert  -o vert.spv
//   glslc shader.frag  -o frag.spv
//   gcc main.c -o pyramid -lvulkan -lglfw
//
// Error handling and cleanup are reduced to the minimum on purpose.

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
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
#define VERTEX_COUNT 18   // must match compute.comp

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

typedef struct {
	float x, y, z;
} Vec3;

typedef struct {
	float pos[4];
	float color[4];
} ObjVertex;

static int resolve_obj_index(int raw, int posCount) {
	if (raw > 0) return raw - 1;
	if (raw < 0) return posCount + raw;
	return -1;
}

static void normalize_obj_vertices(ObjVertex* verts, uint32_t count) {
	if (count == 0) return;

	float minX = verts[0].pos[0], maxX = minX;
	float minY = verts[0].pos[1], maxY = minY;
	float minZ = verts[0].pos[2], maxZ = minZ;

	for (uint32_t i = 1; i < count; i++) {
		float x = verts[i].pos[0];
		float y = verts[i].pos[1];
		float z = verts[i].pos[2];
		if (x < minX) minX = x; if (x > maxX) maxX = x;
		if (y < minY) minY = y; if (y > maxY) maxY = y;
		if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;
	}

	float cx = 0.5f * (minX + maxX);
	float cy = 0.5f * (minY + maxY);
	float cz = 0.5f * (minZ + maxZ);

	float spanX = maxX - minX;
	float spanY = maxY - minY;
	float spanZ = maxZ - minZ;
	float maxSpan = spanX;
	if (spanY > maxSpan) maxSpan = spanY;
	if (spanZ > maxSpan) maxSpan = spanZ;

	// Scales the largest span to around 2 units.
	float scale = (maxSpan > 1e-6f) ? (2.0f / maxSpan) : 1.0f;

	for (uint32_t i = 0; i < count; i++) {
		verts[i].pos[0] = (verts[i].pos[0] - cx) * scale;
		verts[i].pos[1] = (verts[i].pos[1] - cy) * scale;
		verts[i].pos[2] = (verts[i].pos[2] - cz) * scale;
		verts[i].pos[3] = 1.0f;
	}
}

static int load_obj_triangles(const char* path, ObjVertex** outVerts, uint32_t* outCount) {
	FILE* f = fopen(path, "r");
	if (!f) {
		perror(path);
		return 0;
	}

	Vec3* pos = NULL;
	int posCap = 0, posCount = 0;

	ObjVertex* verts = NULL;
	int vCap = 0, vCount = 0;

	char line[1024];
	while (fgets(line, sizeof(line), f)) {
		if (line[0] == 'v' && (line[1] == ' ' || line[1] == '\t')) {
			Vec3 p;
			if (sscanf(line + 1, "%f %f %f", &p.x, &p.y, &p.z) == 3) {
				if (posCount == posCap) {
					posCap = posCap ? posCap * 2 : 256;
					pos = realloc(pos, (size_t)posCap * sizeof(Vec3));
				}
				pos[posCount++] = p;
			}
		} else if (line[0] == 'f' && (line[1] == ' ' || line[1] == '\t')) {
			int faceIdx[64];
			int n = 0;
			char* tok = strtok(line + 1, " \t\r\n");
			while (tok && n < 64) {
				int rawIdx = 0;
				if (sscanf(tok, "%d", &rawIdx) == 1) {
					int idx = resolve_obj_index(rawIdx, posCount);
					if (idx >= 0 && idx < posCount) {
						faceIdx[n++] = idx;
					}
				}
				tok = strtok(NULL, " \t\r\n");
			}

			for (int k = 1; k + 1 < n; k++) {
				int tri[3] = { faceIdx[0], faceIdx[k], faceIdx[k + 1] };
				for (int t = 0; t < 3; t++) {
					if (vCount == vCap) {
						vCap = vCap ? vCap * 2 : 1024;
						verts = realloc(verts, (size_t)vCap * sizeof(ObjVertex));
					}
					Vec3 p = pos[tri[t]];
					ObjVertex v = {
						.pos = { p.x, p.y, p.z, 1.0f },
						.color = { 1.0f, 1.0f, 1.0f, 1.0f },
					};
					verts[vCount++] = v;
				}
			}
		}
	}

	fclose(f);
	free(pos);

	if (vCount == 0) {
		free(verts);
		fprintf(stderr, "No vertices found in OBJ-file: %s\n", path);
		return 0;
	}

	normalize_obj_vertices(verts, (uint32_t)vCount);
	*outVerts = verts;
	*outCount = (uint32_t)vCount;
	return 1;
}

int main(int argc, char** argv) {
	const char* objPath = (argc > 1) ? argv[1] : "model.obj";

	ObjVertex* meshVerts = NULL;
	uint32_t vertexCount = 0;
	if (!load_obj_triangles(objPath, &meshVerts, &vertexCount)) {
		return 1;
	}

	VkDeviceSize bufferSize = (VkDeviceSize)vertexCount * sizeof(ObjVertex);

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

    // ---------- Output storage buffer (compute writes, vertex reads) ----------
    VkBufferCreateInfo outBufInfo = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = bufferSize,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkBuffer vbuf;
    CHECK(vkCreateBuffer(dev, &outBufInfo, NULL, &vbuf));
    vkGetBufferMemoryRequirements(dev, vbuf, &req);
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = find_memory_type(phys, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory vmem;
    CHECK(vkAllocateMemory(dev, &alloc, NULL, &vmem));
    CHECK(vkBindBufferMemory(dev, vbuf, vmem, 0));
    
    // ---------- Input storage buffer (CPU uploads OBJ vertices, compute reads) ----------
    VkBufferCreateInfo inBufInfo = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = bufferSize,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkBuffer inBuf;
    CHECK(vkCreateBuffer(dev, &inBufInfo, NULL, &inBuf));
    vkGetBufferMemoryRequirements(dev, inBuf, &req);
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = find_memory_type(
        phys,
        req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
    );
    VkDeviceMemory inMem;
    CHECK(vkAllocateMemory(dev, &alloc, NULL, &inMem));
    CHECK(vkBindBufferMemory(dev, inBuf, inMem, 0));
    
    void* mapped = NULL;
    CHECK(vkMapMemory(dev, inMem, 0, bufferSize, 0, &mapped));
    memcpy(mapped, meshVerts, (size_t)bufferSize);
    vkUnmapMemory(dev, inMem);
    free(meshVerts);
    
    // ---------- Descriptors: binding 0 = output vertices, binding 1 = input OBJ vertices ----------
    VkDescriptorSetLayoutBinding bindings[2] = {
        {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT,
        },
        {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        },
    };
    VkDescriptorSetLayoutCreateInfo dslInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2,
        .pBindings = bindings,
    };
    VkDescriptorSetLayout setLayout;
    CHECK(vkCreateDescriptorSetLayout(dev, &dslInfo, NULL, &setLayout));
    
    VkDescriptorPoolSize poolSize = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 };
    VkDescriptorPoolCreateInfo poolInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VkDescriptorPool pool;
    CHECK(vkCreateDescriptorPool(dev, &poolInfo, NULL, &pool));
    
    VkDescriptorSetAllocateInfo setAlloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout,
    };
    VkDescriptorSet set;
    CHECK(vkAllocateDescriptorSets(dev, &setAlloc, &set));
    
    VkDescriptorBufferInfo outBufDesc = { vbuf, 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo inBufDesc  = { inBuf, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet writes[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pBufferInfo = &outBufDesc,
        },
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pBufferInfo = &inBufDesc,
        },
    };
    vkUpdateDescriptorSets(dev, 2, writes, 0, NULL);

    // ---------- Pipeline layouts ----------
    // The compute layout also carries push constants (angle and aspect ratio).
	typedef struct {
		float angle;
		float aspect;
		uint32_t vertexCount;
	} PushConstants;

	VkPushConstantRange pushRange = {
		.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
		.offset = 0,
		.size = sizeof(PushConstants),
	};
    
    VkPipelineLayoutCreateInfo compLayoutInfo = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &setLayout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pushRange,
    };
    VkPipelineLayout compLayout;
    CHECK(vkCreatePipelineLayout(dev, &compLayoutInfo, NULL, &compLayout));

    VkPipelineLayoutCreateInfo gfxLayoutInfo = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &setLayout,
    };
    VkPipelineLayout gfxLayout;
    CHECK(vkCreatePipelineLayout(dev, &gfxLayoutInfo, NULL, &gfxLayout));

    // ---------- Compute pipeline ----------
    VkShaderModule compMod = load_shader(dev, SHADER_DIR "/compute.spv");
    VkComputePipelineCreateInfo cpInfo = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = compMod,
            .pName = "main",
        },
        .layout = compLayout,
    };
    VkPipeline compPipe;
    CHECK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpInfo, NULL, &compPipe));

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

		float speed = -2.0f;
        PushConstants push = {
        	.angle = (float)glfwGetTime() * speed,
        	.aspect = (float)extent.width / (float)extent.height,
        	.vertexCount = vertexCount,
        };

        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo beginInfo = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        vkBeginCommandBuffer(cmd, &beginInfo);

        // (1) COMPUTE: rotate and project all OBJ vertices into the storage buffer.
        uint32_t groupCount = (vertexCount + 31u) / 32u;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, compPipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, compLayout, 0, 1, &set, 0, NULL);
        vkCmdPushConstants(cmd, compLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, groupCount, 1, 1);   // one workgroup of 32 invocations, 18 of them do work

        // (2) BARRIER: make the compute shader's writes visible to the vertex shader.
        VkMemoryBarrier memBarrier = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
        };
        vkCmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            0, 1, &memBarrier, 0, NULL, 0, NULL);

        // (3) GRAPHICS: draw the pyramid using the data the compute shader wrote.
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
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfxLayout, 0, 1, &set, 0, NULL);
        vkCmdDraw(cmd, vertexCount, 1, 0, 0);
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
