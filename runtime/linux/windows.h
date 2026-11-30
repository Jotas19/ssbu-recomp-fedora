/* The subset of the Win32 API the runtime uses, on Linux (Fedora port).
 *
 * The runtime was written against Win32. On Linux this folder is first on the include path, so `#include <windows.h>`
 * lands here: the types, the synchronisation objects, threads, virtual memory, files, time, modules and the CRT
 * extras the runtime calls, implemented on POSIX / glibc in win_compat.c. What has no meaning on Linux (window
 * messages, GDI, COM, the registry) is either left out, so that the code using it is replaced explicitly
 * (#ifdef __linux__), or answers "not available" the way Windows does when a component is missing.
 *
 * Rules kept from Win32 because the callers depend on them:
 *   - LONG is 32 bits, LONG64 64 bits, DWORD 32 bits unsigned (LLP64 sizes, not LP64);
 *   - CRITICAL_SECTION is recursive; CONDITION_VARIABLE works with a critical section or an SRW lock;
 *   - VirtualAlloc reserves / commits / decommits pages and VirtualQuery reports their state;
 *   - a HANDLE is waitable (thread, event, semaphore, mutex, waitable timer) or a file;
 *   - paths may use backslashes: every file function here accepts both separators. */
#ifndef SSBU_LINUX_WINDOWS_H
#define SSBU_LINUX_WINDOWS_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <alloca.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- calling conventions, attributes */
#define WINAPI
#define APIENTRY
#define CALLBACK
#define NTAPI
#define WINBASEAPI
#define __stdcall
#define __cdecl
#define __fastcall
#define __forceinline inline __attribute__((always_inline))
#define __declspec(x) __declspec_##x
#define __declspec_thread __thread
#define __declspec_dllexport __attribute__((visibility("default")))
#define __declspec_dllimport
#define __declspec_noinline __attribute__((noinline))
#define __declspec_noreturn __attribute__((noreturn))
#define __declspec_selectany __attribute__((weak))
#define __declspec_naked __attribute__((naked))
#define __declspec_align(n) __attribute__((aligned(n)))
#define UNREFERENCED_PARAMETER(x) ((void)(x))

/* ---------------------------------------------------------------- types (LLP64 sizes) */
typedef int BOOL;
typedef unsigned char BYTE, BOOLEAN, UCHAR;
typedef unsigned short WORD, USHORT;
typedef short SHORT;
typedef unsigned int DWORD, UINT, ULONG, UINT32;
typedef int LONG, INT, INT32;
typedef long long LONG64, LONGLONG, INT64;
typedef unsigned long long ULONG64, ULONGLONG, DWORD64, UINT64;
typedef intptr_t INT_PTR, LONG_PTR;
typedef uintptr_t UINT_PTR, ULONG_PTR, DWORD_PTR, SIZE_T;
typedef intptr_t SSIZE_T;
typedef char CHAR;
typedef wchar_t WCHAR;
typedef float FLOAT;
typedef void VOID, *PVOID, *LPVOID;
typedef const void *LPCVOID;
typedef char *LPSTR, *PSTR;
typedef const char *LPCSTR, *PCSTR;
typedef WCHAR *LPWSTR, *PWSTR;
typedef const WCHAR *LPCWSTR, *PCWSTR;
typedef DWORD *LPDWORD, *PDWORD;
typedef BYTE *LPBYTE, *PBYTE;
typedef LONG *PLONG;
typedef ULONG *PULONG;
typedef ULONG_PTR *PULONG_PTR;
typedef DWORD_PTR *PDWORD_PTR;
typedef DWORD64 *PDWORD64;
typedef ULONG64 *PULONG64;
typedef void *HANDLE, *HMODULE, *HINSTANCE, *HWND, *HDC, *HMONITOR, *HFONT, *HGDIOBJ, *HICON, *HCURSOR, *HBRUSH, *HMENU, *HKEY, *HGLRC;
typedef HANDLE *PHANDLE, *LPHANDLE;
typedef LONG HRESULT;
typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM, LRESULT;
typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID);
typedef void (WINAPI *LPFIBER_START_ROUTINE)(LPVOID);

