// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Shared by the PengVIn platform sources only (the shared Dear Diary sources see ddp.h and windows.h).
#pragma once

#include <cstdint>
#include <string>

#include "ddp.h"
#include "pengvin_mod.h"

namespace ddp {

// The host's table (copied at entry, valid for the life of the process); null before pengvin_mod_entry.
const pengvin_host_api_t* host();
void setHost(const pengvin_host_api_t* api);

pengvin_utf8_t view(const std::string& s);
std::string text(pengvin_utf8_t s);
void hostLog(pengvin_log_level_t level, const std::string& line);

// A title thread is running us (first call of the title's entry point, or the script tick): starts the threads
// CreateThread was asked for before there was one.
void onTitleThreadReady();
// The title's import of a KERNEL32 function, 0 when it has none.
uintptr_t titleImport(const char* function);

// kerosene_host.cpp: the Kerosene addon API on PengVIn's settings, toasts and tick.
bool startAddon();
void tickAddon(double dt);
void stopAddon();

}  // namespace ddp
