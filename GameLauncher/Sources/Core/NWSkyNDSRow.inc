// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
enum { NW_BG_TEXT, NW_BG_AFFINE, NW_BG_BITMAP, NW_BG_LARGE, NW_BG_NONE };

typedef struct {
    int engine, y;
    uint32_t io, control;
    bool models;
} nw_row_t;

static __attribute__((noinline)) uint32_t nw_vram_slow(nds_t *nds, uint32_t address) { return nds_ppu_read32(nds, address & ~3u); }

static inline uint32_t nw_vram32(nds_t *nds, uint32_t address) {
    const uint64_t key = nds->mem.vram_translation_cache[SB_BFE(address,14,10)*16 + NDS_MEM_PPU];
    if (SB_LIKELY((key & ~1023ull) == nds->mem.curr_vram_translation_key)) {
        uint32_t value;
        memcpy(&value, nds->mem.vram + (key & 1023)*16*1024 + (address & 0x3ffc), 4);
        return value;
    }
    return nw_vram_slow(nds, address);
}
static inline uint16_t nw_vram16(nds_t *nds, uint32_t address) { return (uint16_t)(nw_vram32(nds, address) >> (address & 2)*8); }
static inline uint8_t nw_vram8(nds_t *nds, uint32_t address) { return (uint8_t)(nw_vram32(nds, address) >> (address & 3)*8); }

static inline void nw_tile_row(nds_t *nds, uint32_t address, bool wide, uint8_t *to) {
    if (wide) {
        const uint32_t half[2] = {nw_vram32(nds, address), nw_vram32(nds, address + 4)};
        memcpy(to, half, 8);
    } else {
        const uint64_t row = nw_vram32(nds, address);
        uint64_t spread = (row | row << 16) & 0x0000ffff0000ffffull;
        spread = (spread | spread << 8) & 0x00ff00ff00ff00ffull;
        spread = (spread | spread << 4) & 0x0f0f0f0f0f0f0f0full;
        memcpy(to, &spread, 8);
    }
}

