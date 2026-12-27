// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Software drawing of the save preview and of the Leonida minimap, and the JPEG files: what the Windows build does with
// GDI+ (src/dear_diary_txd.cpp, src/dear_diary_capture.cpp), same layout and colours. Runs on any thread.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>

#include "ddp.h"
#include "dear_diary_capture.h"
#include "dear_diary_txd.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace fs = std::filesystem;

namespace ddp {
namespace {

struct Color {
    uint8_t a, r, g, b;
};
struct Point {
    float x, y;
};
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

bool readFile(const fs::path& path, std::vector<uint8_t>& out, size_t limit) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && out.size() + n <= limit) out.insert(out.end(), buf, buf + n);
    const bool ok = n == 0 && !std::ferror(f) && !out.empty();
    std::fclose(f);
    return ok;
}

bool loadImage(const std::wstring& path, Image& out) {
    std::vector<uint8_t> file;
    if (path.empty() || !readFile(fs::path(path), file, size_t(64) << 20)) return false;
    int w = 0, h = 0, n = 0;
    if (!stbi_info_from_memory(file.data(), int(file.size()), &w, &h, &n) || w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
    stbi_uc* px = stbi_load_from_memory(file.data(), int(file.size()), &w, &h, &n, 4);
    if (!px) return false;
    out.w = w;
    out.h = h;
    out.rgba.assign(px, px + size_t(w) * size_t(h) * 4);
    stbi_image_free(px);
    return true;
}

// ---- fonts ------------------------------------------------------------------------------------------------
struct Font {
    std::vector<uint8_t> data;
    stbtt_fontinfo info{};
};
struct Fonts {
    // In order of preference; a later one only fills in glyphs the earlier ones lack.
    std::vector<Font> regular, bold;
};
const Fonts& fonts() {
    static Fonts loaded;
    static std::once_flag once;
    std::call_once(once, [] {
        static const char* const kRegular[] = {"NotoSans-Regular.ttf", "LiberationSans-Regular.ttf", "DejaVuSans.ttf"};
        static const char* const kBold[] = {"NotoSans-Bold.ttf", "LiberationSans-Bold.ttf", "DejaVuSans-Bold.ttf"};
        std::map<std::string, fs::path> found;
        std::vector<fs::path> roots = {"/usr/share/fonts", "/usr/local/share/fonts", "/run/host/usr/share/fonts"};
        if (const char* home = std::getenv("HOME")) roots.push_back(fs::path(home) / ".local/share/fonts");
        for (const fs::path& root : roots) {
            std::error_code ec;
            fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
            for (; !ec && it != end; it.increment(ec)) found.emplace(it->path().filename().string(), it->path());
        }
        auto load = [&found](const char* const (&names)[3], std::vector<Font>& to) {
            to.reserve(3);
            for (const char* n : names) {
                const auto f = found.find(n);
                if (f == found.end()) continue;
                to.emplace_back();
                Font& font = to.back();
                if (!readFile(f->second, font.data, size_t(32) << 20) ||
                    !stbtt_InitFont(&font.info, font.data.data(), stbtt_GetFontOffsetForIndex(font.data.data(), 0)))
                    to.pop_back();
            }
        };
        load(kRegular, loaded.regular);
        load(kBold, loaded.bold);
        if (loaded.bold.empty()) load(kRegular, loaded.bold);
    });
    return loaded;
}

std::vector<int> codepoints(const std::string& s) {
    std::vector<int> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        int cp = n == 1 ? (c < 0x80 ? c : '?') : c & (0x7F >> n);
        for (int k = 1; k < n; ++k) cp = i + size_t(k) < s.size() ? (cp << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3F) : '?';
        out.push_back(cp);
        i += size_t(n);
    }
    return out;
}

constexpr int kStar = 0x2605;  // drawn as a shape: most text fonts have no such glyph

