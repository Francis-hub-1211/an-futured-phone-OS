#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "flint.h"
#include "flint_system_api.h"
#include "flint_java_string.h"
#include "flint_array_object.h"
#include "flint_method_info.h"
#include "flint_class_loader.h"
#include "host_board.h"
#include "host_ui.h"
#include "j2me_jar.h"

/* ---------------------------------------------------------------------------------------- */
/* System API. The VM allocates with plain malloc: a PC has gigabytes, so the ESP32 pool      */
/* allocator is unnecessary.                                                                 */
/* ---------------------------------------------------------------------------------------- */

static const char *const *g_class_path;
static FILE *g_log;

static constexpr char INPUT_QUEUE_SIZE = 64;
static int g_input_q[INPUT_QUEUE_SIZE];
static int g_input_head;
static int g_input_tail;

static const char *g_game_jar;
static const char *g_cache_jar;
static volatile int g_exit_requested;

void host_board_set_game(const char *jar_path, const char *cache_path)
{
    g_game_jar = jar_path;
    g_cache_jar = cache_path;
}

const char *host_board_game_jar(void) { return g_game_jar; }
const char *host_board_cache_jar(void) { return g_cache_jar; }
void host_board_request_exit(void) { g_exit_requested = 1; }
void host_board_clear_exit(void) { g_exit_requested = 0; }
int host_board_exit_requested(void) { return g_exit_requested; }

void flint_host_set_class_path(const char *const *path) { g_class_path = path; }

void FlintAPI::System::reset(void) {}

void *FlintAPI::System::malloc(uint32_t size) { return ::malloc(size == 0 ? 1 : size); }
void *FlintAPI::System::mallocFast(uint32_t size) { return ::malloc(size == 0 ? 1 : size); }
void *FlintAPI::System::realloc(void *p, uint32_t size) { return ::realloc(p, size == 0 ? 1 : size); }
void FlintAPI::System::free(void *p) { ::free(p); }

/* The object heap finds a chunk's page table by address (a window of 512 chunks of 128 KB),
 * so chunks must be contiguous. Windows' allocator scatters them, so the VM gets one
 * reserved arena and carves the chunks from it in order. */
#define ARENA_CHUNK  (128u * 1024u)
#define ARENA_CHUNKS 256u

static uint8_t *g_arena;
static uint32_t g_arena_used;