static void nw_row_objects(nds_t *nds, nds_ppu_t *ppu, const nw_row_t *row, uint8_t window_control) {
    static const uint8_t widths[16] = {8,16,8,0, 16,32,8,0, 32,32,16,0, 64,64,32,0};
    static const uint8_t heights[16] = {8,8,16,0, 16,8,32,0, 32,16,32,0, 64,32,64,0};
    const uint32_t control = row->control;
    const uint8_t *oam = nds->mem.oam + row->engine*1024;
    const uint32_t base = row->engine ? 0x06600000 : 0x06400000;
    const uint32_t extended = row->engine ? NDS_VRAM_OBJB_SLOT0 : NDS_VRAM_OBJA_SLOT0;
    const uint16_t *colors = (const uint16_t *)(nds->mem.palette + (row->engine ? 0x600 : 0x200));
    const uint16_t mosaics = nds9_io_read16(nds, GBA_MOSAIC + row->io);
    const int mosaic_x = SB_BFE(mosaics,8,4) + 1, mosaic_y = SB_BFE(mosaics,12,4) + 1;
    for (int o = 0; o < 128; ++o) {
        uint16_t attribute[3];
        memcpy(attribute, oam + o*8, 6);
        const bool rotates = SB_BFE(attribute[0],8,1), doubled = SB_BFE(attribute[0],9,1);
        if (doubled && !rotates) continue;
        const int top = SB_BFE(attribute[0],0,8), shape = SB_BFE(attribute[1],14,2)*4 + SB_BFE(attribute[0],14,2);
        const int width = widths[shape], height = heights[shape];
        if (((row->y - top) & 0xff) >= height*(doubled ? 2 : 1)) continue;
        int left = SB_BFE(attribute[1],0,9);
        if (left & 256) left -= 512;
        const int first = left > 0 ? left : 0, reach = left + width*(doubled ? 2 : 1), last = reach > NDS_LCD_W ? NDS_LCD_W : reach;
        if (first >= last) continue;
        const int kind = SB_BFE(attribute[0],10,2);
        const bool mosaic = SB_BFE(attribute[0],12,1), wide = SB_BFE(attribute[0],13,1);
        const bool flip_x = SB_BFE(attribute[1],12,1) && !rotates, flip_y = SB_BFE(attribute[1],13,1) && !rotates;
        const int tile_base = SB_BFE(attribute[2],0,10), palette = SB_BFE(attribute[2],12,4);
        const uint32_t mark = 4u << 17 | (uint32_t)(5 - SB_BFE(attribute[2],10,2)) << 28 | 7u << 25 | (kind == 1 ? 1u << 16 : 0);
        const int line = mosaic ? ((row->y/mosaic_y)*mosaic_y - top) & 0xff : (row->y - top) & 0xff;

        const int step = wide ? 2 : 1;
        int stride = SB_BFE(control,6,1) ? width/8*step : 32, unit = 1;
        if (SB_BFE(control,4,1)) { stride = width/8*step; unit = 1 << SB_BFE(control,20,2); }
        const uint32_t tiles = base + (uint32_t)(tile_base*unit)*32;
        const bool extends = wide && SB_BFE(control,31,1);
        uint8_t texels[64];
        const bool ready = kind != 3 && !rotates;
        if (ready) {
            const int sy = flip_y ? height - line - 1 : line;
            for (int column = 0; column < width/8; column++)
                nw_tile_row(nds, tiles + (uint32_t)((column*step + (sy/8)*stride)*32 + (sy%8)*(wide ? 8 : 4)), wide, texels + column*8);
        }
        int32_t a = 0, b = 0, c = 0, d = 0;
        if (rotates) {
            const uint8_t *matrix = oam + SB_BFE(attribute[1],9,5)*0x20;
            a = *(const int16_t *)(matrix + 0x6); b = *(const int16_t *)(matrix + 0xe);
            c = *(const int16_t *)(matrix + 0x16); d = *(const int16_t *)(matrix + 0x1e);
        }
        const int64_t centre_x = (int64_t)width << (doubled ? 8 : 7), centre_y = (int64_t)height << (doubled ? 8 : 7);
        for (int x = first; x < last; ++x) {
            int sx = (mosaic ? (x/mosaic_x)*mosaic_x : x) - left, sy = line;
            uint32_t color, tag = 0;
            if (rotates) {
                const int64_t dx = (int64_t)sx*256 - centre_x, dy = (int64_t)sy*256 - centre_y;
                sx = (int)((a*dx + b*dy + ((int64_t)width << 15)) >> 16);
                sy = (int)((c*dx + d*dy + ((int64_t)height << 15)) >> 16);
                if (sx >= width || sy >= height || sx < 0 || sy < 0) continue;
            } else {
                if (flip_x) sx = width - sx - 1;
                if (flip_y) sy = height - sy - 1;
            }
            if (kind == 3) {
                uint32_t address = base;
                if (SB_BFE(control,6,1)) address += tile_base*(SB_BFE(control,22,1) ? 256 : 128) + (sx + sy*width)*2;
                else if (SB_BFE(control,5,1)) address += ((SB_BFE(tile_base,0,5)*8 + sx) + (SB_BFE(tile_base,5,5)*8 + sy)*256)*2;
                else address += ((SB_BFE(tile_base,0,4)*8 + sx) + (SB_BFE(tile_base,4,6)*8 + sy)*128)*2;
                color = nw_vram16(nds, address);
                if (!SB_BFE(color,15,1)) continue;
                if (nw_fine && !rotates && !flip_x && !flip_y) tag = nw_fine_source(nds, address);
            } else {
                uint32_t texel;
                if (ready && sx >= 0 && sx < width) texel = texels[sx];
                else {
                    const uint32_t at = tiles + (uint32_t)(((sx/8)*step + (sy/8)*stride)*32 + (sy%8)*(wide ? 8 : 4));
                    texel = wide ? nw_vram8(nds, at + sx%8) : nw_vram8(nds, at + sx%8/2) >> (sx & 1)*4 & 15;
                }
                if (!texel) continue;
                if (extends) color = nw_vram16(nds, extended + (palette*256 + texel)*2);
                else color = colors[wide ? texel : texel + palette*16];
            }
            if (kind == 2) { ppu->window[x] = window_control; continue; }
            color |= mark;
            if (color >> 17 > ppu->first_target_buffer[x] >> 17) ppu->first_target_buffer[x] = color;
            if (nw_fine) nw_fine_object(row->engine, x, color, tag);
        }
    }
}