class Text {
  public:
    Text(const std::vector<Font>& set, float px) : set_(set), px_(px) {}
    const Font* fontOf(int cp, int& glyph) const {
        for (const Font& f : set_)
            if ((glyph = stbtt_FindGlyphIndex(&f.info, cp)) != 0) return &f;
        glyph = 0;
        return nullptr;
    }
    float scale(const Font& f) const { return stbtt_ScaleForMappingEmToPixels(&f.info, px_); }
    float advance(int cp) const {
        if (cp == kStar) return px_ * 0.95f;
        int g = 0;
        const Font* f = fontOf(cp, g);
        if (!f) return cp == ' ' ? px_ * 0.28f : 0.f;
        int adv = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&f->info, g, &adv, &lsb);
        return float(adv) * scale(*f);
    }
    float width(const std::vector<int>& cps) const {
        float w = 0;
        for (int cp : cps) w += advance(cp);
        return w;
    }
    float ascent() const { return px_ * 0.98f; }
    float lineHeight() const { return px_ * 1.33f; }  // Segoe UI's
    float size() const { return px_; }

  private:
    const std::vector<Font>& set_;
    float px_;
};

// ---- canvas: RGBA8, straight alpha -----------------------------------------------------------------------------
class Canvas {
  public:
    Canvas(int w, int h) : w_(w), h_(h), px_(size_t(w) * size_t(h) * 4, 0) {}
    std::vector<uint8_t>& pixels() { return px_; }

