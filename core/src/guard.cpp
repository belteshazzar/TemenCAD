/*
 * The guard between the script engine and the geometry kernel: memory and stopping.
 *
 * Memory. A build has one limit (temen_set_memory_limit) for what the engine holds and what Manifold's
 * meshes hold. Manifold's mesh buffers are counted as they are allocated (manifold_alloc.h); the engine's
 * own heap limit is kept at what the geometry leaves of the limit, so neither can take the other's share.
 * A geometry allocation the limit refuses, or that the system refuses, throws std::bad_alloc inside
 * Manifold, which unwinds its own work and is caught here, before it can reach the engine's frames:
 * every native of the __cad namespace runs through temen_guarded_native, and the host's own calls
 * into Manifold (settling and collecting parts, section cuts) through the guards below. The run then
 * ends with a build error instead of a crash, natively and under wasm alike.
 *
 * Stopping. temen_interrupt may be called from any thread while a build runs: it stops the script at its
 * next instruction (js_vm_interrupt) and a boolean evaluation in progress at its next sub-boolean
 * (Manifold's ExecutionContext, attached when shapes settle).
 */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <new>
#include <stdexcept>


extern "C" {
#include "host.h"
#include "manifold/manifoldc.h"
}
#include "manifold/manifold.h"

/* ------------------------------------------------------------ geometry memory */

/* Bytes Manifold's mesh buffers hold, every core of the process together. */
static std::atomic<int64_t> geometry_held{0};
/* The core whose build is running on this thread: its limit applies to what this thread allocates. */
static thread_local TemenCore *active_core = nullptr;

static size_t geometry_bytes() {
    int64_t n = geometry_held.load(std::memory_order_relaxed);
    return n > 0 ? (size_t)n : 0;
}

/* Each block carries its size in a header (16 bytes, so what follows keeps malloc's alignment): asking the
 * system allocator for a block's size on every free cost more than the counting itself. Every block
 * here is allocated and freed through these two (manifold_alloc.h), never by the system's own free. */
static constexpr size_t HEADER = 16;

extern "C" void *temen_geometry_alloc(size_t n) {
    TemenCore *core = active_core;
    if (core && core->memory_limit) {
        size_t used = geometry_bytes() + js_vm_held_bytes(core->vm);
        if (used >= core->memory_limit || n > core->memory_limit - used) {
            core->memory_exceeded = true;
            throw std::bad_alloc();
        }
    }
    char *p = n <= SIZE_MAX - HEADER ? static_cast<char *>(std::malloc(n + HEADER)) : nullptr;
    if (!p) {
        if (core) core->memory_exceeded = true;
        throw std::bad_alloc();
    }
    std::memcpy(p, &n, sizeof n);
    geometry_held.fetch_add((int64_t)(n + HEADER), std::memory_order_relaxed);
    return p + HEADER;
}

extern "C" void temen_geometry_free(void *ptr) {
    if (!ptr) return;
    char *p = static_cast<char *>(ptr) - HEADER;
    size_t n;
    std::memcpy(&n, p, sizeof n);
    geometry_held.fetch_sub((int64_t)(n + HEADER), std::memory_order_relaxed);
    std::free(p);
}

extern "C" size_t temen_geometry_held(void) { return geometry_bytes(); }

/* The engine's share: what the geometry leaves of the limit (1 byte when it leaves nothing: 0 would lift it). */
extern "C" void temen_guard_sync_limit(TemenCore *core) {
    if (!core->memory_limit) { js_vm_set_heap_limit(core->vm, 0); return; }
    size_t g = geometry_bytes();
    js_vm_set_heap_limit(core->vm, g < core->memory_limit ? core->memory_limit - g : 1);
}

/* ------------------------------------------------------------ stopping */

struct TemenGuard {
    std::mutex lock;                     /* ctx is replaced per run while another thread may cancel it */
    ManifoldExecutionContext *ctx = nullptr;
    std::atomic<bool> stop{false};
};

static TemenGuard *guard_of(TemenCore *core) { return static_cast<TemenGuard *>(core->guard); }

extern "C" bool temen_guard_init(TemenCore *core) {
    core->guard = new (std::nothrow) TemenGuard();
    return core->guard != nullptr;
}

extern "C" void temen_guard_free(TemenCore *core) {
    TemenGuard *g = guard_of(core);
    if (!g) return;
    if (g->ctx) manifold_delete_execution_context(g->ctx);
    delete g;
    core->guard = nullptr;
}

/* A run begins: a fresh cancellation context (a cancelled one stays cancelled), no stop, no memory error. */
extern "C" bool temen_guard_begin(TemenCore *core) {
    TemenGuard *g = guard_of(core);
    core->memory_exceeded = false;
    void *mem = std::malloc(manifold_execution_context_size());
    ManifoldExecutionContext *fresh = mem ? manifold_execution_context(mem) : nullptr;
    {
        std::lock_guard<std::mutex> hold(g->lock);
        if (g->ctx) manifold_delete_execution_context(g->ctx);
        g->ctx = fresh;
        g->stop.store(false);
    }
    js_vm_clear_interrupt(core->vm);
    active_core = core;
    temen_guard_sync_limit(core);
    return fresh != nullptr;
}