typedef union { struct { DWORD LowPart; LONG HighPart; }; struct { DWORD LowPart; LONG HighPart; } u; LONGLONG QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef union { struct { DWORD LowPart; DWORD HighPart; }; struct { DWORD LowPart; DWORD HighPart; } u; ULONGLONG QuadPart; } ULARGE_INTEGER, *PULARGE_INTEGER;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;
typedef struct { LONG left, top, right, bottom; } RECT, *PRECT, *LPRECT;
typedef struct { LONG x, y; } POINT;
typedef struct { DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;
typedef struct { ULONG_PTR Internal, InternalHigh; union { struct { DWORD Offset, OffsetHigh; }; PVOID Pointer; }; HANDLE hEvent; } OVERLAPPED, *LPOVERLAPPED;
typedef struct { DWORD Data1; WORD Data2, Data3; BYTE Data4[8]; } GUID;
#pragma pack(push, 2)
typedef struct { WORD bfType; DWORD bfSize; WORD bfReserved1, bfReserved2; DWORD bfOffBits; } BITMAPFILEHEADER;
#pragma pack(pop)
typedef struct { DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage; LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant; } BITMAPINFOHEADER;
#define BI_RGB 0

#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define LF_FACESIZE 32
#define INFINITE 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define S_OK ((HRESULT)0)
#define S_FALSE ((HRESULT)1)
#define E_FAIL ((HRESULT)0x80004005)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define E_NOTIMPL ((HRESULT)0x80004001)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define MAKEWORD(a, b) ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
#define LOWORD(l) ((WORD)((DWORD_PTR)(l) & 0xffff))
#define HIWORD(l) ((WORD)((DWORD_PTR)(l) >> 16))
#define min(a, b) (((a) < (b)) ? (a) : (b))
#define max(a, b) (((a) > (b)) ? (a) : (b))
#define ARRAYSIZE(a) (sizeof(a) / sizeof((a)[0]))
#define _countof(a) (sizeof(a) / sizeof((a)[0]))

/* ---------------------------------------------------------------- errors */
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_NO_MORE_FILES 18
#define ERROR_SHARING_VIOLATION 32
#define ERROR_FILE_EXISTS 80
#define ERROR_INVALID_PARAMETER 87
#define ERROR_DISK_FULL 112
#define ERROR_ALREADY_EXISTS 183
#define ERROR_INVALID_ADDRESS 487
#define ERROR_TIMEOUT 1460
DWORD GetLastError(void);
void SetLastError(DWORD e);

/* ---------------------------------------------------------------- interlocked (sequentially consistent, return values as Win32) */
#define MemoryBarrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define YieldProcessor() __builtin_ia32_pause()
#define _mm_pause() __builtin_ia32_pause()
#define _ReadWriteBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
static inline LONG InterlockedIncrement(volatile LONG *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedDecrement(volatile LONG *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedExchange(volatile LONG *p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedExchangeAdd(volatile LONG *p, LONG v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedAdd(volatile LONG *p, LONG v) { return __atomic_add_fetch(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedOr(volatile LONG *p, LONG v) { return __atomic_fetch_or(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedAnd(volatile LONG *p, LONG v) { return __atomic_fetch_and(p, v, __ATOMIC_SEQ_CST); }
static inline char InterlockedOr8(volatile char *p, char v) { return __atomic_fetch_or(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedCompareExchange(volatile LONG *p, LONG xchg, LONG cmp) { __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return cmp; }
static inline LONG64 InterlockedIncrement64(volatile LONG64 *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG64 InterlockedDecrement64(volatile LONG64 *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG64 InterlockedExchange64(volatile LONG64 *p, LONG64 v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline LONG64 InterlockedExchangeAdd64(volatile LONG64 *p, LONG64 v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
static inline LONG64 InterlockedAdd64(volatile LONG64 *p, LONG64 v) { return __atomic_add_fetch(p, v, __ATOMIC_SEQ_CST); }
static inline LONG64 InterlockedOr64(volatile LONG64 *p, LONG64 v) { return __atomic_fetch_or(p, v, __ATOMIC_SEQ_CST); }
static inline LONG64 InterlockedCompareExchange64(volatile LONG64 *p, LONG64 xchg, LONG64 cmp) { __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return cmp; }
static inline PVOID InterlockedExchangePointer(PVOID volatile *p, PVOID v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline PVOID InterlockedCompareExchangePointer(PVOID volatile *p, PVOID xchg, PVOID cmp) { __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return cmp; }

/* ---------------------------------------------------------------- critical sections, SRW locks, condition variables, init-once */
typedef struct {
    pthread_mutex_t m;              /* recursive */
    volatile HANDLE OwningThread;   /* thread id of the owner (as Win32 shows it), 0 when free */
    volatile LONG RecursionCount;
    volatile LONG LockCount;
    int initialized;
} CRITICAL_SECTION, *LPCRITICAL_SECTION, *PCRITICAL_SECTION;
void InitializeCriticalSection(CRITICAL_SECTION *cs);
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin);
BOOL InitializeCriticalSectionEx(CRITICAL_SECTION *cs, DWORD spin, DWORD flags);
void DeleteCriticalSection(CRITICAL_SECTION *cs);
void EnterCriticalSection(CRITICAL_SECTION *cs);
BOOL TryEnterCriticalSection(CRITICAL_SECTION *cs);
void LeaveCriticalSection(CRITICAL_SECTION *cs);

typedef struct { pthread_rwlock_t l; } SRWLOCK, *PSRWLOCK;
#define SRWLOCK_INIT { PTHREAD_RWLOCK_INITIALIZER }
void InitializeSRWLock(SRWLOCK *l);
void AcquireSRWLockExclusive(SRWLOCK *l);
void ReleaseSRWLockExclusive(SRWLOCK *l);
void AcquireSRWLockShared(SRWLOCK *l);
void ReleaseSRWLockShared(SRWLOCK *l);
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK *l);
BOOLEAN TryAcquireSRWLockShared(SRWLOCK *l);

typedef struct { volatile int seq; } CONDITION_VARIABLE, *PCONDITION_VARIABLE;    /* futex sequence: works with any lock */
#define CONDITION_VARIABLE_INIT { 0 }
#define CONDITION_VARIABLE_LOCKMODE_SHARED 1
void InitializeConditionVariable(CONDITION_VARIABLE *cv);
BOOL SleepConditionVariableCS(CONDITION_VARIABLE *cv, CRITICAL_SECTION *cs, DWORD ms);
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE *cv, SRWLOCK *l, DWORD ms, ULONG flags);
void WakeConditionVariable(CONDITION_VARIABLE *cv);
void WakeAllConditionVariable(CONDITION_VARIABLE *cv);

typedef struct { volatile int state; void *ctx; } INIT_ONCE, *PINIT_ONCE, *LPINIT_ONCE;
#define INIT_ONCE_STATIC_INIT { 0, 0 }
typedef BOOL (CALLBACK *PINIT_ONCE_FN)(PINIT_ONCE, PVOID, PVOID *);
BOOL InitOnceExecuteOnce(INIT_ONCE *once, PINIT_ONCE_FN fn, PVOID param, LPVOID *context);

/* ---------------------------------------------------------------- waitable objects, threads */
#define WAIT_OBJECT_0 0u
#define WAIT_ABANDONED 0x80u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define STILL_ACTIVE 259u
#define CREATE_SUSPENDED 0x4u
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x10000u
#define THREAD_PRIORITY_IDLE (-15)
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define THREAD_PRIORITY_ERROR_RETURN 0x7fffffff
#define TIMER_ALL_ACCESS 0x1F0003u
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2u
#define DUPLICATE_SAME_ACCESS 0x2u
#define SYNCHRONIZE 0x00100000u
#define EVENT_ALL_ACCESS 0x1F0003u

DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable);
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL all, DWORD ms);
BOOL CloseHandle(HANDLE h);
BOOL DuplicateHandle(HANDLE sp, HANDLE h, HANDLE tp, HANDLE *out, DWORD access, BOOL inherit, DWORD options);
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name);
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCWSTR name);
#define CreateEvent CreateEventA
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
HANDLE CreateSemaphoreA(LPSECURITY_ATTRIBUTES sa, LONG initial, LONG maximum, LPCSTR name);
#define CreateSemaphore CreateSemaphoreA
BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *prev);
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL owned, LPCSTR name);
BOOL ReleaseMutex(HANDLE h);
HANDLE CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES sa, LPCWSTR name, DWORD flags, DWORD access);
HANDLE CreateWaitableTimerA(LPSECURITY_ATTRIBUTES sa, BOOL manual, LPCSTR name);
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period, void *fn, LPVOID arg, BOOL resume);

HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid);
#define _beginthreadex(sa, stack, fn, arg, flags, tid) ((uintptr_t)CreateThread(NULL, (stack), (LPTHREAD_START_ROUTINE)(fn), (arg), (flags), (LPDWORD)(tid)))
DWORD ResumeThread(HANDLE h);
DWORD SuspendThread(HANDLE h);
BOOL GetExitCodeThread(HANDLE h, LPDWORD code);
BOOL TerminateThread(HANDLE h, DWORD code);
__attribute__((noreturn)) void ExitThread(DWORD code);
HANDLE GetCurrentThread(void);
HANDLE GetCurrentProcess(void);
DWORD GetCurrentThreadId(void);
DWORD GetCurrentProcessId(void);
DWORD GetThreadId(HANDLE h);
DWORD GetCurrentProcessorNumber(void);
BOOL SetThreadPriority(HANDLE h, int prio);
int GetThreadPriority(HANDLE h);
BOOL SetThreadPriorityBoost(HANDLE h, BOOL disable);
DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask);
BOOL GetProcessAffinityMask(HANDLE h, PDWORD_PTR proc, PDWORD_PTR sys);
HRESULT SetThreadDescription(HANDLE h, LPCWSTR name);
BOOL GetThreadTimes(HANDLE h, LPFILETIME create, LPFILETIME exit_, LPFILETIME kernel, LPFILETIME user);
BOOL GetProcessTimes(HANDLE h, LPFILETIME create, LPFILETIME exit_, LPFILETIME kernel, LPFILETIME user);
BOOL GetSystemTimes(LPFILETIME idle, LPFILETIME kernel, LPFILETIME user);
void Sleep(DWORD ms);
DWORD SleepEx(DWORD ms, BOOL alertable);
BOOL SwitchToThread(void);
__attribute__((noreturn)) void ExitProcess(UINT code);
BOOL TerminateProcess(HANDLE h, UINT code);
/* thread name for debuggers / `top -H` (Linux only: 15 characters) */
void win_set_thread_name(const char *name);

/* register context: only what the diagnostics read; GetThreadContext answers FALSE on Linux */
typedef struct { ULONGLONG Low; LONGLONG High; } M128A;
typedef struct {
    DWORD ContextFlags;
    DWORD64 Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10, R11, R12, R13, R14, R15, Rip, EFlags;
    DWORD64 Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
    M128A Xmm[16];
    /* Linux: the return addresses above Rip (backtrace(), DWARF unwind tables), consumed by RtlVirtualUnwind */
    void *Frames[96];
    int FrameCount, FrameNext;
} CONTEXT, *PCONTEXT;
#define CONTEXT_CONTROL 0x100001u
#define CONTEXT_INTEGER 0x100002u
#define CONTEXT_FULL 0x10000Bu
#define CONTEXT_DEBUG_REGISTERS 0x100010u
#define CONTEXT_ALL 0x10001Fu
BOOL GetThreadContext(HANDLE h, CONTEXT *c);
BOOL SetThreadContext(HANDLE h, const CONTEXT *c);
void RtlCaptureContext(CONTEXT *c);
/* What each host thread is waiting in right now, for the freeze watchdog (nvn_vk_wd.c): every blocking call of ours
 * (Sleep, WaitForSingleObject/Ex, WaitForMultipleObjects, EnterCriticalSection, the SRW locks, the condition variables)
 * records itself here on the way in and clears the record on the way out, so a stalled process can be attributed to a
 * call site and an object instead of "the main thread is somewhere". A record with since_ns = 0 means "not waiting".
 * host_wait_snapshot fills up to `max` waits of threads that are inside one and returns how many were written. */
typedef struct HostWaitInfo {
    DWORD tid;              /* host thread id (= /proc/self/task/<tid>) */
    int what;               /* HOST_WAIT_* */
    int kind;               /* the KObj kind, for HOST_WAIT_OBJECT / HOST_WAIT_MULTIPLE (0 otherwise) */
    int ms;                 /* the time-out the caller asked for (may be INFINITE) */
    const void *obj;        /* the object waited on, when there is one */
    void *pc;               /* the caller: the first frame above the wait */
    uint64_t waited_ns;     /* how long it has been inside that wait so far */
    int signaled;           /* the object's state when the wait began: events, threads, mutexes */
    int finished;
    DWORD owner;            /* the owning thread of a mutex wait, 0 when free or not a mutex */
} HostWaitInfo;
#define HOST_WAIT_SLEEP 1
#define HOST_WAIT_OBJECT 2
#define HOST_WAIT_MULTIPLE 3
#define HOST_WAIT_CS 4
#define HOST_WAIT_SRW 5
#define HOST_WAIT_CV 6
/* the KObj kinds the report names (win_compat.c: enum { K_THREAD = 0x54485244, K_EVENT, K_SEM, K_MUTEX, ... }) */
#define HOST_KIND_THREAD 0x54485244
#define HOST_KIND_EVENT 0x54485245
#define HOST_KIND_MUTEX 0x54485247
int host_wait_snapshot(HostWaitInfo *out, int max);
const char *host_wait_kind_name(int kind);
/* Host stack walks (crash reports, guest call stacks): on Windows the x64 unwind data of the PE images; here the frames
 * RtlCaptureContext / the fault handler recorded in the CONTEXT. RtlLookupFunctionEntry only says "there is a frame"
 * (non-NULL for any non-zero pc); RtlVirtualUnwind moves the context one frame up (Rip = the caller, 0 at the end). */
typedef struct { DWORD BeginAddress, EndAddress, UnwindData; } RUNTIME_FUNCTION, *PRUNTIME_FUNCTION;
#define UNW_FLAG_NHANDLER 0x0u
PRUNTIME_FUNCTION RtlLookupFunctionEntry(DWORD64 pc, PDWORD64 base, PVOID table);
PVOID RtlVirtualUnwind(DWORD type, DWORD64 base, DWORD64 pc, PRUNTIME_FUNCTION fn, PCONTEXT ctx, PVOID *handler_data, PDWORD64 establisher, PVOID nv);
/* fiber-local storage: per fiber (a thread that is not a fiber has its own set) */
#define FLS_OUT_OF_INDEXES 0xFFFFFFFFu
typedef void (WINAPI *PFLS_CALLBACK_FUNCTION)(PVOID);
DWORD FlsAlloc(PFLS_CALLBACK_FUNCTION cb);
BOOL FlsFree(DWORD i);
PVOID FlsGetValue(DWORD i);
BOOL FlsSetValue(DWORD i, PVOID v);
#define TLS_OUT_OF_INDEXES 0xFFFFFFFFu
DWORD TlsAlloc(void);
BOOL TlsFree(DWORD i);
PVOID TlsGetValue(DWORD i);
BOOL TlsSetValue(DWORD i, PVOID v);
/* other processes: only "is it still running" (kill(pid, 0)) */
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000u
#define PROCESS_QUERY_INFORMATION 0x400u
HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid);
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code);
BOOL QueryThreadCycleTime(HANDLE h, PULONG64 cycles);     /* CPU time of the thread in ns (not cycles; callers compare differences) */

/* fibers (ucontext) */
LPVOID ConvertThreadToFiber(LPVOID param);
BOOL ConvertFiberToThread(void);
LPVOID CreateFiber(SIZE_T stack, LPFIBER_START_ROUTINE fn, LPVOID param);
LPVOID CreateFiberEx(SIZE_T commit, SIZE_T reserve, DWORD flags, LPFIBER_START_ROUTINE fn, LPVOID param);
void SwitchToFiber(LPVOID fiber);
void DeleteFiber(LPVOID fiber);
LPVOID GetCurrentFiber(void);
LPVOID GetFiberData(void);

/* ---------------------------------------------------------------- virtual memory */
#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define MEM_DECOMMIT 0x4000u
#define MEM_RELEASE 0x8000u
#define MEM_FREE 0x10000u
#define MEM_PRIVATE 0x20000u
#define MEM_MAPPED 0x40000u
#define MEM_RESET 0x80000u
#define MEM_TOP_DOWN 0x100000u
#define MEM_WRITE_WATCH 0x200000u
#define MEM_IMAGE 0x1000000u
#define MEM_LARGE_PAGES 0x20000000u
#define PAGE_NOACCESS 0x01u
#define PAGE_READONLY 0x02u
#define PAGE_READWRITE 0x04u
#define PAGE_WRITECOPY 0x08u
#define PAGE_EXECUTE 0x10u
#define PAGE_EXECUTE_READ 0x20u
#define PAGE_EXECUTE_READWRITE 0x40u
#define PAGE_GUARD 0x100u
#define PAGE_NOCACHE 0x200u
#define WRITE_WATCH_FLAG_RESET 0x1u
typedef struct {
    PVOID BaseAddress, AllocationBase;
    DWORD AllocationProtect;
    WORD PartitionId;
    SIZE_T RegionSize;
    DWORD State, Protect, Type;
} MEMORY_BASIC_INFORMATION, *PMEMORY_BASIC_INFORMATION;
LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect);
BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type);
BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD protect, PDWORD old);
SIZE_T VirtualQuery(LPCVOID addr, PMEMORY_BASIC_INFORMATION mi, SIZE_T len);
BOOL VirtualLock(LPVOID addr, SIZE_T size);
UINT GetWriteWatch(DWORD flags, PVOID base, SIZE_T size, PVOID *addrs, ULONG_PTR *count, ULONG *gran);
UINT ResetWriteWatch(LPVOID base, SIZE_T size);
BOOL IsBadReadPtr(const void *p, UINT_PTR n);
BOOL IsBadWritePtr(LPVOID p, UINT_PTR n);
BOOL FlushInstructionCache(HANDLE h, LPCVOID p, SIZE_T n);
BOOL ReadProcessMemory(HANDLE h, LPCVOID addr, LPVOID buf, SIZE_T n, SIZE_T *got);

