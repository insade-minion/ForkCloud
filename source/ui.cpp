#include "ui.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace ui {
const Theme themes[] = {{0x10131b, 0x202530, 0x2a3140, 0x333b4c, 0xf2f6ff, 0xaab7cd, 0x81b5ff, 0x8ee5b1,
                         0xeac478, 0x233a56, 0x203d35, 0xffac99},
                        {0x151323, 0x25223a, 0x322e4b, 0x403b5a, 0xf7f4ff, 0xc0b9da, 0xc1acff, 0x77e8dc,
                         0xffcb82, 0x3e325a, 0x1d4146, 0xffb3a5},
                        {0xf0f4fb, 0xffffff, 0xe7edf6, 0xcfd8e9, 0x172b46, 0x4f607b, 0x185ac1, 0x097051,
                         0x956011, 0xdbeaff, 0xd4f3e7, 0xa7342b},
                        {0x000000, 0x151515, 0x242424, 0x333333, 0xffffff, 0xb7bdca, 0x88c5ff, 0x89e2b2,
                         0xf5c57d, 0x132941, 0x103326, 0xff9989},
                        {0x081d2b, 0x102f45, 0x1b4058, 0x2d5067, 0xf3fbff, 0xabc6db, 0x65cefa, 0x7eedc4,
                         0xffcb82, 0x1d4867, 0x13433c, 0xffad98}};
Theme t = themes[0];
SDL_Renderer* renderer;
static TTF_Font* fonts[4];
static std::map<std::tuple<Icon, int, Color>, SDL_Texture*> textures;

void init(SDL_Renderer* r, const void* bytes, int size) {
    renderer = r;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_RenderSetLogicalSize(r, 1280, 720);
    int pts[] = {18, 22, 25, 36};
    for (int i = 0; i < 4; i++) {
        fonts[i] = TTF_OpenFontRW(SDL_RWFromConstMem(bytes, size), 1, pts[i]);
        if (!fonts[i])
            throw fc::Error("Font unavailable");
        if (i >= 2)
            TTF_SetFontStyle(fonts[i], TTF_STYLE_BOLD);
    }
}
void finish() {
    clearImages();
    for (auto& it : textures)
        SDL_DestroyTexture(it.second);
    textures.clear();
    for (auto font : fonts)
        if (font)
            TTF_CloseFont(font);
}
static void color(Color c) {
    SDL_SetRenderDrawColor(renderer, c >> 16, c >> 8, c, 255);
}
void clear() {
    color(t.bg);
    SDL_RenderClear(renderer);
}
void present() {
    SDL_RenderPresent(renderer);
}
void box(SDL_Rect r, Color c, int radius, int alpha) {
    if (r.w <= 0 || r.h <= 0)
        return;
    SDL_SetRenderDrawColor(renderer, c >> 16, c >> 8, c, alpha);
    int a = std::min({radius, r.h / 2, r.w / 2});
    SDL_Rect mid{r.x, r.y + a, r.w, r.h - 2 * a};
    if (mid.h > 0)
        SDL_RenderFillRect(renderer, &mid);
    for (int y = 0; y < a; y++) {
        float dy = a - y - .5f;
        int inset = int(a - std::sqrt(a * a - dy * dy) + .5f);
        SDL_RenderDrawLine(renderer, r.x + inset, r.y + y, r.x + r.w - 1 - inset, r.y + y);
        SDL_RenderDrawLine(renderer, r.x + inset, r.y + r.h - y - 1, r.x + r.w - 1 - inset,
                           r.y + r.h - y - 1);
    }
}
int measure(const S& s, Font f) {
    int w = 0;
    if (!s.empty())
        TTF_SizeUTF8(fonts[f], s.c_str(), &w, nullptr);
    return w;
}
void text(int x, int y, const S& value, Color c, Font f, int width, int align) {
    if (value.empty() || width < 1)
        return;
    S s = value;
    if (measure(s, f) > width) {
        size_t lo = 0, hi = s.size();
        while (lo < hi) {
            size_t k = (lo + hi + 1) / 2, end = k;
            while (end && ((unsigned char)s[end] & 0xc0) == 0x80)
                --end;
            if (measure(s.substr(0, end) + "…", f) <= width)
                lo = k;
            else
                hi = k - 1;
        }
        while (lo && ((unsigned char)s[lo] & 0xc0) == 0x80)
            --lo;
        s = s.substr(0, lo) + "…";
    }
    SDL_Color col{Uint8(c >> 16), Uint8(c >> 8), Uint8(c), 255};
    auto surface = TTF_RenderUTF8_Blended(fonts[f], s.c_str(), col);
    if (!surface)
        return;
    auto texture = SDL_CreateTextureFromSurface(renderer, surface);
    // y is the centre line, independent of the actual system font metrics.
    SDL_Rect dst{x - (align == 1   ? surface->w / 2
                      : align == 2 ? surface->w
                                   : 0),
                 y - surface->h / 2, surface->w, surface->h};
    if (texture) {
        SDL_RenderCopy(renderer, texture, nullptr, &dst);
        SDL_DestroyTexture(texture);
    }
    SDL_FreeSurface(surface);
}

