#include "mcu_led.h"
#include <3ds/ipc.h>
#include <3ds/srv.h>
#include <3ds/svc.h>
#include <string.h>

static Handle s_mcu_handle = 0;

typedef struct __attribute__((packed)) {
    u8 delay;
    u8 smooth;
    u8 loop_delay;
    u8 pad;
    u8 r[32];
    u8 g[32];
    u8 b[32];
} McuLedPattern;

void hz_led_init(void) {
    if (!s_mcu_handle) {
        srvGetServiceHandle(&s_mcu_handle, "mcu::HWC");
    }
}

void hz_led_exit(void) {
    if (s_mcu_handle) {
        hz_led_off();
        svcCloseHandle(s_mcu_handle);
        s_mcu_handle = 0;
    }
}

static void mcu_apply(const McuLedPattern *pat) {
    if (!s_mcu_handle) return;
    u32 *ipc = getThreadCommandBuffer();
    ipc[0] = IPC_MakeHeader(0x2, 2, 2); // WriteRegister (0x00020082)
    ipc[1] = 0x2D;                      // RGB LED pattern register
    ipc[2] = sizeof(McuLedPattern);
    ipc[3] = (sizeof(McuLedPattern) << 4) | 0xA;
    ipc[4] = (u32)pat;
    svcSendSyncRequest(s_mcu_handle);
}

void hz_led_solid(uint8_t r, uint8_t g, uint8_t b) {
    McuLedPattern pat;
    memset(&pat, 0, sizeof(pat));
    pat.delay = 0x10;
    pat.smooth = 0x00;
    pat.loop_delay = 0x00;
    memset(pat.r, r, 32);
    memset(pat.g, g, 32);
    memset(pat.b, b, 32);
    mcu_apply(&pat);
}

void hz_led_off(void) {
    McuLedPattern pat;
    memset(&pat, 0, sizeof(pat));
    pat.loop_delay = 0xFF;
    mcu_apply(&pat);
}