typedef struct {
    union { DWORD dwOemId; struct { WORD wProcessorArchitecture, wReserved; }; };
    DWORD dwPageSize;
    LPVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress;
    DWORD_PTR dwActiveProcessorMask;
    DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity;
    WORD wProcessorLevel, wProcessorRevision;
} SYSTEM_INFO, *LPSYSTEM_INFO;
void GetSystemInfo(LPSYSTEM_INFO si);
void GetNativeSystemInfo(LPSYSTEM_INFO si);

/* aligned heap (_aligned_malloc family: the size is kept for _aligned_realloc / _aligned_msize) */
void *_aligned_malloc(size_t size, size_t align);
void *_aligned_realloc(void *p, size_t size, size_t align);
void _aligned_free(void *p);
size_t _aligned_msize(void *p, size_t align, size_t offset);

/* ---------------------------------------------------------------- time */
BOOL QueryPerformanceCounter(LARGE_INTEGER *v);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *v);
DWORD GetTickCount(void);
ULONGLONG GetTickCount64(void);
void GetSystemTimeAsFileTime(LPFILETIME ft);
void GetSystemTimePreciseAsFileTime(LPFILETIME ft);
void GetSystemTime(LPSYSTEMTIME st);
void GetLocalTime(LPSYSTEMTIME st);
BOOL FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st);
BOOL SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft);
typedef long long __time64_t;
__time64_t _time64(__time64_t *t);
int _localtime64_s(struct tm *out, const __time64_t *t);
int _gmtime64_s(struct tm *out, const __time64_t *t);
__time64_t _mkgmtime64(struct tm *t);
__time64_t _mktime64(struct tm *t);
#define TIMERR_NOERROR 0
typedef UINT MMRESULT;
MMRESULT timeBeginPeriod(UINT p);
MMRESULT timeEndPeriod(UINT p);
DWORD timeGetTime(void);

