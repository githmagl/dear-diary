// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// ddp.h on the PengVIn host table: guarded memory, title threads, folders, playthrough check.
#include "internal.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>

#include <dirent.h>
#include <unistd.h>

#include "dear_diary_platform.h"
#include "dear_diary_rva.h"

namespace fs = std::filesystem;

namespace ddp {
namespace {

pengvin_host_api_t g_hostCopy{};
const pengvin_host_api_t* g_host = nullptr;
thread_local uint32_t t_faultSignal = 0;

constexpr const char* kTitleIdDir = "7952987A";

std::string trimmed(std::string s) {
    const char* ws = " \t\r\n";
    const size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(ws) - a + 1);
}

std::string fileText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return "";
    return trimmed(std::string(std::istreambuf_iterator<char>(f), {}));
}

}  // namespace

const pengvin_host_api_t* host() { return g_host; }

void setHost(const pengvin_host_api_t* api) {
    // An older PengVIn has a shorter table: read only what it has, the rest stays zero.
    g_hostCopy = pengvin_host_api_t{};
    std::memcpy(&g_hostCopy, api, std::min<size_t>(api->size, sizeof(g_hostCopy)));
    g_host = &g_hostCopy;
}

pengvin_utf8_t view(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }
std::string text(pengvin_utf8_t s) {
    return s.data ? std::string(reinterpret_cast<const char*>(s.data), s.len) : std::string();
}

void hostLog(pengvin_log_level_t level, const std::string& line) {
    if (g_host) g_host->log(g_host->ctx, level, view(line));
}

bool runGuarded(void (*fn)(uintptr_t), uintptr_t arg) {
    if (!g_host) {  // unit tests without a host
        fn(arg);
        return true;
    }
    uint32_t signal = 0;
    uintptr_t at = 0;
    if (g_host->memory_ext.run_guarded(g_host->memory_ext.ctx, fn, arg, &signal, &at)) return true;
    t_faultSignal = signal ? signal : 1;
    return false;
}
uint32_t lastFaultSignal() { return t_faultSignal; }

bool readable(uintptr_t address, size_t size) {
    return g_host && address >= 0x10000 && size != 0 && g_host->memory.is_readable(address, size);
}
bool read(uintptr_t address, void* out, size_t size) {
    return g_host && g_host->memory.read(address, static_cast<uint8_t*>(out), size);
}

uint8_t* nearPage() {
    if (!g_host || !g_host->title_base) return nullptr;
    return reinterpret_cast<uint8_t*>(g_host->code.near_alloc(g_host->code.ctx, 0x1000, 0x40));  // PAGE_EXECUTE_READWRITE
}

uint8_t* codeTail(size_t size) {
    if (!g_host || !g_host->title_base || size == 0 || size > 256) return nullptr;
    const uintptr_t base = g_host->title_base;
    uint32_t pe = 0, codeSize = 0, codeAt = 0, flags = 0;
    uint16_t optional = 0;
    if (!read(base + 0x3C, &pe, 4) || pe > 0x1000 || !read(base + pe + 0x14, &optional, 2)) return nullptr;
    const uintptr_t text = base + pe + 0x18 + optional;  // the first section header
    if (!read(text + 8, &codeSize, 4) || !read(text + 12, &codeAt, 4) || !read(text + 36, &flags, 4)) return nullptr;
    if (!(flags & 0x20000000)) return nullptr;  // IMAGE_SCN_MEM_EXECUTE
    const uintptr_t last = base + codeAt + codeSize, end = (last + 0xFFF) & ~uintptr_t(0xFFF);
    const uintptr_t at = (end - size) & ~uintptr_t(0xF);
    uint8_t now[256];
    if (at < last || !read(at, now, size)) return nullptr;
    for (size_t i = 0; i < size; ++i)
        if (now[i] != 0) return nullptr;
    return reinterpret_cast<uint8_t*>(at);
}

bool texelsRewritten(uintptr_t address, size_t size) {
    struct ResourceDesc {  // D3D12_RESOURCE_DESC
        uint32_t dimension;
        uint64_t alignment, width;
        uint32_t height;
        uint16_t depth, mips;
        uint32_t format, samples, quality, layout, flags;
    };
    static_assert(sizeof(ResourceDesc) == 0x38);
    using CreateAt = int32_t(DD_GAMEABI*)(void* device, uint64_t address, const ResourceDesc* desc, uint32_t layout, const void* clear,
                                          const void* iid, void** out);
    using Unmap = void(DD_GAMEABI*)(void* resource, uint32_t subresource, const void* written);
    using Release = uint32_t(DD_GAMEABI*)(void* resource);
    if (!g_host || !readable(address, size)) return false;
    const uintptr_t base = g_host->title_base;
    void* device = *reinterpret_cast<void**>(base + deardiary_rva::kD3dDevicePtrRva);
    if (!device) return false;
    const ResourceDesc desc{1, 0, size, 1, 1, 1, 0, 1, 0, 1, 0};  // a buffer, row major
    void* buffer = nullptr;
    const auto create = reinterpret_cast<CreateAt>((*reinterpret_cast<uintptr_t**>(device))[0x428 / 8]);
    if (create(device, address, &desc, 0, nullptr, reinterpret_cast<const void*>(base + deardiary_rva::kIidD3d12ResourceRva), &buffer) < 0 || !buffer)
        return false;
    const uintptr_t* methods = *reinterpret_cast<uintptr_t**>(buffer);
    reinterpret_cast<Unmap>(methods[9])(buffer, 0, nullptr);  // the whole of it was written
    reinterpret_cast<Release>(methods[2])(buffer);
    return true;
}