static void nw_row_windows(nds_t *nds, nds_ppu_t *ppu, const nw_row_t *row) {
    const uint32_t control = row->control;
    if (!SB_BFE(control,13,3)) return;
    for (int w = 1; w >= 0; --w) {
        if (!SB_BFE(control,13+w,1)) continue;
        const uint16_t across = nds9_io_read16(nds, GBA_WIN0H + 2*w + row->io), down = nds9_io_read16(nds, GBA_WIN0V + 2*w + row->io);
        const int left = SB_BFE(across,8,8), top = SB_BFE(down,8,8);
        int right = SB_BFE(across,0,8), bottom = SB_BFE(down,0,8);
        if (left > right) right = NDS_LCD_W;
        if (top > bottom) bottom = NDS_LCD_H + 1;
        if (row->y < top || row->y >= bottom) continue;
        memset(ppu->window + left, SB_BFE(nds9_io_read16(nds, GBA_WININ + row->io),w*8,6), right - left);
    }
    const uint32_t backdrop = *(const uint16_t *)(nds->mem.palette + GBA_BG_PALETTE + row->engine*1024) | 5u << 17;
    for (int x = 0; x < NDS_LCD_W; ++x) if (!SB_BFE(ppu->window[x],4,1)) {
        ppu->first_target_buffer[x] = backdrop;
        if (nw_fine) nw_fine->layers[row->engine][x][0] = (nw_layer_t){backdrop, 0};
    }
}

static void nw_row_text(nds_t *nds, const nw_row_t *row, int bg, uint32_t bgcnt, uint32_t mark, uint32_t *out) {
    const int size = SB_BFE(bgcnt,14,2), width = size & 1 ? 512 : 256, height = size & 2 ? 512 : 256;
    const bool wide = SB_BFE(bgcnt,7,1), extends = wide && SB_BFE(row->control,30,1);
    const uint32_t scroll = SB_BFE(nds9_io_read16(nds, GBA_BG0HOFS + bg*4 + row->io),0,9);
    const int y = (SB_BFE(nds9_io_read16(nds, GBA_BG0VOFS + bg*4 + row->io),0,9) + row->y) & (height - 1);
    const uint32_t base = row->engine ? 0x06200000 : 0x06000000;
    uint32_t map = base + SB_BFE(bgcnt,8,5)*2048, tiles = base + SB_BFE(bgcnt,2,4)*16384;
    if (!row->engine) { tiles += SB_BFE(row->control,24,3)*65536; map += SB_BFE(row->control,27,3)*65536; }
    map += (y/8%32)*64 + (y >= 256 ? 2048*(size == 3 ? 2 : 1) : 0);
    const uint16_t *colors = (const uint16_t *)(nds->mem.palette + (row->engine ? 0x400 : 0));
    const uint32_t extended = (row->engine ? NDS_VRAM_BGB_SLOT0 : NDS_VRAM_BGA_SLOT0) + 0x2000*(bg < 2 ? bg + SB_BFE(bgcnt,13,1)*2 : bg);
    for (int x = -(int)(scroll & 7); x < NDS_LCD_W; x += 8) {
        const int column = (int)((scroll + x) & (width - 1))/8;
        const uint16_t tile = nw_vram16(nds, map + (column & 31)*2 + (column >= 32 ? 2048 : 0));
        const int line = SB_BFE(tile,11,1) ? 7 - y%8 : y%8, flip = SB_BFE(tile,10,1) ? 7 : 0, palette = SB_BFE(tile,12,4);
        uint8_t texels[8];
        nw_tile_row(nds, tiles + SB_BFE(tile,0,10)*(wide ? 64 : 32) + line*(wide ? 8 : 4), wide, texels);
        uint64_t any;
        memcpy(&any, texels, 8);
        if (!any) continue;
        const int from = x < 0 ? -x : 0, to = x + 8 > NDS_LCD_W ? NDS_LCD_W - x : 8;
        if (extends) {
            for (int i = from; i < to; i++) { const uint32_t t = texels[i ^ flip]; if (t) out[x+i] = nw_vram16(nds, extended + (palette*256 + t)*2) | mark; }
        } else {
            const uint16_t *bank = wide ? colors : colors + palette*16;
            for (int i = from; i < to; i++) { const uint32_t t = texels[i ^ flip]; if (t) out[x+i] = bank[t] | mark; }
        }
    }
}

