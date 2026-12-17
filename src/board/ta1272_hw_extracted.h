/* Francis's OS - TA-1272 / UMS9117 hardware facts extracted from the stock
 * firmware dump (see docs/hardware/TA1272_FIRMWARE_FINDINGS.md).
 *
 * Evidence levels, per the project rules:
 *   CONFIRMED          - cross-checked (e.g. matches the reset vector)
 *   STRONGLY_SUPPORTED - read out of the firmware's own debug strings/tables
 *   UNKNOWN            - not located yet; DO NOT invent a value
 *
 * NOTHING here is DEVICE VERIFIED. These came from static analysis of a
 * firmware labelled TA-1172 (same UMS9117 SoC, 240x320, 64 MB). Verify on real
 * hardware before trusting any address.
 */
#ifndef TA1272_HW_EXTRACTED_H
#define TA1272_HW_EXTRACTED_H

/* --- SoC register bases (STRONGLY_SUPPORTED: firmware debug strings/tables) - */
#define TA1272_LCDC_BASE     0x20800000u  /* "LCDC: [0x20800110]" debug print  */
#define TA1272_PINCTRL_BASE  0x20300000u  /* "0x203000c0.." debug print        */
#define TA1272_PINMUX_BASE   0x402A0000u  /* pinmap table; LCD pins at +0xB8    */

/* KPD controller register base: UNKNOWN - not located (compiled-in constant). */

/* --- KernelImg load base (CONFIRMED: matches reset vector 0x80E661F8) ------- */
#define TA1272_KERNEL_BASE   0x80E65E00u

/* --- LCD panel (STRONGLY_SUPPORTED: LCD descriptor in KernelImg) ------------ */
#define TA1272_LCD_ID        0x9305u      /* GC9305 family, SPI panel          */
#define TA1272_LCD_W         240u
#define TA1272_LCD_H         320u
/* SPI0 pin-mux fields (0x402A00B8..C8) read as 0 -> panel likely on SPI1.     */

/* --- Keypad scan matrix (STRONGLY_SUPPORTED: keymap at VA 0x8195C0EC) -------
 * Physical layout is 4 rows x 5 columns (stored with an 8-column stride).
 * Values are Unisoc key codes; 0xFFFF = no key wired at that row/col.
 * Boot/download key (hold on power-up) = LSOFT (0x08).                        */
#define TA1272_KPD_ROWS      4u
#define TA1272_KPD_COLS      5u
#define TA1272_KPD_STRIDE    8u
#define TA1272_KPD_BOOTKEY   0x08u        /* LSOFT */

/* Unisoc key codes as they appear in the matrix. */
#define TA1272_K_DIAL   0x01u
#define TA1272_K_UP     0x04u
#define TA1272_K_DOWN   0x05u
#define TA1272_K_LEFT   0x06u
#define TA1272_K_RIGHT  0x07u
#define TA1272_K_LSOFT  0x08u
#define TA1272_K_RSOFT  0x09u
#define TA1272_K_HASH   0x23u
#define TA1272_K_STAR   0x2Au
#define TA1272_K_NONE   0xFFFFu
/* digits 0..9 = 0x30..0x39 */

/* [row][col] -> Unisoc key code, exactly as extracted from the firmware. */
static const unsigned short ta1272_keymap[TA1272_KPD_ROWS][TA1272_KPD_COLS] = {
    /* col:   0            1            2            3       4      */
    { 0x08u,        0x01u,       0x04u,       0x31u,  0x06u  }, /* row0 */
    { 0x23u,        0x33u,       0x09u,       0x39u,  0x36u  }, /* row1 */
    { 0x30u,        0x32u,       0x07u,       0x38u,  0x35u  }, /* row2 */
    { 0x2Au,        0xFFFFu,     0x05u,       0x37u,  0x34u  }, /* row3 */
};

#endif /* TA1272_HW_EXTRACTED_H */