uintptr_t gameTls() { return g_host ? g_host->memory.title_tls_block() : 0; }
bool onTitleThread() { return g_host && g_host->memory.win32_tid() != 0 && gameTls() != 0; }

uint64_t frameCount() {
    if (!g_host || g_host->title_timestamp != deardiary_rva::kGameBuild1021) return 0;
    return __atomic_load_n(reinterpret_cast<const uint32_t*>(g_host->title_base + deardiary_rva::kFrameNumberRva), __ATOMIC_RELAXED);
}

bool systemLanguageIsEnglish() {
    // DEARDIARY_LANG as on Windows, then the locale in the order the C library resolves the messages language.
    for (const char* name : {"DEARDIARY_LANG", "LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* v = std::getenv(name);
        if (v && *v) return !((v[0] == 'i' || v[0] == 'I') && (v[1] == 't' || v[1] == 'T' || v[1] == 0));
    }
    return true;
}

std::wstring diaryDir() {
    static const std::wstring dir = [] {
        fs::path d = fs::u8path(g_host ? text(g_host->data_dir) : std::string(".")) / "save_diary";
        std::error_code ec;
        fs::create_directories(d, ec);
        return d.wstring() + L"/";
    }();
    return dir;
}

fs::path titleSavesDir(std::string& how) {
    // PengVIn keeps <saves>/7952987A/instance.lock open while the title runs: that is the folder of this very
    // process, whatever profile or path the player set.
    if (DIR* d = opendir("/proc/self/fd")) {
        std::string found;
        while (const dirent* e = readdir(d)) {
            char target[4096];
            const std::string link = std::string("/proc/self/fd/") + e->d_name;
            const ssize_t n = readlink(link.c_str(), target, sizeof(target));
            if (n <= 0 || n >= ssize_t(sizeof(target))) continue;
            const fs::path p = fs::u8path(std::string(target, size_t(n)));
            if (p.filename() == "instance.lock" && p.parent_path().filename() == kTitleIdDir) {
                found = p.parent_path().u8string();
                break;
            }
        }
        closedir(d);
        if (!found.empty()) {
            how = "PengVIn instance.lock";
            return fs::u8path(found) / "saves";
        }
    }
    return {};
}

std::string saveRootBlockedWhy(const fs::path& root) {
    // pengvin-hle xgamesave.rs: <root>.playthroughs/active names the active playthrough (none or empty = the folder's
    // own); .main-pages/active is its page (none = 1).
    fs::path all = root;
    all += ".playthroughs";
    const std::string active = fileText(all / "active");
    if (!active.empty() && fs::is_directory(all / fs::u8path(active))) return "PengVIn's playthrough \"" + active + "\" is active";
    const std::string page = fileText(all / ".main-pages" / "active");
    if (!page.empty() && page != "1") return "PengVIn's save page " + page + " is shown";
    return "";
}

// ---- the title's import table -------------------------------------------------------------------------------
uintptr_t titleImport(const char* function) {
    if (!g_host) return 0;
    const uintptr_t base = g_host->title_base;
    const auto u32 = [&](uintptr_t at) {
        uint32_t v = 0;
        read(at, &v, 4);
        return v;
    };
    const uint32_t pe = u32(base + 0x3C);
    if (pe < 0x40 || pe > 0x1000) return 0;
    const uint32_t dir = u32(base + pe + 0x18 + 0x78);  // OptionalHeader64.DataDirectory[IMPORT].VirtualAddress
    if (!dir) return 0;
    for (uintptr_t desc = base + dir; u32(desc + 0x0C) != 0; desc += 0x14) {
        const uint32_t names = u32(desc), slots = u32(desc + 0x10);
        if (!names || !slots) continue;
        for (uint32_t i = 0; i < 4096; ++i) {
            uint64_t entry = 0;
            if (!read(base + names + 8ull * i, &entry, 8) || entry == 0) break;
            if (entry >> 63) continue;  // by ordinal
            char name[64] = {};
            if (!read(base + uint32_t(entry) + 2, name, sizeof(name) - 1)) continue;
            if (std::strcmp(name, function) != 0) continue;
            uint64_t fn = 0;
            return read(base + slots + 8ull * i, &fn, 8) ? uintptr_t(fn) : 0;
        }
    }
    return 0;
}

}  // namespace ddp
