#include "../../sysmodule/include/hz26_protocol.h"
#include "../../sysmodule/src/mcu_led.h"
#include "font8x8.h"

#include <3ds/types.h>
#include <3ds/result.h>
#include <3ds/svc.h>
#include <3ds/srv.h>
#include <3ds/gfx.h>
#include <3ds/services/apt.h>
#include <3ds/services/gspgpu.h>
#include <3ds/services/hid.h>
#include <3ds/services/ns.h>
#include <string.h>

// 3DS Framebuffer BGR8 column-major helper (height is always 240; width is 400 top / 320 bottom).
static inline void fb_pixel(u8 *fb, int sw, int lx, int ly, u8 r, u8 g, u8 b) {
    if (lx < 0 || lx >= sw || ly < 0 || ly >= 240) return;
    u8 *p = fb + (lx * 240 + (239 - ly)) * 3;
    p[0] = b;
    p[1] = g;
    p[2] = r;
}

static void fb_backdrop(u8 *fb, int sw, int himem) {
    // Deep midnight navy gradient with subtle oscilloscope grid + outer brand frame
    u8 r0 = himem ? 16 : 5;
    u8 g0 = himem ? 12 : 11;
    u8 b0 = himem ? 24 : 44;
    u8 r1 = himem ? 30 : 11;
    u8 g1 = himem ? 20 : 24;
    u8 b1 = himem ? 34 : 78;

    u8 fr = himem ? 245 : 38;
    u8 fg = himem ? 172 : 112;
    u8 fb_c = himem ? 44 : 255;

    for (int lx = 0; lx < sw; lx++) {
        u8 *col = fb + lx * 240 * 3;
        int vgrid = ((lx % 24) == 0);
        int is_xborder = (lx == 2 || lx == sw - 3);
        for (int ly = 0; ly < 240; ly++) {
            u8 r = (u8)(r0 + (((int)(r1 - r0) * ly) >> 8));
            u8 g = (u8)(g0 + (((int)(g1 - g0) * ly) >> 8));
            u8 b = (u8)(b0 + (((int)(b1 - b0) * ly) >> 8));

            // Subtle grid overlay inside frame
            if (lx > 4 && lx < sw - 5 && ly > 4 && ly < 235) {
                if (vgrid || (ly % 24) == 0) {
                    r = (u8)(r + (himem ? 10 : 6));
                    g = (u8)(g + (himem ? 7 : 10));
                    b = (u8)(b + (himem ? 4 : 18));
                }
            }

            // Crisp 1px outer cobalt/amber frame inset by 2px
            if ((is_xborder && ly >= 2 && ly <= 237) ||
                ((ly == 2 || ly == 237) && lx >= 2 && lx <= sw - 3)) {
                r = fr; g = fg; b = fb_c;
            }

            int p = (239 - ly) * 3;
            col[p + 0] = b;
            col[p + 1] = g;
            col[p + 2] = r;
        }
    }
}

static void fb_rect(u8 *fb, int sw, int x, int y, int w, int h, u8 r, u8 g, u8 b) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > sw) ? sw : (x + w);
    int y1 = (y + h > 240) ? 240 : (y + h);
    for (int lx = x0; lx < x1; lx++) {
        u8 *col = fb + lx * 240 * 3;
        for (int ly = y0; ly < y1; ly++) {
            int p = (239 - ly) * 3;
            col[p + 0] = b;
            col[p + 1] = g;
            col[p + 2] = r;
        }
    }
}