extern "C" void temen_guard_end(TemenCore *core) {
    if (active_core == core) active_core = nullptr;
    /* a stopped run leaves its promise reactions queued (the engine stops dequeuing once interrupted):
     * dropped, or the next run would run them and report their rejections as its own */
    if (js_vm_interrupted(core->vm) && core->ctx) js_discard_jobs(core->ctx);
    js_vm_clear_interrupt(core->vm);
}

extern "C" bool temen_guard_stopped(TemenCore *core) { return guard_of(core)->stop.load(); }

/* The context booleans are evaluated under while a run is in progress (NULL outside one, or if it could
 * not be made: then a boolean in progress runs to its end before the stop is seen). */
extern "C" ManifoldExecutionContext *temen_guard_context(TemenCore *core) { return guard_of(core)->ctx; }

/* Attaches CTX to the shape in place. The C binding's manifold_with_context makes a new object, and the
 * natives hold the shape's pointer across the settle that attaches it; assigning the attached copy back
 * keeps the pointer, and the use counts Manifold flattens booleans by are the same once the copy is gone.
 * A ManifoldManifold is a manifold::Manifold, as the binding's own conversions (bindings/c/conv.cpp) cast it. */
extern "C" void temen_attach_context(ManifoldManifold *m, ManifoldExecutionContext *ctx) {
    manifold::Manifold *mm = reinterpret_cast<manifold::Manifold *>(m);
    *mm = mm->WithContext(*reinterpret_cast<manifold::ExecutionContext *>(ctx));
}

extern "C" void temen_interrupt(TemenCore *core) {
    if (!core) return;
    TemenGuard *g = guard_of(core);
    g->stop.store(true);
    js_vm_interrupt(core->vm);
    std::lock_guard<std::mutex> hold(g->lock);
    if (g->ctx) manifold_execution_context_cancel(g->ctx);
}

/* ------------------------------------------------------------ the guards */

/* The kernel failed: end the run (the engine's interrupt, which the script cannot catch) with the reason
 * kept for temen_run to report, and give the native a value to throw. */
static bool kernel_failed(TemenCore *core, JsValue *result, bool memory, const char *what) {
    if (memory) core->memory_exceeded = true;
    else if (!core->kernel_error[0]) std::snprintf(core->kernel_error, sizeof core->kernel_error, "geometry kernel error: %s", what);
    js_vm_interrupt(core->vm);
    *result = temen_range_error(core, memory ? "out of memory" : core->kernel_error);
    return false;
}

extern "C" bool temen_guarded_native(JsContext *ctx, JsValue this_val, const JsValue *args, int argc, JsValue *result) {
    const TemenNativeEntry *e = static_cast<const TemenNativeEntry *>(js_native_userdata(ctx));
    TemenCore *core = static_cast<TemenCore *>(js_context_userdata(ctx));
    TemenCore *outer = active_core;
    active_core = core;
    bool ok;
    try {
        ok = e->fn(ctx, this_val, args, argc, result);
    } catch (const std::bad_alloc &) {
        ok = kernel_failed(core, result, true, nullptr);
    } catch (const std::length_error &) {
        ok = kernel_failed(core, result, true, nullptr);
    } catch (const std::exception &x) {
        ok = kernel_failed(core, result, false, x.what());
    } catch (...) {
        ok = kernel_failed(core, result, false, "unknown exception");
    }
    active_core = outer;
    temen_guard_sync_limit(core);
    return ok;
}

/* FN(ARG) for the host's own calls into Manifold; false if the kernel failed (the reason on the core). */
extern "C" bool temen_guard_call(TemenCore *core, bool (*fn)(TemenCore *, void *), void *arg) {
    TemenCore *outer = active_core;
    active_core = core;
    bool ok;
    try {
        ok = fn(core, arg);
    } catch (const std::bad_alloc &) {
        core->memory_exceeded = true; ok = false;
    } catch (const std::length_error &) {
        core->memory_exceeded = true; ok = false;
    } catch (const std::exception &x) {
        if (!core->kernel_error[0]) std::snprintf(core->kernel_error, sizeof core->kernel_error, "geometry kernel error: %s", x.what());
        ok = false;
    } catch (...) {
        if (!core->kernel_error[0]) std::snprintf(core->kernel_error, sizeof core->kernel_error, "geometry kernel error: unknown exception");
        ok = false;
    }
    active_core = outer;
    temen_guard_sync_limit(core);
    return ok;
}

struct CutArgs { const float *positions; size_t n_verts; const uint32_t *indices; size_t n_tris; int axis; double value; TemenPart *out; int status; };

static bool cut_call(TemenCore *core, void *p) {
    CutArgs *a = static_cast<CutArgs *>(p);
    a->status = temen_cut_mesh_unguarded(core, a->positions, a->n_verts, a->indices, a->n_tris, a->axis, a->value, a->out);
    return true;
}

extern "C" int temen_cut_mesh(TemenCore *core, const float *positions, size_t n_verts, const uint32_t *indices, size_t n_tris,
                              int axis, double value, TemenPart *out) {
    CutArgs a = { positions, n_verts, indices, n_tris, axis, value, out, 2 };
    core->kernel_error[0] = '\0';
    if (temen_guard_call(core, cut_call, &a)) return a.status;
    temen_note_error(core, core->kernel_error[0] ? core->kernel_error : "out of memory");
    std::memset(out, 0, sizeof *out);
    return 2;
}