    void blend(int x, int y, Color c, float coverage) {
        if (x < 0 || y < 0 || x >= w_ || y >= h_ || coverage <= 0.f) return;
        uint8_t* d = &px_[(size_t(y) * size_t(w_) + size_t(x)) * 4];
        const float sa = float(c.a) / 255.f * std::min(coverage, 1.f), da = float(d[3]) / 255.f, oa = sa + da * (1.f - sa);
        if (oa <= 0.f) return;
        auto mix = [&](uint8_t s, uint8_t t) { return uint8_t(std::lround((float(s) * sa + float(t) * da * (1.f - sa)) / oa)); };
        d[0] = mix(c.r, d[0]);
        d[1] = mix(c.g, d[1]);
        d[2] = mix(c.b, d[2]);
        d[3] = uint8_t(std::lround(oa * 255.f));
    }
    // `inside(x, y)` = coverage of the pixel centred there.
    template <typename F>
    void shape(float x0, float y0, float x1, float y1, F&& coverage) {
        const int ax = std::max(0, int(std::floor(x0))), bx = std::min(w_, int(std::ceil(x1)));
        const int ay = std::max(0, int(std::floor(y0))), by = std::min(h_, int(std::ceil(y1)));
        for (int y = ay; y < by; ++y)
            for (int x = ax; x < bx; ++x) coverage(x, y);
    }
    void rect(float x, float y, float w, float h, Color c) {
        shape(x, y, x + w, y + h, [&](int i, int j) {
            const float cx = std::min(x + w, float(i + 1)) - std::max(x, float(i));
            const float cy = std::min(y + h, float(j + 1)) - std::max(y, float(j));
            blend(i, j, c, std::max(cx, 0.f) * std::max(cy, 0.f));
        });
    }
    void gradient(int x, int y, int w, int h, Color from, Color to, bool vertical) {
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                const float t = vertical ? (float(j) + 0.5f) / float(h) : (float(i) + 0.5f) / float(w);
                auto mix = [t](uint8_t a, uint8_t b) { return uint8_t(std::lround(float(a) + (float(b) - float(a)) * t)); };
                blend(x + i, y + j, {mix(from.a, to.a), mix(from.r, to.r), mix(from.g, to.g), mix(from.b, to.b)}, 1.f);
            }
    }
    void frame(float x, float y, float w, float h, float pen, Color c) {
        const float o = pen * 0.5f;
        rect(x - o, y - o, w + pen, pen, c);
        rect(x - o, y + h - o, w + pen, pen, c);
        rect(x - o, y + o, pen, h - pen, c);
        rect(x + w - o, y + o, pen, h - pen, c);
    }
    void disc(float cx, float cy, float r, Color c) {
        shape(cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, [&](int i, int j) {
            blend(i, j, c, std::clamp(r + 0.5f - std::hypot(float(i) + 0.5f - cx, float(j) + 0.5f - cy), 0.f, 1.f));
        });
    }
    void ring(float cx, float cy, float r, float pen, Color c) {
        const float o = r + pen;
        shape(cx - o - 1, cy - o - 1, cx + o + 1, cy + o + 1, [&](int i, int j) {
            const float d = std::fabs(std::hypot(float(i) + 0.5f - cx, float(j) + 0.5f - cy) - r);
            blend(i, j, c, std::clamp(pen * 0.5f + 0.5f - d, 0.f, 1.f));
        });
    }
    void polygon(const std::vector<Point>& p, Color c) {
        float x0 = p[0].x, x1 = x0, y0 = p[0].y, y1 = y0;
        for (const Point& q : p) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
        shape(x0, y0, x1, y1, [&](int i, int j) {
            int hits = 0;
            for (int s = 0; s < 16; ++s) {
                const float x = float(i) + (float(s % 4) + 0.5f) / 4.f, y = float(j) + (float(s / 4) + 0.5f) / 4.f;
                bool in = false;
                for (size_t a = 0, b = p.size() - 1; a < p.size(); b = a++)
                    if ((p[a].y > y) != (p[b].y > y) && x < (p[b].x - p[a].x) * (y - p[a].y) / (p[b].y - p[a].y) + p[a].x) in = !in;
                hits += in;
            }
            blend(i, j, c, float(hits) / 16.f);
        });
    }
    // The (sx, sy, sw, sh) part of the image over the destination, opaque; a tent filter as wide as the reduction.
    void image(const Image& img, float dx, float dy, float dw, float dh, float sx, float sy, float sw, float sh) {
        const int x0 = std::max(0, int(std::lround(dx))), x1 = std::min(w_, int(std::lround(dx + dw)));
        const int y0 = std::max(0, int(std::lround(dy))), y1 = std::min(h_, int(std::lround(dy + dh)));
        if (x1 <= x0 || y1 <= y0) return;
        struct Span {
            int first = 0;
            std::vector<float> w;
        };
        auto spans = [](int a, int b, float d, float from, float step, int limit) {
            std::vector<Span> out;
            const float radius = std::max(1.f, step);
            for (int i = a; i < b; ++i) {
                const float c = from + (float(i) + 0.5f - d) * step - 0.5f;
                Span s;
                s.first = std::clamp(int(std::ceil(c - radius)), 0, limit - 1);
                const int last = std::clamp(int(std::floor(c + radius)), s.first, limit - 1);
                float sum = 0;
                for (int k = s.first; k <= last; ++k) {
                    s.w.push_back(std::max(0.f, 1.f - std::fabs(float(k) - c) / radius));
                    sum += s.w.back();
                }
                if (sum <= 0.f) {
                    s.w.assign(1, 1.f);
                } else {
                    for (float& v : s.w) v /= sum;
                }
                out.push_back(std::move(s));
            }
            return out;
        };
        const std::vector<Span> cols = spans(x0, x1, dx, sx, sw / dw, img.w), rows = spans(y0, y1, dy, sy, sh / dh, img.h);
        const int top = rows.front().first, bottom = rows.back().first + int(rows.back().w.size());
        const size_t line = size_t(x1 - x0) * 3;
        std::vector<float> across(size_t(bottom - top) * line);
        for (int y = top; y < bottom; ++y)
            for (size_t i = 0; i < cols.size(); ++i) {
                const uint8_t* s = &img.rgba[(size_t(y) * size_t(img.w) + size_t(cols[i].first)) * 4];
                float* d = &across[size_t(y - top) * line + i * 3];
                for (size_t k = 0; k < cols[i].w.size(); ++k)
                    for (int ch = 0; ch < 3; ++ch) d[ch] += float(s[k * 4 + size_t(ch)]) * cols[i].w[k];
            }
        std::vector<float> sum(line);
        for (size_t j = 0; j < rows.size(); ++j) {
            std::fill(sum.begin(), sum.end(), 0.f);
            for (size_t k = 0; k < rows[j].w.size(); ++k) {
                const float* s = &across[(size_t(rows[j].first - top) + k) * line];
                for (size_t i = 0; i < line; ++i) sum[i] += s[i] * rows[j].w[k];
            }
            uint8_t* d = &px_[(size_t(y0 + int(j)) * size_t(w_) + size_t(x0)) * 4];
            for (size_t i = 0; i < cols.size(); ++i, d += 4) {
                for (size_t ch = 0; ch < 3; ++ch) d[ch] = uint8_t(std::clamp(std::lround(sum[i * 3 + ch]), 0L, 255L));
                d[3] = 255;
            }
        }
    }
    // One line, from its top left corner; nothing is drawn outside [.., right).
    void line(const Text& t, const std::vector<int>& cps, float x, float top, Color c, float right = 1e9f) {
        const float base = std::round(top + t.ascent());
        std::vector<uint8_t> bits;
        for (int cp : cps) {
            const float adv = t.advance(cp);
            if (x + adv > right) return;
            int g = 0;
            if (cp == kStar) {
                star(x + adv * 0.46f, base - t.size() * 0.36f, t.size() * 0.44f, c);
            } else if (const Font* f = t.fontOf(cp, g)) {
                const float s = t.scale(*f), sub = x - std::floor(x);
                int x0, y0, x1, y1;
                stbtt_GetGlyphBitmapBoxSubpixel(&f->info, g, s, s, sub, 0.f, &x0, &y0, &x1, &y1);
                const int gw = x1 - x0, gh = y1 - y0;
                if (gw > 0 && gh > 0) {
                    bits.assign(size_t(gw) * size_t(gh), 0);
                    stbtt_MakeGlyphBitmapSubpixel(&f->info, bits.data(), gw, gh, gw, s, s, sub, 0.f, g);
                    for (int j = 0; j < gh; ++j)
                        for (int i = 0; i < gw; ++i)
                            blend(int(std::floor(x)) + x0 + i, int(base) + y0 + j, c, float(bits[size_t(j) * size_t(gw) + size_t(i)]) / 255.f);
                }
            }
            x += adv;
        }
    }
    void centred(const Text& t, const std::string& s, float cx, float cy, Color c) {
        const std::vector<int> cps = codepoints(s);
        line(t, cps, cx - t.width(cps) * 0.5f, cy - t.lineHeight() * 0.5f, c);
    }
    // Lines wrapped at spaces inside the box; those that do not fit are left out.
    void paragraph(const Text& t, const std::string& s, float x, float y, float w, float h, Color c) {
        const float bottom = y + h;
        std::vector<int> row;
        float used = 0;
        size_t space = std::string::npos;  // last break in `row`
        auto flush = [&](std::vector<int>& cps) {
            if (y + t.lineHeight() <= bottom + 1.f) line(t, cps, x, y, c, x + w + 1.f);
            y += t.lineHeight();
        };
        for (int cp : codepoints(s)) {
            if (cp == '\r') continue;
            if (cp == '\n') {
                flush(row);
                row.clear();
                used = 0;
                space = std::string::npos;
                continue;
            }
            const float adv = t.advance(cp);
            if (used + adv > w && !row.empty() && cp != ' ') {
                std::vector<int> rest;
                if (space != std::string::npos) {
                    rest.assign(row.begin() + ptrdiff_t(space) + 1, row.end());
                    row.resize(space);
                }
                flush(row);
                row = std::move(rest);
                used = t.width(row);
                space = std::string::npos;
            }
            if (cp == ' ') space = row.size();
            row.push_back(cp);
            used += adv;
        }
        if (!row.empty()) flush(row);
    }

  private:
    void star(float cx, float cy, float r, Color c) {
        std::vector<Point> p;
        for (int i = 0; i < 10; ++i) {
            const float a = float(i) * 0.62831853f - 1.57079633f, k = i % 2 ? r * 0.42f : r;
            p.push_back({cx + std::cos(a) * k, cy + std::sin(a) * k});
        }
        polygon(p, c);
    }
    int w_, h_;
    std::vector<uint8_t> px_;
};

