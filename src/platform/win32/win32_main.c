/* MasstelOS desktop emulator (Windows).
 *
 * Runs the same launcher / image parser / JVM code as the payload, but instead
 * of stubbing the panel and keypad it opens a real window: the 240x320 RGB565
 * framebuffer is stretched to the window with GDI, and the PC keyboard feeds the
 * key queue. Use it to try the OS before anything is written to the phone.
 *
 *   build/mosemu.exe --image build/games.img
 *   build/mosemu.exe --class build/game.class
 *
 * Keys (phone -> PC):
 *   UP/DOWN/LEFT/RIGHT  arrow keys
 *   OK                  Enter or Space
 *   BACK                Backspace or Esc
 *   0..9 * #            the matching character keys
 *
 * This is the binary equivalent of src/platform/arm: the OS code is identical,
 * only the four platform hooks differ.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_fb.h"
#include "mos_game.h"
#include "mos_image.h"
#include "mos_j2me.h"
#include "mos_jars.h"
#include "mos_shell.h"
#include "mos_platform.h"

#define PANEL_W 240
#define PANEL_H 320
/* Strip under the panel showing the PC key mapping. */
#define HINT_H 22

static u16 g_pixels[PANEL_W * PANEL_H];
static mos_fb g_fb;

/* 240x320 as 0x00RRGGBB, top-down: what the window blits. */
static u32 g_argb[PANEL_W * PANEL_H];
static int g_have_frame;

static HWND g_hwnd;
static int g_quit;

/* Key ring filled from the window procedure, drained by key_poll. */
#define KEY_QUEUE_LEN 32
static int g_keys[KEY_QUEUE_LEN];
static int g_key_head;
static int g_key_tail;

static void push_key(int key)
{
    const int next = (g_key_head + 1) % KEY_QUEUE_LEN;
    if (next != g_key_tail) {
        g_keys[g_key_head] = key;
        g_key_head = next;
    }
}

static int pop_key(void)
{
    if (g_key_tail == g_key_head) {
        return MOS_KEY_NONE;
    }
    const int key = g_keys[g_key_tail];
    g_key_tail = (g_key_tail + 1) % KEY_QUEUE_LEN;
    return key;
}

/* ------------------------------------------------ J2ME games in the OS -- */

/* Every .jar in sdcard/games is packed into one MOSIMG01 image at build time and
 * linked into the executable (build/jars_blob.S -> .incbin), so the games travel
 * with the OS. At play time the chosen jar is unpacked to build/cache/jars/ and
 * handed to the player, which needs a real file. */
static mos_image g_jar_image;
static int g_jar_count;

static int load_jar_image(void)
{
    g_jar_count = 0;
    const u32 size = (u32)(mos_jars_image_end - mos_jars_image);
    if (!mos_image_parse(&g_jar_image, mos_jars_image, size)) {
        mos_log("jars: embedded image invalid (%u bytes)\n", (unsigned)size);
        return 0;
    }
    g_jar_count = (int)g_jar_image.count;
    mos_log("jars: %d game(s) inside the OS (%u bytes)\n", g_jar_count, (unsigned)size);
    return 1;
}

static void exe_dir(char *out, size_t cap)
{
    out[0] = '\0';
    if (GetModuleFileNameA(NULL, out, (DWORD)cap) == 0) {
        out[0] = '\0';
        return;
    }
    char *slash = strrchr(out, '\\');
    if (slash != NULL) {
        *slash = '\0';
    }
}

/* Turn a menu entry name into a filesystem-safe jar name. */
static int jar_file_name(const char *name, char *out, size_t cap)
{
    size_t n = 0;
    for (; name[n] != '\0' && n + 1 < cap; n++) {
        const char c = name[n];
        const int safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        out[n] = safe ? c : '_';
    }
    out[n] = '\0';
    return n > 0;
}

/* The OS keeps its games in a "games" folder next to the executable
 * (build/games), the same folder build.sh fills. The embedded image stays the
 * source of truth: on start the OS writes any missing jar there, so the folder
 * can be inspected or even deleted without breaking the menu. */