static void nw_row_layer(nds_t *nds, nds_ppu_t *ppu, const nw_row_t *row, int bg, int type, uint32_t bgcnt, uint32_t mark, uint32_t *out, uint32_t *tags) {
    static const uint16_t sizes[4][4][2] = {
        {{256,256},{512,256},{256,512},{512,512}},
        {{128,128},{256,256},{512,512},{1024,1024}},
        {{128,128},{256,256},{512,256},{512,512}},
        {{512,1024},{1024,512},{0,0},{0,0}},
    };
    const bool rotates = type != NW_BG_TEXT, mosaic = SB_BFE(bgcnt,6,1), free_form = type == NW_BG_BITMAP || type == NW_BG_LARGE;
    const bool bitmap = free_form && SB_BFE(bgcnt,7,1), mapped = free_form && !SB_BFE(bgcnt,7,1), wraps = SB_BFE(bgcnt,13,1);
    const bool wide = rotates || SB_BFE(bgcnt,7,1), direct = SB_BFE(bgcnt,2,1);
    const int size = SB_BFE(bgcnt,14,2);
    const uint16_t *extent = sizes[type == NW_BG_BITMAP && !bitmap ? NW_BG_AFFINE : type][size];
    const int width = extent[0], height = extent[1];
    if (!width) return;
    const uint32_t base = row->engine ? 0x06200000 : 0x06000000;
    const uint16_t *colors = (const uint16_t *)(nds->mem.palette + (row->engine ? 0x400 : 0));
    const uint32_t extended = (row->engine ? NDS_VRAM_BGB_SLOT0 : NDS_VRAM_BGA_SLOT0) + 0x2000*(bg < 2 ? bg + SB_BFE(bgcnt,13,1)*2 : bg);
    const bool extends = SB_BFE(row->control,30,1) && wide && (!rotates || mapped);
    uint32_t map = base + SB_BFE(bgcnt,8,5)*(bitmap ? 16384 : 2048), tiles = base + SB_BFE(bgcnt,2,4)*16384;
    if (!row->engine && !bitmap) { tiles += SB_BFE(row->control,24,3)*65536; map += SB_BFE(row->control,27,3)*65536; }
    const uint16_t mosaics = nds9_io_read16(nds, GBA_MOSAIC + row->io);
    const int mosaic_x = SB_BFE(mosaics,0,4) + 1, mosaic_y = SB_BFE(mosaics,4,4) + 1;
    int64_t from_x = 0, from_y = 0;
    int32_t a = 0, c = 0, scroll_x = 0, scroll_y = 0;
    bool even = false;
    if (rotates) {
        const uint32_t matrix = (bg - 2)*0x10 + row->io;
        from_x = ppu->aff[bg-2].internal_bgx;
        from_y = ppu->aff[bg-2].internal_bgy;
        a = (int16_t)nds9_io_read16(nds, GBA_BG2PA + matrix);
        c = (int16_t)nds9_io_read16(nds, GBA_BG2PC + matrix);
        even = a == 256 && nds9_io_read16(nds, GBA_BG2PD + matrix) == 256;
    } else {
        scroll_x = SB_BFE(nds9_io_read16(nds, GBA_BG0HOFS + bg*4 + row->io),0,9);
        scroll_y = SB_BFE(nds9_io_read16(nds, GBA_BG0VOFS + bg*4 + row->io),0,9);
    }
    for (int x = 0; x < NDS_LCD_W; ++x) {
        if (!SB_BFE(ppu->window[x],bg,1)) continue;
        const int across = mosaic ? (x/mosaic_x)*mosaic_x : x;
        int bg_x, bg_y;
        if (rotates) {
            bg_x = (int)((from_x + (int64_t)a*across) >> 8);
            bg_y = (int)((from_y + (int64_t)c*across) >> 8);
            if (wraps) { bg_x &= width - 1; bg_y &= height - 1; }
            else if (bg_x < 0 || bg_x >= width || bg_y < 0 || bg_y >= height) continue;
        } else {
            bg_x = (scroll_x + across) & (width - 1);
            bg_y = (scroll_y + (mosaic ? (row->y/mosaic_y)*mosaic_y : row->y)) & (height - 1);
        }
        if (bitmap) {
            const uint32_t at = (uint32_t)(bg_x + bg_y*width);
            if (direct) {
                const uint32_t color = nw_vram16(nds, map + at*2);
                if (!SB_BFE(color,15,1)) continue;
                if (nw_fine && even) tags[x] = nw_fine_source(nds, map + at*2);
                out[x] = color | mark;
            } else {
                const uint8_t texel = nw_vram8(nds, map + at);
                if (texel) out[x] = colors[texel] | mark;
            }
            continue;
        }
        const int tile_x = bg_x/8, tile_y = bg_y/8;
        int px = bg_x%8, py = bg_y%8;
        uint16_t tile;
        if (rotates && !mapped) tile = nw_vram8(nds, map + tile_y*(width/8) + tile_x);
        else {
            const uint32_t at = mapped ? tile_y*(width/8) + tile_x : (tile_y%32)*32 + tile_x%32 + (tile_x >= 32 ? 1024 : 0) + (tile_y >= 32 ? 1024*(size == 3 ? 2 : 1) : 0);
            tile = nw_vram16(nds, map + at*2);
            if (SB_BFE(tile,10,1)) px = 7 - px;
            if (SB_BFE(tile,11,1)) py = 7 - py;
        }
        const uint32_t number = SB_BFE(tile,0,10), palette = SB_BFE(tile,12,4);
        if (wide) {
            const uint32_t texel = nw_vram8(nds, tiles + number*64 + px + py*8);
            if (texel) out[x] = (extends ? nw_vram16(nds, extended + (palette*256 + texel)*2) : colors[texel]) | mark;
        } else {
            const uint32_t texel = nw_vram8(nds, tiles + number*32 + px/2 + py*4) >> (px & 1)*4 & 15;
            if (texel) out[x] = colors[palette*16 + texel] | mark;
        }
    }
}

