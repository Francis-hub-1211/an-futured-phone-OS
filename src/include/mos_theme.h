/* MasstelOS - palette. RGB565, chosen for a 256K-colour panel.
 *
 * Symbian S60 look: a dark blue themed wallpaper, a big white title with a drop
 * shadow, 3x3 application grid with labels under the icons, a pale translucent
 * selection block, and white soft-key labels at the bottom. Colours are sampled
 * by eye from S60 3rd Edition screenshots (a real capture was used as reference;
 * no Nokia asset is bundled).
 */
#ifndef MOS_THEME_H
#define MOS_THEME_H

#include "mos_fb.h"

#define MOS_COL_BG            MOS_RGB565(24, 62, 106)
#define MOS_COL_BG_BOTTOM     MOS_RGB565(8, 26, 48)
#define MOS_COL_STATUS        MOS_RGB565(10, 30, 54)
#define MOS_COL_TITLE         MOS_RGB565(255, 255, 255)
#define MOS_COL_TEXT_SHADOW   MOS_RGB565(10, 22, 38)

#define MOS_COL_SEL           MOS_RGB565(166, 204, 222)
#define MOS_COL_SEL_EDGE      MOS_RGB565(236, 246, 252)

#define MOS_COL_ICON_TOP      MOS_RGB565(244, 248, 252)
#define MOS_COL_ICON_BOTTOM   MOS_RGB565(172, 192, 212)
#define MOS_COL_ICON_EDGE     MOS_RGB565(96, 122, 148)
#define MOS_COL_ICON_MARK     MOS_RGB565(32, 84, 140)

/* One saturated tint per grid slot, so the 3x3 menu reads as a colourful S60
 * icon grid instead of nine identical grey tiles. Each icon tile is drawn as a
 * gloss gradient of its tint (see draw_icon in launcher.c). */
#define MOS_COL_APP0          MOS_RGB565(72, 178, 96)   /* green */
#define MOS_COL_APP1          MOS_RGB565(238, 148, 44)  /* orange */
#define MOS_COL_APP2          MOS_RGB565(58, 126, 224)  /* blue */
#define MOS_COL_APP3          MOS_RGB565(148, 92, 202)  /* violet */
#define MOS_COL_APP4          MOS_RGB565(216, 72, 76)   /* red */
#define MOS_COL_APP5          MOS_RGB565(40, 172, 166)  /* teal */
#define MOS_COL_APP6          MOS_RGB565(226, 186, 56)  /* gold */
#define MOS_COL_APP7          MOS_RGB565(206, 84, 152)  /* magenta */
#define MOS_COL_APP8          MOS_RGB565(74, 164, 214)  /* sky */
#define MOS_COL_APP9          MOS_RGB565(160, 196, 64)  /* lime */

#define MOS_COL_PANEL         MOS_RGB565(20, 52, 88)
#define MOS_COL_PANEL_EDGE    MOS_RGB565(74, 116, 158)
#define MOS_COL_TEXT          MOS_RGB565(255, 255, 255)
#define MOS_COL_TEXT_DIM      MOS_RGB565(198, 216, 232)
#define MOS_COL_TEXT_FAINT    MOS_RGB565(148, 176, 202)
#define MOS_COL_ACCENT        MOS_RGB565(255, 214, 120)
#define MOS_COL_OK            MOS_RGB565(56, 210, 120)

/* Kept for the game-error overlay, which is drawn over the wallpaper. */
#define MOS_COL_ROW           MOS_RGB565(255, 255, 255)

#endif /* MOS_THEME_H */
