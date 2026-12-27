// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// The functions of ViceHook's SDK (main.h) the shared sources use, on PengVIn's native table. The typed wrappers of
// natives.h run unchanged. Script thread only, inside the tick.
#include "main.h"

#include "internal.h"

namespace {
thread_local uint64_t t_native = 0;
thread_local uint64_t t_args[32];
thread_local size_t t_argc = 0;
thread_local uint64_t t_results[16];
}  // namespace

void nativeInit(uint64_t id) {
    t_native = id;
    t_argc = 0;
}
void nativePush64(uint64_t cell) {
    if (t_argc < 32) t_args[t_argc++] = cell;
}
uint64_t* nativeCall() {
    std::memset(t_results, 0, sizeof(t_results));
    if (!ddp::host()->natives.invoke(t_native, t_args, t_argc, t_results, 16)) std::memset(t_results, 0, sizeof(t_results));
    return t_results;
}
BOOL nativeExists(uint64_t id) { return ddp::host()->natives.exists(id); }

// Only the standalone .asi registers a script; here the tick drives everything.
void scriptRegister(HMODULE, void (*)()) {}
void scriptUnregister(HMODULE) {}
void scriptWait(DWORD) {}

void logLine(const char* utf8) { ddp::hostLog(PENGVIN_LOG_INFO, utf8 ? utf8 : ""); }
void* getGameBase() { return reinterpret_cast<void*>(ddp::host()->title_base); }
uint32_t getGameVersion() { return ddp::host()->title_timestamp; }