static void fb_card(u8 *fb, int sw, int x, int y, int w, int h,
                    u8 bg_r, u8 bg_g, u8 bg_b,
                    u8 ac_r, u8 ac_g, u8 ac_b) {
    // Soft 2px drop shadow (clipped corners)
    fb_rect(fb, sw, x + 2, y + 3, w, h - 1, 3, 6, 18);
    // Main card body with 1px beveled top/bottom rows
    fb_rect(fb, sw, x + 1, y, w - 2, 1, (u8)(bg_r + 28), (u8)(bg_g + 32), (u8)(bg_b + 42));
    fb_rect(fb, sw, x, y + 1, w, h - 2, bg_r, bg_g, bg_b);
    fb_rect(fb, sw, x + 1, y + h - 1, w - 2, 1, (u8)(bg_r / 2), (u8)(bg_g / 2), (u8)(bg_b / 2));
    // Crisp top inner sheen + right rim
    fb_rect(fb, sw, x + 4, y + 1, w - 5, 1, (u8)(bg_r + 12), (u8)(bg_g + 16), (u8)(bg_b + 24));
    fb_rect(fb, sw, x + w - 1, y + 1, 1, h - 2, (u8)(bg_r + 18), (u8)(bg_g + 22), (u8)(bg_b + 30));
    // Left glowing accent strip + inner specular edge
    fb_rect(fb, sw, x, y + 1, 4, h - 2, ac_r, ac_g, ac_b);
    fb_rect(fb, sw, x + 4, y + 1, 1, h - 2, (u8)(ac_r / 2), (u8)(ac_g / 2), (u8)(ac_b / 2));
}

static void fb_char(u8 *fb, int sw, int x, int y, char ch, u8 r, u8 g, u8 b) {
    const uint8_t *glyph = &s_font8x8[((uint8_t)ch) * 8];
    for (int dx = 0; dx < 8; dx++) {
        int lx = x + dx;
        if (lx < 0 || lx >= sw) continue;
        u8 mask = (u8)(0x80u >> dx);
        u8 *col = fb + lx * 240 * 3;
        for (int dy = 0; dy < 8; dy++) {
            int ly = y + dy;
            if (ly < 0 || ly >= 240) continue;
            if (glyph[dy] & mask) {
                int p = (239 - ly) * 3;
                col[p + 0] = b;
                col[p + 1] = g;
                col[p + 2] = r;
            }
        }
    }
}

static void fb_text(u8 *fb, int sw, int x, int y, const char *s, u8 r, u8 g, u8 b) {
    while (*s) {
        fb_char(fb, sw, x, y, *s++, r, g, b);
        x += 8;
    }
}

static void fb_hex(u8 *fb, int sw, int x, int y, u32 val, u8 r, u8 g, u8 b) {
    char buf[11];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++) {
        u32 nib = (val >> ((7 - i) * 4)) & 0xFu;
        buf[2 + i] = (char)(nib < 10 ? ('0' + nib) : ('A' + nib - 10));
    }
    buf[10] = '\0';
    fb_text(fb, sw, x, y, buf, r, g, b);
}

// 32-step sine table scaled to [-8, +8] for crisp header oscilloscope wave
static const int8_t s_sine32[32] = {
    0, 2, 3, 5, 6, 7, 8, 8, 8, 8, 8, 7, 6, 5, 3, 2,
    0, -2, -3, -5, -6, -7, -8, -8, -8, -8, -8, -7, -6, -5, -3, -2
};

static void fb_wave(u8 *fb, int sw, int x0, int y_mid, int w, int phase, u8 r, u8 g, u8 b) {
    for (int i = 0; i < w; i++) {
        int dy = s_sine32[(i + phase) & 31];
        int lx = x0 + i;
        int ly = y_mid - dy;
        fb_pixel(fb, sw, lx, ly - 1, (u8)(r / 3), (u8)(g / 2), (u8)(b / 2));
        fb_pixel(fb, sw, lx, ly,     r, g, b);
        fb_pixel(fb, sw, lx, ly + 1, r, g, b);
        fb_pixel(fb, sw, lx, ly + 2, (u8)(r / 3), (u8)(g / 2), (u8)(b / 2));
    }
}

