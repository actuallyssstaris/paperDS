#ifndef PAPERDS_COLOUR_H
#define PAPERDS_COLOUR_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Colour on still DS screens.

   Kaleido's colour waveforms are slow updates, so colour cannot follow
   motion. A screen that stops changing -- a menu, the C-Gear, Mario Kart's
   map -- is repainted in colour; whatever the fast 1-bit path draws over it
   afterwards is remembered as DIRTY, and only that part is repainted once the
   screen is still again. A blinking cursor costs a cursor-sized colour update,
   not a whole screen. One colour_screen per DS screen. */
typedef struct {
    uint16_t *copy;          /* the screen's pixels as last seen */
    int       w, h;
    uint64_t  still_since;   /* when it last changed */
    bool      all;           /* the whole screen needs a colour paint */
    int       x0, y0, x1, y1;/* else this panel-space box does; empty if x1<=x0 */
} colour_screen;

/* Records a new frame of the screen. Returns true when it differs from the
   last one seen (a size change counts as a change, and marks it all-dirty).
   Allocation failure is reported as "changed", which keeps the screen in
   grey -- the safe side. */
bool colour_track(colour_screen *s, const uint16_t *src, size_t pitch_bytes,
                  int w, int h, uint64_t now_us);

/* Something on the panel drew grey over (x, y, w, h): union it in. */
void colour_mark(colour_screen *s, int x, int y, int w, int h);

/* Still for at least hold_us and something to repaint. */
bool colour_due(const colour_screen *s, uint64_t now_us, uint64_t hold_us);

/* The repainted part is colour again. */
void colour_clear(colour_screen *s);

/* After anything repaints the game rect in grey (menu, geometry change):
   all of it is dirty, and the hold restarts. */
void colour_forget(colour_screen *s, uint64_t now_us);
void colour_free(colour_screen *s);

/* Nearest-neighbour RGB565 -> 0x00RRGGBB at an arbitrary size, 16.16 fixed
   point like video_scale_gray_frac. Channels are widened by bit replication
   so 0x1F maps to 0xFF, not 0xF8. */
void colour_scale_rgb565(uint32_t *dst, int dst_stride, const uint16_t *src,
                         size_t src_pitch_bytes, int sw, int sh, int dw, int dh);
#endif
