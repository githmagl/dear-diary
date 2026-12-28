// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// pengvin_mod_entry: checks the host, puts the data files in place, starts the addon and its worker.
#include <cstddef>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "dear_diary_rva.h"
#include "internal.h"

namespace fs = std::filesystem;

namespace {

// The whole ABI v1.6 table, `abi` in mod.toml: the mod needs its regions, code and pause_menu. Not sizeof: a build
// with a newer pengvin_mod.h would refuse the older PengVIn versions that mod.toml promises.
constexpr size_t kHostSizeV1_6 = 1624;
static_assert(sizeof(pengvin_host_api_t) >= kHostSizeV1_6, "pengvin_mod.h older than ABI v1.6");
static_assert(offsetof(pengvin_host_api_t, regions) + sizeof(pengvin_host_api_t::regions) <= kHostSizeV1_6 &&
              offsetof(pengvin_host_api_t, code) + sizeof(pengvin_host_api_t::code) <= kHostSizeV1_6 &&
              offsetof(pengvin_host_api_t, pause_menu) + sizeof(pengvin_host_api_t::pause_menu) <= kHostSizeV1_6, "not in ABI v1.6");

bool sameContent(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    return fa && fb && std::equal(std::istreambuf_iterator<char>(fa), {}, std::istreambuf_iterator<char>(fb));
}

void putFile(const fs::path& from, const fs::path& to, bool replace) {
    std::error_code ec;
    if (!fs::is_regular_file(from, ec)) return;
    if (fs::exists(to, ec) && (!replace || sameContent(from, to))) return;
    fs::path tmp = to;
    tmp += ".ddtmp";
    fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
    if (!ec) fs::rename(tmp, to, ec);
    if (ec) ddp::hostLog(PENGVIN_LOG_WARN, "data file not copied: " + to.string() + ": " + ec.message());
}

// The catalogue files of the package go next to the Vault, where the storage reads them (as tools/deploy.sh does for
// the .asi); locations.txt is the player's to edit, so an existing one stays.
void seedDataFiles() {
    const fs::path package = fs::u8path(ddp::text(ddp::host()->mod_dir)) / "data";
    const fs::path diary = ddp::diaryDir();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(package, ec)) {
        if (e.path().extension() == ".json") putFile(e.path(), diary / e.path().filename(), true);
    }
    putFile(package / "locations.txt", diary.parent_path().parent_path() / "locations.txt", false);
}

void onTitleStart(uintptr_t, pengvin_regs_t*) { ddp::onTitleThreadReady(); }

// The worker has to be a title thread and should patch the script launcher before the game's main script starts, as
// the .asi does from DllMain: the first call the executable's entry point makes is hooked to start it.
bool hookTitleStart() {
    const pengvin_host_api_t* h = ddp::host();
    const uintptr_t base = h->title_base;
    uint32_t pe = 0, rva = 0;
    if (!base || !ddp::read(base + 0x3C, &pe, 4) || pe > 0x1000 || !ddp::read(base + pe + 0x28, &rva, 4) || !rva) return false;
    static const uint8_t kEntry[] = {0x48, 0x83, 0xEC, 0x28, 0xE8};  // sub rsp,28h ; call __security_init_cookie
    uint8_t now[9] = {};
    if (!ddp::read(base + rva, now, sizeof(now)) || std::memcmp(now, kEntry, sizeof(kEntry)) != 0) return false;
    int32_t rel = 0;
    std::memcpy(&rel, now + 5, 4);
    const uintptr_t site = base + rva + 4;
    return h->hooks.stage_call(h->hooks.ctx, site, uintptr_t(int64_t(site + 5) + rel), onTitleStart, nullptr, 0, nullptr, false);
}

void onTick(uintptr_t, uint32_t, double dt, bool) {
    try {
        ddp::onTitleThreadReady();  // nothing to do when the entry point hook ran
        ddp::tickAddon(dt);
    } catch (const std::exception& e) {
        ddp::hostLog(PENGVIN_LOG_ERROR, std::string("tick: ") + e.what());
    } catch (...) {
        ddp::hostLog(PENGVIN_LOG_ERROR, "tick: unknown exception");
    }
}

void onShutdown(uintptr_t) {
    try {
        ddp::stopAddon();
    } catch (...) {
        ddp::hostLog(PENGVIN_LOG_ERROR, "shutdown: exception");
    }
}

}  // namespace

extern "C" __attribute__((visibility("default"))) bool pengvin_mod_entry(const pengvin_host_api_t* host,
                                                                          pengvin_mod_callbacks_t* callbacks) {
    if (!host || !callbacks || host->abi_version != PENGVIN_MOD_ABI_VERSION || host->size < kHostSizeV1_6) return false;
    try {
        ddp::setHost(host);
        if (host->title_timestamp != deardiary_rva::kGameBuild1021)
            ddp::hostLog(PENGVIN_LOG_WARN, "another build of the game: only the Vault works, nothing is hooked");
        seedDataFiles();
        if (!ddp::startAddon()) return false;
        if (!hookTitleStart()) ddp::hostLog(PENGVIN_LOG_WARN, "entry point not as expected: the worker starts with the first script tick");
    } catch (const std::exception& e) {
        ddp::hostLog(PENGVIN_LOG_ERROR, std::string("start: ") + e.what());
        return false;
    } catch (...) {
        return false;
    }
    callbacks->user = 0;
    callbacks->tick = onTick;
    callbacks->shutdown = onShutdown;
    return true;
}
