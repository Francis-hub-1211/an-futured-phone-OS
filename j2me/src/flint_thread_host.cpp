#include <windows.h>
#include <mutex>
#include <condition_variable>
#include <atomic>

#include "flint_system_api.h"

/* Java threads on the host: one Win32 thread each, Object.wait/notify through a
 * condition variable. A thread's notify value is the token the VM passes along. */

namespace {

struct ThreadCtx {
    HANDLE handle;
    DWORD id;
    std::mutex mutex;
    std::condition_variable cv;
    uint32_t notify_value;
    bool notified;
    std::atomic<bool> waiting;
    std::atomic<bool> running;
};

thread_local ThreadCtx *tls_ctx;

ThreadCtx *ctx_of(FlintAPI::Thread::ThreadHandle handle)
{
    return (ThreadCtx *)handle;
}

DWORD WINAPI thread_entry(LPVOID param)
{
    struct Start { void (*task)(void *); void *param; ThreadCtx *ctx; };
    Start start = *(Start *)param;
    delete (Start *)param;
    tls_ctx = start.ctx;
    start.task(start.param);
    start.ctx->running = false;
    return 0;
}

ThreadCtx *current_ctx(void)
{
    if (tls_ctx == NULL) {
        ThreadCtx *ctx = new ThreadCtx();
        ctx->handle = GetCurrentThread();
        ctx->id = GetCurrentThreadId();
        ctx->notify_value = 0;
        ctx->notified = false;
        ctx->waiting = false;
        ctx->running = true;
        tls_ctx = ctx;
    }
    return tls_ctx;
}

} /* namespace */

FlintAPI::Thread::ThreadHandle FlintAPI::Thread::create(void (*task)(void *), void *param, uint32_t stackSize)
{
    (void)stackSize;
    ThreadCtx *ctx = new ThreadCtx();
    ctx->notify_value = 0;
    ctx->notified = false;
    ctx->waiting = false;
    ctx->running = true;

    struct Start { void (*task)(void *); void *param; ThreadCtx *ctx; };
    Start *start = new Start();
    start->task = task;
    start->param = param;
    start->ctx = ctx;
    ctx->handle = CreateThread(NULL, 0, thread_entry, start, 0, &ctx->id);
    if (ctx->handle == NULL) {
        delete start;
        delete ctx;
        return NULL;
    }
    return ctx;
}

FlintAPI::Thread::ThreadHandle FlintAPI::Thread::getCurrentThread(void)
{
    return current_ctx();
}

void FlintAPI::Thread::terminate(ThreadHandle handle)
{
    ThreadCtx *ctx = ctx_of(handle);
    if (ctx == NULL) return;
    ctx->running = false;
    {
        std::lock_guard<std::mutex> lock(ctx->mutex);
        ctx->notified = true;
    }
    ctx->cv.notify_all();
}

void FlintAPI::Thread::sleep(uint32_t ms)
{
    ::Sleep(ms);
}

void FlintAPI::Thread::yield(void)
{
    SwitchToThread();
}

bool FlintAPI::Thread::wait(uint32_t ms, uint32_t *notifyValue)
{
    ThreadCtx *ctx = current_ctx();
    std::unique_lock<std::mutex> lock(ctx->mutex);
    ctx->waiting = true;
    if (ms == 0xFFFFFFFFu) {
        ctx->cv.wait(lock, [ctx] { return ctx->notified; });
    } else {
        ctx->cv.wait_for(lock, std::chrono::milliseconds(ms), [ctx] { return ctx->notified; });
    }
    ctx->waiting = false;
    bool notified = ctx->notified;
    ctx->notified = false;
    if (notifyValue != NULL) *notifyValue = ctx->notify_value;
    return notified;
}

void FlintAPI::Thread::notify(ThreadHandle handle, uint32_t notifyValue)
{
    ThreadCtx *ctx = ctx_of(handle);
    if (ctx == NULL) return;
    {
        std::lock_guard<std::mutex> lock(ctx->mutex);
        ctx->notify_value = notifyValue;
        ctx->notified = true;
    }
    ctx->cv.notify_all();
}

bool FlintAPI::Thread::isRunnable(ThreadHandle handle)
{
    ThreadCtx *ctx = ctx_of(handle);
    if (ctx == NULL) return false;
    return ctx->running && !ctx->waiting;
}

void FlintAPI::Thread::pause(void)
{
    SwitchToThread();
}
