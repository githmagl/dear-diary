// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// pengvin/compat/windows.h on the PengVIn host table and Linux.
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <cerrno>
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "internal.h"

using ddp::host;

// ---- time, threads, waiting ---------------------------------------------------------------------------------
void Sleep(DWORD ms) {
    timespec left{time_t(ms / 1000), long(ms % 1000) * 1000000L};
    while (nanosleep(&left, &left) != 0) {
    }
}
uint64_t GetTickCount64() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER* out) {
    out->QuadPart = 1000000000ll;
    return TRUE;
}
BOOL QueryPerformanceCounter(LARGE_INTEGER* out) {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    out->QuadPart = t.tv_sec * 1000000000ll + t.tv_nsec;
    return TRUE;
}
DWORD GetCurrentThreadId() { return DWORD(syscall(SYS_gettid)); }
DWORD GetCurrentProcessId() { return DWORD(getpid()); }
HANDLE GetCurrentProcess() { return reinterpret_cast<HANDLE>(intptr_t(-1)); }
BOOL SwitchToThread() { return sched_yield() == 0; }

namespace {

// A waitable object: an event, or a thread (signalled when it returns). Reference counted: the running thread
// holds one reference, the handle the other.
struct Object {
    std::mutex mutex;
    std::condition_variable changed;
    bool signalled = false;
    bool manualReset = true;
    std::atomic<int> refs{1};
    // thread
    LPTHREAD_START_ROUTINE fn = nullptr;
    LPVOID param = nullptr;
    SIZE_T stack = 0;

    void signal() {
        std::lock_guard<std::mutex> lock(mutex);
        signalled = true;
        changed.notify_all();
    }
    void release() {
        if (refs.fetch_sub(1) == 1) delete this;
    }
};

std::mutex g_pendingLock;
std::vector<Object*> g_pending;  // threads asked for before a title thread could make them

void runThread(Object* t) {
    t->fn(t->param);
    t->signal();
    t->release();
}
__attribute__((ms_abi)) DWORD titleThreadStart(void* p) {
    runThread(static_cast<Object*>(p));
    return 0;
}
void* hostThreadStart(void* p) {
    runThread(static_cast<Object*>(p));
    return nullptr;
}

// The thread is made by the CreateThread the title itself imports, so it gets what every title thread has (TEB, title
// TLS) and may call title code. On a title thread only.
void startThread(Object* t) {
    using CreateThreadFn = void*(__attribute__((ms_abi))*)(void*, size_t, void*, void*, uint32_t, uint32_t*);
    static const uintptr_t create = ddp::titleImport("CreateThread");
    if (create) {
        constexpr uint32_t kStackIsReservation = 0x10000;
        uint32_t tid = 0;
        void* made = nullptr;
        const bool ran = ddp::guarded([&] {
            made = reinterpret_cast<CreateThreadFn>(create)(nullptr, t->stack ? t->stack : size_t(4) << 20,
                                                            reinterpret_cast<void*>(&titleThreadStart), t,
                                                            kStackIsReservation, &tid);
        });
        if (ran && made) {  // the title handle is left open: it is closed with the process
            ddp::hostLog(PENGVIN_LOG_INFO, "worker: title thread " + std::to_string(tid));
            return;
        }
    }
    // Everything but the in-pause preview upload works from a plain thread too.
    ddp::hostLog(PENGVIN_LOG_WARN, "worker: the title's CreateThread is not usable, running on a host thread");
    pthread_t thread;
    if (pthread_create(&thread, nullptr, hostThreadStart, t) == 0) {
        pthread_detach(thread);
    } else {
        t->signal();
        t->release();
    }
}

}  // namespace

void ddp::onTitleThreadReady() {
    std::vector<Object*> ready;
    {
        std::lock_guard<std::mutex> lock(g_pendingLock);
        ready.swap(g_pending);
    }
    for (Object* t : ready) startThread(t);
}

HANDLE CreateThread(void*, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID param, DWORD, DWORD* tid) {
    auto* t = new Object;
    t->fn = fn;
    t->param = param;
    t->stack = stack;
    t->refs = 2;
    if (tid) *tid = 0;
    if (ddp::onTitleThread()) {
        startThread(t);
    } else {
        std::lock_guard<std::mutex> lock(g_pendingLock);
        g_pending.push_back(t);
    }
    return t;
}
HANDLE CreateEventW(void*, BOOL manualReset, BOOL initial, LPCWSTR) {
    auto* e = new Object;
    e->manualReset = manualReset != 0;
    e->signalled = initial != 0;
    return e;
}
BOOL SetEvent(HANDLE event) {
    if (!event) return FALSE;
    static_cast<Object*>(event)->signal();
    return TRUE;
}
DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    auto* o = static_cast<Object*>(h);
    if (!o) return WAIT_TIMEOUT;
    {
        // A thread that never started has nothing to wait for.
        std::lock_guard<std::mutex> lock(g_pendingLock);
        for (size_t i = 0; i < g_pending.size(); ++i) {
            if (g_pending[i] != o) continue;
            g_pending.erase(g_pending.begin() + long(i));
            o->signal();
            o->release();
            break;
        }
    }
    std::unique_lock<std::mutex> lock(o->mutex);
    const auto done = [o] { return o->signalled; };
    if (ms == INFINITE) {
        o->changed.wait(lock, done);
    } else if (!o->changed.wait_for(lock, std::chrono::milliseconds(ms), done)) {
        return WAIT_TIMEOUT;
    }
    if (!o->manualReset) o->signalled = false;
    return WAIT_OBJECT_0;
}
BOOL CloseHandle(HANDLE h) {
    if (!h) return FALSE;
    static_cast<Object*>(h)->release();
    return TRUE;
}

