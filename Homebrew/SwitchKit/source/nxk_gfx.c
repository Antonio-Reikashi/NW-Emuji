// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxk.h"
#include <switch.h>
#include <deko3d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define FB_NUM 2
#define FB_MAX_W 1920
#define FB_MAX_H 1080
#define SLOTS 2
#define CMD_SIZE (1024 * 1024)
#define VTX_SIZE (2 * 1024 * 1024)
#define UP_CMD_SIZE (64 * 1024)
#define CODE_SIZE (64 * 1024)
#define MAX_TEX 96
#define NUM_SAMPLERS 2

typedef struct { float x, y, u, v; uint8_t r, g, b, a; } Vtx;
typedef struct { DkMemBlock mem; DkImage img; int w, h, used; } Tex;

static DkDevice dev;
static DkQueue queue;
static DkCmdBuf cmd, upcmd;
static DkMemBlock cmdmem, upmem, vtxmem, codemem, descmem, fbmem;
static DkShader vsh, fsh;
static DkImage fb[FB_NUM];
static DkSwapchain swapchain;
static DkFence fence[SLOTS];
static int fence_used[SLOTS];
static uint32_t fb_slot_size;
static uint32_t code_off;
static Tex tex[MAX_TEX];
static int white_tex = -1;

static int fb_w = 1280, fb_h = 720, docked;
static int slot, img_slot, frame_open;
static uint64_t frame_no;
static Vtx *vbuf;
static int vcount, vcap;
static int b_tex = -1, b_blend = -1, b_first;
static float view_s = 1, view_x, view_y;
static double t_last;
static float last_ms = 16.7f;
static float asset_scale = 1.0f;

static DkBlendState blends[2];

void nk_sys_init(void);
void nk_sys_exit(void);
void nk_sys_frame(void);

double nk_now(void) { return (double)armGetSystemTick() / (double)armGetSystemTickFreq(); }
float nk_frame_ms(void) { return last_ms; }
int nk_fb_w(void) { return fb_w; }
int nk_fb_h(void) { return fb_h; }
int nk_docked(void) { return docked; }

static uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }

static DkMemBlock memblock(uint32_t size, uint32_t flags)
{
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, dev, align_up(size, DK_MEMBLOCK_ALIGNMENT));
    m.flags = flags;
    return dkMemBlockCreate(&m);
}

static int load_shader(DkShader *s, const char *path)
{
    size_t len = 0;
    void *data = nk_read_file(path, &len);
    if (!data || code_off + len > CODE_SIZE) { free(data); return 0; }
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(codemem) + code_off, data, len);
    free(data);
    DkShaderMaker m;
    dkShaderMakerDefaults(&m, codemem, code_off);
    dkShaderInitialize(s, &m);
    code_off += align_up((uint32_t)len, DK_SHADER_CODE_ALIGNMENT);
    return 1;
}

static void make_swapchain(void)
{
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = fb_w;
    lm.dimensions[1] = fb_h;
    DkImageLayout lay;
    dkImageLayoutInitialize(&lay, &lm);
    DkImage const *imgs[FB_NUM];
    for (int i = 0; i < FB_NUM; i++) {
        dkImageInitialize(&fb[i], &lay, fbmem, i * fb_slot_size);
        imgs[i] = &fb[i];
    }
    DkSwapchainMaker sm;
    dkSwapchainMakerDefaults(&sm, dev, nwindowGetDefault(), imgs, FB_NUM);
    swapchain = dkSwapchainCreate(&sm);
}

static void read_mode(void)
{
    docked = appletGetOperationMode() == AppletOperationMode_Console;
    fb_w = docked ? 1920 : 1280;
    fb_h = docked ? 1080 : 720;
}

