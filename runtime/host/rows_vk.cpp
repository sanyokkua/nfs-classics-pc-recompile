// SPDX-License-Identifier: GPL-3.0-or-later
// rows_vk.cpp -- an 8-bit picture drawn on the GPU from the game's pixel rows (rows_vk.h), on the host's main thread
// through the scene hook (host_vk.h, vkr_set_scene). Per refresh: the newest frame's rows, arena, tables and overlay are
// copied into host-visible storage buffers; one render pass draws the rows as instances into an R8_UINT picture (also
// its own input attachment, for the rows that read the destination; a break waits for the rows before it), a second
// composes it with the overlay through the palette into RGBA8, which the host's post passes take.
// One refresh is in flight (the host's), so the buffers are reused after its fence.
// NFSPC_ROWS_STATS=1: every 2 s the frames drawn, rows, arena bytes and the recording time.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "host.h"
#include "host_vk.h"
#include "rows_vk.h"

#include "quad_vert.h"
#include "rows_vert.h"
#include "rows.h"
#include "rows_compose.h"

namespace
{
#define RVK_FUNCS(X)                                                                                                   \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)           \
    X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView)                 \
    X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory)          \
    X(vkCreateSampler) X(vkCreateRenderPass) X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateShaderModule)    \
    X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkCreateGraphicsPipelines)      \
    X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkResetDescriptorPool)            \
    X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass)                     \
    X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor)        \
    X(vkCmdDraw) X(vkDeviceWaitIdle)
