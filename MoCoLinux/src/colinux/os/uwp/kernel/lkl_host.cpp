/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "lkl_host_api.h"
#include "lkl_host_ops.h" // generated LP64 interface; never the MSVC long=32 ABI
#include <windows.h>
#include <memoryapi.h>
#include <fileapifromapp.h>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <atomic>
#include <memory>
#include "../user/diagnostic_log.h"

static_assert(sizeof(lkl_host_operations) == 42 * sizeof(void*), "pinned LKL host-ops ABI");
static_assert(sizeof(lkl_jmp_buf) >= 248, "native scheduler context fits kernel storage");
static_assert(offsetof(lkl_host_operations, mem_alloc) == 22 * sizeof(void*), "LP64 callback offsets");

extern "C" void MocoLklJumpSet(lkl_jmp_buf*, void (*)());
extern "C" void MocoLklJumpBack(lkl_jmp_buf*, int);
struct lkl_sem { HANDLE handle; };
struct lkl_mutex { CRITICAL_SECTION lock; lkl_sem* semaphore; bool recursive; };
struct LklTlsState {DWORD key=FLS_OUT_OF_INDEXES;void (*destructor)(void*)=nullptr;std::atomic<bool> active{true};};
struct lkl_tls_key {std::shared_ptr<LklTlsState> state;};
struct LklTlsValue {std::shared_ptr<LklTlsState> state;void* data;DWORD thread;};

namespace {std::mutex ttySignalMutex;std::array<std::uint64_t,2048> ttySignals{};std::atomic<unsigned> ttyPending{0};}
// Kernel callbacks only enqueue standard signals. Never access native VMs or
// call back into LKL while holding its TTY/line-discipline locks.
extern "C" void moco_kernel_moco_uwp_tty_signal(unsigned major,unsigned minor,unsigned signal){
    if(major<136 || major>143 || minor>255 || !signal || signal>64)return;
    std::lock_guard<std::mutex> lock(ttySignalMutex);auto& bits=ttySignals[(major-136)*256+minor];if(!bits)++ttyPending;
    if(signal==18)bits&=~(0xfULL<<18);else if(signal>=19 && signal<=22)bits&=~(1ULL<<17);
    bits|=1ULL<<(signal-1);
}

