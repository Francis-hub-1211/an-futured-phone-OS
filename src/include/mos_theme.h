/* Francis's OS - default palette (theme 0, "Xanh dương"). RGB565.
 *
 * Modern, minimal dark look: a deep navy wallpaper with a soft glow, white
 * Inter text, rounded cards, and one blue accent for focus and values. The
 * other themes live in src/core/mos_settings.c and follow the same roles:
 *
 *   BG / BG_BOTTOM   wallpaper gradient
 *   STATUS           darkest surface (soft-key bar, text on an accent fill)
 *   TITLE / TEXT     primary text
 *   TEXT_DIM/FAINT   secondary and tertiary text
 *   PANEL            card surface;  PANEL_EDGE  hairlines and idle tracks
 *   ACCENT           values, today, switches
 *   SEL              focused list row;  SEL_EDGE  focus ring on the game grid
 */
#ifndef MOS_THEME_H
#define MOS_THEME_H

#include "mos_fb.h"

#define MOS_COL_BG            MOS_RGB565(18, 28, 56)
#define MOS_COL_BG_BOTTOM     MOS_RGB565(6, 9, 18)
#define MOS_COL_STATUS        MOS_RGB565(7, 11, 22)
#define MOS_COL_TITLE         MOS_RGB565(255, 255, 255)
#define MOS_COL_TEXT_SHADOW   MOS_RGB565(4, 6, 12)

#define MOS_COL_SEL           MOS_RGB565(38, 58, 112)
#define MOS_COL_SEL_EDGE      MOS_RGB565(122, 162, 255)

/* Icon tile tints: saturated but not neon, so white line icons read on all of
 * them. Each tile is drawn as a soft diagonal gradient of its tint. */
#define MOS_COL_APP0          MOS_RGB565(88, 120, 255)  /* indigo  - games */
#define MOS_COL_APP1          MOS_RGB565(255, 146, 72)  /* orange */
#define MOS_COL_APP2          MOS_RGB565(56, 160, 255)  /* blue    - clock */
#define MOS_COL_APP3          MOS_RGB565(150, 110, 240) /* violet  - settings */
#define MOS_COL_APP4          MOS_RGB565(255, 88, 104)  /* red     - calendar */
#define MOS_COL_APP5          MOS_RGB565(40, 196, 160)  /* teal    - timer */
#define MOS_COL_APP6          MOS_RGB565(255, 176, 48)  /* amber   - calculator */
#define MOS_COL_APP7          MOS_RGB565(236, 92, 176)  /* pink */
#define MOS_COL_APP8          MOS_RGB565(64, 200, 232)  /* sky     - units */
#define MOS_COL_APP9          MOS_RGB565(132, 208, 72)  /* lime */

#define MOS_COL_PANEL         MOS_RGB565(26, 36, 64)
#define MOS_COL_PANEL_EDGE    MOS_RGB565(44, 56, 90)
#define MOS_COL_TEXT          MOS_RGB565(238, 242, 250)
#define MOS_COL_TEXT_DIM      MOS_RGB565(168, 180, 206)
#define MOS_COL_TEXT_FAINT    MOS_RGB565(110, 122, 150)
#define MOS_COL_ACCENT        MOS_RGB565(92, 140, 255)
#define MOS_COL_OK            MOS_RGB565(52, 211, 140)
#define MOS_COL_WARN          MOS_RGB565(255, 112, 112)

/* Kept for the game-error overlay, which is drawn over the wallpaper. */
#define MOS_COL_ROW           MOS_RGB565(255, 255, 255)

/* Legacy names still used by older drawing code. */
#define MOS_COL_ICON_TOP      MOS_RGB565(244, 248, 252)
#define MOS_COL_ICON_BOTTOM   MOS_RGB565(172, 192, 212)
#define MOS_COL_ICON_EDGE     MOS_RGB565(96, 110, 140)
#define MOS_COL_ICON_MARK     MOS_RGB565(32, 84, 140)

#endif /* MOS_THEME_H */
