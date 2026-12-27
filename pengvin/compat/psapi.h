// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// See windows.h in this folder. Only the E2E pause timing of the replay UI reads it.
#pragma once
#include "windows.h"
typedef struct PROCESS_MEMORY_COUNTERS {
    DWORD cb;
    SIZE_T WorkingSetSize;
} PROCESS_MEMORY_COUNTERS;
typedef struct PROCESS_MEMORY_COUNTERS_EX {
    DWORD cb;
    SIZE_T WorkingSetSize;
    SIZE_T PrivateUsage;
} PROCESS_MEMORY_COUNTERS_EX;
BOOL GetProcessMemoryInfo(HANDLE process, PROCESS_MEMORY_COUNTERS* out, DWORD size);