static void draw_header_wave_box(u8 *fb, int himem, int phase) {
    if (himem) {
        fb_rect(fb, 400, 296, 6, 92, 24, 96, 68, 28);
        fb_rect(fb, 400, 297, 7, 90, 22, 18, 12, 8);
        fb_rect(fb, 400, 298, 18, 88, 1, 64, 44, 18);
        fb_wave(fb, 400, 299, 18, 86, phase, 255, 212, 96);
    } else {
        fb_rect(fb, 400, 296, 6, 92, 24, 46, 102, 198);
        fb_rect(fb, 400, 297, 7, 90, 22, 7, 15, 36);
        fb_rect(fb, 400, 298, 18, 88, 1, 22, 54, 112);
        fb_wave(fb, 400, 299, 18, 86, phase, 122, 248, 168);
    }
}

static void animate_header_wave(int himem, int phase) {
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    if (!fb) return;
    draw_header_wave_box(fb, himem, phase);
}

static volatile int s_needs_redraw = 1;
static aptHookCookie s_apt_hook;

static void loader_apt_hook(APT_HookType hook, void *param) {
    (void)param;
    if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) {
        s_needs_redraw = 1;
    }
}

static void draw_brand_title(u8 *fb, int sw, int x, int y, int himem) {
    fb_text(fb, sw, x, y, "OLD ", 245, 250, 255);
    if (himem) {
        fb_text(fb, sw, x + 32, y, "\"NEW\"", 255, 212, 96);
    } else {
        fb_text(fb, sw, x + 32, y, "\"NEW\"", 122, 248, 168);
    }
    fb_text(fb, sw, x + 72, y, " HZMOD", 245, 250, 255);
}

static void render_bottom_backdrop(int himem) {
    u8 *fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    if (!fb) return;

    fb_backdrop(fb, 320, himem);

    // Framed 6-tile DS emblem in top-right of bottom screen
    u8 tr = himem ? 255 : 118;
    u8 tg = himem ? 204 : 246;
    u8 tb = himem ? 92  : 164;
    fb_rect(fb, 320, 224, 9, 82, 41, 38, 76, 148);
    fb_rect(fb, 320, 225, 10, 80, 39, 8, 16, 38);
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 3; col++) {
            int tx = 231 + col * 24;
            int ty = 14 + row * 17;
            fb_rect(fb, 320, tx, ty, 20, 14, tr, tg, tb);
            fb_rect(fb, 320, tx, ty, 20, 2, 220, 255, 240);
        }
    }

    // Top-left title & protocol subtitle
    draw_brand_title(fb, 320, 14, 12, himem);
    fb_text(fb, 320, 14, 25, himem ? "HIMEM 80 MB MODE" : "WIRELESS 3DS v2.7", tr, tg, tb);
    fb_text(fb, 320, 14, 38, "UDP 6465 | Stereo Audio", 148, 182, 228);

    // Accurate, wide-spaced Notification LED Key matching sysmodule MCU colors
    fb_card(fb, 320, 12, 55, 296, 60, 11, 20, 48, 48, 136, 255);
    fb_text(fb, 320, 22, 62, "NOTIFICATION LED STATUS", 172, 206, 248);
    fb_rect(fb, 320, 22, 73, 274, 1, 32, 60, 118);

    // Column divider
    fb_rect(fb, 320, 154, 78, 1, 30, 32, 60, 118);

    // Left column (x=22..140)
    fb_rect(fb, 320, 22, 79, 8, 8, 0, 175, 255);
    fb_text(fb, 320, 35, 79, "TEAL  Ready", 224, 238, 252);
    fb_rect(fb, 320, 22, 97, 8, 8, 255, 165, 36);
    fb_text(fb, 320, 35, 97, "AMBER Wi-Fi", 224, 238, 252);

    // Right column (x=166..296)
    fb_rect(fb, 320, 166, 79, 8, 8, 60, 245, 130);
    fb_text(fb, 320, 179, 79, "GREEN Live", 224, 238, 252);
    fb_rect(fb, 320, 166, 97, 8, 8, 255, 76, 76);
    fb_text(fb, 320, 179, 97, "RED   Error", 224, 238, 252);

    // Interactive Touch Action Buttons
    if (himem) {
        fb_card(fb, 320, 12, 126, 296, 44, 16, 36, 62, 64, 180, 255);
        fb_text(fb, 320, 24, 134, "TAP: START HZMOD NOW [SELECT]", 245, 250, 255);
        fb_text(fb, 320, 24, 150, "Or press HOME & launch HIMEM game", 150, 220, 255);

        fb_card(fb, 320, 12, 180, 296, 44, 42, 22, 28, 255, 118, 118);
        fb_text(fb, 320, 24, 188, "TAP: STANDARD 64 MB REBOOT [B]", 255, 210, 210);
        fb_text(fb, 320, 24, 204, "Returns to normal 64 MB games", 210, 185, 195);
    } else {
        // 2x2 Touch Grid matching A / X / Y / B
        fb_card(fb, 320, 12, 124, 144, 48, 13, 42, 38, 118, 246, 164);
        fb_text(fb, 320, 22, 134, "[A] START", 130, 255, 180);
        fb_text(fb, 320, 22, 150, "Standard 64 MB", 220, 238, 245);

        fb_card(fb, 320, 164, 124, 144, 48, 46, 34, 18, 255, 190, 64);
        fb_text(fb, 320, 174, 134, "[X] HIMEM", 255, 212, 102);
        fb_text(fb, 320, 174, 150, "80 MB Reboot", 238, 228, 206);

        fb_card(fb, 320, 12, 180, 144, 46, 32, 22, 54, 210, 145, 255);
        fb_text(fb, 320, 22, 190, "[Y] STOP", 230, 178, 255);
        fb_text(fb, 320, 22, 206, "Stop Streamer", 205, 198, 226);

        fb_card(fb, 320, 164, 180, 144, 46, 20, 28, 48, 130, 172, 235);
        fb_text(fb, 320, 174, 190, "[B] EXIT", 215, 228, 245);
        fb_text(fb, 320, 174, 206, "HOME Menu", 175, 192, 215);
    }
}

