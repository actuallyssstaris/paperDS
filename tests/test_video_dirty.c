#include "test.h"
#include "config.h"
#include "video.h"

#define W 64
#define H 48

TEST_MAIN({
    static uint8_t a[W * H], b[W * H];
    memset(a, 0, sizeof a); memset(b, 0, sizeof b);

    /* identical buffers: empty rect, so presentation is skipped entirely */
    koboy_rect r = video_dirty_rect(a, b, W, H, W);
    CHECK_EQ_INT(r.w, 0);

    /* one pixel changed: rect snaps out to its whole 8x8 tile */
    b[10 * W + 11] = 255;
    r = video_dirty_rect(a, b, W, H, W);
    CHECK_EQ_INT(r.x, 8); CHECK_EQ_INT(r.y, 8);
    CHECK_EQ_INT(r.w, 8); CHECK_EQ_INT(r.h, 8);

    /* two distant changes: bounding box spans both tiles */
    memset(b, 0, sizeof b);
    b[0] = 255;
    b[(H - 1) * W + (W - 1)] = 255;
    r = video_dirty_rect(a, b, W, H, W);
    CHECK_EQ_INT(r.x, 0); CHECK_EQ_INT(r.y, 0);
    CHECK_EQ_INT(r.w, W); CHECK_EQ_INT(r.h, H);

    /* whole buffer changed */
    memset(b, 7, sizeof b);
    r = video_dirty_rect(a, b, W, H, W);
    CHECK_EQ_INT(r.w, W); CHECK_EQ_INT(r.h, H);

    /* a change confined to one row of tiles does not grow vertically */
    memset(b, 0, sizeof b);
    for (int x = 0; x < W; x++) b[20 * W + x] = 255;
    r = video_dirty_rect(a, b, W, H, W);
    CHECK_EQ_INT(r.y, 16); CHECK_EQ_INT(r.h, 8);
    CHECK_EQ_INT(r.w, W);

    /* video_invalidate forces the NEXT submit to report the whole game rect
       dirty. Required because a UI mode paints over the game rect, so the
       prev buffer no longer describes what is on the panel -- without this the
       first frame back diffs against a screen that is gone and silently leaves
       chrome-covered pixels stale. */
    {
        koboy_profile p; koboy_config c;
        config_defaults(&c);
        config_resolve_profile(&p, &c, 1264, 1680, KOBOY_GB_W, KOBOY_GB_H, KOBOY_GB_W, KOBOY_GB_H);
        koboy_video *v = video_create(&p, false, KOBOY_GRAY_DEFAULT);
        CHECK(v != NULL);

        static uint16_t frame[KOBOY_GB_W * KOBOY_GB_H];
        for (int i = 0; i < KOBOY_GB_W * KOBOY_GB_H; i++) frame[i] = 0x0000;

        koboy_rect r1 = video_submit(v, frame, KOBOY_GB_W, KOBOY_GB_H,
                                     KOBOY_GB_W * 2, KOBOY_PIXFMT_RGB565);
        CHECK_EQ_INT(r1.w, p.game_w);          /* first frame is fully dirty */

        /* The same frame again changes nothing. */
        koboy_rect r2 = video_submit(v, frame, KOBOY_GB_W, KOBOY_GB_H,
                                     KOBOY_GB_W * 2, KOBOY_PIXFMT_RGB565);
        CHECK_EQ_INT(r2.w, 0);

        /* After invalidation the identical frame is fully dirty again. */
        video_invalidate(v);
        koboy_rect r3 = video_submit(v, frame, KOBOY_GB_W, KOBOY_GB_H,
                                     KOBOY_GB_W * 2, KOBOY_PIXFMT_RGB565);
        CHECK_EQ_INT(r3.w, p.game_w);
        CHECK_EQ_INT(r3.h, p.game_h);
        CHECK_EQ_INT(r3.x, 0);
        CHECK_EQ_INT(r3.y, 0);

        video_destroy(v);
    }

    /* DS split: a change straddling the middle row comes back as rects that
       stay on their own side, so one screen's change never redraws the other.
       MUTANT: ignore split_y in video_submit_rects -- the band merges into
       one rect across the split and the crossing check fails. */
    {
        koboy_profile p; koboy_config c;
        config_defaults(&c);
        config_resolve_profile(&p, &c, 1264, 1680, KOBOY_GB_W, KOBOY_GB_H, KOBOY_GB_W, KOBOY_GB_H);
        koboy_video *v = video_create(&p, false, KOBOY_GRAY_DEFAULT);
        CHECK(v != NULL);
        static uint16_t frame[KOBOY_GB_W * KOBOY_GB_H];
        memset(frame, 0, sizeof frame);
        koboy_rect rs[KOBOY_MAX_RECTS];
        CHECK(video_submit_rects(v, frame, KOBOY_GB_W, KOBOY_GB_H, KOBOY_GB_W * 2,
                                 KOBOY_PIXFMT_RGB565, 40, rs, KOBOY_MAX_RECTS) > 0);
        koboy_rect fr;
        video_frame_rect(v, &fr);
        int split = fr.y + fr.h / 2;
        video_set_split(v, split);
        for (int y = KOBOY_GB_H / 2 - 3; y < KOBOY_GB_H / 2 + 3; y++)
            for (int x = 0; x < KOBOY_GB_W; x++) frame[y * KOBOY_GB_W + x] = 0xFFFF;
        int n = video_submit_rects(v, frame, KOBOY_GB_W, KOBOY_GB_H, KOBOY_GB_W * 2,
                                   KOBOY_PIXFMT_RGB565, 40, rs, KOBOY_MAX_RECTS);
        CHECK(n >= 2);
        int above = 0, below = 0;
        for (int i = 0; i < n; i++) {
            CHECK(rs[i].y + rs[i].h <= split || rs[i].y >= split);
            if (rs[i].y < split) above = 1; else below = 1;
        }
        CHECK(above && below);
        video_destroy(v);
    }
})