static void nw_row_layers(nds_t *nds, nds_ppu_t *ppu, const nw_row_t *row) {
    static const uint8_t types[8][4] = {
        {NW_BG_TEXT,NW_BG_TEXT,NW_BG_TEXT,NW_BG_TEXT},
        {NW_BG_TEXT,NW_BG_TEXT,NW_BG_TEXT,NW_BG_AFFINE},
        {NW_BG_TEXT,NW_BG_TEXT,NW_BG_AFFINE,NW_BG_AFFINE},
        {NW_BG_TEXT,NW_BG_TEXT,NW_BG_TEXT,NW_BG_BITMAP},
        {NW_BG_TEXT,NW_BG_TEXT,NW_BG_AFFINE,NW_BG_BITMAP},
        {NW_BG_TEXT,NW_BG_TEXT,NW_BG_BITMAP,NW_BG_BITMAP},
        {NW_BG_TEXT,NW_BG_NONE,NW_BG_LARGE,NW_BG_NONE},
        {NW_BG_NONE,NW_BG_NONE,NW_BG_NONE,NW_BG_NONE},
    };
    uint32_t *restrict first = ppu->first_target_buffer, *restrict second = ppu->second_target_buffer;
    const uint8_t *restrict window = ppu->window;
    for (int bg = 3; bg >= 0; --bg) {
        const int type = types[SB_BFE(row->control,0,3)][bg];
        if (type == NW_BG_NONE || !SB_BFE(row->control,8+bg,1) || !SB_BFE(ppu->dispcnt_pipeline[0],8+bg,1)) continue;
        const uint32_t bgcnt = nds9_io_read16(nds, GBA_BG0CNT + bg*2 + row->io), priority = SB_BFE(bgcnt,0,2);
        const uint32_t mark = (uint32_t)bg << 17 | (5 - priority) << 28 | (uint32_t)(4 - bg) << 25;
        uint32_t out[NDS_LCD_W] = {0}, tags[NDS_LCD_W];
        const bool model = row->models && bg == 0;
        if (nw_fine) memset(tags, 0, sizeof tags);
        if (model) {
            const uint32_t *restrict from = (const uint32_t *)nds->framebuffer_3d_disp + row->y*NDS_LCD_W;
            for (int x = 0; x < NDS_LCD_W; ++x) {
                const uint32_t c = from[x], color = (c >> 3 & 31) | (c >> 6 & 31 << 5) | (c >> 9 & 31 << 10) | 1u << 16 | mark;
                out[x] = c >> 27 ? color : 0;
            }
        } else if (type == NW_BG_TEXT && !SB_BFE(bgcnt,6,1)) nw_row_text(nds, row, bg, bgcnt, mark, out);
        else nw_row_layer(nds, ppu, row, bg, type, bgcnt, mark, out, tags);
        if (SB_BFE(row->control,13,3)) for (int x = 0; x < NDS_LCD_W; ++x) out[x] &= window[x] >> bg & 1 ? ~0u : 0u;
        if (nw_fine) for (int x = 0; x < NDS_LCD_W; ++x) {
            if (model) { if (SB_BFE(window[x],0,1)) nw_fine_model(x, row->y, (int)priority); }
            else if (out[x]) nw_fine_layer(row->engine, x, out[x], tags[x]);
        }
        for (int x = 0; x < NDS_LCD_W; ++x) {
            const uint32_t c = out[x], f = first[x], under = c < f ? c : f;
            first[x] = c < f ? f : c;
            second[x] = second[x] < under ? under : second[x];
        }
    }
}

