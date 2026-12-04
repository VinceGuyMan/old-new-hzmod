@ Hand-tuned ARMv6K (ARM11 MPCore) pixel conversion & dirty-tile kernels for Old 3DS
@ Uses only ARMv6K instructions (LDRD/STRD, LDMIA/STMIA, EOR, PKHBT) — zero NEON required.

    .syntax unified
    .arch armv6k
    .arm
    .section .text.hz26_simd, "ax", %progbits

@ void hz26_rgba8_col_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t count)
@ r0 = src (4 bytes/px: A, B, G, R in 3DS GSP RGBA8), r1 = dst (u16 RGB565), r2 = count (multiple of 2)
    .global hz26_rgba8_col_to_rgb565_armv6
    .type   hz26_rgba8_col_to_rgb565_armv6, %function
hz26_rgba8_col_to_rgb565_armv6:
    push    {r4-r9, lr}
    lsrs    r2, r2, #1              @ process 2 pixels per loop iteration (8 bytes -> 4 bytes)
    beq     2f
1:
    ldmia   r0!, {r3, r4}           @ r3 = px0 (R:31..24, G:23..16, B:15..8, A:7..0), r4 = px1
    @ Pixel 0 -> r5 (low 16 bits)
    lsr     r5, r3, #11             @ B >> 3 in bits 4..0 (bits 12..8 had G)
    and     r5, r5, #0x1F           @ b5
    lsr     r6, r3, #18             @ g6 in bits 5..0
    and     r6, r6, #0x3F
    orr     r5, r5, r6, lsl #5
    lsr     r6, r3, #27             @ r5 in bits 4..0
    orr     r5, r5, r6, lsl #11

    @ Pixel 1 -> r7 (low 16 bits)
    lsr     r7, r4, #11
    and     r7, r7, #0x1F
    lsr     r8, r4, #18
    and     r8, r8, #0x3F
    orr     r7, r7, r8, lsl #5
    lsr     r8, r4, #27
    orr     r7, r7, r8, lsl #11

    pkhbt   r5, r5, r7, lsl #16     @ pack 2 x RGB565 into 1 32-bit store
    str     r5, [r1], #4
    subs    r2, r2, #1
    bne     1b
2:
    pop     {r4-r9, pc}
    .size   hz26_rgba8_col_to_rgb565_armv6, .-hz26_rgba8_col_to_rgb565_armv6

@ void hz26_bgr8_col_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t count)
@ r0 = src (3 bytes/px: B, G, R in 3DS GSP BGR8, 4-byte aligned), r1 = dst (u16 RGB565), r2 = count (multiple of 4)
@ Loads 4 pixels (12 bytes) in a SINGLE 3-word LDMIA burst and stores 4 RGB565 pixels in ONE 2-word STMIA!
    .global hz26_bgr8_col_to_rgb565_armv6
    .type   hz26_bgr8_col_to_rgb565_armv6, %function
hz26_bgr8_col_to_rgb565_armv6:
    push    {r4-r11, lr}
    lsrs    r2, r2, #2              @ process 4 pixels (12 bytes -> 8 bytes) per iteration
    beq     2f
