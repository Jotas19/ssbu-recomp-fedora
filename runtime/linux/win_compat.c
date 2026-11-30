/* Win32 subset on Linux for the runtime (see windows.h in this folder for what is covered and why). */
#define _GNU_SOURCE
#include "windows.h"
#undef fopen
#undef remove
#undef rename
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <link.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <ucontext.h>
#include <execinfo.h>
#include <pwd.h>
#include <locale.h>
#include <linux/futex.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/sendfile.h>
#include <sys/uio.h>
#include <sys/ioctl.h>
#include <linux/userfaultfd.h>
#include <linux/fs.h>

/* ================================================================ errors */
static __thread DWORD t_last_error;
DWORD GetLastError(void) { return t_last_error; }
void SetLastError(DWORD e) { t_last_error = e; }
static DWORD err_of_errno(int e) {
    switch (e) {
    case 0: return ERROR_SUCCESS;
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_ALREADY_EXISTS;
    case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
    case ENOSPC: return ERROR_DISK_FULL;
    case EBADF: return ERROR_INVALID_HANDLE;
    case ETIMEDOUT: return ERROR_TIMEOUT;
    default: return ERROR_INVALID_PARAMETER;
    }
}
static BOOL fail_errno(void) { t_last_error = err_of_errno(errno); return FALSE; }

/* ================================================================ futex helpers */
static int futex_wait(volatile int *addr, int val, const struct timespec *rel) {
    return (int)syscall(SYS_futex, addr, FUTEX_WAIT_PRIVATE, val, rel, NULL, 0);
}
static void futex_wake(volatile int *addr, int n) { syscall(SYS_futex, addr, FUTEX_WAKE_PRIVATE, n, NULL, NULL, 0); }
static struct timespec ms_to_ts(DWORD ms) { struct timespec t = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L }; return t; }
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static struct timespec abs_deadline(DWORD ms) {                      /* CLOCK_MONOTONIC absolute time ms from now */
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
    return t;
}

/* ================================================================ critical sections */
DWORD GetCurrentThreadId(void) { return (DWORD)syscall(SYS_gettid); }

/* ================================================================ wait records (see windows.h: the freeze watchdog reads them) */
#define HW_MAX 256
typedef struct {
    volatile DWORD tid;
    volatile int what;            /* HOST_WAIT_* ; 0 = not waiting */
    volatile int kind;            /* KObj kind */
    volatile int ms;
    volatile const void *obj;
    volatile void *pc;
    volatile uint64_t since_ns;   /* mono_ns() when the wait began */
    volatile int signaled, finished;
    volatile DWORD owner;
} HostWait;
static HostWait g_hw[HW_MAX];
static volatile int g_hw_n;
static __thread HostWait *t_hw;
static __thread int t_hw_depth;                          /* nesting: only the outermost wait of a thread is recorded */
/* A record per host thread, taken on that thread's first wait. Called from the wait paths only. */
static HostWait *hw_rec(void) {
    HostWait *r = t_hw;
    if (r) return r;
    int i = __atomic_fetch_add(&g_hw_n, 1, __ATOMIC_RELAXED);
    if (i >= HW_MAX) return NULL;
    r = &g_hw[i];
    r->tid = GetCurrentThreadId();
    t_hw = r;
    return r;
}
/* what: HOST_WAIT_*, kind: KObj kind or 0, obj: the object, ms: the caller's time-out. pc: __builtin_return_address(0)
 * of the public function that waits (not of this helper: pass it in). An inner wait (a wait taken while another one is
 * already recorded, e.g. re-learning a lock the condition variable returned) is not recorded. */
static inline void hw_enter(int what, int kind, const void *obj, const void *pc, int ms) {
    HostWait *r;
    t_hw_depth++;
    if (t_hw_depth > 1) return;
    if (!(r = hw_rec())) return;
    r->kind = kind; r->obj = obj; r->pc = (void *)pc; r->ms = ms;
    __atomic_store_n(&r->since_ns, mono_ns(), __ATOMIC_RELEASE);
    r->what = what;                                /* written last: a reader that sees it sees the rest */
}
static inline void hw_leave(void) {
    HostWait *r;
    if (t_hw_depth > 0) t_hw_depth--;
    if (t_hw_depth || !(r = t_hw)) return;
    r->what = 0;
    __atomic_store_n(&r->since_ns, 0, __ATOMIC_RELEASE);
}
/* the state of the object being waited on, copied while the wait starts (the waiter blocks on it: it cannot be freed by a
 * correct program) so that the report can say "an event that is not signalled" instead of just "an event" */
static inline void hw_obj_flags(int signaled, int finished, DWORD owner) {
    HostWait *r = t_hw;
    if (!r || t_hw_depth != 1) return;
    r->signaled = signaled; r->finished = finished; r->owner = owner;
}
int host_wait_snapshot(HostWaitInfo *out, int max) {
    int n = 0;
    uint64_t now = mono_ns();
    for (int i = 0; i < HW_MAX && n < max; i++) {
        HostWait *r = &g_hw[i];
        uint64_t since = __atomic_load_n(&r->since_ns, __ATOMIC_ACQUIRE);
        int what = r->what;
        if (!since || !what) continue;
        out[n].tid = r->tid; out[n].what = what; out[n].kind = r->kind; out[n].ms = r->ms;
        out[n].obj = r->obj; out[n].pc = r->pc; out[n].waited_ns = now > since ? now - since : 0;
        out[n].signaled = r->signaled; out[n].finished = r->finished; out[n].owner = r->owner;
        n++;
    }
    return n;
}

static void cs_init(CRITICAL_SECTION *cs) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&cs->m, &a);
    pthread_mutexattr_destroy(&a);
    cs->OwningThread = 0; cs->RecursionCount = 0; cs->LockCount = -1; cs->initialized = 1;
}
void InitializeCriticalSection(CRITICAL_SECTION *cs) { cs_init(cs); }
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin) { (void)spin; cs_init(cs); return TRUE; }
BOOL InitializeCriticalSectionEx(CRITICAL_SECTION *cs, DWORD spin, DWORD flags) { (void)spin; (void)flags; cs_init(cs); return TRUE; }
void DeleteCriticalSection(CRITICAL_SECTION *cs) { if (cs->initialized) pthread_mutex_destroy(&cs->m); cs->initialized = 0; }
void EnterCriticalSection(CRITICAL_SECTION *cs) {
    __atomic_add_fetch(&cs->LockCount, 1, __ATOMIC_RELAXED);
    hw_enter(HOST_WAIT_CS, 0, cs, __builtin_return_address(0), INFINITE);
    pthread_mutex_lock(&cs->m);
    hw_leave();
    if (cs->RecursionCount++ == 0) cs->OwningThread = (HANDLE)(uintptr_t)GetCurrentThreadId();
}
BOOL TryEnterCriticalSection(CRITICAL_SECTION *cs) {
    if (pthread_mutex_trylock(&cs->m)) return FALSE;
    __atomic_add_fetch(&cs->LockCount, 1, __ATOMIC_RELAXED);
    if (cs->RecursionCount++ == 0) cs->OwningThread = (HANDLE)(uintptr_t)GetCurrentThreadId();
    return TRUE;
}
void LeaveCriticalSection(CRITICAL_SECTION *cs) {
    if (--cs->RecursionCount == 0) cs->OwningThread = 0;
    __atomic_sub_fetch(&cs->LockCount, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&cs->m);
}

/* ================================================================ SRW locks */
void InitializeSRWLock(SRWLOCK *l) { pthread_rwlock_init(&l->l, NULL); }
void AcquireSRWLockExclusive(SRWLOCK *l) { hw_enter(HOST_WAIT_SRW, 0, l, __builtin_return_address(0), INFINITE); pthread_rwlock_wrlock(&l->l); hw_leave(); }
void ReleaseSRWLockExclusive(SRWLOCK *l) { pthread_rwlock_unlock(&l->l); }
void AcquireSRWLockShared(SRWLOCK *l) { hw_enter(HOST_WAIT_SRW, 0, l, __builtin_return_address(0), INFINITE); pthread_rwlock_rdlock(&l->l); hw_leave(); }
void ReleaseSRWLockShared(SRWLOCK *l) { pthread_rwlock_unlock(&l->l); }
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK *l) { return pthread_rwlock_trywrlock(&l->l) == 0; }
BOOLEAN TryAcquireSRWLockShared(SRWLOCK *l) { return pthread_rwlock_tryrdlock(&l->l) == 0; }

/* ================================================================ condition variables
 * A sequence number and a futex: the waiter reads the sequence while it still holds the lock, releases the lock and
 * sleeps only if no wake changed the sequence since, so no wake-up is lost; spurious returns are allowed (as on Win32). */
void InitializeConditionVariable(CONDITION_VARIABLE *cv) { cv->seq = 0; }
static BOOL cv_sleep(CONDITION_VARIABLE *cv, DWORD ms, void (*unlock)(void *), void (*lock)(void *), void *l, const void *pc) {
    int seq = __atomic_load_n(&cv->seq, __ATOMIC_SEQ_CST);
    struct timespec ts = ms_to_ts(ms);
    uint64_t t0 = ms != INFINITE ? mono_ns() : 0;
    hw_enter(HOST_WAIT_CV, 0, cv, pc, (int)ms);
    unlock(l);
    int r = futex_wait(&cv->seq, seq, ms == INFINITE ? NULL : &ts);
    int e = errno;
    lock(l);
    hw_leave();
    if (r == -1 && e == ETIMEDOUT) { t_last_error = ERROR_TIMEOUT; return FALSE; }
    if (ms != INFINITE && ms == 0) { t_last_error = ERROR_TIMEOUT; return FALSE; }
    (void)t0;
    return TRUE;
}
typedef struct { CRITICAL_SECTION *cs; LONG depth; } CsWait;
static void cs_unlock_all(void *p) {
    CsWait *w = p;
    w->depth = w->cs->RecursionCount;
    for (LONG i = 0; i < w->depth; i++) LeaveCriticalSection(w->cs);
}
static void cs_lock_all(void *p) { CsWait *w = p; for (LONG i = 0; i < w->depth; i++) EnterCriticalSection(w->cs); }
BOOL SleepConditionVariableCS(CONDITION_VARIABLE *cv, CRITICAL_SECTION *cs, DWORD ms) {
    CsWait w = { cs, 0 };
    return cv_sleep(cv, ms, cs_unlock_all, cs_lock_all, &w, __builtin_return_address(0));
}
typedef struct { SRWLOCK *l; int shared; } SrwWait;
static void srw_unlock(void *p) { pthread_rwlock_unlock(&((SrwWait *)p)->l->l); }
static void srw_lock(void *p) { SrwWait *w = p; if (w->shared) pthread_rwlock_rdlock(&w->l->l); else pthread_rwlock_wrlock(&w->l->l); }
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE *cv, SRWLOCK *l, DWORD ms, ULONG flags) {
    SrwWait w = { l, (flags & CONDITION_VARIABLE_LOCKMODE_SHARED) != 0 };
    return cv_sleep(cv, ms, srw_unlock, srw_lock, &w, __builtin_return_address(0));
}
void WakeConditionVariable(CONDITION_VARIABLE *cv) { __atomic_add_fetch(&cv->seq, 1, __ATOMIC_SEQ_CST); futex_wake(&cv->seq, 1); }
void WakeAllConditionVariable(CONDITION_VARIABLE *cv) { __atomic_add_fetch(&cv->seq, 1, __ATOMIC_SEQ_CST); futex_wake(&cv->seq, INT_MAX); }

/* ================================================================ init once */
BOOL InitOnceExecuteOnce(INIT_ONCE *once, PINIT_ONCE_FN fn, PVOID param, LPVOID *context) {
    for (;;) {
        int s = __atomic_load_n(&once->state, __ATOMIC_ACQUIRE);
        if (s == 2) { if (context) *context = once->ctx; return TRUE; }
        if (s == 0 && __atomic_compare_exchange_n(&once->state, &s, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            PVOID ctx = NULL;
            BOOL ok = fn(once, param, &ctx);
            once->ctx = ctx;
            __atomic_store_n(&once->state, ok ? 2 : 0, __ATOMIC_RELEASE);
            futex_wake(&once->state, INT_MAX);
            if (context) *context = ctx;
            return ok;
        }
        if (s == 1) futex_wait(&once->state, 1, NULL);
    }
}

/* ================================================================ kernel objects */
enum { K_THREAD = 0x54485244, K_EVENT, K_SEM, K_MUTEX, K_TIMER, K_FILE, K_MAPPING, K_FIND, K_SNAPSHOT, K_PROCESS };
typedef struct KObj {
    int kind;
    volatile int refs;
    pthread_mutex_t m;
    pthread_cond_t cv;                  /* CLOCK_MONOTONIC */
    /* thread */
    pthread_t thread;
    volatile DWORD tid;
    LPTHREAD_START_ROUTINE fn;
    LPVOID arg;
    int finished, suspended;
    DWORD exit_code;
    /* event / semaphore / mutex */
    int signaled, manual;
    LONG count, maximum;
    DWORD owner, depth;
    /* timer */
    uint64_t due_ns;
    int armed;
    /* file / mapping */
    int fd;
    int append;
    uint64_t map_size;
    /* find */
    DIR *dir;
    char dir_path[PATH_MAX];
    char pattern[256];
} KObj;

static KObj g_pseudo_thread, g_pseudo_process;
#define PSEUDO_THREAD ((HANDLE)(intptr_t)-2)
#define PSEUDO_PROCESS ((HANDLE)(intptr_t)-1)

/* the kind of object a wait is on, for the freeze watchdog's report (windows.h: HostWaitInfo) */
const char *host_wait_kind_name(int kind) {
    switch (kind) {
    case K_THREAD: return "thread";
    case K_EVENT: return "event";
    case K_SEM: return "semaphore";
    case K_MUTEX: return "mutex";
    case K_TIMER: return "timer";
    case K_FILE: return "file";
    case K_MAPPING: return "mapping";
    case K_FIND: return "find";
    case K_SNAPSHOT: return "snapshot";
    case K_PROCESS: return "process";
    default: return kind ? "object" : "-";
    }
}

static KObj *kobj_new(int kind) {
    KObj *o = calloc(1, sizeof *o);
    o->kind = kind;
    o->refs = 1;
    o->fd = -1;
    pthread_mutex_init(&o->m, NULL);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&o->cv, &ca);
    pthread_condattr_destroy(&ca);
    return o;
}
static KObj *kobj(HANDLE h, int kind) {
    if (!h || h == INVALID_HANDLE_VALUE || h == PSEUDO_THREAD || h == PSEUDO_PROCESS) return NULL;
    KObj *o = (KObj *)h;
    if (kind && o->kind != kind) return NULL;
    return o;
}
static void kobj_release(KObj *o) {
    if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL) > 0) return;
    if (o->kind == K_FILE || o->kind == K_MAPPING) { if (o->fd >= 0) close(o->fd); }
    if (o->kind == K_FIND && o->dir) closedir(o->dir);
    if (o->kind == K_THREAD && !o->finished) return;          /* the thread still runs and holds its object: leaked on purpose */
    if (o->kind == K_THREAD) pthread_detach(o->thread);
    pthread_mutex_destroy(&o->m);
    pthread_cond_destroy(&o->cv);
    free(o);
}
BOOL CloseHandle(HANDLE h) {
    if (h == PSEUDO_THREAD || h == PSEUDO_PROCESS) return TRUE;
    KObj *o = kobj(h, 0);
    if (!o) { t_last_error = ERROR_INVALID_HANDLE; return FALSE; }
    kobj_release(o);
    return TRUE;
}
BOOL DuplicateHandle(HANDLE sp, HANDLE h, HANDLE tp, HANDLE *out, DWORD access, BOOL inherit, DWORD options) {
    (void)sp; (void)tp; (void)access; (void)inherit; (void)options;
    if (h == PSEUDO_THREAD) {                                   /* a real handle of the calling thread */
        KObj *o = kobj_new(K_THREAD);
        o->thread = pthread_self();
        o->tid = GetCurrentThreadId();
        o->refs = 2;                                             /* never freed: not joinable through this handle */
        *out = o;
        return TRUE;
    }
    KObj *o = kobj(h, 0);
    if (!o) return FALSE;
    __atomic_add_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
    *out = h;
    return TRUE;
}