static void render_himem_screen(void) {
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    if (!fb) return;

    fb_backdrop(fb, 400, 1);
    fb_rect(fb, 400, 3, 3, 394, 30, 38, 26, 12);
    fb_rect(fb, 400, 3, 33, 394, 2, 248, 178, 48);
    draw_brand_title(fb, 400, 14, 14, 1);
    fb_text(fb, 400, 146, 14, "HIMEM", 140, 210, 255);
    draw_header_wave_box(fb, 1, 0);

    fb_text(fb, 400, 14, 41, "MODE:", 196, 186, 172);
    fb_text(fb, 400, 58, 41, "Extended 80 MB", 255, 212, 96);
    fb_text(fb, 400, 294, 41, "LED: BLUE", 140, 210, 255);

    fb_card(fb, 400, 12, 56, 376, 62, 22, 26, 48, 118, 246, 164);
    fb_text(fb, 400, 22, 64,  "Extended-Memory Games Only:", 122, 248, 168);
    fb_text(fb, 400, 26, 78,  "* Pokemon Sun / Moon / US / UM", 232, 240, 250);
    fb_text(fb, 400, 26, 91,  "* Super Smash Bros. for 3DS", 232, 240, 250);
    fb_text(fb, 400, 26, 104, "* Monster Hunter 4U / XX / Gen", 232, 240, 250);

    fb_text(fb, 400, 14, 127, "TIP (Pokemon): Local wireless pauses Wi-Fi.", 255, 210, 90);
    fb_text(fb, 400, 14, 141, "Use Festival Plaza -> Wi-Fi -> Internet.", 196, 214, 238);

    fb_card(fb, 400, 12, 162, 376, 62, 16, 24, 52, 248, 178, 48);
    fb_text(fb, 400, 22, 171, "[HOME]   Launch your 80 MB HIMEM game", 255, 255, 255);
    fb_text(fb, 400, 22, 187, "[SELECT] Start HzMod Streamer now", 150, 232, 255);
    fb_text(fb, 400, 22, 203, "[B]      Return to Standard 64 MB Mode", 255, 165, 165);

    render_bottom_backdrop(1);
}