static int os_games_dir(char *out, size_t cap)
{
    char dir[MAX_PATH];
    exe_dir(dir, sizeof(dir));
    if (dir[0] == '\0') {
        return 0;
    }
    snprintf(out, cap, "%s\\games", dir);
    CreateDirectoryA(out, NULL);
    return 1;
}

static int jar_path_for(int jar_index, char *out_path, size_t cap)
{
    const mos_game_entry *entry = mos_image_entry(&g_jar_image, (u32)jar_index);
    if (entry == MOS_NULL) {
        return 0;
    }
    char dir[MAX_PATH];
    if (!os_games_dir(dir, sizeof(dir))) {
        return 0;
    }
    char safe[MOS_IMAGE_NAME_LEN];
    if (!jar_file_name(entry->name, safe, sizeof(safe))) {
        return 0;
    }
    snprintf(out_path, cap, "%s\\%s.jar", dir, safe);
    return 1;
}

/* Writes the embedded jars into the OS games folder. A file of the same size is
 * kept, so only the first start (or a deleted file) costs a write. */
static void unpack_games(void)
{
    char dir[MAX_PATH];
    if (!os_games_dir(dir, sizeof(dir))) {
        return;
    }
    int written = 0;
    for (int i = 0; i < g_jar_count; i++) {
        const mos_game_entry *entry = mos_image_entry(&g_jar_image, (u32)i);
        if (entry == MOS_NULL) {
            break;
        }
        char path[MAX_PATH];
        if (!jar_path_for(i, path, sizeof(path))) {
            continue;
        }
        WIN32_FILE_ATTRIBUTE_DATA info;
        if (GetFileAttributesExA(path, GetFileExInfoStandard, &info) &&
            info.nFileSizeHigh == 0 && info.nFileSizeLow == entry->size) {
            continue;
        }

        u32 size = 0;
        const u8 *blob = mos_image_blob(&g_jar_image, entry, &size);
        if (blob == MOS_NULL || size == 0) {
            continue;
        }
        FILE *f = fopen(path, "wb");
        if (f == NULL) {
            mos_log("games: cannot write %s\n", path);
            continue;
        }
        const int ok = fwrite(blob, 1, size, f) == size;
        fclose(f);
        if (ok) {
            written++;
        } else {
            mos_log("games: short write %s\n", path);
        }
    }
    mos_log("games: %d file(s) in %s (%d written now)\n", g_jar_count, dir, written);
}