1:
    ldmia   r0!, {r3, r4, r5}       @ r3=[B1 R0 G0 B0], r4=[G2 B2 R1 G1], r5=[R3 G3 B3 R2]

    @ px0: B0=r3[7:0], G0=r3[15:8], R0=r3[23:16]
    lsr     r6, r3, #3
    and     r6, r6, #0x1F           @ b0
    lsr     r7, r3, #10
    and     r7, r7, #0x3F           @ g0
    orr     r6, r6, r7, lsl #5
    lsr     r7, r3, #19
    and     r7, r7, #0x1F           @ r0
    orr     r6, r6, r7, lsl #11     @ px0 in r6

    @ px1: B1=r3[31:24], G1=r4[7:0], R1=r4[15:8]
    lsr     r8, r3, #27             @ b1 (top 5 bits of r3)
    lsr     r7, r4, #2
    and     r7, r7, #0x3F           @ g1
    orr     r8, r8, r7, lsl #5
    lsr     r7, r4, #11
    and     r7, r7, #0x1F           @ r1
    orr     r8, r8, r7, lsl #11     @ px1 in r8
    pkhbt   r6, r6, r8, lsl #16     @ pack [px1 | px0] in r6

    @ px2: B2=r4[23:16], G2=r4[31:24], R2=r5[7:0]
    lsr     r9, r4, #19
    and     r9, r9, #0x1F           @ b2
    lsr     r7, r4, #26             @ g2 (top 6 bits of r4)
    orr     r9, r9, r7, lsl #5
    lsr     r7, r5, #3
    and     r7, r7, #0x1F           @ r2
    orr     r9, r9, r7, lsl #11     @ px2 in r9

    @ px3: B3=r5[15:8], G3=r5[23:16], R3=r5[31:24]
    lsr     r10, r5, #11
    and     r10, r10, #0x1F         @ b3
    lsr     r7, r5, #18
    and     r7, r7, #0x3F           @ g3
    orr     r10, r10, r7, lsl #5
    lsr     r7, r5, #27             @ r3 (top 5 bits of r5)
    orr     r10, r10, r7, lsl #11   @ px3 in r10
    pkhbt   r9, r9, r10, lsl #16    @ pack [px3 | px2] in r9

    stmia   r1!, {r6, r9}           @ store 4 RGB565 pixels (8 bytes) in 1 burst!
    subs    r2, r2, #1
    bne     1b
2:
    pop     {r4-r11, pc}
    .size   hz26_bgr8_col_to_rgb565_armv6, .-hz26_bgr8_col_to_rgb565_armv6

@ int hz26_tile_diff_copy_armv6(const uint16_t *src, uint16_t *ref, uint16_t *linear_out, uint32_t force_dirty)
@ Compares 16x16 RGB565 tile (16 cols, stride = 480 bytes between cols, 32 bytes/col = 1 ARM11 cache line!).
@ Uses 32-byte LDMIA bursts. Returns 1 if dirty (and updates ref + linear_out), 0 if clean.
    .global hz26_tile_diff_copy_armv6
    .type   hz26_tile_diff_copy_armv6, %function
hz26_tile_diff_copy_armv6:
    push    {r4-r11, lr}
    cmp     r3, #0
    bne     .Lcopy_tile             @ forced rolling intra-refresh skips diff scan

    mov     r4, r0                  @ scan src ptr
    mov     r5, r1                  @ scan ref ptr
    mov     r12, #16                @ 16 columns
.Ldiff_col:
    ldmia   r4, {r6, r7, r8, r9}
    ldmia   r5, {r10, r11}
    eor     r6, r6, r10
    eor     r7, r7, r11
    orrs    r6, r6, r7
    bne     .Lcopy_tile
    add     r10, r5, #8
    ldmia   r10, {r10, r11}
    eor     r8, r8, r10
    eor     r9, r9, r11
    orrs    r8, r8, r9
    bne     .Lcopy_tile

    @ Second 16 bytes of the 32-byte column
    add     r10, r4, #16
    ldmia   r10, {r6, r7, r8, r9}
    add     r11, r5, #16
    ldmia   r11, {r10, r11}
    eor     r6, r6, r10
    eor     r7, r7, r11
    orrs    r6, r6, r7
    bne     .Lcopy_tile
    add     r10, r5, #24
    ldmia   r10, {r10, r11}
    eor     r8, r8, r10
    eor     r9, r9, r11
    orrs    r8, r8, r9
    bne     .Lcopy_tile

    add     r4, r4, #480            @ next column (240 * 2 bytes)
    add     r5, r5, #480
    subs    r12, r12, #1
    bne     .Ldiff_col

    mov     r0, #0                  @ tile unchanged!
    pop     {r4-r11, pc}

.Lcopy_tile:
    mov     r12, #16                @ copy 16 columns x 32 bytes into ref and linear_out
.Lcopy_col:
    ldmia   r0, {r4, r5, r6, r7, r8, r9, r10, r11}
    stmia   r1, {r4, r5, r6, r7, r8, r9, r10, r11}
    stmia   r2!, {r4, r5, r6, r7, r8, r9, r10, r11}
    add     r0, r0, #480
    add     r1, r1, #480
    subs    r12, r12, #1
    bne     .Lcopy_col

    mov     r0, #1
    pop     {r4-r11, pc}
    .size   hz26_tile_diff_copy_armv6, .-hz26_tile_diff_copy_armv6