/* ---------------------------------------------------------------- files and folders (both separators accepted) */
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 0x1u
#define FILE_SHARE_WRITE 0x2u
#define FILE_SHARE_DELETE 0x4u
#define CREATE_NEW 1u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define OPEN_ALWAYS 4u
#define TRUNCATE_EXISTING 5u
#define FILE_ATTRIBUTE_READONLY 0x1u
#define FILE_ATTRIBUTE_HIDDEN 0x2u
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_ARCHIVE 0x20u
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define FILE_FLAG_WRITE_THROUGH 0x80000000u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define FILE_FLAG_RANDOM_ACCESS 0x10000000u
#define FILE_FLAG_NO_BUFFERING 0x20000000u
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define INVALID_FILE_SIZE 0xFFFFFFFFu
#define FILE_BEGIN 0u
#define FILE_CURRENT 1u
#define FILE_END 2u
#define MOVEFILE_REPLACE_EXISTING 0x1u
#define MOVEFILE_COPY_ALLOWED 0x2u
#define MOVEFILE_WRITE_THROUGH 0x8u
#define PAGE_MAP_READ PAGE_READONLY
#define FILE_MAP_READ 0x4u
#define FILE_MAP_WRITE 0x2u
#define FILE_MAP_ALL_ACCESS 0xF001Fu
typedef enum { GetFileExInfoStandard, GetFileExMaxInfoLevel } GET_FILEEX_INFO_LEVELS;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; } WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;
typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    CHAR cFileName[MAX_PATH];
    CHAR cAlternateFileName[14];
} WIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef WIN32_FIND_DATAA WIN32_FIND_DATA;

HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ);
#define CreateFile CreateFileA
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov);
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov);
BOOL GetFileSizeEx(HANDLE h, PLARGE_INTEGER size);
DWORD GetFileSize(HANDLE h, LPDWORD high);
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, PLARGE_INTEGER newpos, DWORD method);
DWORD SetFilePointer(HANDLE h, LONG lo, PLONG hi, DWORD method);
BOOL SetEndOfFile(HANDLE h);
BOOL FlushFileBuffers(HANDLE h);
BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w);
HANDLE CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD protect, DWORD hi, DWORD lo, LPCSTR name);
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T n);
BOOL UnmapViewOfFile(LPCVOID p);
BOOL CreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES sa);
BOOL RemoveDirectoryA(LPCSTR path);
BOOL DeleteFileA(LPCSTR path);
BOOL MoveFileA(LPCSTR from, LPCSTR to);
BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags);
BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists);
DWORD GetFileAttributesA(LPCSTR path);
BOOL SetFileAttributesA(LPCSTR path, DWORD attrs);
BOOL GetFileAttributesExA(LPCSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID out);
HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA fd);
BOOL FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA fd);
BOOL FindClose(HANDLE h);
DWORD GetTempPathA(DWORD n, LPSTR buf);
DWORD GetCurrentDirectoryA(DWORD n, LPSTR buf);
BOOL SetCurrentDirectoryA(LPCSTR path);
DWORD GetFullPathNameA(LPCSTR path, DWORD n, LPSTR buf, LPSTR *file_part);
BOOL GetDiskFreeSpaceExA(LPCSTR path, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER free_);
/* wide-character file names (wchar_t is 32 bits here; names are converted to UTF-8) */
typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    WCHAR cFileName[MAX_PATH];
    WCHAR cAlternateFileName[14];
} WIN32_FIND_DATAW, *LPWIN32_FIND_DATAW;
HANDLE FindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW fd);
BOOL FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW fd);
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ);
DWORD GetFileAttributesW(LPCWSTR path);
BOOL CreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES sa);
BOOL DeleteFileW(LPCWSTR path);
BOOL RemoveDirectoryW(LPCWSTR path);
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags);
#define CreateDirectory CreateDirectoryA
#define DeleteFile DeleteFileA
#define GetFileAttributes GetFileAttributesA
#define FindFirstFile FindFirstFileA
#define FindNextFile FindNextFileA
#define MoveFileEx MoveFileExA
#define GetTempPath GetTempPathA
/* CRT */
char *_fullpath(char *out, const char *path, size_t n);
intptr_t _get_osfhandle(int fd);
#define _fileno fileno
#define _ftelli64 ftello
#define _fseeki64 fseeko
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define _strdup strdup
#define _unlink unlink
#define _getpid getpid
#define _access access
#define _isatty isatty
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define sprintf_s(buf, n, ...) snprintf((buf), (n), __VA_ARGS__)
#define strcpy_s(dst, n, src) (snprintf((dst), (n), "%s", (src)), 0)
#define strncpy_s(dst, n, src, cnt) (snprintf((dst), (n), "%.*s", (int)(cnt), (src)), 0)
#define strcat_s(dst, n, src) (strncat((dst), (src), (n) - strlen(dst) - 1), 0)
#define _strtoui64 strtoull
#define _strtoi64 strtoll
#define _atoi64 atoll
char *_strlwr(char *s);
char *_strupr(char *s);
int _mkdir(const char *path);
int _putenv(const char *kv);
int _putenv_s(const char *k, const char *v);
int _snwprintf(wchar_t *buf, size_t n, const wchar_t *fmt, ...);
/* paths built with backslashes: fopen / remove / rename / mkdir through the separator fix (the macros only affect
 * the files that include windows.h, i.e. the runtime's own sources) */
