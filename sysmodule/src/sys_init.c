#include <ctru_internal.h>
#include <3ds/os.h>
#include <3ds/env.h>
#include <3ds/allocator/mappable.h>
#include <3ds/synchronization.h>
#include <sys/lock.h>
#include <string.h>
#include <stdint.h>

void (*__system_retAddr)(void) = NULL;
char *fake_heap_start = NULL;
char *fake_heap_end   = NULL;

u32 __stacksize__ = 0x4000; // 16 KiB stack
u32 __ctru_heap = 0;
u32 __ctru_heap_size = 0;
u32 __ctru_linear_heap = 0;
u32 __ctru_linear_heap_size = 0;

Result __sync_init(void);
Result __sync_fini(void);
void envDestroyHandles(void);

void initThreadVars(struct Thread_tag *thread) {
    ThreadVars *tv = getThreadVars();
    tv->magic = THREADVARS_MAGIC;
    tv->reent = thread != NULL ? &thread->reent : _impure_ptr;
    tv->thread_ptr = thread;
    tv->tls_tp = (u8 *)((uintptr_t)(thread != NULL ? (u8 *)thread->stacktop : __tls_start) - 8u);
    tv->srv_blocking_policy = false;
    // Initialize ARM11 VFP11 FPSCR (default NaN, flush-to-zero, round-to-nearest)
    __builtin_arm_set_fpscr(BIT(25) | BIT(24) | (0u << 22));
}

void __system_initSyscalls(void) {
    initThreadVars(NULL);
    u32 tls_size = (u32)(__tdata_lma_end - __tdata_lma);
    if (tls_size) {
        size_t start = alignTo((size_t)__tls_start, __tdata_align);
        memcpy((void *)start, __tdata_lma, tls_size);
    }
}

void __system_allocateHeaps(void) {
    u32 tmp = 0;
#ifdef HZ26_LOADER_APP
    // Loaders run in normal Application memory (64MB/80MB) with Top-Screen console UI:
    // allocate 1 MiB heap + 4 MiB linear heap for gfxInitDefault()/consoleInit().
    __ctru_heap_size = 0x100000;
    __ctru_linear_heap_size = 0x400000;
    svcControlMemory(&__ctru_linear_heap, 0x0, 0x0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR, MEMPERM_READ | MEMPERM_WRITE);
#else
    // Sysmodule stays lean in BASE memory (64 KiB covers 16 KiB stack + 48 KiB heap) for Old 3DS HIMEM safety
    __ctru_heap_size = 0x10000;
#endif
    __ctru_heap = OS_HEAP_AREA_BEGIN;
    svcControlMemory(&tmp, __ctru_heap, 0x0, __ctru_heap_size, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE);

    // CRITICAL: Initialize mappable virtual address allocator so hidInit()/svcMapMemoryBlock succeed!
    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);

    fake_heap_start = (char *)__ctru_heap;
    fake_heap_end   = fake_heap_start + __ctru_heap_size;
}

void __system_initArgv(void) {}
void __appInit(void) {}
void __appExit(void) {}

void __libctru_init(void (*retAddr)(void)) {
    __system_retAddr = envIsHomebrew() ? retAddr : NULL;
    __sync_init();
    __system_initSyscalls();
    __system_allocateHeaps();
    __system_initArgv();
}

void __attribute__((noreturn)) __libctru_exit(int rc) {
    (void)rc;
    u32 tmp = 0;
    if (__ctru_linear_heap_size)
        svcControlMemory(&tmp, __ctru_linear_heap, 0x0, __ctru_linear_heap_size, MEMOP_FREE, 0);
    if (__ctru_heap_size)
        svcControlMemory(&tmp, __ctru_heap, 0x0, __ctru_heap_size, MEMOP_FREE, 0);
    envDestroyHandles();
    __sync_fini();
    if (__system_retAddr)
        __system_retAddr();
    svcExitProcess();
    for (;;) {}
}

extern void __attribute__((noreturn)) __ctru_exit(int rc);

void __attribute__((noreturn)) _exit(int rc) {
    __ctru_exit(rc);
}

void *_sbrk(ptrdiff_t incr) {
    static char *cur = NULL;
    if (!cur) cur = fake_heap_start;
    if (!cur || cur + incr > fake_heap_end) return (void *)-1;
    char *prev = cur;
    cur += incr;
    return prev;
}

void _init(void) {}
void _fini(void) {}

void __libc_lock_init(_LOCK_T *lock) { LightLock_Init(lock); }
void __libc_lock_init_recursive(_LOCK_RECURSIVE_T *lock) { RecursiveLock_Init(lock); }
void __libc_lock_close(_LOCK_T *lock) { (void)lock; }
void __libc_lock_close_recursive(_LOCK_RECURSIVE_T *lock) { (void)lock; }
void __libc_lock_acquire(_LOCK_T *lock) { LightLock_Lock(lock); }
void __libc_lock_acquire_recursive(_LOCK_RECURSIVE_T *lock) { RecursiveLock_Lock(lock); }
int  __libc_lock_try_acquire(_LOCK_T *lock) { return LightLock_TryLock(lock); }
int  __libc_lock_try_acquire_recursive(_LOCK_RECURSIVE_T *lock) { return RecursiveLock_TryLock(lock); }
void __libc_lock_release(_LOCK_T *lock) { LightLock_Unlock(lock); }
void __libc_lock_release_recursive(_LOCK_RECURSIVE_T *lock) { RecursiveLock_Unlock(lock); }

#ifdef HZ26_LOADER_APP
static u32 s_linear_off = 0;
static int s_linear_allocs = 0;

void *linearAlloc(size_t size) {
    u32 aligned = (u32)((size + 15u) & ~15u);
    if (aligned == 0) aligned = 16u;
    if (!__ctru_linear_heap || s_linear_off + aligned > __ctru_linear_heap_size) {
        return NULL;
    }
    u32 addr = __ctru_linear_heap + s_linear_off;
    s_linear_off += aligned;
    s_linear_allocs++;
    return (void *)addr;
}

void linearFree(void *mem) {
    if (mem && s_linear_allocs > 0) {
        s_linear_allocs--;
        if (s_linear_allocs == 0) {
            s_linear_off = 0;
        }
    }
}

void *vramAlloc(size_t size) {
    (void)size;
    return NULL;
}

void vramFree(void *mem) {
    (void)mem;
}
#endif