static void nw_row_capture(nds_t *nds, int x, int y, uint32_t control, uint32_t color) {
    const int size = SB_BFE(control,20,2), width = size ? 256 : 128, height = size ? size*64 : 128;
    if (x >= width || y >= height) return;
    if (SB_BFE(control,24,1)) {
        const uint8_t *from = nds->framebuffer_3d_disp + (x + y*NDS_LCD_W)*4;
        color = from[0] >> 3 | from[1] >> 3 << 5 | from[2] >> 3 << 10;
    }
    if (SB_BFE(control,29,2) >= 2) {
        const uint32_t other = nds_ppu_read16(nds, 0x06800000 + SB_BFE(control,26,2)*0x8000 + (y*width + x)*2);
        int eva = SB_BFE(control,0,5), evb = SB_BFE(control,8,5);
        if (eva > 16) eva = 16;
        if (evb > 16) evb = 16;
        uint32_t mixed = 0;
        for (int shift = 0; shift < 15; shift += 5) {
            const int value = (SB_BFE(color,shift,5)*eva + SB_BFE(other,shift,5)*evb)/16;
            mixed |= (uint32_t)(value > 31 ? 31 : value) << shift;
        }
        color = mixed;
    }
    const uint32_t address = 0x06800000 + SB_BFE(control,16,2)*128*1024 + SB_BFE(control,18,2)*0x8000 + (y*width + x)*2;
    color |= 0x8000;
    nds_apply_vram_mem_op(nds, address, color, NDS_MEM_PPU|NDS_MEM_2B|NDS_MEM_WRITE);
    if (nw_fine) nw_fine_capture(nds, x, y, control, address, (uint16_t)color, width);
}