FILE *win_fopen(const char *path, const char *mode);
int win_remove(const char *path);
int win_rename(const char *from, const char *to);
int win_stat(const char *path, struct stat *st);
#define fopen win_fopen
#define remove win_remove
#define rename win_rename
/* path with every backslash turned into a slash, in a thread-local ring of buffers */
const char *win_path(const char *path);

/* ---------------------------------------------------------------- modules */
#define GET_MODULE_HANDLE_EX_FLAG_PIN 0x1u
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 0x2u
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 0x4u
#define LOAD_WITH_ALTERED_SEARCH_PATH 0x8u
#define LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR 0x100u
#define LOAD_LIBRARY_SEARCH_DEFAULT_DIRS 0x1000u
typedef int (*FARPROC)(void);
HMODULE LoadLibraryA(LPCSTR name);
HMODULE LoadLibraryExA(LPCSTR name, HANDLE file, DWORD flags);
HMODULE LoadLibraryW(LPCWSTR name);
#define LoadLibrary LoadLibraryA
BOOL FreeLibrary(HMODULE m);
FARPROC GetProcAddress(HMODULE m, LPCSTR name);
HMODULE GetModuleHandleA(LPCSTR name);
HMODULE GetModuleHandleW(LPCWSTR name);
#define GetModuleHandle GetModuleHandleA
BOOL GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE *out);
DWORD GetModuleFileNameA(HMODULE m, LPSTR buf, DWORD n);
#define GetModuleFileName GetModuleFileNameA
/* load address and path of the shared object that contains `p` (0 when none): what the PE header walk gave on Windows */
uintptr_t win_module_base(const void *p, const char **path);

/* ---------------------------------------------------------------- process / environment */
extern int __argc;
extern char **__argv;
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD n);
BOOL SetEnvironmentVariableA(LPCSTR name, LPCSTR value);
LPSTR GetCommandLineA(void);
typedef struct { DWORD cb, PageFaultCount; SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
                 QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage; } PROCESS_MEMORY_COUNTERS_EX;
