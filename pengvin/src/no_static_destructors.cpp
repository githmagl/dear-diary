// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// PengVIn never unloads a mod, and the process may end without the mod's shutdown (a crash handler, an exit() of the
// title) while the worker still runs. The shared sources' globals must outlive it, so this library registers no
// static destructor: its own __cxa_atexit, seen by nothing else (exports.map), forgets them. What has to be written is
// written by the worker as it goes and by the shutdown callback.
extern "C" __attribute__((visibility("hidden"))) int __cxa_atexit(void (*)(void*), void*, void*) noexcept { return 0; }