static void nw_row_compose(nds_t *nds, nds_ppu_t *ppu, const nw_row_t *row, uint32_t capture) {
    const int engine = row->engine, y = row->y, display = SB_BFE(row->control,16,2);
    const bool models = row->models, captures = !engine && SB_BFE(capture,31,1);
    const uint32_t control = nds9_io_read16(nds, GBA_BLDCNT + row->io), weights = nds9_io_read16(nds, GBA_BLDALPHA + row->io);
    const uint32_t brightness = nds9_io_read16(nds, row->io + NDS_A_MASTER_BRIGHT);
    const int mode = SB_BFE(control,6,2), step = SB_BFE(nds9_io_read16(nds, GBA_BLDY + row->io),0,5), evy = step > 16 ? 16 : step;
    const int light = SB_BFE(brightness,14,2), amount = SB_BFE(brightness,0,5), factor = amount > 16 ? 16 : amount;
    int eva = SB_BFE(weights,0,5), evb = SB_BFE(weights,8,5);
    if (eva > 16) eva = 16;
    if (evb > 16) evb = 16;
    uint8_t shade[32], level[32];
    for (int v = 0; v < 32; v++) {
        shade[v] = (uint8_t)(mode == 2 ? (v*16 + (31 - v)*evy)/16 : mode == 3 ? (v*16 - v*evy)/16 : v);
        int shown = v;
        if (light == 1) { shown += (63 - v)*factor/16; if (shown > 31) shown = 31; }
        else if (light == 2) shown -= v*factor/16;
        level[v] = (uint8_t)(shown*7);
    }
    const bool bottom = (engine == 0) ^ nds->display_flip;
    uint8_t *to = (bottom ? nds->framebuffer_bottom : nds->framebuffer_top) + y*NDS_LCD_W*4;
    const uint8_t *alpha = nds->framebuffer_3d_disp + y*NDS_LCD_W*4;
    const uint16_t *direct = (const uint16_t *)nds->mem.vram + y*NDS_LCD_W + SB_BFE(row->control,18,2)*64*1024;
    const uint32_t backdrop = *(const uint16_t *)(nds->mem.palette + GBA_BG_PALETTE + engine*1024) | 5u << 17;
    for (int x = 0; x < NDS_LCD_W; ++x, to += 4) {
        const uint32_t top = ppu->first_target_buffer[x], under = ppu->second_target_buffer[x], type = SB_BFE(top,17,3);
        const bool mixes = SB_BFE(control,8+SB_BFE(under,17,3),1);
        uint32_t color = top & 0x7fff;
        const bool forced = SB_BFE(top,16,1) && mixes;
        if (forced || (mode && SB_BFE(ppu->window[x],5,1) && SB_BFE(control,type,1))) {
            if (forced || mode == 1) {
                if (mixes) {
                    int wa = eva, wb = evb;
                    if (models && type == 0) { wa = (alpha[x*4+3]/8 + 1)/2; wb = 16 - wa; }
                    uint32_t mixed = 0;
                    for (int shift = 0; shift < 15; shift += 5) {
                        const int value = (SB_BFE(top,shift,5)*wa + SB_BFE(under,shift,5)*wb)/16;
                        mixed |= (uint32_t)(value > 31 ? 31 : value) << shift;
                    }
                    color = mixed;
                }
            } else color = shade[color & 31] | (uint32_t)shade[color >> 5 & 31] << 5 | (uint32_t)shade[color >> 10] << 10;
        }
        const uint32_t shown = display == 2 && !engine ? direct[x] : display ? color : 0x7fff;
        if (nw_fine) nw_fine_compose(nds, engine, x, y, ppu->window[x], row->io, display, row->control, models);
        if (captures) nw_row_capture(nds, x, y, capture, color);
        to[0] = level[shown & 31];
        to[1] = level[shown >> 5 & 31];
        to[2] = level[shown >> 10 & 31];
        if (nw_fine) nw_fine_store(nds, engine, bottom, x, y, brightness, backdrop);
    }
    for (int x = 0; x < NDS_LCD_W; ++x) ppu->first_target_buffer[x] = ppu->second_target_buffer[x] = backdrop;
}

static __attribute__((noinline)) void nw_draw_row(nds_t *nds, int engine, int y, uint32_t control, uint32_t capture) {
    nds_ppu_t *ppu = nds->ppu + engine;
    const nw_row_t row = {.engine = engine, .y = y, .io = engine ? 0x1000 : 0, .control = control, .models = !engine && SB_BFE(control,3,1)};
    const uint16_t outside = nds9_io_read16(nds, GBA_WINOUT + row.io);
    const uint8_t window = SB_BFE(control,13,3) ? SB_BFE(outside,0,8) : 0x3f;
    memset(ppu->window, window, NDS_LCD_W);
    if (SB_BFE(control,12,1)) nw_row_objects(nds, ppu, &row, SB_BFE(control,15,1) ? SB_BFE(outside,8,6) : window);
    nw_row_windows(nds, ppu, &row);
    nw_row_layers(nds, ppu, &row);
    nw_row_compose(nds, ppu, &row, capture);
}