#define RVK_DECLARE(name) PFN_##name name;
    RVK_FUNCS(RVK_DECLARE)

    VkrDevice D;
    VkPhysicalDeviceMemoryProperties g_mem;
    int g_state;                // 0 not tried, 1 up, -1 not available

    VkRenderPass g_rp_first, g_rp_rows, g_rp_out;   // the rows: cleared (a new picture), kept (as the game's bitmap)
    VkDescriptorSetLayout g_dsl;
    VkPipelineLayout g_pl;
    VkPipeline g_pipe_rows, g_pipe_out;
    VkSampler g_samp;
    VkDescriptorPool g_pool;

    struct Image
    {
        VkImage img = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    struct Buffer
    {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        void *map = nullptr;
        VkDeviceSize size = 0;
    };
    Image g_idx, g_out;
    VkFramebuffer g_fb_rows, g_fb_out;
    int g_w, g_h;
    bool g_have_picture;
    Buffer g_rows, g_arena, g_tables, g_overlay, g_shot;
    char g_shot_path[256];          // a shot copied this refresh, written at the next (its fence has passed)
    bool g_shot_pending;

    struct PC
    {
        float inv_w, inv_h;
        int32_t first, k, ow;
    };

    // frames: the game fills one, one waits for the main thread, the main thread copies one
    enum { FREE, FILLING, READY, TAKEN };
    struct Slot
    {
        RowsFrame f;
        int state;
        uint64_t seq;
    };
    Slot g_slots[3];
    std::mutex g_mu;
    uint64_t g_seq;

    int g_stats = -1;
    uint64_t g_since, g_rows_n, g_bytes_n;
    double g_ms;
    unsigned g_frames;

    bool Fail(const char *what, VkResult r)
    {
        fprintf(stderr, "[rows] Vulkan: %s failed (%d)\n", what, (int)r);
        return false;
    }
#define RVK_TRY(call)                                                                                                  \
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
        RVK_TRY(vkCreateBuffer(D.dev, &bi, nullptr, &b.buf));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(D.dev, b.buf, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        RVK_TRY(vkAllocateMemory(D.dev, &ai, nullptr, &b.mem));
        RVK_TRY(vkBindBufferMemory(D.dev, b.buf, b.mem, 0));
        RVK_TRY(vkMapMemory(D.dev, b.mem, 0, VK_WHOLE_SIZE, 0, &b.map));
        b.size = size;
        return true;
    }

    bool MakeImage(Image &im, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage)
    {
        VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = fmt;
        ii.extent = { w, h, 1 };
        ii.mipLevels = 1;
        ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = usage;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        RVK_TRY(vkCreateImage(D.dev, &ii, nullptr, &im.img));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(D.dev, im.img, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ai.memoryTypeIndex == UINT32_MAX)
            ai.memoryTypeIndex = MemType(req.memoryTypeBits, 0);
        RVK_TRY(vkAllocateMemory(D.dev, &ai, nullptr, &im.mem));
        RVK_TRY(vkBindImageMemory(D.dev, im.img, im.mem, 0));
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = im.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        RVK_TRY(vkCreateImageView(D.dev, &vi, nullptr, &im.view));
        return true;
    }

    void DropImage(Image &im)
    {
        if (im.view) vkDestroyImageView(D.dev, im.view, nullptr);
        if (im.img) vkDestroyImage(D.dev, im.img, nullptr);
        if (im.mem) vkFreeMemory(D.dev, im.mem, nullptr);
        im = Image();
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

    VkPipeline MakePipeline(const uint32_t *vs_code, size_t vs_bytes, const uint32_t *fs_code, size_t fs_bytes,
                            VkRenderPass pass)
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
            VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
            VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
            vp.viewportCount = vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE;
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState cb = {};
            cb.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                VK_COLOR_COMPONENT_A_BIT;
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

    bool Init()
    {
#define RVK_LOAD(name)                                                                                                 \
    name = (PFN_##name)D.gipa(D.inst, #name);                                                                          \
    if (!name) {                                                                                                       \
        fprintf(stderr, "[rows] Vulkan: no %s\n", #name);                                                              \
        return false;                                                                                                  \
    }
        RVK_FUNCS(RVK_LOAD)
#undef RVK_LOAD
        vkGetPhysicalDeviceMemoryProperties(D.phys, &g_mem);

        // the rows: the index picture cleared, written, read back by rows that read the destination (GENERAL layout,
        // a self-dependency for the breaks), then sampled by the composition
        VkAttachmentDescription a = {};
        a.format = VK_FORMAT_R8_UINT;
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference cref = { 0, VK_IMAGE_LAYOUT_GENERAL };
        VkAttachmentReference iref = { 0, VK_IMAGE_LAYOUT_GENERAL };
        VkSubpassDescription sub = {};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &cref;
        sub.inputAttachmentCount = 1;
        sub.pInputAttachments = &iref;
        VkSubpassDependency deps[3] = {};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT |
                                VK_ACCESS_SHADER_READ_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        deps[2].srcSubpass = 0;
        deps[2].dstSubpass = 0;
        deps[2].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[2].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[2].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[2].dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
        deps[2].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
        VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rp.attachmentCount = 1;
        rp.pAttachments = &a;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 3;
        rp.pDependencies = deps;
        RVK_TRY(vkCreateRenderPass(D.dev, &rp, nullptr, &g_rp_first));
        // later frames start from the last picture: pixels no row covers keep it, as in the game's own bitmap
        a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        a.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        RVK_TRY(vkCreateRenderPass(D.dev, &rp, nullptr, &g_rp_rows));
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        // the composition: written whole, then sampled by the host's post passes (or copied for a shot)
        a.format = VK_FORMAT_R8G8B8A8_UNORM;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        cref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        sub.inputAttachmentCount = 0;
        sub.pInputAttachments = nullptr;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        rp.dependencyCount = 2;
        RVK_TRY(vkCreateRenderPass(D.dev, &rp, nullptr, &g_rp_out));

        const VkShaderStageFlags vf = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutBinding b[6] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, vf, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
            { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
            { 3, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
            { 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
            { 5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr } };
        VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        li.bindingCount = 6;
        li.pBindings = b;
        RVK_TRY(vkCreateDescriptorSetLayout(D.dev, &li, nullptr, &g_dsl));
        VkPushConstantRange pr = { vf, 0, sizeof(PC) };
        VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pi.setLayoutCount = 1;
        pi.pSetLayouts = &g_dsl;
        pi.pushConstantRangeCount = 1;
        pi.pPushConstantRanges = &pr;
        RVK_TRY(vkCreatePipelineLayout(D.dev, &pi, nullptr, &g_pl));

        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_NEAREST;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        RVK_TRY(vkCreateSampler(D.dev, &si, nullptr, &g_samp));

        VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16 }, { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 4 },
                                       { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 } };
        VkDescriptorPoolCreateInfo dp = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dp.maxSets = 4;
        dp.poolSizeCount = 3;
        dp.pPoolSizes = ps;
        RVK_TRY(vkCreateDescriptorPool(D.dev, &dp, nullptr, &g_pool));

        g_pipe_rows = MakePipeline(rows_vert, sizeof rows_vert, rows, sizeof rows, g_rp_rows);
        g_pipe_out = MakePipeline(quad_vert, sizeof quad_vert, rows_compose, sizeof rows_compose, g_rp_out);
        return g_pipe_rows && g_pipe_out;
    }

    void DropTarget()
    {
        vkDeviceWaitIdle(D.dev);
        if (g_fb_rows) vkDestroyFramebuffer(D.dev, g_fb_rows, nullptr);
        if (g_fb_out) vkDestroyFramebuffer(D.dev, g_fb_out, nullptr);
        g_fb_rows = g_fb_out = VK_NULL_HANDLE;
        DropImage(g_idx);
        DropImage(g_out);
        g_w = g_h = 0;
        g_have_picture = false;
    }

    bool EnsureTarget(int w, int h)
    {
        if (g_idx.img && g_w == w && g_h == h)
            return true;
        DropTarget();
        if (!MakeImage(g_idx, (uint32_t)w, (uint32_t)h, VK_FORMAT_R8_UINT,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) ||
            !MakeImage(g_out, (uint32_t)w, (uint32_t)h, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
            return false;
        VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = g_rp_rows;
        fi.attachmentCount = 1;
        fi.pAttachments = &g_idx.view;
        fi.width = (uint32_t)w;
        fi.height = (uint32_t)h;
        fi.layers = 1;
        RVK_TRY(vkCreateFramebuffer(D.dev, &fi, nullptr, &g_fb_rows));
        fi.renderPass = g_rp_out;
        fi.pAttachments = &g_out.view;
        RVK_TRY(vkCreateFramebuffer(D.dev, &fi, nullptr, &g_fb_out));
        g_w = w;
        g_h = h;
        fprintf(stderr, "[rows] GPU picture %d x %d\n", w, h);
        return true;
    }

    void WriteShot()
    {
        FILE *f = fopen(g_shot_path, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", g_w, g_h);
            const uint8_t *p = (const uint8_t *)g_shot.map;
            std::vector<uint8_t> row((size_t)g_w * 3);
            for (int y = 0; y < g_h; y++) {
                for (int x = 0; x < g_w; x++) {
                    const uint8_t *c = p + ((size_t)y * g_w + x) * 4;
                    row[x * 3] = c[0];
                    row[x * 3 + 1] = c[1];
                    row[x * 3 + 2] = c[2];
                }
                fwrite(row.data(), 1, row.size(), f);
            }
            fclose(f);
        }
        g_shot_pending = false;
    }

    bool Draw(VkCommandBuffer cmd, const RowsFrame *f)
    {
        if (!EnsureTarget(f->w, f->h))
            return false;
        const VkBufferUsageFlags ssbo = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        const size_t rbytes = (size_t)f->nrows * sizeof(RowsRow), abytes = ((size_t)f->narena + 4) & ~(size_t)3;
        const size_t obytes = (size_t)f->ow * f->oh * 4;
        if (!MakeBuffer(g_rows, rbytes + sizeof(RowsRow), ssbo) || !MakeBuffer(g_arena, abytes + 4, ssbo) ||
            !MakeBuffer(g_tables, 2048, ssbo) || !MakeBuffer(g_overlay, obytes + 4, ssbo))
            return false;
        memcpy(g_rows.map, f->rows, rbytes);
        memcpy(g_arena.map, f->arena, f->narena);
        memcpy(g_tables.map, f->pal, 1024);
        memcpy((uint8_t *)g_tables.map + 1024, f->shade, 1024);
        memcpy(g_overlay.map, f->overlay, obytes);

        VkDescriptorSet sets[2];
        VkDescriptorSetLayout ls[2] = { g_dsl, g_dsl };
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = g_pool;
        ai.descriptorSetCount = 2;
        ai.pSetLayouts = ls;
        if (vkAllocateDescriptorSets(D.dev, &ai, sets) != VK_SUCCESS)
            return false;
        VkDescriptorBufferInfo bi[4] = { { g_rows.buf, 0, VK_WHOLE_SIZE }, { g_arena.buf, 0, VK_WHOLE_SIZE },
                                         { g_tables.buf, 0, VK_WHOLE_SIZE }, { g_overlay.buf, 0, VK_WHOLE_SIZE } };
        VkDescriptorImageInfo in = { VK_NULL_HANDLE, g_idx.view, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo smp = { g_samp, g_idx.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet w[7] = {};
        const uint32_t bind_rows[4] = { 0, 1, 2, 3 };
        for (int i = 0; i < 4; i++) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = sets[0];
            w[i].dstBinding = bind_rows[i];
            w[i].descriptorCount = 1;
            if (i < 3) {
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                w[i].pBufferInfo = &bi[i];
            } else {
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
                w[i].pImageInfo = &in;
            }
        }
        const uint32_t bind_out[3] = { 2, 4, 5 };
        for (int i = 0; i < 3; i++) {
            VkWriteDescriptorSet &x = w[4 + i];
            x.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            x.dstSet = sets[1];
            x.dstBinding = bind_out[i];
            x.descriptorCount = 1;
            if (i < 2) {
                x.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                x.pBufferInfo = &bi[i == 0 ? 2 : 3];
            } else {
                x.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                x.pImageInfo = &smp;
            }
        }
        vkUpdateDescriptorSets(D.dev, 7, w, 0, nullptr);

        PC pc = { 1.0f / (float)f->w, 1.0f / (float)f->h, 0, f->k, f->ow };
        VkViewport vpt = { 0, 0, (float)f->w, (float)f->h, 0, 1 };
        VkRect2D full = { { 0, 0 }, { (uint32_t)f->w, (uint32_t)f->h } };
        VkClearValue clear = {};
        VkRenderPassBeginInfo rb = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rb.renderPass = g_have_picture ? g_rp_rows : g_rp_first;
        rb.framebuffer = g_fb_rows;
        rb.renderArea = full;
        rb.clearValueCount = 1;
        rb.pClearValues = &clear;
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd, 0, 1, &vpt);
        vkCmdSetScissor(cmd, 0, 1, &full);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe_rows);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &sets[0], 0, nullptr);
        uint32_t at = 0;
        for (uint32_t b = 0; b <= f->nbreaks; b++) {
            const uint32_t end = b < f->nbreaks ? f->breaks[b] : f->nrows;
            if (end > at) {
                pc.first = (int32_t)at;
                vkCmdPushConstants(cmd, g_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
                vkCmdDraw(cmd, 6, end - at, 0, 0);
                at = end;
            }
            if (b < f->nbreaks) {       // the rows from here read what the rows before wrote
                VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
                mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                mb.dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                     VK_DEPENDENCY_BY_REGION_BIT, 1, &mb, 0, nullptr, 0, nullptr);
            }
        }
        vkCmdEndRenderPass(cmd);

        rb.renderPass = g_rp_out;
        rb.framebuffer = g_fb_out;
        rb.clearValueCount = 0;
        rb.pClearValues = nullptr;
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd, 0, 1, &vpt);
        vkCmdSetScissor(cmd, 0, 1, &full);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe_out);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &sets[1], 0, nullptr);
        vkCmdPushConstants(cmd, g_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);

        if (f->shot[0] && !g_shot_pending && MakeBuffer(g_shot, (VkDeviceSize)f->w * f->h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
            VkImageMemoryBarrier ib = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            ib.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            ib.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            ib.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            ib.image = g_out.img;
            ib.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                                 nullptr, 1, &ib);
            VkBufferImageCopy c = {};
            c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            c.imageExtent = { (uint32_t)f->w, (uint32_t)f->h, 1 };
            vkCmdCopyImageToBuffer(cmd, g_out.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_shot.buf, 1, &c);
            ib.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0,
                                 nullptr, 1, &ib);
            snprintf(g_shot_path, sizeof g_shot_path, "%s", f->shot);
            g_shot_pending = true;
        }
        g_have_picture = true;
        return true;
    }

    // the host's refresh (main thread), after the GPU finished the last one
    bool Scene(const VkrDevice &, VkCommandBuffer cmd, VkrScenePicture *out)
    {
        if (g_shot_pending)
            WriteShot();
        vkResetDescriptorPool(D.dev, g_pool, 0);
        Slot *s = nullptr;
        {
            std::lock_guard<std::mutex> l(g_mu);
            for (Slot &x : g_slots)
                if (x.state == READY && (!s || x.seq > s->seq))
                    s = &x;
            if (s)
                s->state = TAKEN;
        }
        bool fresh = false;
        if (s) {
            const uint64_t t0 = host_ticks_ns();
            if (cmd && Draw(cmd, &s->f)) {
                fresh = true;
                host_count_frame();
            }
            if (g_stats < 0)
                g_stats = getenv("NFSPC_ROWS_STATS") != nullptr;
            if (g_stats) {
                g_frames++;
                g_rows_n += s->f.nrows;
                g_bytes_n += s->f.narena;
                g_ms += (double)(host_ticks_ns() - t0) / 1e6;
                if (!g_since)
                    g_since = t0;
                if (t0 - g_since >= 2000000000ull) {
                    fprintf(stderr, "[rows] GPU: %u frames in %.1f s, %.2f ms each to record (%d x %d), %llu rows and %llu "
                                    "arena bytes a frame\n", g_frames, (double)(t0 - g_since) / 1e9, g_ms / g_frames, g_w, g_h,
                            (unsigned long long)(g_rows_n / g_frames), (unsigned long long)(g_bytes_n / g_frames));
                    g_since = t0;
                    g_frames = 0;
                    g_rows_n = g_bytes_n = 0;
                    g_ms = 0;
                }
            }
            std::lock_guard<std::mutex> l(g_mu);
            s->state = FREE;
        }
        if (!g_have_picture)
            return false;
        out->view = g_out.view;
        out->w = (uint32_t)g_w;
        out->h = (uint32_t)g_h;
        out->fresh = fresh;
        return true;
    }

    template <typename T> T *Grow(T *p, uint32_t &cap, uint32_t need)
    {
        if (need <= cap)
            return p;
        uint32_t c = cap ? cap : 1024;
        while (c < need)
            c *= 2;
        T *q = (T *)realloc(p, (size_t)c * sizeof(T));
        if (!q)
            abort();
        cap = c;
        return q;
    }
}