int nk_init(void)
{
    romfsInit();
    nk_sys_init();
    read_mode();

    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dev = dkDeviceCreate(&dm);

    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = FB_MAX_W;
    lm.dimensions[1] = FB_MAX_H;
    DkImageLayout lay;
    dkImageLayoutInitialize(&lay, &lm);
    fb_slot_size = align_up(dkImageLayoutGetSize(&lay), dkImageLayoutGetAlignment(&lay));
    fbmem = memblock(FB_NUM * fb_slot_size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    make_swapchain();

    codemem = memblock(CODE_SIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    if (!load_shader(&vsh, "romfs:/shaders/nk_vsh.dksh") || !load_shader(&fsh, "romfs:/shaders/nk_fsh.dksh")) return 0;

    cmdmem = memblock(SLOTS * CMD_SIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    upmem = memblock(UP_CMD_SIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    vtxmem = memblock(SLOTS * VTX_SIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    descmem = memblock(MAX_TEX * sizeof(DkImageDescriptor) + NUM_SAMPLERS * sizeof(DkSamplerDescriptor),
                       DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);

    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, dev);
    cmd = dkCmdBufCreate(&cm);
    upcmd = dkCmdBufCreate(&cm);

    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, dev);
    qm.flags = DkQueueFlags_Graphics;
    queue = dkQueueCreate(&qm);

    DkSamplerDescriptor *sd = (DkSamplerDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(descmem) + MAX_TEX * sizeof(DkImageDescriptor));
    for (int i = 0; i < NUM_SAMPLERS; i++) {
        DkSampler s;
        dkSamplerDefaults(&s);
        s.minFilter = s.magFilter = i == 0 ? DkFilter_Linear : DkFilter_Nearest;
        s.wrapMode[0] = s.wrapMode[1] = s.wrapMode[2] = DkWrapMode_ClampToEdge;
        dkSamplerDescriptorInitialize(&sd[i], &s);
    }

    dkBlendStateDefaults(&blends[NK_ALPHA]);
    blends[NK_ALPHA].srcColorBlendFactor = DkBlendFactor_SrcAlpha;
    blends[NK_ALPHA].dstColorBlendFactor = DkBlendFactor_InvSrcAlpha;
    blends[NK_ALPHA].srcAlphaBlendFactor = DkBlendFactor_One;
    blends[NK_ALPHA].dstAlphaBlendFactor = DkBlendFactor_InvSrcAlpha;
    dkBlendStateDefaults(&blends[NK_ADD]);
    blends[NK_ADD].srcColorBlendFactor = DkBlendFactor_SrcAlpha;
    blends[NK_ADD].dstColorBlendFactor = DkBlendFactor_One;
    blends[NK_ADD].srcAlphaBlendFactor = DkBlendFactor_Zero;
    blends[NK_ADD].dstAlphaBlendFactor = DkBlendFactor_One;

    static const uint8_t white[16] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    white_tex = nk_tex(2, 2, 4, white);
    t_last = nk_now();
    return white_tex >= 0;
}

void nk_exit(void)
{
    dkQueueWaitIdle(queue);
    for (int i = 0; i < MAX_TEX; i++) if (tex[i].used) dkMemBlockDestroy(tex[i].mem);
    dkQueueDestroy(queue);
    dkCmdBufDestroy(upcmd);
    dkCmdBufDestroy(cmd);
    dkMemBlockDestroy(descmem);
    dkMemBlockDestroy(vtxmem);
    dkMemBlockDestroy(upmem);
    dkMemBlockDestroy(cmdmem);
    dkMemBlockDestroy(codemem);
    dkSwapchainDestroy(swapchain);
    dkMemBlockDestroy(fbmem);
    dkDeviceDestroy(dev);
    nk_sys_exit();
    romfsExit();
}

int nk_white(void) { return white_tex; }

int nk_tex(int w, int h, int bpp, const void *px)
{
    int id = -1;
    for (int i = 0; i < MAX_TEX; i++) if (!tex[i].used) { id = i; break; }
    if (id < 0 || w <= 0 || h <= 0) return -1;
    Tex *t = &tex[id];
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = 0;
    lm.format = bpp == 1 ? DkImageFormat_R8_Unorm : DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = w;
    lm.dimensions[1] = h;
    DkImageLayout lay;
    dkImageLayoutInitialize(&lay, &lm);
    t->mem = memblock(dkImageLayoutGetSize(&lay), DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!t->mem) return -1;
    dkImageInitialize(&t->img, &lay, t->mem, 0);
    t->w = w; t->h = h; t->used = 1;

    uint32_t bytes = (uint32_t)w * h * bpp;
    DkMemBlock stg = memblock(bytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    memcpy(dkMemBlockGetCpuAddr(stg), px, bytes);

    DkImageView cv;
    dkImageViewDefaults(&cv, &t->img);
    DkImageView dv = cv;
    if (bpp == 1) {
        dv.swizzle[0] = DkImageSwizzle_One;
        dv.swizzle[1] = DkImageSwizzle_One;
        dv.swizzle[2] = DkImageSwizzle_One;
        dv.swizzle[3] = DkImageSwizzle_Red;
    }
    DkImageDescriptor *desc = (DkImageDescriptor *)dkMemBlockGetCpuAddr(descmem);
    dkImageDescriptorInitialize(&desc[id], &dv, false, false);

    dkCmdBufClear(upcmd);
    dkCmdBufAddMemory(upcmd, upmem, 0, UP_CMD_SIZE);
    DkCopyBuf src = {dkMemBlockGetGpuAddr(stg), 0, 0};
    DkImageRect r = {0, 0, 0, (uint32_t)w, (uint32_t)h, 1};
    dkCmdBufCopyBufferToImage(upcmd, &src, &cv, &r, 0);
    dkCmdBufBarrier(upcmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(upcmd));
    dkQueueWaitIdle(queue);
    dkMemBlockDestroy(stg);
    return id;
}

void nk_tex_free(int id)
{
    if (id < 0 || id >= MAX_TEX || !tex[id].used) return;
    dkQueueWaitIdle(queue);
    dkMemBlockDestroy(tex[id].mem);
    memset(&tex[id], 0, sizeof(Tex));
}

void nk_tex_size(int id, int *w, int *h)
{
    if (id < 0 || id >= MAX_TEX || !tex[id].used) { *w = *h = 1; return; }
    *w = tex[id].w; *h = tex[id].h;
}

static void flush(void)
{
    if (b_tex < 0 || vcount == b_first) { b_first = vcount; return; }
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle((uint32_t)b_tex, 0));
    dkCmdBufBindBlendState(cmd, 0, &blends[b_blend]);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, (uint32_t)(vcount - b_first), 1, (uint32_t)b_first, 0);
    b_first = vcount;
}

int nk_begin(NkCol clear)
{
    if (!appletMainLoop()) return 0;
    if ((frame_no % 30) == 0) {
        int was = docked, ow = fb_w;
        read_mode();
        if (was != docked || ow != fb_w) {
            dkQueueWaitIdle(queue);
            dkSwapchainDestroy(swapchain);
            make_swapchain();
        }
    }
    double now = nk_now();
    last_ms = (float)((now - t_last) * 1000.0);
    t_last = now;
    nk_sys_frame();

    slot = (int)(frame_no % SLOTS);
    if (fence_used[slot]) dkFenceWait(&fence[slot], -1);
    dkCmdBufClear(cmd);
    dkCmdBufAddMemory(cmd, cmdmem, slot * CMD_SIZE, CMD_SIZE);
    img_slot = dkQueueAcquireImage(queue, swapchain);

    DkImageView view;
    dkImageViewDefaults(&view, &fb[img_slot]);
    dkCmdBufBindRenderTarget(cmd, &view, NULL);
    DkViewport vp = {0.0f, 0.0f, (float)fb_w, (float)fb_h, 0.0f, 1.0f};
    DkScissor sc = {0, 0, (uint32_t)fb_w, (uint32_t)fb_h};
    dkCmdBufSetViewports(cmd, 0, &vp, 1);
    dkCmdBufSetScissors(cmd, 0, &sc, 1);
    dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, clear.r / 255.0f, clear.g / 255.0f, clear.b / 255.0f, 1.0f);

    DkShader const *sh[] = {&vsh, &fsh};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh, 2);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    dkCmdBufBindRasterizerState(cmd, &rs);
    DkColorState cs;
    dkColorStateDefaults(&cs);
    cs.blendEnableMask = 1;
    dkCmdBufBindColorState(cmd, &cs);
    DkColorWriteState cw;
    dkColorWriteStateDefaults(&cw);
    dkCmdBufBindColorWriteState(cmd, &cw);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = 0;
    ds.depthWriteEnable = 0;
    dkCmdBufBindDepthStencilState(cmd, &ds);

    static const DkVtxAttribState attribs[] = {
        {0, 0, offsetof(Vtx, x), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
        {0, 0, offsetof(Vtx, u), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
        {0, 0, offsetof(Vtx, r), DkVtxAttribSize_4x8, DkVtxAttribType_Unorm, 0},
    };
    static const DkVtxBufferState vbs[] = {{sizeof(Vtx), 0}};
    dkCmdBufBindVtxAttribState(cmd, attribs, 3);
    dkCmdBufBindVtxBufferState(cmd, vbs, 1);
    DkGpuAddr d = dkMemBlockGetGpuAddr(descmem);
    dkCmdBufBindImageDescriptorSet(cmd, d, MAX_TEX);
    dkCmdBufBindSamplerDescriptorSet(cmd, d + MAX_TEX * sizeof(DkImageDescriptor), NUM_SAMPLERS);
    dkCmdBufBindVtxBuffer(cmd, 0, dkMemBlockGetGpuAddr(vtxmem) + (DkGpuAddr)slot * VTX_SIZE, VTX_SIZE);

    vbuf = (Vtx *)((uint8_t *)dkMemBlockGetCpuAddr(vtxmem) + (size_t)slot * VTX_SIZE);
    vcap = VTX_SIZE / sizeof(Vtx);
    vcount = 0; b_first = 0; b_tex = -1; b_blend = -1;
    frame_open = 1;
    return 1;
}

void nk_end(void)
{
    if (!frame_open) return;
    flush();
    dkCmdBufSignalFence(cmd, &fence[slot], true);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmd));
    dkQueuePresentImage(queue, swapchain, img_slot);
    fence_used[slot] = 1;
    frame_open = 0;
    frame_no++;
}

