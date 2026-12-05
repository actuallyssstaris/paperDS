/* The DS ini keys: parse, clamp, the ONLINE cycle, and the menu's
   write-back round trip. */
#include "test.h"
#include "../src/config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_file(const char *p, const char *s)
{
    FILE *f = fopen(p, "w");
    if (f) { fputs(s, f); fclose(f); }
}

TEST_MAIN({
    char path[64];
    snprintf(path, sizeof path, "/tmp/paperds_dsopt_%d.ini", (int)getpid());

    koboy_config c;
    config_defaults(&c);
    CHECK_EQ_INT(c.nds_color, 0);
    CHECK_EQ_INT(c.nds_online, 0);
    CHECK_EQ_INT(c.color_hold_ms, 400);
    CHECK_EQ_INT(c.color_clean, 0);
    CHECK(strcmp(c.wfc_dns, PAPERDS_DNS_ALTWFC) == 0);
    CHECK_EQ_INT(config_online_mode(&c), 0);

    write_file(path, "nds_color = 3\nnds_online = true\nwfc_dns = 9.9.9.9\n"
                     "color_hold_ms = 50\ncolor_waveform = clean\n");
    config_defaults(&c);
    CHECK(config_load(&c, path));
    CHECK_EQ_INT(c.nds_color, 3);
    CHECK_EQ_INT(c.nds_online, 1);
    CHECK_EQ_INT(c.color_clean, 1);
    CHECK(strcmp(c.wfc_dns, "9.9.9.9") == 0);
    CHECK_EQ_INT(config_online_mode(&c), 3);
    /* MUTANT: drop the clamp -- 50 ms would re-flash a blinking cursor */
    CHECK_EQ_INT(c.color_hold_ms, 200);

    /* out of range and malformed values keep what was there */
    write_file(path, "nds_color = 7\nwfc_dns = wiimmfi.de\n");
    config_defaults(&c);
    CHECK(config_load(&c, path));
    CHECK_EQ_INT(c.nds_color, 0);
    CHECK(strcmp(c.wfc_dns, PAPERDS_DNS_ALTWFC) == 0);
    write_file(path, "wfc_dns = 1.2.3.400\n");
    CHECK(config_load(&c, path));
    CHECK(strcmp(c.wfc_dns, PAPERDS_DNS_ALTWFC) == 0);

    /* the ONLINE row: OFF -> ALTWFC -> WIIMMFI -> OFF, and a custom server
       goes to OFF rather than being overwritten silently.
       MUTANT: drop `case 1` -- ALTWFC jumps straight to OFF */
    config_defaults(&c);
    config_online_next(&c); CHECK_EQ_INT(config_online_mode(&c), 1);
    config_online_next(&c); CHECK_EQ_INT(config_online_mode(&c), 2);
    config_online_next(&c); CHECK_EQ_INT(config_online_mode(&c), 0);
    c.nds_online = true;
    snprintf(c.wfc_dns, sizeof c.wfc_dns, "1.1.1.1");
    config_online_next(&c); CHECK_EQ_INT(config_online_mode(&c), 0);

    /* menu write-back: the saved values are what the next load sees */
    write_file(path, "present_divisor = 3\n");
    CHECK(config_save_nds_color(path, 2));
    CHECK(config_save_nds_online(path, true, PAPERDS_DNS_KAERU));
    CHECK(!config_save_nds_color(path, 4));
    config_defaults(&c);
    CHECK(config_load(&c, path));
    CHECK_EQ_INT(c.nds_color, 2);
    CHECK_EQ_INT(config_online_mode(&c), 2);
    CHECK_EQ_INT(c.present_divisor, 3);
    CHECK(config_save_nds_online(path, false, PAPERDS_DNS_ALTWFC));
    config_defaults(&c);
    CHECK(config_load(&c, path));
    CHECK_EQ_INT(config_online_mode(&c), 0);
    CHECK(strcmp(c.wfc_dns, PAPERDS_DNS_ALTWFC) == 0);

    unlink(path);
})
