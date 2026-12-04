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

// 3DS Top Screen BGR8 (400x240 column-major, pixel (lx, ly) at (lx * 240 + (239 - ly)) * 3)
static void fb_clear(u8 *fb, u8 r, u8 g, u8 b) {
    for (int lx = 0; lx < 400; lx++) {
        u8 *col = fb + lx * 240 * 3;
        for (int y = 0; y < 240; y++) {
            col[y * 3 + 0] = b;
            col[y * 3 + 1] = g;
            col[y * 3 + 2] = r;
        }
    }
}

static void fb_rect(u8 *fb, int x, int y, int w, int h, u8 r, u8 g, u8 b) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > 400) ? 400 : (x + w);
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

static void fb_char(u8 *fb, int x, int y, char ch, u8 r, u8 g, u8 b) {
    const uint8_t *glyph = &s_font8x8[((uint8_t)ch) * 8];
    for (int dx = 0; dx < 8; dx++) {
        int lx = x + dx;
        if (lx < 0 || lx >= 400) continue;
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

static void fb_text(u8 *fb, int x, int y, const char *s, u8 r, u8 g, u8 b) {
    while (*s) {
        fb_char(fb, x, y, *s++, r, g, b);
        x += 8;
    }
}

static void fb_hex(u8 *fb, int x, int y, u32 val, u8 r, u8 g, u8 b) {
    char buf[11];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++) {
        u32 nib = (val >> ((7 - i) * 4)) & 0xFu;
        buf[2 + i] = (char)(nib < 10 ? ('0' + nib) : ('A' + nib - 10));
    }
    buf[10] = '\0';
    fb_text(fb, x, y, buf, r, g, b);
}

static void flush_frame(void) {
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

static void render_himem_screen(void) {
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    if (!fb) return;

    fb_clear(fb, 14, 18, 26);
    fb_rect(fb, 0, 0, 400, 28, 12, 68, 128);
    fb_text(fb, 14, 10, "HzLoad 2026  -  EXTENDED HIMEM (80 MB) READY", 255, 255, 255);

    fb_text(fb, 14, 38, "Old 3DS FIRM is now in 80 MB Extended Memory mode.", 120, 230, 255);
    fb_text(fb, 14, 52, "Notification LED = BLUE", 140, 190, 255);

    fb_rect(fb, 12, 70, 376, 62, 22, 32, 46);
    fb_text(fb, 20, 78,  "Launch ONLY Extended-Memory games in this mode:", 100, 255, 160);
    fb_text(fb, 24, 92,  "* Pokemon Sun / Moon / Ultra Sun / Ultra Moon", 230, 238, 248);
    fb_text(fb, 24, 104, "* Super Smash Bros. for 3DS", 230, 238, 248);
    fb_text(fb, 24, 116, "* Monster Hunter 4 Ultimate / XX / Generations", 230, 238, 248);

    fb_text(fb, 14, 142, "TIP (Pokemon Sun): Local wireless pauses Wi-Fi.", 255, 210, 90);
    fb_text(fb, 14, 154, "Use Festival Plaza -> Wi-Fi icon -> Internet.", 210, 218, 228);

    fb_rect(fb, 12, 174, 376, 54, 24, 28, 38);
    fb_text(fb, 20, 182, "[HOME]   Press HOME & launch your HIMEM game!", 255, 255, 255);
    fb_text(fb, 20, 196, "[SELECT] Start HzMod2026 immediately", 160, 230, 255);
    fb_text(fb, 20, 210, "[B]      Reboot back to Standard 64 MB Mode", 255, 160, 160);
}

static void render_standard_menu(u32 appmemtype, int has_err, Result err_rc) {
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    if (!fb) return;

    fb_clear(fb, 14, 18, 26);
    fb_rect(fb, 0, 0, 400, 28, 12, 92, 116);
    fb_text(fb, 14, 10, "HzLoad 2026  -  Unified Stream Launcher", 255, 255, 255);

    fb_text(fb, 14, 38, "Active Memory Mode: Standard 64 MB  MEM=", 170, 190, 210);
    fb_char(fb, 342, 38, (char)('0' + (appmemtype & 7u)), 120, 240, 255);

    fb_rect(fb, 12, 56, 376, 44, 22, 42, 34);
    fb_text(fb, 20, 64, "[A] Standard Mode (64 MB)  - Normal Games", 110, 255, 165);
    fb_text(fb, 28, 78, "HOME Menu, MGS3D, Zelda, Mario, Kirby, RPGs", 215, 228, 238);

    fb_rect(fb, 12, 108, 376, 52, 44, 34, 20);
    fb_text(fb, 20, 116, "[X] Extended HIMEM Mode (80 MB) - Reboot", 255, 210, 95);
    fb_text(fb, 28, 130, "Pokemon Sun/Moon/USUM, Smash Bros, MH4U/XX", 225, 230, 238);
    fb_text(fb, 28, 142, "(Do NOT launch MGS3D or 64MB games in HIMEM!)", 255, 150, 130);

    fb_rect(fb, 12, 168, 376, 44, 26, 26, 38);
    fb_text(fb, 20, 176, "[Y] Stop HzMod 2026 Sysmodule", 230, 160, 255);
    fb_text(fb, 20, 192, "[B] Exit to HOME Menu", 190, 200, 215);

    if (has_err) {
        fb_rect(fb, 12, 216, 376, 20, 80, 20, 20);
        fb_text(fb, 18, 222, "HIMEM reboot failed rc=", 255, 220, 220);
        fb_hex(fb, 202, 222, (u32)err_rc, 255, 255, 255);
        fb_text(fb, 290, 222, "Use HI CIA", 255, 220, 140);
    }
}

int main(void) {
    srvInit();
    aptInit();
    bool hid_ok = R_SUCCEEDED(hidInit());
    nsInit();
    hz_led_init();

    gfxInitDefault();
    bool gfx_up = true;

    u32 appmemtype = *(volatile u32 *)0x1FF80030;
    int in_himem_mode = (appmemtype >= 2 && appmemtype <= 4);

#ifdef HZ26_HIMEM
    in_himem_mode = 1;
#endif

    int launch_sysmodule = 0;
    int chainloading = 0;

    if (in_himem_mode) {
        hz_led_solid(0x00, 0x60, 0xFF);
        srvPublishToSubscriber(0x204, 0);
        srvPublishToSubscriber(0x205, 0);

        // Render twice across double-buffered swapchain, then periodically keep UI crisp
        for (int p = 0; p < 2; p++) { render_himem_screen(); flush_frame(); }

        while (aptMainLoop()) {
            u32 kdown = 0;
            if (hid_ok) {
                hidScanInput();
                kdown = hidKeysDown();
            }
            if (kdown & KEY_SELECT) {
                launch_sysmodule = 1;
                break;
            }
            if (kdown & KEY_B) {
                hz_led_off();
                aptSetChainloader(HZ26_LOADER_TID, 1);
                chainloading = 1;
                break;
            }
            render_himem_screen();
            flush_frame();
        }
        if (!chainloading && !aptMainLoop()) {
            launch_sysmodule = 1;
        }
    } else {
        int has_err = 0;
        Result err_rc = 0;
        for (int p = 0; p < 2; p++) { render_standard_menu(appmemtype, has_err, err_rc); flush_frame(); }

        while (aptMainLoop()) {
            u32 kdown = 0;
            if (hid_ok) {
                hidScanInput();
                kdown = hidKeysDown();
            }

            if (kdown & KEY_A) {
                NS_TerminateProcessTID(HZ26_SYSMODULE_TID, 2000000000ULL);
                launch_sysmodule = 1;
                break;
            }
            if (kdown & KEY_X) {
                NS_TerminateProcessTID(HZ26_SYSMODULE_TID, 2000000000ULL);
                hz_led_solid(0xFF, 0x80, 0x00);
                aptSetChainloader(HZ26_LOADER_HIMEM_TID, 1);
                chainloading = 1;
                break;
            }
            if (kdown & KEY_Y) {
                NS_TerminateProcessTID(HZ26_SYSMODULE_TID, 2000000000ULL);
                hz_led_off();
                break;
            }
            if (kdown & KEY_B) {
                break;
            }
            render_standard_menu(appmemtype, has_err, err_rc);
            flush_frame();
        }
    }

    if (gfx_up) {
        gfxExit();
        gfx_up = false;
    }

    if (launch_sysmodule) {
        u32 pid = 0;
        Result ret = NS_LaunchTitle(HZ26_SYSMODULE_TID, 0, &pid);
        if (R_FAILED(ret)) {
            hz_led_solid(0xFF, 0x00, 0x00);
            svcSleepThread(1500000000LL);
            hz_led_off();
        }
    }

    hz_led_exit();
    nsExit();
    if (hid_ok) hidExit();
    aptExit();
    srvExit();
    return 0;
}