// Rasterise small vector glyphs at 4x resolution once per theme and size.
namespace {
struct Glyph {
    int dim;
    std::vector<unsigned char> mask;
    explicit Glyph(int d) : dim(d * 4), mask(dim * dim) {}
    void dot(float x, float y, float radius, int v = 1) {
        float scale = dim / 48.f;
        x *= scale;
        y *= scale;
        radius *= scale;
        for (int j = std::max(0, int(y - radius)); j < dim && j <= y + radius; j++)
            for (int i = std::max(0, int(x - radius)); i < dim && i <= x + radius; i++)
                if ((j + .5f - y) * (j + .5f - y) + (i + .5f - x) * (i + .5f - x) <= radius * radius)
                    mask[j * dim + i] = v;
    }
    void stroke(float x, float y, float a, float b, float w = 3.3f, int v = 1) {
        int n = 1 + int(std::hypot(a - x, b - y) * dim / 36);
        for (int i = 0; i <= n; ++i)
            dot(x + (a - x) * i / n, y + (b - y) * i / n, w / 2, v);
    }
    void path(std::initializer_list<float> coords, float w = 3.3f, int v = 1) {
        for (auto p = coords.begin() + 2; p < coords.end(); p += 2)
            stroke(p[-2], p[-1], p[0], p[1], w, v);
    }
    void ring(float x, float y, float r, float w = 3.3f, float start = 0, float end = 360) {
        for (float a = start; a <= end; a += 1.5f)
            dot(x + r * std::cos(a * .017453293f), y + r * std::sin(a * .017453293f), w / 2);
    }
    void draw(Icon kind) {
        switch (kind) {
        case Pencil:
            path({7, 40, 10, 29, 33, 6, 42, 15, 19, 38, 7, 40});
            stroke(27, 12, 36, 21);
            break;
        case Trash:
            path({10, 12, 13, 41, 35, 41, 38, 12});
            stroke(6, 12, 42, 12);
            path({17, 11, 17, 6, 31, 6, 31, 11});
            stroke(20, 19, 20, 34);
            stroke(28, 19, 28, 34);
            break;
        case Nova:
            ring(12, 28, 8.5, 3.8, 90, 272);
            ring(25, 21, 13, 3.8, 188, 299);
            ring(35, 27.5, 9, 3.8, -53, 90);
            stroke(12, 36.5, 35, 36.5, 3.8);
            for (int y = -7; y <= 7; y++) {
                float half = 6 * std::pow(1 - std::abs(y) / 7.f, 2.f);
                stroke(36 - half, 15 + y, 36 + half, 15 + y, 1.4);
            }
            break;
        case Drive:
            path({17, 7, 31, 7, 44, 31, 37, 42, 10, 42, 4, 31, 17, 7}, 4);
            path({10, 42, 31, 7, 17, 7, 31, 31, 44, 31, 4, 31}, 3);
            break;
        case Mega:
            ring(24, 24, 20);
            path({14, 31, 14, 17, 24, 26, 34, 17, 34, 31}, 4);
            break;
        case Dropbox:
            for (int x : {14, 34})
                for (int y : {11, 25})
                    for (int i = -6; i <= 6; ++i)
                        stroke(x - (6 - std::abs(i)) * 1.4f, y + i, x + (6 - std::abs(i)) * 1.4f, y + i, 2);
            path({16, 36, 24, 41, 32, 36}, 5);
            break;
        case KoofrIcon:
            ring(24, 24, 20);
            path({17, 12, 17, 35}, 4);
            path({32, 14, 18, 24, 32, 34}, 4);
            break;
        case Cloud:
        case Upload:
        case Download:
            dot(13, 27, 10.5);
            dot(22, 20, 13);
            dot(33, 26, 12);
            stroke(13, 31, 34, 31, 14);
            if (kind == Cloud)
                path({14, 26, 21, 32, 33, 19}, 3.8, 0);
            else if (kind == Upload) {
                path({16, 24, 24, 16, 32, 24}, 3.6, 0);
                stroke(24, 16, 24, 38, 3.6, 0);
            } else {
                path({16, 25, 24, 33, 32, 25}, 3.6, 0);
                stroke(24, 12, 24, 33, 3.6, 0);
            }
            break;
        case Folder:
        case NewFolder:
            stroke(8, 13, 18, 13, 9);
            stroke(8, 18, 39, 18, 9);
            for (int y = 19; y <= 35; y++)
                stroke(8, y, 39, y, 9);
            stroke(6, 19, 41, 19, 2.1, 0);
            if (kind == NewFolder) {
                stroke(24, 23, 24, 36, 3.3, 0);
                stroke(17.5, 29.5, 30.5, 29.5, 3.3, 0);
            }
            break;
        case Game:
            stroke(10, 31, 14, 18, 15);
            stroke(38, 31, 34, 18, 15);
            stroke(14, 20, 34, 20, 19);
            stroke(10, 31, 16, 25, 15);
            stroke(38, 31, 32, 25, 15);
            stroke(9, 21, 19, 21, 3.3, 0);
            stroke(14, 16, 14, 26, 3.3, 0);
            dot(31, 23, 2.5, 0);
            dot(37, 18, 2.5, 0);
            break;
        case History:
        case Clock:
            if (kind == History) {
                ring(24, 24, 17, 3.5, 202, 510);
                path({6, 8, 7, 18, 17, 17});
            } else
                ring(24, 24, 17);
            path({24, 14, 24, 25, 31, 29});
            break;
        case Gear:
            for (int i = 0; i < 8; i++) {
                float a = i * .785398f;
                stroke(24 + 13 * std::cos(a), 24 + 13 * std::sin(a), 24 + 18 * std::cos(a),
                       24 + 18 * std::sin(a), 7);
            }
            ring(24, 24, 14, 5);
            ring(24, 24, 5.5, 3.5);
            break;
        case Sun:
            ring(24, 24, 10);
            for (int i = 0; i < 8; i++) {
                float a = i * .785398f;
                stroke(24 + 16 * std::cos(a), 24 + 16 * std::sin(a), 24 + 20 * std::cos(a),
                       24 + 20 * std::sin(a));
            }
            break;
        case Reload:
            ring(24, 24, 16, 3.5, -25, 308);
            path({36, 5, 36, 16, 25, 16});
            break;
        case Back:
            path({20, 9, 5, 24, 20, 39});
            stroke(6, 24, 42, 24);
            break;
        case Next:
        case Right:
            path({18, 11, 31, 24, 18, 37}, 4);
            break;
        case Left:
            path({30, 11, 17, 24, 30, 37}, 4);
            break;
        case Up:
            path({11, 30, 24, 17, 37, 30}, 4);
            break;
        case Down:
            path({11, 18, 24, 31, 37, 18}, 4);
            break;
        case Check:
            path({7, 25, 18, 36, 40, 12}, 4.3);
            break;
        case Plus:
            stroke(24, 9, 24, 39, 4);
            [[fallthrough]];
        case Minus:
            stroke(9, 24, 39, 24, 4);
            break;
        case More:
            for (int x = 9; x <= 39; x += 15)
                dot(x, 24, 3.8);
            break;
        case Picture:
            path({6, 7, 42, 7, 42, 41, 6, 41, 6, 7});
            path({6, 35, 17, 22, 24, 30, 31, 24, 42, 35});
            dot(32, 16, 3.4);
            break;
        case Music:
            path({15, 35, 15, 12, 38, 7, 38, 30});
            dot(10, 35, 6);
            dot(33, 30, 6);
            break;
        case Code:
            path({13, 14, 4, 24, 13, 34});
            path({35, 14, 44, 24, 35, 34});
            stroke(28, 6, 20, 42);
            break;
        case Archive:
        case File:
            path({10, 5, 28, 5, 39, 16, 39, 43, 10, 43, 10, 5});
            path({28, 6, 28, 16, 39, 16});
            if (kind == Archive)
                for (int y = 11; y <= 35; y += 6)
                    stroke(17, y, 21, y, 3);
            else {
                stroke(17, 25, 31, 25);
                stroke(17, 32, 26, 32);
            }
            break;
        case Grid:
            for (int y : {10, 30})
                for (int x : {10, 30}) {
                    stroke(x, y, x + 8, y, 7);
                    stroke(x, y + 5, x + 8, y + 5, 7);
                    stroke(x, y + 8, x + 8, y + 8, 7);
                }
            break;
        case List:
            for (int y : {11, 24, 37}) {
                dot(7, y, 2.5);
                stroke(15, y, 42, y, 3.8);
            }
            break;
        case Earth:
            ring(24, 24, 18);
            stroke(6, 24, 42, 24);
            ring(43, 24, 26, 3, 138, 222);
            ring(5, 24, 26, 3, -42, 42);
            break;
        case Key:
            ring(31, 16, 10);
            path({24, 23, 7, 40, 14, 40, 14, 34, 20, 34});
            break;
        case Person:
            ring(24, 15, 9);
            ring(24, 41, 15, 3.5, 184, 356);
            break;
        case Info:
            ring(24, 24, 18);
            dot(24, 15, 2.4);
            stroke(24, 22, 24, 34, 4);
            break;
        case Close:
            stroke(10, 10, 38, 38, 4);
            stroke(38, 10, 10, 38, 4);
            break;
        case Exit:
            path({25, 6, 8, 6, 8, 42, 25, 42});
            path({31, 13, 42, 24, 31, 35});
            stroke(18, 24, 42, 24);
            break;
        default:
            break;
        }
    }
};
} // namespace
void icon(Icon kind, int x, int y, int size, Color c) {
    if (kind == None)
        return;
    auto& tex = textures[{kind, size, c}];
    if (!tex) {
        Glyph g(size);
        g.draw(kind);
        std::vector<Uint32> pixels(size * size);
        for (int j = 0; j < size; j++)
            for (int i = 0; i < size; i++) {
                int sum = 0;
                for (int b = 0; b < 4; b++)
                    for (int a = 0; a < 4; a++)
                        sum += g.mask[(j * 4 + b) * g.dim + i * 4 + a];
                pixels[j * size + i] = c | (Uint32(sum * 255 / 16) << 24);
            }
        tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, size, size);
        if (!tex)
            return;
        SDL_UpdateTexture(tex, nullptr, pixels.data(), size * 4);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    }
    SDL_Rect dst{x, y, size, size};
    SDL_RenderCopy(renderer, tex, nullptr, &dst);
}
} // namespace ui
