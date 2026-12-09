// SPDX-License-Identifier: GPL-3.0-or-later
// glide_vk.cpp -- Glide frames drawn on the GPU with the host's Vulkan device (MoltenVK), on the host's main thread
// (host_vk.h, vkr_set_scene). glide.c records each frame into a display list as before; instead of the CPU worker
// (glide_raster.c), this draws the list into a persistent framebuffer (RGBA8 + 32-bit float depth, the Glide
// framebuffer at the chosen size), then a resolve pass applies the game's gamma into the picture the host's post
// passes take. The pixel arithmetic is the CPU path's (shaders/glide_tri.frag); triangles are culled on the CPU as there.
//
// Textures: a decoded GTex (glide.c) gets a GPU image with its mipmap levels and a descriptor set the first time a
// frame uses it; it is freed with the GTex (glide.c frees replaced textures only once the GPU work of the frames that
// used them has finished: glide_gpu_take runs after the host waited for the last refresh). Linear frame buffer writes
// become a texture each and a quad. grLfbLock reads the framebuffer back (a copy, delivered one refresh later).
// One refresh is in flight (the host's), so the per-frame buffers are reused after its fence.
// NFSPC_GLIDE_STATS=1: every 2 s the frames drawn, the recording time, triangles and draw calls.
//
// Port options (glide_opt_*, the overlay's Glide rows, glide.c): anisotropic filtering and smooth cut-out edges are the
// fragment shader's (push constants); MSAA draws into a multisampled colour and depth pair kept between frames (as the
// single-sample framebuffer is), resolved into the framebuffer at the end of each frame's pass, so the readback and the
// gamma pass read the resolved picture. Changing the sample count makes the framebuffer again (one black frame).
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "../host/host.h"
#include "../host/host_vk.h"
extern "C" {
#include "glide_int.h"
}

#include "glide_tri.h"
#include "glide_resolve.h"
#include "glide_tri_vert.h"
#include "quad_vert.h"

namespace
{
#define GVK_FUNCS(X)                                                                                                   \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)           \
    X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView)                 \
    X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory)          \
    X(vkCreateSampler) X(vkCreateRenderPass) X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateShaderModule)    \
    X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkCreateGraphicsPipelines)      \
    X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) X(vkFreeDescriptorSets) X(vkUpdateDescriptorSets)            \
    X(vkResetDescriptorPool) X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer)               \
    X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)                       \
    X(vkCmdBindVertexBuffers) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)                 \
    X(vkCmdClearAttachments) X(vkCmdClearColorImage) X(vkCmdClearDepthStencilImage) X(vkDeviceWaitIdle)                \
    X(vkGetPhysicalDeviceProperties)