void nk_view(float scale, float tx, float ty) { view_s = scale; view_x = tx; view_y = ty; }
float nk_view_scale(void) { return view_s; }

void nk_to_logical(float fx, float fy, float *lx, float *ly)
{
    *lx = (fx - view_x) / view_s;
    *ly = (fy - view_y) / view_s;
}

void nk_quad(int t, const float xy[8], const float uv[8], const NkCol *col, int ncol, int blend)
{
    if (!frame_open || t < 0 || t >= MAX_TEX || !tex[t].used) return;
    if (vcount + 6 > vcap) return;
    if (t != b_tex || blend != b_blend) { flush(); b_tex = t; b_blend = blend; }
    float iw = 1.0f / tex[t].w, ih = 1.0f / tex[t].h;
    float sx = 2.0f / fb_w, sy = 2.0f / fb_h;
    Vtx q[4];
    for (int i = 0; i < 4; i++) {
        float X = xy[i * 2] * view_s + view_x, Y = xy[i * 2 + 1] * view_s + view_y;
        q[i].x = X * sx - 1.0f;
        q[i].y = 1.0f - Y * sy;
        q[i].u = uv[i * 2] * iw;
        q[i].v = uv[i * 2 + 1] * ih;
        NkCol c = col[ncol == 4 ? i : 0];
        q[i].r = c.r; q[i].g = c.g; q[i].b = c.b; q[i].a = c.a;
    }
    Vtx *o = vbuf + vcount;
    o[0] = q[0]; o[1] = q[1]; o[2] = q[2];
    o[3] = q[0]; o[4] = q[2]; o[5] = q[3];
    vcount += 6;
}