Color regionColor(const std::string& r, bool& known) {
    struct RC {
        const char* n;
        uint8_t r, g, b;
    };
    static const RC kRc[] = {{"Vice City", 235, 105, 165},  {"Leonida Keys", 64, 214, 200}, {"Towns", 230, 195, 95},
                             {"Grassrivers", 95, 200, 130}, {"Mount Kalaga", 235, 145, 85}, {"Port Gellhorn", 110, 165, 245},
                             {"Ambrosia", 195, 140, 245}};
    for (const RC& c : kRc)
        if (r == c.n) {
            known = true;
            return {255, c.r, c.g, c.b};
        }
    known = false;
    return {255, 140, 175, 215};
}

}  // namespace

bool renderPreviewRgba(const deardiary_txd::PreviewRequest& req, int W, int H, std::vector<uint8_t>& rgba) {
    constexpr int ShotH = 504;
    if (W <= 0 || H <= ShotH) return false;
    const Fonts& f = fonts();
    Canvas g(W, H);
    g.gradient(0, 0, W, H, {245, 18, 20, 26}, {245, 10, 12, 16}, true);

    // Screenshot, cropped at the centre to 16:9
    Image shot;
    if (loadImage(req.shotPath, shot)) {
        const float iw = float(shot.w), ih = float(shot.h);
        const float zoom = std::max(float(W) / iw, float(ShotH) / ih);
        const float sw = float(W) / zoom, sh = float(ShotH) / zoom;
        g.image(shot, 0.f, 0.f, float(W), float(ShotH), (iw - sw) * 0.5f, (ih - sh) * 0.5f, sw, sh);
    } else {
        g.centred(Text(f.regular, 22.f), req.english ? "Preview unavailable" : "Anteprima non disponibile", float(W) * 0.5f,
                  float(ShotH) * 0.425f, {170, 200, 208, 220});
    }
    g.gradient(0, ShotH - 130, W, 130, {0, 0, 0, 0}, {165, 0, 0, 0}, true);

    // Minimap with the pin, bottom right of the screenshot
    Image map;
    if (loadImage(req.mapPath, map)) {
        constexpr float mw = 232.f, mh = 174.f, pad = 16.f;
        const float mx = float(W) - mw - pad, my = float(ShotH) - mh - pad;
        g.rect(mx - 3.f, my - 3.f, mw + 6.f, mh + 6.f, {180, 0, 0, 0});
        g.image(map, mx, my, mw, mh, 0.f, 0.f, float(map.w), float(map.h));
        if (req.hasCoords && req.mapMaxX > req.mapMinX && req.mapMaxY > req.mapMinY) {
            const double u = std::clamp((req.x - req.mapMinX) / (req.mapMaxX - req.mapMinX), 0.0, 1.0);
            const double v = std::clamp(1.0 - (req.y - req.mapMinY) / (req.mapMaxY - req.mapMinY), 0.0, 1.0);
            const float px = mx + float(u) * mw, py = my + float(v) * mh;
            const Color pin = req.isCheckpoint ? Color{255, 255, 185, 45} : req.starred ? Color{255, 255, 210, 60} : Color{255, 255, 78, 130};
            g.disc(px, py, 12.f, {95, pin.r, pin.g, pin.b});
            g.disc(px, py, 5.5f, pin);
            g.ring(px, py, 5.5f, 2.f, {255, 255, 255, 255});
        }
        g.frame(mx, my, mw, mh, 1.5f, {210, 235, 238, 245});
    }

    // Details card
    g.rect(0.f, float(ShotH), float(W), float(H - ShotH), {235, 16, 18, 24});
    g.gradient(0, ShotH, W, 3, {255, 255, 86, 148}, {180, 90, 180, 255}, false);
    float ty = float(ShotH) + 18.f;
    if (!req.title.empty()) {
        const Text t(f.bold, 26.f);
        g.line(t, codepoints((req.starred ? "\xE2\x98\x85 " : "") + req.title), 26.f, ty,
               req.starred ? Color{255, 255, 205, 65} : Color{255, 248, 250, 255}, float(W) - 22.f);
        ty += 42.f;
    }
    if (!req.detailText.empty())
        g.paragraph(Text(f.regular, 20.f), req.detailText, 26.f, ty, float(W) - 52.f, float(H) - ty - 14.f, {235, 210, 216, 228});
    g.frame(0.5f, 0.5f, float(W) - 1.f, float(H) - 1.f, 1.f, {90, 255, 255, 255});
    rgba = std::move(g.pixels());
    return true;
}

