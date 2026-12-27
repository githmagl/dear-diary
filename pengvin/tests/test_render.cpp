// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Draws the preview and the minimap with sample data and writes them as JPEG for a look: test_render <out dir>
#include <cstdio>
#include <cstdlib>

#include "ddp.h"
#include "dear_diary_capture.h"
#include "dear_diary_txd.h"

int main(int argc, char** argv) {
    const std::filesystem::path out = argc > 1 ? argv[1] : ".";
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        failed += !ok;
    };
    std::vector<deardiary_capture::MapPoint> pts;
    const char* regions[] = {"Vice City", "Leonida Keys", "Port Gellhorn", "Ambrosia", "Somewhere"};
    for (int i = 0; i < 400; ++i) {
        const int r = i % 5;
        pts.push_back({-6000.0 + r * 3000.0 + (i * 37 % 1500), -5000.0 + r * 2200.0 + (i * 91 % 1700), regions[r], r == 1 ? "Key Lento" : ""});
    }
    std::vector<uint8_t> bgra;
    const std::wstring map = (out / "map.jpg").wstring();
    check(ddp::renderMinimapBgra(pts, -8000, 9000, -7000, 7000, 640, 480, bgra) && bgra.size() == 640u * 480 * 4, "minimap drawn");
    check(ddp::writeJpeg(map, bgra.data(), 640, 480, 88), "minimap written");

    std::vector<uint8_t> shot(1920u * 1080 * 4);
    for (int y = 0; y < 1080; ++y)
        for (int x = 0; x < 1920; ++x) {
            uint8_t* p = &shot[(size_t(y) * 1920 + size_t(x)) * 4];
            const bool line = x % 120 < 4 || y % 120 < 4;
            p[0] = line ? 255 : uint8_t(x * 255 / 1920);
            p[1] = line ? 255 : uint8_t(y * 255 / 1080);
            p[2] = line ? 255 : 90;
            p[3] = 255;
        }
    const std::wstring shotPath = (out / "shot.jpg").wstring();
    check(ddp::writeJpeg(shotPath, shot.data(), 1920, 1080, 90), "screenshot written");

    deardiary_txd::PreviewRequest req;
    req.shotPath = shotPath;
    req.mapPath = map;
    req.title = "Capitolo 3 \xE2\x80\x94 Perch\xC3\xA9 no? (42,7%)";
    req.detailText = "\xE2\x80\xA2 Vice City, Ocean Beach\n\xE2\x80\xA2 22/12/2026 23:41 \xC2\xB7 Jason e Lucia\nUna descrizione molto lunga che deve "
                     "andare a capo da sola senza uscire dalla scheda, perch\xC3\xA9 il testo della missione pu\xC3\xB2 occupare pi\xC3\xB9 righe.";
    req.hasCoords = true;
    req.x = 1000, req.y = 500;
    req.mapMinX = -8000, req.mapMaxX = 9000, req.mapMinY = -7000, req.mapMaxY = 7000;
    req.starred = true;
    std::vector<uint8_t> rgba;
    auto save = [&](const char* name) {
        for (size_t i = 0; i < rgba.size(); i += 4) std::swap(rgba[i], rgba[i + 2]);
        return ddp::writeJpeg((out / name).wstring(), rgba.data(), 896, 840, 92);
    };
    check(ddp::renderPreviewRgba(req, 896, 840, rgba) && rgba.size() == 896u * 840 * 4, "preview drawn");
    // The grid's colour near the centre of the picture, not channel swapped: blue follows x, green follows y
    const uint8_t* mid = &rgba[(size_t(200) * 896 + 700) * 4];
    check(mid[0] > 60 && mid[0] < 130 && mid[2] > 150, "picture colours");
    check(save("preview.jpg"), "preview written");
    req.shotPath = L"/nonexistent.jpg";
    req.mapPath.clear();
    req.starred = false;
    req.english = true;
    check(ddp::renderPreviewRgba(req, 896, 840, rgba) && save("preview_none.jpg"), "preview without pictures");
    return failed ? 1 : 0;
}