static void render_standard_menu(u32 appmemtype, int has_err, Result err_rc) {
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    if (!fb) return;

    fb_backdrop(fb, 400, 0);
    fb_rect(fb, 400, 3, 3, 394, 30, 11, 31, 90);
    fb_rect(fb, 400, 3, 33, 394, 2, 118, 246, 164);
    draw_brand_title(fb, 400, 14, 14, 0);
    fb_text(fb, 400, 144, 14, "v2.7", 120, 198, 255);
    draw_header_wave_box(fb, 0, 0);

    fb_text(fb, 400, 14, 40, "MODE:", 156, 182, 220);
    fb_text(fb, 400, 58, 40, "Standard 64 MB", 122, 248, 168);
    if (appmemtype >= 2 && appmemtype <= 4) {
        fb_text(fb, 400, 178, 40, "(HI)", 255, 204, 92);
    }
    fb_text(fb, 400, 210, 40, "UDP 6465 | Wi-Fi Audio", 148, 194, 245);

    fb_card(fb, 400, 12, 55, 376, 46, 13, 36, 46, 118, 246, 164);
    fb_text(fb, 400, 22, 64, "[A] Standard Mode (64 MB)", 122, 248, 168);
    fb_text(fb, 400, 26, 80, "HOME Menu, MGS3D, Zelda, Mario, RPGs", 224, 236, 248);

    fb_card(fb, 400, 12, 108, 376, 54, 36, 28, 22, 255, 190, 64);
    fb_text(fb, 400, 22, 116, "[X] Extended HIMEM (80 MB Reboot)", 255, 212, 102);
    fb_text(fb, 400, 26, 131, "Pokemon SM/USUM, Smash Bros, MH4U/XX", 232, 236, 246);
    fb_text(fb, 400, 26, 145, "Use Standard 64MB for normal games", 255, 168, 136);

    fb_card(fb, 400, 12, 169, 376, 47, 20, 24, 48, 200, 140, 255);
    fb_text(fb, 400, 22, 176, "[Y] Stop HzMod Background Streamer", 230, 176, 255);
    fb_text(fb, 400, 22, 190, "[B] Return to HOME Menu", 210, 224, 244);
    fb_text(fb, 400, 26, 203, "(Or tap buttons on bottom screen)", 148, 174, 210);

    if (has_err) {
        fb_card(fb, 400, 12, 220, 376, 16, 80, 20, 24, 255, 90, 90);
        fb_text(fb, 400, 22, 224, "HIMEM err=", 255, 220, 220);
        fb_hex(fb, 400, 106, 224, (u32)err_rc, 255, 255, 255);
        fb_text(fb, 400, 196, 224, "Launch HIMEM CIA directly", 255, 220, 140);
    }

    render_bottom_backdrop(0);
}

static inline int touch_in(const touchPosition *t, int x, int y, int w, int h) {
    return (t->px >= x && t->px < (x + w) && t->py >= y && t->py < (y + h));
}

static void loader_stop_sysmodule(void) {
    srvSetBlockingPolicy(true);
    Result rc = nsInit();
    srvSetBlockingPolicy(false);
    if (R_SUCCEEDED(rc)) {
        NS_TerminateProcessTID(HZ26_SYSMODULE_TID, 2000000000ULL);
        nsExit();
    }
}

static Result loader_launch_sysmodule(void) {
    u32 pid = 0;
    srvSetBlockingPolicy(true);
    Result rc = nsInit();
    srvSetBlockingPolicy(false);
    if (R_FAILED(rc)) return rc;
    Result ret = NS_LaunchTitle(HZ26_SYSMODULE_TID, 0, &pid);
    nsExit();
    return ret;
}