extern "C" int rows_gpu_start(void)
{
    if (g_state)
        return g_state > 0;
    if (!vkr_ready())           // not yet (the window comes up later) or headless: asked again next time
        return 0;
    g_state = -1;
    D = vkr_device();
    if (!Init()) {
        fprintf(stderr, "[rows] the GPU path is not available: drawing on the CPU\n");
        return 0;
    }
    g_state = 1;
    vkr_set_scene(Scene);
    fprintf(stderr, "[rows] drawing the race on the GPU\n");
    return 1;
}

extern "C" RowsFrame *rows_gpu_begin(int w, int h, int k, int ow, int oh)
{
    Slot *s = nullptr;
    {
        std::lock_guard<std::mutex> l(g_mu);
        for (Slot &x : g_slots)             // a free slot, else the oldest frame not taken yet
            if (x.state == FREE) {
                s = &x;
                break;
            }
        if (!s)
            for (Slot &x : g_slots)
                if (x.state == READY && (!s || x.seq < s->seq))
                    s = &x;
        if (!s)
            return nullptr;
        s->state = FILLING;
    }
    RowsFrame &f = s->f;
    f.w = w;
    f.h = h;
    f.k = k;
    f.ow = ow;
    f.oh = oh;
    f.nrows = f.narena = f.nbreaks = 0;
    f.overlay = Grow(f.overlay, f.cap_overlay, (uint32_t)(ow * oh));
    f.shot[0] = 0;
    return &f;
}