bool renderMinimapBgra(const std::vector<deardiary_capture::MapPoint>& pts, double minX, double maxX, double minY, double maxY,
                       int W, int H, std::vector<uint8_t>& bgra) {
    if (W <= 0 || H <= 0 || !(maxX > minX) || !(maxY > minY)) return false;
    const Fonts& f = fonts();
    Canvas g(W, H);
    g.rect(0.f, 0.f, float(W), float(H), {255, 9, 18, 34});
    auto toPx = [&](double x, double y) {
        return Point{float((x - minX) / (maxX - minX) * W), float((1.0 - (y - minY) / (maxY - minY)) * H)};
    };
    const Color grid{255, 18, 34, 58};
    for (double gx = std::ceil(minX / 2000.0) * 2000.0; gx < maxX; gx += 2000.0) g.rect(std::floor(toPx(gx, minY).x), 0.f, 1.f, float(H), grid);
    for (double gy = std::ceil(minY / 2000.0) * 2000.0; gy < maxY; gy += 2000.0) g.rect(0.f, std::floor(toPx(minX, gy).y), float(W), 1.f, grid);
    for (const auto& p : pts) {
        const Point q = toPx(p.x, p.y);
        g.disc(q.x, q.y, 14.f, {255, 22, 37, 60});
    }
    for (const auto& p : pts) {
        const Point q = toPx(p.x, p.y);
        g.disc(q.x, q.y, 7.f, {255, 29, 48, 76});
    }
    std::map<std::string, std::vector<Point>> regions, districts;
    for (const auto& p : pts) {
        const Point q = toPx(p.x, p.y);
        bool known = false;
        g.disc(q.x, q.y, 2.f, regionColor(p.region, known));
        if (!p.region.empty()) regions[p.region].push_back(q);
        if (!p.district.empty()) districts[p.district].push_back(q);
    }
    const Text font(f.bold, 13.f), small(f.regular, 11.f);
    auto label = [&g](const Text& t, const std::string& s, const std::vector<Point>& at, float dy, Color c) {
        double cx = 0, cy = 0;
        for (const Point& q : at) cx += q.x, cy += q.y;
        const float x = float(cx / double(at.size())), y = float(cy / double(at.size())) + dy;
        g.centred(t, s, x + 1.f, y + 1.f, {255, 5, 8, 16});
        g.centred(t, s, x, y, c);
    };
    std::vector<std::pair<std::string, const std::vector<Point>*>> order;
    for (const auto& kv : regions) order.push_back({kv.first, &kv.second});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second->size() > b.second->size(); });
    for (const auto& r : order) {
        if (r.second->size() < 12) continue;
        std::string name = r.first;
        for (char& c : name) c = char(std::toupper(static_cast<unsigned char>(c)));
        bool known = false;
        const Color c = regionColor(r.first, known);
        label(font, name, *r.second, 0.f, known ? c : Color{255, 200, 215, 235});
    }
    const auto lento = districts.find("Key Lento");
    if (lento != districts.end() && lento->second.size() >= 5) label(small, "KEY LENTO", lento->second, 14.f, {255, 115, 230, 220});
    const Color north{255, 190, 210, 235};
    g.centred(font, "N", float(W - 18), 16.f, north);
    g.polygon({{float(W - 18), 25.f}, {float(W - 22), 33.f}, {float(W - 14), 33.f}}, north);

    bgra = std::move(g.pixels());
    for (size_t i = 0; i < bgra.size(); i += 4) std::swap(bgra[i], bgra[i + 2]);
    return true;
}

bool writeJpeg(const std::wstring& path, const uint8_t* bgra, int w, int h, int quality) {
    if (!bgra || w <= 0 || h <= 0) return false;
    std::vector<uint8_t> rgb(size_t(w) * size_t(h) * 3), file;
    for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i) {
        rgb[i * 3] = bgra[i * 4 + 2];
        rgb[i * 3 + 1] = bgra[i * 4 + 1];
        rgb[i * 3 + 2] = bgra[i * 4];
    }
    const auto append = [](void* to, void* data, int size) {
        auto& v = *static_cast<std::vector<uint8_t>*>(to);
        v.insert(v.end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    };
    if (!stbi_write_jpg_to_func(append, &file, w, h, 3, rgb.data(), quality) || file.empty()) return false;
    const fs::path to(path);
    fs::path tmp = to;
    tmp += ".ddtmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(file.data(), 1, file.size(), f) == file.size();
    ok = std::fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok) fs::rename(tmp, to, ec);
    if (!ok || ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace ddp