typedef PROCESS_MEMORY_COUNTERS_EX PROCESS_MEMORY_COUNTERS;
BOOL K32GetProcessMemoryInfo(HANDLE h, PROCESS_MEMORY_COUNTERS *pmc, DWORD cb);
#define GetProcessMemoryInfo K32GetProcessMemoryInfo
#define ES_SYSTEM_REQUIRED 0x1u
#define ES_DISPLAY_REQUIRED 0x2u
#define ES_CONTINUOUS 0x80000000u
DWORD SetThreadExecutionState(DWORD flags);
DWORD GetUserNameA_utf8(char *buf, DWORD n);
BOOL GetUserNameW(LPWSTR buf, LPDWORD n);
BOOL GetUserNameA(LPSTR buf, LPDWORD n);
/* locale (LANG / LC_MESSAGES: "es_CO.UTF-8" -> L"es-CO") */
#define LOCALE_NAME_MAX_LENGTH 85
#define MUI_LANGUAGE_NAME 0x8u
int GetUserDefaultLocaleName(LPWSTR name, int n);
BOOL GetUserPreferredUILanguages(DWORD flags, PULONG count, PWSTR list, PULONG n);
int GetUserDefaultGeoName(LPWSTR name, int n);
/* time zone of the host (only what nntime.c reads: the bias of the zone's standard time) */
typedef struct {
    LONG Bias; WCHAR StandardName[32]; SYSTEMTIME StandardDate; LONG StandardBias;
    WCHAR DaylightName[32]; SYSTEMTIME DaylightDate; LONG DaylightBias;
    WCHAR TimeZoneKeyName[128]; BOOLEAN DynamicDaylightTimeDisabled;
} DYNAMIC_TIME_ZONE_INFORMATION, *PDYNAMIC_TIME_ZONE_INFORMATION;
DWORD GetDynamicTimeZoneInformation(PDYNAMIC_TIME_ZONE_INFORMATION d);
/* ---------------------------------------------------------------- the game window (SDL3: win_gui.c)
 * A HWND is the SDL_Window of display.c. Keys are Win32 virtual-key codes, kept up to date from the window's SDL key
 * events; GetAsyncKeyState answers from that table (so only while the window has the keyboard focus, as the callers want). */
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_NUMPAD0 0x60
#define VK_NUMPAD1 0x61
#define VK_NUMPAD2 0x62
#define VK_NUMPAD3 0x63
#define VK_NUMPAD4 0x64
#define VK_NUMPAD5 0x65
#define VK_NUMPAD6 0x66
#define VK_NUMPAD7 0x67
#define VK_NUMPAD8 0x68
#define VK_NUMPAD9 0x69
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#define KEYEVENTF_KEYUP 0x2u
SHORT GetAsyncKeyState(int vk);
SHORT GetKeyState(int vk);
void keybd_event(BYTE vk, BYTE scan, DWORD flags, ULONG_PTR extra);
#define SW_HIDE 0
#define SW_SHOWNORMAL 1
#define SW_SHOWMINIMIZED 2
#define SW_SHOWMAXIMIZED 3
#define SW_SHOWNOACTIVATE 4
#define SW_SHOW 5
#define SW_MINIMIZE 6
#define SW_SHOWMINNOACTIVE 7
#define SW_RESTORE 9
#define GW_OWNER 4
typedef BOOL (CALLBACK *WNDENUMPROC)(HWND, LPARAM);
BOOL GetClientRect(HWND w, LPRECT r);
BOOL SetWindowTextA(HWND w, LPCSTR text);
int GetWindowTextA(HWND w, LPSTR text, int n);
BOOL IsIconic(HWND w);
BOOL IsWindowVisible(HWND w);
HWND GetForegroundWindow(void);
BOOL SetForegroundWindow(HWND w);
DWORD GetWindowThreadProcessId(HWND w, LPDWORD pid);
HWND GetWindow(HWND w, UINT cmd);
BOOL EnumWindows(WNDENUMPROC fn, LPARAM l);
BOOL ShowWindow(HWND w, int cmd);
/* OpenGL on the window (WGL / GDI names over SDL_GL): a HDC is the window itself, a HGLRC an SDL_GLContext. Windows other
 * than the game window (CreateWindowExA) do not exist here: callers get NULL and do without (shader worker contexts). */
typedef struct { WORD nSize, nVersion; DWORD dwFlags; BYTE iPixelType, cColorBits, cRedBits, cRedShift, cGreenBits, cGreenShift, cBlueBits, cBlueShift,
                 cAlphaBits, cAlphaShift, cAccumBits, cAccumRedBits, cAccumGreenBits, cAccumBlueBits, cAccumAlphaBits, cDepthBits, cStencilBits, cAuxBuffers,
                 iLayerType, bReserved; DWORD dwLayerMask, dwVisibleMask, dwDamageMask; } PIXELFORMATDESCRIPTOR;