// ---- memory ---------------------------------------------------------------------------------------------------
void GetSystemInfo(SYSTEM_INFO* out) {
    out->dwPageSize = 0x1000;
    out->dwAllocationGranularity = 0x10000;
}

SIZE_T VirtualQuery(const void* at, MEMORY_BASIC_INFORMATION* out, SIZE_T size) {
    if (!host() || size < sizeof(*out)) return 0;
    pengvin_memory_region_t r{};
    r.size = sizeof(r);
    if (!host()->regions.query(host()->regions.ctx, reinterpret_cast<uintptr_t>(at), &r)) return 0;
    out->BaseAddress = reinterpret_cast<void*>(r.base);
    out->AllocationBase = reinterpret_cast<void*>(r.allocation_base);
    out->AllocationProtect = r.allocation_protect;
    out->RegionSize = size_t(r.region_size);
    out->State = r.state;
    out->Protect = r.protect;
    out->Type = r.kind;
    return sizeof(*out);
}

namespace {
int linuxProtection(DWORD protect) {
    switch (protect & 0xFF) {
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE:
    case PAGE_WRITECOPY: return PROT_READ | PROT_WRITE;
    case PAGE_EXECUTE: return PROT_EXEC;
    case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE:
    case PAGE_EXECUTE_WRITECOPY: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: return PROT_NONE;
    }
}
std::mutex g_blocksLock;
std::unordered_map<void*, SIZE_T> g_blocks;  // VirtualAlloc blocks and their sizes
}  // namespace

// `at` is a wish on Linux and a demand here, as on Windows: null when something else is mapped there.
void* VirtualAlloc(void* at, SIZE_T size, DWORD, DWORD protect) {
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS | (at ? MAP_FIXED_NOREPLACE : 0);
    void* p = mmap(at, size, linuxProtection(protect), flags, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    if (at && p != at) {  // kernel older than MAP_FIXED_NOREPLACE
        munmap(p, size);
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_blocksLock);
    g_blocks[p] = size;
    return p;
}
BOOL VirtualFree(void* at, SIZE_T, DWORD) {  // MEM_RELEASE of a whole VirtualAlloc block
    std::lock_guard<std::mutex> lock(g_blocksLock);
    const auto it = g_blocks.find(at);
    if (it == g_blocks.end()) return FALSE;
    munmap(at, it->second);
    g_blocks.erase(it);
    return TRUE;
}
BOOL VirtualProtect(void* at, SIZE_T size, DWORD protect, DWORD* old) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(at, &mi, sizeof(mi)) || mi.State != MEM_COMMIT) return FALSE;
    const uintptr_t start = reinterpret_cast<uintptr_t>(at) & ~uintptr_t(0xFFF);
    const uintptr_t end = (reinterpret_cast<uintptr_t>(at) + size + 0xFFF) & ~uintptr_t(0xFFF);
    if (mprotect(reinterpret_cast<void*>(start), end - start, linuxProtection(protect)) != 0) return FALSE;
    if (old) *old = mi.Protect;
    return TRUE;
}
BOOL ReadProcessMemory(HANDLE, const void* at, void* out, SIZE_T size, SIZE_T* got) {
    const bool ok = ddp::read(reinterpret_cast<uintptr_t>(at), out, size);
    if (got) *got = ok ? size : 0;
    return ok;
}
BOOL GetProcessMemoryInfo(HANDLE, PROCESS_MEMORY_COUNTERS*, DWORD) { return FALSE; }

// ---- modules ---------------------------------------------------------------------------------------------------
BOOL GetModuleHandleExW(DWORD, LPCWSTR address, HMODULE* out) {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<const void*>(address), &info) || !info.dli_fname) return FALSE;
    void* self = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    if (out) *out = self;
    return self != nullptr;
}
HMODULE GetModuleHandleW(LPCWSTR) { return nullptr; }
DWORD GetLastError() { return DWORD(errno); }