#define GVK_DECLARE(name) PFN_##name name;
    GVK_FUNCS(GVK_DECLARE)

    VkrDevice D;
    VkPhysicalDeviceMemoryProperties g_mem;
    bool g_ok;

    VkRenderPass g_rp_scene, g_rp_resolve;
    VkRenderPass g_rp_ms[4];        // multisampled scenes by log2 of the sample count (1..3), with a resolve
    int g_samples = 1, g_max_samples = 1;
    VkDescriptorSetLayout g_dsl_frame, g_dsl_tex;
    VkPipelineLayout g_pl;
    VkPipeline g_resolve;
    std::unordered_map<uint32_t, VkPipeline> g_pipes;
    VkSampler g_samp;
    VkDescriptorPool g_tex_pool, g_frame_pool;

    struct Image
    {
        VkImage img = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    struct GpuTex
    {
        Image im;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    struct Buffer
    {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        void *map = nullptr;
        VkDeviceSize size = 0;
    };

    // the framebuffer and the resolved picture
    Image g_color, g_depth, g_out, g_ms_color, g_ms_depth;
    VkFramebuffer g_fb_scene, g_fb_out;
    int g_w, g_h;
    bool g_have_picture;
    GpuTex *g_white;            // for states without a texture

    Buffer g_vtx, g_states, g_fog, g_stage, g_rb;
    std::vector<Image> g_dead;  // freed after the next fence (linear frame buffer images)
    uint32_t *g_rb_dst;         // a readback waiting for its copy (the GPU finished it at the next refresh)
    size_t g_rb_bytes;

    struct Vtx
    {
        float x, y, r, g, b, a, ooz, oow, sow, tow;
    };
    struct StGpu    // shaders/glide_tri.frag, struct St (std430)
    {
        int32_t cc[4], ac[4], tc[4], inv[4], at[4], fog[4], tex[4], tex2[4];
        float konst[4], fogc[4];
    };
    struct PC
    {
        float inv_w, inv_h;
        int32_t state, mode, aniso, flags;
    };

    bool Fail(const char *what, VkResult r)
    {
        fprintf(stderr, "[glide] Vulkan: %s failed (%d)\n", what, (int)r);
        return false;
    }
#define GVK_TRY(call)                                                                                                  \
    do {                                                                                                               \
        VkResult r_ = (call);                                                                                          \
        if (r_ != VK_SUCCESS)                                                                                          \
            return Fail(#call, r_);                                                                                    \
    } while (0)

    uint32_t MemType(uint32_t bits, VkMemoryPropertyFlags want)
    {
        for (uint32_t i = 0; i < g_mem.memoryTypeCount; i++)
            if ((bits & (1u << i)) && (g_mem.memoryTypes[i].propertyFlags & want) == want)
                return i;
        return UINT32_MAX;
    }

    bool MakeBuffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage)
    {
        if (b.buf && b.size >= size)
            return true;
        if (b.buf) {
            vkDestroyBuffer(D.dev, b.buf, nullptr);
            vkFreeMemory(D.dev, b.mem, nullptr);
            b = Buffer();
        }
        size = size < 65536 ? 65536 : size + size / 2;
        VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size = size;
        bi.usage = usage;
        GVK_TRY(vkCreateBuffer(D.dev, &bi, nullptr, &b.buf));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(D.dev, b.buf, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        GVK_TRY(vkAllocateMemory(D.dev, &ai, nullptr, &b.mem));
        GVK_TRY(vkBindBufferMemory(D.dev, b.buf, b.mem, 0));
        GVK_TRY(vkMapMemory(D.dev, b.mem, 0, VK_WHOLE_SIZE, 0, &b.map));
        b.size = size;
        return true;
    }

    bool MakeImage(Image &im, uint32_t w, uint32_t h, uint32_t levels, VkFormat fmt, VkImageUsageFlags usage,
                   VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT)
    {
        VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = fmt;
        ii.extent = { w, h, 1 };
        ii.mipLevels = levels;
        ii.arrayLayers = 1;
        ii.samples = samples;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = usage;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        GVK_TRY(vkCreateImage(D.dev, &ii, nullptr, &im.img));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(D.dev, im.img, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ai.memoryTypeIndex == UINT32_MAX)
            ai.memoryTypeIndex = MemType(req.memoryTypeBits, 0);
        GVK_TRY(vkAllocateMemory(D.dev, &ai, nullptr, &im.mem));
        GVK_TRY(vkBindImageMemory(D.dev, im.img, im.mem, 0));
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = im.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        const bool depth = fmt == VK_FORMAT_D32_SFLOAT;
        vi.subresourceRange = { (VkImageAspectFlags)(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, levels, 0, 1 };
        GVK_TRY(vkCreateImageView(D.dev, &vi, nullptr, &im.view));
        return true;
    }

    void DropImage(Image &im)
    {
        if (im.view) vkDestroyImageView(D.dev, im.view, nullptr);
        if (im.img) vkDestroyImage(D.dev, im.img, nullptr);
        if (im.mem) vkFreeMemory(D.dev, im.mem, nullptr);
        im = Image();
    }

    void Barrier(VkCommandBuffer cmd, VkImage img, VkImageAspectFlags aspect, uint32_t levels, VkImageLayout from,
                 VkImageLayout to, VkAccessFlags src, VkAccessFlags dst, VkPipelineStageFlags ss, VkPipelineStageFlags ds)
    {
        VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = { aspect, 0, levels, 0, 1 };
        vkCmdPipelineBarrier(cmd, ss, ds, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    VkDescriptorSet TexSet(VkDescriptorPool pool, VkImageView view)
    {
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &g_dsl_tex;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(D.dev, &ai, &set) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        VkDescriptorImageInfo ii = { g_samp, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = set;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(D.dev, 1, &w, 0, nullptr);
        return set;
    }

    VkShaderModule Shader(const uint32_t *code, size_t bytes)
    {
        VkShaderModuleCreateInfo si = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        si.codeSize = bytes;
        si.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(D.dev, &si, nullptr, &m);
        return m;
    }

    // ------------------------------------------------------------ pipelines: one per blend / mask / depth combination
    // key: blend on | src << 1 | dst << 5 | alpha src << 9 | alpha dst << 13 | rgb mask << 17 | alpha mask << 18 |
    // depth test << 19 | depth write << 20 | depth function << 21
    VkBlendFactor BlendFactor(int f, bool src)
    {
        switch (f) {
        case 0: return VK_BLEND_FACTOR_ZERO;
        case 1: return VK_BLEND_FACTOR_SRC_ALPHA;
        case 2: return src ? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
        case 3: return VK_BLEND_FACTOR_DST_ALPHA;
        case 4: return VK_BLEND_FACTOR_ONE;
        case 5: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 6: return src ? VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 7: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case 15: return src ? VK_BLEND_FACTOR_SRC_ALPHA_SATURATE : VK_BLEND_FACTOR_ONE;
        }
        return VK_BLEND_FACTOR_ONE;
    }
    // Glide's compare on its depth, mirrored (the stored value falls as Glide's grows)
    VkCompareOp DepthOp(int f)
    {
        static const VkCompareOp ops[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_EQUAL,
                                            VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_LESS, VK_COMPARE_OP_NOT_EQUAL,
                                            VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_ALWAYS };
        return ops[f & 7];
    }

    uint32_t KeyOf(const GState &st)
    {
        const bool blend = !(st.bl_s == 4 && st.bl_d == 0);
        const bool dtest = st.depth_mode != 0;
        uint32_t k = blend ? 1u : 0u;
        if (blend)
            k |= (st.bl_s & 15u) << 1 | (st.bl_d & 15u) << 5 | (st.bl_as & 15u) << 9 | (st.bl_ad & 15u) << 13;
        k |= (st.rgb_mask ? 1u : 0u) << 17 | (st.a_mask ? 1u : 0u) << 18;
        if (dtest)
            k |= 1u << 19 | (st.depth_mask ? 1u : 0u) << 20 | (st.depth_fn & 7u) << 21;
        return k;
    }
    const uint32_t kKeyLfb = 3u << 17;      // no blending, all channels, no depth
    int Log2(int n) { return n >= 8 ? 3 : n >= 4 ? 2 : n >= 2 ? 1 : 0; }
    uint32_t WithSamples(uint32_t key) { return key | (uint32_t)Log2(g_samples) << 24; }

    VkPipeline MakePipeline(const uint32_t *vs_code, size_t vs_bytes, const uint32_t *fs_code, size_t fs_bytes,
                            VkRenderPass pass, uint32_t key, bool vertices, bool depth)
    {
        VkShaderModule vs = Shader(vs_code, vs_bytes), fs = Shader(fs_code, fs_bytes);
        VkPipeline pipe = VK_NULL_HANDLE;
        if (vs && fs) {
            VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO },
                                                      { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
            st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            st[0].module = vs;
            st[0].pName = "main";
            st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            st[1].module = fs;
            st[1].pName = "main";
            VkVertexInputBindingDescription bind = { 0, sizeof(Vtx), VK_VERTEX_INPUT_RATE_VERTEX };
            VkVertexInputAttributeDescription attr[3] = { { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
                                                          { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 8 },
                                                          { 2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 24 } };
            VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
            if (vertices) {
                vi.vertexBindingDescriptionCount = 1;
                vi.pVertexBindingDescriptions = &bind;
                vi.vertexAttributeDescriptionCount = 3;
                vi.pVertexAttributeDescriptions = attr;
            }
            VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
            vp.viewportCount = vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE;
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
            ms.rasterizationSamples = (VkSampleCountFlagBits)(1u << (key >> 24 & 3));
            VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
            ds.depthTestEnable = (key >> 19 & 1) ? VK_TRUE : VK_FALSE;
            ds.depthWriteEnable = (key >> 20 & 1) ? VK_TRUE : VK_FALSE;
            ds.depthCompareOp = DepthOp((int)(key >> 21 & 7));
            VkPipelineColorBlendAttachmentState cb = {};
            cb.colorWriteMask = ((key >> 17 & 1) ? 7u : 0u) | ((key >> 18 & 1) ? 8u : 0u);
            if (key & 1) {
                cb.blendEnable = VK_TRUE;
                cb.srcColorBlendFactor = BlendFactor((int)(key >> 1 & 15), true);
                cb.dstColorBlendFactor = BlendFactor((int)(key >> 5 & 15), false);
                cb.colorBlendOp = VK_BLEND_OP_ADD;
                cb.srcAlphaBlendFactor = BlendFactor((int)(key >> 9 & 15), true);
                cb.dstAlphaBlendFactor = BlendFactor((int)(key >> 13 & 15), false);
                cb.alphaBlendOp = VK_BLEND_OP_ADD;
            }
            VkPipelineColorBlendStateCreateInfo bs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
            bs.attachmentCount = 1;
            bs.pAttachments = &cb;
            const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
            dy.dynamicStateCount = 2;
            dy.pDynamicStates = dyn;
            VkGraphicsPipelineCreateInfo gi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
            gi.stageCount = 2;
            gi.pStages = st;
            gi.pVertexInputState = &vi;
            gi.pInputAssemblyState = &ia;
            gi.pViewportState = &vp;
            gi.pRasterizationState = &rs;
            gi.pMultisampleState = &ms;
            gi.pDepthStencilState = depth ? &ds : nullptr;
            gi.pColorBlendState = &bs;
            gi.pDynamicState = &dy;
            gi.layout = g_pl;
            gi.renderPass = pass;
            VkResult r = vkCreateGraphicsPipelines(D.dev, VK_NULL_HANDLE, 1, &gi, nullptr, &pipe);
            if (r != VK_SUCCESS) {
                Fail("vkCreateGraphicsPipelines", r);
                pipe = VK_NULL_HANDLE;
            }
        }
        if (vs) vkDestroyShaderModule(D.dev, vs, nullptr);
        if (fs) vkDestroyShaderModule(D.dev, fs, nullptr);
        return pipe;
    }

    VkRenderPass ScenePass() { return g_samples > 1 ? g_rp_ms[Log2(g_samples)] : g_rp_scene; }
    VkPipeline Pipe(uint32_t key)
    {
        key = WithSamples(key);
        auto it = g_pipes.find(key);
        if (it != g_pipes.end())
            return it->second;
        VkPipeline p = MakePipeline(glide_tri_vert, sizeof glide_tri_vert, glide_tri, sizeof glide_tri, ScenePass(), key, true, true);
        g_pipes[key] = p;
        return p;
    }

    // ------------------------------------------------------------ set-up (game thread, once; Vulkan object creation is
    // free-threaded)
    bool Init()
    {
#define GVK_LOAD(name)                                                                                                 \
    name = (PFN_##name)D.gipa(D.inst, #name);                                                                          \
    if (!name) {                                                                                                       \
        fprintf(stderr, "[glide] Vulkan: no %s\n", #name);                                                             \
        return false;                                                                                                  \
    }
        GVK_FUNCS(GVK_LOAD)
#undef GVK_LOAD
        vkGetPhysicalDeviceMemoryProperties(D.phys, &g_mem);

        // the scene: colour (kept between frames, sampled by the resolve) and depth, both loaded and stored
        VkAttachmentDescription a[2] = {};
        a[0].format = VK_FORMAT_R8G8B8A8_UNORM;
        a[0].samples = VK_SAMPLE_COUNT_1_BIT;
        a[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        a[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a[0].initialLayout = a[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        a[1] = a[0];
        a[1].format = VK_FORMAT_D32_SFLOAT;
        a[1].initialLayout = a[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference cref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference dref = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub = {};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &cref;
        sub.pDepthStencilAttachment = &dref;
        VkSubpassDependency deps[2] = {};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                VK_ACCESS_SHADER_READ_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rp.attachmentCount = 2;
        rp.pAttachments = a;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        GVK_TRY(vkCreateRenderPass(D.dev, &rp, nullptr, &g_rp_scene));

        // MSAA scenes: the multisampled pair kept between frames, resolved into the framebuffer (written whole)
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(D.phys, &props);
        const VkSampleCountFlags can = props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
        for (int lg = 1; lg <= 3; lg++) {
            if (!(can & (1u << lg)))
                continue;
            VkAttachmentDescription m[3] = { a[0], a[1], a[0] };
            m[0].samples = m[1].samples = (VkSampleCountFlagBits)(1u << lg);
            m[0].initialLayout = m[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            m[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            m[2].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            VkAttachmentReference rref = { 2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
            VkSubpassDescription msub = sub;
            msub.pResolveAttachments = &rref;
            VkRenderPassCreateInfo mrp = rp;
            mrp.attachmentCount = 3;
            mrp.pAttachments = m;
            mrp.pSubpasses = &msub;
            GVK_TRY(vkCreateRenderPass(D.dev, &mrp, nullptr, &g_rp_ms[lg]));
            g_max_samples = 1 << lg;
        }

        // the resolve: written whole, then sampled by the host's post passes
        a[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        a[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        sub.pDepthStencilAttachment = nullptr;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        rp.attachmentCount = 1;
        GVK_TRY(vkCreateRenderPass(D.dev, &rp, nullptr, &g_rp_resolve));

        VkDescriptorSetLayoutBinding fb[2] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr } };
        VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        li.bindingCount = 2;
        li.pBindings = fb;
        GVK_TRY(vkCreateDescriptorSetLayout(D.dev, &li, nullptr, &g_dsl_frame));
        VkDescriptorSetLayoutBinding tb = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        li.bindingCount = 1;
        li.pBindings = &tb;
        GVK_TRY(vkCreateDescriptorSetLayout(D.dev, &li, nullptr, &g_dsl_tex));
        VkDescriptorSetLayout sets[2] = { g_dsl_frame, g_dsl_tex };
        VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC) };
        VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pi.setLayoutCount = 2;
        pi.pSetLayouts = sets;
        pi.pushConstantRangeCount = 1;
        pi.pPushConstantRanges = &pr;
        GVK_TRY(vkCreatePipelineLayout(D.dev, &pi, nullptr, &g_pl));

        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_NEAREST;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = 16.0f;
        GVK_TRY(vkCreateSampler(D.dev, &si, nullptr, &g_samp));

        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32768 };
        VkDescriptorPoolCreateInfo dp = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dp.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        dp.maxSets = 32768;
        dp.poolSizeCount = 1;
        dp.pPoolSizes = &ps;
        GVK_TRY(vkCreateDescriptorPool(D.dev, &dp, nullptr, &g_tex_pool));
        VkDescriptorPoolSize fps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8 } };
        dp.flags = 0;
        dp.maxSets = 4100;
        dp.poolSizeCount = 2;
        dp.pPoolSizes = fps;
        GVK_TRY(vkCreateDescriptorPool(D.dev, &dp, nullptr, &g_frame_pool));

        g_resolve = MakePipeline(quad_vert, sizeof quad_vert, glide_resolve, sizeof glide_resolve, g_rp_resolve, 3u << 17,
                                 false, false);
        return g_resolve != VK_NULL_HANDLE;
    }

    // ------------------------------------------------------------ the framebuffer
    void DropTarget()
    {
        vkDeviceWaitIdle(D.dev);
        if (g_fb_scene) vkDestroyFramebuffer(D.dev, g_fb_scene, nullptr);
        if (g_fb_out) vkDestroyFramebuffer(D.dev, g_fb_out, nullptr);
        g_fb_scene = g_fb_out = VK_NULL_HANDLE;
        DropImage(g_color);
        DropImage(g_depth);
        DropImage(g_out);
        DropImage(g_ms_color);
        DropImage(g_ms_depth);
        g_w = g_h = 0;
        g_have_picture = false;
    }

    // made (and cleared, as the CPU framebuffer starts: black, depth "w = 0") when the size changes
    bool EnsureTarget(VkCommandBuffer cmd, int w, int h)
    {
        int want = std::max(1, std::min((int)glide_opt_msaa, g_max_samples));
        want = 1 << Log2(want);
        if (g_color.img && g_w == w && g_h == h && g_samples == want)
            return true;
        DropTarget();
        if (want != g_samples) {
            fprintf(stderr, "[glide] MSAA %dx\n", want);
            g_samples = want;
        }
        const VkImageUsageFlags cu = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!MakeImage(g_color, (uint32_t)w, (uint32_t)h, 1, VK_FORMAT_R8G8B8A8_UNORM, cu) ||
            !MakeImage(g_depth, (uint32_t)w, (uint32_t)h, 1, VK_FORMAT_D32_SFLOAT,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
            !MakeImage(g_out, (uint32_t)w, (uint32_t)h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT))
            return false;
        const VkSampleCountFlagBits ns = (VkSampleCountFlagBits)g_samples;
        if (g_samples > 1 &&
            (!MakeImage(g_ms_color, (uint32_t)w, (uint32_t)h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, ns) ||
             !MakeImage(g_ms_depth, (uint32_t)w, (uint32_t)h, 1, VK_FORMAT_D32_SFLOAT,
                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, ns)))
            return false;
        VkImageView views[3] = { g_color.view, g_depth.view };
        if (g_samples > 1) {
            views[0] = g_ms_color.view;
            views[1] = g_ms_depth.view;
            views[2] = g_color.view;
        }
        VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = ScenePass();
        fi.attachmentCount = g_samples > 1 ? 3 : 2;
        fi.pAttachments = views;
        fi.width = (uint32_t)w;
        fi.height = (uint32_t)h;
        fi.layers = 1;
        GVK_TRY(vkCreateFramebuffer(D.dev, &fi, nullptr, &g_fb_scene));
        fi.renderPass = g_rp_resolve;
        fi.attachmentCount = 1;
        fi.pAttachments = &g_out.view;
        GVK_TRY(vkCreateFramebuffer(D.dev, &fi, nullptr, &g_fb_out));
        Barrier(cmd, g_color.img, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        Barrier(cmd, g_depth.img, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearColorValue black = {};
        VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(cmd, g_color.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &cr);
        VkClearDepthStencilValue far = { 1.0f, 0 };
        VkImageSubresourceRange dr = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
        vkCmdClearDepthStencilImage(cmd, g_depth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &dr);
        Barrier(cmd, g_color.img, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        Barrier(cmd, g_depth.img, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
        if (g_samples > 1) {
            Barrier(cmd, g_ms_color.img, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
            Barrier(cmd, g_ms_depth.img, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
            vkCmdClearColorImage(cmd, g_ms_color.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &cr);
            vkCmdClearDepthStencilImage(cmd, g_ms_depth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &dr);
            Barrier(cmd, g_ms_color.img, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            Barrier(cmd, g_ms_depth.img, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
        }
        g_w = w;
        g_h = h;
        fprintf(stderr, "[glide] GPU framebuffer %d x %d\n", w, h);
        return true;
    }

    // ------------------------------------------------------------ uploads (recorded before the render pass)
    struct Upload
    {
        VkImage img;
        uint32_t levels;
        std::vector<VkBufferImageCopy> copies;
    };

    // a level-by-level RGBA image from the staging buffer at *at
    void StageLevels(Upload &u, VkImage img, int levels, const int *w, const int *h, const uint32_t *const *px, size_t *at)
    {
        u.img = img;
        u.levels = (uint32_t)levels;
        for (int k = 0; k < levels; k++) {
            const size_t n = (size_t)w[k] * h[k] * 4;
            memcpy((uint8_t *)g_stage.map + *at, px[k], n);
            VkBufferImageCopy c = {};
            c.bufferOffset = *at;
            c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)k, 0, 1 };
            c.imageExtent = { (uint32_t)w[k], (uint32_t)h[k], 1 };
            u.copies.push_back(c);
            *at += (n + 15) & ~(size_t)15;
        }
    }

    void RecordUploads(VkCommandBuffer cmd, const std::vector<Upload> &ups)
    {
        for (const Upload &u : ups)
            Barrier(cmd, u.img, VK_IMAGE_ASPECT_COLOR_BIT, u.levels, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
        for (const Upload &u : ups)
            vkCmdCopyBufferToImage(cmd, g_stage.buf, u.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)u.copies.size(),
                                   u.copies.data());
        for (const Upload &u : ups)
            Barrier(cmd, u.img, VK_IMAGE_ASPECT_COLOR_BIT, u.levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }

    GpuTex *NewTex(int levels, const int *w, const int *h)
    {
        GpuTex *g = new GpuTex();
        if (!MakeImage(g->im, (uint32_t)w[0], (uint32_t)h[0], (uint32_t)levels, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
            !(g->set = TexSet(g_tex_pool, g->im.view))) {
            DropImage(g->im);
            delete g;
            return nullptr;
        }
        return g;
    }

    void FreeTex(GpuTex *g)
    {
        if (g->set) vkFreeDescriptorSets(D.dev, g_tex_pool, 1, &g->set);
        DropImage(g->im);
        delete g;
    }

    unsigned g_keyed_states, g_atest_states, g_atest_last, g_keyed_last;   // statistics: cut-out states made
    unsigned g_atest_fmt[16];
    StGpu ToGpu(const GState &s, const GFrame *f)
    {
        StGpu g = {};
        if (s.chroma) {
            g_keyed_states++;
            g_keyed_last = (unsigned)s.tc_fn | (unsigned)s.tc_inv << 4 | (unsigned)s.cc_oth << 8;
        }
        if (s.at_fn != 7) {
            g_atest_states++;
            g_atest_last = (unsigned)s.at_fn << 8 | s.at_ref;
            if (s.tex)
                g_atest_fmt[s.tex->fmt & 15]++;
        }
        const GTex *t = s.tex;
        const int use_tex = t && (s.cc_oth == 1 || s.ac_oth == 1 || s.cc_fac == 4 || s.cc_fac == 12 || s.ac_fac == 4 ||
                                  s.ac_fac == 12);
        int fog = -1;
        const float *base = &f->fog[0][0];
        if (s.fog_table >= base && s.fog_table < base + 256 * 64)
            fog = (int)((s.fog_table - base) / 64);
        const int32_t v[8][4] = {
            { s.cc_fn, s.cc_fac, s.cc_loc, s.cc_oth }, { s.ac_fn, s.ac_fac, s.ac_loc, s.ac_oth },
            { s.tc_fn, s.tc_fac, s.tc_afn, s.tc_afac }, { s.cc_inv, s.ac_inv, s.tc_inv, s.tc_ainv },
            { s.at_fn, s.at_ref, s.chroma, (int32_t)s.chroma_rgb }, { s.fog_mode, fog, s.depth_mode, s.depth_bias },
            { use_tex && t->gpu ? (t->fmt == 11 ? 2 : 1) : 0, s.filt_min, s.filt_mag, s.mip_mode },
            { s.clamp_s, s.clamp_t, t ? t->nlev : 1, s.depth_mode != 0 } };
        memcpy(&g, v, sizeof v);
        memcpy(g.konst, s.konst, sizeof g.konst);
        memcpy(g.fogc, s.fog_rgb, sizeof s.fog_rgb);
        g.fogc[3] = t ? t->scale : 1.0f;
        return g;
    }

    float ClearDepth(const GOp &o, const GState &s)
    {
        if (s.depth_mode == 2 || s.depth_mode == 4)
            return 1.0f / (1.0f + std::fmax(o.depth, 0.0f));
        return std::fmin(std::fmax(1.0f - o.depth / 65536.0f, 0.0f), 1.0f);
    }

    // statistics (NFSPC_GLIDE_STATS)
    int g_stats = -1;
    uint64_t g_since;
    unsigned g_frames, g_tris, g_draws, g_uploads;
    double g_ms;

    // ------------------------------------------------------------ one frame
    bool Draw(VkCommandBuffer cmd, GFrame *f)
    {
        const uint64_t t0 = host_ticks_ns();
        if (!EnsureTarget(cmd, f->w, f->h))
            return false;
        const GList &l = f->l;

        // what to upload: new textures (the white one first) and the linear frame buffer writes
        size_t stage = 0;
        if (!g_white)
            stage += 16;
        for (unsigned k = 0; k < l.nstates; k++) {
            GTex *t = l.states[k].tex;
            if (t && !t->gpu)
                for (int j = 0; j < t->nlev; j++)
                    stage += ((size_t)t->w[j] * t->h[j] * 4 + 15) & ~(size_t)15;
        }
        unsigned ntri = 0, nlfb = 0;
        for (unsigned k = 0; k < l.nops; k++) {
            if (l.ops[k].kind == OP_TRI)
                ntri++;
            else if (l.ops[k].kind == OP_LFB) {
                nlfb++;
                stage += ((size_t)l.ops[k].lw * l.ops[k].lh * 4 + 15) & ~(size_t)15;
            }
        }
        if (!MakeBuffer(g_stage, stage + 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) ||
            !MakeBuffer(g_vtx, ((size_t)ntri * 3 + (size_t)nlfb * 6 + 6) * sizeof(Vtx), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
            !MakeBuffer(g_states, ((size_t)l.nstates + 1) * sizeof(StGpu), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) ||
            !MakeBuffer(g_fog, sizeof f->fog, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))
            return false;

        std::vector<Upload> ups;
        size_t at = 0;
        if (!g_white) {
            static const uint32_t one = 0xffffffffu;
            const uint32_t *px = &one;
            const int w1 = 1, h1 = 1;
            if (!(g_white = NewTex(1, &w1, &h1)))
                return false;
            ups.emplace_back();
            StageLevels(ups.back(), g_white->im.img, 1, &w1, &h1, &px, &at);
        }
        for (unsigned k = 0; k < l.nstates; k++) {
            GTex *t = l.states[k].tex;
            if (!t || t->gpu)
                continue;
            GpuTex *g = NewTex(t->nlev, t->w, t->h);
            if (!g)
                continue;           // drawn untextured
            t->gpu = g;
            ups.emplace_back();
            StageLevels(ups.back(), g->im.img, t->nlev, t->w, t->h, t->lev, &at);
            g_uploads++;
        }
        std::vector<VkDescriptorSet> lfb_sets;
        for (unsigned k = 0; k < l.nops; k++) {
            const GOp &o = l.ops[k];
            if (o.kind != OP_LFB)
                continue;
            Image im;
            VkDescriptorSet set = VK_NULL_HANDLE;
            if (MakeImage(im, (uint32_t)o.lw, (uint32_t)o.lh, 1, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) &&
                (set = TexSet(g_frame_pool, im.view))) {
                ups.emplace_back();
                const uint32_t *px = o.lfb;
                StageLevels(ups.back(), im.img, 1, &o.lw, &o.lh, &px, &at);
            }
            g_dead.push_back(im);
            lfb_sets.push_back(set);
        }
        RecordUploads(cmd, ups);

        // the frame's states and fog tables
        StGpu *sg = (StGpu *)g_states.map;
        for (unsigned k = 0; k < l.nstates; k++)
            sg[k] = ToGpu(l.states[k], f);
        memcpy(g_fog.map, f->fog, sizeof f->fog);
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = g_frame_pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &g_dsl_frame;
        VkDescriptorSet fset = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(D.dev, &ai, &fset) != VK_SUCCESS)
            return false;
        VkDescriptorBufferInfo bi[2] = { { g_states.buf, 0, VK_WHOLE_SIZE }, { g_fog.buf, 0, VK_WHOLE_SIZE } };
        VkWriteDescriptorSet wr = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        wr.dstSet = fset;
        wr.descriptorCount = 2;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        wr.pBufferInfo = bi;
        vkUpdateDescriptorSets(D.dev, 1, &wr, 0, nullptr);

        // the vertices of the triangles that are drawn (culled as glide_raster.c culls), then the LFB quads
        Vtx *vp = (Vtx *)g_vtx.map;
        uint32_t nv = 0;
        std::vector<uint32_t> first(l.nops, UINT32_MAX);
        for (unsigned k = 0; k < l.nops; k++) {
            const GOp &o = l.ops[k];
            if (o.kind == OP_TRI) {
                const GVtx *v = o.v;
                const GState &st = l.states[o.state];
                const float area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
                if (!(std::fabs(area) > 1e-6f) || (st.cull == 1 && area < 0) || (st.cull == 2 && area > 0))
                    continue;
                first[k] = nv;
                for (int j = 0; j < 3; j++)
                    vp[nv++] = { v[j].x, v[j].y, v[j].r, v[j].g, v[j].b, v[j].a, v[j].ooz, v[j].oow, v[j].sow, v[j].tow };
            } else if (o.kind == OP_LFB) {
                const float x0 = o.lx * f->sx + f->ox, x1 = (o.lx + o.lw) * f->sx + f->ox;
                const float y0 = o.ly * f->sy, y1 = (o.ly + o.lh) * f->sy;
                const float lw = (float)o.lw, lh = (float)o.lh;
                const Vtx q[4] = { { x0, y0, 0, 0, 0, 0, 0, 1, 0, 0 }, { x1, y0, 0, 0, 0, 0, 0, 1, lw, 0 },
                                   { x1, y1, 0, 0, 0, 0, 0, 1, lw, lh }, { x0, y1, 0, 0, 0, 0, 0, 1, 0, lh } };
                first[k] = nv;
                static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
                for (int j : idx)
                    vp[nv++] = q[j];
            }
        }

        VkRenderPassBeginInfo rb = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rb.renderPass = ScenePass();
        rb.framebuffer = g_fb_scene;
        rb.renderArea.extent = { (uint32_t)f->w, (uint32_t)f->h };
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vpt = { 0, 0, (float)f->w, (float)f->h, 0, 1 };
        vkCmdSetViewport(cmd, 0, 1, &vpt);
        VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &g_vtx.buf, &zero);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &fset, 0, nullptr);
        PC pc = { 1.0f / (float)f->w, 1.0f / (float)f->h, 0, 0, std::max(1, (int)glide_opt_aniso),
                  (glide_opt_smooth ? 1 : 0) | (g_samples > 1 ? g_samples << 4 : 0) };
        VkPipeline bound = VK_NULL_HANDLE;
        VkDescriptorSet bound_tex = VK_NULL_HANDLE;
        int bound_clip[4] = { -1, -1, -1, -1 };
        auto scissor = [&](const int *r) {
            if (!memcmp(r, bound_clip, sizeof bound_clip))
                return;
            memcpy(bound_clip, r, sizeof bound_clip);
            VkRect2D sc = { { r[0], r[1] }, { (uint32_t)(r[2] - r[0]), (uint32_t)(r[3] - r[1]) } };
            vkCmdSetScissor(cmd, 0, 1, &sc);
        };
        auto bind = [&](VkPipeline p, VkDescriptorSet t) {
            if (p != bound) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
                bound = p;
            }
            if (t != bound_tex) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 1, 1, &t, 0, nullptr);
                bound_tex = t;
            }
        };
        auto clip_rect = [&](const int *in, int *out) {
            out[0] = std::max(in[0], 0);
            out[1] = std::max(in[1], 0);
            out[2] = std::min(in[2], f->w);
            out[3] = std::min(in[3], f->h);
            return out[0] < out[2] && out[1] < out[3];
        };
        unsigned lfb_k = 0;
        for (unsigned k = 0; k < l.nops;) {
            const GOp &o = l.ops[k];
            if (o.kind == OP_TRI) {
                // a run of triangles with one state
                unsigned e = k + 1;
                while (e < l.nops && l.ops[e].kind == OP_TRI && l.ops[e].state == o.state)
                    e++;
                uint32_t v0 = UINT32_MAX, n = 0;
                for (unsigned j = k; j < e; j++)
                    if (first[j] != UINT32_MAX) {
                        if (v0 == UINT32_MAX)
                            v0 = first[j];
                        n += 3;
                    }
                const GState &st = l.states[o.state];
                int r[4];
                VkPipeline p = n ? Pipe(KeyOf(st)) : VK_NULL_HANDLE;
                if (p && clip_rect(st.clip, r)) {
                    const GTex *t = st.tex;
                    bind(p, t && t->gpu ? ((GpuTex *)t->gpu)->set : g_white->set);
                    scissor(r);
                    pc.state = (int32_t)o.state;
                    pc.mode = 0;
                    vkCmdPushConstants(cmd, g_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
                    vkCmdDraw(cmd, n, 1, v0, 0);
                    g_draws++;
                    g_tris += n / 3;
                }
                k = e;
                continue;
            }
            int r[4];
            if (o.kind == OP_CLEAR) {
                const GState &st = l.states[o.state];
                if (clip_rect(o.bb, r)) {
                    VkClearRect cr = { { { r[0], r[1] }, { (uint32_t)(r[2] - r[0]), (uint32_t)(r[3] - r[1]) } }, 0, 1 };
                    VkClearAttachment ca[2] = {};
                    uint32_t na = 0;
                    if (st.rgb_mask) {
                        ca[na].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                        ca[na].colorAttachment = 0;
                        for (int c = 0; c < 4; c++)
                            ca[na].clearValue.color.float32[c] = (float)(o.color >> (8 * c) & 255) / 255.0f;
                        na++;
                    }
                    if (st.depth_mask) {
                        ca[na].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
                        ca[na].clearValue.depthStencil.depth = ClearDepth(o, st);
                        na++;
                    }
                    if (na) {
                        vkCmdClearAttachments(cmd, na, ca, 1, &cr);
                        // MoltenVK clears with a draw of its own: everything bound is set again
                        bound = VK_NULL_HANDLE;
                        bound_tex = VK_NULL_HANDLE;
                        bound_clip[0] = -1;
                        vkCmdSetViewport(cmd, 0, 1, &vpt);
                        vkCmdBindVertexBuffers(cmd, 0, 1, &g_vtx.buf, &zero);
                        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &fset, 0, nullptr);
                    }
                }
            } else {
                const VkDescriptorSet set = lfb_sets[lfb_k++];
                if (set && clip_rect(o.bb, r)) {
                    bind(Pipe(kKeyLfb), set);
                    scissor(r);
                    pc.state = 0;
                    pc.mode = 1;
                    vkCmdPushConstants(cmd, g_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
                    vkCmdDraw(cmd, 6, 1, first[k], 0);
                    g_draws++;
                }
            }
            k++;
        }
        vkCmdEndRenderPass(cmd);

        if (f->readback) {          // grLfbLock: the framebuffer to the game, delivered after this refresh's fence
            const size_t bytes = (size_t)f->w * f->h * 4;
            if (MakeBuffer(g_rb, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
                Barrier(cmd, g_color.img, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
                VkBufferImageCopy c = {};
                c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                c.imageExtent = { (uint32_t)f->w, (uint32_t)f->h, 1 };
                vkCmdCopyImageToBuffer(cmd, g_color.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_rb.buf, 1, &c);
                Barrier(cmd, g_color.img, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                g_rb_dst = f->readback;
                g_rb_bytes = bytes;
            }
        }

        // the resolve: the game's gamma, opaque
        VkDescriptorSet cset = TexSet(g_frame_pool, g_color.view);
        if (!cset)
            return false;
        rb.renderPass = g_rp_resolve;
        rb.framebuffer = g_fb_out;
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        VkRect2D full = { { 0, 0 }, { (uint32_t)f->w, (uint32_t)f->h } };
        vkCmdSetViewport(cmd, 0, 1, &vpt);
        vkCmdSetScissor(cmd, 0, 1, &full);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_resolve);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 1, 1, &cset, 0, nullptr);
        struct { float a, b, inv_gamma; int32_t mode; } rpc = { 0, 0, 1.0f / (f->gamma > 0.3f ? f->gamma : 1.0f), 0 };
        vkCmdPushConstants(cmd, g_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rpc, &rpc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
        g_have_picture = true;

        if (g_stats < 0)
            g_stats = getenv("NFSPC_GLIDE_STATS") != nullptr;
        if (g_stats) {
            g_frames++;
            g_ms += (double)(host_ticks_ns() - t0) / 1e6;
            if (!g_since)
                g_since = t0;
            if (t0 - g_since >= 2000000000ull) {
                fprintf(stderr, "[glide] GPU: %u frames in %.1f s, %.2f ms each to record (%d x %d), %u triangles and %u draws a frame, %u textures uploaded\n",
                        g_frames, (double)(t0 - g_since) / 1e9, g_ms / g_frames, f->w, f->h, g_tris / g_frames,
                        g_draws / g_frames, g_uploads);
                fprintf(stderr, "[glide] cut-out states: %u chroma-keyed (last: texture combine %x), %u alpha-tested (last: "
                        "function %u, reference %u)\n", g_keyed_states, g_keyed_last, g_atest_states, g_atest_last >> 8,
                        g_atest_last & 255);
                for (int i = 0; i < 16; i++)
                    if (g_atest_fmt[i])
                        fprintf(stderr, "[glide]   alpha-tested with texture format %d: %u\n", i, g_atest_fmt[i]);
                memset(g_atest_fmt, 0, sizeof g_atest_fmt);
                g_keyed_states = g_atest_states = 0;
                g_since = t0;
                g_frames = g_tris = g_draws = g_uploads = 0;
                g_ms = 0;
            }
        }
        return true;
    }

    // the host's refresh (main thread)
    bool Scene(const VkrDevice &, VkCommandBuffer cmd, VkrScenePicture *out)
    {
        // the last refresh's GPU work is done: free its leftovers, hand over a readback
        for (Image &im : g_dead)
            DropImage(im);
        g_dead.clear();
        if (g_rb_dst) {
            memcpy(g_rb_dst, g_rb.map, g_rb_bytes);
            g_rb_dst = nullptr;
            glide_gpu_readback_done();
        }
        vkResetDescriptorPool(D.dev, g_frame_pool, 0);
        static unsigned g_refreshes;              // NFSPC_STEP_ADDR log: host refreshes in the same 2 s
        g_refreshes++;
        GFrame *f = glide_gpu_take();
        bool fresh = false;
        if (f) {
            if (cmd && Draw(cmd, f)) {
                fresh = true;
                host_count_frame();
                if (f->probe_ns)
                    fprintf(stderr, "[probe] the answering picture drawn for the screen %.1f ms after the key\n",
                            (host_ticks_ns() - f->probe_ns) / 1e6);
            }
            f->probe_ns = 0;
            if (f->step && fresh) {   // NFSPC_STEP_ADDR: how evenly new game steps reach the screen, every 2 s
                static uint32_t last_step; static uint64_t last_t, since; static unsigned n, gaps40, skipped, pics;
                static double sum, mx, sum2;
                const uint64_t now = host_ticks_ns();
                pics++;
                if (f->step != last_step) {
                    if (last_t && f->step > last_step && f->step - last_step < 64) {
                        const double d = (now - last_t) / 1e6;
                        n++; sum += d; sum2 += d * d; mx = std::max(mx, d);
                        if (d > 40) gaps40++;
                        skipped += f->step - last_step - 1;
                    }
                    last_step = f->step; last_t = now;
                }
                if (!since) since = now;
                if (now - since >= 2000000000ull && n) {
                    const double mean = sum / n;
                    fprintf(stderr, "[steps] %u new steps on screen in %.1f s (%u pictures drawn): every %.1f ms "
                            "(sd %.1f, longest %.1f), %u gaps over 40 ms, %u steps never shown, %u refreshes\n", n,
                            (now - since) / 1e9, pics, mean, std::sqrt(std::max(0.0, sum2 / n - mean * mean)), mx, gaps40, skipped, g_refreshes);
                    g_refreshes = 0;
                    since = now; n = gaps40 = skipped = pics = 0; sum = sum2 = mx = 0;
                }
            }
            const bool rb_waiting = g_rb_dst != nullptr;
            const bool rb = f->readback != nullptr;
            glide_gpu_done(f);
            if (rb && !rb_waiting)          // not drawn: the game gets the framebuffer as it was
                glide_gpu_readback_done();
        }
        if (!g_have_picture)
            return false;
        out->view = g_out.view;
        out->w = (uint32_t)g_w;
        out->h = (uint32_t)g_h;
        out->fresh = fresh;
        return true;
    }
}

extern "C" int glide_gpu_start(void)
{
    if (g_ok)
        return 1;
    if (!vkr_ready())
        return 0;
    D = vkr_device();
    if (!Init()) {
        fprintf(stderr, "[glide] the GPU path is not available: drawing on the CPU\n");
        return 0;
    }
    g_ok = true;
    vkr_set_scene(Scene);
    return 1;
}

extern "C" void glide_gpu_tex_free(void *gpu)
{
    FreeTex((GpuTex *)gpu);
}