/* the object can be taken now: a thread that ended, a set event, a semaphore with count, a free mutex, an expired timer */
static int kobj_ready_take(KObj *o) {
    switch (o->kind) {
    case K_THREAD: return o->finished;
    case K_EVENT: if (!o->signaled) return 0; if (!o->manual) o->signaled = 0; return 1;
    case K_SEM: if (o->count <= 0) return 0; o->count--; return 1;
    case K_MUTEX: { DWORD me = GetCurrentThreadId(); if (o->depth && o->owner != me) return 0; o->owner = me; o->depth++; return 1; }
    case K_TIMER: if (!o->armed) return 0; if (mono_ns() < o->due_ns) return 0; o->armed = 0; return 1;
    default: return 1;
    }
}
static DWORD wait_one(KObj *o, DWORD ms, const void *pc) {
    DWORD r = WAIT_OBJECT_0;
    hw_enter(HOST_WAIT_OBJECT, o->kind, o, pc, (int)ms);
    hw_obj_flags(o->signaled, o->finished, o->owner);
    if (o->kind == K_TIMER) {                                    /* sleep until the due time, then take */
        pthread_mutex_lock(&o->m);
        uint64_t due = o->due_ns;
        int armed = o->armed;
        pthread_mutex_unlock(&o->m);
        if (!armed) { if (ms == INFINITE) { for (;;) pause(); } }
        uint64_t now = mono_ns();
        if (armed && due > now) {
            if (ms != INFINITE && (uint64_t)ms * 1000000ull < due - now) { struct timespec t = ms_to_ts(ms); nanosleep(&t, NULL); r = WAIT_TIMEOUT; goto out; }
            struct timespec t = { (time_t)(due / 1000000000ull), (long)(due % 1000000000ull) };
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
        }
        pthread_mutex_lock(&o->m);
        o->armed = 0;
        pthread_mutex_unlock(&o->m);
        r = WAIT_OBJECT_0;
        goto out;
    }
    if (o->kind == K_THREAD && o->tid == GetCurrentThreadId() && !o->finished) { r = WAIT_TIMEOUT; goto out; }
    struct timespec dl = abs_deadline(ms == INFINITE ? 0 : ms);
    pthread_mutex_lock(&o->m);
    while (!kobj_ready_take(o)) {
        if (ms == 0) { r = WAIT_TIMEOUT; break; }
        if (ms == INFINITE) pthread_cond_wait(&o->cv, &o->m);
        else if (pthread_cond_timedwait(&o->cv, &o->m, &dl) == ETIMEDOUT) { if (!kobj_ready_take(o)) r = WAIT_TIMEOUT; break; }
    }
    pthread_mutex_unlock(&o->m);
out:
    hw_leave();
    return r;
}
DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    KObj *o = kobj(h, 0);
    if (!o) { t_last_error = ERROR_INVALID_HANDLE; return WAIT_FAILED; }
    return wait_one(o, ms, __builtin_return_address(0));
}
DWORD WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable) {
    KObj *o;
    (void)alertable;
    o = kobj(h, 0);
    if (!o) { t_last_error = ERROR_INVALID_HANDLE; return WAIT_FAILED; }
    return wait_one(o, ms, __builtin_return_address(0));
}
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL all, DWORD ms) {
    uint64_t end = ms == INFINITE ? UINT64_MAX : mono_ns() + (uint64_t)ms * 1000000ull;
    if (all) {                                                   /* the runtime only waits for all of a set of threads */
        for (DWORD i = 0; i < n; i++) {
            uint64_t now = mono_ns();
            DWORD left = end == UINT64_MAX ? INFINITE : now >= end ? 0 : (DWORD)((end - now) / 1000000ull);
            if (WaitForSingleObject(hs[i], left) != WAIT_OBJECT_0) return WAIT_TIMEOUT;
        }
        return WAIT_OBJECT_0;
    }
    for (;;) {
        for (DWORD i = 0; i < n; i++) if (WaitForSingleObject(hs[i], 0) == WAIT_OBJECT_0) return WAIT_OBJECT_0 + i;
        if (mono_ns() >= end) return WAIT_TIMEOUT;
        struct timespec t = { 0, 500000 };
        nanosleep(&t, NULL);
    }
}

/* ---- events, semaphores, mutexes, timers */
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name) {
    (void)sa; (void)name;
    KObj *o = kobj_new(K_EVENT);
    o->manual = manual; o->signaled = initial;
    return o;
}
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCWSTR name) { (void)name; return CreateEventA(sa, manual, initial, NULL); }
BOOL SetEvent(HANDLE h) {
    KObj *o = kobj(h, K_EVENT);
    if (!o) return FALSE;
    pthread_mutex_lock(&o->m);
    o->signaled = 1;
    if (o->manual) pthread_cond_broadcast(&o->cv); else pthread_cond_signal(&o->cv);
    pthread_mutex_unlock(&o->m);
    return TRUE;
}
BOOL ResetEvent(HANDLE h) {
    KObj *o = kobj(h, K_EVENT);
    if (!o) return FALSE;
    pthread_mutex_lock(&o->m);
    o->signaled = 0;
    pthread_mutex_unlock(&o->m);
    return TRUE;
}
HANDLE CreateSemaphoreA(LPSECURITY_ATTRIBUTES sa, LONG initial, LONG maximum, LPCSTR name) {
    (void)sa; (void)name;
    KObj *o = kobj_new(K_SEM);
    o->count = initial; o->maximum = maximum;
    return o;
}
BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *prev) {
    KObj *o = kobj(h, K_SEM);
    if (!o) return FALSE;
    pthread_mutex_lock(&o->m);
    if (prev) *prev = o->count;
    if (o->count + n > o->maximum) { pthread_mutex_unlock(&o->m); return FALSE; }
    o->count += n;
    pthread_cond_broadcast(&o->cv);
    pthread_mutex_unlock(&o->m);
    return TRUE;
}
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL owned, LPCSTR name) {
    (void)sa; (void)name;                                        /* named: in-process only (one game per user is the use) */
    KObj *o = kobj_new(K_MUTEX);
    if (owned) { o->owner = GetCurrentThreadId(); o->depth = 1; }
    t_last_error = 0;
    return o;
}
BOOL ReleaseMutex(HANDLE h) {
    KObj *o = kobj(h, K_MUTEX);
    if (!o) return FALSE;
    pthread_mutex_lock(&o->m);
    BOOL ok = o->depth && o->owner == GetCurrentThreadId();
    if (ok && --o->depth == 0) { o->owner = 0; pthread_cond_broadcast(&o->cv); }
    pthread_mutex_unlock(&o->m);
    return ok;
}
HANDLE CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES sa, LPCWSTR name, DWORD flags, DWORD access) { (void)sa; (void)name; (void)flags; (void)access; return kobj_new(K_TIMER); }
HANDLE CreateWaitableTimerA(LPSECURITY_ATTRIBUTES sa, BOOL manual, LPCSTR name) { (void)sa; (void)manual; (void)name; return kobj_new(K_TIMER); }
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period, void *fn, LPVOID arg, BOOL resume) {
    (void)period; (void)fn; (void)arg; (void)resume;
    KObj *o = kobj(h, K_TIMER);
    if (!o) return FALSE;
    uint64_t now = mono_ns(), when;
    if (due->QuadPart < 0) when = now + (uint64_t)(-due->QuadPart) * 100ull;        /* relative, 100 ns units */
    else {                                                                            /* absolute FILETIME (UTC) */
        struct timespec rt; clock_gettime(CLOCK_REALTIME, &rt);
        int64_t ft_now = ((int64_t)rt.tv_sec * 10000000ll + rt.tv_nsec / 100) + 116444736000000000ll;
        int64_t d = due->QuadPart - ft_now;
        when = d > 0 ? now + (uint64_t)d * 100ull : now;
    }
    pthread_mutex_lock(&o->m);
    o->due_ns = when; o->armed = 1;
    pthread_mutex_unlock(&o->m);
    return TRUE;
}

/* ---- threads */
static __thread KObj *t_self;
static void *thread_start(void *p) {
    KObj *o = p;
    t_self = o;
    o->tid = GetCurrentThreadId();
    pthread_mutex_lock(&o->m);
    pthread_cond_broadcast(&o->cv);                              /* CreateThread waits for the thread id */
    while (o->suspended) pthread_cond_wait(&o->cv, &o->m);
    pthread_mutex_unlock(&o->m);
    DWORD code = o->fn(o->arg);
    pthread_mutex_lock(&o->m);
    o->exit_code = code;
    o->finished = 1;
    pthread_cond_broadcast(&o->cv);
    pthread_mutex_unlock(&o->m);
    kobj_release(o);                                             /* the thread's own reference */
    return NULL;
}
HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid) {
    (void)sa;
    KObj *o = kobj_new(K_THREAD);
    o->fn = fn; o->arg = arg;
    o->suspended = (flags & CREATE_SUSPENDED) != 0;
    o->refs = 2;                                                 /* the handle and the running thread */
    o->exit_code = STILL_ACTIVE;
    pthread_attr_t a;
    pthread_attr_init(&a);
    size_t sz = stack ? stack : (size_t)8 << 20;                 /* Win32 default reserve is 1 MB; the runtime's lifted code wants deep stacks */
    if (sz < ((size_t)8 << 20)) sz = (size_t)8 << 20;
    pthread_attr_setstacksize(&a, (sz + 0xffff) & ~(size_t)0xffff);
    int r = pthread_create(&o->thread, &a, thread_start, o);
    pthread_attr_destroy(&a);
    if (r) { free(o); errno = r; fail_errno(); return NULL; }
    pthread_mutex_lock(&o->m);
    while (!o->tid) pthread_cond_wait(&o->cv, &o->m);
    pthread_mutex_unlock(&o->m);
    if (tid) *tid = o->tid;
    return o;
}
DWORD ResumeThread(HANDLE h) {
    KObj *o = kobj(h, K_THREAD);
    if (!o) return (DWORD)-1;
    pthread_mutex_lock(&o->m);
    DWORD prev = (DWORD)o->suspended;
    o->suspended = 0;
    pthread_cond_broadcast(&o->cv);
    pthread_mutex_unlock(&o->m);
    return prev;
}
DWORD SuspendThread(HANDLE h) { (void)h; t_last_error = ERROR_ACCESS_DENIED; return (DWORD)-1; }   /* sampling profilers / freeze stacks: not on Linux */
BOOL GetExitCodeThread(HANDLE h, LPDWORD code) {
    KObj *o = kobj(h, K_THREAD);
    if (!o) return FALSE;
    pthread_mutex_lock(&o->m);
    *code = o->finished ? o->exit_code : STILL_ACTIVE;
    pthread_mutex_unlock(&o->m);
    return TRUE;
}
BOOL TerminateThread(HANDLE h, DWORD code) { (void)h; (void)code; return FALSE; }
void ExitThread(DWORD code) {
    KObj *o = t_self;
    if (o) {
        pthread_mutex_lock(&o->m);
        o->exit_code = code; o->finished = 1;
        pthread_cond_broadcast(&o->cv);
        pthread_mutex_unlock(&o->m);
        kobj_release(o);
    }
    pthread_exit(NULL);
}
HANDLE GetCurrentThread(void) { return PSEUDO_THREAD; }
HANDLE GetCurrentProcess(void) { return PSEUDO_PROCESS; }
DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
DWORD GetThreadId(HANDLE h) {
    if (h == PSEUDO_THREAD) return GetCurrentThreadId();
    KObj *o = kobj(h, K_THREAD);
    return o ? o->tid : 0;
}
DWORD GetCurrentProcessorNumber(void) { int c = sched_getcpu(); return c < 0 ? 0 : (DWORD)c; }
static pid_t tid_of(HANDLE h) { return h == PSEUDO_THREAD || !h ? (pid_t)GetCurrentThreadId() : (pid_t)GetThreadId(h); }
/* Win32 priorities -> nice values of the thread (Linux schedules threads as tasks: setpriority on the tid). Raising
 * above normal needs CAP_SYS_NICE or an RLIMIT_NICE: refused silently otherwise, the order of the rest is kept. */