namespace {
struct XInputState {  // XINPUT_STATE
    DWORD packet;
    WORD buttons;
    BYTE leftTrigger, rightTrigger;
    SHORT thumbs[4];
};
DWORD xinputGetState(DWORD user, XInputState* out) {
    constexpr DWORD kNotConnected = 1167;  // ERROR_DEVICE_NOT_CONNECTED
    pengvin_pad_t pad{};
    if (!host() || !out || !host()->input.pad_state(user, &pad)) return kNotConnected;
    static const struct { uint32_t from; WORD to; } kMap[] = {
        {PENGVIN_PAD_DPAD_UP, 0x0001},      {PENGVIN_PAD_DPAD_DOWN, 0x0002},      {PENGVIN_PAD_DPAD_LEFT, 0x0004},
        {PENGVIN_PAD_DPAD_RIGHT, 0x0008},   {PENGVIN_PAD_MENU, 0x0010},           {PENGVIN_PAD_VIEW, 0x0020},
        {PENGVIN_PAD_LEFT_THUMB, 0x0040},   {PENGVIN_PAD_RIGHT_THUMB, 0x0080},    {PENGVIN_PAD_LEFT_SHOULDER, 0x0100},
        {PENGVIN_PAD_RIGHT_SHOULDER, 0x0200}, {PENGVIN_PAD_A, 0x1000},            {PENGVIN_PAD_B, 0x2000},
        {PENGVIN_PAD_X, 0x4000},            {PENGVIN_PAD_Y, 0x8000},
    };
    *out = XInputState{};
    for (const auto& m : kMap)
        if (pad.buttons & m.from) out->buttons = WORD(out->buttons | m.to);
    out->leftTrigger = BYTE(pad.left_trigger * 255.f);
    out->rightTrigger = BYTE(pad.right_trigger * 255.f);
    return ERROR_SUCCESS;
}
int g_xinputModule = 0;
}  // namespace

HMODULE LoadLibraryW(LPCWSTR name) { return std::wcscmp(name, L"xinput1_4.dll") == 0 ? &g_xinputModule : nullptr; }
void* GetProcAddress(HMODULE module, const char* name) {
    if (module != &g_xinputModule || std::strcmp(name, "XInputGetState") != 0) return nullptr;
    return reinterpret_cast<void*>(&xinputGetState);
}

// ---- files and text ---------------------------------------------------------------------------------------------
DWORD GetFileAttributesW(LPCWSTR path) {
    std::error_code ec;
    const auto st = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::exists(st)) return INVALID_FILE_ATTRIBUTES;
    return std::filesystem::is_directory(st) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}
DWORD GetEnvironmentVariableA(const char* name, char* out, DWORD size) {
    const char* v = std::getenv(name);
    if (!v) return 0;
    const size_t n = std::strlen(v);
    if (n >= size) return DWORD(n + 1);
    std::memcpy(out, v, n + 1);
    return DWORD(n);
}

int MultiByteToWideChar(UINT, DWORD, const char* s, int n, wchar_t* out, int cap) {
    int made = 0;
    const auto put = [&](uint32_t c) {
        if (out && made < cap) out[made] = wchar_t(c);
        ++made;
    };
    const size_t len = n < 0 ? std::strlen(s) + 1 : size_t(n);
    for (size_t i = 0; i < len;) {
        const auto b = uint8_t(s[i]);
        const int more = b < 0x80 ? 0 : (b >> 5) == 6 ? 1 : (b >> 4) == 14 ? 2 : (b >> 3) == 30 ? 3 : -1;
        uint32_t c = more <= 0 ? b : b & (0x3Fu >> more);
        bool ok = more >= 0 && i + size_t(more) < len;
        for (int k = 1; ok && k <= more; ++k) {
            const auto t = uint8_t(s[i + size_t(k)]);
            ok = (t & 0xC0) == 0x80;
            c = c << 6 | (t & 0x3F);
        }
        if (!ok) {
            put(0xFFFD);
            ++i;
            continue;
        }
        put(c);
        i += size_t(more) + 1;
    }
    return out && made > cap ? 0 : made;
}
int WideCharToMultiByte(UINT, DWORD, const wchar_t* s, int n, char* out, int cap, const char*, BOOL*) {
    int made = 0;
    const auto put = [&](uint32_t b) {
        if (out && made < cap) out[made] = char(b);
        ++made;
    };
    const size_t len = n < 0 ? std::wcslen(s) + 1 : size_t(n);
    for (size_t i = 0; i < len; ++i) {
        auto c = uint32_t(s[i]);
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0xFFFD;
        if (c < 0x80) {
            put(c);
        } else if (c < 0x800) {
            put(0xC0 | c >> 6), put(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            put(0xE0 | c >> 12), put(0x80 | (c >> 6 & 0x3F)), put(0x80 | (c & 0x3F));
        } else {
            put(0xF0 | c >> 18), put(0x80 | (c >> 12 & 0x3F)), put(0x80 | (c >> 6 & 0x3F)), put(0x80 | (c & 0x3F));
        }
    }
    return out && made > cap ? 0 : made;
}
void OutputDebugStringA(const char* s) {
    if (s && *s && *s != '\n') ddp::hostLog(PENGVIN_LOG_DEBUG, s);
}

// ---- input -------------------------------------------------------------------------------------------------------
SHORT GetAsyncKeyState(int vk) { return host() && host()->input.is_key_down(uint8_t(vk)) ? SHORT(0x8000) : SHORT(0); }
HWND GetForegroundWindow() {
    static int window;
    return host() && host()->input.window_focused() ? &window : nullptr;
}
DWORD GetWindowThreadProcessId(HWND, DWORD* pid) {
    if (pid) *pid = GetCurrentProcessId();
    return 1;
}