static void draw_window(HDC dc)
{
    RECT client;
    GetClientRect(g_hwnd, &client);
    const int cw = client.right;
    const int ch = client.bottom;

    HBRUSH shell = CreateSolidBrush(RGB(10, 12, 18));
    FillRect(dc, &client, shell);
    DeleteObject(shell);
    if (!g_have_frame || cw <= 0 || ch <= 0) {
        return;
    }

    const int panel_area = ch > HINT_H ? ch - HINT_H : ch;
    int scale = cw / PANEL_W;
    if (panel_area / PANEL_H < scale) {
        scale = panel_area / PANEL_H;
    }
    if (scale < 1) {
        scale = 1;
    }
    const int dw = PANEL_W * scale;
    const int dh = PANEL_H * scale;
    const int dx = (cw - dw) / 2;
    const int dy = (panel_area - dh) / 2;

    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = PANEL_W;
    bmi.bmiHeader.biHeight = -PANEL_H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, dx, dy, dw, dh, 0, 0, PANEL_W, PANEL_H, g_argb, &bmi,
                  DIB_RGB_COLORS, SRCCOPY);

    if (ch < HINT_H) {
        return;
    }
    RECT hint = {0, ch - HINT_H, cw, ch};
    HBRUSH bar = CreateSolidBrush(RGB(16, 20, 28));
    FillRect(dc, &hint, bar);
    DeleteObject(bar);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(168, 190, 200));
    HFONT gui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT old = (HFONT)SelectObject(dc, gui);
    TextOutA(dc, 6, ch - HINT_H + 4,
             "UP/DN/LEFT/RIGHT = nav    ENTER or SPACE = OK    "
             "ESC or BACKSPACE = BACK    0-9 * # = keypad",
             93);
    SelectObject(dc, old);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
        g_quit = 1;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_quit = 1;
        g_hwnd = NULL;
        PostQuitMessage(0);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        draw_window(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_UP:     push_key(MOS_KEY_UP); break;
        case VK_DOWN:   push_key(MOS_KEY_DOWN); break;
        case VK_LEFT:   push_key(MOS_KEY_LEFT); break;
        case VK_RIGHT:  push_key(MOS_KEY_RIGHT); break;
        case VK_RETURN: push_key(MOS_KEY_OK); break;
        case VK_SPACE:  push_key(MOS_KEY_OK); break;
        case VK_BACK:   push_key(MOS_KEY_BACK); break;
        case VK_ESCAPE: push_key(MOS_KEY_BACK); break;
        case VK_F1:     push_key(MOS_KEY_SOFT_LEFT); break;
        case VK_F2:     push_key(MOS_KEY_SOFT_RIGHT); break;
        default: break;
        }
        return 0;
    case WM_CHAR:
        /* Digits and the star/hash keys arrive here with their real character. */
        if (wp >= '0' && wp <= '9') {
            push_key(MOS_KEY_0 + (int)(wp - '0'));
        } else if (wp == '*') {
            push_key(MOS_KEY_STAR);
        } else if (wp == '#') {
            push_key(MOS_KEY_HASH);
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static int win32_key_poll(void)
{
    pump();
    int key = pop_key();
    if (key == MOS_KEY_NONE) {
        /* Idle: do not burn a core, and let the window keep painting. */
        Sleep(1);
        pump();
        key = pop_key();
    }
    return key;
}

static void win32_panel_present(const u16 *pixels, int width, int height)
{
    if (pixels == NULL || width != PANEL_W || height != PANEL_H) {
        return;
    }
    for (int i = 0; i < PANEL_W * PANEL_H; i++) {
        const u16 c = pixels[i];
        const unsigned r = (unsigned)((c >> 11) & 0x1F) * 255 / 31;
        const unsigned g = (unsigned)((c >> 5) & 0x3F) * 255 / 63;
        const unsigned b = (unsigned)(c & 0x1F) * 255 / 31;
        g_argb[i] = (r << 16) | (g << 8) | b;
    }
    g_have_frame = 1;
    if (g_hwnd != NULL) {
        InvalidateRect(g_hwnd, NULL, FALSE);
        UpdateWindow(g_hwnd);
    }
}

static void win32_uart_write(const char *data, unsigned len)
{
    fwrite(data, 1, len, stderr);
    fflush(stderr);
}

static u32 win32_millis(void)
{
    static int started;
    static ULONGLONG t0;
    if (!started) {
        t0 = GetTickCount64();
        started = 1;
    }
    return (u32)(GetTickCount64() - t0);
}

static void win32_halt(void)
{
    g_quit = 1;
}

/* Settings blob next to the executable (build/settings.bin), so the emulator
 * keeps Display/System values across restarts like a real phone would. */
static int settings_path(char *out, size_t cap)
{
    if (GetModuleFileNameA(NULL, out, (DWORD)cap) == 0) {
        out[0] = '\0';
        return 0;
    }
    char *slash = strrchr(out, '\\');
    if (slash == NULL) {
        out[0] = '\0';
        return 0;
    }
    slash[1] = '\0';
    const size_t used = strlen(out);
    if (used + 13 >= cap) {
        return 0;
    }
    snprintf(out + used, cap - used, "settings.bin");
    return 1;
}

static int win32_settings_read(u8 *dst, int cap)
{
    char path[MAX_PATH];
    if (!settings_path(path, sizeof(path))) {
        return 0;
    }
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    const size_t got = fread(dst, 1, (size_t)cap, f);
    fclose(f);
    return (int)got;
}

static int win32_settings_write(const u8 *src, int len)
{
    char path[MAX_PATH];
    if (!settings_path(path, sizeof(path))) {
        return 0;
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        mos_log("settings: cannot write %s\n", path);
        return 0;
    }
    const int ok = fwrite(src, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    return ok ? len : 0;
}

static const mos_platform g_platform = {win32_uart_write,
                                        win32_panel_present,
                                        win32_key_poll,
                                        win32_millis,
                                        win32_halt,
                                        win32_settings_read,
                                        win32_settings_write};
const mos_platform *mos_plat = &g_platform;

static int create_window(void)
{
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "MasstelOSEmulator";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (RegisterClassA(&wc) == 0) {
        return 0;
    }

    RECT frame = {0, 0, PANEL_W * 2, PANEL_H * 2};
    AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = CreateWindowExA(0, "MasstelOSEmulator",
                             "MasstelOS - Gaming Edition (emulator)",
                             WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             frame.right - frame.left, frame.bottom - frame.top,
                             NULL, NULL, wc.hInstance, NULL);
    if (g_hwnd == NULL) {
        return 0;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    return 1;
}

static u8 *read_file(const char *path, long *out_size)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "mosemu: cannot open %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buf = malloc(size > 0 ? (size_t)size : 1u);
    if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "mosemu: cannot read %s\n", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_size = size;
    return buf;
}

static void present(void)
{
    win32_panel_present(g_fb.pixels, g_fb.width, g_fb.height);
}

/* The game owns the framebuffer while it runs; keep its last frame on screen
 * until the user presses a key (or a few seconds pass) so it can be seen. */
static void wait_on_game_frame(const char *status)
{
    mos_fb_fill(&g_fb, 0, PANEL_H - 18, PANEL_W, 18, MOS_RGB565(12, 26, 34));
    mos_fb_text(&g_fb, 6, PANEL_H - 13, status, MOS_RGB565(150, 220, 230), 1);
    mos_fb_text(&g_fb, PANEL_W - 6 - mos_fb_text_width("ANY KEY", 1), PANEL_H - 13,
                "ANY KEY", MOS_RGB565(255, 190, 90), 1);
    present();

    const ULONGLONG start = GetTickCount64();
    while (!g_quit) {
        pump();
        if (pop_key() != MOS_KEY_NONE) {
            return;
        }
        if (GetTickCount64() - start > 4000) {
            return;
        }
        Sleep(10);
    }
}

static void play_selected(const mos_image *img, int index)
{
    if (index < 0) {
        return;
    }
    const mos_game_entry *entry = mos_image_entry(img, (u32)index);
    if (entry == NULL) {
        return;
    }
    u32 size = 0;
    const u8 *blob = mos_image_blob(img, entry, &size);
    if (blob == NULL) {
        return;
    }

    char err[96];
    const int rc = mos_game_run_blob(blob, size, &g_fb, err, sizeof(err));
    if (rc == MOS_GAME_OK) {
        wait_on_game_frame("GAME OK");
    } else if (rc == MOS_GAME_ERR_EXIT) {
        wait_on_game_frame("GAME EXITED");
    } else {
        mos_log("game failed: %s\n", err);
        mos_fb_fill(&g_fb, 12, 128, PANEL_W - 24, 56, MOS_RGB565(120, 20, 20));
        mos_fb_text(&g_fb, 20, 140, "GAME ERROR", MOS_RGB565(255, 240, 240), 2);
        mos_fb_text(&g_fb, 20, 160, err, MOS_RGB565(255, 200, 200), 1);
        present();
        wait_on_game_frame("GAME ERROR");
    }
}

/* Small red panel for a launcher problem (missing player, spawn failure). */
static void show_note(const char *headline, const char *detail)
{
    mos_fb_fill(&g_fb, 8, 126, PANEL_W - 16, 68, MOS_RGB565(116, 26, 30));
    mos_fb_frame(&g_fb, 8, 126, PANEL_W - 16, 68, MOS_RGB565(232, 120, 110));
    mos_fb_text(&g_fb, 16, 136, headline, MOS_RGB565(255, 240, 240), 1);
    mos_fb_text(&g_fb, 16, 152, detail, MOS_RGB565(255, 208, 200), 1);
    mos_fb_text(&g_fb, 16, 170, "J2ME PLAYER", MOS_RGB565(255, 190, 90), 1);
    present();
    wait_on_game_frame("PLAYER ERROR");
}

/* ---- in-OS J2ME: the game draws into this window, not its own ---- */

static void j2me_frame(const u16 *pixels, int width, int height)
{
    if (pixels == MOS_NULL || width != PANEL_W || height != PANEL_H) {
        return;
    }
    memcpy(g_pixels, pixels, (size_t)width * height * sizeof(u16));
    present();
    pump();
}

static int j2me_key(void)
{
    pump();
    return pop_key();
}

static void j2me_pump(void)
{
    pump();
}

static void j2me_log(const char *text, unsigned len)
{
    if (text != MOS_NULL && len > 0) {
        fwrite(text, 1, len, stderr);
        fflush(stderr);
    }
}

static const mos_j2me_host g_j2me_host = {j2me_frame, j2me_key, j2me_pump, j2me_log};

/* Runs the chosen .jar inside the OS: Flint and the MIDP shim are linked into
 * this executable, so the game replaces the launcher frame until it exits. */
static void play_jar(const char *jar_path)
{
    char dir[MAX_PATH];
    exe_dir(dir, sizeof(dir));

    char cache[MAX_PATH];
    snprintf(cache, sizeof(cache), "%s\\cache", dir);
    char log_path[MAX_PATH];
    snprintf(log_path, sizeof(log_path), "%s\\j2me.log", dir);

    mos_fb_fill(&g_fb, 0, 0, PANEL_W, PANEL_H, MOS_RGB565(0, 0, 0));
    present();

    const int rc = mos_j2me_run(jar_path, dir, cache, log_path, &g_j2me_host);
    mos_log("j2me: %s returned %d\n", jar_path, rc);
    if (rc < 0) {
        show_note("J2ME FAILED TO START", "see build/j2me.log");
    }
    SetForegroundWindow(g_hwnd);
}

/* Windows' own clock feeds the shell, so the home screen shows real time. */
static void sync_clock(mos_shell *sh)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    mos_shell_set_time(sh, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

int main(int argc, char **argv)
{
    const char *image_path = NULL;
    const char *class_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--image") == 0 && i + 1 < argc) {
            image_path = argv[++i];
        } else if (strcmp(argv[i], "--class") == 0 && i + 1 < argc) {
            class_path = argv[++i];
        } else {
            fprintf(stderr, "mosemu: unknown argument %s\n", argv[i]);
            fprintf(stderr,
                    "usage: mosemu [--image build/games.img] [--class game.class]\n");
            return 2;
        }
    }

    mos_fb_attach(&g_fb, g_pixels, PANEL_W, PANEL_H);
    if (!create_window()) {
        fprintf(stderr, "mosemu: cannot create window\n");
        return 1;
    }

    fprintf(stderr,
            "MasstelOS emulator: arrows move, Enter/Space = OK, Backspace/Esc = BACK\n");

    mos_ui_draw_splash(&g_fb, 100);
    present();

    if (class_path != NULL) {
        long size = 0;
        u8 *blob = read_file(class_path, &size);
        if (blob == NULL) {
            return 1;
        }
        /* Keep the window up: run the class, then wait for a key and run it
         * again, until the window is closed. Otherwise a game that ends returns
         * control and the window disappears mid-demo. */
        int last_rc = MOS_GAME_OK;
        while (!g_quit) {
            char err[96];
            last_rc = mos_game_run_blob(blob, (u32)size, &g_fb, err, sizeof(err));
            fprintf(stderr, "mosemu: class rc=%d err=%s\n", last_rc, err);
            if (last_rc != MOS_GAME_OK) {
                present();
                wait_on_game_frame("GAME ERROR");
                break;
            }
            present();
            mos_fb_fill(&g_fb, 0, PANEL_H - 18, PANEL_W, 18, MOS_RGB565(12, 26, 34));
            mos_fb_text(&g_fb, 6, PANEL_H - 13, "GAME OVER", MOS_RGB565(255, 190, 90), 1);
            mos_fb_text(&g_fb, PANEL_W - 6 - mos_fb_text_width("ANY KEY = REPLAY", 1),
                        PANEL_H - 13, "ANY KEY = REPLAY", MOS_RGB565(150, 220, 230), 1);
            present();
            while (!g_quit) {
                pump();
                if (pop_key() != MOS_KEY_NONE) {
                    break;
                }
                Sleep(10);
            }
        }
        free(blob);
        return g_quit ? 0 : (last_rc == MOS_GAME_OK ? 0 : 1);
    }

    long image_size = 0;
    u8 *image_bytes = NULL;
    mos_image img;
    int have_image = 0;
    if (image_path != NULL) {
        image_bytes = read_file(image_path, &image_size);
        if (image_bytes == NULL) {
            return 1;
        }
        have_image = mos_image_parse(&img, image_bytes, (u32)image_size);
        if (!have_image) {
            fprintf(stderr, "mosemu: not a valid MOSIMG01 image: %s\n", image_path);
            free(image_bytes);
            return 1;
        }
        mos_log("image: %u games\n", (unsigned)img.count);
    } else {
        fprintf(stderr, "mosemu: no --image given, showing the empty launcher\n");
    }

    mos_shell sh;
    mos_shell_init(&sh);
    if (have_image) {
        mos_shell_set_games(&sh, &img);
    }
    /* Image entries come first, then every jar embedded in the OS. The split
     * index is what tells the OK handler which loader to use. */
    const int blob_count = sh.games.count;
    if (load_jar_image()) {
        unpack_games();
        for (int i = 0; i < g_jar_count; i++) {
            const mos_game_entry *entry = mos_image_entry(&g_jar_image, (u32)i);
            if (entry == MOS_NULL) {
                break;
            }
            if (mos_shell_add_name(&sh, entry->name) < 0) {
                mos_log("jars: menu full, %d game(s) not listed\n", g_jar_count - i);
                break;
            }
        }
    }
    mos_log("menu: %d image game(s), %d jar(s)\n", blob_count, sh.games.count - blob_count);

    int need_redraw = 1;
    int last_second = -1;
    while (!g_quit) {
        sync_clock(&sh);
        /* Home and Clock show live time, so a new second means a redraw; every
         * other screen only redraws after a key. */
        if (sh.second != last_second) {
            last_second = sh.second;
            if (sh.screen == MOS_SCREEN_HOME || sh.screen == MOS_SCREEN_CLOCK) {
                need_redraw = 1;
            }
        }
        if (sh.screen == MOS_SCREEN_STOPWATCH && sh.stopwatch.running) {
            need_redraw = 1;
        }
        if (need_redraw) {
            mos_shell_draw(&sh, &g_fb);
            present();
            need_redraw = 0;
        }
        const int key = win32_key_poll();
        if (key != MOS_KEY_NONE) {
            const int action = mos_shell_handle(&sh, key);
            need_redraw = 1;
            if (action == MOS_UI_PLAY) {
                const int index = mos_shell_selected_index(&sh);
                if (index >= 0 && index < blob_count && have_image) {
                    play_selected(&img, index);
                } else if (index >= blob_count && index - blob_count < g_jar_count) {
                    char jar_path[MAX_PATH];
                    if (jar_path_for(index - blob_count, jar_path, sizeof(jar_path))) {
                        play_jar(jar_path);
                    } else {
                        show_note("GAME NOT IN OS", "rebuild with ./build.sh");
                    }
                    need_redraw = 1;
                }
            } else if (action == MOS_UI_EXIT) {
                mos_log("exit requested (close the window to quit)\n");
            }
        }
    }

    free(image_bytes);
    return 0;
}