BOOL SetThreadPriority(HANDLE h, int prio) {
    int nice_v = prio >= THREAD_PRIORITY_TIME_CRITICAL ? -10 : prio >= 2 ? -5 : prio == 1 ? -2 : prio == 0 ? 0 : prio == -1 ? 2 : prio == -2 ? 5 : 10;
    pid_t t = tid_of(h);
    if (!t) return FALSE;
    if (setpriority(PRIO_PROCESS, (id_t)t, nice_v) && nice_v < 0) setpriority(PRIO_PROCESS, (id_t)t, 0);
    return TRUE;
}
int GetThreadPriority(HANDLE h) {
    errno = 0;
    int n = getpriority(PRIO_PROCESS, (id_t)tid_of(h));
    if (errno) return THREAD_PRIORITY_NORMAL;
    return n <= -10 ? THREAD_PRIORITY_TIME_CRITICAL : n <= -5 ? 2 : n < 0 ? 1 : n == 0 ? 0 : n <= 2 ? -1 : n <= 5 ? -2 : THREAD_PRIORITY_IDLE;
}
BOOL SetThreadPriorityBoost(HANDLE h, BOOL disable) { (void)h; (void)disable; return TRUE; }
DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask) {
    cpu_set_t s, old;
    pid_t t = tid_of(h);
    CPU_ZERO(&old);
    sched_getaffinity(t, sizeof old, &old);
    CPU_ZERO(&s);
    for (int i = 0; i < 64; i++) if (mask >> i & 1) CPU_SET(i, &s);
    if (sched_setaffinity(t, sizeof s, &s)) return 0;
    DWORD_PTR prev = 0;
    for (int i = 0; i < 64; i++) if (CPU_ISSET(i, &old)) prev |= (DWORD_PTR)1 << i;
    return prev ? prev : 1;
}
BOOL GetProcessAffinityMask(HANDLE h, PDWORD_PTR proc, PDWORD_PTR sys) {
    (void)h;
    cpu_set_t s;
    CPU_ZERO(&s);
    sched_getaffinity(0, sizeof s, &s);
    DWORD_PTR m = 0;
    for (int i = 0; i < 64; i++) if (CPU_ISSET(i, &s)) m |= (DWORD_PTR)1 << i;
    if (proc) *proc = m;
    if (sys) { long n = sysconf(_SC_NPROCESSORS_CONF); *sys = n >= 64 ? ~(DWORD_PTR)0 : (((DWORD_PTR)1 << n) - 1); }
    return TRUE;
}
void win_set_thread_name(const char *name) {
    char n[16];
    snprintf(n, sizeof n, "%s", name);
    pthread_setname_np(pthread_self(), n);
}
HRESULT SetThreadDescription(HANDLE h, LPCWSTR name) {
    char n[16];
    int i = 0;
    for (; name && name[i] && i < 15; i++) n[i] = name[i] < 0x80 ? (char)name[i] : '?';
    n[i] = 0;
    if (h == PSEUDO_THREAD) pthread_setname_np(pthread_self(), n);
    else { KObj *o = kobj(h, K_THREAD); if (o) pthread_setname_np(o->thread, n); }
    return S_OK;
}
static void ns_to_ft(uint64_t ns100, LPFILETIME ft) { if (ft) { ft->dwLowDateTime = (DWORD)ns100; ft->dwHighDateTime = (DWORD)(ns100 >> 32); } }
BOOL GetThreadTimes(HANDLE h, LPFILETIME create, LPFILETIME exit_, LPFILETIME kernel, LPFILETIME user) {
    clockid_t cid;
    pthread_t pt;
    if (h == PSEUDO_THREAD) pt = pthread_self();
    else { KObj *o = kobj(h, K_THREAD); if (!o || o->finished) return FALSE; pt = o->thread; }
    if (pthread_getcpuclockid(pt, &cid)) return FALSE;
    struct timespec t;
    if (clock_gettime(cid, &t)) return FALSE;
    ns_to_ft(0, create); ns_to_ft(0, exit_); ns_to_ft(0, kernel);
    ns_to_ft(((uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec) / 100, user);
    return TRUE;
}
BOOL GetProcessTimes(HANDLE h, LPFILETIME create, LPFILETIME exit_, LPFILETIME kernel, LPFILETIME user) {
    (void)h;
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    ns_to_ft(0, create); ns_to_ft(0, exit_);
    ns_to_ft(((uint64_t)ru.ru_stime.tv_sec * 1000000ull + (uint64_t)ru.ru_stime.tv_usec) * 10ull, kernel);
    ns_to_ft(((uint64_t)ru.ru_utime.tv_sec * 1000000ull + (uint64_t)ru.ru_utime.tv_usec) * 10ull, user);
    return TRUE;
}
BOOL GetSystemTimes(LPFILETIME idle, LPFILETIME kernel, LPFILETIME user) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return FALSE;
    unsigned long long u = 0, n = 0, s = 0, id = 0, io = 0, irq = 0, sirq = 0;
    int ok = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &id, &io, &irq, &sirq) >= 4;
    fclose(f);
    if (!ok) return FALSE;
    long hz = sysconf(_SC_CLK_TCK);
    uint64_t k = 10000000ull / (uint64_t)(hz > 0 ? hz : 100);
    ns_to_ft((id + io) * k, idle);
    ns_to_ft((s + irq + sirq + id + io) * k, kernel);                /* Win32 counts idle time inside kernel time */
    ns_to_ft((u + n) * k, user);
    return TRUE;
}
void Sleep(DWORD ms) {
    if (ms == INFINITE) { hw_enter(HOST_WAIT_SLEEP, 0, NULL, __builtin_return_address(0), (int)ms); for (;;) pause(); }
    if (!ms) { sched_yield(); return; }
    struct timespec t = ms_to_ts(ms);
    hw_enter(HOST_WAIT_SLEEP, 0, NULL, __builtin_return_address(0), (int)ms);
    while (nanosleep(&t, &t) == -1 && errno == EINTR) {}
    hw_leave();
}
DWORD SleepEx(DWORD ms, BOOL alertable) { (void)alertable; Sleep(ms); return 0; }
BOOL SwitchToThread(void) { sched_yield(); return TRUE; }
void ExitProcess(UINT code) { fflush(stdout); fflush(stderr); _exit((int)code); }
BOOL TerminateProcess(HANDLE h, UINT code) { if (h == PSEUDO_PROCESS || !h) ExitProcess(code); return FALSE; }
BOOL GetThreadContext(HANDLE h, CONTEXT *c) { (void)h; (void)c; return FALSE; }
BOOL SetThreadContext(HANDLE h, const CONTEXT *c) { (void)h; (void)c; return FALSE; }
__attribute__((noinline)) void RtlCaptureContext(CONTEXT *c) {
    void *f[97];
    memset(c, 0, sizeof *c);
    c->Rip = (DWORD64)(uintptr_t)__builtin_return_address(0);
    c->Rsp = (DWORD64)(uintptr_t)__builtin_frame_address(0);
    c->Rbp = c->Rsp;
    int n = backtrace(f, 97);                          /* f[0] = this function's return address = the caller's pc */
    for (int i = 1; i < n && c->FrameCount < 96; i++) c->Frames[c->FrameCount++] = f[i];
}
static RUNTIME_FUNCTION g_any_function;
PRUNTIME_FUNCTION RtlLookupFunctionEntry(DWORD64 pc, PDWORD64 base, PVOID table) {
    (void)table;
    if (!pc) return NULL;
    if (base) { Dl_info di; *base = dladdr((void *)(uintptr_t)pc, &di) ? (DWORD64)(uintptr_t)di.dli_fbase : 0; }
    return &g_any_function;
}
PVOID RtlVirtualUnwind(DWORD type, DWORD64 base, DWORD64 pc, PRUNTIME_FUNCTION fn, PCONTEXT ctx, PVOID *handler_data, PDWORD64 establisher, PVOID nv) {
    (void)type; (void)base; (void)pc; (void)fn; (void)nv;
    if (handler_data) *handler_data = NULL;
    if (establisher) *establisher = ctx->Rsp;
    ctx->Rip = ctx->FrameNext < ctx->FrameCount ? (DWORD64)(uintptr_t)ctx->Frames[ctx->FrameNext++] : 0;
    return NULL;
}