void nk_rect(float x, float y, float w, float h, NkCol c)
{
    if (!c.a) return;
    float xy[8] = {x, y, x + w, y, x + w, y + h, x, y + h};
    float uv[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    nk_quad(white_tex, xy, uv, &c, 1, NK_ALPHA);
}

void nk_grad(float x, float y, float w, float h, NkCol c0, NkCol c1, int vertical)
{
    float xy[8] = {x, y, x + w, y, x + w, y + h, x, y + h};
    float uv[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    NkCol c[4];
    if (vertical) { c[0] = c[1] = c0; c[2] = c[3] = c1; }
    else { c[0] = c[3] = c0; c[1] = c[2] = c1; }
    nk_quad(white_tex, xy, uv, c, 4, NK_ALPHA);
}

void nk_clip(float x, float y, float w, float h)
{
    if (!frame_open) return;
    flush();
    float X0 = x * view_s + view_x, Y0 = y * view_s + view_y;
    float X1 = (x + w) * view_s + view_x, Y1 = (y + h) * view_s + view_y;
    if (X0 < 0) X0 = 0;
    if (Y0 < 0) Y0 = 0;
    if (X1 > fb_w) X1 = (float)fb_w;
    if (Y1 > fb_h) Y1 = (float)fb_h;
    DkScissor sc = {(uint32_t)X0, (uint32_t)Y0, (uint32_t)(X1 > X0 ? X1 - X0 : 0), (uint32_t)(Y1 > Y0 ? Y1 - Y0 : 0)};
    dkCmdBufSetScissors(cmd, 0, &sc, 1);
}

void nk_noclip(void)
{
    if (!frame_open) return;
    flush();
    DkScissor sc = {0, 0, (uint32_t)fb_w, (uint32_t)fb_h};
    dkCmdBufSetScissors(cmd, 0, &sc, 1);
}

void *nk_read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = n > 0 ? malloc((size_t)n) : NULL;
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return NULL; }
    fclose(f);
    if (len) *len = (size_t)n;
    return buf;
}

