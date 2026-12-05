#include "colour.h"
#include <stdlib.h>
#include <string.h>

bool colour_track(colour_screen *s, const uint16_t *src, size_t pitch_bytes,
                  int w, int h, uint64_t now_us)
{
    if (!s || !src || w <= 0 || h <= 0) return true;
    size_t row = (size_t)w * sizeof(uint16_t);
    if (s->w != w || s->h != h || !s->copy) {
        free(s->copy);
        s->copy = malloc(row * (size_t)h);
        s->w = s->copy ? w : 0;
        s->h = s->copy ? h : 0;
        s->still_since = now_us;
        s->all = true;
        if (!s->copy) return true;
        for (int y = 0; y < h; y++)
            memcpy(s->copy + (size_t)y * w, (const uint8_t *)src + (size_t)y * pitch_bytes, row);
        return true;
    }
    bool changed = false;
    for (int y = 0; y < h; y++) {
        const void *sp = (const uint8_t *)src + (size_t)y * pitch_bytes;
        uint16_t *cp = s->copy + (size_t)y * w;
        /* compare first, copy only on a difference: a still screen -- the
           case this exists for -- costs one memcmp per row and no writes */
        if (memcmp(cp, sp, row) != 0) { memcpy(cp, sp, row); changed = true; }
    }
    if (changed) { s->still_since = now_us; }
    return changed;
}

void colour_mark(colour_screen *s, int x, int y, int w, int h)
{
    if (!s || w <= 0 || h <= 0) return;
    if (s->x1 <= s->x0) {
        s->x0 = x; s->y0 = y; s->x1 = x + w; s->y1 = y + h;
        return;
    }
    if (x < s->x0) s->x0 = x;
    if (y < s->y0) s->y0 = y;
    if (x + w > s->x1) s->x1 = x + w;
    if (y + h > s->y1) s->y1 = y + h;
}

bool colour_due(const colour_screen *s, uint64_t now_us, uint64_t hold_us)
{
    return s && s->copy && (s->all || s->x1 > s->x0) &&
           now_us - s->still_since >= hold_us;
}

void colour_clear(colour_screen *s)
{
    if (!s) return;
    s->all = false;
    s->x0 = s->y0 = s->x1 = s->y1 = 0;
}

void colour_forget(colour_screen *s, uint64_t now_us)
{
    if (!s) return;
    s->all = true;
    s->still_since = now_us;
}

void colour_free(colour_screen *s)
{
    if (!s) return;
    free(s->copy);
    memset(s, 0, sizeof *s);
}

void colour_scale_rgb565(uint32_t *dst, int dst_stride, const uint16_t *src,
                         size_t src_pitch_bytes, int sw, int sh, int dw, int dh)
{
    if (!dst || !src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    uint32_t sx = ((uint32_t)sw << 16) / (uint32_t)dw;
    uint32_t sy = ((uint32_t)sh << 16) / (uint32_t)dh;
    uint32_t fy = 0;
    const uint32_t *prev_row = NULL; int prev_src = -1;
    for (int y = 0; y < dh; y++, fy += sy) {
        int syi = (int)(fy >> 16);
        if (syi >= sh) syi = sh - 1;
        uint32_t *dp = dst + (size_t)y * dst_stride;
        if (syi == prev_src && prev_row) {          /* repeated row: copy it */
            memcpy(dp, prev_row, (size_t)dw * sizeof *dp);
            continue;
        }
        const uint16_t *sp = (const uint16_t *)((const uint8_t *)src + (size_t)syi * src_pitch_bytes);
        uint32_t fx = 0;
        for (int x = 0; x < dw; x++, fx += sx) {
            int sxi = (int)(fx >> 16);
            if (sxi >= sw) sxi = sw - 1;
            uint32_t p = sp[sxi];
            uint32_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
            r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
            dp[x] = (r << 16) | (g << 8) | b;
        }
        prev_row = dp; prev_src = syi;
    }
}