/* ================================================================ fibers */
typedef struct Fiber {
    ucontext_t uc;
    void *stack;
    size_t stack_size;
    LPFIBER_START_ROUTINE fn;
    LPVOID param;
    int is_thread;
    PVOID fls[64];
} Fiber;
static __thread Fiber *t_fiber;
/* ---- fiber-local and thread-local storage */
static volatile LONG g_fls_used[64], g_tls_used[64];
static __thread PVOID t_fls[64], t_tls[64];
static PVOID *fls_slots(void) { return t_fiber && !t_fiber->is_thread ? t_fiber->fls : t_fls; }
static DWORD slot_alloc(volatile LONG *used) { for (DWORD i = 0; i < 64; i++) if (!__atomic_exchange_n(&used[i], 1, __ATOMIC_SEQ_CST)) return i; return 0xFFFFFFFFu; }
DWORD FlsAlloc(PFLS_CALLBACK_FUNCTION cb) { (void)cb; return slot_alloc(g_fls_used); }
BOOL FlsFree(DWORD i) { if (i >= 64) return FALSE; g_fls_used[i] = 0; return TRUE; }
PVOID FlsGetValue(DWORD i) { return i < 64 ? fls_slots()[i] : NULL; }
BOOL FlsSetValue(DWORD i, PVOID v) { if (i >= 64) return FALSE; fls_slots()[i] = v; return TRUE; }
DWORD TlsAlloc(void) { return slot_alloc(g_tls_used); }
BOOL TlsFree(DWORD i) { if (i >= 64) return FALSE; g_tls_used[i] = 0; return TRUE; }
PVOID TlsGetValue(DWORD i) { return i < 64 ? t_tls[i] : NULL; }
BOOL TlsSetValue(DWORD i, PVOID v) { if (i >= 64) return FALSE; t_tls[i] = v; return TRUE; }
static void fiber_entry(unsigned lo, unsigned hi) {
    Fiber *f = (Fiber *)(((uintptr_t)hi << 32) | lo);
    f->fn(f->param);
    fprintf(stderr, "win_compat: a fiber function returned (the thread ends, as on Windows)\n");
    pthread_exit(NULL);
}
LPVOID ConvertThreadToFiber(LPVOID param) {
    if (t_fiber) return t_fiber;
    Fiber *f = calloc(1, sizeof *f);
    f->param = param;
    f->is_thread = 1;
    t_fiber = f;
    return f;
}
BOOL ConvertFiberToThread(void) { if (!t_fiber || !t_fiber->is_thread) return FALSE; free(t_fiber); t_fiber = NULL; return TRUE; }
LPVOID CreateFiberEx(SIZE_T commit, SIZE_T reserve, DWORD flags, LPFIBER_START_ROUTINE fn, LPVOID param) {
    (void)commit; (void)flags;
    Fiber *f = calloc(1, sizeof *f);
    f->stack_size = reserve ? (reserve + 0xffff) & ~(SIZE_T)0xffff : (SIZE_T)1 << 20;
    f->stack = mmap(NULL, f->stack_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (f->stack == MAP_FAILED) { free(f); return NULL; }
    f->fn = fn; f->param = param;
    getcontext(&f->uc);
    f->uc.uc_stack.ss_sp = f->stack;
    f->uc.uc_stack.ss_size = f->stack_size;
    f->uc.uc_link = NULL;
    makecontext(&f->uc, (void (*)(void))fiber_entry, 2, (unsigned)(uintptr_t)f, (unsigned)((uintptr_t)f >> 32));
    return f;
}
LPVOID CreateFiber(SIZE_T stack, LPFIBER_START_ROUTINE fn, LPVOID param) { return CreateFiberEx(0, stack, 0, fn, param); }
void SwitchToFiber(LPVOID fiber) {
    Fiber *to = fiber, *from = t_fiber;
    if (!from || to == from) return;
    t_fiber = to;
    swapcontext(&from->uc, &to->uc);
}
void DeleteFiber(LPVOID fiber) {
    Fiber *f = fiber;
    if (!f) return;
    if (f == t_fiber) { fprintf(stderr, "win_compat: DeleteFiber of the running fiber: the thread ends\n"); pthread_exit(NULL); }
    if (f->stack) munmap(f->stack, f->stack_size);
    free(f);
}
LPVOID GetCurrentFiber(void) { return t_fiber; }
LPVOID GetFiberData(void) { return t_fiber ? t_fiber->param : NULL; }

/* ================================================================ virtual memory
 * Every VirtualAlloc'd allocation is kept with one state byte per page (free / reserved / committed + protection), so
 * VirtualQuery answers like Win32 for them; other memory (the executable, shared objects, the C heap, thread stacks)
 * is described from /proc/self/maps. Allocations start on 64 KiB boundaries like Win32 ones. */
#define PG 4096ull
#define GRAN 65536ull
typedef struct VRegion { uintptr_t base; size_t size; uint8_t *state; DWORD alloc_prot; int ww; struct VRegion *next; } VRegion;
enum { PS_FREE = 0, PS_RESERVED = 1, PS_COMMITTED = 2 };      /* low 2 bits; protection index above */
static VRegion *g_regions;
static pthread_mutex_t g_vm_lock = PTHREAD_MUTEX_INITIALIZER;
static int prot_index(DWORD p) {
    switch (p & 0xff) {
    case PAGE_NOACCESS: return 0; case PAGE_READONLY: return 1; case PAGE_READWRITE: case PAGE_WRITECOPY: return 2;
    case PAGE_EXECUTE: case PAGE_EXECUTE_READ: return 3; case PAGE_EXECUTE_READWRITE: return 4; default: return 2;
    }
}
static const DWORD g_prot_of_index[5] = { PAGE_NOACCESS, PAGE_READONLY, PAGE_READWRITE, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE };
static int posix_prot(DWORD p) {
    switch (p & 0xff) {
    case PAGE_NOACCESS: return PROT_NONE;
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE: case PAGE_WRITECOPY: return PROT_READ | PROT_WRITE;
    case PAGE_EXECUTE: case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: return PROT_READ | PROT_WRITE;
    }
}
static VRegion *region_of(uintptr_t a) {
    for (VRegion *r = g_regions; r; r = r->next) if (a >= r->base && a < r->base + r->size) return r;
    return NULL;
}
static void *map_aligned(uintptr_t want, size_t size) {
    if (want) {
        void *p = mmap((void *)want, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (p == MAP_FAILED) return NULL;
        if ((uintptr_t)p != want) { munmap(p, size); errno = EEXIST; return NULL; }
        return p;
    }
    size_t over = size + GRAN;
    uint8_t *p = mmap(NULL, over, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return NULL;
    uintptr_t a = ((uintptr_t)p + GRAN - 1) & ~(uintptr_t)(GRAN - 1);
    if (a > (uintptr_t)p) munmap(p, a - (uintptr_t)p);
    uintptr_t end = (uintptr_t)p + over, aend = a + size;
    if (end > aend) munmap((void *)aend, end - aend);
    return (void *)a;
}
static int commit_range(VRegion *r, uintptr_t a, size_t n, DWORD prot) {
    if (mprotect((void *)a, n, posix_prot(prot))) return 0;
    size_t first = (a - r->base) / PG, cnt = n / PG;
    for (size_t i = 0; i < cnt; i++) {
        if ((r->state[first + i] & 3) != PS_COMMITTED) r->state[first + i] = (uint8_t)(PS_COMMITTED | prot_index(prot) << 2);
    }
    return 1;
}
static int g_uffd = -2, g_pagemap = -1;
static int ww_register(uintptr_t base, size_t size) {
    if (g_uffd == -2) {
        g_uffd = -1;
        if (!getenv("SSBU_NO_WRITEWATCH")) {
            int fd = (int)syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY);
            struct uffdio_api api = { .api = UFFD_API, .features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED };
            if (fd >= 0 && ioctl(fd, UFFDIO_API, &api) == 0) { g_uffd = fd; g_pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC); }
            else { if (fd >= 0) close(fd); fprintf(stderr, "win_compat: no userfaultfd write-protect (kernel < 6.7?): write watch off\n"); }
        }
    }
    if (g_uffd < 0 || g_pagemap < 0) return 0;
    struct uffdio_register reg = { .range = { base, size }, .mode = UFFDIO_REGISTER_MODE_WP };
    if (ioctl(g_uffd, UFFDIO_REGISTER, &reg)) return 0;
    struct uffdio_writeprotect wp = { .range = { base, size }, .mode = UFFDIO_WRITEPROTECT_MODE_WP };
    return ioctl(g_uffd, UFFDIO_WRITEPROTECT, &wp) == 0;
}
LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect) {
    if (!size) { t_last_error = ERROR_INVALID_PARAMETER; return NULL; }
    pthread_mutex_lock(&g_vm_lock);
    uintptr_t a = (uintptr_t)addr;
    VRegion *r = a ? region_of(a) : NULL;
    if (r && (type & MEM_COMMIT) && !(type & MEM_RESERVE)) {      /* commit inside an existing reservation */
        uintptr_t lo = a & ~(uintptr_t)(PG - 1), hi = (a + size + PG - 1) & ~(uintptr_t)(PG - 1);
        if (hi > r->base + r->size) { pthread_mutex_unlock(&g_vm_lock); t_last_error = ERROR_INVALID_PARAMETER; return NULL; }
        int ok = commit_range(r, lo, hi - lo, protect);
        pthread_mutex_unlock(&g_vm_lock);
        if (!ok) { fail_errno(); return NULL; }
        return (void *)lo;
    }
    if (r) { pthread_mutex_unlock(&g_vm_lock); t_last_error = ERROR_INVALID_ADDRESS; return NULL; }
    if (!(type & (MEM_RESERVE | MEM_COMMIT))) { pthread_mutex_unlock(&g_vm_lock); t_last_error = ERROR_INVALID_PARAMETER; return NULL; }
    if (type & MEM_RESET) { pthread_mutex_unlock(&g_vm_lock); return addr; }
    uintptr_t want = a ? a & ~(uintptr_t)(GRAN - 1) : 0;
    size_t total = (size + (a - want) + PG - 1) & ~(size_t)(PG - 1);
    void *p = map_aligned(want, total);
    if (!p) { pthread_mutex_unlock(&g_vm_lock); fail_errno(); if (a) t_last_error = ERROR_INVALID_ADDRESS; return NULL; }
    r = calloc(1, sizeof *r);
    r->base = (uintptr_t)p; r->size = total; r->alloc_prot = protect;
    r->state = malloc(total / PG);
    memset(r->state, PS_RESERVED | prot_index(protect) << 2, total / PG);
    r->next = g_regions; g_regions = r;
    if (type & MEM_WRITE_WATCH) r->ww = ww_register(r->base, total);
    if (type & MEM_COMMIT) commit_range(r, r->base, total, protect);
    pthread_mutex_unlock(&g_vm_lock);
    return a ? (void *)a : p;
}
BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    uintptr_t a = (uintptr_t)addr;
    pthread_mutex_lock(&g_vm_lock);
    VRegion *r = region_of(a), **pp;
    if (!r) { pthread_mutex_unlock(&g_vm_lock); t_last_error = ERROR_INVALID_PARAMETER; return FALSE; }
    if (type & MEM_RELEASE) {
        munmap((void *)r->base, r->size);
        for (pp = &g_regions; *pp; pp = &(*pp)->next) if (*pp == r) { *pp = r->next; break; }
        free(r->state); free(r);
        pthread_mutex_unlock(&g_vm_lock);
        return TRUE;
    }
    if (type & MEM_DECOMMIT) {
        uintptr_t lo = a & ~(uintptr_t)(PG - 1), hi = size ? (a + size + PG - 1) & ~(uintptr_t)(PG - 1) : r->base + r->size;
        if (hi > r->base + r->size) hi = r->base + r->size;
        mmap((void *)lo, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);   /* drops the pages */
        for (uintptr_t p = lo; p < hi; p += PG) r->state[(p - r->base) / PG] = (uint8_t)(PS_RESERVED | prot_index(r->alloc_prot) << 2);
    }
    pthread_mutex_unlock(&g_vm_lock);
    return TRUE;
}
BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD protect, PDWORD old) {
    uintptr_t a = (uintptr_t)addr, lo = a & ~(uintptr_t)(PG - 1), hi = (a + size + PG - 1) & ~(uintptr_t)(PG - 1);
    MEMORY_BASIC_INFORMATION mi;
    if (old) *old = VirtualQuery(addr, &mi, sizeof mi) ? mi.Protect : PAGE_READWRITE;
    if (mprotect((void *)lo, hi - lo, posix_prot(protect))) return fail_errno();
    pthread_mutex_lock(&g_vm_lock);
    VRegion *r = region_of(lo);
    if (r) for (uintptr_t p = lo; p < hi && p < r->base + r->size; p += PG) {
        uint8_t *s = &r->state[(p - r->base) / PG];
        *s = (uint8_t)((*s & 3) | prot_index(protect) << 2);
    }
    pthread_mutex_unlock(&g_vm_lock);
    return TRUE;
}
static int maps_lookup(uintptr_t a, uintptr_t *lo, uintptr_t *hi, int *prot, uintptr_t *next_lo) {
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    int found = 0;
    *next_lo = UINTPTR_MAX;
    while (fgets(line, sizeof line, f)) {
        unsigned long s, e;
        char perm[8];
        if (sscanf(line, "%lx-%lx %7s", &s, &e, perm) != 3) continue;
        if (a >= s && a < e) {
            *lo = s; *hi = e;
            *prot = (perm[0] == 'r' ? PROT_READ : 0) | (perm[1] == 'w' ? PROT_WRITE : 0) | (perm[2] == 'x' ? PROT_EXEC : 0);
            found = 1;
            break;
        }
        if (s > a && s < *next_lo) *next_lo = s;
    }
    fclose(f);
    return found;
}
SIZE_T VirtualQuery(LPCVOID addr, PMEMORY_BASIC_INFORMATION mi, SIZE_T len) {
    if (len < sizeof *mi) return 0;
    uintptr_t a = (uintptr_t)addr & ~(uintptr_t)(PG - 1);
    memset(mi, 0, sizeof *mi);
    pthread_mutex_lock(&g_vm_lock);
    VRegion *r = region_of(a);
    if (r) {
        size_t i = (a - r->base) / PG, n = r->size / PG, j = i;
        uint8_t s = r->state[i];
        while (j < n && r->state[j] == s) j++;
        mi->BaseAddress = (void *)a;
        mi->AllocationBase = (void *)r->base;
        mi->AllocationProtect = r->alloc_prot;
        mi->RegionSize = (j - i) * PG;
        mi->State = (s & 3) == PS_COMMITTED ? MEM_COMMIT : MEM_RESERVE;
        mi->Protect = (s & 3) == PS_COMMITTED ? g_prot_of_index[s >> 2] : 0;
        mi->Type = MEM_PRIVATE;
        pthread_mutex_unlock(&g_vm_lock);
        return sizeof *mi;
    }
    pthread_mutex_unlock(&g_vm_lock);
    uintptr_t lo, hi, next;
    int prot;
    int f = maps_lookup(a, &lo, &hi, &prot, &next);
    if (f < 0) return 0;
    mi->BaseAddress = (void *)a;
    if (!f) {
        mi->State = MEM_FREE; mi->Protect = PAGE_NOACCESS;
        mi->RegionSize = next == UINTPTR_MAX ? PG : next - a;
        return sizeof *mi;
    }
    mi->AllocationBase = (void *)lo;
    mi->RegionSize = hi - a;
    mi->State = prot ? MEM_COMMIT : MEM_RESERVE;
    mi->Protect = !prot ? PAGE_NOACCESS : (prot & PROT_EXEC) ? ((prot & PROT_WRITE) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ)
                : (prot & PROT_WRITE) ? PAGE_READWRITE : PAGE_READONLY;
    mi->AllocationProtect = mi->Protect;
    mi->Type = MEM_PRIVATE;
    return sizeof *mi;
}
BOOL VirtualLock(LPVOID addr, SIZE_T size) { return mlock(addr, size) == 0; }
/* Write watching (which pages were written since the last question) has no cheap equivalent: "not watched" makes the
 * callers fall back to hashing the memory, as with SSBU_NO_WRITEWATCH=1 on Windows. */
/* Write watch (MEM_WRITE_WATCH / GetWriteWatch), the way Wine does it on Linux >= 6.7: the region is registered with a
 * userfaultfd in asynchronous write-protect mode (a write to a protected page just clears the protection, no handler
 * runs), and PAGEMAP_SCAN lists the pages written since they were last protected and protects them again in the same
 * call. Without kernel support the regions are not watched and GetWriteWatch fails, as the callers expect. */
UINT GetWriteWatch(DWORD flags, PVOID base, SIZE_T size, PVOID *addrs, ULONG_PTR *count, ULONG *gran) {
    uintptr_t a = (uintptr_t)base & ~(uintptr_t)(PG - 1), e = ((uintptr_t)base + size + PG - 1) & ~(uintptr_t)(PG - 1);
    pthread_mutex_lock(&g_vm_lock);
    VRegion *r = region_of(a);
    int ok = r && r->ww && e <= r->base + r->size;
    pthread_mutex_unlock(&g_vm_lock);
    if (!ok || g_pagemap < 0) { t_last_error = ERROR_INVALID_PARAMETER; return 1; }
    if (gran) *gran = (ULONG)PG;
    ULONG_PTR max = *count, n = 0;
    struct page_region regs[64];
    while (a < e && n < max) {
        struct pm_scan_arg s = { .size = sizeof s, .flags = (flags & WRITE_WATCH_FLAG_RESET) ? PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC : 0,
                                 .start = a, .end = e, .vec = (uintptr_t)regs, .vec_len = 64, .max_pages = max - n,
                                 .category_mask = PAGE_IS_WRITTEN, .return_mask = PAGE_IS_WRITTEN };
        long k = ioctl(g_pagemap, PAGEMAP_SCAN, &s);
        if (k < 0) { t_last_error = ERROR_INVALID_PARAMETER; return 1; }
        for (long i = 0; i < k; i++) for (uintptr_t pg = regs[i].start; pg < regs[i].end && n < max; pg += PG) addrs[n++] = (PVOID)pg;
        if (s.walk_end <= a || s.walk_end >= e) break;
        a = s.walk_end;
    }
    *count = n;
    return 0;
}
UINT ResetWriteWatch(LPVOID base, SIZE_T size) {
    uintptr_t a = (uintptr_t)base & ~(uintptr_t)(PG - 1), e = ((uintptr_t)base + size + PG - 1) & ~(uintptr_t)(PG - 1);
    if (g_uffd < 0) return 1;
    struct uffdio_writeprotect wp = { .range = { a, e - a }, .mode = UFFDIO_WRITEPROTECT_MODE_WP };
    return ioctl(g_uffd, UFFDIO_WRITEPROTECT, &wp) ? 1 : 0;
}
static BOOL range_ok(const void *p, UINT_PTR n, int want_write) {
    if (!n) return FALSE;
    uintptr_t a = (uintptr_t)p, end = a + n;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery((void *)a, &mi, sizeof mi) || mi.State != MEM_COMMIT) return TRUE;
        DWORD pr = mi.Protect & 0xff;
        int r = pr == PAGE_READONLY || pr == PAGE_READWRITE || pr == PAGE_EXECUTE_READ || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_WRITECOPY;
        int w = pr == PAGE_READWRITE || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_WRITECOPY;
        if (!(want_write ? w : r)) return TRUE;
        a = (uintptr_t)mi.BaseAddress + mi.RegionSize;
    }
    return FALSE;
}
BOOL IsBadReadPtr(const void *p, UINT_PTR n) { return range_ok(p, n, 0); }
BOOL IsBadWritePtr(LPVOID p, UINT_PTR n) { return range_ok(p, n, 1); }
BOOL FlushInstructionCache(HANDLE h, LPCVOID p, SIZE_T n) { (void)h; (void)p; (void)n; return TRUE; }
BOOL ReadProcessMemory(HANDLE h, LPCVOID addr, LPVOID buf, SIZE_T n, SIZE_T *got) {
    (void)h;
    struct iovec l = { buf, n }, r = { (void *)addr, n };
    ssize_t k = process_vm_readv(getpid(), &l, 1, &r, 1, 0);
    if (got) *got = k > 0 ? (SIZE_T)k : 0;
    return k == (ssize_t)n;
}
void GetSystemInfo(LPSYSTEM_INFO si) {
    memset(si, 0, sizeof *si);
    si->wProcessorArchitecture = 9;                              /* PROCESSOR_ARCHITECTURE_AMD64 */
    si->dwPageSize = (DWORD)PG;
    si->dwAllocationGranularity = (DWORD)GRAN;
    si->lpMinimumApplicationAddress = (void *)0x10000;
    si->lpMaximumApplicationAddress = (void *)0x7ffffffeffffull;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    si->dwNumberOfProcessors = (DWORD)(n > 0 ? n : 1);
    si->dwActiveProcessorMask = n >= 64 ? ~(DWORD_PTR)0 : (((DWORD_PTR)1 << n) - 1);
}
void GetNativeSystemInfo(LPSYSTEM_INFO si) { GetSystemInfo(si); }

