// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Is the mapped game image the one the RVAs of dear_diary_rva.h belong to?
//
// Native runners (larp-more-better 0.9, Tequila, Vodka Continued) convert the player's own exe and append PE sections
// to it: the build stamp and every original section stay, only SizeOfImage grows. Such an image is accepted when the
// section table proves it; the byte signatures at each hook site are still checked by the callers.
#pragma once

#include <cstdint>
#include <cstring>

#include "dear_diary_rva.h"

namespace deardiary_image {

enum class Match { Unreadable, OtherBuild, OtherLayout, Original, Extended };
inline bool supported(Match m) { return m == Match::Original || m == Match::Extended; }

struct Section { char name[9]; uint32_t rva; };
// Section table of build 1794606036 (game_scarlett_master.exe, SizeOfImage 0x0B06D000)
constexpr Section kSections[] = {
    {".text", 0x00001000},  {".rdata", 0x05F41000}, {".data", 0x067E2000},  {".pdata", 0x0ABCF000},
    {".retplne", 0x0AF3C000}, {".tls", 0x0AF3D000}, {".voltbl", 0x0AF3F000}, {".xbld", 0x0AF40000},
    {".reloc", 0x0AF41000}, {".xbld", 0x0B06C000},
};
constexpr uint32_t kSectionCount = sizeof(kSections) / sizeof(kSections[0]);
constexpr uint32_t kTextVirtualSize = 0x05F3F966;
constexpr uint32_t kMaxExtraImage = 0x10000000;  // 256 MB of appended sections; the largest one seen adds 5 MB

struct Info { uint32_t stamp = 0, size = 0; };

// read(rva, out, n): copies n bytes of the mapped image, false when they are not readable.
template <class Read>
Match check(Read read, Info* info = nullptr) {
    using namespace deardiary_rva;
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!read(0x3Cu, &pe, 4u) || pe < 0x40 || pe > 0x1000 || !read(pe + 8, &stamp, 4u) || !read(pe + 0x18 + 0x38, &size, 4u))
        return Match::Unreadable;
    if (info) *info = {stamp, size};
    if (stamp != kGameBuild1021) return Match::OtherBuild;
    if (size == kImageSize) return Match::Original;
    if (size < kImageSize || size - kImageSize > kMaxExtraImage) return Match::OtherLayout;

    uint16_t count = 0, optional = 0;
    if (!read(pe + 6, &count, 2u) || !read(pe + 20, &optional, 2u)) return Match::Unreadable;
    if (count <= kSectionCount || count > 96) return Match::OtherLayout;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t s[16] = {};  // Name[8], VirtualSize, VirtualAddress
        if (!read(pe + 24 + optional + 40 * i, s, 16u)) return Match::Unreadable;
        uint32_t vsize = 0, rva = 0;
        std::memcpy(&vsize, s + 8, 4);
        std::memcpy(&rva, s + 12, 4);
        if (i >= kSectionCount) {
            if (rva < kImageSize || rva >= size) return Match::OtherLayout;
        } else if (rva != kSections[i].rva || std::memcmp(s, kSections[i].name, 8) != 0 || (i == 0 && vsize != kTextVirtualSize)) {
            return Match::OtherLayout;
        }
    }
    return Match::Extended;
}

}  // namespace deardiary_image
