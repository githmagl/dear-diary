// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// The part of <windows.h> Dear Diary's shared sources use, for the PengVIn build only (pengvin/build.sh puts this
// folder first on the include path). Semantics as on Windows; implementation in pengvin/src/win32_shim.cpp, on top of
// the PengVIn mod ABI and Linux. Not a general Win32 layer: a function that is missing here is one the build must not use.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>

#include <pthread.h>

#include "ddp.h"

#define WINAPI
#define CALLBACK
#define APIENTRY
#define __cdecl
#define __fastcall __attribute__((ms_abi))
#define __declspec(x)

typedef int BOOL;
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef int16_t SHORT;
typedef int32_t LONG;
typedef long long LONG64;
typedef void* HANDLE;
typedef void* HMODULE;
typedef void* HWND;
typedef void* LPVOID;
typedef uintptr_t ULONG_PTR;
typedef size_t SIZE_T;
typedef const wchar_t* LPCWSTR;
typedef wchar_t WCHAR;
typedef void* HKL;
typedef void* HHOOK;
typedef union LARGE_INTEGER {
    long long QuadPart;
} LARGE_INTEGER;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define MAX_PATH 260
#define INFINITE 0xFFFFFFFFu
#define ERROR_SUCCESS 0u
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define CP_UTF8 65001u
#define WM_APP 0x8000u

// ---- time, threads, waiting ---------------------------------------------------------------------------------
void Sleep(DWORD ms);
uint64_t GetTickCount64();
BOOL QueryPerformanceFrequency(LARGE_INTEGER* out);
BOOL QueryPerformanceCounter(LARGE_INTEGER* out);
DWORD GetCurrentThreadId();
DWORD GetCurrentProcessId();
HANDLE GetCurrentProcess();
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
// A thread of the title's (TEB, title TLS), made by the title's own CreateThread; it starts once the title's first
// thread runs. See win32_shim.cpp.
HANDLE CreateThread(void* attributes, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID param, DWORD flags, DWORD* tid);
HANDLE CreateEventW(void* attributes, BOOL manualReset, BOOL initial, LPCWSTR name);
BOOL SetEvent(HANDLE event);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
BOOL CloseHandle(HANDLE h);
BOOL SwitchToThread();
#define YieldProcessor() __builtin_ia32_pause()

// ---- slim reader / writer locks -------------------------------------------------------------------------------
typedef pthread_rwlock_t SRWLOCK;
#define SRWLOCK_INIT PTHREAD_RWLOCK_INITIALIZER
inline void AcquireSRWLockExclusive(SRWLOCK* l) { pthread_rwlock_wrlock(l); }
inline void ReleaseSRWLockExclusive(SRWLOCK* l) { pthread_rwlock_unlock(l); }
inline void AcquireSRWLockShared(SRWLOCK* l) { pthread_rwlock_rdlock(l); }
inline void ReleaseSRWLockShared(SRWLOCK* l) { pthread_rwlock_unlock(l); }
inline BOOL TryAcquireSRWLockExclusive(SRWLOCK* l) { return pthread_rwlock_trywrlock(l) == 0; }

// ---- interlocked ----------------------------------------------------------------------------------------------
inline LONG InterlockedCompareExchange(volatile LONG* at, LONG desired, LONG expected) {
    return __sync_val_compare_and_swap(at, expected, desired);
}
inline LONG64 InterlockedCompareExchange64(volatile LONG64* at, LONG64 desired, LONG64 expected) {
    return __sync_val_compare_and_swap(at, expected, desired);
}
inline LONG64 InterlockedExchange64(volatile LONG64* at, LONG64 v) { return __atomic_exchange_n(at, v, __ATOMIC_SEQ_CST); }
inline void* InterlockedExchangePointer(void* volatile* at, void* v) { return __atomic_exchange_n(at, v, __ATOMIC_SEQ_CST); }

// ---- memory ---------------------------------------------------------------------------------------------------
#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define MEM_RELEASE 0x8000u
#define MEM_FREE 0x10000u
#define PAGE_NOACCESS 0x01u
#define PAGE_READONLY 0x02u
#define PAGE_READWRITE 0x04u
#define PAGE_WRITECOPY 0x08u
#define PAGE_EXECUTE 0x10u
#define PAGE_EXECUTE_READ 0x20u
#define PAGE_EXECUTE_READWRITE 0x40u
#define PAGE_EXECUTE_WRITECOPY 0x80u
#define PAGE_GUARD 0x100u
typedef struct MEMORY_BASIC_INFORMATION {
    void* BaseAddress;
    void* AllocationBase;
    DWORD AllocationProtect;
    SIZE_T RegionSize;
    DWORD State;
    DWORD Protect;
    DWORD Type;
} MEMORY_BASIC_INFORMATION;
typedef struct SYSTEM_INFO {
    DWORD dwPageSize;
    DWORD dwAllocationGranularity;
} SYSTEM_INFO;
void GetSystemInfo(SYSTEM_INFO* out);
SIZE_T VirtualQuery(const void* at, MEMORY_BASIC_INFORMATION* out, SIZE_T size);
void* VirtualAlloc(void* at, SIZE_T size, DWORD type, DWORD protect);
BOOL VirtualFree(void* at, SIZE_T size, DWORD type);
BOOL VirtualProtect(void* at, SIZE_T size, DWORD protect, DWORD* old);
BOOL ReadProcessMemory(HANDLE process, const void* at, void* out, SIZE_T size, SIZE_T* got);
inline BOOL FlushInstructionCache(HANDLE, const void*, SIZE_T) { return TRUE; }  // x86-64: coherent

// ---- modules ---------------------------------------------------------------------------------------------------
#define GET_MODULE_HANDLE_EX_FLAG_PIN 1u
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 4u
BOOL GetModuleHandleExW(DWORD flags, LPCWSTR address, HMODULE* out);  // pins this .so
HMODULE GetModuleHandleW(LPCWSTR name);
HMODULE LoadLibraryW(LPCWSTR name);  // "xinput1_4.dll": the pads PengVIn reads, as XInputGetState shows them
void* GetProcAddress(HMODULE module, const char* name);
DWORD GetLastError();
inline DWORD GetExceptionCode() { return ::ddp::lastFaultSignal(); }  // inside a DD_EXCEPT block

// ---- files and text ---------------------------------------------------------------------------------------------
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
DWORD GetFileAttributesW(LPCWSTR path);
DWORD GetEnvironmentVariableA(const char* name, char* out, DWORD size);
int MultiByteToWideChar(UINT cp, DWORD flags, const char* s, int n, wchar_t* out, int cap);
int WideCharToMultiByte(UINT cp, DWORD flags, const wchar_t* s, int n, char* out, int cap, const char*, BOOL*);
void OutputDebugStringA(const char* s);

// ---- input -------------------------------------------------------------------------------------------------------
#define VK_BACK 0x08
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_UP 0x26
#define VK_DOWN 0x28
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
SHORT GetAsyncKeyState(int vk);
HWND GetForegroundWindow();  // non-null while the title's window has the focus
DWORD GetWindowThreadProcessId(HWND window, DWORD* pid);