/* ---- aligned heap: [original pointer][size] kept just below the returned block */
void *_aligned_malloc(size_t size, size_t align) {
    if (align < 16) align = 16;
    uint8_t *raw = malloc(size + align + 2 * sizeof(size_t));
    if (!raw) return NULL;
    uintptr_t p = ((uintptr_t)raw + 2 * sizeof(size_t) + align - 1) & ~(uintptr_t)(align - 1);
    ((void **)p)[-1] = raw;
    ((size_t *)p)[-2] = size;
    return (void *)p;
}
void _aligned_free(void *p) { if (p) free(((void **)p)[-1]); }
size_t _aligned_msize(void *p, size_t align, size_t offset) { (void)align; (void)offset; return p ? ((size_t *)p)[-2] : 0; }
void *_aligned_realloc(void *p, size_t size, size_t align) {
    if (!p) return _aligned_malloc(size, align);
    if (!size) { _aligned_free(p); return NULL; }
    void *q = _aligned_malloc(size, align);
    if (!q) return NULL;
    size_t old = ((size_t *)p)[-2];
    memcpy(q, p, old < size ? old : size);
    _aligned_free(p);
    return q;
}

/* ================================================================ time */
BOOL QueryPerformanceCounter(LARGE_INTEGER *v) { v->QuadPart = (LONGLONG)mono_ns(); return TRUE; }
BOOL QueryPerformanceFrequency(LARGE_INTEGER *v) { v->QuadPart = 1000000000ll; return TRUE; }
DWORD GetTickCount(void) { return (DWORD)(mono_ns() / 1000000ull); }
ULONGLONG GetTickCount64(void) { return mono_ns() / 1000000ull; }
DWORD timeGetTime(void) { return GetTickCount(); }
MMRESULT timeBeginPeriod(UINT p) { (void)p; return TIMERR_NOERROR; }
MMRESULT timeEndPeriod(UINT p) { (void)p; return TIMERR_NOERROR; }
static uint64_t ft_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (uint64_t)t.tv_sec * 10000000ull + (uint64_t)t.tv_nsec / 100ull + 116444736000000000ull;
}
void GetSystemTimeAsFileTime(LPFILETIME ft) { ns_to_ft(ft_now(), ft); }
void GetSystemTimePreciseAsFileTime(LPFILETIME ft) { ns_to_ft(ft_now(), ft); }
static void tm_to_st(const struct tm *t, int ms, LPSYSTEMTIME st) {
    st->wYear = (WORD)(t->tm_year + 1900); st->wMonth = (WORD)(t->tm_mon + 1); st->wDayOfWeek = (WORD)t->tm_wday; st->wDay = (WORD)t->tm_mday;
    st->wHour = (WORD)t->tm_hour; st->wMinute = (WORD)t->tm_min; st->wSecond = (WORD)t->tm_sec; st->wMilliseconds = (WORD)ms;
}
void GetSystemTime(LPSYSTEMTIME st) {
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    struct tm t; gmtime_r(&ts.tv_sec, &t);
    tm_to_st(&t, (int)(ts.tv_nsec / 1000000), st);
}
void GetLocalTime(LPSYSTEMTIME st) {
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    struct tm t; localtime_r(&ts.tv_sec, &t);
    tm_to_st(&t, (int)(ts.tv_nsec / 1000000), st);
}
BOOL FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st) {
    uint64_t v = ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    time_t s = (time_t)((int64_t)(v - 116444736000000000ull) / 10000000ll);
    struct tm t; gmtime_r(&s, &t);
    tm_to_st(&t, (int)((v / 10000ull) % 1000ull), st);
    return TRUE;
}
BOOL SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft) {
    struct tm t = {0};
    t.tm_year = st->wYear - 1900; t.tm_mon = st->wMonth - 1; t.tm_mday = st->wDay;
    t.tm_hour = st->wHour; t.tm_min = st->wMinute; t.tm_sec = st->wSecond;
    int64_t s = (int64_t)timegm(&t);
    ns_to_ft((uint64_t)(s * 10000000ll + (int64_t)st->wMilliseconds * 10000ll) + 116444736000000000ull, ft);
    return TRUE;
}
__time64_t _time64(__time64_t *t) { __time64_t v = (__time64_t)time(NULL); if (t) *t = v; return v; }
int _localtime64_s(struct tm *out, const __time64_t *t) { time_t v = (time_t)*t; return localtime_r(&v, out) ? 0 : EINVAL; }
int _gmtime64_s(struct tm *out, const __time64_t *t) { time_t v = (time_t)*t; return gmtime_r(&v, out) ? 0 : EINVAL; }
__time64_t _mkgmtime64(struct tm *t) { return (__time64_t)timegm(t); }
__time64_t _mktime64(struct tm *t) { return (__time64_t)mktime(t); }

