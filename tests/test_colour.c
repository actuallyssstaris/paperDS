#include "test.h"
#include "../src/colour.h"
#include <stdlib.h>
#include <string.h>

TEST_MAIN({
    /* scale: channel widening by replication, so full intensity stays full
       MUTANT: drop the `| (r >> 2)` replication -- 0xF800 gives 0xF80000 */
    {
        uint16_t src[2] = { 0xF800, 0x07E0 };
        uint32_t dst[4];
        colour_scale_rgb565(dst, 4, src, sizeof src, 2, 1, 4, 1);
        CHECK_EQ_INT((int)dst[0], 0xFF0000);
        CHECK_EQ_INT((int)dst[1], 0xFF0000);
        CHECK_EQ_INT((int)dst[2], 0x00FF00);
        CHECK_EQ_INT((int)dst[3], 0x00FF00);
    }
    /* scale: a 2x vertical upscale repeats rows exactly */
    {
        uint16_t src[2] = { 0x001F, 0xFFFF };       /* 1 wide, 2 tall */
        uint32_t dst[4];
        colour_scale_rgb565(dst, 1, src, 2, 1, 2, 1, 4);
        CHECK_EQ_INT((int)dst[0], 0x0000FF);
        CHECK_EQ_INT((int)dst[1], 0x0000FF);
        CHECK_EQ_INT((int)dst[2], 0xFFFFFF);
        CHECK_EQ_INT((int)dst[3], 0xFFFFFF);
    }
    /* track + due: first sight is a change and all-dirty; nothing is due until
       the screen has been still for the hold.
       MUTANT: return false unconditionally from the compare loop -- the
       one-pixel case fails and a changed menu would keep stale colour. */
    {
        colour_screen s; memset(&s, 0, sizeof s);
        uint16_t px[4 * 3]; memset(px, 0, sizeof px);
        CHECK(colour_track(&s, px, 8, 4, 3, 100));
        CHECK(s.all);
        CHECK(!colour_track(&s, px, 8, 4, 3, 200));
        CHECK(!colour_due(&s, 300, 500));            /* still for 200 us */
        CHECK(colour_due(&s, 700, 500));             /* still for 600 us */
        colour_clear(&s);
        CHECK(!colour_due(&s, 900, 500));            /* painted, nothing dirty */

        /* partial: two grey rects union into one box, and only that is due
           MUTANT: make colour_mark overwrite instead of union -- x0 stays 30 */
        colour_mark(&s, 10, 20, 5, 5);
        colour_mark(&s, 30, 22, 4, 10);
        CHECK(!s.all);
        CHECK_EQ_INT(s.x0, 10); CHECK_EQ_INT(s.y0, 20);
        CHECK_EQ_INT(s.x1, 34); CHECK_EQ_INT(s.y1, 32);
        CHECK(colour_due(&s, 1000, 500));
        colour_clear(&s);
        CHECK_EQ_INT(s.x1, 0);
        CHECK(!colour_due(&s, 1100, 500));

        px[5] = 0x1234;
        CHECK(colour_track(&s, px, 8, 4, 3, 1200));
        CHECK_EQ_INT((int)s.still_since, 1200);
        /* a size change is a change, and dirties everything */
        CHECK(colour_track(&s, px, 8, 4, 2, 1300));
        CHECK(s.all);
        colour_clear(&s);
        colour_forget(&s, 2000);
        CHECK(s.all);
        CHECK(!colour_due(&s, 2100, 500));
        CHECK(colour_due(&s, 2600, 500));
        colour_free(&s);
        CHECK(s.copy == NULL);
    }
})
