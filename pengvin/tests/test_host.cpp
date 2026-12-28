// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Loads the built libdear_diary.so with a stand-in PengVIn host (no title: base 0) and lets the worker run the Vault
// on a COPY of a saves folder:  test_host <mod folder> <data dir> <saves>/7952987A
// The save root is found through the open instance.lock, as in the game.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "pengvin_mod.h"

namespace fs = std::filesystem;
namespace {
int g_failed = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    g_failed += !ok;
}
std::string str(pengvin_utf8_t s) { return std::string(reinterpret_cast<const char*>(s.data), s.len); }
pengvin_utf8_t view(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }

std::mutex g_lock;
std::string g_log, g_toasts;
struct Setting {
    std::string key, label;
    pengvin_config_button_fn press = nullptr;
    uintptr_t user = 0;
    uint32_t value = 0, count = 0;
};
std::map<uint64_t, Setting> g_settings;
uint64_t add(Setting s) {
    const uint64_t id = g_settings.size() + 1;
    for (const auto& kv : g_settings) check(kv.second.key != s.key, "key used once: " + s.key);
    check(!s.key.empty() && s.key.size() <= 128 && !s.label.empty() && s.label.size() <= 256, "setting " + s.key + " = " + s.label);
    g_settings[id] = s;
    return id;
}
bool notReadable(uintptr_t, size_t) { return false; }
std::atomic<bool> g_paused{false};
std::atomic<uint32_t> g_asked{0};
pengvin_card_grab_notify_fn g_notify = nullptr;
uintptr_t g_notifyUser = 0;
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string modDir = argv[1], dataDir = argv[2], title = argv[3], id = "DearDiary";
    const int lock = open((title + "/instance.lock").c_str(), O_RDWR | O_CREAT, 0644);
    check(lock >= 0, "instance.lock open");

    pengvin_host_api_t h{};
    h.abi_version = PENGVIN_MOD_ABI_VERSION;
    h.size = sizeof(h);
    h.mod_id = view(id);
    h.mod_dir = view(modDir);
    h.data_dir = view(dataDir);
    h.log = [](uintptr_t, pengvin_log_level_t level, pengvin_utf8_t m) {
        std::lock_guard<std::mutex> l(g_lock);
        g_log += std::to_string(int(level)) + " " + str(m) + "\n";
    };
    h.toast = [](uintptr_t, pengvin_utf8_t m, uint32_t) {
        std::lock_guard<std::mutex> l(g_lock);
        g_toasts += str(m) + "\n--\n";
        if (m.len > 240) g_toasts += "TOO LONG\n";
    };
    h.config.register_bool = [](uintptr_t, pengvin_utf8_t k, pengvin_utf8_t n, pengvin_utf8_t d, bool v, pengvin_config_bool_fn, uintptr_t) {
        check(d.len <= 1024, "description length");
        return pengvin_config_id_t(add({str(k), str(n), nullptr, 0, v, 2}));
    };
    h.config.register_choice = [](uintptr_t, pengvin_utf8_t k, pengvin_utf8_t n, pengvin_utf8_t, const pengvin_utf8_t* o, size_t count,
                                  uint32_t v, pengvin_config_choice_fn, uintptr_t) {
        std::string all;
        for (size_t i = 0; i < count; ++i) all += (i ? " | " : "") + str(o[i]);
        return pengvin_config_id_t(add({str(k), str(n) + " [" + all + "]", nullptr, 0, v, uint32_t(count)}));
    };
    h.config.register_button = [](uintptr_t, pengvin_utf8_t k, pengvin_utf8_t n, pengvin_utf8_t, pengvin_config_button_fn f, uintptr_t u) {
        return pengvin_config_id_t(add({str(k), str(n), f, u, 0, 0}));
    };
    h.config.get_bool = [](uintptr_t, pengvin_config_id_t i) { return g_settings[i].value != 0; };
    h.config.get_choice = [](uintptr_t, pengvin_config_id_t i) { return g_settings[i].value; };
    h.natives.exists = [](uint64_t) { return false; };
    h.natives.invoke = [](uint64_t, const uint64_t*, size_t, uint64_t*, size_t) { return false; };
    h.memory.read = [](uintptr_t, uint8_t*, size_t) { return false; };
    h.memory.is_readable = notReadable;
    h.memory.title_tls_block = []() -> uintptr_t { return 0; };
    h.memory.win32_tid = []() -> uint32_t { return 0; };
    h.memory_ext.run_guarded = [](uintptr_t, pengvin_guarded_fn f, uintptr_t a, uint32_t*, uintptr_t*) {
        f(a);
        return true;
    };
    h.hooks.stage_call = [](uintptr_t, uintptr_t, uintptr_t, pengvin_hook_callback_fn, pengvin_hook_callback_fn, uintptr_t, const uint64_t*,
                            bool) { return false; };
    h.input.is_key_down = [](uint8_t) { return false; };
    h.input.pad_state = [](uint32_t, pengvin_pad_t*) { return false; };
    h.input.window_focused = [] { return true; };
    h.regions.query = [](uintptr_t, uintptr_t, pengvin_memory_region_t*) { return false; };
    h.pause_menu.claim_row = [](uintptr_t, uintptr_t) { return g_paused.load(); };
    h.gpu_ext.card_grab_set_notify = [](uintptr_t, pengvin_card_grab_notify_fn f, uintptr_t u) { g_notify = f, g_notifyUser = u; };
    h.gpu_ext.card_grab_request_cropped = [](uintptr_t, uint32_t seq, bool, const uint32_t (*)[4]) { g_asked = seq; };
    h.gpu_ext.card_grab_has_ready = [](uintptr_t) { return false; };
    h.gpu_ext.card_grab_take_cropped = [](uintptr_t, pengvin_card_grab_take_fn, uintptr_t) { return false; };

    void* so = dlopen((modDir + "/libdear_diary.so").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!so) {
        std::printf("FAIL dlopen: %s\n", dlerror());
        return 1;
    }
    using Entry = bool (*)(const pengvin_host_api_t*, pengvin_mod_callbacks_t*);
    const auto entry = reinterpret_cast<Entry>(dlsym(so, PENGVIN_MOD_ENTRY_SYMBOL));
    check(entry != nullptr, "entry point exported");
    pengvin_mod_callbacks_t cb{};
    cb.size = sizeof(cb);
    pengvin_host_api_t old = h;
    old.size = offsetof(pengvin_host_api_t, fibers);
    check(!entry(&old, &cb), "an older host is refused");
    h.size = 1624;  // PengVIn 0.3.1, ABI v1.6: the oldest one mod.toml promises
    // The table ends where an unreadable page starts: reading past it crashes here.
    const size_t page = size_t(sysconf(_SC_PAGESIZE));
    char* mem = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    mprotect(mem + page, page, PROT_NONE);
    auto* shortHost = reinterpret_cast<pengvin_host_api_t*>(mem + page - h.size);
    std::memcpy(static_cast<void*>(shortHost), &h, h.size);
    check(entry(shortHost, &cb), "entry on the oldest host");
    check(cb.tick && cb.shutdown, "callbacks set");

    for (int i = 0; i < 400; ++i) {  // 20 s at most, until the Vault has read the saves
        cb.tick(cb.user, uint32_t(i), 0.05, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::error_code ec;
        if (i > 60 && fs::exists(fs::path(dataDir) / "save_diary/diary_meta.json", ec) &&
            fs::exists(fs::path(dataDir) / "save_diary/leonida_map.jpg", ec))
            break;
    }
    for (const auto& kv : g_settings)
        if (kv.second.key == "status") kv.second.press(kv.second.user, kv.first);
    g_paused = true;
    cb.tick(cb.user, 1000, 0.05, false);
    const auto t0 = std::chrono::steady_clock::now();
    cb.shutdown(cb.user);
    check(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3), "shutdown is quick");

    std::error_code ec;
    const fs::path diary = fs::path(dataDir) / "save_diary";
    check(fs::exists(diary / "missions_catalog.json", ec), "catalogue put next to the Vault");
    check(fs::exists(diary / "leonida_map.jpg", ec), "minimap generated");
    std::lock_guard<std::mutex> l(g_lock);
    check(g_log.find("via PengVIn instance.lock") != std::string::npos, "save root found through instance.lock");
    check(g_toasts.find("TOO LONG") == std::string::npos, "toasts fit");
    std::printf("---- log\n%s---- toasts\n%s", g_log.c_str(), g_toasts.c_str());
    std::printf("%d failed\n", g_failed);
    return g_failed ? 1 : 0;  // the library's static destructors run too
}