static int rd16(const uint8_t *p) { return (short)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

int nk_atlas_load(NkAtlas *a, const char *path)
{
    memset(a, 0, sizeof(*a));
    size_t len = 0;
    uint8_t *buf = (uint8_t *)nk_read_file(path, &len);
    if (!buf || len < 10) { free(buf); return 0; }
    if (!memcmp(buf, "WGZ1", 4) && len > 8) {
        uLongf raw = rd32(buf + 4);
        uint8_t *out = (uint8_t *)malloc(raw);
        if (!out || uncompress(out, &raw, buf + 8, (uLong)(len - 8)) != Z_OK) { free(out); free(buf); return 0; }
        free(buf);
        buf = out;
        len = raw;
    }
    if (memcmp(buf, "WGA1", 4)) { free(buf); return 0; }
    a->bpp = buf[4];
    a->npages = rd16(buf + 6);
    a->n = rd16(buf + 8);
    size_t off = 10;
    for (int p = 0; p < a->npages; p++) {
        int w = rd16(buf + off) & 0xffff, h = rd16(buf + off + 2) & 0xffff;
        off += 4;
        a->tex[p] = p < NK_ATLAS_PAGES ? nk_tex(w, h, a->bpp, buf + off) : -1;
        off += (size_t)w * h * a->bpp;
    }
    a->e = (short *)malloc(sizeof(short) * 10 * a->n);
    for (int i = 0; i < a->n * 10; i++) a->e[i] = (short)rd16(buf + off + i * 2);
    free(buf);
    return 1;
}

void nk_atlas_free(NkAtlas *a)
{
    for (int p = 0; p < a->npages && p < NK_ATLAS_PAGES; p++) nk_tex_free(a->tex[p]);
    free(a->e);
    memset(a, 0, sizeof(*a));
}

void nk_atlas_quad(const NkAtlas *a, int id, float x, float y, float w, float h, float rot, float px, float py, NkCol c, int blend)
{
    if (!a->e || id < 0 || id >= a->n || !c.a) return;
    const short *e = a->e + id * 10;
    float u0 = e[1], v0 = e[2], u1 = e[1] + e[3], v1 = e[2] + e[4];
    float xy[8] = {x, y, x + w, y, x + w, y + h, x, y + h};
    if (rot != 0.0f) {
        float r = rot * 3.14159265f / 180.0f, cs = cosf(r), sn = sinf(r);
        for (int i = 0; i < 4; i++) {
            float dx = xy[i * 2] - px, dy = xy[i * 2 + 1] - py;
            xy[i * 2] = px + dx * cs - dy * sn;
            xy[i * 2 + 1] = py + dx * sn + dy * cs;
        }
    }
    float uv[8] = {u0, v0, u1, v0, u1, v1, u0, v1};
    nk_quad(a->tex[e[0]], xy, uv, &c, 1, blend);
}

void nk_set_asset_scale(float s) { asset_scale = s; }
float nk_asset_scale(void) { return asset_scale; }

void nk_spr(const NkAtlas *a, int id, float x, float y, float sx, float sy, float rot, NkCol c, int blend)
{
    if (!a->e || id < 0 || id >= a->n) return;
    const short *e = a->e + id * 10;
    float k = 1.0f / asset_scale;
    float pvx = e[5] / 4.0f * sx * k, pvy = e[6] / 4.0f * sy * k;
    nk_atlas_quad(a, id, x - pvx, y - pvy, e[3] * sx * k, e[4] * sy * k, rot, x, y, c, blend);
}

float nk_spr_w(const NkAtlas *a, int id) { return (a->e && id >= 0 && id < a->n) ? a->e[id * 10 + 3] / asset_scale : 0; }
float nk_spr_h(const NkAtlas *a, int id) { return (a->e && id >= 0 && id < a->n) ? a->e[id * 10 + 4] / asset_scale : 0; }

float nk_txt_w(const NkAtlas *a, int id) { return (a->e && id >= 0 && id < a->n) ? a->e[id * 10 + 7] / 4.0f / asset_scale : 0; }
float nk_txt_h(const NkAtlas *a, int id) { return (a->e && id >= 0 && id < a->n) ? (a->e[id * 10 + 8] + a->e[id * 10 + 9]) / 1.448f / asset_scale : 0; }

static void txt_at(const NkAtlas *a, int id, float x, float cy, int align, NkCol c, float scale)
{
    const short *e = a->e + id * 10;
    float k = scale / asset_scale;
    float adv = e[7] / 4.0f * k;
    float size = (e[8] + e[9]) / 1.448f * k;
    float nx = x - (align == 1 ? adv * 0.5f : align == 2 ? adv : 0.0f);
    float base = cy + size * 0.36f;
    nk_atlas_quad(a, id, nx + e[5] * k, base + e[6] * k, e[3] * k, e[4] * k, 0, 0, 0, c, NK_ALPHA);
}

void nk_txt(const NkAtlas *a, int id, float x, float cy, int align, NkCol c, float scale)
{
    if (!a->e || id < 0 || id >= a->n || !c.a) return;
    txt_at(a, id, x, cy, align, c, scale);
}

void nk_txt_fit(const NkAtlas *a, int id, float x, float cy, int align, NkCol c, float maxw)
{
    float w = nk_txt_w(a, id);
    nk_txt(a, id, x, cy, align, c, (w > maxw && w > 0) ? maxw / w : 1.0f);
}

static uint32_t utf8_next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++;
    if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = ((c & 7) << 18) | ((p[0] & 63) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); p += 3; }
    else if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
    else if (c >= 0xC0 && p[0]) { c = ((c & 31) << 6) | (p[0] & 63); p += 1; }
    *s = (const char *)p;
    return c;
}