int main(void) {
    srvInit();
    aptInit();
    bool hid_ok = R_SUCCEEDED(hidInit());
    hz_led_init();

    gfxInitDefault();
    gfxSetDoubleBuffering(GFX_TOP, false);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    aptHook(&s_apt_hook, loader_apt_hook, NULL);
    bool gfx_up = true;

    u32 appmemtype = *(volatile u32 *)0x1FF80030;
    int in_himem_mode = (appmemtype >= 2 && appmemtype <= 4);

#ifdef HZ26_HIMEM
    in_himem_mode = 1;
#endif

    int launch_sysmodule = 0;
    int chainloading = 0;
    int frame_tick = 0;

    if (in_himem_mode) {
        hz_led_solid(0x00, 0x60, 0xFF);
        srvPublishToSubscriber(0x204, 0);
        srvPublishToSubscriber(0x205, 0);

        s_needs_redraw = 1;

        while (aptMainLoop()) {
            if (s_needs_redraw) {
                s_needs_redraw = 0;
                render_himem_screen();
            } else {
                animate_header_wave(1, (frame_tick >> 1) & 31);
            }
            gfxFlushBuffers();
            gspWaitForVBlank();
            frame_tick++;

            u32 kdown = 0;
            touchPosition touch = {0, 0};
            if (hid_ok) {
                hidScanInput();
                kdown = hidKeysDown();
                if (kdown & KEY_TOUCH) hidTouchRead(&touch);
            }
            if ((kdown & KEY_SELECT) || ((kdown & KEY_TOUCH) && touch_in(&touch, 12, 126, 296, 44))) {
                launch_sysmodule = 1;
                break;
            }
            if ((kdown & KEY_B) || ((kdown & KEY_TOUCH) && touch_in(&touch, 12, 180, 296, 44))) {
                hz_led_off();
                aptSetChainloader(HZ26_LOADER_TID, 1);
                chainloading = 1;
                break;
            }
        }
        if (!chainloading && !aptMainLoop()) {
            launch_sysmodule = 1;
        }
    } else {
        int has_err = 0;
        Result err_rc = 0;
        s_needs_redraw = 1;

        while (aptMainLoop()) {
            if (s_needs_redraw) {
                s_needs_redraw = 0;
                render_standard_menu(appmemtype, has_err, err_rc);
            } else {
                animate_header_wave(0, (frame_tick >> 1) & 31);
            }
            gfxFlushBuffers();
            gspWaitForVBlank();
            frame_tick++;

            u32 kdown = 0;
            touchPosition touch = {0, 0};
            if (hid_ok) {
                hidScanInput();
                kdown = hidKeysDown();
                if (kdown & KEY_TOUCH) hidTouchRead(&touch);
            }

            if ((kdown & KEY_A) || ((kdown & KEY_TOUCH) && touch_in(&touch, 12, 124, 144, 48))) {
                loader_stop_sysmodule();
                launch_sysmodule = 1;
                break;
            }
            if ((kdown & KEY_X) || ((kdown & KEY_TOUCH) && touch_in(&touch, 164, 124, 144, 48))) {
                loader_stop_sysmodule();
                hz_led_solid(0xFF, 0x80, 0x00);
                aptSetChainloader(HZ26_LOADER_HIMEM_TID, 1);
                chainloading = 1;
                break;
            }
            if ((kdown & KEY_Y) || ((kdown & KEY_TOUCH) && touch_in(&touch, 12, 180, 144, 46))) {
                loader_stop_sysmodule();
                hz_led_off();
                break;
            }
            if ((kdown & KEY_B) || ((kdown & KEY_TOUCH) && touch_in(&touch, 164, 180, 144, 46))) {
                break;
            }
        }
    }

    aptUnhook(&s_apt_hook);

    if (gfx_up) {
        gfxExit();
        gfx_up = false;
    }

    if (launch_sysmodule) {
        Result ret = loader_launch_sysmodule();
        if (R_FAILED(ret)) {
            hz_led_solid(0xFF, 0x00, 0x00);
            svcSleepThread(1500000000LL);
            hz_led_off();
        }
    }

    hz_led_exit();
    if (hid_ok) hidExit();
    aptExit();
    srvExit();
    return 0;
}
