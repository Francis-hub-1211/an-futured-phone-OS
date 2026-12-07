#ifndef __HOST_UI_H
#define __HOST_UI_H

#include <stdint.h>

/* The 240x320 phone panel, shown in a scaled Win32 window.
 * The UI thread owns the window and paints a private copy of the last frame;
 * the VM thread only calls host_ui_present(). */

#ifdef __cplusplus
extern "C" {
#endif

int host_ui_init(int width, int height, int scale);
void host_ui_present(const uint8_t *fb_be565, int width, int height);
/* Next key as an ASCII MIDP code ('0'..'9', '*', '#', -6 left soft key,
 * -7 right soft key), or -1 when nothing is queued. */
int host_ui_key_pop(void);
void host_ui_set_title(const char *text);
void host_ui_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* __HOST_UI_H */