static int font_id(const NkFont *f, uint32_t cp)
{
    int lo = 0, hi = f->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->cps[mid] == cp) return f->first + mid;
        if (f->cps[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

float nk_font_w(const NkFont *f, const char *s)
{
    float w = 0;
    while (*s) w += nk_txt_w(f->atlas, font_id(f, utf8_next(&s)));
    return w;
}

void nk_font_txt(const NkFont *f, const char *s, float x, float cy, int align, NkCol c, float scale)
{
    if (!c.a) return;
    float w = nk_font_w(f, s) * scale;
    x -= align == 1 ? w * 0.5f : align == 2 ? w : 0;
    while (*s) {
        int id = font_id(f, utf8_next(&s));
        if (id < 0) continue;
        txt_at(f->atlas, id, x, cy, 0, c, scale);
        x += nk_txt_w(f->atlas, id) * scale;
    }
}

void nk_rrect(const NkAtlas *a, int disc, float x, float y, float w, float h, float r, NkCol c)
{
    if (!a->e || disc < 0 || disc >= a->n || !c.a) return;
    const short *e = a->e + disc * 10;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    float sx = e[1], sy = e[2], q = e[3] / 2.0f;
    int t = a->tex[e[0]];
    const float U[4] = {sx, sx + q - 1, sx + q + 1, sx + 2 * q};
    const float V[4] = {sy, sy + q - 1, sy + q + 1, sy + 2 * q};
    const float X[4] = {x, x + r, x + w - r, x + w};
    const float Y[4] = {y, y + r, y + h - r, y + h};
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            if (X[i + 1] <= X[i] || Y[j + 1] <= Y[j]) continue;
            float xy[8] = {X[i], Y[j], X[i + 1], Y[j], X[i + 1], Y[j + 1], X[i], Y[j + 1]};
            float uv[8] = {U[i], V[j], U[i + 1], V[j], U[i + 1], V[j + 1], U[i], V[j + 1]};
            nk_quad(t, xy, uv, &c, 1, NK_ALPHA);
        }
}
