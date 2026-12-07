#include "host_ui.h"

#include <windows.h>
#include <string.h>

/* A fixed, non-resizable window that shows the 240x320 RGB565 panel scaled by an
 * integer factor. Frames arrive big-endian (the MIDP shim's format); the DIB we hand
 * to GDI is little-endian, so present() swaps while copying. */

#define KEY_QUEUE 64

static struct {
    HWND hwnd;
    int width;
    int height;
    int scale;
    uint16_t *pixels;          /* DIB pixels, little-endian RGB565 */
    BITMAPINFO bmi;
    CRITICAL_SECTION lock;
    int keys[KEY_QUEUE];
    int key_head;
    int key_tail;
    HANDLE thread;
    volatile int ready;
    volatile int failed;
} g_ui;

static void key_push(int code)
{
    EnterCriticalSection(&g_ui.lock);
    int next = (g_ui.key_tail + 1) % KEY_QUEUE;
    if (next != g_ui.key_head) {
        g_ui.keys[g_ui.key_tail] = code;
        g_ui.key_tail = next;
    }
    LeaveCriticalSection(&g_ui.lock);
}

int host_ui_key_pop(void)
{
    int code = -1;
    EnterCriticalSection(&g_ui.lock);
    if (g_ui.key_head != g_ui.key_tail) {
        code = g_ui.keys[g_ui.key_head];
        g_ui.key_head = (g_ui.key_head + 1) % KEY_QUEUE;
    }
    LeaveCriticalSection(&g_ui.lock);
    return code;
}

static void paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    if (g_ui.pixels != NULL) {
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, g_ui.width * g_ui.scale, g_ui.height * g_ui.scale,
                      0, 0, g_ui.width, g_ui.height,
                      g_ui.pixels, &g_ui.bmi, DIB_RGB_COLORS, SRCCOPY);
    }
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        int code = -1000;
        switch (wp) {
        case VK_UP:     code = '2'; break;
        case VK_DOWN:   code = '8'; break;
        case VK_LEFT:   code = '4'; break;
        case VK_RIGHT:  code = '6'; break;
        case VK_RETURN:
        case VK_SPACE:  code = '5'; break;
        case VK_ESCAPE:
        case VK_F1:     code = -6; break;   /* left soft key */
        case VK_BACK:
        case VK_F2:     code = -7; break;   /* right soft key */
        case VK_MULTIPLY: code = '*'; break;
        case VK_DIVIDE:
        case VK_SUBTRACT: code = '#'; break;
        case VK_ADD:    code = '0'; break;
        default:
            if (wp >= '0' && wp <= '9') code = (int)wp;
            else if (wp >= VK_NUMPAD0 && wp <= VK_NUMPAD9) code = '0' + (int)(wp - VK_NUMPAD0);
            break;
        }
        if (code != -1000) key_push(code);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static DWORD WINAPI ui_thread(LPVOID param)
{
    (void)param;
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "MasstelJ2ME";
    if (RegisterClassExA(&wc) == 0) {
        g_ui.failed = 1;
        return 1;
    }

    RECT r = { 0, 0, g_ui.width * g_ui.scale, g_ui.height * g_ui.scale };
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    HWND hwnd = CreateWindowExA(0, "MasstelJ2ME", "MasstelOS - J2ME",
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                r.right - r.left, r.bottom - r.top,
                                NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (hwnd == NULL) {
        g_ui.failed = 1;
        return 1;
    }
    g_ui.hwnd = hwnd;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    g_ui.ready = 1;

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}

int host_ui_init(int width, int height, int scale)
{
    memset(&g_ui, 0, sizeof(g_ui));
    g_ui.width = width;
    g_ui.height = height;
    g_ui.scale = scale > 0 ? scale : 1;
    InitializeCriticalSection(&g_ui.lock);

    g_ui.pixels = (uint16_t *)calloc((size_t)width * height, sizeof(uint16_t));
    if (g_ui.pixels == NULL) return 0;

    g_ui.bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_ui.bmi.bmiHeader.biWidth = width;
    g_ui.bmi.bmiHeader.biHeight = -height;         /* top-down */
    g_ui.bmi.bmiHeader.biPlanes = 1;
    g_ui.bmi.bmiHeader.biBitCount = 16;
    g_ui.bmi.bmiHeader.biCompression = BI_BITFIELDS;
    g_ui.bmi.bmiColors[0].rgbRed = 0xF8;
    g_ui.bmi.bmiColors[1].rgbGreen = 0xE0;
    g_ui.bmi.bmiColors[2].rgbBlue = 0x1F;

    g_ui.thread = CreateThread(NULL, 0, ui_thread, NULL, 0, NULL);
    if (g_ui.thread == NULL) return 0;
    for (int i = 0; i < 500 && !g_ui.ready && !g_ui.failed; i++) Sleep(10);
    return g_ui.ready && !g_ui.failed;
}

void host_ui_present(const uint8_t *fb_be565, int width, int height)
{
    if (g_ui.pixels == NULL || fb_be565 == NULL) return;
    if (width != g_ui.width || height != g_ui.height) return;

    EnterCriticalSection(&g_ui.lock);
    const uint8_t *src = fb_be565;
    uint16_t *dst = g_ui.pixels;
    for (int i = 0; i < width * height; i++) {
        dst[i] = (uint16_t)((src[0] << 8) | src[1]);
        src += 2;
    }
    LeaveCriticalSection(&g_ui.lock);

    if (g_ui.hwnd != NULL) InvalidateRect(g_ui.hwnd, NULL, FALSE);
}

void host_ui_set_title(const char *text)
{
    if (g_ui.hwnd != NULL && text != NULL) SetWindowTextA(g_ui.hwnd, text);
}

void host_ui_shutdown(void)
{
    if (g_ui.hwnd != NULL) PostMessageA(g_ui.hwnd, WM_CLOSE, 0, 0);
}