#define PFD_DOUBLEBUFFER 0x1u
#define PFD_DRAW_TO_WINDOW 0x4u
#define PFD_SUPPORT_OPENGL 0x20u
#define PFD_TYPE_RGBA 0
#define WS_POPUP 0x80000000u
#define WS_OVERLAPPEDWINDOW 0x00CF0000u
#define WS_VISIBLE 0x10000000u
typedef void *PROC;
HWND CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param);
HDC GetDC(HWND w);
int ReleaseDC(HWND w, HDC dc);
int ChoosePixelFormat(HDC dc, const PIXELFORMATDESCRIPTOR *pfd);
BOOL SetPixelFormat(HDC dc, int format, const PIXELFORMATDESCRIPTOR *pfd);
HGLRC wglCreateContext(HDC dc);
BOOL wglMakeCurrent(HDC dc, HGLRC rc);
BOOL wglDeleteContext(HGLRC rc);
PROC wglGetProcAddress(LPCSTR name);
BOOL SwapBuffers(HDC dc);
/* display.c registers its window here (and takes the keyboard events of its event loop to win_gui_key) */
void win_gui_set_window(HWND w);
void win_gui_key(int sdl_scancode, int down);
void win_gui_focus(int focused);

/* toolhelp (diagnostics: no snapshot on Linux) */
#define TH32CS_SNAPTHREAD 0x4u
typedef struct { DWORD dwSize, cntUsage, th32ThreadID, th32OwnerProcessID; LONG tpBasePri, tpDeltaPri; DWORD dwFlags; } THREADENTRY32, *LPTHREADENTRY32;
HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL Thread32First(HANDLE h, LPTHREADENTRY32 te);
BOOL Thread32Next(HANDLE h, LPTHREADENTRY32 te);
HANDLE OpenThread(DWORD access, BOOL inherit, DWORD tid);
#define THREAD_ALL_ACCESS 0x1FFFFFu
#define THREAD_SUSPEND_RESUME 0x2u
#define THREAD_GET_CONTEXT 0x8u
#define THREAD_QUERY_INFORMATION 0x40u

/* ---------------------------------------------------------------- strings */
#define CP_ACP 0u
#define CP_UTF8 65001u
#define MB_ERR_INVALID_CHARS 0x8u
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR s, int n, LPWSTR w, int wn);
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR w, int wn, LPSTR s, int n, LPCSTR def, BOOL *used);

/* ---------------------------------------------------------------- random */
BOOLEAN SystemFunction036(PVOID buf, ULONG n);
#define RtlGenRandom SystemFunction036

/* ---------------------------------------------------------------- message boxes (stderr + SDL when a display exists) */
#define MB_OK 0x0u
#define MB_OKCANCEL 0x1u
#define MB_YESNO 0x4u
#define MB_ICONERROR 0x10u
#define MB_ICONQUESTION 0x20u
#define MB_ICONWARNING 0x30u
#define MB_ICONINFORMATION 0x40u
#define MB_TASKMODAL 0x2000u
#define MB_SETFOREGROUND 0x10000u
#define MB_TOPMOST 0x40000u
#define IDOK 1
#define IDCANCEL 2
#define IDYES 6
#define IDNO 7
int MessageBoxA(HWND w, LPCSTR text, LPCSTR caption, UINT type);
int MessageBoxW(HWND w, LPCWSTR text, LPCWSTR caption, UINT type);

/* ---------------------------------------------------------------- unhandled faults: the crash report of hostrt.c */
#define EXCEPTION_MAXIMUM_PARAMETERS 15
typedef struct _EXCEPTION_RECORD {
    DWORD ExceptionCode, ExceptionFlags;
    struct _EXCEPTION_RECORD *ExceptionRecord;
    PVOID ExceptionAddress;
    DWORD NumberParameters;
    ULONG_PTR ExceptionInformation[EXCEPTION_MAXIMUM_PARAMETERS];
} EXCEPTION_RECORD, *PEXCEPTION_RECORD;
typedef struct { PEXCEPTION_RECORD ExceptionRecord; PCONTEXT ContextRecord; } EXCEPTION_POINTERS, *PEXCEPTION_POINTERS, *LPEXCEPTION_POINTERS;
#define EXCEPTION_ACCESS_VIOLATION 0xC0000005u
#define EXCEPTION_ILLEGAL_INSTRUCTION 0xC000001Du
#define EXCEPTION_INT_DIVIDE_BY_ZERO 0xC0000094u
#define EXCEPTION_STACK_OVERFLOW 0xC00000FDu
#define EXCEPTION_BREAKPOINT 0x80000003u
#define EXCEPTION_SINGLE_STEP 0x80000004u
#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_CONTINUE_EXECUTION (-1)
typedef LONG (WINAPI *LPTOP_LEVEL_EXCEPTION_FILTER)(EXCEPTION_POINTERS *);
typedef LONG (CALLBACK *PVECTORED_EXCEPTION_HANDLER)(EXCEPTION_POINTERS *);
/* SIGSEGV / SIGBUS / SIGILL / SIGFPE / SIGABRT become a call of the filter with the Win32 codes and the register
 * context (Rip, Rsp, ... from the signal frame); the process ends after the filter has run. */
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f);
PVOID AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER h);
ULONG RemoveVectoredExceptionHandler(PVOID h);
__attribute__((noreturn)) void RaiseException(DWORD code, DWORD flags, DWORD nargs, const ULONG_PTR *args);
BOOL IsDebuggerPresent(void);
void DebugBreak(void);
void OutputDebugStringA(LPCSTR s);

#ifdef __cplusplus
}
#endif
#endif