@ void hz26_bgr8_col_2x2_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t out_count)
@ r0 = src (3 B/px BGR8, 4-byte aligned, 2*out_count input pixels), r1 = dst (u16 RGB565), r2 = out_count (even)
@ Uses ARMv6K LDMIA bursts + UHADD8 1-cycle vertical halving-add: 4 BGR8 px (12B) -> 2 RGB565 px (4B)!
    .global hz26_bgr8_col_2x2_to_rgb565_armv6
    .type   hz26_bgr8_col_2x2_to_rgb565_armv6, %function
hz26_bgr8_col_2x2_to_rgb565_armv6:
    push    {r4-r9, lr}
    lsrs    r2, r2, #1
    beq     2f
1:
    pld     [r0, #32]
    ldmia   r0!, {r3, r4, r5}       @ r3=[B1 R0 G0 B0], r4=[G2 B2 R1 G1], r5=[R3 G3 B3 R2]

    @ Pair 0: avg(px0, px1)
    lsr     r6, r3, #24
    orr     r6, r6, r4, lsl #8      @ r6=[B2 R1 G1 B1]
    uhadd8  r6, r6, r3              @ byte0=(B0+B1)>>1, byte1=(G0+G1)>>1, byte2=(R0+R1)>>1
    lsr     r7, r6, #3
    and     r7, r7, #0x1F
    lsr     r8, r6, #10
    and     r8, r8, #0x3F
    orr     r7, r7, r8, lsl #5
    lsr     r8, r6, #19
    and     r8, r8, #0x1F
    orr     r7, r7, r8, lsl #11

    @ Pair 1: avg(px2, px3)
    lsr     r6, r4, #16
    orr     r6, r6, r5, lsl #16     @ r6=[B3 R2 G2 B2]
    lsr     r8, r5, #8              @ r8=[00 R3 G3 B3]
    uhadd8  r6, r6, r8              @ byte0=(B2+B3)>>1, byte1=(G2+G3)>>1, byte2=(R2+R3)>>1
    lsr     r9, r6, #3
    and     r9, r9, #0x1F
    lsr     r8, r6, #10
    and     r8, r8, #0x3F
    orr     r9, r9, r8, lsl #5
    lsr     r8, r6, #19
    and     r8, r8, #0x1F
    orr     r9, r9, r8, lsl #11

    pkhbt   r7, r7, r9, lsl #16
    str     r7, [r1], #4
    subs    r2, r2, #1
    bne     1b
2:
    pop     {r4-r9, pc}
    .size   hz26_bgr8_col_2x2_to_rgb565_armv6, .-hz26_bgr8_col_2x2_to_rgb565_armv6

@ void hz26_rgba8_col_2x2_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t out_count)
@ r0 = src (4 B/px RGBA8 [R G B A], 2*out_count input pixels), r1 = dst (u16 RGB565), r2 = out_count (even)
    .global hz26_rgba8_col_2x2_to_rgb565_armv6
    .type   hz26_rgba8_col_2x2_to_rgb565_armv6, %function
hz26_rgba8_col_2x2_to_rgb565_armv6:
    push    {r4-r9, lr}
    lsrs    r2, r2, #1
    beq     2f
1:
    pld     [r0, #32]
    ldmia   r0!, {r3, r4, r5, r6}   @ px0, px1, px2, px3
    uhadd8  r3, r3, r4              @ avg(px0, px1)
    uhadd8  r5, r5, r6              @ avg(px2, px3)

    lsr     r7, r3, #11
    and     r7, r7, #0x1F
    lsr     r8, r3, #18
    and     r8, r8, #0x3F
    orr     r7, r7, r8, lsl #5
    lsr     r8, r3, #27
    orr     r7, r7, r8, lsl #11

    lsr     r9, r5, #11
    and     r9, r9, #0x1F
    lsr     r8, r5, #18
    and     r8, r8, #0x3F
    orr     r9, r9, r8, lsl #5
    lsr     r8, r5, #27
    orr     r9, r9, r8, lsl #11

    pkhbt   r7, r7, r9, lsl #16
    str     r7, [r1], #4
    subs    r2, r2, #1
    bne     1b
2:
    pop     {r4-r9, pc}
    .size   hz26_rgba8_col_2x2_to_rgb565_armv6, .-hz26_rgba8_col_2x2_to_rgb565_armv6