extern "C" void rows_gpu_end(RowsFrame *f)
{
    std::lock_guard<std::mutex> l(g_mu);
    for (Slot &x : g_slots)
        if (&x.f == f) {
            x.state = READY;
            x.seq = ++g_seq;
        }
}

extern "C" void rows_gpu_cancel(RowsFrame *f)
{
    std::lock_guard<std::mutex> l(g_mu);
    for (Slot &x : g_slots)
        if (&x.f == f)
            x.state = FREE;
}

extern "C" RowsRow *rows_gpu_row(RowsFrame *f)
{
    f->rows = Grow(f->rows, f->cap_rows, f->nrows + 1);
    RowsRow *r = &f->rows[f->nrows++];
    memset(r, 0, sizeof *r);
    return r;
}

extern "C" uint32_t rows_gpu_bytes(RowsFrame *f, const uint8_t *src, uint32_t n)
{
    f->arena = Grow(f->arena, f->cap_arena, f->narena + n + 4);
    const uint32_t at = f->narena;
    memcpy(f->arena + at, src, n);
    f->narena += n;
    return at;
}

extern "C" void rows_gpu_break(RowsFrame *f)
{
    if (f->nbreaks && f->breaks[f->nbreaks - 1] == f->nrows)
        return;
    f->breaks = Grow(f->breaks, f->cap_breaks, f->nbreaks + 1);
    f->breaks[f->nbreaks++] = f->nrows;
}
