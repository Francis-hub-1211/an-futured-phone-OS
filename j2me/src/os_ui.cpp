#include <stdint.h>
#include <string.h>

#include "host_ui.h"
#include "mos_j2me.h"
#include "mos_platform.h"

/* In-OS backend for the player hooks. The standalone j2merun uses host_ui.cpp
 * (its own GDI window); here the OS supplies the framebuffer and the keypad, so
 * a game draws straight into the launcher's 240x320 panel. */

static const mos_j2me_host *g_host;
static uint16_t g_frame[240 * 320];

extern "C" void j2me_os_bind(const mos_j2me_host *host)
{
    g_host = host;
}

extern "C" int host_ui_init(int width, int height, int scale)
{
    (void)width;
    (void)height;
    (void)scale;
    return 1;
}

extern "C" void host_ui_present(const uint8_t *fb_be565, int width, int height)
{
    if (g_host == nullptr || g_host->frame == nullptr) return;
    if (fb_be565 == nullptr || width <= 0 || height <= 0) return;
    const int count = width * height;
    if (count > (int)(sizeof(g_frame) / sizeof(g_frame[0]))) return;

    for (int i = 0; i < count; i++) {
        g_frame[i] = (uint16_t)((fb_be565[i * 2] << 8) | fb_be565[i * 2 + 1]);
    }
    g_host->frame(g_frame, width, height);
}

extern "C" int host_ui_key_pop(void)
{
    if (g_host == nullptr || g_host->key == nullptr) return -1;

    const int key = g_host->key();
    switch (key) {
    case MOS_KEY_UP:         return '2';
    case MOS_KEY_DOWN:       return '8';
    case MOS_KEY_LEFT:       return '4';
    case MOS_KEY_RIGHT:      return '6';
    case MOS_KEY_OK:         return '5';
    case MOS_KEY_SOFT_LEFT:  return -6;
    case MOS_KEY_SOFT_RIGHT: return -7;
    case MOS_KEY_BACK:       return -7;
    case MOS_KEY_STAR:       return '*';
    case MOS_KEY_HASH:       return '#';
    default: break;
    }
    if (key >= MOS_KEY_0 && key <= MOS_KEY_9) return '0' + (key - MOS_KEY_0);
    return -1;
}

extern "C" void host_ui_set_title(const char *text)
{
    (void)text;
}

extern "C" void host_ui_shutdown(void) {}