static uint8_t *arena_base(void)
{
    if (g_arena == NULL) {
        g_arena = (uint8_t *)VirtualAlloc(NULL, (SIZE_T)ARENA_CHUNK * ARENA_CHUNKS,
                                          MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
    return g_arena;
}

void *FlintAPI::System::mallocPages(uint32_t size)
{
    if (size == ARENA_CHUNK) {
        uint8_t *base = arena_base();
        if (base == NULL) return NULL;
        if (g_arena_used + size > ARENA_CHUNK * ARENA_CHUNKS) return NULL;
        void *p = base + g_arena_used;
        g_arena_used += size;
        return p;
    }
    if (size < 4096) size = 4096;
    return _aligned_malloc(size, size);
}

void FlintAPI::System::freePages(void *p)
{
    if (p != NULL && g_arena != NULL && (uint8_t *)p >= g_arena &&
        (uint8_t *)p < g_arena + (size_t)ARENA_CHUNK * ARENA_CHUNKS) {
        return;                 /* the arena is released when the process ends */
    }
    _aligned_free(p);
}

void *FlintAPI::System::mallocDma(uint32_t size) { return ::malloc(size == 0 ? 1 : size); }

void FlintAPI::System::memoryInfo(uint32_t *total, uint32_t *free)
{
    if (total != NULL) *total = 64u * 1024u * 1024u;
    if (free != NULL) *free = 32u * 1024u * 1024u;
}

void FlintAPI::System::consoleWrite(uint8_t *utf8, uint32_t length)
{
    if (utf8 == NULL || length == 0) return;
    fwrite(utf8, 1, length, stderr);
    fflush(stderr);
    if (g_log != NULL) {
        fwrite(utf8, 1, length, g_log);
        fflush(g_log);
    }
}

void FlintAPI::System::consoleInputPush(const uint8_t *data, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) {
        int next = (g_input_tail + 1) % INPUT_QUEUE_SIZE;
        if (next == g_input_head) return;
        g_input_q[g_input_tail] = data[i];
        g_input_tail = next;
    }
}

int FlintAPI::System::consoleInputPop(void)
{
    if (g_input_head == g_input_tail) return -1;
    int v = g_input_q[g_input_head];
    g_input_head = (g_input_head + 1) % INPUT_QUEUE_SIZE;
    return v;
}

int64_t FlintAPI::System::getTimeNanos(void)
{
    static LARGE_INTEGER freq;
    static bool haveFreq;
    if (!haveFreq) {
        QueryPerformanceFrequency(&freq);
        haveFreq = true;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (freq.QuadPart == 0) return 0;
    return (int64_t)((double)now.QuadPart * 1000000000.0 / (double)freq.QuadPart);
}

int64_t FlintAPI::System::getTimeMillis(void) { return getTimeNanos() / 1000000; }

const char *FlintAPI::System::getClassPath(uint32_t index)
{
    if (g_class_path == NULL) return NULL;
    for (uint32_t i = 0; i < index; i++) {
        if (g_class_path[i] == NULL) return NULL;
    }
    return g_class_path[index];
}

JNMPtr FlintAPI::System::findNativeMethod(MethodInfo *methodInfo)
{
    (void)methodInfo;
    return NULL;            /* the board natives live in flint_native.cpp's table */
}

/* ---------------------------------------------------------------------------------------- */
/* board.* natives                                                                           */
/* ---------------------------------------------------------------------------------------- */

#define PANEL_W 240
#define PANEL_H 320

static bool jstr(jstring s, char *out, size_t cap)
{
    if (s == NULL) return false;
    uint32_t n = s->getLength();
    if (n + 1 > cap) return false;
    const char *a = s->getAscii();
    if (s->getCoder() == 0) memcpy(out, a, n);
    else for (uint32_t i = 0; i < n; i++) out[i] = a[2 * i];
    out[n] = 0;
    return true;
}

static jstring new_str(FNIEnv *env, const char *s)
{
    if (s == NULL) return NULL;
    return ((FExec *)env)->getFlint()->newString((FExec *)env, s);
}

jvoid NativeLcd_Init(FNIEnv *env) { (void)env; }
jint NativeLcd_Width(FNIEnv *env) { (void)env; return PANEL_W; }
jint NativeLcd_Height(FNIEnv *env) { (void)env; return PANEL_H; }

jvoid NativeLcd_Present(FNIEnv *env, jobject fb)
{
    (void)env;
    if (fb == NULL) return;
    jbyteArray arr = (jbyteArray)fb;
    host_ui_present((const uint8_t *)arr->getData(), PANEL_W, PANEL_H);
}

jint NativeLcd_ReadKey(FNIEnv *env) { (void)env; return host_ui_key_pop(); }

jvoid NativeTouch_Init(FNIEnv *env) { (void)env; }
jint NativeTouch_Poll(FNIEnv *env) { (void)env; return host_ui_key_pop(); }
jvoid NativeTouch_Boost(FNIEnv *env) { (void)env; }

jstring NativeSys_SdRoot(FNIEnv *env)
{
    (void)env;
    return new_str(env, "./");
}

jstring NativeSys_GameJar(FNIEnv *env)
{
    (void)env;
    return g_game_jar != NULL ? new_str(env, g_game_jar) : NULL;
}

jstring NativeSys_RunArg(FNIEnv *env) { (void)env; return NULL; }

jstring NativeSys_BootMessage(FNIEnv *env) { (void)env; return NULL; }

jobject NativeSys_ReadJarEntry(FNIEnv *env, jstring jar, jstring name)
{
    char j[FILE_NAME_BUFF_SIZE], n[FILE_NAME_BUFF_SIZE];
    if (!jstr(jar, j, sizeof(j)) || !jstr(name, n, sizeof(n))) return NULL;
    uint32_t len = 0;
    uint8_t *data = j2me_jar_read_entry(j, n, &len);
    if (data == NULL) return NULL;
    jbyteArray arr = env->newByteArray(len);
    if (arr != NULL) memcpy(arr->getData(), data, len);
    free(data);
    return arr;
}

jstring NativeSys_Prepare(FNIEnv *env, jstring jar)
{
    (void)jar;
    (void)env;
    return NULL;            /* the host boot repacks the jar before the VM starts */
}

jvoid NativeSys_Launch(FNIEnv *env, jstring jar)
{
    (void)jar;
    (void)env;
    host_board_request_exit();
}

jvoid NativeSys_ExitToMenu(FNIEnv *env)
{
    (void)env;
    host_board_request_exit();
    Flint *flint = ((FExec *)env)->getFlint();
    flint->terminate();
}

jvoid NativeSys_DumpThreads(FNIEnv *env)
{
    ((FExec *)env)->getFlint()->dumpThreads();
}

jint NativeSys_ProfLevel(FNIEnv *env) { (void)env; return 0; }
jvoid NativeSys_Vmstat(FNIEnv *env, jstring label) { (void)env; (void)label; }

/* java.lang.Class.readResource0(String): an entry of the running program jar. */
jobject NativeClass_ReadResource0(FNIEnv *env, jstring name)
{
    char n[FILE_NAME_BUFF_SIZE];
    if (!jstr(name, n, sizeof(n))) return NULL;
    J2meRes res;
    if (!j2me_res_find(n, &res)) {
        char b[128];
        snprintf(b, sizeof(b), "[j2me] resource not found: %s\n", n);
        FlintAPI::System::consoleWrite((uint8_t *)b, (uint32_t)strlen(b));
        return NULL;
    }
    Flint *flint = ((FExec *)env)->getFlint();
    jarray arr = (jarray)flint->newArray((FExec *)env, flint->getByteArrayClass((FExec *)env), res.size);
    if (arr == NULL || !j2me_res_load(&res, arr->getData())) return NULL;
    return arr;
}

static char *put_u64(char *p, uint64_t v)
{
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    return p;
}

jstring NativeThrowable_TraceString0(FNIEnv *env, jobject traceObj)
{
    if (traceObj == NULL) return NULL;
    jintArray t = (jintArray)traceObj;
    uint32_t n = t->getLength() / 2;
    const int32_t *d = (const int32_t *)t->getData();
    char *out = (char *)malloc((size_t)n * 160 + 1);
    if (out == NULL) return NULL;
    char *p = out;
    for (uint32_t i = 0; i < n; i++) {
        MethodInfo *m = (MethodInfo *)(intptr_t)d[2 * i];
        if (m == NULL) continue;
        const char *parts[] = { "\tat ", m->loader->getName(), ".", m->name, "(pc " };
        for (int k = 0; k < 5; k++) {
            for (const char *s = parts[k]; *s != 0 && p < out + (i + 1) * 160 - 16; s++) {
                *p++ = (k == 1 && *s == '/') ? '.' : *s;
            }
        }
        p = put_u64(p, (uint32_t)d[2 * i + 1]);
        *p++ = ')';
        *p++ = '\n';
    }
    *p = 0;
    jstring r = ((FExec *)env)->getFlint()->newString((FExec *)env, out);
    free(out);
    return r;
}

void flint_host_open_log(const char *path)
{
    g_log = fopen(path, "ab");
}
