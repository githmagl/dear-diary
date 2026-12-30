// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Which game images are accepted (include/dear_diary_image.h). Arguments: real exe files to check as well; the
// header of the file is the header the loader maps.
#include "dear_diary_image.h"

#include <cstdio>
#include <vector>

using namespace deardiary_image;

static int g_ok = 0, g_failed = 0;
#define CHECK(c) do { if (c) ++g_ok; else { ++g_failed; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

struct Image {
    std::vector<uint8_t> d = std::vector<uint8_t>(0x1000);
    uint32_t pe = 0x80;
    template <class T> void put(size_t at, T v) { std::memcpy(&d[at], &v, sizeof v); }
    size_t sec(uint32_t i) const { return pe + 24 + 0xF0 + 40 * i; }
    void section(uint32_t i, const char* name, uint32_t rva, uint32_t vsize) {
        std::memset(&d[sec(i)], 0, 40);
        std::memcpy(&d[sec(i)], name, strnlen(name, 8));
        put(sec(i) + 8, vsize);
        put(sec(i) + 12, rva);
    }
    Image(uint32_t size, std::vector<uint32_t> extra) {
        put(0x3C, pe);
        put(pe + 6, uint16_t(kSectionCount + extra.size()));
        put(pe + 8, deardiary_rva::kGameBuild1021);
        put(pe + 20, uint16_t(0xF0));
        put(pe + 0x18 + 0x38, size);
        for (uint32_t i = 0; i < kSectionCount; ++i) section(i, kSections[i].name, kSections[i].rva, i ? 0x100 : kTextVirtualSize);
        for (uint32_t i = 0; i < extra.size(); ++i) section(kSectionCount + i, ".extra", extra[i], 0x1000);
    }
    Match check(Info* info = nullptr) const {
        return deardiary_image::check([this](uint32_t rva, void* out, uint32_t n) {
            if (rva > d.size() || n > d.size() - rva) return false;
            std::memcpy(out, &d[rva], n);
            return true;
        }, info);
    }
};

int main(int argc, char** argv) {
    constexpr uint32_t kSize = deardiary_rva::kImageSize;
    CHECK(Image(kSize, {}).check() == Match::Original);
    CHECK(Image(0x0B073000, {kSize, kSize + 0x1000}).check() == Match::Extended);  // Tequila / Vodka Continued Native
    CHECK(Image(0x0B545000, {0x0B06D000, 0x0B0EE000, 0x0B0F6000, 0x0B0FC000, 0x0B46C000}).check() == Match::Extended);  // LMB 0.9.1

    { Image i(0x0B073000, {kSize}); i.put(i.pe + 8, uint32_t(0x6AF783D5)); Info info;
      CHECK(i.check(&info) == Match::OtherBuild); CHECK(info.stamp == 0x6AF783D5 && info.size == 0x0B073000); }
    CHECK(Image(kSize - 0x1000, {}).check() == Match::OtherLayout);
    CHECK(Image(0x0B073000, {}).check() == Match::OtherLayout);                      // grown without a new section
    CHECK(Image(kSize + kMaxExtraImage + 0x1000, {kSize}).check() == Match::OtherLayout);
    CHECK(Image(0x0B073000, {kSize - 0x1000}).check() == Match::OtherLayout);        // new section inside the original image
    CHECK(Image(0x0B073000, {0x0B073000}).check() == Match::OtherLayout);            // new section outside the image
    for (uint32_t s = 0; s < kSectionCount; ++s) {
        Image moved(0x0B073000, {kSize}), renamed(0x0B073000, {kSize});
        moved.put(moved.sec(s) + 12, kSections[s].rva + 0x1000);
        renamed.d[renamed.sec(s) + 1] ^= 1;
        CHECK(moved.check() == Match::OtherLayout);
        CHECK(renamed.check() == Match::OtherLayout);
    }
    { Image i(0x0B073000, {kSize}); i.put(i.sec(0) + 8, kTextVirtualSize + 1); CHECK(i.check() == Match::OtherLayout); }
    { Image i(0x0B073000, {kSize}); i.put(0x3C, uint32_t(0)); CHECK(i.check() == Match::Unreadable); }
    { Image i(0x0B073000, {kSize}); i.d.resize(i.sec(3)); CHECK(i.check() == Match::Unreadable); }

    for (int a = 1; a < argc; ++a) {
        FILE* f = std::fopen(argv[a], "rb");
        CHECK(f != nullptr);
        if (!f) continue;
        Image i(kSize, {});
        i.d.resize(0x3000);
        i.d.resize(std::fread(i.d.data(), 1, i.d.size(), f));
        std::fclose(f);
        Info info;
        const Match m = i.check(&info);
        std::printf("%s: stamp %08X size %08X -> %s\n", argv[a], info.stamp, info.size,
                    m == Match::Original ? "original" : m == Match::Extended ? "extended" : "refused");
        CHECK(supported(m));
    }
    std::printf("game image: %d ok, %d failed\n", g_ok, g_failed);
    return g_failed != 0;
}