/* ================================================================ paths and files */
const char *win_path(const char *path) {
    static __thread char ring[8][PATH_MAX];
    static __thread int k;
    if (!path) return NULL;
    if (!strchr(path, '\\')) return path;
    char *b = ring[k++ & 7];
    size_t i = 0;
    for (; path[i] && i < PATH_MAX - 1; i++) b[i] = path[i] == '\\' ? '/' : path[i];
    b[i] = 0;
    return b;
}
FILE *win_fopen(const char *path, const char *mode) {
    char m[16];
    size_t j = 0;
    for (size_t i = 0; mode[i] && j < sizeof m - 1; i++) if (mode[i] != 't' && mode[i] != 'N' && mode[i] != 'S' && mode[i] != 'R' && mode[i] != 'D' && mode[i] != 'T') m[j++] = mode[i];
    m[j] = 0;
    return fopen(win_path(path), m);
}
int win_remove(const char *path) { return remove(win_path(path)); }
int win_rename(const char *from, const char *to) { const char *a = win_path(from); char b[PATH_MAX]; snprintf(b, sizeof b, "%s", win_path(to)); return rename(a, b); }
int win_stat(const char *path, struct stat *st) { return stat(win_path(path), st); }
static void st_to_ft(const struct timespec *t, LPFILETIME ft) { ns_to_ft((uint64_t)t->tv_sec * 10000000ull + (uint64_t)t->tv_nsec / 100ull + 116444736000000000ull, ft); }
static KObj *file_obj(int fd, int append) { KObj *o = kobj_new(K_FILE); o->fd = fd; o->append = append; return o; }
HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ) {
    (void)share; (void)sa; (void)templ;
    const char *p = win_path(path);
    int fl = (access & GENERIC_WRITE) ? ((access & GENERIC_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
    switch (disposition) {
    case CREATE_NEW: fl |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS: fl |= O_CREAT | O_TRUNC; break;
    case OPEN_ALWAYS: fl |= O_CREAT; break;
    case TRUNCATE_EXISTING: fl |= O_TRUNC; break;
    default: break;
    }
    struct stat st;
    if (!stat(p, &st) && S_ISDIR(st.st_mode)) { fl = O_RDONLY | O_DIRECTORY; }
    int fd = open(p, fl | O_CLOEXEC, 0644);
    if (fd < 0) { fail_errno(); return INVALID_HANDLE_VALUE; }
    if (flags & FILE_FLAG_SEQUENTIAL_SCAN) posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
    return file_obj(fd, 0);
}
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov) {
    KObj *o = kobj(h, K_FILE);
    if (!o) { t_last_error = ERROR_INVALID_HANDLE; return FALSE; }
    ssize_t k;
    if (ov) { off_t off = (off_t)(((uint64_t)ov->OffsetHigh << 32) | ov->Offset); do k = pread(o->fd, buf, n, off); while (k < 0 && errno == EINTR); }
    else do k = read(o->fd, buf, n); while (k < 0 && errno == EINTR);
    if (k < 0) { if (got) *got = 0; return fail_errno(); }
    if (got) *got = (DWORD)k;
    if (ov) ov->InternalHigh = (ULONG_PTR)k;
    return TRUE;
}
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov) {
    KObj *o = kobj(h, K_FILE);
    if (!o) { t_last_error = ERROR_INVALID_HANDLE; return FALSE; }
    size_t done = 0;
    while (done < n) {
        ssize_t k;
        if (ov) { off_t off = (off_t)(((uint64_t)ov->OffsetHigh << 32) | ov->Offset) + (off_t)done; k = pwrite(o->fd, (const char *)buf + done, n - done, off); }
        else k = write(o->fd, (const char *)buf + done, n - done);
        if (k < 0) { if (errno == EINTR) continue; if (put) *put = (DWORD)done; return fail_errno(); }
        done += (size_t)k;
    }
    if (put) *put = (DWORD)done;
    return TRUE;
}
BOOL GetFileSizeEx(HANDLE h, PLARGE_INTEGER size) {
    KObj *o = kobj(h, 0);
    if (!o || (o->kind != K_FILE && o->kind != K_MAPPING)) { t_last_error = ERROR_INVALID_HANDLE; return FALSE; }
    struct stat st;
    if (fstat(o->fd, &st)) return fail_errno();
    size->QuadPart = st.st_size;
    return TRUE;
}
DWORD GetFileSize(HANDLE h, LPDWORD high) {
    LARGE_INTEGER s;
    if (!GetFileSizeEx(h, &s)) return INVALID_FILE_SIZE;
    if (high) *high = (DWORD)(s.QuadPart >> 32);
    return (DWORD)s.QuadPart;
}
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, PLARGE_INTEGER newpos, DWORD method) {
    KObj *o = kobj(h, K_FILE);
    if (!o) return FALSE;
    off_t r = lseek(o->fd, (off_t)dist.QuadPart, method == FILE_END ? SEEK_END : method == FILE_CURRENT ? SEEK_CUR : SEEK_SET);
    if (r < 0) return fail_errno();
    if (newpos) newpos->QuadPart = r;
    return TRUE;
}
DWORD SetFilePointer(HANDLE h, LONG lo, PLONG hi, DWORD method) {
    LARGE_INTEGER d, n;
    d.QuadPart = hi ? (((LONGLONG)*hi) << 32) | (DWORD)lo : lo;
    if (!SetFilePointerEx(h, d, &n, method)) return INVALID_FILE_SIZE;
    if (hi) *hi = (LONG)(n.QuadPart >> 32);
    return (DWORD)n.QuadPart;
}
BOOL SetEndOfFile(HANDLE h) {
    KObj *o = kobj(h, K_FILE);
    if (!o) return FALSE;
    off_t pos = lseek(o->fd, 0, SEEK_CUR);
    if (pos < 0 || ftruncate(o->fd, pos)) return fail_errno();
    return TRUE;
}
BOOL FlushFileBuffers(HANDLE h) {
    KObj *o = kobj(h, K_FILE);
    if (!o) return FALSE;
    return fsync(o->fd) == 0 || errno == EINVAL;
}
BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w) {
    KObj *o = kobj(h, K_FILE);
    struct stat st;
    if (!o || fstat(o->fd, &st)) return FALSE;
    if (c) st_to_ft(&st.st_ctim, c);
    if (a) st_to_ft(&st.st_atim, a);
    if (w) st_to_ft(&st.st_mtim, w);
    return TRUE;
}
intptr_t _get_osfhandle(int fd) {
    static KObj *by_fd[1024];
    static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
    if (fd < 0 || fd >= 1024) return (intptr_t)INVALID_HANDLE_VALUE;
    pthread_mutex_lock(&lk);
    if (!by_fd[fd]) { by_fd[fd] = file_obj(fd, 0); by_fd[fd]->refs = 1 << 30; }   /* borrowed descriptor: never closed through this handle */
    by_fd[fd]->fd = fd;
    KObj *o = by_fd[fd];
    pthread_mutex_unlock(&lk);
    return (intptr_t)o;
}
HANDLE CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD protect, DWORD hi, DWORD lo, LPCSTR name) {
    (void)sa; (void)protect; (void)name;
    KObj *f = kobj(file, K_FILE);
    if (!f) { t_last_error = ERROR_INVALID_HANDLE; return NULL; }
    KObj *o = kobj_new(K_MAPPING);
    o->fd = dup(f->fd);
    o->map_size = ((uint64_t)hi << 32) | lo;
    return o;
}
static struct { void *p; size_t n; } g_views[4096];
static pthread_mutex_t g_views_lock = PTHREAD_MUTEX_INITIALIZER;
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T n) {
    KObj *o = kobj(map, K_MAPPING);
    if (!o) { t_last_error = ERROR_INVALID_HANDLE; return NULL; }
    uint64_t off = ((uint64_t)off_hi << 32) | off_lo, adj = off & (PG - 1);
    if (!n) { struct stat st; fstat(o->fd, &st); n = (SIZE_T)((uint64_t)st.st_size - off); }
    int prot = (access & FILE_MAP_WRITE) ? PROT_READ | PROT_WRITE : PROT_READ;
    uint8_t *p = mmap(NULL, n + adj, prot, (access & FILE_MAP_WRITE) ? MAP_SHARED : MAP_PRIVATE, o->fd, (off_t)(off - adj));
    if (p == MAP_FAILED) { fail_errno(); return NULL; }
    pthread_mutex_lock(&g_views_lock);
    for (int i = 0; i < 4096; i++) if (!g_views[i].p) { g_views[i].p = p + adj; g_views[i].n = n + adj; break; }
    pthread_mutex_unlock(&g_views_lock);
    return p + adj;
}
BOOL UnmapViewOfFile(LPCVOID p) {
    pthread_mutex_lock(&g_views_lock);
    for (int i = 0; i < 4096; i++) if (g_views[i].p == p) {
        uintptr_t a = (uintptr_t)p, base = a & ~(uintptr_t)(PG - 1);
        munmap((void *)base, g_views[i].n);
        g_views[i].p = NULL;
        pthread_mutex_unlock(&g_views_lock);
        return TRUE;
    }
    pthread_mutex_unlock(&g_views_lock);
    return FALSE;
}
BOOL CreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES sa) { (void)sa; return mkdir(win_path(path), 0755) == 0 ? TRUE : fail_errno(); }
BOOL RemoveDirectoryA(LPCSTR path) { return rmdir(win_path(path)) == 0 ? TRUE : fail_errno(); }
BOOL DeleteFileA(LPCSTR path) { return unlink(win_path(path)) == 0 ? TRUE : fail_errno(); }
BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags) {
    char a[PATH_MAX], b[PATH_MAX];
    snprintf(a, sizeof a, "%s", win_path(from));
    snprintf(b, sizeof b, "%s", win_path(to));
    if (!(flags & MOVEFILE_REPLACE_EXISTING)) {
        if (syscall(SYS_renameat2, AT_FDCWD, a, AT_FDCWD, b, 1 /* RENAME_NOREPLACE */) == 0) return TRUE;
        if (errno != EINVAL && errno != ENOSYS) return fail_errno();
        if (!access(b, F_OK)) { t_last_error = ERROR_ALREADY_EXISTS; return FALSE; }
    }
    if (rename(a, b)) return fail_errno();
    if (flags & MOVEFILE_WRITE_THROUGH) { int fd = open(b, O_RDONLY); if (fd >= 0) { fsync(fd); close(fd); } }
    return TRUE;
}
BOOL MoveFileA(LPCSTR from, LPCSTR to) { return MoveFileExA(from, to, 0); }
BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists) {
    int in = open(win_path(from), O_RDONLY | O_CLOEXEC);
    if (in < 0) return fail_errno();
    int out = open(win_path(to), O_WRONLY | O_CREAT | O_CLOEXEC | (fail_if_exists ? O_EXCL : O_TRUNC), 0644);
    if (out < 0) { close(in); return fail_errno(); }
    struct stat st;
    fstat(in, &st);
    off_t off = 0;
    BOOL ok = TRUE;
    while (off < st.st_size) {
        ssize_t k = sendfile(out, in, &off, (size_t)(st.st_size - off));
        if (k <= 0) { if (k < 0 && errno == EINTR) continue; ok = k == 0 ? TRUE : fail_errno(); break; }
    }
    close(in); close(out);
    return ok;
}
static DWORD attrs_of(const struct stat *st, const char *name) {
    DWORD a = S_ISDIR(st->st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
    if (!(st->st_mode & S_IWUSR)) a |= FILE_ATTRIBUTE_READONLY;
    if (name && name[0] == '.' && strcmp(name, ".") && strcmp(name, "..")) a |= FILE_ATTRIBUTE_HIDDEN;
    return a;
}
DWORD GetFileAttributesA(LPCSTR path) {
    struct stat st;
    if (stat(win_path(path), &st)) { fail_errno(); return INVALID_FILE_ATTRIBUTES; }
    return attrs_of(&st, NULL);
}
BOOL SetFileAttributesA(LPCSTR path, DWORD attrs) { (void)attrs; return access(win_path(path), F_OK) == 0; }
BOOL GetFileAttributesExA(LPCSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID out) {
    (void)level;
    struct stat st;
    if (stat(win_path(path), &st)) return fail_errno();
    WIN32_FILE_ATTRIBUTE_DATA *d = out;
    d->dwFileAttributes = attrs_of(&st, NULL);
    st_to_ft(&st.st_ctim, &d->ftCreationTime);
    st_to_ft(&st.st_atim, &d->ftLastAccessTime);
    st_to_ft(&st.st_mtim, &d->ftLastWriteTime);
    d->nFileSizeHigh = S_ISDIR(st.st_mode) ? 0 : (DWORD)((uint64_t)st.st_size >> 32);
    d->nFileSizeLow = S_ISDIR(st.st_mode) ? 0 : (DWORD)st.st_size;
    return TRUE;
}
static int find_fill(KObj *o, LPWIN32_FIND_DATAA fd) {
    struct dirent *e;
    while ((e = readdir(o->dir))) {
        if (fnmatch(o->pattern, e->d_name, FNM_CASEFOLD | FNM_PERIOD * 0)) continue;
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", o->dir_path, e->d_name);
        struct stat st;
        if (stat(full, &st)) continue;
        memset(fd, 0, sizeof *fd);
        fd->dwFileAttributes = attrs_of(&st, e->d_name);
        st_to_ft(&st.st_ctim, &fd->ftCreationTime);
        st_to_ft(&st.st_atim, &fd->ftLastAccessTime);
        st_to_ft(&st.st_mtim, &fd->ftLastWriteTime);
        fd->nFileSizeHigh = S_ISDIR(st.st_mode) ? 0 : (DWORD)((uint64_t)st.st_size >> 32);
        fd->nFileSizeLow = S_ISDIR(st.st_mode) ? 0 : (DWORD)st.st_size;
        snprintf(fd->cFileName, sizeof fd->cFileName, "%s", e->d_name);
        return 1;
    }
    return 0;
}
HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA fd) {
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", win_path(pattern));
    char *slash = strrchr(p, '/');
    KObj *o = kobj_new(K_FIND);
    if (slash) { *slash = 0; snprintf(o->dir_path, sizeof o->dir_path, "%s", p[0] ? p : "/"); snprintf(o->pattern, sizeof o->pattern, "%s", slash + 1); }
    else { snprintf(o->dir_path, sizeof o->dir_path, "."); snprintf(o->pattern, sizeof o->pattern, "%s", p); }
    if (!strcmp(o->pattern, "*.*")) snprintf(o->pattern, sizeof o->pattern, "*");
    o->dir = opendir(o->dir_path);
    if (!o->dir) { fail_errno(); kobj_release(o); return INVALID_HANDLE_VALUE; }
    if (!find_fill(o, fd)) { kobj_release(o); t_last_error = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    return o;
}
BOOL FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA fd) {
    KObj *o = kobj(h, K_FIND);
    if (!o) return FALSE;
    if (!find_fill(o, fd)) { t_last_error = ERROR_NO_MORE_FILES; return FALSE; }
    return TRUE;
}
BOOL FindClose(HANDLE h) { KObj *o = kobj(h, K_FIND); if (!o) return FALSE; kobj_release(o); return TRUE; }
DWORD GetTempPathA(DWORD n, LPSTR buf) {
    const char *t = getenv("TMPDIR");
    if (!t || !*t) t = "/tmp";
    int k = snprintf(buf, n, "%s/", t);
    return (DWORD)k;
}
DWORD GetCurrentDirectoryA(DWORD n, LPSTR buf) { return getcwd(buf, n) ? (DWORD)strlen(buf) : 0; }
BOOL SetCurrentDirectoryA(LPCSTR path) { return chdir(win_path(path)) == 0; }
char *_fullpath(char *out, const char *path, size_t n) {
    char tmp[PATH_MAX];
    const char *p = win_path(path);
    if (realpath(p, tmp) == NULL) {
        if (p[0] == '/') snprintf(tmp, sizeof tmp, "%s", p);
        else { char cwd[PATH_MAX]; if (!getcwd(cwd, sizeof cwd)) return NULL; snprintf(tmp, sizeof tmp, "%s/%s", cwd, p); }
    }
    if (!out) return strdup(tmp);
    snprintf(out, n, "%s", tmp);
    return out;
}
DWORD GetFullPathNameA(LPCSTR path, DWORD n, LPSTR buf, LPSTR *file_part) {
    if (!_fullpath(buf, path, n)) return 0;
    if (file_part) { char *s = strrchr(buf, '/'); *file_part = s ? s + 1 : buf; }
    return (DWORD)strlen(buf);
}
BOOL GetDiskFreeSpaceExA(LPCSTR path, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER free_) {
    struct statvfs s;
    if (statvfs(path ? win_path(path) : ".", &s)) return fail_errno();
    if (avail) avail->QuadPart = (ULONGLONG)s.f_bavail * s.f_frsize;
    if (total) total->QuadPart = (ULONGLONG)s.f_blocks * s.f_frsize;
    if (free_) free_->QuadPart = (ULONGLONG)s.f_bfree * s.f_frsize;
    return TRUE;
}
char *_strlwr(char *s) { for (char *p = s; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32; return s; }
char *_strupr(char *s) { for (char *p = s; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32; return s; }
int _mkdir(const char *path) { return mkdir(win_path(path), 0755); }
int _putenv(const char *kv) {
    char *copy = strdup(kv), *eq = strchr(copy, '=');
    if (!eq) { free(copy); return -1; }
    *eq = 0;
    int r = eq[1] ? setenv(copy, eq + 1, 1) : unsetenv(copy);
    free(copy);
    return r;
}
int _putenv_s(const char *k, const char *v) { return v && *v ? setenv(k, v, 1) : unsetenv(k); }
int _snwprintf(wchar_t *buf, size_t n, const wchar_t *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vswprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD n) {
    const char *v = getenv(name);
    if (!v) { t_last_error = 203; return 0; }
    size_t l = strlen(v);
    if (l + 1 > n) return (DWORD)(l + 1);
    memcpy(buf, v, l + 1);
    return (DWORD)l;
}
BOOL SetEnvironmentVariableA(LPCSTR name, LPCSTR value) { return (value ? setenv(name, value, 1) : unsetenv(name)) == 0; }

/* ================================================================ modules
 * Win32 module names of the runtime are mapped to their Linux libraries; "modules" that are part of Windows itself
 * and whose functions the runtime looks up (bcrypt.dll for SHA-256) are answered from a small table of built-in
 * implementations; the rest (xinput, icu, ...) is "not found", which the runtime already handles. */
int __argc;
char **__argv;
__attribute__((constructor)) static void capture_args(int argc, char **argv) { __argc = argc; __argv = argv; }

typedef struct { const char *name; void *fn; } BuiltinFn;
typedef struct { const char *dll; const BuiltinFn *fns; } BuiltinModule;
LONG win_BCryptOpenAlgorithmProvider(void **h, const WCHAR *alg, const WCHAR *impl, ULONG flags);
LONG win_BCryptHash(void *h, unsigned char *secret, ULONG ns, unsigned char *in, ULONG n, unsigned char *out, ULONG nout);
static const BuiltinFn g_bcrypt[] = { {"BCryptOpenAlgorithmProvider", (void *)win_BCryptOpenAlgorithmProvider}, {"BCryptHash", (void *)win_BCryptHash}, {NULL, NULL} };
static const BuiltinModule g_builtin[] = { {"bcrypt.dll", g_bcrypt} };
#define BUILTIN_TAG 0x5ea1b000u
static int is_builtin(HMODULE m) { return (uintptr_t)m >= BUILTIN_TAG && (uintptr_t)m < BUILTIN_TAG + sizeof g_builtin / sizeof g_builtin[0]; }

static void exe_dir(char *out, size_t n) {
    char p[PATH_MAX];
    ssize_t k = readlink("/proc/self/exe", p, sizeof p - 1);
    if (k <= 0) { snprintf(out, n, "."); return; }
    p[k] = 0;
    char *s = strrchr(p, '/');
    if (s) *s = 0;
    snprintf(out, n, "%s", p);
}
HMODULE LoadLibraryExA(LPCSTR name, HANDLE file, DWORD flags) {
    (void)file; (void)flags;
    if (!name) return NULL;
    char base[PATH_MAX];
    const char *slash = strrchr(win_path(name), '/');
    snprintf(base, sizeof base, "%s", slash ? slash + 1 : name);
    for (size_t i = 0; i < sizeof g_builtin / sizeof g_builtin[0]; i++)
        if (!strcasecmp(base, g_builtin[i].dll)) return (HMODULE)(uintptr_t)(BUILTIN_TAG + i);
    static const char *const map[][3] = {
        {"vulkan-1.dll", "libvulkan.so.1", "libvulkan.so"},
        {"libopus-0.dll", "libopus.so.0", "libopus.so"},
        {"opus.dll", "libopus.so.0", "libopus.so"},
        {"SDL3.dll", "libSDL3.so.0", "libSDL3.so"},
        {"opengl32.dll", "libGL.so.1", "libOpenGL.so.0"},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcasecmp(base, map[i][0])) {
            void *h = dlopen(map[i][1], RTLD_NOW | RTLD_LOCAL);
            if (!h) h = dlopen(map[i][2], RTLD_NOW | RTLD_LOCAL);
            return h;
        }
    static const char *const absent[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll", "icu.dll", "advapi32.dll", "kernel32.dll", "user32.dll",
                                          "ntdll.dll", "dbghelp.dll", "dwmapi.dll", "shcore.dll", "winmm.dll", "mfplat.dll" };
    for (size_t i = 0; i < sizeof absent / sizeof absent[0]; i++) if (!strcasecmp(base, absent[i])) { t_last_error = 126; return NULL; }
    /* a path or a plain name: as given, then beside the executable, also with .so for a .dll */
    const char *p = win_path(name);
    char tries[4][PATH_MAX], dir[PATH_MAX];
    int nt = 0;
    exe_dir(dir, sizeof dir);
    snprintf(tries[nt++], PATH_MAX, "%s%s", strchr(p, '/') ? "" : "./", p);
    if (!strchr(p, '/')) snprintf(tries[nt++], PATH_MAX, "%s/%s", dir, p);
    size_t l = strlen(base);
    if (l > 4 && !strcasecmp(base + l - 4, ".dll")) {
        char so[PATH_MAX];
        snprintf(so, sizeof so, "%.*s.so", (int)(l - 4), base);
        snprintf(tries[nt++], PATH_MAX, "%s/lib%s", dir, so);
        snprintf(tries[nt++], PATH_MAX, "%s/%s", dir, so);
    }
    for (int i = 0; i < nt; i++) {
        if (access(tries[i], F_OK)) continue;
        void *h = dlopen(tries[i], RTLD_NOW | RTLD_LOCAL);
        if (h) return h;
        fprintf(stderr, "win_compat: dlopen %s: %s\n", tries[i], dlerror());
    }
    t_last_error = 126;
    return NULL;
}
HMODULE LoadLibraryA(LPCSTR name) { return LoadLibraryExA(name, NULL, 0); }
HMODULE LoadLibraryW(LPCWSTR name) {
    char n[PATH_MAX];
    size_t i = 0;
    for (; name[i] && i < sizeof n - 1; i++) n[i] = (char)name[i];
    n[i] = 0;
    return LoadLibraryA(n);
}
BOOL FreeLibrary(HMODULE m) { if (!m || is_builtin(m)) return TRUE; return dlclose(m) == 0; }
FARPROC GetProcAddress(HMODULE m, LPCSTR name) {
    if (!m || !name) return NULL;
    if (is_builtin(m)) {
        const BuiltinFn *f = g_builtin[(uintptr_t)m - BUILTIN_TAG].fns;
        for (; f->name; f++) if (!strcmp(f->name, name)) return (FARPROC)f->fn;
        return NULL;
    }
    return (FARPROC)dlsym(m, name);
}
HMODULE GetModuleHandleA(LPCSTR name) {
    if (!name) return dlopen(NULL, RTLD_NOW | RTLD_NOLOAD);
    for (size_t i = 0; i < sizeof g_builtin / sizeof g_builtin[0]; i++) if (!strcasecmp(name, g_builtin[i].dll)) return (HMODULE)(uintptr_t)(BUILTIN_TAG + i);
    return NULL;                                                 /* kernel32.dll and friends: their extras are not available */
}
HMODULE GetModuleHandleW(LPCWSTR name) { (void)name; return name ? NULL : GetModuleHandleA(NULL); }
BOOL GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE *out) {
    *out = NULL;
    if (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) {
        Dl_info di;
        if (!dladdr(name, &di) || !di.dli_fname) return FALSE;
        void *self = dlopen(NULL, RTLD_NOW | RTLD_NOLOAD);
        void *h = dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        if (!h) h = self;
        else {                                                   /* the main program: dladdr names it by argv[0] */
            Dl_info me;
            if (dladdr((void *)capture_args, &me) && me.dli_fbase == di.dli_fbase) { dlclose(h); h = self; }
        }
        *out = h;
        return h != NULL;
    }
    *out = GetModuleHandleA(name);
    return *out != NULL;
}
DWORD GetModuleFileNameA(HMODULE m, LPSTR buf, DWORD n) {
    if (!n) return 0;
    if (!m || m == dlopen(NULL, RTLD_NOW | RTLD_NOLOAD)) {
        ssize_t k = readlink("/proc/self/exe", buf, n - 1);
        if (k < 0) k = 0;
        buf[k] = 0;
        return (DWORD)k;
    }
    struct link_map *lm = NULL;
    if (dlinfo(m, RTLD_DI_LINKMAP, &lm) || !lm || !lm->l_name) { buf[0] = 0; return 0; }
    snprintf(buf, n, "%s", lm->l_name);
    return (DWORD)strlen(buf);
}
uintptr_t win_module_base(const void *p, const char **path) {
    Dl_info di;
    if (!dladdr(p, &di)) return 0;
    if (path) *path = di.dli_fname;
    return (uintptr_t)di.dli_fbase;
}

/* ================================================================ process */
LPSTR GetCommandLineA(void) {
    static char line[4096];
    if (!line[0]) for (int i = 0; i < __argc; i++) { strncat(line, __argv[i], sizeof line - strlen(line) - 2); if (i + 1 < __argc) strcat(line, " "); }
    return line;
}
BOOL K32GetProcessMemoryInfo(HANDLE h, PROCESS_MEMORY_COUNTERS *pmc, DWORD cb) {
    (void)h; (void)cb;
    memset(pmc, 0, sizeof *pmc);
    pmc->cb = sizeof *pmc;
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return FALSE;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        unsigned long long kb;
        if (sscanf(line, "VmRSS: %llu", &kb) == 1) pmc->WorkingSetSize = (SIZE_T)kb * 1024;
        else if (sscanf(line, "VmHWM: %llu", &kb) == 1) pmc->PeakWorkingSetSize = (SIZE_T)kb * 1024;
        else if (sscanf(line, "VmData: %llu", &kb) == 1) pmc->PrivateUsage = pmc->PagefileUsage = (SIZE_T)kb * 1024;
        else if (sscanf(line, "VmPeak: %llu", &kb) == 1) pmc->PeakPagefileUsage = (SIZE_T)kb * 1024;
    }
    fclose(f);
    return TRUE;
}
DWORD SetThreadExecutionState(DWORD flags) { (void)flags; return ES_CONTINUOUS; }   /* the screen saver is inhibited through SDL (display) */
HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid) { (void)flags; (void)pid; return INVALID_HANDLE_VALUE; }
BOOL Thread32First(HANDLE h, LPTHREADENTRY32 te) { (void)h; (void)te; return FALSE; }
BOOL Thread32Next(HANDLE h, LPTHREADENTRY32 te) { (void)h; (void)te; return FALSE; }
HANDLE OpenThread(DWORD access, BOOL inherit, DWORD tid) { (void)access; (void)inherit; (void)tid; return NULL; }