namespace moco { namespace uwp { namespace kernel {
namespace {
struct ThreadSlot { lkl_thread_t id = 0; HANDLE handle = nullptr; };
struct ThreadStart { void (*function)(void*); void* argument;lkl_thread_t id; };
std::atomic<std::uint64_t> nextThreadIdentity{1};
thread_local lkl_thread_t threadIdentity=0;
struct HostTimer { PTP_TIMER timer; void (*function)(); };
std::array<ThreadSlot, 256> threadSlots;
std::mutex threadsMutex, logMutex;
std::string log;
HANDLE logFile = INVALID_HANDLE_VALUE;

void Print(const char* text, int size)
{
    if (size <= 0) return;
    diagnostics::Emit("kernel",text,static_cast<std::size_t>(size));
#ifdef MOCO_LKL_CONSOLE_PROBE
    std::fwrite(text, 1, static_cast<std::size_t>(size), stdout);
    std::fflush(stdout);
#endif
    try {
        std::lock_guard<std::mutex> lock(logMutex);
        if (logFile != INVALID_HANDLE_VALUE) {
            DWORD written;
            WriteFile(logFile, text, static_cast<DWORD>(size), &written, nullptr);
        }
        if (log.size() < 1024 * 1024) log.append(text, (std::min)(std::size_t(size), 1024 * 1024 - log.size()));
    } catch (...) {}
}
void Panic() { Print("LKL HOST PANIC\n", 15); diagnostics::Flush();std::abort(); }
lkl_sem* SemAlloc(int count)
{
    auto sem = new(std::nothrow) lkl_sem;
    if (!sem) return nullptr;
    sem->handle = CreateSemaphoreExW(nullptr, count, LONG_MAX, nullptr, 0,
        SYNCHRONIZE | SEMAPHORE_MODIFY_STATE);
    if (!sem->handle) { delete sem; return nullptr; }
    return sem;
}
void SemFree(lkl_sem* sem) { CloseHandle(sem->handle); delete sem; }
void SemUp(lkl_sem* sem) { if (!ReleaseSemaphore(sem->handle, 1, nullptr)) Panic(); }
void SemDown(lkl_sem* sem) { if (WaitForSingleObjectEx(sem->handle, INFINITE, FALSE) != WAIT_OBJECT_0) Panic(); }
lkl_mutex* MutexAlloc(int recursive)
{
    auto mutex = new(std::nothrow) lkl_mutex;
    if (!mutex) return nullptr;
    mutex->recursive = recursive != 0;
    mutex->semaphore = nullptr;
    if (mutex->recursive) {
        if (!InitializeCriticalSectionEx(&mutex->lock, 0, 0)) { delete mutex; return nullptr; }
    } else {
        mutex->semaphore = SemAlloc(1);
        if (!mutex->semaphore) { delete mutex; return nullptr; }
    }
    return mutex;
}
void MutexFree(lkl_mutex* mutex) {
    if (mutex->recursive) DeleteCriticalSection(&mutex->lock); else SemFree(mutex->semaphore);
    delete mutex;
}
void MutexLock(lkl_mutex* mutex) { if (mutex->recursive) EnterCriticalSection(&mutex->lock); else SemDown(mutex->semaphore); }
void MutexUnlock(lkl_mutex* mutex) { if (mutex->recursive) LeaveCriticalSection(&mutex->lock); else SemUp(mutex->semaphore); }
DWORD WINAPI StartThread(void* opaque)
{
    const auto start = *static_cast<ThreadStart*>(opaque);
    delete static_cast<ThreadStart*>(opaque);
    threadIdentity=start.id;
    start.function(start.argument);
    return 0;
}
lkl_thread_t ThreadCreate(void (*function)(void*), void* argument)
{
    std::lock_guard<std::mutex> lock(threadsMutex);
    for (auto& slot : threadSlots) {
        if (slot.handle) continue;
        const auto identity=nextThreadIdentity.fetch_add(1);
        auto start = new(std::nothrow) ThreadStart{function, argument,identity};
        if (!start) return 0;
        DWORD id;
        HANDLE handle = CreateThread(nullptr, 0, StartThread, start, 0, &id);
        if (!handle) { delete start; return 0; }
        slot.id = identity; slot.handle = handle;
        return identity;
    }
    return 0;
}
void ThreadDetach() {}
void ThreadExit() {ExitThread(0);}
int ThreadJoin(lkl_thread_t id)
{
    HANDLE handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(threadsMutex);
        for (const auto& slot : threadSlots) if (slot.id == id) { handle = slot.handle; break; }
    }
    if (!handle || WaitForSingleObjectEx(handle, INFINITE, FALSE) != WAIT_OBJECT_0) return -1;
    std::lock_guard<std::mutex> lock(threadsMutex);
    for (auto& slot : threadSlots) if (slot.id == id) { CloseHandle(slot.handle); slot = {}; return 0; }
    return -1;
}
lkl_thread_t ThreadSelf() {if(!threadIdentity)threadIdentity=nextThreadIdentity.fetch_add(1);return threadIdentity;}
int ThreadEqual(lkl_thread_t a, lkl_thread_t b) { return a == b; }
void* ThreadStack(uint64_t* size)
{
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    *size = high - low;
    return reinterpret_cast<void*>(low);
}
void CALLBACK TlsDestroy(void* opaque)
{
    std::unique_ptr<LklTlsValue> value(static_cast<LklTlsValue*>(opaque));if(!value)return;
    const auto state=value->state;const auto data=value->data;const auto owner=value->thread;
    // FlsFree invokes callbacks for OTHER threads in the deleting thread.
    // pthread_key_delete, which the LKL host API models, must not do this.
    if(!state->active.load())return;
    if(owner!=GetCurrentThreadId()){Print("LKL TLS foreign-thread destructor rejected\n",43);return;}
    FlsSetValue(state->key,nullptr);value.reset();
    if(data && state->destructor)state->destructor(data);
}
lkl_tls_key* TlsAlloc(void (*destructor)(void*))
{
    auto key = new(std::nothrow) lkl_tls_key;
    if (!key) return nullptr;
    try{key->state=std::make_shared<LklTlsState>();}catch(...){delete key;return nullptr;}key->state->destructor=destructor;
    key->state->key = FlsAlloc(TlsDestroy);
    if (key->state->key == FLS_OUT_OF_INDEXES) { delete key; return nullptr; }
    return key;
}
void TlsFree(lkl_tls_key* key) {key->state->active.store(false);FlsFree(key->state->key);delete key;}
int TlsSet(lkl_tls_key* key, void* data) {
    const auto index=key->state->key;auto value=static_cast<LklTlsValue*>(FlsGetValue(index));
    if(!data){if(!FlsSetValue(index,nullptr))return -1;delete value;return 0;}
    if(value){value->data=data;return 0;}
    value=new(std::nothrow) LklTlsValue{key->state,data,GetCurrentThreadId()};if(!value)return -1;
    if(!FlsSetValue(index,value)){delete value;return -1;}return 0;
}
void* TlsGet(lkl_tls_key* key) {const auto value=static_cast<LklTlsValue*>(FlsGetValue(key->state->key));return value?value->data:nullptr;}
void* MemAlloc(uint64_t size) { return std::malloc(static_cast<std::size_t>(size)); }
void MemFree(void* memory) { std::free(memory); }
void* PageAlloc(uint64_t size) { return VirtualAllocFromApp(nullptr, static_cast<SIZE_T>(size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }
void PageFree(void* memory, uint64_t) { VirtualFree(memory, 0, MEM_RELEASE); }
uint64_t Time()
{
    using namespace std::chrono;
    static const auto epoch = duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
    static const auto start = steady_clock::now();
    return static_cast<uint64_t>(epoch + duration_cast<nanoseconds>(steady_clock::now() - start).count());
}
void CALLBACK TimerCallback(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER)
{ static_cast<HostTimer*>(context)->function(); }
void* TimerAlloc(void (*function)())
{
    auto timer = new(std::nothrow) HostTimer;
    if (!timer) return nullptr;
    timer->function = function;
    timer->timer = CreateThreadpoolTimer(TimerCallback, timer, nullptr);
    if (!timer->timer) { delete timer; return nullptr; }
    return timer;
}
int TimerSet(void* context, uint64_t ns)
{
    auto timer = static_cast<HostTimer*>(context);
    const auto ticks = (std::max)(uint64_t(1), ns / 100 + (ns % 100 != 0));
    ULARGE_INTEGER relative;
    relative.QuadPart = uint64_t(0) - ticks;
    FILETIME due = {relative.LowPart, relative.HighPart};
    SetThreadpoolTimer(timer->timer, &due, 0, 0);
    return 0;
}
void TimerFree(void* context)
{
    auto timer = static_cast<HostTimer*>(context);
    SetThreadpoolTimer(timer->timer, nullptr, 0, 0);
    WaitForThreadpoolTimerCallbacks(timer->timer, TRUE);
    CloseThreadpoolTimer(timer->timer);
    delete timer;
}
void* IoRemap(int64_t, int) { return nullptr; }
int IoAccess(const volatile void*, void*, int, int) { return -1; }
void* Copy(void* dest, const void* source, uint64_t size) { return std::memcpy(dest, source, static_cast<std::size_t>(size)); }
void* Move(void* dest, const void* source, uint64_t size) { return std::memmove(dest, source, static_cast<std::size_t>(size)); }
void* Fill(void* dest, int byte, uint64_t size) { return std::memset(dest, byte, static_cast<std::size_t>(size)); }
}
void ResetKernelTtySignals(){std::lock_guard<std::mutex> lock(ttySignalMutex);ttySignals.fill(0);ttyPending=0;}
bool TakeKernelTtySignal(unsigned& pty,unsigned& signal){
    if(!ttyPending.load())return false;
    std::lock_guard<std::mutex> lock(ttySignalMutex);
    for(unsigned i=0;i<ttySignals.size();++i)if(ttySignals[i]){pty=i;signal=1;while(!(ttySignals[i]&(1ULL<<(signal-1))))++signal;ttySignals[i]&=~(1ULL<<(signal-1));if(!ttySignals[i])--ttyPending;return true;}
    return false;
}
lkl_host_operations* HostOperations()
{
    static lkl_host_operations ops = {};
    ops.print = Print; ops.panic = Panic;
    ops.sem_alloc = SemAlloc; ops.sem_free = SemFree; ops.sem_up = SemUp; ops.sem_down = SemDown;
    ops.mutex_alloc = MutexAlloc; ops.mutex_free = MutexFree; ops.mutex_lock = MutexLock; ops.mutex_unlock = MutexUnlock;
    ops.thread_create = ThreadCreate; ops.thread_detach = ThreadDetach; ops.thread_exit = ThreadExit;
    ops.thread_join = ThreadJoin; ops.thread_self = ThreadSelf; ops.thread_equal = ThreadEqual; ops.thread_stack = ThreadStack;
    ops.tls_alloc = TlsAlloc; ops.tls_free = TlsFree; ops.tls_set = TlsSet; ops.tls_get = TlsGet;
    ops.mem_alloc = MemAlloc; ops.mem_free = MemFree; ops.page_alloc = PageAlloc; ops.page_free = PageFree;
    ops.time = Time; ops.timer_alloc = TimerAlloc; ops.timer_set_oneshot = TimerSet; ops.timer_free = TimerFree;
    ops.ioremap = IoRemap; ops.iomem_access = IoAccess;
    ops.jmp_buf_set = MocoLklJumpSet; ops.jmp_buf_longjmp = MocoLklJumpBack;
    ops.memcpy = Copy; ops.memset = Fill; ops.memmove = Move;
    return &ops;
}
std::string TakeKernelLog() { std::lock_guard<std::mutex> lock(logMutex); std::string output; output.swap(log); return output; }
bool SetKernelLogFile(const wchar_t* path)
{
    std::lock_guard<std::mutex> lock(logMutex);
    if (logFile != INVALID_HANDLE_VALUE) { CloseHandle(logFile); logFile = INVALID_HANDLE_VALUE; }
    if (!path) return true;
    logFile = CreateFileFromAppW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return logFile != INVALID_HANDLE_VALUE;
}
} } }

// Keep Linux LP64 printf semantics instead of formatting %ld with MSVC long=32.
extern "C" int moco_kernel_vsnprintf(char*, uint64_t, const char*, va_list);
extern "C" int lkl_printf(const char* format, ...)
{
    char text[2048];
    va_list args;
    va_start(args, format);
    const int result = moco_kernel_vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    const int count = result < 0 ? 0 : (std::min)(result, int(sizeof(text) - 1));
    moco::uwp::kernel::HostOperations()->print(text, count);
    return result;
}
extern "C" void lkl_bug(const char* format, ...)
{
    char text[2048];
    va_list args;
    va_start(args, format);
    const int result = moco_kernel_vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    moco::uwp::kernel::HostOperations()->print(text, result < 0 ? 0 : (std::min)(result, int(sizeof(text) - 1)));
    moco::uwp::kernel::HostOperations()->panic();
}

