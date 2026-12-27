// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// The card over the game's own Save/Load page (src/dear_diary_overlay.cpp, a GDI+ layered window) is not part of the
// PengVIn build: the native Load Game page shows the same data. Same interface, nothing drawn.
#include <windows.h>

namespace savediary_overlay {
struct CardData;
void update(const CardData&) {}
void destroy() {}
int hitTest(int, int) { return 0; }
void makeThreadDpiAware() {}
}  // namespace savediary_overlay