/* ================================================================ strings (UTF-8 <-> wchar_t, which is UTF-32 here) */
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR s, int n, LPWSTR w, int wn) {
    (void)cp; (void)flags;
    if (n < 0) n = (int)strlen(s) + 1;
    int out = 0;
    for (int i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp_ = c;
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (len > 1 && i + len <= n) { cp_ = c & (0x3f >> (len - 1)); for (int k = 1; k < len; k++) cp_ = (cp_ << 6) | ((unsigned char)s[i + k] & 0x3f); }
        else if (len > 1) { cp_ = 0xfffd; len = 1; }
        if (w) { if (out >= wn) return 0; w[out] = (WCHAR)cp_; }
        out++;
        i += len;
    }
    return out;
}
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR w, int wn, LPSTR s, int n, LPCSTR def, BOOL *used) {
    (void)cp; (void)flags; (void)def;
    if (used) *used = FALSE;
    if (wn < 0) wn = (int)wcslen(w) + 1;
    int out = 0;
    for (int i = 0; i < wn; i++) {
        uint32_t c = (uint32_t)w[i];
        char b[4];
        int len;
        if (c < 0x80) { b[0] = (char)c; len = 1; }
        else if (c < 0x800) { b[0] = (char)(0xc0 | c >> 6); b[1] = (char)(0x80 | (c & 0x3f)); len = 2; }
        else if (c < 0x10000) { b[0] = (char)(0xe0 | c >> 12); b[1] = (char)(0x80 | ((c >> 6) & 0x3f)); b[2] = (char)(0x80 | (c & 0x3f)); len = 3; }
        else { b[0] = (char)(0xf0 | c >> 18); b[1] = (char)(0x80 | ((c >> 12) & 0x3f)); b[2] = (char)(0x80 | ((c >> 6) & 0x3f)); b[3] = (char)(0x80 | (c & 0x3f)); len = 4; }
        if (s) { if (out + len > n) return 0; memcpy(s + out, b, (size_t)len); }
        out += len;
    }
    return out;
}

/* ================================================================ random */
BOOLEAN SystemFunction036(PVOID buf, ULONG n) {
    size_t done = 0;
    while (done < n) {
        ssize_t k = getrandom((char *)buf + done, n - done, 0);
        if (k < 0) { if (errno == EINTR) continue; return FALSE; }
        done += (size_t)k;
    }
    return TRUE;
}

/* ================================================================ SHA-256 (the bcrypt.dll functions nnro.c asks for) */
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } Sha256;
static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha256_block(Sha256 *s, const uint8_t *p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
void win_sha256(const void *data, size_t n, uint8_t out[32]) {
    Sha256 s = { {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}, 0, {0}, 0 };
    const uint8_t *p = data;
    s.len = (uint64_t)n * 8;
    while (n >= 64) { sha256_block(&s, p); p += 64; n -= 64; }
    uint8_t tail[128] = {0};
    memcpy(tail, p, n);
    tail[n] = 0x80;
    size_t tl = n + 9 <= 64 ? 64 : 128;
    for (int i = 0; i < 8; i++) tail[tl - 1 - i] = (uint8_t)(s.len >> (8 * i));
    sha256_block(&s, tail);
    if (tl == 128) sha256_block(&s, tail + 64);
    for (int i = 0; i < 8; i++) { out[i * 4] = (uint8_t)(s.h[i] >> 24); out[i * 4 + 1] = (uint8_t)(s.h[i] >> 16); out[i * 4 + 2] = (uint8_t)(s.h[i] >> 8); out[i * 4 + 3] = (uint8_t)s.h[i]; }
}
LONG win_BCryptOpenAlgorithmProvider(void **h, const WCHAR *alg, const WCHAR *impl, ULONG flags) {
    (void)impl; (void)flags;
    if (!alg || alg[0] != 'S' || alg[3] != '2') return (LONG)0xC00000BB;            /* STATUS_NOT_SUPPORTED: only SHA256 */
    *h = (void *)(uintptr_t)1;
    return 0;
}
LONG win_BCryptHash(void *h, unsigned char *secret, ULONG ns, unsigned char *in, ULONG n, unsigned char *out, ULONG nout) {
    (void)h; (void)secret; (void)ns;
    if (nout != 32) return (LONG)0xC000000D;
    win_sha256(in, n, out);
    return 0;
}

/* ================================================================ message boxes */
int MessageBoxA(HWND w, LPCSTR text, LPCSTR caption, UINT type) {
    (void)w;
    fprintf(stderr, "\n[%s] %s\n", caption ? caption : "message", text ? text : "");
    fflush(stderr);
    return (type & 0xf) == MB_YESNO ? IDNO : IDOK;
}
int MessageBoxW(HWND w, LPCWSTR text, LPCWSTR caption, UINT type) {
    char t[2048], c[256];
    WideCharToMultiByte(CP_UTF8, 0, text ? text : L"", -1, t, sizeof t, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, caption ? caption : L"", -1, c, sizeof c, NULL, NULL);
    return MessageBoxA(w, t, c, type);
}

/* ================================================================ faults -> the unhandled-exception filter */
static LPTOP_LEVEL_EXCEPTION_FILTER g_filter;
static PVECTORED_EXCEPTION_HANDLER g_veh[8];
static int g_nveh;
static void on_fault(int sig, siginfo_t *si, void *uc_) {
    static volatile int in_fault;
    ucontext_t *uc = uc_;
    if (__atomic_exchange_n(&in_fault, 1, __ATOMIC_SEQ_CST)) _exit(128 + sig);
    EXCEPTION_RECORD er;
    CONTEXT cx;
    memset(&er, 0, sizeof er);
    memset(&cx, 0, sizeof cx);
    er.ExceptionCode = sig == SIGSEGV || sig == SIGBUS ? EXCEPTION_ACCESS_VIOLATION : sig == SIGILL ? EXCEPTION_ILLEGAL_INSTRUCTION
                     : sig == SIGFPE ? EXCEPTION_INT_DIVIDE_BY_ZERO : sig == SIGTRAP ? EXCEPTION_BREAKPOINT : 0xE0000000u | (DWORD)sig;
    greg_t *g = uc->uc_mcontext.gregs;
    cx.Rip = (DWORD64)g[REG_RIP]; cx.Rsp = (DWORD64)g[REG_RSP]; cx.Rbp = (DWORD64)g[REG_RBP];
    cx.Rax = (DWORD64)g[REG_RAX]; cx.Rbx = (DWORD64)g[REG_RBX]; cx.Rcx = (DWORD64)g[REG_RCX]; cx.Rdx = (DWORD64)g[REG_RDX];
    cx.Rsi = (DWORD64)g[REG_RSI]; cx.Rdi = (DWORD64)g[REG_RDI]; cx.R8 = (DWORD64)g[REG_R8]; cx.R9 = (DWORD64)g[REG_R9];
    cx.R10 = (DWORD64)g[REG_R10]; cx.R11 = (DWORD64)g[REG_R11]; cx.R12 = (DWORD64)g[REG_R12]; cx.R13 = (DWORD64)g[REG_R13];
    cx.R14 = (DWORD64)g[REG_R14]; cx.R15 = (DWORD64)g[REG_R15]; cx.EFlags = (DWORD64)g[REG_EFL];
    er.ExceptionAddress = (void *)(uintptr_t)cx.Rip;
    {   /* the frames above the faulting instruction: backtrace() passes through the signal trampoline */
        void *f[128];
        int n = backtrace(f, 128), at = -1;
        for (int i = 0; i < n && at < 0; i++) if ((DWORD64)(uintptr_t)f[i] == cx.Rip) at = i;
        if (at < 0) at = n > 2 ? 2 : n;
        for (int i = at + 1; i < n && cx.FrameCount < 96; i++) cx.Frames[cx.FrameCount++] = f[i];
    }
    if (sig == SIGSEGV || sig == SIGBUS) {
        er.NumberParameters = 2;
        er.ExceptionInformation[0] = (g[REG_ERR] & 2) ? 1 : 0;   /* 1 = write */
        er.ExceptionInformation[1] = (ULONG_PTR)si->si_addr;
    }
    EXCEPTION_POINTERS ep = { &er, &cx };
    for (int i = 0; i < g_nveh; i++) if (g_veh[i] && g_veh[i](&ep) == EXCEPTION_CONTINUE_EXECUTION) {
        /* the handler may have changed the context: it is what the thread resumes with */
        g[REG_RIP] = (greg_t)cx.Rip; g[REG_RSP] = (greg_t)cx.Rsp; g[REG_RBP] = (greg_t)cx.Rbp; g[REG_EFL] = (greg_t)cx.EFlags;
        g[REG_RAX] = (greg_t)cx.Rax; g[REG_RBX] = (greg_t)cx.Rbx; g[REG_RCX] = (greg_t)cx.Rcx; g[REG_RDX] = (greg_t)cx.Rdx;
        g[REG_RSI] = (greg_t)cx.Rsi; g[REG_RDI] = (greg_t)cx.Rdi; g[REG_R8] = (greg_t)cx.R8; g[REG_R9] = (greg_t)cx.R9;
        g[REG_R10] = (greg_t)cx.R10; g[REG_R11] = (greg_t)cx.R11; g[REG_R12] = (greg_t)cx.R12; g[REG_R13] = (greg_t)cx.R13;
        g[REG_R14] = (greg_t)cx.R14; g[REG_R15] = (greg_t)cx.R15;
        in_fault = 0;
        return;
    }
    if (g_filter) g_filter(&ep);
    else fprintf(stderr, "fatal signal %d at %llx (address %p)\n", sig, (unsigned long long)cx.Rip, si->si_addr);
    fflush(stdout); fflush(stderr);
    signal(sig, SIG_DFL);
    _exit(128 + sig);
}
static void install_fault_handlers(void) {
    static int done;
    if (done) return;
    done = 1;
    { void *warm[2]; backtrace(warm, 2); }             /* backtrace() loads libgcc on its first call: not inside the handler */
    static uint8_t alt[1 << 16];
    stack_t ss = { alt, 0, sizeof alt };
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE };
    for (size_t i = 0; i < sizeof sigs / sizeof sigs[0]; i++) sigaction(sigs[i], &sa, NULL);
}
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f) {
    LPTOP_LEVEL_EXCEPTION_FILTER old = g_filter;
    g_filter = f;
    install_fault_handlers();
    return old;
}
PVOID AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER h) {
    (void)first;
    if (g_nveh < 8) g_veh[g_nveh++] = h;
    install_fault_handlers();
    return (PVOID)h;
}
ULONG RemoveVectoredExceptionHandler(PVOID h) { for (int i = 0; i < g_nveh; i++) if ((PVOID)g_veh[i] == h) g_veh[i] = NULL; return 1; }
void RaiseException(DWORD code, DWORD flags, DWORD nargs, const ULONG_PTR *args) {
    (void)flags; (void)nargs; (void)args;
    EXCEPTION_RECORD er;
    CONTEXT cx;
    memset(&er, 0, sizeof er);
    RtlCaptureContext(&cx);
    er.ExceptionCode = code;
    er.ExceptionAddress = __builtin_return_address(0);
    EXCEPTION_POINTERS ep = { &er, &cx };
    if (g_filter) g_filter(&ep);
    fflush(stdout); fflush(stderr);
    _exit((int)(code & 0xff) ? (int)(code & 0xff) : 1);
}
BOOL IsDebuggerPresent(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return FALSE;
    char line[128];
    int pid = 0;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "TracerPid: %d", &pid) == 1) break;
    fclose(f);
    return pid != 0;
}
void DebugBreak(void) { raise(SIGTRAP); }
void OutputDebugStringA(LPCSTR s) { if (getenv("SSBU_DEBUG_STRINGS")) fputs(s, stderr); }
DWORD GetUserNameA_utf8(char *buf, DWORD n) { const char *u = getenv("USER"); snprintf(buf, n, "%s", u ? u : "player"); return (DWORD)strlen(buf); }

