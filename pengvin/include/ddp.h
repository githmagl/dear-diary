// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Dear Diary on PengVIn: what the shared sources ask of the platform layer (pengvin/src). Included through
// include/dear_diary_platform.h, only with DEARDIARY_PENGVIN.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <type_traits>
#include <vector>

namespace deardiary_txd {
struct PreviewRequest;
}
namespace deardiary_capture {
struct MapPoint;
}

namespace ddp {

// ---- title memory -------------------------------------------------------------------------------------
// Runs fn(arg) with faults caught (memory_ext.run_guarded, any thread, nestable); false when it faulted.
bool runGuarded(void (*fn)(uintptr_t), uintptr_t arg);
// Signal and address of this thread's last fault caught by runGuarded.
uint32_t lastFaultSignal();

template <typename F>
bool guarded(F&& body) {
    using Fn = std::remove_reference_t<F>;
    return runGuarded([](uintptr_t p) { (*reinterpret_cast<Fn*>(p))(); }, reinterpret_cast<uintptr_t>(&body));
}

bool readable(uintptr_t address, size_t size);
bool read(uintptr_t address, void* out, size_t size);
// Tells PengVIn the CPU rewrote the texels at `address`: a buffer laid there is unmapped and let go. Title thread only,
// inside guarded().
bool texelsRewritten(uintptr_t address, size_t size);
// A new executable page within rel32 reach of the whole image (below it as a rule: PengVIn and the title fill the space
// above); null when there is none. Never freed.
uint8_t* nearPage();
// `size` unused (zero) bytes at the very end of the image's code pages, past the last function; null when they are not.
// The same ones at every call.
uint8_t* codeTail(size_t size);

// ---- title threads --------------------------------------------------------------------------------------
// The title's static TLS block of the calling thread, 0 on a thread that is not the title's. LarpCity finds it as
// gs:[0x58][5]; PengVIn's own loader picks the index, so the host is asked instead.
uintptr_t gameTls();
// Whether the calling thread can run title code (it has a TEB and the title's TLS).
bool onTitleThread();

// ---- frames ---------------------------------------------------------------------------------------------
// The title's own frame counter: it goes on while the pause menu is up.
uint64_t frameCount();

// ---- settings and folders ---------------------------------------------------------------------------------
bool systemLanguageIsEnglish();
std::wstring diaryDir();  // <mod data folder>/save_diary/, made if missing

// The folder PengVIn keeps this title's saves in (<saves>/7952987A/saves), and how it was found; empty when unknown.
std::filesystem::path titleSavesDir(std::string& how);
// Why Dear Diary must not touch the containers in `root` now ("" = it may): PengVIn is serving the title another
// playthrough or another page of saves, whose slots are not the ones in `root`.
std::string saveRootBlockedWhy(const std::filesystem::path& root);

// ---- frame capture (pengvin/src/capture.cpp) -----------------------------------------------------------------
struct RawFrame {
    int w = 0, h = 0;
    uint64_t atMs = 0;             // steady clock, when the frame was asked for
    float px = 0.f, py = 0.f;      // player position given with the request
    std::vector<uint8_t> bgra;     // top-down, B G R X
};
// The next presented frame, at the title's own resolution, without PengVIn's overlay; waits up to ~1.5 s.
bool grabFrame(RawFrame& out);
// Asks for one frame without waiting; the last two that arrived are kept until taken.
void requestSnapshot(float px, float py);
std::vector<RawFrame> takeSnapshots();

// ---- images (pengvin/src/render.cpp) --------------------------------------------------------------------------
bool writeJpeg(const std::wstring& path, const uint8_t* bgra, int w, int h, int quality);  // atomic (.ddtmp + rename)
bool renderPreviewRgba(const deardiary_txd::PreviewRequest& req, int w, int h, std::vector<uint8_t>& rgba);
bool renderMinimapBgra(const std::vector<deardiary_capture::MapPoint>& pts, double minX, double maxX, double minY,
                       double maxY, int w, int h, std::vector<uint8_t>& bgra);

}  // namespace ddp