/* ================================================================ CryptoAPI subset (wincrypt.h): MD5, SHA-1, random */
#include "wincrypt.h"
typedef struct { ALG_ID alg; uint32_t h[5]; uint64_t len; uint8_t buf[64]; size_t n; } CHash;
static void md5_block(uint32_t h[4], const uint8_t *p) {
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
        0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
        0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
        0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
    static const int R[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
                               4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
    uint32_t m[16], a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 16; i++) m[i] = (uint32_t)p[i * 4] | (uint32_t)p[i * 4 + 1] << 8 | (uint32_t)p[i * 4 + 2] << 16 | (uint32_t)p[i * 4 + 3] << 24;
    for (int i = 0; i < 64; i++) {
        uint32_t f; int g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        uint32_t t = d; d = c; c = b;
        uint32_t x = a + f + K[i] + m[g];
        b = b + ((x << R[i]) | (x >> (32 - R[i])));
        a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}
static void sha1_block(uint32_t h[5], const uint8_t *p) {
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 80; i++) { uint32_t x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]; w[i] = (x << 1) | (x >> 31); }
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
        else { f = b ^ c ^ d; k = 0xca62c1d6; }
        uint32_t t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
        e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
static void chash_block(CHash *s, const uint8_t *p) { if (s->alg == CALG_MD5) md5_block(s->h, p); else sha1_block(s->h, p); }
BOOL CryptAcquireContextA(HCRYPTPROV *p, LPCSTR container, LPCSTR provider, DWORD type, DWORD flags) { (void)container; (void)provider; (void)type; (void)flags; *p = 1; return TRUE; }
BOOL CryptReleaseContext(HCRYPTPROV p, DWORD flags) { (void)p; (void)flags; return TRUE; }
BOOL CryptGenRandom(HCRYPTPROV p, DWORD n, BYTE *buf) { (void)p; return SystemFunction036(buf, n); }
BOOL CryptCreateHash(HCRYPTPROV p, ALG_ID alg, HCRYPTKEY key, DWORD flags, HCRYPTHASH *h) {
    (void)p; (void)key; (void)flags;
    if (alg != CALG_MD5 && alg != CALG_SHA1) return FALSE;
    CHash *s = calloc(1, sizeof *s);
    s->alg = alg;
    s->h[0] = 0x67452301; s->h[1] = 0xefcdab89; s->h[2] = 0x98badcfe; s->h[3] = 0x10325476; s->h[4] = 0xc3d2e1f0;
    *h = (HCRYPTHASH)(uintptr_t)s;
    return TRUE;
}
BOOL CryptHashData(HCRYPTHASH h, const BYTE *data, DWORD n, DWORD flags) {
    (void)flags;
    CHash *s = (CHash *)(uintptr_t)h;
    if (!s) return FALSE;
    s->len += n;
    while (n) {
        size_t k = 64 - s->n < n ? 64 - s->n : n;
        memcpy(s->buf + s->n, data, k);
        s->n += k; data += k; n -= (DWORD)k;
        if (s->n == 64) { chash_block(s, s->buf); s->n = 0; }
    }
    return TRUE;
}
BOOL CryptGetHashParam(HCRYPTHASH h, DWORD param, BYTE *out, DWORD *len, DWORD flags) {
    (void)flags;
    CHash *s = (CHash *)(uintptr_t)h;
    DWORD size = s->alg == CALG_MD5 ? 16 : 20;
    if (param == HP_HASHSIZE) { if (*len < 4) return FALSE; memcpy(out, &size, 4); *len = 4; return TRUE; }
    if (param != HP_HASHVAL || *len < size) { *len = size; return FALSE; }
    CHash t = *s;                                                /* finalise a copy */
    uint64_t bits = t.len * 8;
    uint8_t pad = 0x80, zero = 0;
    CryptHashData((HCRYPTHASH)(uintptr_t)&t, &pad, 1, 0);
    while (t.n != 56) CryptHashData((HCRYPTHASH)(uintptr_t)&t, &zero, 1, 0);
    uint8_t lb[8];
    for (int i = 0; i < 8; i++) lb[i] = s->alg == CALG_MD5 ? (uint8_t)(bits >> (8 * i)) : (uint8_t)(bits >> (56 - 8 * i));
    CryptHashData((HCRYPTHASH)(uintptr_t)&t, lb, 8, 0);
    for (DWORD i = 0; i < size / 4; i++) {
        uint32_t v = t.h[i];
        if (s->alg == CALG_MD5) { out[i * 4] = (BYTE)v; out[i * 4 + 1] = (BYTE)(v >> 8); out[i * 4 + 2] = (BYTE)(v >> 16); out[i * 4 + 3] = (BYTE)(v >> 24); }
        else { out[i * 4] = (BYTE)(v >> 24); out[i * 4 + 1] = (BYTE)(v >> 16); out[i * 4 + 2] = (BYTE)(v >> 8); out[i * 4 + 3] = (BYTE)v; }
    }
    *len = size;
    return TRUE;
}
BOOL CryptDestroyHash(HCRYPTHASH h) { free((void *)(uintptr_t)h); return TRUE; }

/* ================================================================ other processes, thread CPU time */
HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid) {
    (void)access; (void)inherit;
    if (kill((pid_t)pid, 0) != 0 && errno != EPERM) { t_last_error = ERROR_INVALID_PARAMETER; return NULL; }
    KObj *o = kobj_new(K_PROCESS);
    o->tid = pid;
    return o;
}
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code) {
    if (h == PSEUDO_PROCESS) { *code = STILL_ACTIVE; return TRUE; }
    KObj *o = kobj(h, K_PROCESS);
    if (!o) return FALSE;
    *code = kill((pid_t)o->tid, 0) == 0 || errno == EPERM ? STILL_ACTIVE : 0;
    return TRUE;
}
BOOL QueryThreadCycleTime(HANDLE h, PULONG64 cycles) {
    clockid_t cid = CLOCK_THREAD_CPUTIME_ID;
    KObj *o = kobj(h, K_THREAD);
    if (o && pthread_getcpuclockid(o->thread, &cid)) return FALSE;
    struct timespec t;
    if (clock_gettime(cid, &t)) return FALSE;
    *cycles = (ULONG64)t.tv_sec * 1000000000ull + (ULONG64)t.tv_nsec;
    return TRUE;
}

/* ================================================================ wide-character file names */
static const char *w_utf8(LPCWSTR w, char *buf, size_t n) {
    if (!w) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)n, NULL, NULL);
    return buf;
}
static void find_a_to_w(const WIN32_FIND_DATAA *a, LPWIN32_FIND_DATAW w) {
    memset(w, 0, sizeof *w);
    w->dwFileAttributes = a->dwFileAttributes;
    w->ftCreationTime = a->ftCreationTime; w->ftLastAccessTime = a->ftLastAccessTime; w->ftLastWriteTime = a->ftLastWriteTime;
    w->nFileSizeHigh = a->nFileSizeHigh; w->nFileSizeLow = a->nFileSizeLow;
    MultiByteToWideChar(CP_UTF8, 0, a->cFileName, -1, w->cFileName, MAX_PATH);
}
HANDLE FindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW fd) {
    char p[PATH_MAX]; WIN32_FIND_DATAA a;
    HANDLE h = FindFirstFileA(w_utf8(pattern, p, sizeof p), &a);
    if (h != INVALID_HANDLE_VALUE) find_a_to_w(&a, fd);
    return h;
}
BOOL FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW fd) {
    WIN32_FIND_DATAA a;
    if (!FindNextFileA(h, &a)) return FALSE;
    find_a_to_w(&a, fd);
    return TRUE;
}
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ) {
    char p[PATH_MAX];
    return CreateFileA(w_utf8(path, p, sizeof p), access, share, sa, disposition, flags, templ);
}
DWORD GetFileAttributesW(LPCWSTR path) { char p[PATH_MAX]; return GetFileAttributesA(w_utf8(path, p, sizeof p)); }
BOOL CreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES sa) { char p[PATH_MAX]; return CreateDirectoryA(w_utf8(path, p, sizeof p), sa); }
BOOL DeleteFileW(LPCWSTR path) { char p[PATH_MAX]; return DeleteFileA(w_utf8(path, p, sizeof p)); }
BOOL RemoveDirectoryW(LPCWSTR path) { char p[PATH_MAX]; return RemoveDirectoryA(w_utf8(path, p, sizeof p)); }
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags) { char a[PATH_MAX], b[PATH_MAX]; return MoveFileExA(w_utf8(from, a, sizeof a), w_utf8(to, b, sizeof b), flags); }

/* ================================================================ user, locale, time zone */
BOOL GetUserNameA(LPSTR buf, LPDWORD n) {
    const char *u = getenv("USER");
    struct passwd *pw = u && *u ? NULL : getpwuid(getuid());
    if (!u || !*u) u = pw && pw->pw_name ? pw->pw_name : "player";
    if (strlen(u) + 1 > *n) { *n = (DWORD)strlen(u) + 1; t_last_error = 122; return FALSE; }
    strcpy(buf, u); *n = (DWORD)strlen(u) + 1;
    return TRUE;
}
BOOL GetUserNameW(LPWSTR buf, LPDWORD n) {
    char a[256]; DWORD k = sizeof a;
    if (!GetUserNameA(a, &k)) return FALSE;
    int w = MultiByteToWideChar(CP_UTF8, 0, a, -1, buf, (int)*n);
    if (w <= 0) return FALSE;
    *n = (DWORD)w;
    return TRUE;
}
/* "es_CO.UTF-8@euro" -> "es-CO"; C / POSIX -> "en-US" */
static void host_locale(char out[32], int messages) {
    const char *v = getenv("LC_ALL");
    if (!v || !*v) v = getenv(messages ? "LC_MESSAGES" : "LC_CTYPE");
    if (!v || !*v) v = getenv("LANG");
    if (messages && getenv("LANGUAGE") && *getenv("LANGUAGE")) v = getenv("LANGUAGE");       /* "es_CO:es" */
    if (!v || !*v || !strcmp(v, "C") || !strncmp(v, "C.", 2) || !strcmp(v, "POSIX")) v = "en_US";
    int k = 0;
    for (; v[k] && v[k] != '.' && v[k] != '@' && v[k] != ':' && k < 31; k++) out[k] = v[k] == '_' ? '-' : v[k];
    out[k] = 0;
}
int GetUserDefaultLocaleName(LPWSTR name, int n) { char a[32]; host_locale(a, 0); return MultiByteToWideChar(CP_UTF8, 0, a, -1, name, n); }
BOOL GetUserPreferredUILanguages(DWORD flags, PULONG count, PWSTR list, PULONG n) {
    (void)flags;
    char a[32]; host_locale(a, 1);
    int k = (int)strlen(a);
    if (!list || *n < (ULONG)k + 2) { *n = (ULONG)k + 2; *count = 1; return list == NULL; }
    MultiByteToWideChar(CP_UTF8, 0, a, -1, list, (int)*n);
    list[k + 1] = 0;                                   /* the list ends with an empty name */
    *count = 1; *n = (ULONG)k + 2;
    return TRUE;
}
int GetUserDefaultGeoName(LPWSTR name, int n) {
    char a[32]; host_locale(a, 0);
    const char *dash = strchr(a, '-');
    char iso[3] = "US";
    if (dash && strlen(dash + 1) >= 2) { iso[0] = dash[1]; iso[1] = dash[2]; }
    if (n < 3) return 0;
    name[0] = (WCHAR)iso[0]; name[1] = (WCHAR)iso[1]; name[2] = 0;
    return 3;
}
DWORD GetDynamicTimeZoneInformation(PDYNAMIC_TIME_ZONE_INFORMATION d) {
    memset(d, 0, sizeof *d);
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    d->Bias = -(LONG)(lt.tm_gmtoff / 60) + (lt.tm_isdst > 0 ? 60 : 0);
    d->DaylightBias = -60;
    d->DynamicDaylightTimeDisabled = 1;
    return 0;                                          /* TIME_ZONE_ID_UNKNOWN */
}
